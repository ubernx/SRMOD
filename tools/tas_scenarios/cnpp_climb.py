"""CNPP pipe climb (cnppmain2 on cnppclimbstart): the editor's prediction against its live runs and the true run.

Kept acceptance scenario of the spec (section 6; section 11 has
the measured results). It began as the repro scenario of 2026-12-11 (P1). Fixture folder (only read):
~/SRMOD-DEVELOPMENT/save_backups/2026-12-11_cnppclimb: cnppclimbstart.sav (the user's save, renamed from
cnppstart.sav: an OLDER, different cnppstart.sav exists elsewhere and is never loaded here) and cnppmain2.ltx (the user's
script, save_name = cnppclimbstart).

The script is installed byte-exact as <APPDATA>/tas_scripts/tas_test_cnppclimb.ltx (its path cache removed first), the save
as the private save cnppclimbstart (a copy of the fixture), the foreign level scripts of l12_stancia are switched off, the
private <user>_quicksave / _autosave / all saves are moved aside and put back. Console values: entry_credit.USER_VALUES with
the script's start_env on top (tas_lockstep 1, tas_grenade_stable 1, tas_ghost_bullets 1, ...), tas_event_log 1,
tas_test_nohit 0 (the user's configuration: NPC bullets pass through by tas_ghost_bullets).

Ticks: the event lines are mapped to the path tick by g= as pri_nade's canon() does (a live line of the frame's early phases
carries the st of the tick before). The frozen 'grenade fake take' line and the 'grenade item test' lines carry the path tick.

Steps (CLIMB_STEPS, comma list, default "ed,th,s0,sk,sh"):
	ed   one editor game: open (the editor boots the live save through its in-place hard reload, tas_hr_<key>, which is
	     copied out as hr.sav), seek to the end, dump, hash, notices, projectiles, samples, the prediction's trace; then
	     CLIMB_REAL Verify live runs at the real pace and CLIMB_PASS live runs at the pass pace, each with the editor's view
	     dumped while it runs, dump, notices and its live trace; then the project is saved (tas_editor_verify_on_save 0,
	     tas_editor_save) and copied out as project.ltx. Checks E1 to E8 of the spec (section 6):
	     E1 the frozen 'nade item' lines (tick 0 to the throw) against every live run's by path tick and item id: act, proc,
	        hud, xf (exact on pass-pace runs; on real-pace runs the classes '-', 1, more than 1: xf counts the ticks since the
	        item's last draw, so '1' against 'more than 1' means the real pace ran ticks without a rendered frame: reported;
	        '-' against a draw fails, strict on purpose, see spec section 11), the cadence ((next - due) / 10 + 1 ticks) and
	        moved where the frozen line reads sure=1. The sure=0 lines are listed with live's moved.
	     E2 the take's place: place=origin needs live's take at live's own actor= place and at the frozen place as printed;
	        place=hand with clock=1 needs live's take away from live's actor= place and within kNadeHandMargin (0.624 m) plus
	        two ticks of the frozen speed of the frozen place; hand_alt is reported.
	     E3 the 'nade sched' lines by path tick, d, interval and hand.
	     E4 fuse, explosion, blast and hit on the same path ticks; e=, dirc=, in=, hdir= and the health after the hit.
	     E5 one 'launch end' line in the prediction and in every live run, own=1 own_steps=31, on the same path tick;
	        live's world= is printed.
	     E6 the prediction's trace equals every live trace over all records.
	     E7 every Verify reads VERIFIED with verify_blast=0; the prediction has no not-predicted notice (bit 25), no
	        unvouched tick, a certain boom mark and an 'exact' hit mark. Each live run logs 'live camera first person' and
	        its view dump reads hud_hidden=0 (else it is reported and its verdict not judged); a real-pace run whose f= less
	        g= falls is reported and its verdict not judged. That gate never fires: every tick of a Ticks batch steps the
	        frame counter and the batch renders once after it, so f= less g= stays constant over a batch and cannot show
	        ticks without a rendered frame (xf above 1 shows them); every real run is judged.
	     E8 (informational) the place at path tick 600: on the pipe when y > 2.5 there and the actor is on the ground
	        (air 0) above y 2.5 on some tick of 575..608. Fails only when the worlds (prediction, live runs) disagree.
	th   true runs: the project saved by step ed (its project.ltx) with the editor's hard-reload save (hr.sav installed as
	     tas_test_cnpphr), CLIMB_TRUE menu loads in one process, each with tas_trace. Per load: the trace equals the
	     prediction over all its records; no '! start' line; the run check reads "equal to the editor's path"; the
	     'launch end' line as E5 (world= printed: the first load of a process shows more foreign steps); E1 to E4 against
	     the prediction (pred.txt of step ed); E8's numbers. The acceptance needs two processes: run the step twice with
	     another CLIMB_TAG (CLIMB_TAG=a CLIMB_STEPS=th, then CLIMB_TAG=b CLIMB_STEPS=th; both read <out>/ed, or
	     CLIMB_ED=<folder>).
	thz  the same true runs of the sh variant CLIMB_SH_SAVE (default z4) from the project and hr.sav step sh saved
	     (<out>/sh/project_<v>.ltx, hr.sav; step ed's hr.sav when sh kept none), against that variant's prediction (revision 4 review ruling 1).
	     A variant's prediction can stop at a stall horizon (z4: the actor rests before the last zone): its project has no
	     finish, the run check then reads "not checked" and the traces are compared over the true run's records.
	s0   tas_grenade_stable 0: a fresh prediction and CLIMB_S0_PASS (2) live pass runs. E1 to E3 and E4's ticks hold (the
	     blast's fields are random with the switch 0: printed);
	     every 'launch end' line reads own=0 with world= 31 or more (31 in the prediction); live's stop tick and its distance
	     from the hit are printed (530 or 532 expected, not judged); the live traces equal step ed's first pass trace through
	     record 506 (skipped with a note when <out>/ed is missing); no Verify verdict is judged.
	sk   from a prediction: seeks to 0, 150, 196, 197, 198, 199, 230, 300, 520 (each followed by a seek to the end) and to the
	     end, a re-run from tick 0 (tas_editor_reset), an edit (tas_editor_item_add 0 +crouch) and its undo: every hash but
	     the edit's equals the prediction's, no 'checkpoint mismatch', no 're-run differs'.
	sh   the draw and the take's phase: variants of the script, each a fresh prediction and one live pass run: 'waitPH(k);'
	     before the nade cell (n1, n2, n3) and before the +zoom cell (z1, z2, z3, z4, z8). E1 and E2 judged on each; the
	     tick the item first reads act=1, the first hud=1 xf=1 line, the take's tick and place frozen and live, and the
	     explosion ticks frozen and live are printed; a hand_alt take is reported with its 'grenade item test' lines. Over
	     the unchanged script (step ed's prediction and first pass run) and the variants one take reads place=origin and one
	     place=hand, each proven by live. The variant CLIMB_SH_SAVE (default z4, run last) is saved (project_<v>.ltx) with
	     the game's hard-reload save (hr.sav) for step thz.
	tr   (tool, not judged) CLIMB_TRUE menu loads of cnppclimbstart in one game (not a level entry: the cells run without a
	     reload), each with tas_trace.
	cd   (tool, not judged) contact dump: CLIMB_TRUE true runs of cnppclimbstart (CLIMB_CD_SAVE=hr: of the editor's dead save)
	     with "tas_editor_dev contactdump 1 <from> <to>" (CLIMB_CD_FROM/TO, absolute g_tas_tick; default the whole run).

Environment: TAS_GAME_ROOT, TAS_USER_APPDATA, CLIMB_STEPS, CLIMB_OUT (default intermediate/tas_tests/cnpp_climb), CLIMB_REAL (3),
CLIMB_PASS (2), CLIMB_TRUE (4), CLIMB_S0_PASS (2), CLIMB_SAMPLES (700), CLIMB_TAG (a prefix of the game labels), CLIMB_ED (the
folder of step ed that th, s0 and sh read; default <out>/ed), CLIMB_SH (the variants of sh, default n1,n2,n3,z1,z2,z3,z8,z4),
CLIMB_SH_SAVE (z4), CLIMB_CFG (comma list k=v: extra console values), CLIMB_ANALYZE (1: no game runs, the checks read what a
former run left in <out>). Writes <out>/<label>/game.log, <section>.txt per section,
trace_<trace>.txt per trace, project.ltx / project_<v>.ltx and hr.sav where a step keeps them, and checks.txt (the step's
check lines).

Results (2026-12-12, T3 of the design; xrGame of e4e0c2d4): see section 11 of the spec. In short: the prediction equals every
live and true run over all records; the take reads place=origin on 198; explosion 507, hit 508, launch end 538 everywhere;
with the 31-step launch the unchanged script no longer climbs the pipe (in every world alike).
"""
import os
import re
import shutil
import tempfile

