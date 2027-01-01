// Definitions of SrmEdCamera.h. No precompiled header.

#include <math.h>
#include <string.h>
#include <list>
#include "SrmEdCamera.h"

namespace srmd { namespace ed {

using namespace srmui;

namespace {

const float kRad = 0.017453292519943f;
// The lag looks back over 6 time constants (the rest is 0.25 %) at this many instants.
const int   kLagSamples = 96;
const float kLagReach = 6;
// Chase: what the actor looks at counts as if he walked there at this speed, so that the orbit has a direction, and
// changes it without a step, while he stands.
const float kChaseIdle = 0.1f;

inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
// Whole turns are taken off first, which is exact.
inline float Radians(float deg) { return (deg - 360.f * (float)(int)(deg / 360)) * kRad; }
inline float Dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline void  Cross3(const float a[3], const float b[3], float out[3])
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}
inline bool Unit3(float v[3])
{
	const float n = sqrtf(Dot3(v, v));
	if (!(n > 1e-6f)) return false;
	for (int i = 0; i < 3; ++i) v[i] /= n;
	return true;
}
inline void Direction(float yaw, float pitch, float out[3])
{
	const float y = Radians(yaw), p = Radians(pitch);
	out[0] = sinf(y) * cosf(p); out[1] = -sinf(p); out[2] = cosf(y) * cosf(p);
}

void Nothing(SEdCamOut& out)
{
	static const float origin[3] = { 0, 0, 0 };
	EdPoseFromAngles(origin, 0, 0, 0, kEdCameraFov, out.pose);
	out.pose.mask = 0;
	out.fov_y_deg = EdFovY(kEdCameraFov, kEdDefaultAspect);
	out.cut = false;
	out.shot = -1;
}

// The weighted mean of a vector of the track over the time before t: an exponential kernel with time constant lag.
// Samples stand at fixed distances from t, so the result moves as smoothly as the track. Before the begin of the
// segment the first instant counts for all that is missing. False: not known at t itself.
template <class TTrack> bool Lagged(const IEdModel& m, int64_t t_us, float lag, const TTrack& track, float out[3])
{
	if (!track(t_us, out)) return false;
	if (!(lag > 0.001f)) return true;
	int64_t begin = 0;
	for (int i = 0, n = m.SegmentCount(); i < n; ++i)
	{
		SEdSegment s;
		m.Segment(i, s);
		if (s.t0_us <= t_us) begin = s.t0_us; else break;
	}
	const int64_t step = (int64_t)(lag * kLagReach / kLagSamples * 1e6f);
	const float keep = expf(-kLagReach / kLagSamples);           // the part of the kernel that lies behind one more step
	// The value is taken as straight between two samples: the weights of a step's ends follow from that.
	const float u = kLagReach / kLagSamples, far_part = (1 - keep) / u - keep, near_part = 1 - keep - far_part;
	float at[3] = { out[0], out[1], out[2] }, sum[3] = { 0, 0, 0 }, weight = 1;
	for (int k = 1; k <= kLagSamples && weight > 0; ++k)
	{
		const int64_t t = t_us - step * k;
		float next[3] = { at[0], at[1], at[2] };
		const bool known = track(t > begin ? t : begin, next);
		if (!known) memcpy(next, at, sizeof(next));
		for (int i = 0; i < 3; ++i) sum[i] += weight * (near_part * at[i] + far_part * next[i]);
		weight *= keep;
		memcpy(at, next, sizeof(at));
		if (!known || t <= begin) break;
	}
	for (int i = 0; i < 3; ++i) out[i] = sum[i] + weight * at[i];
	return true;
}

struct STargets : ICamTarget                                     // path time to demo time
{
	const IEdModel& m; int64_t start, held;                      // held: the one time of a freeze shot, -1 without
	STargets(const IEdModel& model, int64_t s, int64_t h) : m(model), start(s), held(h) {}
	bool At(int kind, const char* name, int ordinal, int64_t t_us, float out[3]) const override { return m.Target(kind, name, ordinal, held >= 0 ? held : start + t_us, out); }
};

void ViewOf(int view, const SEdState& s, const IEdModel& m, int64_t t_us, float aspect, SEdCamOut& out)
{
	switch (view)
	{
	case eViewFree:
		Nothing(out);
		EdPoseFromAngles(s.view.free_pos, s.view.free_yaw, s.view.free_pitch, s.view.free_roll, Clamp(s.view.free_fov, 1, 170), out.pose);
		break;
	case eViewFollow: EdCamFollow(m, t_us, EdFollowView(s.view), out); break;
	case eViewThird:  EdCamThird(m, t_us, EdThirdViewOf(s.view), out); break;
	default:          EdCamFirst(m, t_us, aspect, out); return;  // knows its vertical angle
	}
	out.fov_y_deg = EdFovY(out.pose.fov_deg, aspect);
}

bool UsesShot(const SEdProject& p, int shot)
{
	return shot >= 0 && !(EdIsPath(p.shots[shot]) && p.shots[shot].path.key.empty());
}

int FallbackView(const SEdProject& p, int64_t t_us)
{
	for (size_t i = 0; i < p.ranges.size(); ++i)
	{
		const SEdRange& range = p.ranges[i];
		if (t_us >= range.t_in && t_us <= range.t_out)
			return range.fallback_view;
	}
	return eViewFirst;
}

}   // namespace

// ---------------------------------------------------------------------------------------------
// Parameters, angles, field of view
// ---------------------------------------------------------------------------------------------
void EdViewDefaults(SEdView& out)
{
	SEdView v = {};
	v.active = eViewFirst; v.last_view = eViewFirst;
	v.free_fov = kEdCameraFov; v.fly_speed = kEdFlySpeed;
	v.follow_pitch = 26.565051f; v.follow_dist = 6.7082039f;     // 6 m behind and 3 m above, as the TAS editor opens
	v.follow_lag = 0.3f;
	const SCamView third = EdThirdView();
	v.third_dist = third.distance; v.third_height = third.height; v.third_lag = third.lag;
	out = v;
}

SCamView EdFollowView(const SEdView& v)
{
	const SCamView r = { v.follow_yaw, v.follow_pitch, v.follow_dist, 1.2f, v.follow_lag, v.chase };
	return r;
}

SCamView EdThirdView()
{
	const SCamView r = { 0, 0, 2.5f, 1.5f, 0.15f, false };
	return r;
}

// A state without a distance (SEdState s = {}) has the defaults: the view was never moved.
SCamView EdThirdViewOf(const SEdView& v)
{
	if (!(v.third_dist > 0)) return EdThirdView();
	const SCamView r = { v.third_yaw, v.third_pitch, v.third_dist, v.third_height, v.third_lag, false };
	return r;
}

void EdPoseFromAngles(const float pos[3], float yaw, float pitch, float roll, float fov, SCamPose& out)
{
	memset(&out, 0, sizeof(out));
	memcpy(out.pos, pos, sizeof(out.pos));
	out.yaw_deg = yaw; out.pitch_deg = pitch; out.roll_deg = roll; out.fov_deg = fov;
	out.mask = eCamAll;
	Direction(yaw, pitch, out.dir);
	const float y = Radians(yaw), r = Radians(roll), c = cosf(r), s = sinf(r);
	const float right[3] = { cosf(y), 0, -sinf(y) };
	float top[3];
	Cross3(out.dir, right, top);
	for (int i = 0; i < 3; ++i)
	{
		out.right[i] = right[i] * c + top[i] * s;
		out.top[i]   = top[i] * c - right[i] * s;
	}
}

void EdPoseFromVectors(const float pos[3], const float dir_in[3], const float top_in[3], float fov, SCamPose& out)
{
	float dir[3] = { dir_in[0], dir_in[1], dir_in[2] }, right[3];
	if (!Unit3(dir)) { dir[0] = dir[1] = 0; dir[2] = 1; }
	Cross3(top_in, dir, right);
	const float flat = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
	const bool steep = flat < 1e-3f, leaning = Unit3(right);
	if (!leaning)                                                // top lies along the view: level
	{
		right[0] = steep ? 1 : dir[2] / flat; right[1] = 0; right[2] = steep ? 0 : -dir[0] / flat;
	}
	// Straight up or down only the side of the picture tells the yaw; the roll is then in it.
	const float yaw = steep ? atan2f(-right[2], right[0]) : atan2f(dir[0], dir[2]), pitch = atan2f(-dir[1], flat);
	const float level[3] = { cosf(yaw), 0, -sinf(yaw) };
	float rise[3];
	Cross3(dir, level, rise);
	const float roll = steep ? 0 : atan2f(Dot3(right, rise), Dot3(right, level));
	EdPoseFromAngles(pos, yaw / kRad, pitch / kRad, roll / kRad, fov, out);
	// The vectors themselves, without the way through the angles.
	memcpy(out.dir, dir, sizeof(out.dir));
	memcpy(out.right, right, sizeof(out.right));
	Cross3(dir, right, out.top);
}

float EdFovY(float fov_deg, float aspect)
{
	if (!(aspect > 0)) return fov_deg;
	if (aspect >= 1) return fov_deg / aspect;
	return 2 * atanf(tanf(fov_deg * aspect * kRad * 0.5f) / aspect) / kRad;
}

float EdFovOfY(float fov_y_deg, float aspect)
{
	if (!(aspect > 0)) return Clamp(fov_y_deg, 1, 170);
	if (aspect >= 1) return Clamp(fov_y_deg * aspect, 1, 170);
	return Clamp(2 * atanf(tanf(Clamp(fov_y_deg, 0.1f, 179) * kRad * 0.5f) * aspect) / kRad / aspect, 1, 170);
}

// ---------------------------------------------------------------------------------------------
// The views
// ---------------------------------------------------------------------------------------------
void EdCamFirst(const IEdModel& m, int64_t t_us, float aspect, SEdCamOut& out)
{
	Nothing(out);
	SEdRecCamera r;
	if (!m.RecCamera(t_us, r) || !r.present) return;
	const float fov_y = Clamp(r.fov * r.aspect, 1, 179);         // of the recording, whatever the picture's shape
	EdPoseFromVectors(r.pos, r.dir, r.top, EdFovOfY(fov_y, aspect), out.pose);
	out.fov_y_deg = fov_y;
}

void EdCamFirstSmooth(const IEdModel& m, int64_t t_us, float aspect, float smooth_s, SEdCamOut& out)
{
	EdCamFirst(m, t_us, aspect, out);
	const float width = Clamp(smooth_s, 0, kEdSmoothMax);
	if (!out.pose.mask || !(width > 0.001f)) return;
	// A triangle over [t - width / 2, t + width / 2], sampled at fixed distances from t: the result moves as smoothly as
	// the track. Samples where the model knows no camera (another level, a load) are left out.
	const int kHalfSamples = 16;
	// Next to a cut of the recording the triangle gets narrower, so it stays centred and takes nothing from the other side.
	int64_t half = (int64_t)(width * 0.5f * 1e6f), t0 = t_us, t1 = t_us;
	m.CameraSpan(t_us, half, t0, t1);
	half = std::min(half, std::min(t_us - t0, t1 - t_us));
	if (half < kHalfSamples) return;
	// Angles, not vectors: the looks of a fast turn of 180 degrees would cancel each other out. From t outwards the steps
	// are added up, so a turn counts as far as it went. What is summed is the distance from the pose at t.
	const float centre[3] = { out.pose.yaw_deg, out.pose.pitch_deg, out.pose.roll_deg };
	float sum[3] = { 0, 0, 0 }, weight = (float)(kHalfSamples + 1);
	for (int side = -1; side <= 1; side += 2)
	{
		float last[3] = { centre[0], centre[1], centre[2] }, way[3] = { 0, 0, 0 };
		for (int k = 1; k <= kHalfSamples; ++k)
		{
			SEdRecCamera q;
			if (!m.RecCamera(t_us + side * (half * k / kHalfSamples), q) || !q.present) continue;
			SCamPose p;
			EdPoseFromVectors(q.pos, q.dir, q.top, out.pose.fov_deg, p);
			const float now[3] = { p.yaw_deg, p.pitch_deg, p.roll_deg }, w = (float)(kHalfSamples + 1 - k);
			for (int i = 0; i < 3; ++i)
			{
				const float step = now[i] - last[i];
				way[i] += step - 360 * floorf(step / 360 + 0.5f);
				last[i] = now[i];
				sum[i] += w * way[i];
			}
			weight += w;
		}
	}
	const float pos[3] = { out.pose.pos[0], out.pose.pos[1], out.pose.pos[2] };
	EdPoseFromAngles(pos, centre[0] + sum[0] / weight, centre[1] + sum[1] / weight, centre[2] + sum[2] / weight, out.pose.fov_deg, out.pose);
}

void EdCamThird(const IEdModel& m, int64_t t_us, const SCamView& v, SEdCamOut& out)
{
	Nothing(out);
	SEdActor actor;
	if (!m.Actor(t_us, actor) || !actor.present) return;
	float dir[3];
	const auto look = [&m](int64_t t, float d[3]) {
		SEdRecCamera r;
		if (m.RecCamera(t, r) && r.present) { memcpy(d, r.dir, sizeof(r.dir)); return true; }
		SEdActor a;                                              // a frame without a camera record
		if (!m.Actor(t, a) || !a.present) return false;
		Direction(a.yaw, a.pitch, d);
		return true;
	};
	const auto yaw_of = [](const float d[3]) { return atan2f(d[0], d[2]) / kRad; };
	if (!Lagged(m, t_us, v.lag, look, dir)) return;
	if (!Unit3(dir)) look(t_us, dir);                            // looks that cancel each other out
	const float flat = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
	const float yaw = yaw_of(dir) + v.yaw, pitch = Clamp(atan2f(-dir[1], flat) / kRad + v.pitch, -kEdMaxPitch, kEdMaxPitch);
	const float target[3] = { actor.pos[0], actor.pos[1] + v.height, actor.pos[2] };
	Direction(yaw, pitch, dir);
	const float back[3] = { -dir[0], -dir[1], -dir[2] }, wanted = v.distance > 0 ? v.distance : 0;
	const float free = m.RayStatic(target, back, wanted + kEdWallGap) - kEdWallGap;
	const float distance = Clamp(free, 0, wanted);
	const float pos[3] = { target[0] + back[0] * distance, target[1] + back[1] * distance, target[2] + back[2] * distance };
	EdPoseFromAngles(pos, yaw, pitch, 0, kEdCameraFov, out.pose);
}

void EdCamFollow(const IEdModel& m, int64_t t_us, const SCamView& v, SEdCamOut& out)
{
	Nothing(out);
	SEdActor actor;
	if (!m.Actor(t_us, actor) || !actor.present) return;
	float yaw = v.yaw;
	if (v.chase)
	{
		float way[3];
		const auto travel = [&m](int64_t t, float d[3]) {
			SEdActor a;
			if (!m.Actor(t, a) || !a.present) return false;
			Direction(a.yaw, 0, d);
			d[0] = a.vel[0] + d[0] * kChaseIdle; d[1] = 0; d[2] = a.vel[2] + d[2] * kChaseIdle;
			return true;
		};
		if (Lagged(m, t_us, v.lag, travel, way)) yaw += Unit3(way) ? atan2f(way[0], way[2]) / kRad : actor.yaw;
	}
	const float pitch = Clamp(v.pitch, -kEdMaxPitch, kEdMaxPitch), distance = v.distance > 0 ? v.distance : 0;
	float dir[3];
	Direction(yaw, pitch, dir);
	const float pos[3] = { actor.pos[0] - dir[0] * distance, actor.pos[1] + v.height - dir[1] * distance, actor.pos[2] - dir[2] * distance };
	EdPoseFromAngles(pos, yaw, pitch, 0, kEdCameraFov, out.pose);
}

int64_t EdPathStart(const SCamShot& shot) { return shot.kind == eShotFreeze ? shot.t_in + shot.t_first : shot.t_first; }

void EdCamShot(const SCamShot& shot, const IEdModel& m, int64_t t_us, SEdCamOut& out)
{
	switch (shot.kind)
	{
	case eShotFirst:  EdCamFirstSmooth(m, t_us, kEdDefaultAspect, shot.view.lag, out); break;
	case eShotThird:  EdCamThird(m, t_us, shot.view, out); break;
	case eShotFollow: EdCamFollow(m, t_us, shot.view, out); break;
	default:          EdCamPath(shot, EdBuiltPath(shot.path), m, t_us, out); return;
	}
	out.cut = t_us == shot.t_in || t_us == shot.t_out;
}

void EdCamPath(const SCamShot& shot, const CCamPath& built, const IEdModel& m, int64_t t_us, SEdCamOut& out)
{
	Nothing(out);
	const int64_t start = EdPathStart(shot);
	const STargets targets(m, start, shot.kind == eShotFreeze ? shot.t_in : -1);
	built.Eval(t_us - start, &targets, out.pose);
	out.fov_y_deg = EdFovY(out.pose.fov_deg, kEdDefaultAspect);
	out.cut = t_us == shot.t_in || t_us == shot.t_out;
}

int EdShotAt(const SEdProject& p, int64_t t_us)
{
	int best = -1;
	for (int i = 0; i < (int)p.shots.size(); ++i)
		if (t_us >= p.shots[i].t_in && t_us <= p.shots[i].t_out && (best < 0 || p.shots[i].t_in >= p.shots[best].t_in)) best = i;
	return best;
}

int EdCameraKind(int view, const SEdProject& p, int64_t t_us, int shot)
{
	if (view == eViewPath)
	{
		if (UsesShot(p, shot)) return p.shots[shot].kind;
		view = FallbackView(p, t_us);
	}
	switch (view)
	{
	case eViewFree:   return eShotPath;
	case eViewFollow: return eShotFollow;
	case eViewThird:  return eShotThird;
	default:          return eShotFirst;
	}
}

void EdCamera(const SEdState& s, const SEdProject& p, const IEdModel& m, int64_t t_us, float aspect, SEdCamOut& out)
{
	// A held picture: the world stands there, so the camera does. A freeze shot holds the world itself, its camera runs on.
	if (EdWorldTime(s, p, t_us) == t_us) t_us = m.PictureTime(t_us);
	if (s.view.active != eViewPath) { ViewOf(s.view.active, s, m, t_us, aspect, out); return; }
	const int shot = EdShotAt(p, t_us);
	if (shot >= 0 && p.shots[shot].kind == eShotFirst) EdCamFirstSmooth(m, t_us, aspect, p.shots[shot].view.lag, out);
	else if (UsesShot(p, shot))
	{
		EdCamShot(p.shots[shot], m, t_us, out);
		out.fov_y_deg = EdFovY(out.pose.fov_deg, aspect);
	}
	else                                                         // no shot, or one without a key yet
		ViewOf(FallbackView(p, t_us), s, m, t_us, aspect, out);
	out.shot = shot;
	out.cut = false;
	for (size_t i = 0; i < p.shots.size(); ++i) if (t_us == p.shots[i].t_in || t_us == p.shots[i].t_out) out.cut = true;
}

float EdPathSpeed(const SCamShot& shot, int64_t t_us)
{
	if (!EdIsPath(shot) || shot.path.key.size() < 2) return 0;
	const int64_t at = t_us - EdPathStart(shot), last = shot.path.key.back().t_us, step = 10000;
	if (at < 0 || at > last) return 0;
	const int64_t a = at - step < 0 ? 0 : at - step, b = at + step > last ? last : at + step;
	if (b <= a) return 0;
	const CCamPath& built = EdBuiltPath(shot.path);
	float pa[3], pb[3];
	built.Position(a, pa); built.Position(b, pb);
	const float d[3] = { pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2] };
	return sqrtf(Dot3(d, d)) / (float)((double)(b - a) * 1e-6);
}

