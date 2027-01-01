"""Reference simulator of the X-Ray 1.0 actor's airborne control for the model-based strafebot.

It replays CPHSimpleCharacter::PhTune (control force, jump kick, brake), CPHActorCharacter::SetAcceleration
(the per-component dead band) and ODE's semi-implicit Euler step (gravity, drag queued for the next step)
for one actor body after a jump, and compares steering policies on that model. It is the Python reference
that xr_3da/tests/strafe_model_test.cpp is checked against and the tool that predicts the bench number from
the probe's measured takeoff speed and fall length (spec sections 3.1-3.4 and D7 in
the design).

Units: metres, seconds, radians. The horizontal plane is (x, z). The yaw in this module is the camera yaw:
dir(yaw) = (sin yaw, cos yaw) is the direction the W key accelerates in, A accelerates at yaw - 90 degrees,
D at yaw + 90 degrees and S at yaw + 180 degrees. Turning left decreases the yaw.

Usage:
	python tools/strafe_sim.py [--takeoff 9.282] [--seconds 6.0] [--heading 0] [--keys W] [--lockstep 1]
	python tools/strafe_sim.py --reference [--lockstep 1]

The first form prints one line per policy for the given jump; the greedy_hyst line is the model's
prediction for the strafebot. The second form prints the fixed reference line the C++ test is pinned to:
	reference sprint W N=1: peak=<peak> kicks=<kicks>/<steps>

The module has no side effects on import.
"""
import argparse
import copy
import math
import sys

DT = 0.01
MASS = 80.0
G = 2 * 9.81
PUSH_F = 1000.0            # N, the b_jumping kick while dif.a_hat < 0.3
PUSH_DIST = 0.3            # m
BRAKE_F = 3000.0
AIR_CTRL = 0.1             # air_control_param
K_L = 0.0002               # default_k_l, quadratic drag
SPEED_CAP = 150.0          # default_l_limit: the 3D speed cap while the control is lost
BAND = 0.05                # CPHActorCharacter::SetAcceleration per-component dead band
MAG_BAND = 0.5
JUMP_RATE = 1.2
JUMP_UP = 6.0
KICK_MARGIN = 0.003        # tas_strafebot_kick_margin default: metres subtracted from PUSH_DIST in the model
AIM_EPS = 1e-4             # the optimum aims this far inside the limit the scoring uses (spec D2)
BAND_MARGIN = 2e-3         # tas_strafebot_band_margin default: extra separation for a certain relatch
GROUND_MAG = 92.82         # sprint ground vector magnitude (walk_accel 17 * run 2.1 * sprint 2.6)


def norm2(x, z):
	return math.hypot(x, z)