NAME = "cnpp_climb"
ORDER = 999

KEY = "tas_test_cnppclimb"
HR_KEY = "tas_test_cnpphr"
FIXTURES = os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-11_cnppclimb")
SAVE = "cnppclimbstart"
SCRIPT = "cnppmain2.ltx"
LEVEL = "l12_stancia"
SEC_LINE = re.compile(r"^\[tas_test\] climb sec (\S+) (begin|end)")

HAND_MARGIN = 0.624					# kNadeHandMargin (core/TasEdBlastBand.h)
TAKE_LOG = re.compile(r"^\[tas_editor\] grenade fake take tick=(\d+) item=(\d+) pos=(\S+ \S+ \S+) speed=(\S+) margin=(\S+) place=(\S+) "
	r"item_sched=(\d) moved=(\d) cand=(\d+) clock=(\d)")
ITEM_TEST = re.compile(r"^\[tas_editor\] grenade item test tick=(\d+) item=(\d+) phase=(\S) .* res=(\d) cand=(\d+)$")
ITEM_CLOCK = re.compile(r"^\[tas_editor\] grenade item clock tick=\d+ item=\d+ due=")
VIEW_DUMP = re.compile(r"^\[tas_editor\] view cam=(\S+) camera_set=(\d) hud_hidden=(\d)")
VBLAST_LINE = re.compile(r"^\[tas_editor\] verify_blast=(\d) ")
LIVE_CAM = "[tas_editor] live camera first person"
RUN_CHECK = re.compile(r"^(?:\[tas_replayer\] |! )run check(?! hud)")
START_BANG = re.compile(r"^! start")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})")
NADE_HIT = re.compile(r"health (\S+) -> (\S+) .*hdir=([0-9A-F]{4})")
NOTICE_BLAST = 1 << 30
NOTICE_NOT_PREDICTED = 1 << 25
FRESH_MARK = "[tas_test] climb fresh"
SEEKS = (0, 150, 196, 197, 198, 199, 230, 300, 520)
SH_DEFAULT = "n1,n2,n3,z1,z2,z3,z8,z4"


def env_list(name, default=""):
	return [v.strip() for v in os.environ.get(name, default).split(",") if v.strip()]


def start_env(text):
	"""The script's start_env as console values (on/off -> 1/0; '-' and ui_aspect left out)."""
	m = re.search(r"^\s*start_env\s*=\s*(.*?)\s*$", text, re.M)
	out = {}
	if not m:
		return out
	for kv in m.group(1).split():
		if "=" not in kv:
			continue
		k, v = kv.split("=", 1)
		if v == "-" or k == "ui_aspect":
			continue
		out[k] = {"on": "1", "off": "0"}.get(v, v)
	return out


def cells_of(text):
	"""The cells of a script (the [script_event] part) as a list of tokens, for comparing a saved project with the fixture."""
	m = re.search(r"\[script_event\](.*?)(?:^\[editor\]|\Z)", text, re.S | re.M)
	body = m.group(1) if m else ""
	return [t.strip() for t in re.split(r"[;\n]", body) if t.strip()]


def variant_text(text, v):
	"""sh: 'waitPH(k);' before the nade cell (n<k>) or the +zoom cell (z<k>)."""
	k = int(v[1:])
	if v[0] == "n":
		return text.replace(" nade;", " waitPH(%d); nade;" % k, 1)
	return text.replace("+zoom;", "waitPH(%d);+zoom;" % k, 1)


# ------------------------------------------------------------------------------------------------------------ reading a game
class World(object):
	"""What one world (w=fz, lv or tr) of one section shows of the grenade: its first program's events by path tick."""

	def __init__(self, pn, sec, w, pace):
		self.sec, self.w, self.pace = sec, w, pace
		self.events, prev = [], None
		for e in pn.canon(sec, w):
			if e.kind == "cond":
				if prev is not None and e.st + 50 < prev:
					break
				prev = e.st
			self.events.append(e)
		self.items = {}
		for e in self.events:
			if e.kind == "nade" and e.sub == "item" and e.tick is not None:
				key = (e.tick, e.f.get("id"))
				if key in self.items:
					continue
				try:
					cad = (int(e.f["next"]) - int(e.f["due"])) // 10 + 1
				except (KeyError, ValueError):
					cad = None
				self.items[key] = {"tick": e.tick, "id": e.f.get("id"), "act": e.f.get("act"), "proc": e.f.get("proc"), "hud": e.f.get("hud"),
					"xf": e.f.get("xf"), "cad": cad, "moved": e.f.get("moved"), "sure": e.f.get("sure"), "cand": e.f.get("cand"),
					"clock": e.f.get("clock"), "d": e.f.get("d"), "pos": e.f.get("pos"), "g": e.g}
		self.nade = [(e.tick, e.sub, e) for e in self.events if e.kind == "nade" and e.sub != "item"]
		self.launch = [(e.tick, e.f.get("own"), e.f.get("world"), e.f.get("own_steps")) for e in self.events if e.kind == "launch"]
		# f= less g= over the run's lines: rises = frames without a tick; falls never occur (a batch of ticks steps dwFrame on
		# every tick and renders once, so f= less g= stays constant over it); ticks without a rendered frame show as xf above 1
		self.falls, self.rises, last = [], [], None
		for e in self.events:
			if e.frame is None or getattr(e, "g", None) is None:
				continue
			d = e.frame - e.g
			if last is not None and d < last:
				self.falls.append((e.tick, last, d))
			if last is not None and d > last:
				self.rises.append(e.g)
			last = d

	def first(self, sub, pred=None):
		for t, s_, e in self.nade:
			if s_ == sub and (pred is None or pred(e)):
				return t, e
		return None, None

	def take(self):
		t, e = self.first("take")
		if e is None:
			return None
		return {"tick": t, "item": e.f.get("item"), "pos": " ".join(e.f.get("pos", "").split()[:3]), "actor": " ".join(e.f.get("actor", "").split()[:3]),
			"vel": e.vec("vel"), "g": e.g}

	def scheds(self):
		return [(t, e.f.get("d"), int(e.f.get("next", "0")) - int(e.f.get("due", "0")), e.f.get("hand")) for t, s_, e in self.nade if s_ == "sched"]

	def boom(self):
		"""(fuse, explode, blast, hit ticks, the blast's e/dirc/in, the hit's hdir and health after)."""
		ft, _ = self.first("fuse")
		et, _ = self.first("explode")
		bt, be = self.first("blast", lambda e: e.f.get("obj") == "actor")
		ht, he = self.first("hit")
		hm = NADE_HIT.search(he.body) if he is not None else None
		return {"fuse": ft, "explode": et, "blast": bt, "hit": ht, "e": be.f.get("e") if be else None, "dirc": be.f.get("dirc") if be else None,
			"in": be.f.get("in") if be else None, "hdir": hm.group(3) if hm else None, "health": hm.group(2) if hm else None}


