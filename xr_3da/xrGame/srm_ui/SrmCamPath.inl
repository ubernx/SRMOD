// Definitions of SrmCamPath.h. Compiled once per program: by the game module through SrmCamUnit.cpp, by a
// standalone test through its only source file. Needs C++17 for <charconv>, whose number texts depend
// neither on the locale nor on the precision of the x87 unit.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <charconv>
#include "SrmCamPath.h"

namespace srmui {

namespace cam_detail {

const float kRadPerDeg = 0.017453292519943f;
const float kMaxCoordinate = 1e5f, kMaxAngle = 1e5f;
const float kKnotMerge = 0.001f;                  // position keys closer than this are one point of the curve
const int   kTableCells = 128;
const float kPole = 0.999f;                       // |dir.y| above this: the yaw of a look-at direction is not usable
const float kNearPole = 0.99f;                    // above this a time outside the cone may still belong to a passage
const int64_t kPoleGrid = 20000, kPoleTime = 500000;

// By the bits: the game is built with /fp:fast, which may drop a test for NaN.
inline bool Finite(float v) { uint32_t b; memcpy(&b, &v, 4); return (b & 0x7F800000u) != 0x7F800000u; }
inline bool Within(float v, float lo, float hi) { return Finite(v) && v >= lo && v <= hi; }
inline bool Within3(const float v[3], float limit) { return Within(v[0], -limit, limit) && Within(v[1], -limit, limit) && Within(v[2], -limit, limit); }

inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float Smooth(float x) { return x * x * (3 - 2 * x); }
inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline float Norm(const float a[3]) { return sqrtf(Dot(a, a)); }
inline void  Cross(const float a[3], const float b[3], float out[3])
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}
inline float Distance(const float a[3], const float b[3])
{
	const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
	return Norm(d);
}
inline float Seconds(int64_t us) { return (float)us * 1e-6f; }
// Whole turns are taken off first, which is exact: a path with many turns is as precise as one without.
inline float Radians(float deg) { return (deg - 360.f * (float)(int)(deg / 360)) * kRadPerDeg; }

// yaw plus whole turns, nearest to the reference; the same bits when it is the nearest already.
inline float NearestTurn(float yaw, float reference)
{
	const float turns = floorf((reference - yaw) / 360 + 0.5f);
	return turns == 0 ? yaw : yaw + 360 * turns;
}

// The turn from a to b, from -170 to 190 degrees. A target that passes exactly under the camera turns the
// yaw by 180 degrees give or take rounding; this way its sign does not depend on the rounding.
inline float StableTurn(float a, float b)
{
	const float d = NearestTurn(b - a, 0);
	return d < -170 ? d + 360 : d;
}

inline void DirectionOf(float yaw_deg, float pitch_deg, float out[3])
{
	const float y = Radians(yaw_deg), p = Radians(pitch_deg);
	out[0] = sinf(y) * cosf(p); out[1] = -sinf(p); out[2] = cosf(y) * cosf(p);
}

// From a to b on the unit sphere, the shorter way; straight and fast where there is no shorter way.
inline void BlendDirections(const float a[3], const float b[3], float w, float out[3])
{
	float normal[3];
	Cross(a, b, normal);
	const float s = Norm(normal), angle = atan2f(s, Dot(a, b));
	float wa = 1 - w, wb = w;
	if (angle > 1e-3f && angle < 179.9f * kRadPerDeg)
	{
		wa = sinf((1 - w) * angle) / s;
		wb = sinf(w * angle) / s;
	}
	for (int i = 0; i < 3; ++i) out[i] = a[i] * wa + b[i] * wb;
	const float n = Norm(out);
	for (int i = 0; i < 3; ++i) out[i] = n > 1e-6f ? out[i] / n : (w < 0.5f ? a[i] : b[i]);
}

// PCHIP: the slopes at n + 1 points from the n steps between them (widths h, secants s). Zero where the
// secants differ in sign or one is zero, else the weighted harmonic mean: no overshoot, no jump.
inline void Slopes(const std::vector<float>& h, const std::vector<float>& s, bool ease_ends, std::vector<float>& out)
{
	const size_t n = s.size();
	out.assign(n + 1, 0.f);
	if (!n) return;
	if (!ease_ends) { out[0] = s[0]; out[n] = s[n - 1]; }
	for (size_t i = 1; i < n; ++i)
	{
		if (!((s[i - 1] > 0 && s[i] > 0) || (s[i - 1] < 0 && s[i] < 0))) continue;
		const float w1 = 2 * h[i] + h[i - 1], w2 = h[i] + 2 * h[i - 1];
		out[i] = (w1 + w2) / (w1 / s[i - 1] + w2 / s[i]);
	}
}

// Index of the last time that is not after t; -1 before the first.
inline int IndexAt(const std::vector<int64_t>& times, int64_t t)
{
	return (int)(std::upper_bound(times.begin(), times.end(), t) - times.begin()) - 1;
}

inline bool CleanChar(char c, bool look)
{
	if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-') return true;
	return look && ((c >= 'A' && c <= 'Z') || c == '.' || c == '\\' || c == '/' || c == ':' || c == '$');
}

// The length of a clean, terminated name; -1 if it is not.
inline int CleanName(const char* name, int size, bool look)
{
	for (int i = 0; i < size; ++i)
	{
		if (!name[i]) return i;
		if (!CleanChar(name[i], look)) return -1;
	}
	return -1;
}

inline const char* KeyProblem(const SCamKey& k)
{
	if (k.mask == 0 || (k.mask & ~(uint32_t)eCamAll)) return "a key without channels";
	if (k.t_us < -kCamMaxTime || k.t_us > kCamMaxTime) return "a time out of range";
	if (!Within3(k.pos, kMaxCoordinate)) return "a position out of range";
	if (!Within(k.yaw, -kMaxAngle, kMaxAngle) || !Within(k.pitch, -kMaxAngle, kMaxAngle) || !Within(k.roll, -kMaxAngle, kMaxAngle)) return "an angle out of range";
	if (!Within(k.fov, 1, 170)) return "a fov out of range";
	if (k.look_kind < 0 || k.look_kind >= eLookCount || k.look_ordinal < 0 || k.look_ordinal > 65535) return "a bad look-at target";
	if (!Within3(k.look_point, kMaxCoordinate) || !Within3(k.look_offset, kMaxCoordinate) || !Within(k.look_weight, 0, 1)) return "a look-at value out of range";
	const int name = CleanName(k.look_name, kCamLookNameSize, true);
	if (name < 0 || (k.look_kind == eLookPuppet && name == 0)) return "a bad look-at name";
	return 0;
}

inline bool SameTarget(const SCamKey& a, const SCamKey& b)
{
	if (a.look_kind != b.look_kind) return false;
	if (a.look_kind == eLookPuppet) return a.look_ordinal == b.look_ordinal && !strcmp(a.look_name, b.look_name);
	if (a.look_kind == eLookPoint) return !memcmp(a.look_point, b.look_point, sizeof(a.look_point));
	return true;
}

// The nearest key before and after index i that carries the channel; -1: none.
inline int Before(const SCamPath& p, int i, uint32_t mask) { while (--i >= 0) if (p.key[i].mask & mask) return i; return -1; }
inline int After(const SCamPath& p, int i, uint32_t mask) { while (++i < (int)p.key.size()) if (p.key[i].mask & mask) return i; return -1; }

// Puts the keys between first and last, which stay, at least a gap apart again.
inline void KeepGaps(SCamPath& path, int first, int last)
{
	if (last - first < 2) return;
	const int64_t gap = std::min<int64_t>(kCamKeyGap, (path.key[last].t_us - path.key[first].t_us) / (last - first));
	for (int i = first + 1; i < last; ++i) path.key[i].t_us = std::max(path.key[i].t_us, path.key[i - 1].t_us + gap);
	for (int i = last - 1; i > first; --i) path.key[i].t_us = std::min(path.key[i].t_us, path.key[i + 1].t_us - gap);
}

}   // namespace cam_detail