class Phys:
	"""One actor body in the air after a jump. a is the latched m_acceleration (3D, y = 0)."""

	def __init__(self, v0, yaw0, keys, ground_mag=GROUND_MAG):
		raw = key_vector(yaw0, keys)
		m = norm2(raw[0], raw[2])
		d = (raw[0] / m, raw[2] / m)
		self.p = [0.0, 0.0, 0.0]
		self.v = [v0 * d[0], 0.0, v0 * d[1]]
		# g_cl_CheckControls ground branch: the raw vector is normalised to walk_accel and scaled (92.82 sprint).
		self.a = [d[0] * ground_mag, 0.0, d[1] * ground_mag]
		self.ground = list(self.a)
		self.p0 = None
		self.drag = [0.0, 0.0, 0.0]
		self.jumping = False
		self.pushes = 0
		self.steps = 0
		self.brakes = 0

	def jump(self):
		"""CPHActorCharacter::Jump plus the b_jump branch of PhTune."""
		amag = max(1.0, norm2(self.a[0], self.a[2]))
		self.v = [self.v[0] * JUMP_RATE + self.a[0] / amag * 0.2, JUMP_UP,
			self.v[2] * JUMP_RATE + self.a[2] / amag * 0.2]
		self.p0 = list(self.p)
		self.jumping = True

	def set_accel(self, cand):
		"""CPHActorCharacter::SetAcceleration hysteresis. cand is a 3D vector (the rotated raw key vector)."""
		cur_m = norm2(self.a[0], self.a[2])
		in_m = norm2(cand[0], cand[2])
		cur = [self.a[0] / cur_m, 0.0, self.a[2] / cur_m] if cur_m > 0 else [0.0, 0.0, 0.0]
		inp = [cand[0] / in_m, 0.0, cand[2] / in_m] if in_m > 0 else [0.0, 0.0, 0.0]
		similar = all(abs(cur[i] - inp[i]) < BAND for i in range(3))
		if (not similar) or abs(in_m - cur_m) >= MAG_BAND:
			self.a = list(cand)
			return True
		return False

	def step(self):
		"""PhTune forces, the ODE step and the PhDataUpdate drag. Returns whether the kick fired."""
		F = list(self.drag)
		a = self.a
		amag = norm2(a[0], a[2])
		is_control = math.sqrt(a[0] ** 2 + a[2] ** 2) > 0.1
		pushed = False
		if is_control:
			# With b_lose_control the control force is m_acceleration * mass * air_control_factor.
			F[0] += a[0] * MASS * AIR_CTRL
			F[2] += a[2] * MASS * AIR_CTRL
		if self.jumping:
			v = self.v
			proj = a[0] * v[0] + a[2] * v[2]
			dif = (self.p[0] - self.p0[0], self.p[2] - self.p0[2])
			if amag > 0.0:
				if dif[0] * a[0] / amag + dif[1] * a[2] / amag < PUSH_DIST:
					F[0] += a[0] / amag * PUSH_F
					F[2] += a[2] / amag * PUSH_F
					pushed = True
					self.pushes += 1
				if proj < 0.0:
					vmag = v[0] ** 2 + v[2] ** 2
					F[0] += v[0] / vmag / amag * proj * BRAKE_F
					F[2] += v[2] / vmag / amag * proj * BRAKE_F
					self.brakes += 1
		# BodyCutForce(5): |F| <= 5 / DT * MASS = 40000 N, never binding here.
		fm = math.sqrt(F[0] ** 2 + F[1] ** 2 + F[2] ** 2)
		lim = 5.0 / DT * MASS
		if fm > lim:
			F = [f / fm * lim for f in F]
		# ODE: v += dt * (F / m + g); p += dt * v.
		self.v[0] += DT * F[0] / MASS
		self.v[1] += DT * (F[1] / MASS - G)
		self.v[2] += DT * F[2] / MASS
		for i in range(3):
			self.p[i] += DT * self.v[i]
		# PhDataUpdate: SafeAndLimitVelocity, then the drag for the next step. While the control is lost the
		# 3D speed is capped at 150 m/s: falling, only x and z are divided by |v| / 150; otherwise the whole
		# vector is scaled and the body moves by the removed velocity over one step (CutVelocity).
		vm = math.sqrt(sum(c * c for c in self.v))
		if vm > SPEED_CAP:
			f = vm / SPEED_CAP
			if self.v[1] < 0.0 and self.v[1] > -SPEED_CAP:
				self.v[0] /= f
				self.v[2] /= f
			else:
				lim = [c / f for c in self.v]
				for i in range(3):
					self.p[i] += DT * (lim[i] - self.v[i])
				self.v = lim
			vm = math.sqrt(sum(c * c for c in self.v))
		l_air = min(vm * K_L, MASS / DT)
		self.drag = [-self.v[i] * l_air for i in range(3)]
		self.steps += 1
		return pushed

	def hspeed(self):
		return norm2(self.v[0], self.v[2])


def dir_of(yaw):
	return (math.sin(yaw), math.cos(yaw))


def key_vector(yaw, keys):
	"""vControlAccel for the held keys rotated into the world, as g_cl_CheckControls does in the air."""
	x = 0.0
	z = 0.0
	if 'W' in keys:
		z += 1
	if 'S' in keys:
		z -= 1
	if 'A' in keys:
		x -= 1
	if 'D' in keys:
		x += 1
	s, c = math.sin(yaw), math.cos(yaw)
	# transform_dir with rotateY(yaw): x' = x * c + z * s; z' = -x * s + z * c.
	return [x * c + z * s, 0.0, -x * s + z * c]


def key_offset(keys):
	"""Yaw offset such that dir(yaw + offset) is the accelerating direction of the key combination."""
	v = key_vector(0.0, keys)
	return math.atan2(v[0], v[2])