int64_t EdFrozenAt(const SEdProject& p, int64_t t_us)
{
	const int shot = EdShotAt(p, t_us);
	return shot >= 0 && p.shots[shot].kind == eShotFreeze ? p.shots[shot].t_in : -1;
}

int64_t EdWorldTime(const SEdState& s, const SEdProject& p, int64_t t_us)
{
	if (s.view.active != eViewPath) return t_us;
	const int64_t held = EdFrozenAt(p, t_us);
	return held >= 0 ? held : t_us;
}

void EdShowWorld(SEdState& s, const SEdProject& p, IEdModel& m, bool seek)
{
	const int64_t t = s.play.t_us, world = EdWorldTime(s, p, t);
	if (world != t)
	{
		if (!s.play.frozen || s.play.frozen_us != world) m.Show(world);   // the world stands: a move of the playhead shows nothing new
		s.play.frozen = true; s.play.frozen_us = world;
		return;
	}
	if (seek || s.play.frozen) m.Show(t);
	s.play.frozen = false; s.play.frozen_us = 0;
}

// ---------------------------------------------------------------------------------------------
// The tables of the paths
// ---------------------------------------------------------------------------------------------
const CCamPath& EdBuiltPath(const SCamPath& path)
{
	struct SBuilt { uint64_t hash; SCamPath path; CCamPath built; };
	// The last used one first. Never destroyed: at the end of the game the memory manager may be gone before this module.
	static std::list<SBuilt>& cache = *new std::list<SBuilt>;
	const size_t kMostKeys = 20000;                              // about 1.2 KB per key
	const size_t bytes = path.key.size() * sizeof(SCamKey);
	// Names and level do not matter for the curve. A key that differs only in its unused bytes is built again.
	// The hash first: paths that differ only in their last key would otherwise cost a whole compare each.
	// FNV-1a, but on eight bytes at a time: a path of 4096 keys is 600 KB.
	uint64_t hash = 14695981039346656037ull;
	const auto mix = [&hash](const void* p, size_t n)
	{
		const unsigned char* b = (const unsigned char*)p;
		uint64_t word;
		for (; n >= 8; b += 8, n -= 8) { memcpy(&word, b, 8); hash = (hash ^ word) * 1099511628211ull; }
		for (; n; ++b, --n) hash = (hash ^ *b) * 1099511628211ull;
	};
	mix(&path.anchor, sizeof(path.anchor)); mix(&path.curve, sizeof(path.curve)); mix(&path.ease_ends, sizeof(path.ease_ends));
	if (bytes) mix(&path.key[0], bytes);
	size_t keys = path.key.size() + 1;
	for (std::list<SBuilt>::iterator i = cache.begin(); i != cache.end(); ++i)
	{
		const SCamPath& q = i->path;
		if (i->hash != hash || q.key.size() != path.key.size() || q.curve != path.curve || q.ease_ends != path.ease_ends || memcmp(&q.anchor, &path.anchor, sizeof(q.anchor)) ||
		    (bytes && memcmp(&q.key[0], &path.key[0], bytes))) { keys += q.key.size() + 1; continue; }
		cache.splice(cache.begin(), cache, i);
		return cache.front().built;
	}
	while (!cache.empty() && keys > kMostKeys) { keys -= cache.back().path.key.size() + 1; cache.pop_back(); }
	cache.push_front(SBuilt());
	cache.front().hash = hash;
	cache.front().path = path;
	cache.front().built.Build(path);
	return cache.front().built;
}

