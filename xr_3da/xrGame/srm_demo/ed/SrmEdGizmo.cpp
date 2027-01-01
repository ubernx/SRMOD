// Definitions of SrmEdGizmo.h. No precompiled header.

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <algorithm>
#include <utility>
#include "SrmEdGizmo.h"
#include "SrmEdCamera.h"

namespace srmd { namespace ed {

using namespace srmui;
using ui::Color;
using ui::Mix;
using ui::WithAlpha;

namespace {

const float kRadPerDeg = 0.017453292519943f;
const float kGameHalfTan = 0.47296f;                             // tan of half the vertical angle of fov 90 at 16:9
const float kNearest = 0.1f;                                     // metres before the eye: lines are cut there
const int64_t kPathStep = 100000;                                // the path is sampled every 0.1 s ...
const int   kPathSamples = 4096;                                 // ... but at no more places than this in one path
// What the shown paths may cost, but for those that must be shown (EdShotsShown). A unit is a step of up to kEdStepVertices
// (18) vertices: 16384 of them are just under the 300000 of the shots that are not selected, about 27 minutes of camera path.
// With more, single lines blinked while the camera turned, and a frame took much longer.
const int   kAllSamples = 16384;
const int   kLookKeys = 200;                                     // keys looking at what moves: each reads 4 s of the take, the model keeps 256 such
const int   kMaxParts = 16;                                      // a step that is long on the screen is drawn in at most so many parts
const int64_t kFilmTick = 1000000;
const int   kMaxTicks = 1200;
const int64_t kTrailReach = 10000000, kTrailStep = 100000;

// Colours and sizes (pixels of the reference screen) that the theme has no name for.
const Color kPathColor = ui::kCatMacro;                          // the trail's colours run from blue over white to orange, the axes are red, green and blue
const Color kAxisColor[3] = { 0xFFFF4D5E, 0xFF5CE08A, 0xFF4D8DFF };
const float kSeeThrough = ui::kWorldGateSeeThrough;              // 0.35, as H.10.5
const float kTickPx = 11, kTickWidth = 2, kDotR = 5, kHeadPx = 15, kHeadHalfPx = 5.5f, kShaftFromPx = 10;
const float kFrustumPx = 34, kFrustumMin = 0.15f, kFrustumMax = 1.2f;
const float kPartPx = 20, kFrustaApartPx = 12, kKnobsApartPx = 3;
const float kDimAlpha = 0.25f, kTrailAfter = 0.5f, kTrailLift = 0.03f;

inline SVec V(float x, float y, float z) { const SVec v = { x, y, z }; return v; }
inline SVec V(const float p[3]) { return V(p[0], p[1], p[2]); }
inline SVec Axis(int a) { return V(a == 0 ? 1.f : 0.f, a == 1 ? 1.f : 0.f, a == 2 ? 1.f : 0.f); }
inline float Limit(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

struct SCam
{
	SMat4 view, proj, vp; SVec eye, right, up, forward; float w, h, scale;
	explicit SCam(const SEdViewProj& v) : w(v.width), h(v.height)
	{
		memcpy(view.m, v.view, sizeof(view.m)); memcpy(proj.m, v.proj, sizeof(proj.m));
		vp = Mul(view, proj);
		eye = V(v.eye);
		right = V(view.m[0], view.m[4], view.m[8]); up = V(view.m[1], view.m[5], view.m[9]); forward = V(view.m[2], view.m[6], view.m[10]);
		scale = Limit(h / ui::kReferenceHeight, ui::kMinDrawScale, ui::kMaxDrawScale);
	}
	float Depth(const SVec& p) const { return Dot(Sub(p, eye), forward); }
	bool  Screen(const SVec& p, float& x, float& y) const { float d; return Depth(p) > kNearest && Project(vp, p, w, h, x, y, d); }
	float MetresPerPixel(const SVec& p) const { const float d = Depth(p); return (d > kNearest ? d : kNearest) * 2 / (proj.m[5] * h); }
	float Px(float reference) const { return reference * scale; }
	bool  InView(const SVec& p) const                            // or little beside it
	{
		float x, y;
		const float margin = Px(ui::kWorldCullMarginPx);
		return Screen(p, x, y) && x > -margin && y > -margin && x < w + margin && y < h + margin;
	}
	void  Ray(float x, float y, SVec& o, SVec& d) const { ScreenRay(view, proj, w, h, x, y, o, d); }
};

// ---------------------------------------------------------------------------------------------
// The handle
// ---------------------------------------------------------------------------------------------
int HandleKey(const SEdProject& p, const SEdSelection& sel)      // index of the key the handle stands at, -1
{
	if (sel.kind != eSelKeys || sel.shot < 0 || sel.shot >= (int)p.shots.size() || !EdIsPath(p.shots[sel.shot])) return -1;
	const std::vector<SCamKey>& key = p.shots[sel.shot].path.key;
	for (size_t i = 0; i < sel.keys.size(); ++i)
		if (sel.keys[i] >= 0 && sel.keys[i] < (int)key.size() && (key[sel.keys[i]].mask & eCamPos)) return sel.keys[i];
	return -1;
}

struct SHandle { int key; SVec at; float length; bool dim_axis[3], dim_plane[3]; };
bool PlaceHandle(const SEdProject& p, const SEdSelection& sel, const SCam& cam, SHandle& out)
{
	out.key = HandleKey(p, sel);
	if (out.key < 0) return false;
	out.at = V(p.shots[sel.shot].path.key[out.key].pos);
	const SVec sight = Sub(out.at, cam.eye);
	const float distance = Length(sight);
	if (distance < kEdHandleNear || cam.Depth(out.at) < kNearest) return false;
	out.length = kEdHandleLength * distance / (cam.proj.m[5] * kGameHalfTan);
	for (int a = 0; a < 3; ++a)
	{
		const float along = fabsf(Dot(Axis(a), sight)) / distance;
		out.dim_axis[a] = along > cosf(kEdHandleDimDeg * kRadPerDeg);
		out.dim_plane[a] = along < sinf(kEdHandleDimDeg * kRadPerDeg);
	}
	return true;
}
void PlaneCorners(const SHandle& h, int normal, SVec out[4])
{
	const SVec u = Axis((normal + 1) % 3), v = Axis((normal + 2) % 3);
	const float lo = (kEdHandlePlane - kEdHandlePlaneHalf) * h.length, hi = (kEdHandlePlane + kEdHandlePlaneHalf) * h.length;
	const float at[4][2] = { { lo, lo }, { hi, lo }, { hi, hi }, { lo, hi } };
	for (int i = 0; i < 4; ++i) out[i] = Add(h.at, Add(Scale(u, at[i][0]), Scale(v, at[i][1])));
}

// ---------------------------------------------------------------------------------------------
// The line of a path
// ---------------------------------------------------------------------------------------------
// A selected key is drawn however far from the playhead it is.
bool KeyDrawn(const SEdShotShown& v, const SEdSelection& sel, int shot, int key)
{
	return v && ((key >= v.first && key < v.end) || (sel.kind == eSelKeys && sel.shot == shot && std::binary_search(sel.keys.begin(), sel.keys.end(), key)));
}
// The path times between which the line is drawn: from its first key drawn to its last. False: one point has no line.
bool LineTimes(const SCamPath& path, const SEdShotShown& v, int64_t& from, int64_t& to)
{
	const int end = std::min(v.end, (int)path.key.size());
	if (end - v.first < 2) return false;
	from = v.first ? path.key[v.first].t_us : 0;
	to = path.key[end - 1].t_us;
	return true;
}
// The sample times of a path from from to to: whole steps from the first key, and every key. The steps are those of the
// whole path, so the line does not shiver when the range moves.
void PathTimes(const SCamPath& path, int64_t from, int64_t to, std::vector<int64_t>& out)
{
	out.clear();
	const int64_t last = path.key.back().t_us, step = std::max(kPathStep, last / kPathSamples + 1);
	for (int64_t t = (from + step - 1) / step * step; t < last && t <= to; t += step) out.push_back(t);
	for (size_t k = 0; k < path.key.size(); ++k)
		if (path.key[k].t_us >= from && path.key[k].t_us <= to) out.push_back(path.key[k].t_us);
	std::sort(out.begin(), out.end());
	out.erase(std::unique(out.begin(), out.end()), out.end());
}
// The part of a line before the eye; false: there is none.
bool CutNear(const SCam& cam, SVec& a, SVec& b)
{
	const float da = cam.Depth(a) - kNearest * 1.01f, db = cam.Depth(b) - kNearest * 1.01f;
	if (da <= 0 && db <= 0) return false;
	if (da < 0) a = Lerp(a, b, da / (da - db));
	else if (db < 0) b = Lerp(b, a, db / (db - da));
	return true;
}

// Distance in pixels from a point to a projected line, its nearest place and the depth of that.
bool LineDistance(const SCam& cam, SVec a, SVec b, float px, float py, float& out_px, float& out_depth, SVec& out_at)
{
	float ax, ay, bx, by;
	if (!CutNear(cam, a, b) || !cam.Screen(a, ax, ay) || !cam.Screen(b, bx, by)) return false;
	const float dx = bx - ax, dy = by - ay, n = dx * dx + dy * dy;
	const float u = n > 0 ? Limit(((px - ax) * dx + (py - ay) * dy) / n, 0, 1) : 0;
	const float ex = ax + dx * u - px, ey = ay + dy * u - py;
	out_px = sqrtf(ex * ex + ey * ey);
	const float da = cam.Depth(a), db = cam.Depth(b);
	out_depth = da * db / (db + (da - db) * u);                  // on the screen 1 / depth is what is straight
	out_at = Lerp(a, b, da * u / (db + (da - db) * u));
	return true;
}

// Keeps the best of one kind: the nearest to the pointer, of two at the same distance the nearer to the eye.
struct SBest
{
	float px, depth;
	explicit SBest(float reach) : px(reach), depth(FLT_MAX) {}
	bool Better(float p, float d)
	{
		if (p > px + 0.01f || (p > px - 0.01f && d >= depth)) return false;
		px = std::min(p, px); depth = d;
		return true;
	}
};

void Hit(const SEdProject& p, const SEdSelection& sel, const SEdViewProj& view, float px, float py, float ui_scale, const std::vector<SEdShotShown>* shown, SEdHit& out)
{
	const SEdHit none = { eHitNone, -1, -1, -1, 0, 0 };
	out = none;
	const SCam cam(view);
	const float handle_reach = ui::kWorldHandleHitPx * ui_scale, path_reach = ui::kWorldTrailPickPx * ui_scale;
	float x, y, d, depth;
	SVec place;
	const auto view_of = [shown](int s) { return !shown ? SEdShotShown(true) : s < (int)shown->size() ? (*shown)[s] : SEdShotShown(); };
	const auto seen = [&p, &view_of](int s) { return EdIsPath(p.shots[s]) && !p.shots[s].path.key.empty() && view_of(s); };
	SHandle h;
	const bool handle = PlaceHandle(p, sel, cam, h) && seen(sel.shot);
	if (handle)
	{
		// The square of a plane under the pointer comes first, because it shortens the reach of the parts beside it.
		int plane = -1;
		float nearest = FLT_MAX;
		for (int a = 0; a < 3; ++a)
		{
			SVec corner[4];
			PlaneCorners(h, a, corner);
			float q[8];
			bool ok = !h.dim_plane[a];
			for (int i = 0; i < 4 && ok; ++i) ok = cam.Screen(corner[i], q[i * 2], q[i * 2 + 1]);
			int side = 0;                                        // inside: on the same side of all four edges
			for (int i = 0; i < 4 && ok; ++i)
			{
				const int j = (i + 1) % 4;
				side += (q[j * 2] - q[i * 2]) * (py - q[i * 2 + 1]) - (q[j * 2 + 1] - q[i * 2 + 1]) * (px - q[i * 2]) >= 0 ? 1 : -1;
			}
			depth = cam.Depth(Scale(Add(corner[0], corner[2]), 0.5f));
			if (ok && (side == 4 || side == -4) && depth < nearest) { nearest = depth; plane = a; }
		}
		const SCamShot& shot = p.shots[sel.shot];
		out.shot = sel.shot; out.key = h.key; out.depth = cam.Depth(h.at); out.t_us = EdPathStart(shot) + shot.path.key[h.key].t_us;
		const float centre_reach = plane < 0 ? handle_reach : kEdHandleCentreInPlane * ui_scale;
		if (cam.Screen(h.at, x, y) && (x - px) * (x - px) + (y - py) * (y - py) <= centre_reach * centre_reach) { out.kind = eHitCentre; return; }
		SBest axes(plane < 0 ? handle_reach : kEdHandleAxisInPlane * ui_scale);
		for (int a = 0; a < 3; ++a)
			if (!h.dim_axis[a] && LineDistance(cam, h.at, Add(h.at, Scale(Axis(a), h.length)), px, py, d, depth, place) && axes.Better(d, depth)) { out.kind = eHitAxis; out.axis = a; out.depth = depth; }
		if (out.kind) return;
		if (plane >= 0) { out.kind = eHitPlane; out.axis = plane; out.depth = nearest; return; }
		out = none;
	}
	float at[3];
	SBest dots(handle_reach), lines(path_reach);
	for (int s = 0; s < (int)p.shots.size(); ++s)
	{
		if (!seen(s)) continue;
		const CCamPath& path = EdBuiltPath(p.shots[s].path);
		for (int k = 0; k < (int)p.shots[s].path.key.size(); ++k)
		{
			if ((handle && s == sel.shot && k == h.key) || !KeyDrawn(view_of(s), sel, s, k)) continue;
			path.Position(p.shots[s].path.key[k].t_us, at);
			if (!cam.Screen(V(at), x, y) || Length(Sub(V(at), cam.eye)) < kEdHandleNear) continue;
			depth = cam.Depth(V(at));
			if (dots.Better(sqrtf((x - px) * (x - px) + (y - py) * (y - py)), depth)) { const SEdHit hit = { eHitKey, s, k, -1, depth, EdPathStart(p.shots[s]) + p.shots[s].path.key[k].t_us }; out = hit; }
		}
	}
	if (out.kind) return;
	std::vector<int64_t> times;
	for (int s = 0; s < (int)p.shots.size(); ++s)
	{
		int64_t from, to;
		if (!seen(s) || !LineTimes(p.shots[s].path, view_of(s), from, to)) continue;
		const CCamPath& path = EdBuiltPath(p.shots[s].path);
		PathTimes(p.shots[s].path, from, to, times);
		SVec before = V(0, 0, 0);
		for (size_t i = 0; i < times.size(); ++i)
		{
			path.Position(times[i], at);
			const SVec now = V(at);
			if (i && LineDistance(cam, before, now, px, py, d, depth, place) && lines.Better(d, depth))
			{
				const float whole = Length(Sub(now, before)), part = whole > 0 ? Limit(Length(Sub(place, before)) / whole, 0, 1) : 0;
				const SEdHit hit = { eHitPath, s, -1, -1, depth, EdPathStart(p.shots[s]) + times[i - 1] + (int64_t)((float)(times[i] - times[i - 1]) * part) };
				out = hit;
			}
			before = now;
		}
	}
}

// ---------------------------------------------------------------------------------------------
// Shapes whose width is in pixels
// ---------------------------------------------------------------------------------------------
inline SVec Across(const SCam& cam, const SVec& a, const SVec& b) { return Normalize(Cross(Sub(b, a), Sub(a, cam.eye))); }

void Band(CWorldDrawList& out, bool see, const SCam& cam, SVec a, SVec b, float px, Color ca, Color cb)
{
	if (!CutNear(cam, a, b)) return;
	const SVec side = Across(cam, a, b);
	if (Length(side) == 0) return;
	const SVec sa = Scale(side, px * 0.5f * cam.MetresPerPixel(a)), sb = Scale(side, px * 0.5f * cam.MetresPerPixel(b));
	out.QuadColors(see, Sub(a, sa), Sub(b, sb), Add(b, sb), Add(a, sa), ca, cb, cb, ca);
}
// With soft sides, for the few lines of handles and frusta.
void SoftBand(CWorldDrawList& out, bool see, const SCam& cam, SVec a, SVec b, float px, Color c)
{
	if (!CutNear(cam, a, b)) return;
	const SVec side = Across(cam, a, b);
	if (Length(side) == 0) return;
	const float ma = cam.MetresPerPixel(a), mb = cam.MetresPerPixel(b), in = px * 0.5f - 0.5f, edge = px * 0.5f + 0.5f;
	const Color none = WithAlpha(c, 0);
	const SVec ia = Scale(side, in * ma), ib = Scale(side, in * mb), ea = Scale(side, edge * ma), eb = Scale(side, edge * mb);
	out.Quad(see, Sub(a, ia), Sub(b, ib), Add(b, ib), Add(a, ia), c);
	out.QuadColors(see, Add(a, ia), Add(b, ib), Add(b, eb), Add(a, ea), c, c, none, none);
	out.QuadColors(see, Sub(a, ia), Sub(b, ib), Sub(b, eb), Sub(a, ea), c, c, none, none);
}
void Ring(CWorldDrawList& out, bool see, const SCam& cam, const SVec& p, float r0, float r1, Color c0, Color c1)
{
	const float m = cam.MetresPerPixel(p);
	const int segments = r1 < cam.Px(9) ? ui::kWorldCircleSegments / 2 : ui::kWorldCircleSegments;
	SVec last = V(0, 0, 0);
	for (int i = 0; i <= segments; ++i)
	{
		const float a = 6.2831853f * (float)i / (float)segments;
		const SVec d = Scale(Add(Scale(cam.right, sinf(a)), Scale(cam.up, cosf(a))), m);
		if (i && r0 > 0) out.QuadColors(see, Add(p, Scale(last, r0)), Add(p, Scale(d, r0)), Add(p, Scale(d, r1)), Add(p, Scale(last, r1)), c0, c0, c1, c1);
		else if (i) out.Tri(see, p, Add(p, Scale(last, r1)), Add(p, Scale(d, r1)), c0);
		last = d;
	}
}
void Disc(CWorldDrawList& out, bool see, const SCam& cam, const SVec& p, float r, Color c)
{
	Ring(out, see, cam, p, 0, r - 0.5f, c, c);
	Ring(out, see, cam, p, r - 0.5f, r + 0.5f, c, WithAlpha(c, 0));
}
void Circle(CWorldDrawList& out, bool see, const SCam& cam, const SVec& p, float r, float width, Color c)
{
	const Color none = WithAlpha(c, 0);
	Ring(out, see, cam, p, r - width * 0.5f - 0.5f, r - width * 0.5f + 0.5f, none, c);
	if (width > 1) Ring(out, see, cam, p, r - width * 0.5f + 0.5f, r + width * 0.5f - 0.5f, c, c);
	Ring(out, see, cam, p, r + width * 0.5f - 0.5f, r + width * 0.5f + 0.5f, c, none);
}
}
const size_t kEdDotVertices = 15 * ui::kWorldCircleSegments / 2;      // three small rings of half the segments: triangles, two of quads
const size_t kEdHotDotVertices = 18 * ui::kWorldCircleSegments;       // the ring around it: three rings of quads
namespace {

// The dot of a key, with the dark edge of the TAS editor's handles.
void Knob(CWorldDrawList& out, const SCam& cam, const SVec& p, float r, Color c, float alpha, bool hot)
{
	if (!cam.InView(p) || Length(Sub(p, cam.eye)) < kEdHandleNear) return;
	if (hot) { r += 1; Circle(out, true, cam, p, cam.Px(r + 5), cam.Px(2), WithAlpha(ui::kWhite, ui::kWorldDiscSelAlpha)); }
	const float in = cam.Px(r), edge = cam.Px(r + ui::kWorldHandleLine);
	const Color fill = WithAlpha(c, alpha), dark = WithAlpha(ui::kOnAccent, alpha);
	Ring(out, true, cam, p, 0, in - 0.5f, fill, fill);
	Ring(out, true, cam, p, in - 0.5f, in + 0.5f, fill, dark);
	Ring(out, true, cam, p, in + 0.5f, edge + 0.5f, dark, WithAlpha(dark, 0));
}

// ---------------------------------------------------------------------------------------------
// Parts of the world drawing
// ---------------------------------------------------------------------------------------------
// A place and where it is on the screen; not there: behind the eye.
struct SSpot { SVec at; float x, y; bool there; };
inline SSpot SpotOf(const SCam& cam, const SVec& p) { SSpot s = { p, 0, 0, false }; s.there = cam.Screen(p, s.x, s.y); return s; }
inline float Apart(const SSpot& a, const SSpot& b) { return sqrtf((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }
// Whether a line may be in the picture: not all behind the eye, not all beyond one side.
bool MayShow(const SCam& cam, const SSpot& a, const SSpot& b)
{
	if (!a.there || !b.there) return a.there || b.there;
	const float margin = cam.Px(ui::kWorldCullMarginPx);
	return !((a.x < -margin && b.x < -margin) || (a.y < -margin && b.y < -margin) || (a.x > cam.w + margin && b.x > cam.w + margin) || (a.y > cam.h + margin && b.y > cam.h + margin));
}

// The two lists of a frame and the number of vertices at which paths and keys stop.
struct SLists
{
	CWorldDrawList& depth; CWorldDrawList& see; size_t most;
	size_t Room() const { const size_t used = depth.VertexCount() + see.VertexCount(); return used < most ? most - used : 0; }
};

}
const size_t kEdStepVertices = 18, kEdTickVertices = 12;              // Band is a quad of 6: three of them, two of them
namespace {

// A place of the path at its sample step, the time there and the parts into which the step that ends here is split.
struct SSample { int64_t t; SSpot spot; int parts; };
// The places of a path at its sample steps. Returns the steps that may show, split ones in parts, when no limit holds.
size_t SamplePath(const SCamShot& shot, const SEdShotShown& view, const CCamPath& path, const SCam& cam, std::vector<SSample>& out)
{
	std::vector<int64_t> times;
	int64_t from, to;
	if (LineTimes(shot.path, view, from, to)) PathTimes(shot.path, from, to, times);
	out.clear();
	out.reserve(times.size());
	float at[3];
	size_t seen = 0;
	for (size_t i = 0; i < times.size(); ++i)
	{
		path.Position(times[i], at);
		SSample now = { times[i], SpotOf(cam, V(at)), 1 };
		if (i)
		{
			const SSpot& last = out.back().spot;
			const float apart = now.spot.there && last.there ? Apart(now.spot, last) : FLT_MAX;
			if (apart < cam.Px(ui::kWorldMinStepPx) && i + 1 < times.size()) continue;      // says nothing new
			// From close by a step of the samples is long, and the bend between its ends would be a corner.
			if (MayShow(cam, last, now.spot))
			{
				if (shot.path.curve != eCurveLinear) now.parts = (int)Limit(ceilf(apart / cam.Px(kPartPx)), 1, (float)kMaxParts);
				seen += now.parts;
			}
		}
		out.push_back(now);
	}
	return seen;
}

// The steps of a path that a room holds: what the rest of the shot leaves of it, and half of it when the rest wants more.
size_t StepsIn(size_t room, size_t rest) { return std::max(room / (2 * kEdStepVertices), room > rest ? (room - rest) / kEdStepVertices : 0); }

// Steps are split until split of them may show: two paths of 4096 keys from close by would build millions of places.
// rest: what ticks, keys and their guard take at the most; SIZE_MAX for a shot that leaves them half of the room.
void DrawPath(const SCamShot& shot, const CCamPath& path, const std::vector<SSample>& sample, size_t split, size_t rest, const CSpeedMap& film, const SCam& cam, float strong, bool hot, const SLists& lists)
{
	if (sample.empty()) return;                                  // no line, so no ticks
	CWorldDrawList& depth = lists.depth; CWorldDrawList& see = lists.see;
	std::vector<SSpot> line;
	line.reserve(sample.size());
	float at[3];
	size_t seen = 0;                                             // steps that may show, split ones in parts
	for (size_t i = 0; i < sample.size(); ++i)
	{
		const SSample& now = sample[i];
		if (i)
		{
			const bool may = MayShow(cam, sample[i - 1].spot, now.spot);
			const int parts = seen >= split ? 1 : now.parts;
			if (may) seen += parts;
			const int64_t before = sample[i - 1].t;
			for (int k = 1; k < parts; ++k) { path.Position(before + (now.t - before) * k / parts, at); line.push_back(SpotOf(cam, V(at))); }
		}
		line.push_back(now.spot);
	}
	std::vector<size_t> bands;                                   // from the place before each of these to it
	const auto find_bands = [&bands, &line, &cam]()
	{
		bands.clear();
		for (size_t i = 1; i < line.size(); ++i) if (MayShow(cam, line[i - 1], line[i])) bands.push_back(i);
	};
	find_bands();
	const size_t most_bands = StepsIn(lists.Room(), rest);
	// What has more steps than that is not cut off at its end:
	// steps that are short on the screen join, ever longer ones, so the whole path stays, only coarser.
	if (bands.size() > most_bands)
	{
		const std::vector<SSpot> fine = line;
		for (float least = cam.Px(ui::kWorldMinStepPx) * 1.5f; bands.size() > most_bands && least < cam.w + cam.h; least *= 1.5f)
		{
			line.assign(1, fine[0]);
			for (size_t i = 1; i < fine.size(); ++i)
				if (i + 1 == fine.size() || !fine[i].there || !line.back().there || Apart(fine[i], line.back()) >= least) line.push_back(fine[i]);
			find_bands();
		}
		if (bands.size() > most_bands) bands.resize(most_bands); // the last guard
	}
	const Color c = WithAlpha(hot ? Mix(kPathColor, ui::kWhite, 0.4f) : kPathColor, strong), dark = WithAlpha(ui::kWorldTrailRim, strong);
	const float core = cam.Px(hot ? ui::kWorldTrailPx + 1 : ui::kWorldTrailPx), rim = core + 2 * cam.Px(ui::kWorldTrailRimPx);
	for (size_t i = 0; i < bands.size(); ++i) Band(depth, false, cam, line[bands[i] - 1].at, line[bands[i]].at, rim, dark, dark);

	// A tick every second of film: their distance is the speed of the camera in the picture.
	const int64_t last = shot.path.key.back().t_us;
	const bool frozen = shot.kind == eShotFreeze;                // its path runs on film time already
	const int64_t start = frozen ? 0 : shot.t_first, film_start = frozen ? 0 : film.FilmOfDemo(start);
	const Color tick_color = WithAlpha(Mix(kPathColor, ui::kWhite, 0.55f), strong);
	const float apart = cam.Px(kTickWidth * 2.5f) * cam.Px(kTickWidth * 2.5f);
	float tx = -1e6f, ty = -1e6f;
	// The two bright passes come after the ticks and keep their room. The room that a shot gets holds them and its ticks
	// unless its path alone asks for more than that.
	for (int n = 1; n <= kMaxTicks && lists.Room() > bands.size() * 12 + 2 * kEdTickVertices; ++n)
	{
		const int64_t t = (frozen ? n * kFilmTick : film.DemoOfFilm(film_start + n * kFilmTick)) - start;
		if (t >= last || t > sample.back().t) break;
		float a[3], b[3], x, y;
		path.Position(t, a);
		path.Position(t + 20000 < last ? t + 20000 : t - 20000, b);
		const SVec p = V(a), side = Across(cam, p, V(b));
		if (Length(Sub(V(b), p)) < 1e-5f || Length(side) == 0 || !cam.Screen(p, x, y) || (x - tx) * (x - tx) + (y - ty) * (y - ty) < apart) continue;
		tx = x; ty = y;                                          // thinned as on the whole path, whatever its first shown key
		if (t < sample.front().t) continue;
		const float m = cam.MetresPerPixel(p), half = cam.Px(kTickPx * 0.5f), edge = cam.Px(ui::kWorldTrailRimPx);
		Band(depth, false, cam, Sub(p, Scale(side, (half + edge) * m)), Add(p, Scale(side, (half + edge) * m)), cam.Px(kTickWidth) + 2 * edge, dark, dark);
		Band(depth, false, cam, Sub(p, Scale(side, half * m)), Add(p, Scale(side, half * m)), cam.Px(kTickWidth), tick_color, tick_color);
	}
	for (size_t i = 0; i < bands.size(); ++i)
	{
		const SVec& a = line[bands[i] - 1].at; const SVec& b = line[bands[i]].at;
		Band(depth, false, cam, a, b, core, c, c);
		Band(see, true, cam, a, b, core, WithAlpha(c, kSeeThrough), WithAlpha(c, kSeeThrough));
	}
}

// A small pyramid from the camera's eye to its picture, with a wedge over the upper edge. False: not drawn, it is off
// the picture or the camera stands in it.
struct SFrustum { SVec eye, q[4], wedge[3]; };
bool FrustumOf(const SCam& cam, const SEdCamOut& key, SFrustum& out)
{
	const SVec eye = V(key.pose.pos), dir = V(key.pose.dir), up = V(key.pose.top), right = V(key.pose.right);
	if (!cam.InView(eye)) return false;
	const float size = Limit(cam.Px(kFrustumPx) * cam.MetresPerPixel(eye), kFrustumMin, kFrustumMax);
	if (Length(Sub(eye, cam.eye)) < size * 1.5f + kNearest) return false;
	const float v = Limit(tanf(Limit(key.fov_y_deg, 1, 170) * kRadPerDeg * 0.5f), 0.12f, 0.8f) * size, h = v * kEdDefaultAspect;
	const SVec middle = Add(eye, Scale(dir, size));
	out.eye = eye;
	for (int i = 0; i < 4; ++i) out.q[i] = Add(middle, Add(Scale(right, i == 0 || i == 3 ? -h : h), Scale(up, i < 2 ? v : -v)));
	const SVec base = Add(middle, Scale(up, v * 1.15f)), half = Scale(right, h * 0.36f);
	out.wedge[0] = Sub(base, half); out.wedge[1] = Add(base, half); out.wedge[2] = Add(base, Scale(up, h * 0.42f));
	return true;
}
}
const size_t kEdFrustumVertices = 6 + 8 * 6 + 3;                      // the picture, eight bands, the wedge
namespace {
void DrawFrustum(const SCam& cam, const SEdCamOut& key, bool see, Color c, float width, CWorldDrawList& out)
{
	SFrustum f;
	if (!FrustumOf(cam, key, f)) return;
	out.Quad(see, f.q[0], f.q[1], f.q[2], f.q[3], WithAlpha(c, 0.14f));
	for (int i = 0; i < 4; ++i)
	{
		for (int end = 0; end < 2; ++end)                        // soft sides only for the selected ones: there may be hundreds of keys
		{
			const SVec& from = end ? f.eye : f.q[(i + 1) % 4];
			if (see) SoftBand(out, see, cam, from, f.q[i], cam.Px(width), c); else Band(out, see, cam, from, f.q[i], cam.Px(width), c, c);
		}
	}
	out.Tri(see, f.wedge[0], f.wedge[1], f.wedge[2], c);
}
// Whether a frustum reaches into the circle that the handle's arrows span, with the reach of the pointer around it.
bool OverHandle(const SCam& cam, const SEdCamOut& key, const SHandle& h)
{
	SFrustum f;
	float cx, cy, x, y, reach = 0;
	if (!FrustumOf(cam, key, f) || !cam.Screen(h.at, cx, cy)) return false;
	for (int a = 0; a < 3; ++a)
		if (cam.Screen(Add(h.at, Scale(Axis(a), h.length)), x, y)) reach = std::max(reach, sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)));
	reach += cam.Px(ui::kWorldHandleHitPx);
	const SVec* points[8] = { &f.eye, &f.q[0], &f.q[1], &f.q[2], &f.q[3], &f.wedge[0], &f.wedge[1], &f.wedge[2] };
	for (int i = 0; i < 8; ++i)
		if (cam.Screen(*points[i], x, y) && (x - cx) * (x - cx) + (y - cy) * (y - cy) < reach * reach) return true;
	return false;
}

}
const size_t kEdLookVertices = 90 * 6;                                // the most dashes, a band each; the ring of a selected key comes on top
namespace {

// The dashes of a look-at line from a to b; none when the line may not show.
int LookDashes(const SCam& cam, const SSpot& a, const SSpot& b)
{
	if (!MayShow(cam, a, b)) return 0;
	const float length = a.there && b.there ? Apart(a, b) : 600;
	return (int)Limit(length / cam.Px(13), 3, (float)(kEdLookVertices / 6));
}

// The ring marks the target as it stood at the key's time: the target may be somewhere else by now.
void DrawLook(const SCam& cam, const SSpot& a, const SSpot& b, float alpha, bool ring, CWorldDrawList& out)
{
	const Color c = WithAlpha(ui::kCatLook, alpha);
	const SVec from = a.at, to = b.at;
	const int dashes = LookDashes(cam, a, b);
	if (!dashes) return;
	for (int i = 0; i < dashes; ++i)
		Band(out, false, cam, Lerp(from, to, (float)i / (float)dashes), Lerp(from, to, ((float)i + 0.6f) / (float)dashes), cam.Px(ui::kWorldThrowPx), c, c);
	if (!ring || !b.there) return;
	// A point on the ground: the mark stands a little before it, or the ground would cut it in half.
	const SVec mark = Add(to, Scale(Normalize(Sub(cam.eye, to)), std::min(cam.Px(24) * cam.MetresPerPixel(to), cam.Depth(to) * 0.3f)));
	Circle(out, false, cam, mark, cam.Px(6), cam.Px(ui::kWorldThrowRingPx), c);
	Disc(out, false, cam, mark, cam.Px(2), c);
}

void DrawTrail(const IEdModel& m, const SCam& cam, int64_t now, CWorldDrawList& out)
{
	// The places stand at whole tenths of a second, so the line does not crawl when the playhead moves.
	std::vector<int64_t> times(1, now);
	for (int64_t t = ((now > kTrailReach ? now - kTrailReach : 0) + kTrailStep - 1) / kTrailStep * kTrailStep; t <= now + kTrailReach; t += kTrailStep)
		if (t != now) times.push_back(t);
	std::sort(times.begin(), times.end());
	SVec before = V(0, 0, 0);
	float fast_before = 0, speed_before = 0;
	bool known = false;
	for (size_t i = 0; i < times.size(); ++i)
	{
		SEdActor a;
		const bool ok = m.Actor(times[i], a) && a.present;
		const SVec p = ok ? V(a.pos[0], a.pos[1] + kTrailLift, a.pos[2]) : before;
		const float speed = ok ? sqrtf(a.vel[0] * a.vel[0] + a.vel[2] * a.vel[2]) : 0, fast = ok ? Length(V(a.vel)) : 0;
		// No line over a teleport: the recording has a cut there, or it is farther than twice the speeds at both ends explain.
		if (ok && known && !m.ActorCut(times[i - 1], times[i]) && Length(Sub(p, before)) < 0.5f + (fast + fast_before) * 0.2f)
		{
			const float age0 = (float)(times[i - 1] - now) / (float)kTrailReach, age1 = (float)(times[i] - now) / (float)kTrailReach;
			const float part = times[i] > now ? kTrailAfter : 1;
			Band(out, false, cam, before, p, cam.Px(ui::kWorldTrailPx), WithAlpha(ui::SpeedColor(speed_before), part * (1 - 0.85f * age0 * age0)),
				WithAlpha(ui::SpeedColor(speed), part * (1 - 0.85f * age1 * age1)));
		}
		before = p; speed_before = speed; fast_before = fast; known = ok;
	}
}

void DrawHandle(const SCam& cam, const SHandle& h, const SEdHit& hover, int shot, CWorldDrawList& out)
{
	const bool mine = hover.shot == shot && hover.key == h.key;
	const float m = cam.MetresPerPixel(h.at), rim = cam.Px(ui::kWorldHandleLine);
	for (int a = 0; a < 3; ++a)                                  // the planes below the arrows
	{
		const bool hot = mine && hover.kind == eHitPlane && hover.axis == a;
		const float alpha = h.dim_plane[a] ? kDimAlpha : 1;
		const Color c = hot ? Mix(kAxisColor[a], ui::kWhite, 0.45f) : kAxisColor[a];
		SVec q[4];
		PlaneCorners(h, a, q);
		out.Quad(true, q[0], q[1], q[2], q[3], WithAlpha(c, (hot ? 0.75f : 0.38f) * alpha));
		for (int i = 0; i < 4; ++i) SoftBand(out, true, cam, q[i], q[(i + 1) % 4], cam.Px(hot ? 2.5f : 1.5f), WithAlpha(c, alpha));
	}
	int order[3] = { 0, 1, 2 };                                  // the arrow that points away first
	std::sort(order, order + 3, [&cam](int a, int b) { return Dot(Axis(a), cam.forward) > Dot(Axis(b), cam.forward); });
	for (int i = 0; i < 3; ++i)
	{
		const int a = order[i];
		const bool hot = mine && hover.kind == eHitAxis && hover.axis == a;
		const Color c = WithAlpha(hot ? Mix(kAxisColor[a], ui::kWhite, 0.45f) : kAxisColor[a], h.dim_axis[a] ? kDimAlpha : 1);
		const Color dark = WithAlpha(ui::kOnAccent, h.dim_axis[a] ? kDimAlpha : 0.9f);
		const SVec axis = Axis(a), tip = Add(h.at, Scale(axis, h.length)), side = Scale(Across(cam, h.at, tip), m), edge = Scale(axis, rim * m);
		// Head and gap are parts of the length too, so that an arrow seen from the front keeps its shape.
		const float head = std::min(cam.Px(hot ? kHeadPx + 3 : kHeadPx) * m, h.length * 0.3f), gap = std::min(cam.Px(kShaftFromPx) * m, h.length * 0.1f);
		const SVec neck = Sub(tip, Scale(axis, head)), from = Add(h.at, Scale(axis, gap));
		const float along = Dot(axis, Normalize(Sub(h.at, cam.eye))), flat = 0.5f + 0.5f * sqrtf(std::max(0.f, 1 - along * along));      // the head gets slimmer as it gets shorter
		const float px = cam.Px(hot ? ui::kWorldArrowPx + 2 : ui::kWorldArrowPx + 0.5f), half = cam.Px(hot ? kHeadHalfPx + 1.5f : kHeadHalfPx) * flat;
		SoftBand(out, true, cam, from, neck, px + 2 * rim, dark);
		out.Tri(true, Sub(Sub(neck, edge), Scale(side, half + rim * 1.6f)), Add(Sub(neck, edge), Scale(side, half + rim * 1.6f)), Add(tip, Scale(edge, 2.5f)), dark);
		SoftBand(out, true, cam, from, neck, px, c);
		out.Tri(true, Sub(neck, Scale(side, half)), Add(neck, Scale(side, half)), tip, c);
	}
	Knob(out, cam, h.at, ui::kWorldHandlePx * 0.5f, ui::kText, 1, mine && hover.kind == eHitCentre);
}

// The parameter along the line p + s u of the place nearest to a ray, and where on the ray that is. Unit vectors.
bool LineParam(const SVec& p, const SVec& u, const SVec& o, const SVec& d, float& s, float& t)
{
	const SVec w = Sub(p, o);
	const float b = Dot(u, d), uw = Dot(u, w), dw = Dot(d, w), denominator = 1 - b * b;
	if (!(denominator > 1e-6f)) return false;
	s = (b * dw - uw) / denominator;
	t = dw + s * b;
	return true;
}

// Whether a key looks at the actor or a puppet: to find where it looks the model reads the take.
bool Looks(const SCamKey& k) { return (k.look_kind == eLookActor || k.look_kind == eLookPuppet) && k.look_weight > 0; }
int LookingKeys(const SCamPath& path)
{
	int n = 0;
	for (size_t k = 0; k < path.key.size(); ++k)
		if (Looks(path.key[k])) ++n;
	return n;
}

// What the keys of a shot look like and what the shot needs, found once before the first shot is drawn.
struct SPlan
{
	int shot;
	bool selected;
	std::vector<SSample> sample;                             // of the path
	std::vector<SSpot> spot;                                 // of the keys
	std::vector<char> frustum, dot;                          // of each key: not too crowded to be drawn
	std::vector<char> looks;                                 // of each key: it has a look-at line ...
	std::vector<SSpot> aim;                                  // ... to here
	std::vector<SEdCamOut> at;                               // of each key with a frustum, when a key looks at what moves
	size_t want, grant, rest;                                // vertices: at the most, of them what is kept for it, and what is not path
};

}   // namespace

// ---------------------------------------------------------------------------------------------
// The functions of the headers
// ---------------------------------------------------------------------------------------------
void EdViewProjOf(const SEdCamOut& cam, float width, float height, float z_near, float z_far, SEdViewProj& out)
{
	const SMat4 view = LookTo(V(cam.pose.pos), V(cam.pose.dir), V(cam.pose.top)), proj = Perspective(cam.fov_y_deg, width / height, z_near, z_far);
	memcpy(out.view, view.m, sizeof(out.view)); memcpy(out.proj, proj.m, sizeof(out.proj));
	memcpy(out.eye, cam.pose.pos, sizeof(out.eye));
	out.width = width; out.height = height;
}

bool EdGizmoPosition(const SEdProject& p, const SEdSelection& sel, float out[3])
{
	const int key = HandleKey(p, sel);
	if (key < 0) return false;
	memcpy(out, p.shots[sel.shot].path.key[key].pos, 3 * sizeof(float));
	return true;
}

void EdShotsShown(const SEdProject& p, const SEdSelection& sel, const IEdModel& m, int64_t t_us, std::vector<SEdShotShown>& shown)
{
	const int limit = m.PointLimit();
	shown.assign(p.shots.size(), SEdShotShown(false, 0, limit ? 0 : INT_MAX));      // with a limit: no key so far
	std::vector<SEdSegment> levels;
	SEdSegment now = {}, s = {};
	const int64_t picture = m.PictureTime(t_us);                 // a held picture shows the level before
	for (int i = 0, n = m.SegmentCount(); i < n; ++i)
	{
		m.Segment(i, s);
		if (!EdRecordedCameraSegment(s)) continue;               // a tutorial over a level shows that level
		levels.push_back(s);
		if (picture >= s.t0_us && picture <= s.t1_us) now = s;
	}
	if (!now.level[0]) return;
	const int64_t end = s.t1_us;                                 // of the take
	std::vector<std::pair<int64_t, int> > near_first;            // time from t, shot
	for (int i = 0; i < (int)p.shots.size(); ++i)
	{
		const SCamShot& shot = p.shots[i];
		if (!EdIsPath(shot) || shot.path.key.empty()) continue;
		const int64_t t = m.PictureTime(shot.kind == eShotFreeze ? shot.t_in : shot.t_first);
		bool here = false;
		for (size_t k = 0; !here && k < levels.size(); ++k)
			here = EdInSegment(levels[k], levels[k].t1_us == end, t) && !strcmp(levels[k].level, now.level);
		if (here) near_first.push_back(std::make_pair(t_us < shot.t_in ? shot.t_in - t_us : t_us > shot.t_out ? t_us - shot.t_out : 0, i));
	}
	// Of equals as EdShotAt picks: the one that begins last, then the later in the project.
	std::sort(near_first.begin(), near_first.end(), [&p](const std::pair<int64_t, int>& a, const std::pair<int64_t, int>& b)
	{
		if (a.first != b.first) return a.first < b.first;
		if (p.shots[a.second].t_in != p.shots[b.second].t_in) return p.shots[a.second].t_in > p.shots[b.second].t_in;
		return a.second > b.second;
	});
	// The keys nearest to t of all these shots together, on both sides of it: the limit's, or all if it is 0. Of one shot
	// no more than reach on each side can be among them.
	const int reach = limit ? limit : kEdPointsNear;
	std::vector<std::pair<int64_t, std::pair<int, int> > > before, after;    // time of the key, shot and key
	for (size_t n = 0; n < near_first.size(); ++n)
	{
		const int i = near_first[n].second;
		const std::vector<SCamKey>& key = p.shots[i].path.key;
		const int64_t start = EdPathStart(p.shots[i]);
		const int next = (int)(std::upper_bound(key.begin(), key.end(), t_us - start, [](int64_t t, const SCamKey& k) { return t < k.t_us; }) - key.begin());
		for (int k = std::max(0, next - reach); k < std::min((int)key.size(), next + reach); ++k)
			(k < next ? before : after).push_back(std::make_pair(start + key[k].t_us, std::make_pair(i, k)));
	}
	std::sort(before.begin(), before.end());
	std::sort(after.begin(), after.end());
	const int befores = (int)before.size(), afters = (int)after.size();
	const int take_after = limit ? std::min(afters, std::max(limit / 2, limit - befores)) : afters;
	const int take_before = limit ? std::min(befores, limit - take_after) : befores;
	// The n-th key from t: its shot's run grows to hold it, and the nearest are shown whatever they cost.
	const auto take = [&shown](const std::pair<int, int>& at, int n)
	{
		SEdShotShown& v = shown[at.first];
		v.first = v.end ? std::min(v.first, at.second) : at.second;
		v.end = std::max(v.end, at.second + 1);
		if (n < kEdPointsNear) v.shown = true;
	};
	for (int n = 0; n < take_before; ++n) take(before[befores - 1 - n].second, n);
	for (int n = 0; n < take_after; ++n) take(after[n].second, n);
	const int at = EdShotAt(p, t_us);
	const int chosen = sel.kind == eSelShot || sel.kind == eSelKeys ? sel.shot : -1;
	// Those are shown whatever they cost; then the nearest, as long as all together do not cost too much. The cost does not
	// depend on the view, or paths would come and go while the camera turns.
	const auto cost = [&p, &shown](int i)                        // of what is drawn of it
	{
		const std::vector<SCamKey>& key = p.shots[i].path.key;
		const int first = shown[i].first, end = std::min(shown[i].end, (int)key.size());
		if (end <= first) return (int64_t)0;
		return std::min<int64_t>(kPathSamples, (key[end - 1].t_us - (first ? key[first].t_us : 0)) / kPathStep + 1) + 4 * (int64_t)(end - first);
	};
	const auto looking = [&p, &sel, &shown](int i)               // of the keys that are drawn, the selected ones too
	{
		int64_t n = 0;
		for (int k = 0; k < (int)p.shots[i].path.key.size(); ++k)
			if (((k >= shown[i].first && k < shown[i].end) || KeyDrawn(shown[i], sel, i, k)) && Looks(p.shots[i].path.key[k])) ++n;
		return n;
	};
	int64_t total = 0, looks = 0;
	for (size_t n = 0; n < near_first.size(); ++n)
	{
		const int i = near_first[n].second;
		if (i == at || i == chosen) shown[i].shown = true;
		if (shown[i]) { total += cost(i); looks += looking(i); }
	}
	for (size_t n = 0; n < near_first.size(); ++n)
	{
		const int i = near_first[n].second;
		if (shown[i] || !shown[i].end) continue;                 // there already, or the limit left it no key
		// More of them than the model keeps read would be read anew every frame.
		if (looking(i) && looks + looking(i) > kLookKeys) continue;
		total += cost(i);
		if (total > kAllSamples) break;
		shown[i].shown = true;
		looks += looking(i);
	}
}

void EdGizmoHit(const SEdProject& p, const SEdSelection& sel, const SEdViewProj& vp, float px, float py, float ui_scale, SEdHit& out) { Hit(p, sel, vp, px, py, ui_scale, 0, out); }
void EdGizmoHit(const SEdProject& p, const SEdSelection& sel, const SEdViewProj& vp, float px, float py, float ui_scale, const std::vector<SEdShotShown>& shown, SEdHit& out)
{
	Hit(p, sel, vp, px, py, ui_scale, &shown, out);
}

void EdKeyPlaces(const SEdProject& p, const SEdSelection& sel, const SEdViewProj& vp, const std::vector<SEdShotShown>& shown, std::vector<SEdKeyPlace>& out)
{
	out.clear();
	const SCam cam(vp);
	for (int i = 0; i < (int)p.shots.size() && i < (int)shown.size(); ++i)
	{
		if (!shown[i] || !EdIsPath(p.shots[i]) || p.shots[i].path.key.empty()) continue;
		const CCamPath& path = EdBuiltPath(p.shots[i].path);
		for (int k = 0; k < (int)p.shots[i].path.key.size(); ++k)
		{
			if (!KeyDrawn(shown[i], sel, i, k)) continue;
			float at[3];
			path.Position(p.shots[i].path.key[k].t_us, at);
			SEdKeyPlace place = { i, k, 0, 0, cam.Depth(V(at)) };
			if (!cam.Screen(V(at), place.x, place.y) || Length(Sub(V(at), cam.eye)) < kEdHandleNear || place.x < 0 || place.y < 0 || place.x >= cam.w || place.y >= cam.h) continue;
			out.push_back(place);
		}
	}
}

void EdTickPlaces(const SEdProject& p, const SEdViewProj& vp, const std::vector<SEdShotShown>& shown, std::vector<SEdTickPlace>& out)
{
	out.clear();
	const SCam cam(vp);
	CSpeedMap film;
	film.Build(p.speed.empty() ? 0 : &p.speed[0], (int)p.speed.size());
	for (int i = 0; i < (int)p.shots.size() && i < (int)shown.size(); ++i)
	{
		const SCamShot& shot = p.shots[i];
		int64_t from, to;
		if (!shown[i] || !EdIsPath(shot) || !LineTimes(shot.path, shown[i], from, to)) continue;
		const CCamPath& path = EdBuiltPath(shot.path);
		// The times of the ticks as DrawPath has them.
		const int64_t last = shot.path.key.back().t_us;
		const bool frozen = shot.kind == eShotFreeze;
		const int64_t start = frozen ? 0 : shot.t_first, film_start = frozen ? 0 : film.FilmOfDemo(start);
		for (int n = 5; n <= kMaxTicks; n += 5)
		{
			const int64_t t = (frozen ? n * kFilmTick : film.DemoOfFilm(film_start + n * kFilmTick)) - start;
			if (t >= last || t > to) break;
			if (t < from) continue;
			float at[3];
			path.Position(t, at);
			SEdTickPlace place = { i, n, 0, 0 };
			if (!cam.Screen(V(at), place.x, place.y) || place.x < 0 || place.y < 0 || place.x >= cam.w || place.y >= cam.h) continue;
			out.push_back(place);
		}
	}
}

bool EdGizmoDrag(const SEdHit& hit, const SEdViewProj& vp, const float key_pos[3], float px0, float py0, float px, float py, bool fine, bool grid, float delta_out[3])
{
	const SCam cam(vp);
	const SVec at = V(key_pos);
	SVec o0, d0, o1, d1, delta;
	cam.Ray(px0, py0, o0, d0);
	cam.Ray(px, py, o1, d1);
	bool moves[3] = { true, true, true };
	if (hit.kind == eHitAxis && hit.axis >= 0 && hit.axis < 3)
	{
		const SVec u = Axis(hit.axis);
		float s0, s1, t0, t1;
		if (!LineParam(at, u, o0, d0, s0, t0) || !LineParam(at, u, o1, d1, s1, t1) || t0 <= 0 || t1 <= 0) return false;
		delta = Scale(u, s1 - s0);
		for (int i = 0; i < 3; ++i) moves[i] = i == hit.axis;
	}
	else if (hit.kind == eHitCentre || (hit.kind == eHitPlane && hit.axis >= 0 && hit.axis < 3))
	{
		const SVec n = hit.kind == eHitCentre ? cam.forward : Axis(hit.axis);
		float t0, t1;
		if (!RayPlane(o0, d0, at, n, t0) || !RayPlane(o1, d1, at, n, t1) || t1 > kEdHandleFar) return false;
		delta = Sub(Add(o1, Scale(d1, t1)), Add(o0, Scale(d0, t0)));
		if (hit.kind == eHitPlane) moves[hit.axis] = false;
	}
	else return false;
	if (!(Length(delta) < kEdHandleFar)) return false;
	if (fine) delta = Scale(delta, ui::kDragFine);
	const float way[3] = { delta.x, delta.y, delta.z }, step = fine ? kEdGridStep * ui::kDragFine : kEdGridStep;
	for (int i = 0; i < 3; ++i) delta_out[i] = !moves[i] ? 0 : grid ? SnapValue(key_pos[i] + way[i], step) - key_pos[i] : way[i];
	return true;
}

void EdWorldDraw(const SEdState& s, const SEdProject& p, const IEdModel& m, const SEdViewProj& vp, const SEdHit& hover, CWorldDrawList& depth_tested, CWorldDrawList& see_through)
{
	if (s.play.playing && s.view.active == eViewPath) return;
	const SCam cam(vp);
	std::vector<SEdShotShown> shown;
	EdShotsShown(p, s.sel, m, s.play.t_us, shown);
	CSpeedMap film;
	film.Build(p.speed.empty() ? 0 : &p.speed[0], (int)p.speed.size());
	if (s.trail) DrawTrail(m, cam, s.play.t_us, depth_tested);

	const bool any = s.sel.kind == eSelShot || s.sel.kind == eSelKeys;
	const auto chosen = [&s](int k) { return s.sel.kind == eSelKeys && std::binary_search(s.sel.keys.begin(), s.sel.keys.end(), k); };
	SHandle h = {};
	const bool handle = s.sel.kind == eSelKeys && s.sel.shot >= 0 && s.sel.shot < (int)shown.size() && shown[s.sel.shot] && PlaceHandle(p, s.sel, cam, h);
	// The farthest in time first, so the nearest lies on top; the selected shot over all of them.
	std::vector<std::pair<int64_t, int> > order;                 // minus the time from the playhead, shot
	for (int i = 0; i < (int)p.shots.size(); ++i)
	{
		const SCamShot& shot = p.shots[i];
		if (!shown[i] || shot.path.key.empty()) continue;
		const int64_t t = s.play.t_us, apart = t < shot.t_in ? shot.t_in - t : t > shot.t_out ? t - shot.t_out : 0;
		const bool selected = any && s.sel.shot == i;
		order.push_back(std::make_pair(selected ? INT64_MAX : -apart, i));
	}
	// Of equals the one that begins last lies on top, as EdShotAt picks.
	std::sort(order.begin(), order.end(), [&p](const std::pair<int64_t, int>& a, const std::pair<int64_t, int>& b)
	{
		if (a.first != b.first) return a.first < b.first;
		if (p.shots[a.second].t_in != p.shots[b.second].t_in) return p.shots[a.second].t_in < p.shots[b.second].t_in;
		return a.second < b.second;
	});
	// What each shot needs at the most: never less than is drawn of it, and with room for its path as DrawPath asks for it.
	// Kept too: a path has thousands of places.
	static std::vector<SPlan>& plan = *new std::vector<SPlan>;
	plan.resize(order.size());
	std::vector<size_t> asked;                                   // the wants of the shots that are not selected
	for (size_t n = 0; n < order.size(); ++n)
	{
		SPlan& found = plan[n];
		const int i = found.shot = order[n].second;
		const bool selected = found.selected = any && s.sel.shot == i;
		const SCamShot& shot = p.shots[i];
		const CCamPath& path = EdBuiltPath(shot.path);           // one lookup for the plan: it compares every key
		const size_t steps = SamplePath(shot, shown[i], path, cam, found.sample);
		const int count = (int)shot.path.key.size();
		float p3[3];
		// Of keys that stand closer than apart on the screen the first one counts; a selected one gives way to selected ones only.
		SSpot last = { V(0, 0, 0), 0, 0, false };
		bool last_mine = false;
		const auto crowded = [&last, &last_mine, &cam](const SSpot& now, bool mine, float apart)
		{
			if (now.there && last.there && (last_mine || !mine) && Apart(now, last) < cam.Px(apart)) return true;
			if (now.there) { last = now; last_mine = mine; }
			return false;
		};
		// Which keys are too crowded goes by the order of the keys and never by the playhead, or frusta would come and go
		// while it moves. With srm_demos_shotpath_limit only the drawn keys count, so crowded ones may change with the range.
		std::vector<SSpot>& spot = found.spot;
		spot.resize(count); found.frustum.resize(count); found.dot.resize(count);
		for (int k = 0; k < count; ++k)
		{
			path.Position(shot.path.key[k].t_us, p3);
			spot[k] = SpotOf(cam, V(p3));
			found.frustum[k] = KeyDrawn(shown[i], s.sel, i, k) && !crowded(spot[k], selected && chosen(k), kFrustaApartPx);      // one that is not drawn crowds out none
		}
		last.there = false;
		for (int k = 0; k < count; ++k)
			found.dot[k] = KeyDrawn(shown[i], s.sel, i, k) && (!crowded(spot[k], selected && chosen(k), kKnobsApartPx) || (hover.kind == eHitKey && hover.shot == i && hover.key == k));
		found.looks.assign(count, 0); found.aim.resize(count);
		// What looks at the actor or a puppet makes the model read the take, which keeps only so much of what it read. So the
		// camera of each key is found here, at once with its look-at line, and not again when it is drawn.
		const bool moving = LookingKeys(shot.path) > 0;
		found.at.resize(moving ? count : 0);
		for (int k = 0; k < count; ++k)
		{
			const SCamKey& key = shot.path.key[k];
			if (moving && found.frustum[k] && cam.InView(spot[k].at)) EdCamPath(shot, path, m, EdPathStart(shot) + key.t_us, found.at[k]);
			if (!found.frustum[k] || !(key.mask & eCamDir) || key.look_kind == eLookNone || !(key.look_weight > 0)) continue;
			float to[3] = { key.look_point[0], key.look_point[1], key.look_point[2] };
			if (key.look_kind != eLookPoint && !m.Target(key.look_kind, key.look_name, key.look_ordinal, shot.kind == eShotFreeze ? shot.t_in : EdPathStart(shot) + key.t_us, to)) continue;
			found.looks[k] = 1;
			found.aim[k] = SpotOf(cam, Add(V(to), V(key.look_offset)));
		}
		found.want = found.grant = 0;
		found.rest = SIZE_MAX;
		if (selected) continue;                                  // it gets the whole budget, half of it for its path at the least
		size_t keys = 0;
		for (int k = 0; k < count; ++k)
		{
			const bool in = (found.frustum[k] || found.dot[k]) && cam.InView(spot[k].at);
			if (found.frustum[k] && in) keys += kEdFrustumVertices;
			if (found.looks[k]) keys += (size_t)LookDashes(cam, spot[k], found.aim[k]) * 6;
			if (found.dot[k] && in) keys += kEdDotVertices + (hover.kind == eHitKey && hover.shot == i && hover.key == k ? kEdHotDotVertices : 0);
		}
		// The ticks: no more than one per second of film of the line, and their guard wants a little over them.
		const int64_t begin = found.sample.empty() ? 0 : found.sample.front().t, end = found.sample.empty() ? 0 : found.sample.back().t;
		const int64_t film_long = shot.kind == eShotFreeze ? end - begin : film.FilmOfDemo(shot.t_first + end) - film.FilmOfDemo(shot.t_first + begin);
		const size_t ticks = (size_t)std::min<int64_t>(kMaxTicks, film_long / kFilmTick + 1), body = steps * kEdStepVertices;
		found.rest = ticks * kEdTickVertices + keys + 2 * kEdTickVertices + 1;
		found.want = body + found.rest;
		asked.push_back(found.want);
	}
	// The level at which the shots that need more get equal parts of what those that need less leave; none when all fits.
	const size_t theirs = kEdWorldVertices / 4 * 3, trail = depth_tested.VertexCount() + see_through.VertexCount();
	size_t left = trail < theirs ? theirs - trail : 0, level = SIZE_MAX, kept = 0;   // kept: of the shots still to draw
	std::sort(asked.begin(), asked.end());
	for (size_t n = 0; n < asked.size(); ++n)
	{
		if (asked[n] > left / (asked.size() - n)) { level = left / (asked.size() - n); break; }
		left -= asked[n];
	}
	for (size_t n = 0; n < plan.size(); ++n)
		if (!plan[n].selected) kept += plan[n].grant = std::min(plan[n].want, level);
	const size_t all_kept = kept;
	// The keys of one shot, drawn aside: their frusta and look-at lines in both passes, and their dots. Kept, so they do not
	// grow anew every frame. Never destroyed: at the end of the game the memory manager may be gone before this module.
	struct SScratch { CWorldDrawList depth, see, dots; };
	static SScratch& aside = *new SScratch;
	struct SPart { SWorldMark from[3], to[3]; bool fits; };      // where one key stands in the three of them
	for (size_t n = 0; n < plan.size(); ++n)
	{
		const SPlan& found = plan[n];
		const int i = found.shot;
		const bool selected = found.selected, hot = hover.kind == eHitPath && hover.shot == i;
		const float strong = selected || hot ? 1 : ui::kWorldPaleAlpha;
		const SCamShot& shot = p.shots[i];
		// A shot that is not selected may take all of their three quarters but what is kept for those after it, so what is
		// spare or left over is open to everyone and none of them vanishes.
		kept -= found.grant;
		const size_t most = selected ? kEdWorldVertices : theirs - std::min(theirs, kept);
		// All of it is split when everything fits, else by what is kept, which only the few vertices of the trail move as
		// the playhead does.
		const size_t split = selected ? (kEdWorldVertices - std::min(kEdWorldVertices, trail + all_kept)) / (2 * kEdStepVertices)
		                   : level == SIZE_MAX ? SIZE_MAX : StepsIn(found.grant, found.rest);
		const SLists lists = { depth_tested, see_through, most };
		const CCamPath& path = EdBuiltPath(shot.path);           // looked up again: no reference is held over other lookups
		DrawPath(shot, path, found.sample, split, found.rest, film, cam, strong, hot, lists);
		const int64_t start = EdPathStart(shot);
		const int count = (int)shot.path.key.size();
		const std::vector<SSpot>& spot = found.spot;
		const std::vector<char>& frustum = found.frustum;
		const std::vector<char>& dot = found.dot;
		// When they do not all fit, those nearest in time to the playhead come first; the selected ones before the others
		// and the hovered one before all, and among the selected ones again the nearest.
		std::vector<std::pair<std::pair<int, int64_t>, int> > keys;      // rank and time from the playhead, key
		keys.reserve(count);
		for (int k = 0; k < count; ++k)
		{
			const int64_t apart = start + shot.path.key[k].t_us - s.play.t_us;
			const int rank = hover.kind == eHitKey && hover.shot == i && hover.key == k ? 0 : selected && chosen(k) ? 1 : 2;
			keys.push_back(std::make_pair(std::make_pair(rank, apart < 0 ? -apart : apart), k));
		}
		std::sort(keys.begin(), keys.end());
		aside.depth.Clear(); aside.see.Clear(); aside.dots.Clear();
		std::vector<SPart> part(count, SPart());
		for (size_t j = 0; j < keys.size(); ++j)
		{
			const int k = keys[j].second;
			const SCamKey& key = shot.path.key[k];
			const bool mine = selected && chosen(k), hot_key = hover.kind == eHitKey && hover.shot == i && hover.key == k;
			const SVec eye = spot[k].at;
			SPart& mine_at = part[k];
			mine_at.from[0] = aside.depth.Mark(); mine_at.from[1] = aside.see.Mark(); mine_at.from[2] = aside.dots.Mark();
			if (frustum[k])
			{
				if (cam.InView(eye))
				{
					SEdCamOut at;
					if (found.at.empty()) EdCamPath(shot, path, m, start + key.t_us, at); else at = found.at[k];
					// Under its handle the frustum is half as strong: both lie at one place, and the handle is what is used.
					if (mine) DrawFrustum(cam, at, true, WithAlpha(ui::kAccent, handle && k == h.key ? 0.5f : 1), 2, aside.see);
					else DrawFrustum(cam, at, false, WithAlpha(Mix(kPathColor, ui::kWhite, 0.25f), 0.9f * strong * strong), 1.5f, aside.depth);
				}
				if (found.looks[k]) DrawLook(cam, spot[k], found.aim[k], mine ? 1 : 0.6f * strong, mine, aside.depth);
			}
			if (dot[k]) Knob(aside.dots, cam, eye, kDotR, mine ? ui::kAccent : kPathColor, strong, hot_key);
			// Frustum and dot of a key go together.
			if (aside.depth.VertexCount() + aside.see.VertexCount() + aside.dots.VertexCount() > lists.Room()) break;
			mine_at.to[0] = aside.depth.Mark(); mine_at.to[1] = aside.see.Mark(); mine_at.to[2] = aside.dots.Mark();
			mine_at.fits = true;
		}
		// Into the picture in the order of the keys: the lists are painted without a depth write, so the order is seen,
		// and it must not turn round while the playhead moves. The dots over the frusta.
		for (int k = 0; k < count; ++k)
			if (part[k].fits)
			{
				depth_tested.Append(aside.depth, part[k].from[0], part[k].to[0]);
				see_through.Append(aside.see, part[k].from[1], part[k].to[1]);
			}
		for (int k = 0; k < count; ++k)
			if (part[k].fits) see_through.Append(aside.dots, part[k].from[2], part[k].to[2]);
	}
	// The camera at the playhead. A selected key that stands there shows it already.
	const int now = EdShotAt(p, s.play.t_us);
	if (now >= 0 && shown[now] && !p.shots[now].path.key.empty())
	{
		const SCamShot& shot = p.shots[now];
		const int64_t t = s.play.t_us - EdPathStart(shot);
		bool there = false;
		for (size_t i = 0; s.sel.kind == eSelKeys && s.sel.shot == now && i < s.sel.keys.size(); ++i)
			there = there || (s.sel.keys[i] >= 0 && s.sel.keys[i] < (int)shot.path.key.size() && shot.path.key[s.sel.keys[i]].t_us == t);
		SEdCamOut at;
		EdCamPath(shot, EdBuiltPath(shot.path), m, s.play.t_us, at);
		// Over the handle it is a quarter as strong: after T and a step of a frame it stands right beside it, and the handle is what is used.
		if (!there) DrawFrustum(cam, at, true, handle && OverHandle(cam, at, h) ? WithAlpha(ui::kWhite, kDimAlpha) : ui::kWhite, 2.5f, see_through);
	}
	if (handle) DrawHandle(cam, h, hover, s.sel.shot, see_through);
}

}}