def frozen_take(sec):
	"""The prediction's first 'grenade fake take' line: dict, or None."""
	for l in sec.lines:
		m = TAKE_LOG.match(l)
		if m:
			g = m.groups()
			return {"tick": int(g[0]), "item": g[1], "pos": g[2], "speed": float(g[3]), "margin": float(g[4]), "place": g[5],
				"item_sched": g[6], "moved": g[7], "cand": g[8], "clock": g[9], "line": l}
	return None


def item_tests(sec, lo, hi):
	"""The first prediction's 'grenade item test' lines of path ticks lo..hi (a repeated line ends the list)."""
	out = []
	for l in sec.lines:
		m = ITEM_TEST.match(l)
		if m and lo <= int(m.group(1)) <= hi:
			if l in out:
				break
			out.append(l)
	return out


def xf_class(x):
	if x is None or x == "-":
		return "-"
	return "1" if x == "1" else ">1"


def dist3(a, b):
	return sum((x - y) ** 2 for x, y in zip(a, b)) ** 0.5


def vec(s):
	try:
		return [float(x) for x in s.split()[:3]]
	except (AttributeError, ValueError):
		return None


# ------------------------------------------------------------------------------------------------------------ the checks
class Checks(object):
	def __init__(self, pn, out):
		self.pn, self.out, self.list, self.text = pn, out, [], []

	def note(self, t):
		self.text.append("NOTE " + t)
		print("NOTE %s: %s" % (NAME, t), flush=True)

	def check(self, ok, t):
		self.list.append((bool(ok), "%s %s" % (NAME, t)))
		self.text.append(("PASS " if ok else "FAIL ") + t)
		print("%s %s %s" % ("PASS" if ok else "FAIL", NAME, t), flush=True)
		return ok

	def write(self, label):
		gdir = os.path.join(self.out, label)
		os.makedirs(gdir, exist_ok=True)
		with open(os.path.join(gdir, "checks.txt"), "a", encoding="utf-8") as f:
			f.write("\n".join(self.text) + "\n")
		self.text = []

	# E1
	def e1(self, tag, fz, lv, throw, judge=True):
		"""The frozen 'nade item' lines against one other world's. Returns (ok, the sure=0 list)."""
		diffs, contra, unsure, extra_frames = [], [], [], []
		keys = sorted(k for k in set(fz.items) | set(lv.items) if k[0] <= throw)
		real = lv.pace == "real"
		for k in keys:
			a, b = fz.items.get(k), lv.items.get(k)
			if not a or not b:
				diffs.append((k[0], k[1], "missing frozen" if not a else "missing " + lv.w))
				continue
			for f in ("id", "act", "proc", "hud", "cad"):
				if a[f] != b[f]:
					diffs.append((k[0], f, a[f], b[f]))
			if real:
				ca, cb = xf_class(a["xf"]), xf_class(b["xf"])
				if ca != cb:
					# '1' against 'more than 1': xf counts the ticks since the item's last draw, so the real pace ran ticks
					# without a rendered frame before this update: reported. '-' against a draw fails (strict on purpose).
					if "-" not in (ca, cb):
						extra_frames.append((k[0], a["xf"], b["xf"]))
					else:
						diffs.append((k[0], "xf", a["xf"], b["xf"]))
			elif a["xf"] != b["xf"]:
				diffs.append((k[0], "xf", a["xf"], b["xf"]))
			if a["sure"] == "1" and a["moved"] != b["moved"]:
				contra.append((k[0], a["moved"], b["moved"]))
			if a["sure"] == "0":
				unsure.append((k[0], a["moved"], b["moved"]))
		ok = bool(keys) and not diffs and not contra
		text = "%s E1 nade item lines (path 0..%d, %d keys): %s; sure=1 contradictions %s; sure=0 lines %d (tick, frozen moved, %s moved) %s%s" % (
			tag, throw, len(keys), ("differences %d %s" % (len(diffs), diffs[:6])) if diffs else "equal", contra or "none", len(unsure), lv.w, unsure,
			(" ; xf 1 against more than 1: ticks without a rendered frame (reported) %d %s" % (len(extra_frames), extra_frames[:6])) if extra_frames else "")
		if judge:
			self.check(ok, text)
		else:
			self.note("(not judged) " + text)
		return ok, unsure

	# E2
	def e2(self, tag, ft, lt, judge=True):
		"""The take's place rule: ft the frozen take log line, lt live's take (World.take())."""
		if not ft or not lt:
			return self.check(False, "%s E2 take: frozen %s live %s" % (tag, ft and ft["line"], lt))
		at_origin = lt["pos"] == lt["actor"]
		lpos, fpos = vec(lt["pos"]), vec(ft["pos"])
		d = dist3(lpos, fpos) if (lpos and fpos) else None
		limit = HAND_MARGIN + 2 * ft["speed"] * 0.01
		base = "%s E2 take frozen tick %d place=%s item_sched=%s moved=%s cand=%s clock=%s pos %s; %s tick %d pos %s actor %s (%s; %.4f m from the frozen place)" % (
			tag, ft["tick"], ft["place"], ft["item_sched"], ft["moved"], ft["cand"], ft["clock"], ft["pos"], "live" if not tag.endswith("tr") else "true",
			lt["tick"], lt["pos"], lt["actor"], "at its origin" if at_origin else "in the hand", d if d is not None else -1)
		if ft["place"] == "origin":
			ok = lt["tick"] == ft["tick"] and at_origin and lt["pos"] == ft["pos"]
		elif ft["place"] == "hand" and ft["clock"] == "1":
			ok = lt["tick"] == ft["tick"] and not at_origin and d is not None and d <= limit
			base += "; limit %.4f m" % limit
		else:
			self.note(base + " (hand_alt or an uncertain clock: reported)")
			return True
		return self.check(ok, base) if judge else (self.note("(not judged) " + base) or True)

	# E3
	def e3(self, tag, fz, lv, judge=True):
		a, b = fz.scheds(), lv.scheds()
		first = next((i for i in range(max(len(a), len(b))) if (a[i] if i < len(a) else None) != (b[i] if i < len(b) else None)), None)
		text = "%s E3 nade sched lines (tick, d, interval, hand): %d frozen, %d %s; %s" % (tag, len(a), len(b), lv.w, "equal" if first is None else
			"first difference #%d frozen %s %s %s" % (first, a[first] if first < len(a) else None, lv.w, b[first] if first < len(b) else None))
		ok = bool(a) and first is None
		return self.check(ok, text) if judge else (self.note("(not judged) " + text) or ok)

	# E4
	def e4(self, tag, fz, lv, judge=True, ticks_only=False):
		"""ticks_only (the switch 0, step s0): the blast is random there, only the ticks are judged."""
		a, b = fz.boom(), lv.boom()
		keys = ("fuse", "explode", "blast", "hit") if ticks_only else ("fuse", "explode", "blast", "hit", "e", "dirc", "in", "hdir", "health")
		d = [k for k in keys if a[k] != b[k]]
		text = "%s E4 fuse/explode/blast/hit frozen %s/%s/%s/%s %s %s/%s/%s/%s; e=%s dirc=%s in=%s hdir=%s health %s; differing %s" % (tag, a["fuse"],
			a["explode"], a["blast"], a["hit"], lv.w, b["fuse"], b["explode"], b["blast"], b["hit"], a["e"], a["dirc"], a["in"], a["hdir"], a["health"],
			[(k, a[k], b[k]) for k in d] or "none")
		ok = a["explode"] is not None and not d
		return self.check(ok, text) if judge else (self.note("(not judged) " + text) or ok)

	# E5
	def e5(self, tag, fz, lv, own="1"):
		a, b = fz.launch, lv.launch
		want = (lambda x: x[1] == "1" and x[3] == "31") if own == "1" else (lambda x: x[1] == "0" and x[3] == "-" and int(x[2] or 0) >= 31)
		ok = len(a) == 1 and len(b) == 1 and want(a[0]) and want(b[0]) and (own != "1" or a[0][0] == b[0][0])
		if own == "1":
			ok = ok and a[0][2] == "31"
		return self.check(ok, "%s E5 launch end frozen %s %s %s (tick, own, world, own_steps)" % (tag, a, lv.w, b))

	# E6
	def e6(self, tag, ptrace, ltrace, stall=False):
		"""stall: the prediction stops at a stall horizon (no finish): a true run stopped by the scenario is compared over its own
		records."""
		pn = self.pn
		if not (ptrace and ptrace.exists and ltrace and ltrace.exists):
			return self.check(False, "%s E6 trace missing (prediction %s, other %s)" % (tag, bool(ptrace and ptrace.exists), bool(ltrace and ltrace.exists)))
		last = max(ptrace.rows)
		if stall:
			last = min(last, max(ltrace.rows))
		d = pn.trace_first_diff(ptrace, ltrace, 0, last)
		missing = [t for t in range(0, last + 1) if t not in ltrace.rows]
		ok = d["first"] is None and not missing
		return self.check(ok, "%s E6 trace against the prediction over %d records (prediction footer %s, other footer %s, other records %d): first difference %s %s, "
			"max pos %.4f vel %.4f%s" % (tag, last + 1, ptrace.footer, ltrace.footer, len(ltrace.rows), d["first"], d["fields"][:4], d["pos_max"], d["vel_max"],
			(", missing records %s" % missing[:3]) if missing else ""))

	# E8
	def e8(self, tag, trace):
		if not (trace and trace.exists and trace.rows.get(600)):
			self.note("%s E8 no sample at 600" % tag)
			return None
		r = trace.rows[600]
		y = r["pos"][1]
		ground = [t for t in range(575, 609) if trace.rows.get(t) and trace.rows[t]["air"] == 0 and trace.rows[t]["pos"][1] > 2.5]
		on = y > 2.5 and bool(ground)
		self.note("%s E8 at 600 pos %.4f %.4f %.4f air %d; on the ground above y 2.5 in 575..608 on %d ticks%s: %s" % (tag, r["pos"][0], y, r["pos"][2], r["air"],
			len(ground), (" (%d..%d)" % (ground[0], ground[-1])) if ground else "", "ON THE PIPE" if on else "not on the pipe"))
		return on