// ---------------------------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------------------------
SCamKey CamDefaultKey()
{
	SCamKey k;
	memset(&k, 0, sizeof(k));
	k.mask = eCamAll;
	k.fov = 90;
	return k;
}

SCamPath CamDefaultPath()
{
	SCamPath p;
	memset(p.name, 0, sizeof(p.name));
	memset(p.level, 0, sizeof(p.level));
	memset(&p.anchor, 0, sizeof(p.anchor));
	p.curve = eCurveSmooth;
	p.ease_ends = false;
	return p;
}

bool CamNameValid(const char* name) { return name && cam_detail::CleanName(name, kCamNameSize, false) > 0; }

bool CamPathValid(const SCamPath& path, const char** why)
{
	using namespace cam_detail;
	const char* problem = 0;
	if (CleanName(path.name, kCamNameSize, false) < 0 || CleanName(path.level, kCamNameSize, false) < 0) problem = "a bad name";
	else if (!Within3(path.anchor.pos, kMaxCoordinate) || !Within(path.anchor.yaw, -kMaxAngle, kMaxAngle)) problem = "a bad anchor";
	else if (path.curve < 0 || path.curve >= eCurveCount) problem = "a bad curve";
	else if (path.key.size() > (size_t)kCamMaxKeys) problem = "too many keys";
	for (size_t i = 0; !problem && i < path.key.size(); ++i)
	{
		problem = KeyProblem(path.key[i]);
		if (!problem && i && path.key[i].t_us <= path.key[i - 1].t_us) problem = "keys out of order";
	}
	if (why) *why = problem ? problem : "";
	return !problem;
}

// ---------------------------------------------------------------------------------------------
// Tables
// ---------------------------------------------------------------------------------------------
CCamPath::CCamPath() : m_mask(0), m_length(0) { memset(&m_anchor, 0, sizeof(m_anchor)); }

void CCamPath::SChannel::Build(bool ease_ends)
{
	std::vector<float> h, s;
	for (size_t i = 1; i < t.size(); ++i)
	{
		h.push_back(cam_detail::Seconds(t[i] - t[i - 1]));
		s.push_back((v[i] - v[i - 1]) / h.back());
	}
	cam_detail::Slopes(h, s, ease_ends, slope);
}

float CCamPath::SChannel::At(int64_t t_us) const
{
	const int i = cam_detail::IndexAt(t, t_us);
	if (i < 0) return v[0];
	if (i + 1 == (int)t.size()) return v[i];
	const float h = cam_detail::Seconds(t[i + 1] - t[i]), x = (float)(t_us - t[i]) / (float)(t[i + 1] - t[i]);
	const float back = 1 - x;
	return v[i] + (v[i + 1] - v[i]) * cam_detail::Smooth(x) + h * x * back * (slope[i] * back - slope[i + 1] * x);
}