def wrap(a):
	while a > math.pi:
		a -= 2 * math.pi
	while a < -math.pi:
		a += 2 * math.pi
	return a


# ----------------------------------------------------------------------------------------------
# Policies. Each is called once per tick BEFORE SetAcceleration and returns the camera yaw to set.
# The tick order is: policy(yaw) -> CheckControls uses the previous tick's yaw -> SetAcceleration
# -> physics steps. So the yaw returned at tick T is applied in the physics of tick T+1.
# ----------------------------------------------------------------------------------------------

def run(policy, keys, seconds, v0=9.282, yaw0=0.0, lockstep=1, verbose=False):
	"""Simulate one jump and return (peak horizontal speed, the body, the number of steps without a kick).

	Tick 0 is the jump tick (ground-scaled vector), tick 1 the tick after it (ground branch again), tick 2
	the first tick the policy acts on; its first command reaches the physics on tick 3, i.e. on step
	3 * lockstep + 1. Each tick latches one vector and runs `lockstep` physics steps. The run covers
	int(round(seconds / DT)) // lockstep ticks.
	"""
	ph = Phys(v0, yaw0, keys)
	ph.jump()
	yaw = yaw0                   # camera yaw set at the previous tick (the source of r_model_yaw)
	prev_yaw = yaw0
	state = {'n': lockstep}
	peak = ph.hspeed()
	lost = 0
	ticks = int(round(seconds / DT)) // lockstep
	for tick in range(ticks):
		if tick >= 2:
			new_yaw = policy(ph, yaw, prev_yaw, keys, tick, state)
			cand = key_vector(yaw, keys)      # raw air vector rotated by r_model_yaw of the previous tick
		else:
			new_yaw = yaw
			cand = list(ph.ground)            # ground branch: scaled vector, same direction
		ph.set_accel(cand)
		prev_yaw, yaw = yaw, new_yaw
		for _ in range(lockstep):
			pushed = ph.step()
			if not pushed:
				lost += 1
			peak = max(peak, ph.hspeed())
		if verbose and (tick * lockstep) % 100 == 0:
			d = (ph.p[0] - ph.p0[0], ph.p[2] - ph.p0[2])
			print("t=%5.2f ups=%7.3f r=%7.2f pushes=%d lost=%d" % (
				ph.steps * DT, ph.hspeed(), norm2(*d), ph.pushes, lost))
	return peak, ph, lost


# --- policy 0: hold W straight, no steering ---
def pol_straight(ph, yaw, prev_yaw, keys, tick, st):
	return yaw


# --- policy 1: the previous Strafebot (phase 1 snap + phase 2 compute_turn_step), side kind with A ---
def compute_turn_step(cur, base, s=4.85e-3, k=-0.32, c=0.5099, b=0.9303):
	initial = base if base > 1e-6 else cur
	if cur <= 1e-6 or initial <= 1e-6:
		return 0.0
	safe_v = initial if cur <= initial else cur
	x = (c * (safe_v / initial)) ** k
	e = b - b * x / (1 + x)
	return s * math.asin((initial / safe_v) ** e)


def pol_oldbot(ph, yaw, prev_yaw, keys, tick, st):
	vx, vz = ph.v[0], ph.v[2]
	spd = norm2(vx, vz)
	vel_yaw = math.atan2(vx, vz)
	if 'base' not in st:
		st['base'] = spd
		# Phase 1: side kind, lateral angle 0, so the camera snaps onto the velocity.
		st['yaw'] = vel_yaw
		return st['yaw']
	step = compute_turn_step(spd, st['base'])
	sign = -1 if 'A' in keys else +1       # side kind: A turns minus
	st['yaw'] = wrap(st['yaw'] + sign * step)
	return st['yaw']


# --- helpers for the model-based policies ---
def predict(ph, cand, n=1):
	"""State at the start of the next tick given that this tick latches cand (or not) and runs n steps."""
	q = copy.deepcopy(ph)
	q.set_accel(cand)
	for _ in range(n):
		q.step()
	return q


