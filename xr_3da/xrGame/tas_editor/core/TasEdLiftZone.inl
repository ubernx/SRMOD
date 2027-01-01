// Definitions of TasEdLiftZone.h. Compiled once per program: by the game module through
// TasEdFrontendUnit.cpp, by a standalone test through its only source file. Needs the definitions
// of TasEdGeometry.inl in the same program.
//
// In the game module every double below is x87 arithmetic held at 24 bits (the module is built with
// /arch:SSE, the engine sets FPU::m24r): a double is no wider than a float there. So no product is
// taken of absolute world coordinates: every side test, area, offset and support value works on
// differences from a corner or a point of the polygon at hand (spec 15.1 runs the test in both forms).

#include <math.h>
#include <algorithm>
#include "TasEdLiftZone.h"

namespace tased {
namespace liftzone {

namespace liftzone_detail {

struct SNormal { double x, y, z; };

// The engine normal (b - a) x (c - b) in double: every component is widened before the first product.
inline SNormal NormalOf(const STri& t)
{
	const double s0x = (double)t.b.x - (double)t.a.x, s0y = (double)t.b.y - (double)t.a.y, s0z = (double)t.b.z - (double)t.a.z;
	const double s1x = (double)t.c.x - (double)t.b.x, s1y = (double)t.c.y - (double)t.b.y, s1z = (double)t.c.z - (double)t.b.z;
	SNormal n = { s0y * s1z - s0z * s1y, s0z * s1x - s0x * s1z, s0x * s1y - s0y * s1x };
	return n;
}

inline double LengthOf(const SNormal& n) { return sqrt(n.x * n.x + n.y * n.y + n.z * n.z); }
inline float  Smaller(float a, float b) { return a < b ? a : b; }

// The distance from p to the segment a..b in x and z only.
inline float PlanSegmentDistance(const SVec& p, const SVec& a, const SVec& b)
{
	const double dx = (double)b.x - a.x, dz = (double)b.z - a.z;
	const double px = (double)p.x - a.x, pz = (double)p.z - a.z;
	const double len2 = dx * dx + dz * dz;
	double s = len2 > 0 ? (px * dx + pz * dz) / len2 : 0;
	s = s < 0 ? 0 : (s > 1 ? 1 : s);
	const double ex = px - s * dx, ez = pz - s * dz;
	return (float)sqrt(ex * ex + ez * ez);
}

// The distance from p to the segment a..b in space.
inline float SegmentDistance(const SVec& p, const SVec& a, const SVec& b)
{
	const double dx = (double)b.x - a.x, dy = (double)b.y - a.y, dz = (double)b.z - a.z;
	const double px = (double)p.x - a.x, py = (double)p.y - a.y, pz = (double)p.z - a.z;
	const double len2 = dx * dx + dy * dy + dz * dz;
	double s = len2 > 0 ? (px * dx + py * dy + pz * dz) / len2 : 0;
	s = s < 0 ? 0 : (s > 1 ? 1 : s);
	const double ex = px - s * dx, ey = py - s * dy, ez = pz - s * dz;
	return (float)sqrt(ex * ex + ey * ey + ez * ez);
}

// p - a, widened.
inline SNormal From(const SVec& a, const SVec& p) { SNormal d = { (double)p.x - a.x, (double)p.y - a.y, (double)p.z - a.z }; return d; }
inline double  DotOf(const SNormal& u, const SNormal& v) { return u.x * v.x + u.y * v.y + u.z * v.z; }
inline SNormal CrossOf(const SNormal& u, const SNormal& v) { SNormal n = { u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x }; return n; }

const double kMinPolyArea = 1e-8;   // ClipHalfPlane: a smaller result is empty
const double kMinSegment  = 1e-5;   // SegmentInsideConvex, SegmentOutsideConvex: a shorter part is none

// The outward normal of the edge a..b of a counter-clockwise polygon (the inside is on its left):
// (dz, -dx), not normalised.
inline SPlan OutwardNormal(const SPlan& a, const SPlan& b) { SPlan n = { b.z - a.z, a.x - b.x }; return n; }

// The parameters t0 < t1 of the part of a + t * (b - a), t in 0..1, inside the counter-clockwise q
// (Cyrus-Beck); false when there is no such part. Edges of q without length are skipped.
inline bool InsideParams(const SPlan& a, const SPlan& b, const TPoly& q, double& t0, double& t1)
{
	if (q.size() < 3)
		return false;
	t0 = 0; t1 = 1;
	const double dx = (double)b.x - a.x, dz = (double)b.z - a.z;
	for (size_t i = 0; i < q.size(); ++i)
	{
		const SPlan& e0 = q[i];
		const SPlan& e1 = q[(i + 1) % q.size()];
		const SPlan n = OutwardNormal(e0, e1);
		if (n.x == 0 && n.z == 0)
			continue;
		const double fa = (double)n.x * ((double)a.x - e0.x) + (double)n.z * ((double)a.z - e0.z);   // above 0: a is outside
		const double den = (double)n.x * dx + (double)n.z * dz;
		if (den == 0)
		{
			if (fa > 0)
				return false;
			continue;
		}
		const double t = -fa / den;
		if (den > 0) { if (t < t1) t1 = t; }   // leaving through this edge
		else         { if (t > t0) t0 = t; }   // entering through this edge
		if (!(t0 < t1))
			return false;
	}
	return true;
}

inline SPlan PointAt(const SPlan& a, const SPlan& b, double t)
{
	SPlan p = { (float)(a.x + t * ((double)b.x - a.x)), (float)(a.z + t * ((double)b.z - a.z)) };
	return p;
}

inline double PlanLength(const SPlan& a, const SPlan& b)
{
	const double dx = (double)b.x - a.x, dz = (double)b.z - a.z;
	return sqrt(dx * dx + dz * dz);
}

// The part of in with n.x * (x - o.x) + n.z * (z - o.z) <= d: the half-plane relative to the point o, so
// that far from the world's origin the side test is a product of differences. As ClipHalfPlane.
void ClipRelative(const TPoly& in, double nx, double nz, const SPlan& o, double d, TPoly& out);

// One exact half-plane of a footprint: the plan points with nx * (x - o.x) + nz * (z - o.z) <= d, in the
// form of ClipRelative. The footprint is the intersection of its half-planes.
struct SHalfPlane { double nx, nz; SPlan o; double d; };
typedef std::vector<SHalfPlane> THalfPlanes;

// Footprint, and the exact half-planes whose intersection the float polygon out approximates.
bool FootprintPlanes(const STri& t, float floor_y, const SZoneParams& p, TPoly& out, THalfPlanes& planes);

// Appends the convex pieces of p outside the intersection of the half-planes H1..Hk: piece i is p cut to
// the inside of H1..H(i-1) and to the outside of Hi. Every cut line is an exact half-plane, never the edge
// of a float polygon: two float corners a float step apart give an edge whose direction is rounding noise.
void SubtractPlanes(const TPoly& p, const THalfPlanes& q, std::vector<TPoly>& out);

// The order of FirstOfEachFace's sort: the nine corner floats a.x, a.y, a.z, b.x, .. c.z, compared one after the
// other with < only. Two triangles that are SameFace (+0 equals -0) are equivalent in it, so a set of copies
// is one run of the sorted indices.
struct SFaceBefore
{
	const STri* tris;
	explicit SFaceBefore(const STri* t) : tris(t) {}
	bool operator()(size_t i, size_t j) const
	{
		const STri& s = tris[i];
		const STri& t = tris[j];
		const float u[9] = { s.a.x, s.a.y, s.a.z, s.b.x, s.b.y, s.b.z, s.c.x, s.c.y, s.c.z };
		const float v[9] = { t.a.x, t.a.y, t.a.z, t.b.x, t.b.y, t.b.z, t.c.x, t.c.y, t.c.z };
		for (int k = 0; k < 9; ++k)
		{
			if (u[k] < v[k]) return true;
			if (v[k] < u[k]) return false;
		}
		return false;
	}
};

// keep gets the indices of tris that are the first of their set of copies (SameFace with no earlier triangle
// of tris), in ascending order: a copy of an intruder is that intruder (spec 7.1; ruling R12). The indices are
// sorted by the nine corner floats (a stable sort, so the first of a run is the smallest index), then one pass
// marks the head of every run. Only float compares, no arithmetic on the corners.
inline void FirstOfEachFace(const STri* tris, size_t count, std::vector<size_t>& keep)
{
	keep.clear();
	std::vector<size_t> order(count);
	for (size_t i = 0; i < count; ++i)
		order[i] = i;
	std::stable_sort(order.begin(), order.end(), SFaceBefore(tris));
	std::vector<char> first(count, 0);
	size_t head = 0;
	for (size_t i = 0; i < count; ++i)
		if (i == 0 || !SameFace(tris[head], tris[order[i]]))
		{
			head = order[i];
			first[head] = 1;
		}
	for (size_t i = 0; i < count; ++i)
		if (first[i])
			keep.push_back(i);
}

}   // namespace liftzone_detail

bool ExactFlatUp(const STri& t)
{
	if (!(t.a.y == t.b.y && t.b.y == t.c.y))
		return false;
	// The collider's own arithmetic: float edges, float cross product (CalculateTriangle.h, InitTriangle).
	const SVec n = Cross(Sub(t.b, t.a), Sub(t.c, t.b));
	return n.y > 0;
}

bool SameFace(const STri& floor, const STri& t)
{
	return floor.a.x == t.a.x && floor.a.y == t.a.y && floor.a.z == t.a.z
		&& floor.b.x == t.b.x && floor.b.y == t.b.y && floor.b.z == t.b.z
		&& floor.c.x == t.c.x && floor.c.y == t.c.y && floor.c.z == t.c.z;
}

double Tilt(const STri& t)
{
	const liftzone_detail::SNormal n = liftzone_detail::NormalOf(t);
	const double length = liftzone_detail::LengthOf(n);
	if (!(length > 0))
		return 2.0;
	return sqrt(n.x * n.x + n.z * n.z) / length;
}

bool Upward(const STri& t, float min_ny)
{
	const liftzone_detail::SNormal n = liftzone_detail::NormalOf(t);
	const double length = liftzone_detail::LengthOf(n);
	return length > 0 && n.y / length > (double)min_ny;
}

float Inradius(const STri& t)
{
	const double perimeter = (double)Length(Sub(t.b, t.c)) + Length(Sub(t.a, t.c)) + Length(Sub(t.a, t.b));
	if (!(perimeter > 0))
		return 0;
	return (float)(liftzone_detail::LengthOf(liftzone_detail::NormalOf(t)) / perimeter);   // twice the area over the perimeter
}

SVec Incenter(const STri& t)
{
	const double la = Length(Sub(t.b, t.c)), lb = Length(Sub(t.a, t.c)), lc = Length(Sub(t.a, t.b));
	const double sum = la + lb + lc;
	if (!(sum > 0))
		return t.a;
	SVec c;
	c.x = (float)((la * t.a.x + lb * t.b.x + lc * t.c.x) / sum);
	c.y = (float)((la * t.a.y + lb * t.b.y + lc * t.c.y) / sum);
	c.z = (float)((la * t.a.z + lb * t.b.z + lc * t.c.z) / sum);
	return c;
}

float PlanEdgeDistance(const SVec& p, const STri& t)
{
	using namespace liftzone_detail;
	return Smaller(PlanSegmentDistance(p, t.a, t.b), Smaller(PlanSegmentDistance(p, t.b, t.c), PlanSegmentDistance(p, t.c, t.a)));
}

float PointTriDistance(const SVec& p, const STri& t)
{
	using namespace liftzone_detail;
	const float edges = Smaller(SegmentDistance(p, t.a, t.b), Smaller(SegmentDistance(p, t.b, t.c), SegmentDistance(p, t.c, t.a)));
	const SNormal n = NormalOf(t);
	const double length = LengthOf(n);
	if (!(length > 0))
		return edges;
	// p projects inside the face when it is on the inner side of all three edges.
	const SNormal ab = From(t.a, t.b), bc = From(t.b, t.c), ca = From(t.c, t.a);
	const bool inside = DotOf(CrossOf(ab, From(t.a, p)), n) >= 0 && DotOf(CrossOf(bc, From(t.b, p)), n) >= 0
		&& DotOf(CrossOf(ca, From(t.c, p)), n) >= 0;
	if (!inside)
		return edges;
	const double side = DotOf(From(t.a, p), n) / length;
	return (float)(side < 0 ? -side : side);
}

float PlaneSide(const SVec& p, const STri& t)
{
	using namespace liftzone_detail;
	const SNormal n = NormalOf(t);
	const double length = LengthOf(n);
	if (!(length > 0))
		return 0;
	return (float)(DotOf(From(t.a, p), n) / length);
}

float PolyArea(const TPoly& p)
{
	if (p.size() < 3)
		return 0;
	double sum = 0;   // relative to the first corner (see the top of the file)
	for (size_t i = 0; i < p.size(); ++i)
	{
		const SPlan& u = p[i];
		const SPlan& v = p[(i + 1) % p.size()];
		sum += ((double)u.x - p[0].x) * ((double)v.z - p[0].z) - ((double)v.x - p[0].x) * ((double)u.z - p[0].z);
	}
	return (float)(0.5 * sum);
}

void MakeCcw(TPoly& p)
{
	if (!(PolyArea(p) < 0))
		return;
	for (size_t i = 0, j = p.size() - 1; i < j; ++i, --j)
	{
		const SPlan keep = p[i]; p[i] = p[j]; p[j] = keep;
	}
}

void liftzone_detail::ClipRelative(const TPoly& in, double nx, double nz, const SPlan& o, double d, TPoly& out)
{
	out.clear();
	const size_t count = in.size();
	for (size_t i = 0; i < count; ++i)
	{
		const SPlan& u = in[i];
		const SPlan& v = in[(i + 1) % count];
		const double fu = nx * ((double)u.x - o.x) + nz * ((double)u.z - o.z) - d;
		const double fv = nx * ((double)v.x - o.x) + nz * ((double)v.z - o.z) - d;
		if (fu <= 0)
			out.push_back(u);
		if ((fu < 0 && fv > 0) || (fu > 0 && fv < 0))   // the edge crosses the line strictly
			out.push_back(PointAt(u, v, fu / (fu - fv)));
	}
	if (out.size() < 3 || !(PolyArea(out) >= kMinPolyArea))
		out.clear();
}

void ClipHalfPlane(const TPoly& in, const SPlan& n, float d, TPoly& out)
{
	const SPlan origin = { 0, 0 };
	liftzone_detail::ClipRelative(in, n.x, n.z, origin, d, out);
}

void liftzone_detail::SubtractPlanes(const TPoly& p, const THalfPlanes& q, std::vector<TPoly>& out)
{
	if (p.size() < 3)
		return;
	TPoly rest = p, piece, next;
	for (size_t i = 0; i < q.size() && !rest.empty(); ++i)
	{
		const SHalfPlane& h = q[i];
		ClipRelative(rest, -h.nx, -h.nz, h.o, -h.d, piece);   // outside this half-plane: piece i
		if (!piece.empty())
			out.push_back(piece);
		ClipRelative(rest, h.nx, h.nz, h.o, h.d, next);       // inside it: what the next half-planes cut
		rest.swap(next);
	}
}

void SubtractConvex(const TPoly& p, const TPoly& q, std::vector<TPoly>& out)
{
	if (p.size() < 3)
		return;
	if (q.size() < 3)
	{
		out.push_back(p);
		return;
	}
	TPoly rest = p, piece, next;
	for (size_t i = 0; i < q.size() && !rest.empty(); ++i)
	{
		const SPlan& e0 = q[i];
		const SPlan& e1 = q[(i + 1) % q.size()];
		const SPlan n = liftzone_detail::OutwardNormal(e0, e1);
		if (n.x == 0 && n.z == 0)
			continue;
		// The edge's line through e0: the side tests are products of differences from e0.
		liftzone_detail::ClipRelative(rest, -n.x, -n.z, e0, 0, piece);   // outside this edge: piece i
		if (!piece.empty())
			out.push_back(piece);
		liftzone_detail::ClipRelative(rest, n.x, n.z, e0, 0, next);      // inside this edge: what the next edges cut
		rest.swap(next);
	}
}

bool PointInConvex(const TPoly& q, const SPlan& p, float margin)
{
	if (q.size() < 3)
		return false;
	for (size_t i = 0; i < q.size(); ++i)
	{
		const SPlan& e0 = q[i];
		const SPlan& e1 = q[(i + 1) % q.size()];
		const double length = liftzone_detail::PlanLength(e0, e1);
		if (!(length > 0))
			continue;
		const SPlan n = liftzone_detail::OutwardNormal(e0, e1);
		const double inside = -((double)n.x * ((double)p.x - e0.x) + (double)n.z * ((double)p.z - e0.z)) / length;
		if (!(inside >= margin))
			return false;
	}
	return true;
}

bool SegmentInsideConvex(const SPlan& a, const SPlan& b, const TPoly& q, SPlan& out_a, SPlan& out_b)
{
	using namespace liftzone_detail;
	double t0, t1;
	if (!InsideParams(a, b, q, t0, t1) || !((t1 - t0) * PlanLength(a, b) >= kMinSegment))
		return false;
	out_a = PointAt(a, b, t0);
	out_b = PointAt(a, b, t1);
	return true;
}

void SegmentOutsideConvex(const SPlan& a, const SPlan& b, const TPoly& q, std::vector<SPlan>& out)
{
	using namespace liftzone_detail;
	const double length = PlanLength(a, b);
	double t0, t1;
	if (!InsideParams(a, b, q, t0, t1) || !((t1 - t0) * length >= kMinSegment))
	{
		if (length >= kMinSegment)
		{
			out.push_back(a);
			out.push_back(b);
		}
		return;
	}
	if (t0 * length >= kMinSegment)
	{
		out.push_back(a);
		out.push_back(PointAt(a, b, t0));
	}
	if ((1 - t1) * length >= kMinSegment)
	{
		out.push_back(PointAt(a, b, t1));
		out.push_back(b);
	}
}

namespace liftzone_detail {

const double kQuarterPi    = 0.78539816339744830962;   // 45 degrees: the largest turn between footprint normals
const double kTwoPi        = 6.28318530717958647692;
const double kMergeCorners = 1e-5;                     // Footprint: plan corners closer than this are one
const double kBorderGrow   = 0.001;                    // Footprint: metres added to rho, more than the rounding of a float border

// The sink e = r - sqrt(r*r - b*b) in double; e = r when b is not below r.
inline double SinkOf(const SZoneParams& p)
{
	const double r = p.wheel_radius, b = p.seam_band;
	const double rest = r * r - b * b;
	return r - sqrt(rest > 0 ? rest : 0);
}

struct SPoint3 { double x, y, z; };

// The part of the polygon in with s * (y - level) <= 0 (Sutherland-Hodgman, one plane). A corner on
// the plane is kept; an intersection is added only where an edge crosses the plane strictly.
inline void ClipHeight(const std::vector<SPoint3>& in, double level, double s, std::vector<SPoint3>& out)
{
	out.clear();
	const size_t count = in.size();
	for (size_t i = 0; i < count; ++i)
	{
		const SPoint3& u = in[i];
		const SPoint3& v = in[(i + 1) % count];
		const double fu = s * (u.y - level), fv = s * (v.y - level);
		if (fu <= 0)
			out.push_back(u);
		if ((fu < 0 && fv > 0) || (fu > 0 && fv < 0))
		{
			const double t = fu / (fu - fv);
			SPoint3 w = { u.x + t * (v.x - u.x), level, u.z + t * (v.z - u.z) };
			out.push_back(w);
		}
	}
}

struct SPlanD { double x, z; };

inline double Turn(const SPlanD& o, const SPlanD& a, const SPlanD& b) { return (a.x - o.x) * (b.z - o.z) - (a.z - o.z) * (b.x - o.x); }

// The counter-clockwise plan hull of the points (Andrew's monotone chain, collinear points dropped):
// 1 point, 2 (a segment) or more. Points closer than kMergeCorners to a kept one are left out first.
inline void PlanHull(const std::vector<SPoint3>& corners, std::vector<SPlanD>& hull)
{
	std::vector<SPlanD> pts;
	for (size_t i = 0; i < corners.size(); ++i)
	{
		const SPlanD q = { corners[i].x, corners[i].z };
		bool same = false;
		for (size_t j = 0; j < pts.size() && !same; ++j)
			same = (q.x - pts[j].x) * (q.x - pts[j].x) + (q.z - pts[j].z) * (q.z - pts[j].z) < kMergeCorners * kMergeCorners;
		if (!same)
			pts.push_back(q);
	}
	for (size_t i = 1; i < pts.size(); ++i)   // insertion sort by x, then z (at most 5 points)
		for (size_t j = i; j > 0 && (pts[j].x < pts[j - 1].x || (pts[j].x == pts[j - 1].x && pts[j].z < pts[j - 1].z)); --j)
		{
			const SPlanD keep = pts[j]; pts[j] = pts[j - 1]; pts[j - 1] = keep;
		}
	hull.clear();
	if (pts.size() < 3)
	{
		hull = pts;
		return;
	}
	std::vector<SPlanD> h(2 * pts.size());
	size_t k = 0;
	for (size_t i = 0; i < pts.size(); ++i)                      // lower chain
	{
		while (k >= 2 && Turn(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
		h[k++] = pts[i];
	}
	for (size_t i = pts.size() - 1, low = k + 1; i-- > 0; )      // upper chain
	{
		while (k >= low && Turn(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
		h[k++] = pts[i];
	}
	h.resize(k - 1);                                             // the last point repeats the first
	hull = h;
}

struct SDir { double x, z, angle; };

inline SDir DirOf(double x, double z)
{
	const double length = sqrt(x * x + z * z);
	SDir d = { x / length, z / length, atan2(z, x) };
	return d;
}

// The unit outward normals of the hull, sorted by angle, with normals inserted so that no two
// neighbours (the last and the first too) are more than 45 degrees apart.
inline void FootprintNormals(const std::vector<SPlanD>& hull, std::vector<SDir>& normals)
{
	std::vector<SDir> raw;
	if (hull.size() == 1)
		raw.push_back(DirOf(1, 0));
	else if (hull.size() == 2)
	{
		const double dx = hull[1].x - hull[0].x, dz = hull[1].z - hull[0].z;
		raw.push_back(DirOf(dz, -dx));
		raw.push_back(DirOf(-dz, dx));
	}
	else
		for (size_t i = 0; i < hull.size(); ++i)
		{
			const SPlanD& a = hull[i];
			const SPlanD& b = hull[(i + 1) % hull.size()];
			raw.push_back(DirOf(b.z - a.z, a.x - b.x));
		}
	for (size_t i = 1; i < raw.size(); ++i)   // insertion sort by angle
		for (size_t j = i; j > 0 && raw[j].angle < raw[j - 1].angle; --j)
		{
			const SDir keep = raw[j]; raw[j] = raw[j - 1]; raw[j - 1] = keep;
		}
	normals.clear();
	for (size_t i = 0; i < raw.size(); ++i)
	{
		normals.push_back(raw[i]);
		const double from = raw[i].angle;
		const double gap = (i + 1 < raw.size() ? raw[i + 1].angle : raw[0].angle + kTwoPi) - from;
		const int steps = (int)ceil(gap / kQuarterPi - 1e-9);
		for (int s = 1; s < steps; ++s)
		{
			const double angle = from + gap * s / steps;
			const SDir d = { cos(angle), sin(angle), angle };
			normals.push_back(d);
		}
	}
}

// The plan box of a polygon, and whether two boxes overlap (touching counts).
struct SBox { float x0, z0, x1, z1; };

inline SBox BoxOf(const SPlan* p, size_t count)
{
	SBox b = { p[0].x, p[0].z, p[0].x, p[0].z };
	for (size_t i = 1; i < count; ++i)
	{
		if (p[i].x < b.x0) b.x0 = p[i].x;
		if (p[i].x > b.x1) b.x1 = p[i].x;
		if (p[i].z < b.z0) b.z0 = p[i].z;
		if (p[i].z > b.z1) b.z1 = p[i].z;
	}
	return b;
}

inline bool Overlap(const SBox& a, const SBox& b) { return a.x0 <= b.x1 && b.x0 <= a.x1 && a.z0 <= b.z1 && b.z0 <= a.z1; }

// The plan normal (nx, nz) of the edge u..v of a triangle whose third corner is w, pointing away from w: (dz, -dx)
// of the edge or its reverse, the side of w taken relative to u. (0, 0) when w lies on the edge's line (also for an
// edge without length).
inline void OuterNormal(const SVec& u, const SVec& v, const SVec& w, double& nx, double& nz)
{
	const double dx = (double)v.x - u.x, dz = (double)v.z - u.z;
	nx = dz;
	nz = -dx;
	const double s = nx * ((double)w.x - u.x) + nz * ((double)w.z - u.z);
	if (s > 0) { nx = -nx; nz = -nz; }
	else if (!(s < 0)) { nx = 0; nz = 0; }
}

// The orientation of a triangle's plan: the sign of its plan area, from one determinant relative to corner a
// (+1, -1, or 0 for a triangle without plan area). One sign for all three edges, so that no edge's outer normal
// can point inward where the three per-edge determinants of a sliver round to different signs (24-bit precision).
inline int PlanOrientation(const STri& t)
{
	const double bx = (double)t.b.x - t.a.x, bz = (double)t.b.z - t.a.z;
	const double cx = (double)t.c.x - t.a.x, cz = (double)t.c.z - t.a.z;
	const double d = bx * cz - bz * cx;
	return d > 0 ? 1 : (d < 0 ? -1 : 0);
}

// The plan normal (nx, nz) of the edge u..v of a triangle of orientation orient (PlanOrientation), pointing out of
// the triangle: (dz, -dx) of the edge for orient > 0, its reverse for orient < 0, (0, 0) for orient 0.
inline void OuterNormalOriented(const SVec& u, const SVec& v, int orient, double& nx, double& nz)
{
	const double dx = (double)v.x - u.x, dz = (double)v.z - u.z;
	nx = orient > 0 ? dz : (orient < 0 ? -dz : 0.0);
	nz = orient > 0 ? -dx : (orient < 0 ? dx : 0.0);
}

// An edge line of e separates o in plan: every corner of o lies on the edge's outer side or less than kBorderGrow
// inside it. Side values relative to the edge's first corner. An edge without an outer normal separates nothing.
inline bool EdgeSeparates(const STri& e, const STri& o)
{
	const SVec* c[3] = { &e.a, &e.b, &e.c };
	const SVec* q[3] = { &o.a, &o.b, &o.c };
	for (int i = 0; i < 3; ++i)
	{
		const SVec& u = *c[i];
		double nx, nz;
		OuterNormal(u, *c[(i + 1) % 3], *c[(i + 2) % 3], nx, nz);
		const double len = sqrt(nx * nx + nz * nz);
		if (!(len > 0))
			continue;
		bool all = true;
		for (int k = 0; k < 3 && all; ++k)
		{
			const double inside = -(nx * ((double)q[k]->x - u.x) + nz * ((double)q[k]->z - u.z));   // the depth inside the edge, times len
			all = inside < kBorderGrow * len;
		}
		if (all)
			return true;
	}
	return false;
}

// The plan point of p lies strictly inside the plan of t: on the inner side of every edge (every side value above
// 0, relative to the edge's first corner). False for a triangle without plan area.
inline bool StrictlyInsidePlan(const STri& t, const SVec& p)
{
	const SVec* c[3] = { &t.a, &t.b, &t.c };
	for (int i = 0; i < 3; ++i)
	{
		const SVec& u = *c[i];
		double nx, nz;
		OuterNormal(u, *c[(i + 1) % 3], *c[(i + 2) % 3], nx, nz);
		if (nx == 0 && nz == 0)
			return false;
		if (!(nx * ((double)p.x - u.x) + nz * ((double)p.z - u.z) < 0))
			return false;
	}
	return true;
}

// The scratch of BuildZone's footprint steps.
struct SZoneScratch { TPoly front; std::vector<SPlan> lines; std::vector<TPoly> cut; };

// Subtracts one footprint from the zone of BuildZone (spec 7.2, steps 4 to 6): print is its float polygon, planes
// its exact half-planes. limit, when not NULL, is one more exact half-plane that bounds the footprint (the side of
// the intruder's plane, or the outer side of a plane twin's edge). A footprint whose float corners are all outside
// limit is skipped; one whose corners are all inside it is subtracted without it (that keeps the most footprint);
// otherwise limit joins planes as the first one, and the float polygon is clipped by it only for the outline and the
// box (when the clip leaves less than kMinPolyArea, the outline stays as it was). Then the outline, the cut by the
// exact half-planes, the piece minimum and the piece limit. False when the zone overflowed: the pieces and the
// outline are cleared and out.overflow is set.
bool SubtractFootprint(const TPoly& print, THalfPlanes& planes, const SHalfPlane* limit, const SZoneParams& p,
	std::vector<TPoly>& pieces, SZoneMesh& out, SZoneScratch& s);

}   // namespace liftzone_detail

SZoneParams DefaultZoneParams()
{
	const SZoneParams p = { 0.35f, kSeamBand, 0.0025f, 512 };
	return p;
}

float Sink(const SZoneParams& p) { return (float)liftzone_detail::SinkOf(p); }

bool Footprint(const STri& t, float floor_y, const SZoneParams& p, TPoly& out)
{
	liftzone_detail::THalfPlanes planes;
	return liftzone_detail::FootprintPlanes(t, floor_y, p, out, planes);
}

bool liftzone_detail::FootprintPlanes(const STri& t, float floor_y, const SZoneParams& p, TPoly& out, THalfPlanes& planes)
{
	out.clear();
	planes.clear();
	const double r = p.wheel_radius, e = SinkOf(p), centre = r - e;   // centre: the wheel centre's height over the floor
	// The heights are taken over the floor (y - floor_y) from the start, so the slab is -e .. 2r - e.
	const double lo = -e, hi = 2 * r - e;
	std::vector<SPoint3> part(3), below;
	const SPoint3 a = { t.a.x, (double)t.a.y - floor_y, t.a.z }, b = { t.b.x, (double)t.b.y - floor_y, t.b.z }, c = { t.c.x, (double)t.c.y - floor_y, t.c.z };
	part[0] = a; part[1] = b; part[2] = c;
	ClipHeight(part, lo, -1, below);   // y >= lo
	ClipHeight(below, hi, 1, part);    // y <= hi
	if (part.empty())
		return false;

	// The reach: r where the part holds the centre's height, else at the height nearest to it.
	double k_low = part[0].y, k_high = k_low;
	for (size_t i = 1; i < part.size(); ++i)
	{
		const double k = part[i].y;
		if (k < k_low) k_low = k;
		if (k > k_high) k_high = k;
	}
	double rho = r;
	if (!(k_low <= centre && centre <= k_high))
	{
		const double k = k_high < centre ? k_high : k_low;
		const double rest = r * r - (centre - k) * (centre - k);
		rho = rest > 0 ? sqrt(rest) : 0;
	}
	if (!(rho > 0))
		return false;

	std::vector<SPlanD> hull;
	PlanHull(part, hull);
	std::vector<SDir> normals;
	FootprintNormals(hull, normals);

	// A square that holds the footprint, cut by every half-plane n . (x - o) <= max(n . (corner - o)) + rho
	// + kBorderGrow, relative to the hull's first corner o (as a float). kBorderGrow keeps the float corners
	// of the result outside the true footprint's border.
	const SPlan o = { (float)hull[0].x, (float)hull[0].z };
	double x0 = hull[0].x, x1 = x0, z0 = hull[0].z, z1 = z0;
	for (size_t i = 1; i < hull.size(); ++i)
	{
		if (hull[i].x < x0) x0 = hull[i].x;
		if (hull[i].x > x1) x1 = hull[i].x;
		if (hull[i].z < z0) z0 = hull[i].z;
		if (hull[i].z > z1) z1 = hull[i].z;
	}
	const double grow = 2 * rho + 1;
	TPoly square(4), next;
	square[0].x = (float)(x0 - grow); square[0].z = (float)(z0 - grow);
	square[1].x = (float)(x1 + grow); square[1].z = (float)(z0 - grow);
	square[2].x = (float)(x1 + grow); square[2].z = (float)(z1 + grow);
	square[3].x = (float)(x0 - grow); square[3].z = (float)(z1 + grow);
	for (size_t i = 0; i < normals.size() && !square.empty(); ++i)
	{
		const SDir& n = normals[i];
		double support = n.x * (hull[0].x - o.x) + n.z * (hull[0].z - o.z);
		for (size_t j = 1; j < hull.size(); ++j)
		{
			const double s = n.x * (hull[j].x - o.x) + n.z * (hull[j].z - o.z);
			if (s > support) support = s;
		}
		const SHalfPlane h = { n.x, n.z, o, support + rho + kBorderGrow };
		planes.push_back(h);
		ClipRelative(square, n.x, n.z, o, h.d, next);
		square.swap(next);
	}
	out.swap(square);
	if (out.empty())
		planes.clear();
	return !out.empty();
}

bool PlaneTwin(const STri& floor, const STri& t)
{
	using namespace liftzone_detail;
	if (!ExactFlatUp(t) || !(t.a.y == floor.a.y) || SameFace(floor, t))
		return false;
	return !EdgeSeparates(floor, t) && !EdgeSeparates(t, floor);
}

bool liftzone_detail::SubtractFootprint(const TPoly& print, THalfPlanes& planes, const SHalfPlane* limit, const SZoneParams& p,
	std::vector<TPoly>& pieces, SZoneMesh& out, SZoneScratch& s)
{
	const TPoly* shape = &print;   // the float polygon of the outline and the box
	bool outline = true;
	if (limit)
	{
		bool any_out = false, all_out = true;
		for (size_t i = 0; i < print.size(); ++i)
		{
			const double f = limit->nx * ((double)print[i].x - limit->o.x) + limit->nz * ((double)print[i].z - limit->o.z) - limit->d;
			if (f > 0) any_out = true; else all_out = false;
		}
		if (all_out)
			return true;
		if (any_out)
		{
			planes.insert(planes.begin(), *limit);
			ClipRelative(print, limit->nx, limit->nz, limit->o, limit->d, s.front);
			if (!s.front.empty())
				shape = &s.front;
			else
				outline = false;
		}
	}
	const TPoly& border = *shape;
	const SBox box = BoxOf(&border[0], border.size());

	// The lines that were there keep their parts outside the footprint (spec 7.2, step 5) ...
	if (outline)
	{
		s.lines.clear();
		for (size_t i = 0; i + 1 < out.lines.size(); i += 2)
		{
			if (Overlap(BoxOf(&out.lines[i], 2), box))
				SegmentOutsideConvex(out.lines[i], out.lines[i + 1], border, s.lines);
			else
			{
				s.lines.push_back(out.lines[i]);
				s.lines.push_back(out.lines[i + 1]);
			}
		}
		// ... then the footprint's border adds its parts inside the pieces before the cut.
		for (size_t j = 0; j < pieces.size(); ++j)
		{
			if (!Overlap(BoxOf(&pieces[j][0], pieces[j].size()), box))
				continue;
			for (size_t i = 0; i < border.size(); ++i)
			{
				SPlan in_a, in_b;
				if (SegmentInsideConvex(border[i], border[(i + 1) % border.size()], pieces[j], in_a, in_b))
				{
					s.lines.push_back(in_a);
					s.lines.push_back(in_b);
				}
			}
		}
		out.lines.swap(s.lines);
	}

	s.cut.clear();
	for (size_t j = 0; j < pieces.size(); ++j)
	{
		if (!Overlap(BoxOf(&pieces[j][0], pieces[j].size()), box))
		{
			s.cut.push_back(pieces[j]);
			continue;
		}
		const size_t first = s.cut.size();
		SubtractPlanes(pieces[j], planes, s.cut);   // the exact half-planes (spec 7.2, step 4)
		for (size_t k = s.cut.size(); k-- > first; )
			if (PolyArea(s.cut[k]) < p.min_piece_area)
				s.cut.erase(s.cut.begin() + k);
	}
	pieces.swap(s.cut);
	if (pieces.size() > p.max_pieces)
	{
		pieces.clear();
		out.lines.clear();
		out.overflow = true;
		return false;
	}
	return true;
}

void BuildZone(const STri& floor, const STri* others, size_t count, size_t lower, const SZoneParams& p, SZoneMesh& out)
{
	using namespace liftzone_detail;
	out.y = floor.a.y;
	out.tris.clear();
	out.lines.clear();
	out.pieces = 0;
	out.overflow = false;

	TPoly base(3);
	base[0].x = floor.a.x; base[0].z = floor.a.z;
	base[1].x = floor.b.x; base[1].z = floor.b.z;
	base[2].x = floor.c.x; base[2].z = floor.c.z;
	MakeCcw(base);
	if (PolyArea(base) < p.min_piece_area)   // smaller than a piece may be: no zone, also when nothing cuts it (step 4)
		return;
	std::vector<TPoly> pieces(1, base);
	for (size_t i = 0; i < 3; ++i)
	{
		out.lines.push_back(base[i]);
		out.lines.push_back(base[(i + 1) % 3]);
	}

	const float lift = (float)(p.wheel_radius - SinkOf(p));
	const float lift_up = p.wheel_radius;   // the centre of a wheel that is not sunk (Fix A, n.y > 0)
	const SVec la = { floor.a.x, floor.a.y + lift, floor.a.z }, lb = { floor.b.x, floor.b.y + lift, floor.b.z }, lc = { floor.c.x, floor.c.y + lift, floor.c.z };
	TPoly print;
	THalfPlanes planes;
	SZoneScratch scratch;
	// Each intruder once (ruling R12): a later copy of an intruder in others would cut along the lines the first
	// one added, and keep or drop them by float ties.
	std::vector<size_t> keep;
	FirstOfEachFace(others, count, keep);
	for (size_t t = 0; t < keep.size(); ++t)
	{
		const STri& other = others[keep[t]];
		if (SameFace(floor, other))   // a copy of the floor is the floor (spec 7.1 R3, 8.10)
			continue;
		if (PlaneSide(la, other) < 0 && PlaneSide(lb, other) < 0 && PlaneSide(lc, other) < 0)
			continue;
		if (keep[t] >= lower && PlaneTwin(floor, other))
		{
			// A plane twin with a larger id: the floor keeps the overlap and loses only the band outside the twin's
			// edges (spec 7.2, the copies rule of step 7 applied to the overlap). One footprint per edge u-v: the
			// plan segment grown by b (+1 mm; the edge lies in the floor's plane), limited to the edge's outer side
			// less kBorderGrow: n . (P - u) >= -kBorderGrow * |n| with n the edge's plan normal pointing out of
			// the twin, relative to u (the twin's plan orientation gives one sign for its three edges, so no band can face
			// inward at 24 bits). A twin with a smaller id keeps the footprint below (its plan grown
			// by b): it draws the overlap itself.
			const SVec* c[3] = { &other.a, &other.b, &other.c };
			const int orient = PlanOrientation(other);   // one sign for the three edge normals
			for (int e = 0; e < 3; ++e)
			{
				const SVec& u = *c[e];
				const SVec& v = *c[(e + 1) % 3];
				const STri edge = { u, v, v };
				if (!FootprintPlanes(edge, out.y, p, print, planes))
					continue;
				double nx, nz;
				OuterNormalOriented(u, v, orient, nx, nz);
				const double len = sqrt(nx * nx + nz * nz);
				const SPlan corner = { u.x, u.z };
				const SHalfPlane outer = { -nx, -nz, corner, kBorderGrow * len };
				if (!SubtractFootprint(print, planes, len > 0 ? &outer : NULL, p, pieces, out, scratch))
					return;
			}
			continue;
		}
		if (!FootprintPlanes(other, out.y, p, print, planes))
			continue;
		// Only the part of the footprint where the lifted wheel centre is not behind the intruder's plane
		// (PlaneSide >= -kBorderGrow): the per-point form of the skip rule above, so a wall that hangs down
		// from a drop-off edge no longer takes a band of clean floor. The side is linear in the plan point:
		// n.x * (x - a.x) + n.y * (y - a.y) + n.z * (z - a.z) >= -kBorderGrow * |n| with y the centre's height,
		// one more half-plane relative to the intruder's corner a. The centre's height is the one that keeps
		// more footprint: h + r (no sink) for n.y > 0, h + r - e otherwise. SubtractFootprint applies it as the
		// footprint's limit.
		const SNormal n = NormalOf(other);
		const double len = LengthOf(n);
		const SPlan corner = { other.a.x, other.a.z };
		const double height = ((double)out.y - other.a.y) + (n.y > 0 ? lift_up : lift);   // the centre over the corner: a difference first
		const SHalfPlane side = { -n.x, -n.z, corner, n.y * height + kBorderGrow * len };
		if (!SubtractFootprint(print, planes, len > 0 ? &side : NULL, p, pieces, out, scratch))
			return;
	}

	out.pieces = (unsigned)pieces.size();
	for (size_t j = 0; j < pieces.size(); ++j)
		for (size_t i = 1; i + 1 < pieces[j].size(); ++i)
		{
			out.tris.push_back(pieces[j][0]);
			out.tris.push_back(pieces[j][i]);
			out.tris.push_back(pieces[j][i + 1]);
		}
}

bool CleanPoint(const SVec& foot, const STri& floor, const STri* others, size_t count, const SZoneParams& p)
{
	// floor is the triangle under foot: never an intruder of itself, and neither is a copy of it (spec 7.1 R3, 8.10).
	// An exactly flat upward triangle at the floor's float height gives the floor's own face contact where the foot
	// lies strictly inside its plan (a plane twin; spec 7.1): skipped there, counted by distance elsewhere.
	const SVec centre = { foot.x, foot.y + (float)(p.wheel_radius - liftzone_detail::SinkOf(p)), foot.z };
	for (size_t t = 0; t < count; ++t)
	{
		const STri& other = others[t];
		if (SameFace(floor, other))
			continue;
		if (other.a.y == floor.a.y && ExactFlatUp(other) && liftzone_detail::StrictlyInsidePlan(other, foot))
			continue;
		if (PlaneSide(centre, other) >= 0 && PointTriDistance(centre, other) < p.wheel_radius)
			return false;
	}
	return true;
}

}
}