// ---------------------------------------------------------------------------------------------
// Flying, on real time
// ---------------------------------------------------------------------------------------------
void EdFreeCamStep(SEdView& v, const SEdHeld& held, float look_dx, float look_dy, float wheel, float dt)
{
	if (!(dt > 0)) dt = 0;
	if (dt > kEdMaxFrameTime) dt = kEdMaxFrameTime;
	const float turn_x = look_dx * kEdLookDegPerUnit, turn_y = look_dy * kEdLookDegPerUnit;

	if (v.active == eViewThird && !(v.third_dist > 0))           // a state that never had the view's defaults
	{
		const SCamView third = EdThirdView();
		v.third_dist = third.distance; v.third_height = third.height; v.third_lag = third.lag;
	}
	if (wheel != 0 && held.alt) v.free_fov = Clamp(v.free_fov - wheel * kEdFovStep, kEdFovMin, kEdFovMax);
	else if (wheel != 0 && v.active == eViewFollow) v.follow_dist = Clamp(v.follow_dist / powf(kEdWheelFactor, wheel), kEdFollowMin, kEdFollowMax);
	else if (wheel != 0 && v.active == eViewThird) v.third_dist = Clamp(v.third_dist / powf(kEdWheelFactor, wheel), kEdFollowMin, kEdFollowMax);
	else if (wheel != 0) v.fly_speed = Clamp(v.fly_speed * powf(kEdWheelFactor, wheel), kEdFlySpeedMin, kEdFlySpeedMax);

	// The roll's speed goes to what the keys ask for as e^-x does: the exact integral, so the frame rate does not matter.
	const float wanted = (float)((int)held.roll_right - (int)held.roll_left) * kEdRollSpeed * (held.fast ? kEdRollFast : 1);
	if (wanted != 0 || v.roll_speed != 0)
	{
		const float tau = kEdRollEase / 3, keep = expf(-dt / tau), off = v.roll_speed - wanted;
		v.free_roll += wanted * dt + off * tau * (1 - keep);
		v.roll_speed = wanted + off * keep;
		if (wanted == 0 && fabsf(v.roll_speed) < 0.05f) v.roll_speed = 0;
	}

	if (v.active == eViewFollow)
	{
		v.follow_yaw = WrapDegrees(v.follow_yaw + turn_x);
		v.follow_pitch = Clamp(v.follow_pitch + turn_y, kEdFollowMinPitch, kEdMaxPitch);
	}
	else if (v.active == eViewThird && (look_dx != 0 || look_dy != 0))
	{
		// Offsets about the recorded direction: the camera turns around the actor with them (H.4, P26c).
		v.third_yaw = WrapDegrees(v.third_yaw + turn_x);
		v.third_pitch = Clamp(v.third_pitch + turn_y, -kEdMaxPitch, kEdMaxPitch);
	}
	else if (v.active == eViewFree)
	{
		if (look_dx != 0 || look_dy != 0)
		{
			v.free_yaw = WrapDegrees(v.free_yaw + turn_x);
			v.free_pitch = Clamp(v.free_pitch + turn_y, -kEdMaxPitch, kEdMaxPitch);
		}
		const float forward = (float)((int)held.forward - (int)held.back), right = (float)((int)held.right - (int)held.left), up = (float)((int)held.up - (int)held.down);
		if (forward != 0 || right != 0 || up != 0)
		{
			SCamPose pose;
			EdPoseFromAngles(v.free_pos, v.free_yaw, v.free_pitch, v.free_roll, v.free_fov, pose);
			float move[3];
			for (int i = 0; i < 3; ++i) move[i] = pose.dir[i] * forward + pose.right[i] * right + (i == 1 ? up : 0);
			const float n = sqrtf(Dot3(move, move));             // two keys at once are not faster than one
			const float way = v.fly_speed * (held.fast ? kEdFlyFast : 1) * dt / (n > 1 ? n : 1);
			for (int i = 0; i < 3; ++i) v.free_pos[i] = Clamp(v.free_pos[i] + move[i] * way, -1e5f, 1e5f);
		}
	}
}

}}