bool CCamPath::Build(const SCamPath& path)
{
	using namespace cam_detail;
	*this = CCamPath();
	if (!CamPathValid(path)) return false;
	m_anchor = path.anchor;

	std::vector<float> knot;                                          // one point per knot of the curve
	std::vector<int> knot_of;                                         // the knot of each position key
	for (size_t i = 0; i < path.key.size(); ++i)
	{
		const SCamKey& k = path.key[i];
		m_mask |= k.mask;
		if (k.mask & eCamPos)
		{
			if (knot.empty() || Distance(&knot[knot.size() - 3], k.pos) >= kKnotMerge) knot.insert(knot.end(), k.pos, k.pos + 3);
			knot_of.push_back((int)knot.size() / 3 - 1);
			m_pos_t.push_back(k.t_us);
			m_pos.insert(m_pos.end(), knot.end() - 3, knot.end());
		}
		if (k.mask & eCamDir)
		{
			m_yaw.t.push_back(k.t_us);    m_yaw.v.push_back(k.yaw);
			m_pitch.t.push_back(k.t_us);  m_pitch.v.push_back(k.pitch);
			m_weight.t.push_back(k.t_us); m_weight.v.push_back(k.look_kind == eLookNone ? 0.f : k.look_weight);
			SLook look;
			look.kind = k.look_kind; look.name = k.look_name; look.ordinal = k.look_ordinal;
			memcpy(look.point, k.look_point, sizeof(look.point));
			memcpy(look.offset, k.look_offset, sizeof(look.offset));
			m_look.push_back(look);
		}
		if (k.mask & eCamRoll) { m_roll.t.push_back(k.t_us); m_roll.v.push_back(k.roll); }
		if (k.mask & eCamFov)  { m_fov.t.push_back(k.t_us);  m_fov.v.push_back(k.fov); }
	}
	m_yaw.Build(path.ease_ends); m_pitch.Build(path.ease_ends); m_weight.Build(path.ease_ends);
	m_roll.Build(path.ease_ends); m_fov.Build(path.ease_ends);

	// The curve between each pair of position keys.
	const int knots = (int)knot.size() / 3;
	std::vector<float> seconds, speed, slope;
	for (size_t i = 0; i + 1 < m_pos_t.size(); ++i)
	{
		SSegment g;
		memset(&g, 0, sizeof(g));
		g.table = -1;
		g.base = m_length;
		g.seconds = Seconds(m_pos_t[i + 1] - m_pos_t[i]);
		const int k = knot_of[i];
		const float* p1 = &knot[k * 3];
		memcpy(g.p, p1, sizeof(g.p));
		if (knot_of[i + 1] != k)                                      // else a hold: length 0
		{
			const float* p2 = p1 + 3;
			float d[3];
			for (int a = 0; a < 3; ++a) { d[a] = p2[a] - p1[a]; g.a[a] = d[a]; }
			g.length = Norm(d);
			if (path.curve == eCurveSmooth && knots > 2)
			{
				// The centripetal Catmull-Rom curve in its polynomial form, relative to p1: the same
				// curve as the Barry-Goldman pyramid, without its differences of large numbers.
				// The points beyond the ends are 2 P[0] - P[1] and its mirror image.
				const bool first = k == 0, last = k + 2 >= knots;
				const float u2 = sqrtf(g.length);
				const float u1 = first ? u2 : sqrtf(Distance(p1, p1 - 3));
				const float u3 = last ? u2 : sqrtf(Distance(p2 + 3, p2));
				for (int a = 0; a < 3; ++a)
				{
					const float before = first ? d[a] : p1[a] - p1[a - 3], after = last ? d[a] : p2[a + 3] - p2[a];
					const float m1 = u2 * (before / u1 - (before + d[a]) / (u1 + u2)) + d[a];
					const float m2 = u2 * (after / u3 - (d[a] + after) / (u2 + u3)) + d[a];
					g.a[a] = m1;
					g.b[a] = 3 * d[a] - 2 * m1 - m2;
					g.c[a] = m1 + m2 - 2 * d[a];
				}
				g.table = (int)m_table.size();
				SEntry e = { 0, 0 };
				for (int n = 0; n <= kTableCells; ++n)
				{
					// Gauss with 3 points over the cell before this entry; the fourth is the entry itself.
					static const float at[4] = { 0.1127016654f, 0.5f, 0.8872983346f, 1 }, weight[4] = { 5 / 18.f, 8 / 18.f, 5 / 18.f, 0 };
					for (int q = n ? 0 : 3; q < 4; ++q)
					{
						const float u = ((float)(n - 1) + at[q]) / kTableCells;
						float v[3];
						for (int a = 0; a < 3; ++a) v[a] = g.a[a] + u * (2 * g.b[a] + 3 * u * g.c[a]);
						e.speed = Norm(v);
						e.s += e.speed * weight[q] / kTableCells;
					}
					m_table.push_back(e);
				}
				g.length = e.s;
			}
		}
		m_length += g.length;
		seconds.push_back(g.seconds);
		speed.push_back(g.length / g.seconds);
		m_segment.push_back(g);
	}
	Slopes(seconds, speed, path.ease_ends, slope);
	const size_t n = m_segment.size();
	for (size_t i = 0; i < n; ++i)
	{
		// Linear keeps one speed per segment, except at eased ends.
		const bool linear = path.curve == eCurveLinear;
		m_segment[i].v0 = linear && i > 0     ? speed[i] : slope[i];
		m_segment[i].v1 = linear && i + 1 < n ? speed[i] : slope[i + 1];
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// Evaluation
// ---------------------------------------------------------------------------------------------
// The segment at a time and the distance inside it; -1 when there are fewer than two position keys.
int CCamPath::SegmentAt(int64_t t_us, float& s) const
{
	s = 0;
	if (m_segment.empty()) return -1;
	const int i = cam_detail::IndexAt(m_pos_t, t_us);
	if (i < 0) return 0;
	if (i >= (int)m_segment.size()) { s = m_segment.back().length; return (int)m_segment.size() - 1; }
	const SSegment& g = m_segment[i];
	const float x = (float)(t_us - m_pos_t[i]) / (float)(m_pos_t[i + 1] - m_pos_t[i]), back = 1 - x;
	s = cam_detail::Clamp(g.length * cam_detail::Smooth(x) + g.seconds * x * back * (g.v0 * back - g.v1 * x), 0, g.length);
	return i;
}

float CCamPath::DistanceAt(int64_t t_us) const
{
	float s;
	const int i = SegmentAt(t_us, s);
	return i < 0 ? 0 : m_segment[i].base + s;
}

void CCamPath::Position(int64_t t_us, float out[3]) const
{
	using namespace cam_detail;
	if (m_pos_t.empty()) { memcpy(out, m_anchor.pos, sizeof(m_anchor.pos)); return; }
	if (t_us >= m_pos_t.back()) { memcpy(out, &m_pos[m_pos.size() - 3], 3 * sizeof(float)); return; }
	float s;
	const int i = SegmentAt(t_us, s);
	if (i < 0) { memcpy(out, &m_pos[0], 3 * sizeof(float)); return; }
	const SSegment& g = m_segment[i];
	float u = 0;
	if (g.table < 0) u = g.length > 0 ? s / g.length : 0;
	else
	{
		const SEntry* e = &m_table[g.table];
		int lo = 0, hi = kTableCells;
		while (hi - lo > 1)
		{
			const int mid = (lo + hi) / 2;
			if (e[mid].s <= s) lo = mid; else hi = mid;
		}
		const float ds = e[lo + 1].s - e[lo].s;
		float x = 0;
		if (ds > 0)
		{
			// Hermite read of u(s) with du / ds = 1 / speed, so the speed of the camera has no steps. A slope
			// above 3 would overshoot: only where the curve turns back on itself and its speed is zero.
			const float h = (s - e[lo].s) / ds, back = 1 - h, rise = ds * kTableCells;
			const float m0 = rise < 3 * e[lo].speed ? rise / e[lo].speed : 3;
			const float m1 = rise < 3 * e[lo + 1].speed ? rise / e[lo + 1].speed : 3;
			x = Smooth(h) + h * back * (m0 * back - m1 * h);
		}
		u = ((float)lo + x) / kTableCells;
	}
	for (int a = 0; a < 3; ++a) out[a] = g.p[a] + u * (g.a[a] + u * (g.b[a] + u * g.c[a]));
}

bool CCamPath::Target(const SLook& look, int64_t t_us, const ICamTarget* targets, float out[3]) const
{
	if (look.kind == eLookPoint) memcpy(out, look.point, sizeof(look.point));
	else if (!targets || !targets->At(look.kind, look.name.c_str(), look.ordinal, t_us, out) || !cam_detail::Within3(out, 1e6f)) return false;
	for (int a = 0; a < 3; ++a) out[a] += look.offset[a];
	return true;
}

bool CCamPath::Direction(int64_t t_us, const float pos[3], const ICamTarget* targets, float dir[3], bool& missing) const
{
	using namespace cam_detail;
	if (m_look.empty()) return false;
	float w = Clamp(m_weight.At(t_us), 0, 1);
	if (w <= 0) return false;

	// Between two keys with different targets the point looked at travels from one to the other. A key
	// without a target has weight 0, so the other key's target serves the whole way.
	const std::vector<int64_t>& t = m_weight.t;
	const int i = std::max(IndexAt(t, t_us), 0);
	float share = 0;
	if (i + 1 < (int)t.size() && t_us > t[i]) share = Smooth((float)(t_us - t[i]) / (float)(t[i + 1] - t[i]));
	const SLook& a = m_look[i];
	const SLook& b = m_look[share > 0 ? i + 1 : i];
	float ta[3] = { 0, 0, 0 }, tb[3] = { 0, 0, 0 };
	const bool want_a = a.kind != eLookNone, want_b = share > 0 && b.kind != eLookNone;
	const bool has_a = want_a && Target(a, t_us, targets, ta), has_b = want_b && Target(b, t_us, targets, tb);
	if (want_a != has_a || want_b != has_b) missing = true;
	if (!has_a && !has_b) return false;
	if (has_a && has_b) for (int k = 0; k < 3; ++k) ta[k] += (tb[k] - ta[k]) * share;
	else
	{
		if (has_b) memcpy(ta, tb, sizeof(ta));
		if (want_a && !has_a) w *= share;                             // an unresolved target gives its share to yaw and pitch
		if (want_b && !has_b) w *= 1 - share;
		if (w <= 0) return false;
	}
	float look[3] = { ta[0] - pos[0], ta[1] - pos[1], ta[2] - pos[2] };
	const float n = Norm(look);
	if (n < 1e-3f) return false;                                      // the camera is at the target
	for (int k = 0; k < 3; ++k) look[k] /= n;
	if (w >= 1) { memcpy(dir, look, sizeof(look)); return true; }
	float own[3];
	DirectionOf(m_yaw.At(t_us), m_pitch.At(t_us), own);
	BlendDirections(own, look, w, dir);
	return true;
}

// The yaw at a time, from the direction alone. pole: a look-at direction that is too steep for that. Without
// a look-at the yaw is the keyed one, however steep the view is.
float CCamPath::YawBeside(int64_t t_us, const ICamTarget* targets, bool& pole) const
{
	using namespace cam_detail;
	float pos[3], dir[3];
	bool missing = false;
	const float own = m_yaw.At(t_us);
	Position(t_us, pos);
	const bool look = Direction(t_us, pos, targets, dir, missing);
	pole = look && fabsf(dir[1]) > kPole;
	return look && !pole ? NearestTurn(atan2f(dir[0], dir[2]) / kRadPerDeg, own) : own;
}

// The yaw while a look-at direction is inside the pole cone (|dir.y| above 0.999), where it cannot come
// from the direction: the picture would spin or flip. The rule must not remember earlier frames, so the
// passage itself is looked up: its start and its end, on a fixed time grid and then to the microsecond.
// The direction keys belong to the grid, because a look-at can be off at the time of a single key (weight 0
// or a target that is not known): the passage ends there, else the picture would jump beside that key.
// A passage of up to half a second turns the yaw smoothly from its value at the start to that at the end,
// which is no turn at all when the target leaves the way it came. In a longer one the yaw goes over to the
// path's own yaw channel in a quarter second and comes back before the end.
// inside: the direction at t_us is in the cone. If it is not, the time still belongs to the passage when the
// grid times on both sides of it do, because seen from them the gap does not exist. False: no passage here.
// More than one crossing of the cone's edge inside one grid step is not resolved: the picture can jump there.
bool CCamPath::PoleYaw(int64_t t_us, const ICamTarget* targets, bool inside, float& yaw_out) const
{
	using namespace cam_detail;
	bool found[2] = { false, false };
	int64_t away[2] = { 0, 0 };
	float yaw[2] = { 0, 0 };
	int64_t floor_us = t_us / kPoleGrid * kPoleGrid;
	if (floor_us > t_us) floor_us -= kPoleGrid;                       // rounded down for negative times too
	const std::vector<int64_t>& key = m_weight.t;
	const int last = IndexAt(key, t_us);                              // the direction key at or before t_us
	const bool on_key = last >= 0 && key[last] == t_us;
	if (!inside && (floor_us == t_us || on_key)) return false;        // the others see this time and end there
	for (int side = 0; side < 2; ++side)
	{
		const int64_t step = side ? kPoleGrid : -kPoleGrid;
		int64_t grid = side || floor_us == t_us ? floor_us + step : floor_us;
		int next = side ? last + 1 : on_key ? last - 1 : last;        // the direction key beyond t_us
		int64_t in = t_us, out = t_us;
		bool pole = true;
		for (;;)
		{
			int64_t at = grid;
			if (next >= 0 && next < (int)key.size() && (side ? key[next] <= grid : key[next] >= grid)) { at = key[next]; next += side ? 1 : -1; }
			if (at == grid) grid += step;
			if ((side ? at - t_us : t_us - at) >= kPoleTime + kPoleGrid) break;
			YawBeside(at, targets, pole);
			if (!pole && !inside && in == t_us) return false;
			if (!pole) { out = at; break; }
			in = at;
		}
		if (pole) continue;
		while (side ? out - in > 1 : in - out > 1)
		{
			const int64_t mid = in + (out - in) / 2;
			YawBeside(mid, targets, pole);
			if (pole) in = mid; else out = mid;
		}
		yaw[side] = YawBeside(out, targets, pole);
		away[side] = side ? out - t_us : t_us - out;
		found[side] = away[side] <= kPoleTime;
	}
	const int64_t whole = away[0] + away[1];
	if (found[0] && found[1] && whole <= kPoleTime)
	{
		yaw_out = yaw[0] + StableTurn(yaw[0], yaw[1]) * Smooth((float)away[0] / (float)whole);
		return true;
	}
	// The turn is the one at the edge of the passage: taken from the yaw channel at t_us, which moves, it could
	// change its sense on the way.
	yaw_out = m_yaw.At(t_us);
	for (int side = 0; side < 2; ++side)
		if (found[side] && away[side] < kPoleTime / 2)
			yaw_out += StableTurn(m_yaw.At(side ? t_us + away[1] : t_us - away[0]), yaw[side]) * (1 - Smooth((float)away[side] / (float)(kPoleTime / 2)));
	return true;
}

void CCamPath::Eval(int64_t t_us, const ICamTarget* targets, SCamPose& out) const
{
	using namespace cam_detail;
	out.mask = m_mask;
	out.target_missing = false;
	Position(t_us, out.pos);
	out.yaw_deg   = m_yaw.t.empty() ? m_anchor.yaw : m_yaw.At(t_us);
	out.pitch_deg = m_pitch.t.empty() ? 0 : m_pitch.At(t_us);
	out.roll_deg  = m_roll.t.empty() ? 0 : m_roll.At(t_us);
	out.fov_deg   = m_fov.t.empty() ? 90 : m_fov.At(t_us);
	const bool look = Direction(t_us, out.pos, targets, out.dir, out.target_missing);
	if (look)
	{
		const float flat = sqrtf(out.dir[0] * out.dir[0] + out.dir[2] * out.dir[2]);
		const float steep = fabsf(out.dir[1]);
		if (!(steep > kNearPole && PoleYaw(t_us, targets, steep > kPole, out.yaw_deg)))
			out.yaw_deg = NearestTurn(atan2f(out.dir[0], out.dir[2]) / kRadPerDeg, out.yaw_deg);
		out.pitch_deg = atan2f(-out.dir[1], flat) / kRadPerDeg;
	}
	else DirectionOf(out.yaw_deg, out.pitch_deg, out.dir);

	// The basis comes from the yaw, not from the world's up vector: defined in every direction.
	const float y = Radians(out.yaw_deg), r = Radians(out.roll_deg);
	float right[3] = { cosf(y), 0, -sinf(y) }, top[3];
	if (look)                                                         // in the pole cone yaw and direction are not of one piece
	{
		const float lean = Dot(right, out.dir);
		for (int a = 0; a < 3; ++a) right[a] -= out.dir[a] * lean;
		const float n = Norm(right);
		for (int a = 0; a < 3; ++a) right[a] /= n;
	}
	Cross(out.dir, right, top);
	const float c = cosf(r), s = sinf(r);
	for (int a = 0; a < 3; ++a)
	{
		out.right[a] = right[a] * c + top[a] * s;
		out.top[a]   = top[a] * c - right[a] * s;
	}
}

// ---------------------------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------------------------
int64_t CamRebase(SCamPath& path)
{
	if (path.key.empty()) return 0;
	const int64_t first = path.key[0].t_us;
	for (size_t i = 0; i < path.key.size(); ++i) path.key[i].t_us -= first;
	return first;
}

int CamSetKey(SCamPath& path, int64_t t_us, const SCamPose& pose, uint32_t mask)
{
	using namespace cam_detail;
	mask &= eCamAll;
	int at = 0, old = -1;                                             // at: place among the keys; old: the key that is overwritten
	const int count = (int)path.key.size();
	while (at < count && path.key[at].t_us < t_us) ++at;
	if (at < count && path.key[at].t_us - t_us < kCamKeyGap) old = at;
	if (at > 0 && t_us - path.key[at - 1].t_us < kCamKeyGap && (old < 0 || t_us - path.key[at - 1].t_us < path.key[at].t_us - t_us)) old = at - 1;
	if (old < 0 && count >= kCamMaxKeys) return -1;

	SCamKey key = old >= 0 ? path.key[old] : CamDefaultKey();
	const bool had_dir = old >= 0 && (key.mask & eCamDir);
	const float old_yaw = key.yaw;
	if (old < 0) { key.t_us = t_us; key.mask = 0; }
	const uint32_t set = old < 0 ? (uint32_t)eCamAll : mask;          // a new key also keeps the values of channels that are off
	if (set & eCamPos)  memcpy(key.pos, pose.pos, sizeof(key.pos));
	if (set & eCamDir)  { key.yaw = pose.yaw_deg; key.pitch = pose.pitch_deg; }
	if (set & eCamRoll) key.roll = pose.roll_deg;
	if (set & eCamFov)  key.fov = pose.fov_deg;
	key.mask |= mask;
	if (!mask || KeyProblem(key)) return -1;

	float later = 0;                                                  // whole turns for the keys after this one
	const int after = After(path, old >= 0 ? old : at - 1, eCamDir);
	if (mask & eCamDir)
	{
		const int before = Before(path, old >= 0 ? old : at, eCamDir);
		const SCamKey* p = before >= 0 ? &path.key[before] : 0;
		const SCamKey* n = after >= 0 ? &path.key[after] : 0;
		const float half = 180.01f;
		const bool turn = had_dir ? (p && fabsf(old_yaw - p->yaw) > half) || (n && fabsf(n->yaw - old_yaw) > half)
		                          : p && n && fabsf(n->yaw - p->yaw) > half;
		if (turn)
		{
			float there = old_yaw;
			if (!had_dir)
			{
				SCamPath plain = path;                                // the yaw channel alone, without look-at
				for (int i = 0; i < count; ++i) plain.key[i].look_kind = eLookNone;
				CCamPath now;
				SCamPose pose_now;
				if (!now.Build(plain)) return -1;
				now.Eval(key.t_us, 0, pose_now);
				there = pose_now.yaw_deg;
			}
			key.yaw = NearestTurn(key.yaw, there);
		}
		else if (p)
		{
			key.yaw = NearestTurn(key.yaw, p->yaw);
			if (n) later = NearestTurn(n->yaw, key.yaw) - n->yaw;
		}
		else if (n) key.yaw = NearestTurn(key.yaw, n->yaw);

		// Between two looks at one target a new key must not break the look.
		const SCamKey* l = p ? p : n;
		if (!had_dir && l && l->look_kind != eLookNone && (!p || !n || SameTarget(*p, *n)))
		{
			const SCamKey* m = n ? n : l;
			const float x = p && n ? (float)(key.t_us - p->t_us) / (float)(n->t_us - p->t_us) : 0;
			key.look_kind = l->look_kind; key.look_ordinal = l->look_ordinal;
			memcpy(key.look_name, l->look_name, sizeof(key.look_name));
			memcpy(key.look_point, l->look_point, sizeof(key.look_point));
			for (int a = 0; a < 3; ++a) key.look_offset[a] = l->look_offset[a] + (m->look_offset[a] - l->look_offset[a]) * x;
			key.look_weight = Clamp(l->look_weight + (m->look_weight - l->look_weight) * x, 0, 1);
		}
	}
	if (later != 0) for (int i = after; i < count; ++i) path.key[i].yaw += later;
	if (old >= 0) { path.key[old] = key; return old; }
	path.key.insert(path.key.begin() + at, key);
	return at;
}

int64_t CamShiftKeys(SCamPath& path, int first, int last, int64_t delta_us)
{
	const int count = (int)path.key.size();
	if (first < 0 || last < first || last >= count) return 0;
	int64_t lo = -kCamMaxTime - path.key[first].t_us, hi = kCamMaxTime - path.key[last].t_us;
	if (first > 0)        lo = path.key[first - 1].t_us + kCamKeyGap - path.key[first].t_us;
	if (last + 1 < count) hi = path.key[last + 1].t_us - kCamKeyGap - path.key[last].t_us;
	const int64_t shift = std::max(std::min<int64_t>(lo, 0), std::min(std::max<int64_t>(hi, 0), delta_us));
	for (int i = first; i <= last; ++i) path.key[i].t_us += shift;
	return shift;
}

bool CamScaleDuration(SCamPath& path, int64_t duration_us)
{
	const int last = (int)path.key.size() - 1;
	if (last < 1 || duration_us < kCamKeyGap * last || duration_us > kCamMaxTime) return false;
	const int64_t start = path.key[0].t_us, old = path.key[last].t_us - start;
	if (old <= 0 || start + duration_us > kCamMaxTime) return false;
	for (int i = 1; i <= last; ++i) path.key[i].t_us = start + MulDivFloor(path.key[i].t_us - start, duration_us, old);
	cam_detail::KeepGaps(path, 0, last);
	return true;
}

bool CamEvenSpeed(SCamPath& path, int first, int last)
{
	using namespace cam_detail;
	if (first < 0 || last >= (int)path.key.size()) return false;
	while (first < last && !(path.key[first].mask & eCamPos)) ++first;
	while (first < last && !(path.key[last].mask & eCamPos)) --last;
	CCamPath now;
	if (last - first < 2 || !now.Build(path)) return false;

	std::vector<int> key;                                             // the position keys of the range
	std::vector<float> length;                                        // of the curve before each; 0: a hold
	int64_t moving = path.key[last].t_us - path.key[first].t_us;
	float total = 0;
	for (int i = first; i <= last; ++i)
	{
		if (!(path.key[i].mask & eCamPos)) continue;
		float s = 0;
		if (!key.empty())
		{
			s = now.DistanceAt(path.key[i].t_us) - now.DistanceAt(path.key[key.back()].t_us);
			if (s <= 0) moving -= path.key[i].t_us - path.key[key.back()].t_us;
		}
		total += s;
		key.push_back(i); length.push_back(s);
	}
	if (total <= 0) return false;
	std::vector<int64_t> time(key.size(), path.key[first].t_us);
	int64_t held = 0;
	float s = 0;
	for (size_t i = 1; i < key.size(); ++i)
	{
		s += length[i];
		if (length[i] <= 0) held += path.key[key[i]].t_us - path.key[key[i - 1]].t_us;
		time[i] = std::max(time[i - 1], path.key[first].t_us + held + (int64_t)((float)moving * Clamp(s / total, 0, 1)));
	}
	time.back() = path.key[last].t_us;
	for (size_t i = 1; i < time.size(); ++i) time[i] = std::min(time[i], time.back());
	// Keys without a position keep their place between their neighbours.
	for (size_t i = key.size() - 1; i > 0; --i)
	{
		const int64_t a = path.key[key[i - 1]].t_us, b = path.key[key[i]].t_us;
		for (int k = key[i - 1] + 1; k <= key[i]; ++k)
			path.key[k].t_us = time[i - 1] + MulDivFloor(path.key[k].t_us - a, time[i] - time[i - 1], b - a);
	}
	KeepGaps(path, first, last);
	return true;
}

void CamReverse(SCamPath& path)
{
	if (path.key.empty()) return;
	const int64_t sum = path.key.front().t_us + path.key.back().t_us;
	std::reverse(path.key.begin(), path.key.end());
	for (size_t i = 0; i < path.key.size(); ++i) path.key[i].t_us = sum - path.key[i].t_us;
}

void CamTransform(SCamPath& path, const SCamAnchor& from, const SCamAnchor& to)
{
	const float turn = to.yaw - from.yaw, angle = cam_detail::Radians(turn), c = cosf(angle), s = sinf(angle);
	for (size_t i = 0; i < path.key.size(); ++i)
	{
		SCamKey& k = path.key[i];
		for (int point = 0; point < 2; ++point)
		{
			if (point && k.look_kind != eLookPoint) continue;
			float* p = point ? k.look_point : k.pos;
			const float x = p[0] - from.pos[0], y = p[1] - from.pos[1], z = p[2] - from.pos[2];
			p[0] = to.pos[0] + (x * c + z * s);
			p[1] = to.pos[1] + y;
			p[2] = to.pos[2] + (z * c - x * s);
		}
		const float x = k.look_offset[0], z = k.look_offset[2];
		k.look_offset[0] = x * c + z * s;
		k.look_offset[2] = z * c - x * s;
		k.yaw += turn;
	}
}

void CamMoveToAnchor(SCamPath& path, const SCamAnchor& anchor)
{
	CamTransform(path, path.anchor, anchor);
	path.anchor = anchor;
}

void CamRotate(SCamPath& path, const float center[3], float yaw_deg)
{
	const SCamAnchor from = { { center[0], center[1], center[2] }, 0 };
	SCamAnchor to = from;
	to.yaw = yaw_deg;
	CamTransform(path, from, to);
}

// ---------------------------------------------------------------------------------------------
// The path file
// ---------------------------------------------------------------------------------------------
namespace cam_detail {

const char* const kCurveName[eCurveCount] = { "smooth", "linear" };
const char* const kLookName[eLookCount] = { "none", "actor", "puppet", "point" };
const char kChannelLetter[] = "PDRF";             // bit 0 to bit 3

template <class T> inline void PutNumber(std::string& out, T v)
{
	char b[32];
	const std::to_chars_result r = std::to_chars(b, b + sizeof(b), v);
	out.append(b, r.ptr);
}
inline void PutFloats(std::string& out, const char* before, const float* v, int count)
{
	out += before;
	for (int i = 0; i < count; ++i) { if (i) out += ','; PutNumber(out, v[i]); }
}

struct SText {                                    // a piece of the file
	const char* p; const char* end;
	bool Empty() const { return p == end; }
	bool Is(const char* s) const { const size_t n = strlen(s); return (size_t)(end - p) == n && !memcmp(p, s, n); }
	// Cuts off what is before the next c, or everything, and steps over the c.
	SText Cut(char c)
	{
		SText head = { p, p };
		while (head.end != end && *head.end != c) ++head.end;
		p = head.end == end ? end : head.end + 1;
		return head;
	}
	SText Word() { while (p != end && *p == ' ') ++p; return Cut(' '); }
};

template <class T> inline bool GetNumber(SText t, T& v)
{
	const std::from_chars_result r = std::from_chars(t.p, t.end, v);
	return r.ec == std::errc() && r.ptr == t.end && !t.Empty();
}
inline bool GetFloats(SText t, float* v, int count)
{
	for (int i = 0; i < count; ++i) if (!GetNumber(t.Cut(','), v[i]) || !Finite(v[i])) return false;
	return t.Empty() && t.p[-1] != ',';
}
inline bool GetName(SText t, char* out, int size, bool look)
{
	const size_t n = t.end - t.p;
	if (n == 0 || n >= (size_t)size) return false;
	memset(out, 0, size);
	memcpy(out, t.p, n);
	return CleanName(out, size, look) == (int)n;
}
inline int GetChoice(SText t, const char* const* names, int count)
{
	for (int i = 0; i < count; ++i) if (t.Is(names[i])) return i;
	return -1;
}
inline bool GetMask(SText t, uint32_t& mask)
{
	mask = 0;
	for (; t.p != t.end; ++t.p)
	{
		const char* at = strchr(kChannelLetter, *t.p);
		if (!at || !*at || (mask & (1u << (at - kChannelLetter)))) return false;
		mask |= 1u << (at - kChannelLetter);
	}
	return mask != 0;
}

// The fields of a key line: name=value, each at most once, in any order. Returns the problem or 0.
inline const char* GetKey(SText line, SCamKey& k)
{
	static const char* const names[] = { "t", "mask", "pos", "dir", "roll", "fov", "look", "name", "ordinal", "point", "offset", "weight" };
	enum { fT, fMask, fPos, fDir, fRoll, fFov, fLook, fName, fOrdinal, fPoint, fOffset, fWeight, fCount };
	uint32_t seen = 0;
	k = CamDefaultKey();
	for (SText word = line.Word(); !word.Empty(); word = line.Word())
	{
		const int f = GetChoice(word.Cut('='), names, fCount);
		if (f < 0) return "an unknown field";
		if (seen & (1u << f)) return "a field given twice";
		seen |= 1u << f;
		bool ok = false;
		float dir[2] = { 0, 0 };
		switch (f)
		{
		case fT:       ok = GetNumber(word, k.t_us); break;
		case fMask:    ok = GetMask(word, k.mask); break;
		case fPos:     ok = GetFloats(word, k.pos, 3); break;
		case fDir:     ok = GetFloats(word, dir, 2); k.yaw = dir[0]; k.pitch = dir[1]; break;
		case fRoll:    ok = GetFloats(word, &k.roll, 1); break;
		case fFov:     ok = GetFloats(word, &k.fov, 1); break;
		case fLook:    k.look_kind = GetChoice(word, kLookName, eLookCount); ok = k.look_kind >= 0; break;
		case fName:    ok = GetName(word, k.look_name, kCamLookNameSize, true); break;
		case fOrdinal: ok = GetNumber(word, k.look_ordinal); break;
		case fPoint:   ok = GetFloats(word, k.look_point, 3); break;
		case fOffset:  ok = GetFloats(word, k.look_offset, 3); break;
		case fWeight:  ok = GetFloats(word, &k.look_weight, 1); break;
		}
		if (!ok) return "a bad value";
	}
	uint32_t need = 1u << fT | 1u << fMask;
	if (k.mask & eCamPos)  need |= 1u << fPos;
	if (k.mask & eCamDir)  need |= 1u << fDir;
	if (k.mask & eCamRoll) need |= 1u << fRoll;
	if (k.mask & eCamFov)  need |= 1u << fFov;
	if (k.look_kind != eLookNone)   need |= 1u << fWeight;
	if (k.look_kind == eLookPuppet) need |= 1u << fName | 1u << fOrdinal;
	if (k.look_kind == eLookPoint)  need |= 1u << fPoint;
	if ((seen & need) != need) return "a missing field";
	return KeyProblem(k);
}

}   // namespace cam_detail

bool CamWritePath(const SCamPath& path, std::string& out)
{
	using namespace cam_detail;
	if (!CamPathValid(path) || (!path.key.empty() && path.key[0].t_us != 0)) return false;
	out = "srcam 1\n";
	if (path.name[0])  { out += "name ";  out += path.name;  out += '\n'; }
	if (path.level[0]) { out += "level "; out += path.level; out += '\n'; }
	PutFloats(out, "anchor ", path.anchor.pos, 3);
	PutFloats(out, " ", &path.anchor.yaw, 1);
	out += "\ncurve "; out += kCurveName[path.curve];
	out += path.ease_ends ? "\nease_ends 1\n" : "\nease_ends 0\n";
	for (size_t i = 0; i < path.key.size(); ++i)
	{
		const SCamKey& k = path.key[i];
		const float dir[2] = { k.yaw, k.pitch };
		out += "key t="; PutNumber(out, k.t_us);
		out += " mask=";
		for (int b = 0; b < 4; ++b) if (k.mask & (1u << b)) out += kChannelLetter[b];
		PutFloats(out, " pos=", k.pos, 3);
		PutFloats(out, " dir=", dir, 2);
		PutFloats(out, " roll=", &k.roll, 1);
		PutFloats(out, " fov=", &k.fov, 1);
		if (k.look_kind != eLookNone)
		{
			out += " look="; out += kLookName[k.look_kind];
			if (k.look_name[0]) { out += " name="; out += k.look_name; }
			out += " ordinal="; PutNumber(out, k.look_ordinal);
			PutFloats(out, " point=", k.look_point, 3);
			PutFloats(out, " offset=", k.look_offset, 3);
			PutFloats(out, " weight=", &k.look_weight, 1);
		}
		out += '\n';
	}
	out += "end\n";
	return true;
}

bool CamParsePath(const char* text, size_t length, SCamPath& out, SCamFileError& error)
{
	using namespace cam_detail;
	static const char* const names[] = { "srcam", "name", "level", "anchor", "curve", "ease_ends", "key", "end" };
	enum { lVersion, lName, lLevel, lAnchor, lCurve, lEase, lKey, lEnd, lCount };
	const uint32_t need = 1u << lVersion | 1u << lAnchor | 1u << lCurve | 1u << lEase | 1u << lEnd;
	SCamPath path = CamDefaultPath();
	const char* problem = 0;
	uint32_t seen = 0;
	int line_number = 0;
	SText rest = { text, text };
	if (!text || length > kCamMaxFile) problem = "the file is too large";
	else rest.end += length;
	while (!problem && !rest.Empty())
	{
		SText line = rest.Cut('\n');
		++line_number;
		if (!line.Empty() && line.end[-1] == '\r') --line.end;
		for (const char* p = line.p; p != line.end; ++p) if (*p < 32 || *p > 126) problem = "a character that does not belong here";
		if (problem) break;
		const SText whole = line;
		const SText word = line.Word();
		if (word.Empty() || *whole.p == '#') continue;
		const int kind = GetChoice(word, names, lCount);
		if (!seen && kind != lVersion) { problem = "not a camera path file"; break; }
		if (kind < 0) { problem = "an unknown line"; break; }
		if (seen & (1u << lEnd)) { problem = "text after the end"; break; }
		if (kind != lKey && (seen & (1u << kind))) { problem = "a line given twice"; break; }
		seen |= 1u << kind;
		if (kind == lKey)
		{
			SCamKey k = CamDefaultKey();
			if (path.key.size() >= (size_t)kCamMaxKeys) problem = "too many keys";
			else problem = GetKey(line, k);
			if (!problem && (path.key.empty() ? k.t_us != 0 : k.t_us <= path.key.back().t_us)) problem = "a key time out of order";
			if (!problem) path.key.push_back(k);
			continue;
		}
		bool ok = true;
		int number = 0;
		const SText value = kind == lEnd ? word : line.Word();
		switch (kind)
		{
		case lVersion: ok = GetNumber(value, number); if (ok && number != 1) problem = "a version of the file format that this build does not know"; break;
		case lName:    ok = GetName(value, path.name, kCamNameSize, false); break;
		case lLevel:   ok = GetName(value, path.level, kCamNameSize, false); break;
		case lAnchor:  ok = GetFloats(value, path.anchor.pos, 3) && GetFloats(line.Word(), &path.anchor.yaw, 1); break;
		case lCurve:   path.curve = GetChoice(value, kCurveName, eCurveCount); ok = path.curve >= 0; break;
		case lEase:    ok = GetNumber(value, number) && (number == 0 || number == 1); path.ease_ends = number == 1; break;
		}
		if (!problem && (!ok || !line.Word().Empty())) problem = "a bad value";
	}
	if (!problem && (seen & need) != need) problem = (seen & (1u << lEnd)) ? "a missing line" : "the file is cut off";
	if (!problem)
	{
		const char* why;
		if (!CamPathValid(path, &why)) problem = why;
	}
	error.line = problem ? line_number : 0;
	snprintf(error.text, sizeof(error.text), "%s", problem ? problem : "");
	if (problem) return false;
	std::swap(out, path);
	return true;
}

}