def best_allowed(d, vhat, margin=KICK_MARGIN + AIM_EPS, side=None):
	"""Greedy optimum: the unit direction maximising a.vhat subject to a.d <= PUSH_DIST - margin.

	side +1 strafes left (direction angle decreasing), -1 right; None picks the side of d that v lies on.
	"""
	r = norm2(*d)
	lim = PUSH_DIST - margin
	if r < 1e-9 or (d[0] * vhat[0] + d[1] * vhat[1]) <= lim:
		return vhat
	dh = (d[0] / r, d[1] / r)
	c = lim / r                           # cosine of the cone half-angle from d_hat
	if c >= 1.0:
		return vhat
	phi = math.acos(c)
	if side is None:
		side = 1.0 if (dh[0] * vhat[1] - dh[1] * vhat[0]) >= 0 else -1.0   # which side of d v is on
	# Rotate d_hat by phi toward the chosen side.
	ang = math.atan2(dh[0], dh[1]) - side * phi
	return (math.sin(ang), math.cos(ang))


def pol_greedy_naive(ph, yaw, prev_yaw, keys, tick, st):
	"""Commands the greedy optimum for the next tick and ignores the dead band."""
	side = frozen_side(ph, yaw, keys, st)
	q = predict(ph, key_vector(yaw, keys), st.get('n', 1))
	d = (q.p[0] - q.p0[0], q.p[2] - q.p0[2])
	s = q.hspeed()
	vhat = (q.v[0] / s, q.v[2] / s)
	a = best_allowed(d, vhat, side=side)
	return wrap(math.atan2(a[0], a[1]) - key_offset(keys))


def gain(q, a):
	"""Horizontal speed gain over one step if the latched direction is a (unit), with the kick margin."""
	d = (q.p[0] - q.p0[0], q.p[2] - q.p0[2])
	s = q.hspeed()
	vhat = (q.v[0] / s, q.v[2] / s)
	allowed = d[0] * a[0] + d[1] * a[1] < PUSH_DIST - KICK_MARGIN
	acc = (PUSH_F / MASS if allowed else 0.0) + AIR_CTRL
	return acc * (a[0] * vhat[0] + a[1] * vhat[1]), allowed


def band_edges(a_l, keys, margin=BAND_MARGIN):
	"""Smallest yaw offsets (+ and -) from the latched direction that leave the per-component band."""
	base = math.atan2(a_l[0], a_l[2])
	out = []
	for sgn in (+1, -1):
		lo, hi = 0.0, 0.5
		for _ in range(40):
			mid = 0.5 * (lo + hi)
			ang = base + sgn * mid
			dx = abs(math.sin(ang) - a_l[0])
			dz = abs(math.cos(ang) - a_l[2])
			if max(dx, dz) >= BAND + margin:
				hi = mid
			else:
				lo = mid
		out.append(base + sgn * hi)
	return out


def frozen_side(ph, yaw, keys, st):
	"""D3 step 6: the physics side if |d x v| > 1e-3, else the camera lean if above 1e-3 rad, else left (+1 here)."""
	if 'side' in st:
		return st['side']
	d = (ph.p[0] - ph.p0[0], ph.p[2] - ph.p0[2])
	r = norm2(*d)
	s = ph.hspeed()
	vhat = (ph.v[0] / s, ph.v[2] / s)
	cross = (d[0] / r) * vhat[1] - (d[1] / r) * vhat[0] if r > 1e-9 else 0.0
	if abs(cross) > 1e-3:
		st['side'] = 1.0 if cross >= 0 else -1.0
	else:
		lean = wrap(yaw + key_offset(keys) - math.atan2(vhat[0], vhat[1]))
		st['side'] = (1.0 if lean < 0 else -1.0) if abs(lean) > 1e-3 else 1.0
	return st['side']