def run(h, options):
	steps = env_list("CLIMB_STEPS", "ed,th,s0,sk,sh")
	out = os.environ.get("CLIMB_OUT") or os.path.join(h.OUT_DIR, "cnpp_climb")
	os.makedirs(out, exist_ok=True)
	n_real = int(os.environ.get("CLIMB_REAL", "3"))
	n_pass = int(os.environ.get("CLIMB_PASS", "2"))
	n_true = int(os.environ.get("CLIMB_TRUE", "4"))
	n_s0 = int(os.environ.get("CLIMB_S0_PASS", "2"))
	n_samples = int(os.environ.get("CLIMB_SAMPLES", "700"))
	tag = os.environ.get("CLIMB_TAG", "")
	ed_dir = os.environ.get("CLIMB_ED") or os.path.join(out, "ed")
	sh_list = env_list("CLIMB_SH", SH_DEFAULT)
	sh_save = os.environ.get("CLIMB_SH_SAVE", "z4")
	extra_cfg = dict(kv.split("=", 1) for kv in env_list("CLIMB_CFG") if "=" in kv)
	ec = h.scenario_helper("entry_credit")
	pn = h.scenario_helper("pri_nade")
	C = Checks(pn, out)

	text = h.read_text(os.path.join(FIXTURES, SCRIPT))
	if "save_name = %s" % SAVE not in text:
		return [(False, "%s: the fixture script does not name save %s" % (NAME, SAVE))]
	values = dict(ec.USER_VALUES)
	values.update(start_env(text))
	values.update({"tas_event_log": "1", "tas_test_nohit": "0"})
	values.update(extra_cfg)

	print("NOTE %s: out %s steps %s real %d pass %d true %d; values %s" % (NAME, out, ",".join(steps), n_real, n_pass, n_true,
		" ".join("%s=%s" % kv for kv in sorted(values.items()))), flush=True)

	# CLIMB_ANALYZE=1: no game runs; the checks read the folders a former run left in <out>
	offline = os.environ.get("CLIMB_ANALYZE", "") == "1"
	saves = h.saves_dir()
	os.makedirs(saves, exist_ok=True)
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	tests_dir = os.path.join(h.APPDATA, "tas_tests")
	h.make_dirs(scripts_dir)
	user = os.environ.get("USERNAME", "").lower()
	private = [user + "_quicksave", user + "_autosave", "all"]
	aside = tempfile.mkdtemp(prefix="tas_climb_aside_")
	moved = []
	for name in ([] if offline else private):
		for ext in (".sav", ".dds"):
			p = os.path.join(saves, name + ext)
			if os.path.isfile(p):
				moved.append((os.path.join(aside, name + ext), p))
				shutil.move(p, os.path.join(aside, name + ext))
	if not offline:
		h.hide_level_scripts(LEVEL)
	installed = []

	def remove_saves(*names):
		for name in names:
			for ext in (".sav", ".dds"):
				p = os.path.join(saves, name + ext)
				if os.path.exists(p):
					os.remove(p)

	def clear():
		if offline:
			return
		for p in installed:
			if os.path.exists(p):
				os.remove(p)
		del installed[:]
		for ext in (".ltx.path", ".path", ".ltx.autosave"):
			p = os.path.join(scripts_dir, KEY + ext)
			if os.path.exists(p):
				os.remove(p)
		remove_saves(*(private + ["tas_hr_" + KEY, "tas_startworld_" + KEY, "tas_sr_" + KEY, HR_KEY, SAVE]))

	def install(extra_save=None, script=None, files=None):
		if offline:
			return
		clear()
		h.install_appdata_script(KEY + ".ltx", script or text)
		installed.append(os.path.join(scripts_dir, KEY + ".ltx"))
		src = os.path.join(FIXTURES, SAVE + ".sav")
		target = os.path.join(saves, SAVE + ".sav")
		shutil.copyfile(src, target)
		if target not in h._added_files:
			h._added_files.append(target)
		installed.append(target)
		if extra_save:
			target = os.path.join(saves, HR_KEY + ".sav")
			shutil.copyfile(extra_save, target)
			if target not in h._added_files:
				h._added_files.append(target)
			installed.append(target)
		for fname, ftext in (files or {}).items():
			p = os.path.join(tests_dir, fname)
			h.install_appdata_file(p, ftext)
			installed.append(p)

	def sec(n, body):
		return "@log climb sec %s begin\n@flush\n%s@log climb sec %s end\n@flush\n" % (n, body, n)

	def game(label, test_text, traces, timeout, on_line=None, values_over=None, keep=None):
		if offline:
			C.note("game %s: not run (CLIMB_ANALYZE=1)" % label)
			return None
		h.install_test("climb_" + label, test_text)
		vals = dict(values)
		vals.update(values_over or {})
		h.write_config(vals, "climb_" + label)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		for tr in traces:
			h.keep_trace(tr, "stale")
		r = h.run_game(timeout_s=timeout, on_line=on_line)
		gdir = os.path.join(out, label)
		os.makedirs(gdir, exist_ok=True)
		if r.log_copy and os.path.isfile(r.log_copy):
			shutil.copyfile(r.log_copy, os.path.join(gdir, "game.log"))
		problem = h.run_problem(r)
		C.note("game %s: %.1f s, problem: %s" % (label, r.seconds, problem or "none"))
		C.check(not problem, "game %s: %s" % (label, problem or "ended normally"))
		raw, cur = {}, None
		for l in r.log_lines:
			m = SEC_LINE.match(l)
			if m:
				cur = m.group(1) if m.group(2) == "begin" else None
				if cur:
					raw[cur] = []
				continue
			if cur:
				raw[cur].append(l)
		for sn, lines in raw.items():
			with open(os.path.join(gdir, sn + ".txt"), "w", encoding="utf-8") as f:
				f.write("\n".join(lines) + "\n")
		for tr in traces:
			kept = h.keep_trace(tr, NAME)
			if os.path.isfile(kept):
				shutil.move(kept, os.path.join(gdir, "trace_" + tr + ".txt"))
			else:
				C.note("game %s: no trace %s" % (label, tr))
		for src, name in (keep or []):
			if os.path.isfile(src):
				shutil.copyfile(src, os.path.join(gdir, name))
			else:
				C.note("game %s: nothing to keep at %s" % (label, src))
		return r

	def section(gdir, name, trace=None):
		p = os.path.join(gdir, name + ".txt")
		if not os.path.isfile(p):
			return None
		with open(p, "r", encoding="utf-8", errors="replace") as f:
			lines = f.read().splitlines()
		# sh: the prediction of a loaded variant runs again from tick 0 after the mark (the load re-simulates from a checkpoint)
		if FRESH_MARK in lines:
			lines = lines[len(lines) - lines[::-1].index(FRESH_MARK):]
		tp = os.path.join(gdir, "trace_" + trace + ".txt") if trace else None
		return pn.Section(name, lines, tp if (tp and os.path.isfile(tp)) else None)

	def throw_of(s_):
		g = [p for p in s_.projectiles if p["kind"] == "grenade"]
		return g[0]["index"] if g else 257

	def live_body(sn, tr, real):
		body = "tas_editor_verify_pace real\ntas_editor_verify\n" if real else "tas_editor_live pass\n"
		return body + ("@wait editor live\n@wait_frames 3\ntas_editor_view_dump\n@wait editor edit\n@wait_ms 500\n@wait editor edit\ntas_editor_dump\n"
			"tas_editor_notices\ntas_editor_projectiles live\ntas_editor_export_trace %s live\n@flush\n" % tr)

	def pred_body(tr, samples=True):
		body = "tas_editor_seek 640\n@wait editor edit\n@wait_ms 1000\n@wait editor edit\n"
		body += "tas_editor_dump\ntas_editor_hash\ntas_editor_notices\ntas_editor_projectiles\ntas_editor_stats jumps\n"
		if samples:
			body += "".join("tas_editor_sample %d\n" % i for i in range(n_samples))
		return body + "tas_editor_export_trace %s\n@flush\n" % tr

	def view_ok(s_):
		vd = [m for m in (VIEW_DUMP.match(l) for l in s_.lines) if m]
		cam = LIVE_CAM in s_.lines
		return cam and bool(vd) and vd[0].group(3) == "0", "live camera line %s, view dump %s" % (cam, vd[0].group(0)[13:] if vd else "none")

	verified = {}	# prefix -> the real runs whose Verify was judged and read a plain VERIFIED

	def judge_live(prefix, pred, lives, own="1", verify=True, trace_pred=None):
		"""E1 to E7 of one prediction against its live sections [(name, Section)]."""
		fz = World(pn, pred, "fz", "pred")
		thr = throw_of(pred)
		ft = frozen_take(pred)
		C.note("%s prediction: path %s; take %s; clock %s; throw %d" % (prefix, pred.path and pred.path[:3] + pred.path[6:], ft and ft["line"][13:],
			[l[13:] for l in pred.lines if ITEM_CLOCK.match(l)][:2], thr))
		sure = [v for v in fz.items.values() if v["tick"] <= thr]
		C.note("%s frozen nade item lines up to the throw: %d, sure=1 %d, sure=0 %d" % (prefix, len(sure), sum(1 for v in sure if v["sure"] == "1"),
			sum(1 for v in sure if v["sure"] == "0")))
		res = {}
		for n, s_ in lives:
			lv = World(pn, s_, "lv", "real" if n.startswith("real") else "pass")
			vok, vtext = view_ok(s_)
			one = not lv.falls  # the f-g gate: never false, f= less g= cannot show a batch of ticks (see World)
			judged = vok and (lv.pace == "pass" or one)
			tg = "%s %s" % (prefix, n)
			C.note("%s frames: f-g falls %d %s, rises %d; %s" % (tg, len(lv.falls), lv.falls[:3], len(lv.rises), vtext))
			if not vok:
				C.check(False, "%s E7 the live run is not in the editor's first-person view with the HUD: %s" % (tg, vtext))
			C.e1(tg, fz, lv, thr, judged)
			C.e2(tg, ft, lv.take(), judged)
			C.e3(tg, fz, lv, judged)
			C.e4(tg, fz, lv, judged, ticks_only=own == "0")
			if own is not None:
				C.e5(tg, fz, lv, own)
			if trace_pred is not None:
				C.e6(tg, trace_pred, s_.trace)
			if verify and n.startswith("real"):
				vb = [m.group(1) for m in (VBLAST_LINE.match(l) for l in s_.lines) if m]
				vtxt = "%s E7 Verify %s verify_blast=%s (f-g gate: %s)" % (tg, s_.verify, vb[-1] if vb else None, one)
				if one and vok:
					if C.check(s_.verify and s_.verify[0] == "VERIFIED" and vb and vb[-1] == "0", vtxt):
						verified.setdefault(prefix, []).append(n)
				else:
					C.note("(not judged) " + vtxt)
			res[n] = lv
		return fz, ft, res

	def pred_marks(prefix, pred):
		nots = pred.notices
		b25 = [(t, r[:80]) for t, b, u, r in nots if b & NOTICE_NOT_PREDICTED]
		boom = [(t, r) for t, b, u, r in nots if b & NOTICE_BLAST and "explodes" in r]
		hitm = [(t, r) for t, b, u, r in nots if b & NOTICE_BLAST and "hits the actor" in r]
		unv = pred.path[6] if pred.path else None
		ok = not b25 and unv == "-1" and pred.path[3] == "end" and boom and "about" not in boom[0][1] and hitm and "exact" in hitm[0][1]
		return C.check(ok, "%s E7 prediction: horizon %s unvouched_from %s; bit 25 %s; boom mark %s; hit mark %s" % (prefix, pred.path and pred.path[3], unv,
			b25 or "none", boom[:1], hitm[:1]))

	def true_lines(prefix, s_, pred, fz, ft, ptrace):
		"""One true load against the prediction (step th)."""
		tr = World(pn, s_, "tr", "true")
		thr = throw_of(pred)
		bang = [l for l in s_.lines if START_BANG.match(l)]
		rc = [l for l in s_.lines if RUN_CHECK.match(l)]
		C.check(not bang, "%s start check: %s" % (prefix, bang[:3] or "no '!' line"))
		stall = bool(pred.path) and pred.path[3] != "end"
		if stall:
			# a prediction without a finish (the sh variants stall at a zone the actor never reaches): the run check cannot check
			C.check(rc and all("the stored prediction has no finish" in l for l in rc), "%s run check (the prediction stops at horizon %s, no finish): %s" % (
				prefix, pred.path[3], rc or "none"))
		else:
			C.check(rc and all("equal to the editor's path" in l for l in rc), "%s run check: %s" % (prefix, rc or "none"))
		C.e1(prefix, fz, tr, thr)
		C.e2(prefix + " tr", ft, tr.take())
		C.e3(prefix, fz, tr)
		C.e4(prefix, fz, tr)
		C.e5(prefix, fz, tr)
		C.e6(prefix, ptrace, s_.trace, stall)
		C.note("%s frames: f-g falls %d rises %d" % (prefix, len(tr.falls), len(tr.rises)))
		return C.e8(prefix, s_.trace)

	try:
		# ---------------------------------------------------------------------------------------------------- ed
		if "ed" in steps:
			install()
			label = tag + "ed"
			gdir = os.path.join(out, label)
			os.makedirs(gdir, exist_ok=True)
			grabbed = {}

			def grab():
				p = os.path.join(saves, "tas_hr_" + KEY + ".sav")
				if os.path.isfile(p):
					shutil.copyfile(p, os.path.join(gdir, "hr.sav"))
					grabbed["hr"] = True
			traces = ["climb_pred"]
			t = "@log climb test begin\n@timeout 2400\n@wait_menu\n"
			body = ("tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\n@wait editor edit\n@log climb grab hr\n@flush\n"
				"@wait_ms 1500\n" % KEY)
			t += sec("pred", body + pred_body("climb_pred"))
			for kind, n in (("real", n_real), ("pass", n_pass)):
				for k in range(n):
					sn = "%s%d" % (kind, k)
					traces.append("climb_" + sn)
					t += sec(sn, live_body(sn, "climb_" + sn, kind == "real"))
			t += sec("save", "tas_editor_verify_on_save 0\ntas_editor_save\n@wait_frames 5\n@wait editor edit\n@wait_ms 1000\n@wait editor edit\n")
			t += "tas_editor_close discard\n@wait_menu\n@log climb test end\n@flush\nquit\n"
			game(label, t, traces, 2600, on_line={"[tas_test] climb grab hr": grab},
				keep=[(os.path.join(scripts_dir, KEY + ".ltx"), "project.ltx")])
			C.note("editor dead save grabbed: %s" % bool(grabbed.get("hr")))
			clear()
			pred = section(gdir, "pred", "climb_pred")
			lives = [(n, section(gdir, n, "climb_" + n)) for n in ["real%d" % k for k in range(n_real)] + ["pass%d" % k for k in range(n_pass)]]
			missing = [n for n, s_ in lives if not s_]
			lives = [(n, s_) for n, s_ in lives if s_]
			C.check(not missing, "ed: %d of %d live runs read (real x%d, pass x%d); missing %s" % (len(lives), n_real + n_pass, n_real, n_pass, missing))
			if not pred or not pred.path:
				C.check(False, "ed: no prediction")
			else:
				fz, ft, lvs = judge_live("ed", pred, lives, trace_pred=pred.trace)
				vr = verified.get("ed", [])
				C.check(len(vr) == n_real, "ed E7 %d of %d real runs judged with a plain VERIFIED: %s" % (len(vr), n_real, vr))
				pred_marks("ed", pred)
				C.check(ft and ft["place"] == "origin" and ft["clock"] == "1", "ed E2 the route's take reads place=origin clock=1: %s" % (ft and ft["line"][13:]))
				win = [l[13:] for l in item_tests(pred, 194, 198)]
				C.note("ed the take's window (grenade item test, 194..198):\n\t" + "\n\t".join(win))
				ons = [("pred", C.e8("ed pred", pred.trace))] + [(n, C.e8("ed " + n, s_.trace)) for n, s_ in lives]
				vals_ = set(v for n, v in ons if v is not None)
				C.check(len(vals_) == 1, "ed E8 the worlds agree about climbing: %s" % ons)
				proj = os.path.join(gdir, "project.ltx")
				if os.path.isfile(proj):
					ptext = h.read_text(proj)
					same = cells_of(ptext) == cells_of(text)
					keys = dict((m.group(1), m.group(2)) for m in re.finditer(r"^\s*(save_name|run_hash|start_env|verified_hash)\s*=\s*(.*?)\s*$", ptext, re.M))
					C.check("save_name = %s" % SAVE in ptext and same, "ed saved project: save_name %s, cells equal the fixture's %s; keys %s" % (keys.get("save_name"),
						same, keys))
				else:
					C.check(False, "ed: the project was not kept")
			C.write(label)

		# ---------------------------------------------------------------------------------------------------- true runs
		def true_game(label, save, extra_save=None, dump=None, script=None):
			install(extra_save, script)
			traces = []
			t = "@log climb test begin\n@timeout 1200\n@wait_menu\n"
			if dump:
				t += "tas_editor_dev contactdump 1 %d %d\n" % dump
			for i in range(n_true):
				sn = "true%d" % i
				tr = "climb_%s_%s" % (label, sn)
				traces.append(tr)
				body = ("disconnect\n@wait_menu\n" if i > 0 else "") + "tas_trace %s\n" % tr \
					+ "start server(%s/single/alife/load) client(localhost)\n@wait_script_start\n" % save \
					+ "@wait_ms 5000\n@actor\n@wait_ms 9000\n@actor\ntas_replayer_stop\n@wait_frames 10\n@actor\n@flush\n"
				t += sec(sn, body)
			t += "@log climb test end\n@flush\nquit\n"
			game(label, t, traces, 300 + 150 * n_true)
			clear()
			return [("true%d" % i, "climb_%s_true%d" % (label, i)) for i in range(n_true)]

		def th_step(label, src_dir, proj_name, pred_name, pred_trace):
			hr = os.path.join(src_dir, "hr.sav")
			if not os.path.isfile(hr) and os.path.isfile(os.path.join(ed_dir, "hr.sav")):
				# the hard-reload save of the same save and build (step ed's): the editor boots every variant from it
				C.note("%s: no hr.sav in %s, step ed's is used" % (label, src_dir))
				hr = os.path.join(ed_dir, "hr.sav")
			proj = os.path.join(src_dir, proj_name)
			pred = section(src_dir, pred_name, pred_trace)
			if not (os.path.isfile(hr) and os.path.isfile(proj) and pred):
				C.check(False, "%s: hr.sav %s, project %s, prediction %s in %s" % (label, os.path.isfile(hr), os.path.isfile(proj), bool(pred), src_dir))
				return
			ptext = h.read_text(proj)
			names = true_game(label, HR_KEY, extra_save=hr, script=ptext)
			gdir = os.path.join(out, label)
			fz = World(pn, pred, "fz", "pred")
			ft = frozen_take(pred)
			ons = []
			for sn, tr in names:
				s_ = section(gdir, sn, tr)
				if not s_:
					C.check(False, "%s %s: no section" % (label, sn))
					continue
				ons.append((sn, true_lines("%s %s" % (label, sn), s_, pred, fz, ft, pred.trace)))
				w = World(pn, s_, "tr", "true")
				C.note("%s %s launch end %s (tick, own, world, own_steps)" % (label, sn, w.launch))
			pon = C.e8(label + " pred", pred.trace)
			C.check(all(v == pon for n, v in ons), "%s E8 the true runs agree with the prediction about climbing: %s (prediction %s)" % (label, ons, pon))
			C.write(label)

		if "tr" in steps:
			true_game(tag + "tr", SAVE)
		if "th" in steps:
			th_step(tag + "th", ed_dir, "project.ltx", "pred", "climb_pred")
		if "thz" in steps:
			th_step(tag + "thz", os.path.join(out, "sh"), "project_%s.ltx" % sh_save, "%s_pred" % sh_save, "climb_sh_%s_pred" % sh_save)
		if "cd" in steps:
			a = int(os.environ.get("CLIMB_CD_FROM", "0"))
			b = int(os.environ.get("CLIMB_CD_TO", "1000000000"))
			if os.environ.get("CLIMB_CD_SAVE", "") == "hr":
				true_game(tag + "cd", HR_KEY, extra_save=os.path.join(ed_dir, "hr.sav"), dump=(a, b))
			else:
				true_game(tag + "cd", SAVE, dump=(a, b))

		# ---------------------------------------------------------------------------------------------------- s0
		if "s0" in steps:
			install()
			label = tag + "s0"
			gdir = os.path.join(out, label)
			traces = ["climb_s0_pred"]
			t = "@log climb test begin\n@timeout 2400\n@wait_menu\n"
			t += sec("pred", "tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\n@wait editor edit\n" % KEY + pred_body("climb_s0_pred", False))
			for k in range(n_s0):
				sn = "pass%d" % k
				traces.append("climb_s0_" + sn)
				t += sec(sn, live_body(sn, "climb_s0_" + sn, False))
			t += "tas_editor_close discard\n@wait_menu\n@log climb test end\n@flush\nquit\n"
			game(label, t, traces, 2000, values_over={"tas_grenade_stable": "0"})
			clear()
			pred = section(gdir, "pred", "climb_s0_pred")
			lives = [(n, section(gdir, n, "climb_s0_" + n)) for n in ["pass%d" % k for k in range(n_s0)]]
			missing = [n for n, s_ in lives if not s_]
			lives = [(n, s_) for n, s_ in lives if s_]
			C.check(not missing, "s0: %d of %d live runs read; missing %s" % (len(lives), n_s0, missing))
			if pred and pred.path:
				fz, ft, lvs = judge_live("s0", pred, lives, own="0", verify=False)
				C.note("s0 prediction launch end %s" % fz.launch)
				ref = section(ed_dir, "pass0", "climb_pass0")
				for n, s_ in lives:
					lv = lvs.get(n)
					hit = lv.boom()["hit"] if lv else None
					stop = lv.launch[0][0] if (lv and lv.launch) else None
					C.note("s0 %s live launch end %s; stop tick %s, hit %s, distance %s (530 or 532 expected, not judged)" % (n, lv and lv.launch, stop, hit,
						(stop - hit) if (stop is not None and hit is not None) else None))
					if ref and ref.trace and ref.trace.exists:
						d = pn.trace_first_diff(ref.trace, s_.trace, 0, 506)
						C.check(d and d["first"] is None and d["n"] == 507, "s0 %s live trace against step ed's pass0 through record 506: first difference %s %s (%d records)" % (
							n, d and d["first"], d and d["fields"][:3], d["n"] if d else 0))
					elif "ed" in steps:
						C.check(False, "s0 %s: step ed ran in this call but its live trace is missing (%s): no comparison through 506" % (n, ed_dir))
					else:
						C.note("s0 %s: step ed's live trace is missing (%s): the comparison through 506 is skipped" % (n, ed_dir))
					C.note("s0 %s Verify not judged: %s" % (n, s_.verify))
				C.check(fz.launch and fz.launch[0][2] == "31" and fz.launch[0][1] == "0", "s0 the prediction's launch end reads own=0 world=31: %s" % fz.launch)
			else:
				C.check(False, "s0: no prediction")
			C.write(label)

		# ---------------------------------------------------------------------------------------------------- sk
		if "sk" in steps:
			install()
			label = tag + "sk"
			gdir = os.path.join(out, label)
			end_wait = "@wait_frames 3\n@wait editor edit\n@wait_ms 500\n@wait editor edit\n"
			body = "tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\n@wait editor edit\ntas_editor_seek 100000\n%s" % (KEY, end_wait)
			body += "tas_editor_dump\ntas_editor_hash\n@log climb mark pred\n"
			for s in SEEKS:
				body += "tas_editor_seek %d\n%stas_editor_seek 100000\n%stas_editor_hash\n@log climb mark seek%d\n" % (s, end_wait, end_wait, s)
			body += "tas_editor_seek 100000\n%stas_editor_hash\n@log climb mark end\n" % end_wait
			body += "tas_editor_reset\n%stas_editor_seek 100000\n%stas_editor_hash\n@log climb mark reset\n" % (end_wait, end_wait)
			body += "tas_editor_item_add 0 +crouch\n%stas_editor_seek 100000\n%stas_editor_hash\n@log climb mark edit\n" % (end_wait, end_wait)
			body += "tas_editor_undo\n%stas_editor_seek 100000\n%stas_editor_hash\n@log climb mark undo\n" % (end_wait, end_wait)
			body += "tas_editor_checkpoints\ntas_editor_dump\n@flush\n"
			t = "@log climb test begin\n@timeout 2400\n@wait_menu\n" + sec("sk", body)
			t += "tas_editor_close discard\n@wait_menu\n@log climb test end\n@flush\nquit\n"
			game(label, t, [], 2400)
			clear()
			s_ = section(gdir, "sk")
			if s_:
				hashes, last = [], None
				for l in s_.lines:
					m = HASH_LINE.match(l)
					if m:
						last = (m.group(1), m.group(2))
						continue
					mm = re.match(r"^\[tas_test\] climb mark (\S+)$", l)
					if mm:
						hashes.append((mm.group(1), last))
						last = None
				base = hashes[0][1] if hashes else None
				wrong = [(k, v) for k, v in hashes if k != "edit" and v != base]
				edit = [v for k, v in hashes if k == "edit"]
				mism = [l for l in s_.lines if "checkpoint mismatch" in l]
				rerun = [l for l in s_.lines if "re-run differs" in l]
				C.check(base and len(hashes) == len(SEEKS) + 5 and not wrong and not mism and not rerun, "sk hashes %s; prediction %s; differing %s; edit %s; "
					"checkpoint mismatch %s; re-run differs %s" % (" ".join("%s=%s" % (k, v and v[1]) for k, v in hashes), base, wrong or "none", edit,
					mism[:2] or "none", rerun[:2] or "none"))
			else:
				C.check(False, "sk: no section")
			C.write(label)

		# ---------------------------------------------------------------------------------------------------- sh
		if "sh" in steps:
			order = [v for v in sh_list if v != sh_save] + ([sh_save] if sh_save in sh_list else [])
			files = dict(("climb_sh_%s.ltx" % v, variant_text(text, v)) for v in order)
			bad = [v for v in order if files["climb_sh_%s.ltx" % v] == text]
			if bad:
				C.check(False, "sh: the variants %s do not change the script" % bad)
			install(files=files)
			label = tag + "sh"
			gdir = os.path.join(out, label)
			traces = []
			t = "@log climb test begin\n@timeout 3300\n@wait_menu\n"
			first = True
			for v in order:
				tr = "climb_sh_%s_pred" % v
				traces.append(tr)
				body = ("tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\n@wait editor edit\n@log climb grab hr\n@flush\n@wait_ms 1500\n" % KEY
					if first else "")
				first = False
				body += "tas_editor_load_text climb_sh_%s.ltx\n@wait_frames 3\n@wait editor edit\n@wait_ms 1000\n@wait editor edit\n" % v
				body += "@log climb fresh\n@flush\ntas_editor_reset\n@wait_frames 3\n@wait editor edit\n@wait_ms 1000\n@wait editor edit\n"
				t += sec("%s_pred" % v, body + pred_body(tr, False))
				traces.append("climb_sh_%s_pass0" % v)
				t += sec("%s_pass0" % v, live_body("pass0", "climb_sh_%s_pass0" % v, False))
				if v == sh_save:
					t += sec("%s_save" % v, "tas_editor_verify_on_save 0\ntas_editor_save\n@wait_frames 5\n@wait editor edit\n@wait_ms 1000\n@wait editor edit\n")
			t += "tas_editor_close discard\n@wait_menu\n@log climb test end\n@flush\nquit\n"
			os.makedirs(gdir, exist_ok=True)

			def grab_sh():
				p = os.path.join(saves, "tas_hr_" + KEY + ".sav")
				if os.path.isfile(p):
					shutil.copyfile(p, os.path.join(gdir, "hr.sav"))
			game(label, t, traces, 3600, on_line={"[tas_test] climb grab hr": grab_sh},
				keep=[(os.path.join(scripts_dir, KEY + ".ltx"), "project_%s.ltx" % sh_save)])
			clear()
			places = []
			ref = section(ed_dir, "pred", "climb_pred")
			refl = section(ed_dir, "pass0", "climb_pass0")
			rows = [("base", ref, refl)] if (ref and refl) else []
			if not rows:
				C.note("sh: step ed's prediction or pass0 is missing in %s: the unchanged script is not counted" % ed_dir)
			for v in order:
				rows.append((v, section(gdir, "%s_pred" % v, "climb_sh_%s_pred" % v), section(gdir, "%s_pass0" % v, "climb_sh_%s_pass0" % v)))
			for v, p, l in rows:
				if not p or not l:
					C.check(False, "sh %s: sections missing" % v)
					continue
				fz = World(pn, p, "fz", "pred")
				lv = World(pn, l, "lv", "pass")
				thr = throw_of(p)
				ft = frozen_take(p)
				lt = lv.take()
				if v != "base":
					C.e1("sh %s pass0" % v, fz, lv, thr)
					C.e2("sh %s pass0" % v, ft, lt)
				act = min([k[0] for k, x in fz.items.items() if x["act"] == "1"] or [None]) if fz.items else None
				draw = min([k[0] for k, x in fz.items.items() if x["hud"] == "1" and x["xf"] == "1"] or [None]) if fz.items else None
				lact = min([k[0] for k, x in lv.items.items() if x["act"] == "1"] or [None]) if lv.items else None
				fb, lb = fz.boom(), lv.boom()
				at_origin = lt and lt["pos"] == lt["actor"]
				C.note("sh %s: active (first act=1 item line) frozen %s live %s; first hud=1 xf=1 %s; take frozen tick %s place=%s item_sched=%s clock=%s pos %s; live "
					"tick %s %s pos %s; explosion frozen %s live %s; fuse flag %s" % (v, act, lact, draw, ft and ft["tick"], ft and ft["place"], ft and ft["item_sched"],
					ft and ft["clock"], ft and ft["pos"], lt and lt["tick"], "at its origin" if at_origin else "in the hand", lt and lt["pos"], fb["explode"], lb["explode"],
					[x[3:] for x in pn.fuse_logs(p)][:1]))
				if ft and ft["place"] == "hand_alt":
					C.note("sh %s hand_alt: grenade item test lines %d..%d:\n\t%s" % (v, ft["tick"] - 4, ft["tick"], "\n\t".join(l[13:] for l in item_tests(p, ft["tick"] - 4, ft["tick"]))))
				if ft and lt:
					proven = (ft["place"] == "origin" and at_origin and lt["pos"] == ft["pos"]) or (ft["place"] == "hand" and not at_origin)
					places.append((v, ft["place"], proven))
			C.check(any(p == "origin" and ok for v, p, ok in places) and any(p == "hand" and ok for v, p, ok in places),
				"sh an origin take and a hand take, each proven by live: %s" % places)
			C.write(label)
	finally:
		clear()
		for target, path in moved:
			while path in h._added_files:
				h._added_files.remove(path)
			if os.path.exists(path):
				os.remove(path)
			shutil.move(target, path)
		shutil.rmtree(aside, ignore_errors=True)
	return C.list