def pol_greedy_hyst(ph, yaw, prev_yaw, keys, tick, st):
	"""Dead-band-aware greedy: keep the latched direction while it is allowed and the optimum sits
	inside the dead band; otherwise jump to the best reachable direction (the optimum or a band edge)."""
	side = frozen_side(ph, yaw, keys, st)
	cand = key_vector(yaw, keys)
	q = predict(ph, cand, st.get('n', 1))   # q.a = latched direction for the next tick if nothing changes
	am = norm2(q.a[0], q.a[2])
	a_l = (q.a[0] / am, q.a[2] / am)
	d = (q.p[0] - q.p0[0], q.p[2] - q.p0[2])
	s = q.hspeed()
	vhat = (q.v[0] / s, q.v[2] / s)
	opt = best_allowed(d, vhat, side=side)
	cands = []
	# Keep: command exactly the same yaw as last tick.
	g_keep, ok = gain(q, a_l)
	cands.append((g_keep, yaw))
	# Jump to the optimum if it is certainly outside the band.
	if max(abs(opt[0] - a_l[0]), abs(opt[1] - a_l[1])) >= BAND + BAND_MARGIN:
		g, _ = gain(q, opt)
		cands.append((g, wrap(math.atan2(opt[0], opt[1]) - key_offset(keys))))
	# Jump to a band edge; an edge inside the forbidden cone only scores the 0.1 control term.
	for e in band_edges((a_l[0], 0.0, a_l[1]), keys):
		a = (math.sin(e), math.cos(e))
		g, ok = gain(q, a)
		cands.append((g, wrap(e - key_offset(keys))))
	g_best, y_best = max(cands, key=lambda t: t[0])
	st['last_gain'] = g_best
	return y_best


POLICIES = (
	("straight", pol_straight),
	("oldbot", pol_oldbot),
	("greedy_naive", pol_greedy_naive),
	("greedy_hyst", pol_greedy_hyst),
)

REFERENCE_TAKEOFF = 9.282
REFERENCE_SECONDS = 6.0
REFERENCE_KEYS = frozenset("W")


def parse_keys(text):
	keys = set()
	for ch in text.upper():
		if ch in "WASD":
			keys.add(ch)
		elif ch in "+, ":
			continue
		else:
			raise ValueError("unknown key %r (use W, A, S, D)" % ch)
	if not keys:
		raise ValueError("no movement key given")
	return frozenset(keys)


def reference_line(lockstep=1):
	"""The fixed reference jump: sprint takeoff 9.282 m/s, heading 0, keys W, 6 s, greedy_hyst."""
	peak, ph, lost = run(pol_greedy_hyst, REFERENCE_KEYS, REFERENCE_SECONDS,
		v0=REFERENCE_TAKEOFF, yaw0=0.0, lockstep=lockstep)
	return "reference sprint W N=%d: peak=%.4f kicks=%d/%d" % (lockstep, peak, ph.pushes, ph.steps)


def main(argv=None):
	parser = argparse.ArgumentParser(description="Strafe policy simulator on the engine's airborne model.")
	parser.add_argument("--takeoff", type=float, default=REFERENCE_TAKEOFF,
		help="ground speed on the jump tick, m/s (default 9.282, sprint)")
	parser.add_argument("--seconds", type=float, default=REFERENCE_SECONDS, help="fall length, s (default 6.0)")
	parser.add_argument("--heading", type=float, default=0.0, help="takeoff camera yaw, degrees (default 0)")
	parser.add_argument("--keys", default="W", help="held movement keys, letters among W A S D (default W)")
	parser.add_argument("--lockstep", type=int, default=1,
		help="physics steps per tick: the direction is held for N steps and the bot runs every N steps")
	parser.add_argument("--reference", action="store_true",
		help="print the fixed reference line (takeoff 9.282, heading 0, keys W, 6 s) and exit")
	args = parser.parse_args(argv)
	if args.lockstep < 1:
		parser.error("--lockstep must be at least 1")
	if args.reference:
		print(reference_line(args.lockstep))
		return 0
	try:
		keys = parse_keys(args.keys)
	except ValueError as error:
		parser.error(str(error))
	yaw0 = math.radians(args.heading)
	print("takeoff %.3f m/s, %.2f s, heading %.1f deg, keys %s, lockstep %d" % (
		args.takeoff, args.seconds, args.heading, "+".join(sorted(keys)), args.lockstep))
	for name, policy in POLICIES:
		peak, ph, lost = run(policy, keys, args.seconds, v0=args.takeoff, yaw0=yaw0, lockstep=args.lockstep)
		print("%-13s peak=%.4f final=%.4f kicks=%d/%d brakes=%d" % (
			name, peak, ph.hspeed(), ph.pushes, ph.steps, ph.brakes))
	return 0


if __name__ == "__main__":
	sys.exit(main())
