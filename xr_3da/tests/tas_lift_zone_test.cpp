// Standalone unit test of the elevator zone's triangle measures (not part of any vcxproj): the
// exact flatness test, the tilt, the inradius and incentre, and the distances of a point to a
// triangle's edges, to the triangle and to its plane; of its plan polygon tools; and of the zones
// (footprints, BuildZone and the point rule CleanPoint).
// Build and run from the repository root in Git Bash, once with the compiler's defaults and once with
// the game module's arithmetic (SSE1 without doubles, /fp:fast, the x87 unit at 24 bits as the engine
// sets it):
//   cmd //c "xr_3da\\tests\\build_test.bat tas_lift_zone_test" && intermediate/tas_tests_bin/tas_lift_zone_test.exe
//   cmd //c "xr_3da\\tests\\build_test.bat tas_lift_zone_test /arch:SSE /fp:fast /O2 /DTAS_LIFT_ZONE_PC24" && intermediate/tas_tests_bin/tas_lift_zone_test.exe
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "core/TasEdGeometry.inl"
#include "core/TasEdLiftZone.inl"
#include "ui/TasUiDraw.inl"
#include "ui/TasEdWorldDraw.inl"
#include "ui/TasEdLiftZoneDraw.inl"

using namespace tased;
using namespace tased::liftzone;

static int g_fail = 0;          // failed checks of the whole run
static int g_test_fail = 0;     // failed checks of the running test

static void check(bool ok, const char* what, int line)
{
	if (ok) return;
	printf("  FAIL line %d: %s\n", line, what);
	++g_test_fail;
}
#define CHECK(cond) check((cond), #cond, __LINE__)

static void run(const char* name, void (*test)())
{
	g_test_fail = 0;
	test();
	printf("%s: %s\n", g_test_fail ? "FAIL" : "ok", name);
	g_fail += g_test_fail;
}

// The end of main: prints "all ok" or the number of failed checks, and gives the exit code.
static int finish()
{
	if (g_fail)
	{
		printf("FAILED: %d checks\n", g_fail);
		return 1;
	}
	printf("all ok\n");
	return 0;
}

static bool close_to(float a, float b, float eps = 1e-3f) { return fabsf(a - b) <= eps; }

// The counter-clockwise square x0..x1, z0..z1 of the plan.
static TPoly sq(float x0, float z0, float x1, float z1)
{
	TPoly p(4);
	p[0].x = x0; p[0].z = z0;
	p[1].x = x1; p[1].z = z0;
	p[2].x = x1; p[2].z = z1;
	p[3].x = x0; p[3].z = z1;
	return p;
}

// Every turn of the polygon is to the left (counter-clockwise, collinear corners allowed).
static bool is_convex(const TPoly& p)
{
	const size_t n = p.size();
	if (n < 3) return false;
	for (size_t i = 0; i < n; ++i)
	{
		const SPlan& a = p[i]; const SPlan& b = p[(i + 1) % n]; const SPlan& c = p[(i + 2) % n];
		if ((b.x - a.x) * (c.z - b.z) - (b.z - a.z) * (c.x - b.x) < -1e-6f) return false;
	}
	return true;
}

// The mean of the corners (inside a convex polygon).
static SPlan centroid(const TPoly& p)
{
	SPlan c = { 0, 0 };
	for (size_t i = 0; i < p.size(); ++i) { c.x += p[i].x; c.z += p[i].z; }
	c.x /= (float)p.size(); c.z /= (float)p.size();
	return c;
}

// The parameters of every zone test: the numbers do not depend on kSeamBand.
static const SZoneParams P = { 0.35f, 0.05f, 0.0025f, 512 };

// The summed area of the zone triangles.
static float area(const SZoneMesh& m)
{
	double sum = 0;
	for (size_t i = 0; i + 2 < m.tris.size(); i += 3)
	{
		const SPlan& a = m.tris[i]; const SPlan& b = m.tris[i + 1]; const SPlan& c = m.tris[i + 2];
		sum += 0.5 * (((double)b.x - a.x) * ((double)c.z - a.z) - ((double)b.z - a.z) * ((double)c.x - a.x));
	}
	return (float)sum;
}

// The summed length of the outline segments.
static float length(const SZoneMesh& m)
{
	double sum = 0;
	for (size_t i = 0; i + 1 < m.lines.size(); i += 2)
	{
		const double dx = (double)m.lines[i + 1].x - m.lines[i].x, dz = (double)m.lines[i + 1].z - m.lines[i].z;
		sum += sqrt(dx * dx + dz * dz);
	}
	return (float)sum;
}

// An upright triangle at x, z (a plan segment 0.1 long) and its reverse.
static void add_post(std::vector<STri>& posts, float x, float z)
{
	const STri t = { {x, 0, z}, {x, 1, z}, {x + 0.1f, 0, z} }, rev = { t.a, t.c, t.b };
	posts.push_back(t);
	posts.push_back(rev);
}

// The centre of the zone triangle that starts at i, on the zone's height.
static SVec centre_of(const SZoneMesh& m, size_t i)
{
	const SVec c = { (m.tris[i].x + m.tris[i + 1].x + m.tris[i + 2].x) / 3, m.y, (m.tris[i].z + m.tris[i + 1].z + m.tris[i + 2].z) / 3 };
	return c;
}

// The sample lies in a zone triangle by at least margin.
static bool in_zone(const SZoneMesh& m, const SVec& s, float margin)
{
	const SPlan q = { s.x, s.z };
	for (size_t i = 0; i + 2 < m.tris.size(); i += 3)
	{
		const TPoly t(m.tris.begin() + i, m.tris.begin() + i + 3);
		if (PointInConvex(t, q, margin))
			return true;
	}
	return false;
}

// The triangle moved by o (float sums, as a level's vertices are stored).
static STri moved(const STri& t, const SVec& o)
{
	const STri m = { Add(t.a, o), Add(t.b, o), Add(t.c, o) };
	return m;
}

// The world offsets of the far scenes: the scenes of the origin, moved.
static const SVec c_far[2] = { { 650, 30, 480 }, { 1150, 150, 500 } };
static const SVec c_origin = { 0, 0, 0 };

// A linear congruential generator: a number in lo..hi.
static unsigned g_seed = 12345u;
static float rnd(float lo, float hi)
{
	g_seed = g_seed * 1664525u + 1013904223u;
	return lo + (hi - lo) * (float)((g_seed >> 8) & 0xFFFFFF) / (float)0xFFFFFF;
}

// A random point of the floor triangle {(0,0,0),(0,0,10),(10,0,0)}.
static SVec floor_sample()
{
	for (;;)
	{
		const float x = rnd(0, 10), z = rnd(0, 10);
		if (x + z < 10)
		{
			const SVec s = { x, 0, z };
			return s;
		}
	}
}

static void test_exact_flat()
{
	const STri flat = { {0, 1.5f, 0}, {0, 1.5f, 2}, {2, 1.5f, 0} };
	CHECK(ExactFlatUp(flat));
	CHECK(Tilt(flat) == 0.0);
	STri ulp = flat; ulp.c.y = nextafterf(1.5f, 2.f);
	CHECK(!ExactFlatUp(ulp));
	CHECK(Tilt(ulp) > 0.0 && Tilt(ulp) < 1e-6);
	const STri zeros = { {0, 0.f, 0}, {0, -0.f, 2}, {2, 0.f, 0} };
	CHECK(ExactFlatUp(zeros));                                   // +0 equals -0
	const STri down = { flat.a, flat.c, flat.b };
	CHECK(!ExactFlatUp(down));
	const STri line = { {0, 1, 0}, {1, 1, 0}, {2, 1, 0} };
	CHECK(!ExactFlatUp(line) && Tilt(line) == 2.0 && !Upward(line, 0.7f));
	CHECK(Upward(flat, 0.7f) && !Upward(down, 0.7f));
}

static void test_measures()
{
	const STri t = { {0, 0, 0}, {0, 0, 4}, {3, 0, 0} };          // legs 4 and 3
	CHECK(close_to(Inradius(t), 1.f));
	const SVec c = Incenter(t);
	CHECK(close_to(c.x, 1.f) && close_to(c.z, 1.f) && c.y == 0.f);
	const SVec p = { 1, 5, 1 };
	CHECK(close_to(PlanEdgeDistance(p, t), 1.f));
	const SVec above = { 1, 0.35f, 1 }, beside = { -1, 0, -1 }, over_edge = { -3, 4, 2 };
	CHECK(close_to(PointTriDistance(above, t), 0.35f));
	CHECK(close_to(PointTriDistance(beside, t), 1.41421f));
	CHECK(close_to(PointTriDistance(over_edge, t), 5.f));        // 3 beside the edge x = 0, 4 above
	CHECK(close_to(PlaneSide(above, t), 0.35f));
	const STri rev = { t.a, t.c, t.b };
	CHECK(close_to(PlaneSide(above, rev), -0.35f));
}

static void test_plan_tools()
{
	const TPoly big = sq(0, 0, 2, 2), inner = sq(0.5f, 0.5f, 1.5f, 1.5f), away = sq(5, 5, 6, 6);
	CHECK(close_to(PolyArea(big), 4.f));
	TPoly half; const SPlan nx = { 1, 0 };
	ClipHalfPlane(big, nx, 1.f, half);
	CHECK(close_to(PolyArea(half), 2.f));
	ClipHalfPlane(big, nx, -1.f, half);
	CHECK(half.empty());
	std::vector<TPoly> pieces;
	SubtractConvex(big, inner, pieces);
	float sum = 0; for (size_t i = 0; i < pieces.size(); ++i) sum += PolyArea(pieces[i]);
	CHECK(close_to(sum, 3.f));
	for (size_t i = 0; i < pieces.size(); ++i) { CHECK(PolyArea(pieces[i]) > 0); CHECK(is_convex(pieces[i])); CHECK(!PointInConvex(inner, centroid(pieces[i]), 1e-4f)); }
	pieces.clear(); SubtractConvex(big, away, pieces);
	CHECK(pieces.size() == 1 && close_to(PolyArea(pieces[0]), 4.f));
	pieces.clear(); SubtractConvex(inner, big, pieces);
	CHECK(pieces.empty());
	const SPlan a = { -1, 1 }, b = { 3, 1 };
	SPlan ia, ib;
	CHECK(SegmentInsideConvex(a, b, inner, ia, ib) && close_to(ia.x, 0.5f) && close_to(ib.x, 1.5f));
	std::vector<SPlan> out;
	SegmentOutsideConvex(a, b, inner, out);                       // the pairs come in order from a to b
	CHECK(out.size() == 4 && close_to(out[0].x, -1.f) && close_to(out[1].x, 0.5f) && close_to(out[2].x, 1.5f) && close_to(out[3].x, 3.f));
	out.clear(); SegmentOutsideConvex(a, b, away, out);
	CHECK(out.size() == 2);
	CHECK(!SegmentInsideConvex(a, b, away, ia, ib));
}

static void test_sink()
{
	CHECK(close_to(Sink(P), 0.003590f, 1e-5f));
	CHECK(DefaultZoneParams().seam_band == 0.10f && close_to(Sink(DefaultZoneParams()), 0.014590f, 1e-5f));   // the band of the ruling: a sink of 14.6 mm
}

static void test_lone_triangle()
{
	const STri a = { {0, 1, 0}, {0, 1, 4}, {4, 1, 0} };
	SZoneMesh m; BuildZone(a, NULL, 0, 0, P, m);
	CHECK(!m.overflow && m.y == 1.f && close_to(area(m), 8.f) && m.lines.size() == 6 && close_to(length(m), 4 + 4 + 5.65685f, 5e-3f));
}

static void test_small_lone_triangle()   // smaller than the piece minimum: no zone, also with nothing cutting it
{
	const STri a = { {0, 1, 0}, {0, 1, 0.06f}, {0.06f, 1, 0} };                // 18 cm2
	SZoneMesh m; BuildZone(a, NULL, 0, 0, P, m);
	CHECK(!m.overflow && m.tris.empty() && m.lines.empty());
}

static void test_diagonal_seam()   // a square of two triangles: the band along the diagonal only
{
	const STri a = { {0, 1, 0}, {0, 1, 4}, {4, 1, 0} }, b = { {4, 1, 0}, {0, 1, 4}, {4, 1, 4} };
	SZoneMesh m; BuildZone(a, &b, 1, 0, P, m);
	CHECK(close_to(area(m), 7.71410f, 2e-3f));                    // legs 4 - (0.05 + 0.001) * sqrt(2): the band and the footprint's 1 mm
	CHECK(close_to(length(m), 13.41060f, 5e-3f));
	const SVec in = { 1, 1, 1 }, band = { 1.98f, 1, 1.98f }, edge = { 0.001f, 1, 2 };
	CHECK(CleanPoint(in, a, &b, 1, P) && !CleanPoint(band, a, &b, 1, P) && CleanPoint(edge, a, &b, 1, P));
}

static void test_wall()            // a two-sided wall on x = 2, z 1..3, y 0..2, on one floor triangle of area 32
{
	const STri a = { {0, 0, 0}, {0, 0, 8}, {8, 0, 0} };
	const SVec p0 = {2, 0, 1}, p1 = {2, 0, 3}, p2 = {2, 2, 3}, p3 = {2, 2, 1};
	const STri wall[4] = { {p0, p1, p2}, {p0, p2, p3}, {p0, p2, p1}, {p0, p3, p2} };
	SZoneMesh m; BuildZone(a, wall, 4, 0, P, m);
	CHECK(area(m) > 30.10f && area(m) < 30.22f);                  // 32 minus the grown wall: between 1.78 and 1.90
	const SVec near_back = { 2.3f, 0, 2 }, free_back = { 2.4f, 0, 2 }, near_front = { 1.7f, 0, 2 }, far_away = { 1, 0, 2 };
	CHECK(!CleanPoint(near_back, a, wall, 4, P) && CleanPoint(free_back, a, wall, 4, P) && !CleanPoint(near_front, a, wall, 4, P) && CleanPoint(far_away, a, wall, 4, P));
}

static void test_footprint_seam_is_exact()
{
	const STri b = { {4, 1, 0}, {0, 1, 4}, {4, 1, 4} };
	TPoly f; CHECK(Footprint(b, 1.f, P, f));
	const SPlan in_band = { 1.966f, 1.966f }, past_band = { 1.963f, 1.963f };     // the border is x + z = 4 - (0.05 + 0.001) * sqrt(2) = 3.92788
	CHECK(PointInConvex(f, in_band, 0.f) && !PointInConvex(f, past_band, 0.f));
}

static void test_footprint_degenerate()
{
	TPoly f;
	const STri below = { {0, 0.99f, 0}, {0, 0.99f, 4}, {4, 0.99f, 0} };            // 1 cm below a floor at 1: deeper than the sink
	CHECK(!Footprint(below, 1.f, P, f));
	const STri above = { {0, 1.8f, 0}, {0, 1.8f, 4}, {4, 1.8f, 0} };               // above the wheel
	CHECK(!Footprint(above, 1.f, P, f));
	const STri post = { {2, 1, 2}, {2, 3, 2}, {2, 2, 2} };                         // no area, a plan point
	CHECK(Footprint(post, 1.f, P, f) && f.size() >= 8 && PolyArea(f) > 0.38f && PolyArea(f) < 0.49f);   // between the circle and the square of radius 0.35
	const STri flat_line = { {0, 1, 0}, {1, 1, 0}, {2, 1, 0} };                    // no area, in the floor's plane
	CHECK(Footprint(flat_line, 1.f, P, f) && PolyArea(f) > 0);
}

static void test_reversed_copy()
{
	const STri a = { {0, 1, 0}, {0, 1, 4}, {4, 1, 0} }, rev = { a.a, a.c, a.b };
	SZoneMesh m; BuildZone(a, &rev, 1, 0, P, m);
	CHECK(close_to(area(m), 8.f));                                                  // a two-sided floor is a zone
	SZoneMesh d; BuildZone(a, &a, 1, 0, P, d);
	CHECK(close_to(area(d), 8.f) && d.lines.size() == 6);                           // a copy of the floor is the floor (spec 8.10)
}

static void test_same_face()
{
	const STri a = { {0, 1, 0}, {0, 1, 4}, {4, 1, 0} };
	const STri same = a, rot = { a.b, a.c, a.a }, rev = { a.a, a.c, a.b };
	const STri zero = { {-0.f, 1, -0.f}, {-0.f, 1, 4}, {4, 1, -0.f} };            // +0 equals -0
	STri step = a; step.c.x = nextafterf(4.f, 5.f);                                // one corner one float step away
	STri high = a; high.b.y = nextafterf(1.f, 2.f);
	CHECK(SameFace(a, same) && SameFace(same, a) && SameFace(a, zero));
	CHECK(!SameFace(a, rot) && !SameFace(a, rev) && !SameFace(a, step) && !SameFace(a, high));
	// Each intruder once (ruling R12): the first of every set of copies, in the original order.
	const STri list[8] = { step, a, rot, zero, high, same, step, rev };
	std::vector<size_t> keep;
	liftzone_detail::FirstOfEachFace(list, 8, keep);
	CHECK(keep.size() == 5 && keep[0] == 0 && keep[1] == 1 && keep[2] == 2 && keep[3] == 4 && keep[4] == 7);
	liftzone_detail::FirstOfEachFace(list, 0, keep);
	CHECK(keep.empty());
}

static void test_copy_is_floor()   // a copy of the floor in the mesh is the floor, not an intruder (spec 7.1 R3, 8.10)
{
	const STri a = { {0, 1, 0}, {0, 1, 4}, {4, 1, 0} }, b = { {4, 1, 0}, {0, 1, 4}, {4, 1, 4} };
	const STri others[3] = { a, b, b };                                             // the copy of a, the neighbour and its copy
	SZoneMesh with, without;
	BuildZone(a, others, 3, 0, P, with);
	BuildZone(a, &b, 1, 0, P, without);
	CHECK(close_to(area(with), 7.71410f, 2e-3f) && fabsf(area(with) - area(without)) <= 1e-5f);
	// A copy of an intruder is that intruder (ruling R12): the outline is the one without the copy.
	printf("  copy is floor: outline %u segments %.5f m with the copies, %u segments %.5f m without\n",
		(unsigned)(with.lines.size() / 2), length(with), (unsigned)(without.lines.size() / 2), length(without));
	CHECK(with.lines.size() == without.lines.size() && fabsf(length(with) - length(without)) <= 1e-4f);
	const SVec in = { 1, 1, 1 }, band = { 1.98f, 1, 1.98f };
	CHECK(CleanPoint(in, a, others, 3, P) && !CleanPoint(band, a, others, 3, P));
	// The corners in another order: not a copy but a plane twin (spec 7.1; 9 places on three levels have one, 8.10.5).
	// With a smaller id it draws the overlap, so the floor keeps nothing; the point rule skips it inside its plan.
	const STri rot = { a.b, a.c, a.a };
	SZoneMesh r; BuildZone(a, &rot, 1, 1, P, r);
	CHECK(r.tris.empty() && CleanPoint(in, a, &rot, 1, P));
	// A coplanar piece that overlaps the floor without being its copy is a plane twin too: with a smaller id its
	// footprint is the plan grown by b, with a larger one the floor keeps the overlap.
	const STri part = { {0, 1, 0}, {0, 1, 2}, {2, 1, 0} };
	const SVec mid = { 0.5f, 1, 0.5f };                                              // inside part, off its edges
	SZoneMesh q, q0; BuildZone(a, &part, 1, 1, P, q); BuildZone(a, &part, 1, 0, P, q0);
	CHECK(CleanPoint(mid, a, &part, 1, P) && !in_zone(q, mid, 0.f) && area(q) < 6.5f && in_zone(q0, mid, 0.f));
}

static void test_overflow()
{
	const STri a = { {0, 0, 0}, {0, 0, 40}, {40, 0, 0} };
	std::vector<STri> posts;                                                        // 600 two-sided upright triangles
	for (int i = 0; i < 24; ++i) for (int j = 0; j < 25; ++j) add_post(posts, 1.f + i, 1.f + 0.5f * j);
	SZoneParams small_limit = P; small_limit.max_pieces = 16;
	SZoneMesh m; BuildZone(a, &posts[0], posts.size(), 0, small_limit, m);
	CHECK(m.overflow && m.tris.empty() && m.lines.empty());
	SZoneParams large_limit = P; large_limit.max_pieces = 100000;
	SZoneMesh all; BuildZone(a, &posts[0], posts.size(), 0, large_limit, all);
	CHECK(!all.overflow);
	for (size_t i = 0; i + 2 < all.tris.size(); i += 3) CHECK(CleanPoint(centre_of(all, i), a, &posts[0], posts.size(), P));
}

// What a scene run found: samples inside a zone, those of them that fail CleanPoint, the clean samples
// and those of them inside a zone, and the summed zone area.
struct SSceneRun { int inside, false_marks, clean, covered; double area; };

// 40 random scenes, a fixed seed, 500 samples each, all moved by o, with the parameters p.
// scene: floor {(0,0,0),(0,0,10),(10,0,0)}; 6 random triangles with corners in x, z 0..10 and y -0.2..1.2, each
// also reversed when two_sided (else one-sided intruders: the wheel may stand behind a face)
static SSceneRun random_scenes(const SVec& o, const SZoneParams& p = P, bool two_sided = true)
{
	const STri origin_floor = { {0, 0, 0}, {0, 0, 10}, {10, 0, 0} }, a = moved(origin_floor, o);
	g_seed = 12345u;
	SSceneRun run = { 0, 0, 0, 0, 0 };
	for (int scene = 0; scene < 40; ++scene)
	{
		std::vector<STri> others;
		for (int k = 0; k < 6; ++k)
		{
			STri t;
			t.a.x = rnd(0, 10); t.a.y = rnd(-0.2f, 1.2f); t.a.z = rnd(0, 10);
			t.b.x = rnd(0, 10); t.b.y = rnd(-0.2f, 1.2f); t.b.z = rnd(0, 10);
			t.c.x = rnd(0, 10); t.c.y = rnd(-0.2f, 1.2f); t.c.z = rnd(0, 10);
			const STri rev = { t.a, t.c, t.b };
			others.push_back(moved(t, o));
			if (two_sided)
				others.push_back(moved(rev, o));
		}
		SZoneMesh m; BuildZone(a, &others[0], others.size(), 0, p, m);
		run.area += area(m);
		for (int i = 0; i < 500; ++i)
		{
			const SVec s = Add(floor_sample(), o);
			const bool clean = CleanPoint(s, a, &others[0], others.size(), p);
			if (clean) { ++run.clean; if (in_zone(m, s, 0.f)) ++run.covered; }
			if (!in_zone(m, s, 1e-4f)) continue;                                    // inside a zone triangle by 1e-4
			++run.inside;
			if (!clean) ++run.false_marks;
		}
	}
	return run;
}

// The floor as above with 5 axis-aligned walls of length 2, height 2, all moved by o, with the parameters p;
// 4000 samples. A two-sided wall has both faces; a one-sided wall only the first face (its first two triangles).
static SSceneRun wall_scene(const SVec& o, const SZoneParams& p = P, bool two_sided = true)
{
	const STri origin_floor = { {0, 0, 0}, {0, 0, 10}, {10, 0, 0} }, a = moved(origin_floor, o);
	g_seed = 4242u;
	std::vector<STri> walls;
	for (int k = 0; k < 5; ++k)
	{
		const float x = rnd(0, 8), z = rnd(0, 8);
		const bool along_x = (k & 1) != 0;
		const SVec p0 = { x, 0, z }, p1 = { along_x ? x + 2 : x, 0, along_x ? z : z + 2 };
		const SVec p2 = { p1.x, 2, p1.z }, p3 = { p0.x, 2, p0.z };
		const STri t[4] = { {p0, p1, p2}, {p0, p2, p3}, {p0, p2, p1}, {p0, p3, p2} };
		for (int j = 0; j < (two_sided ? 4 : 2); ++j) walls.push_back(moved(t[j], o));
	}
	SZoneMesh m; BuildZone(a, &walls[0], walls.size(), 0, p, m);
	SSceneRun run = { 0, 0, 0, 0, area(m) };
	for (int i = 0; i < 4000; ++i)
	{
		const SVec s = Add(floor_sample(), o);
		const bool clean = CleanPoint(s, a, &walls[0], walls.size(), p);
		if (in_zone(m, s, 1e-4f)) { ++run.inside; if (!clean) ++run.false_marks; }
		if (!clean) continue;
		++run.clean;
		if (in_zone(m, s, 0.f)) ++run.covered;
	}
	return run;
}

// The float x + o - o (exact), with a store between the two, so that /fp:fast cannot fold it to x.
static float back_of(float x, float o)
{
	volatile float far_away = x + o;
	return far_away - o;
}

// The triangle moved by o and back again: the float corners of the far scene, at the origin.
static STri moved_back(const STri& t, const SVec& o)
{
	const STri b = { { back_of(t.a.x, o.x), back_of(t.a.y, o.y), back_of(t.a.z, o.z) }, { back_of(t.b.x, o.x), back_of(t.b.y, o.y), back_of(t.b.z, o.z) },
		{ back_of(t.c.x, o.x), back_of(t.c.y, o.y), back_of(t.c.z, o.z) } };
	return b;
}

// A floor cut finely: a 5 by 5 grid of coplanar 0.4 m cells of two triangles each, the first triangle of the
// centre cell as the floor, the other 49 as intruders, all moved by o (back to the origin with back: the same
// float corners, at the origin); 2000 samples of the floor. The rounding of the corners alone changes the
// zone here by more than 1 % at 1150 m (the 45 degree corners of the footprints), so the far scene is
// compared with its own corners moved back.
static SSceneRun grid_scene(const SVec& o, bool back)
{
	const float cell = 0.4f;
	std::vector<STri> others;
	STri a = { {0, 0, 0}, {0, 0, 0}, {0, 0, 0} };
	for (int i = 0; i < 5; ++i)
		for (int j = 0; j < 5; ++j)
		{
			const float x = cell * i, z = cell * j;
			const STri first = { {x, 0, z}, {x, 0, z + cell}, {x + cell, 0, z} }, second = { {x + cell, 0, z}, {x, 0, z + cell}, {x + cell, 0, z + cell} };
			if (i == 2 && j == 2) a = back ? moved_back(first, o) : moved(first, o); else others.push_back(back ? moved_back(first, o) : moved(first, o));
			others.push_back(back ? moved_back(second, o) : moved(second, o));
		}
	SZoneMesh m; BuildZone(a, &others[0], others.size(), 0, P, m);
	SSceneRun run = { 0, 0, 0, 0, area(m) };
	g_seed = 777u;
	for (int i = 0; i < 2000; ++i)
	{
		const float x = rnd(0, cell), z = rnd(0, cell);
		if (!(x + z < cell)) continue;
		const SVec at = { 2 * cell + x, 0, 2 * cell + z }, s = back ? at : Add(at, o);
		if (in_zone(m, s, 1e-4f) && (++run.inside, !CleanPoint(s, a, &others[0], others.size(), P))) ++run.false_marks;
	}
	return run;
}

static void test_no_false_positive()
{
	const SSceneRun run = random_scenes(c_origin);
	printf("  no false positive: %d samples inside a zone\n", run.inside);
	CHECK(run.inside > 0 && run.false_marks == 0);
}

static void test_coverage()
{
	const SSceneRun run = wall_scene(c_origin);
	printf("  coverage: %d of %d clean samples inside a zone\n", run.covered, run.clean);
	CHECK(run.clean > 0 && run.covered >= 0.85 * run.clean && run.false_marks == 0);
}

// The random scenes, the wall scene and the finely cut floor far from the origin: no false mark, the wall
// scene's coverage, and the summed zone area within 1 % of the same scene at the origin (for the finely cut
// floor: of its float corners moved back to the origin).
static void test_far_from_origin()
{
	const SSceneRun random0 = random_scenes(c_origin), wall0 = wall_scene(c_origin);
	for (int k = 0; k < 2; ++k)
	{
		const SVec& o = c_far[k];
		const SSceneRun random = random_scenes(o), wall = wall_scene(o), grid = grid_scene(o, false), grid0 = grid_scene(o, true);
		printf("  at %g,%g,%g: random %d inside, %d false, area %.4f of %.4f; walls %d of %d clean covered, %d false, area %.4f of %.4f; grid %d inside, %d false, area %.5f of %.5f\n",
			o.x, o.y, o.z, random.inside, random.false_marks, random.area, random0.area, wall.covered, wall.clean, wall.false_marks, wall.area, wall0.area,
			grid.inside, grid.false_marks, grid.area, grid0.area);
		CHECK(grid0.inside > 0 && grid0.false_marks == 0 && grid0.area > 0);
		CHECK(grid.false_marks == 0 && fabs(grid.area - grid0.area) <= 0.01 * grid0.area);
		CHECK(random.inside > 0 && random.false_marks == 0);
		CHECK(fabs(random.area - random0.area) <= 0.01 * random0.area);
		CHECK(wall.clean > 0 && wall.covered >= 0.85 * wall.clean && wall.false_marks == 0);
		CHECK(fabs(wall.area - wall0.area) <= 0.01 * wall0.area);
	}
}

// The plan point (x, z) turned by angle degrees about the origin, then moved by o (float sums).
static SVec turned(float x, float y, float z, double angle, const SVec& o)
{
	const double c = cos(angle * 3.14159265358979323846 / 180), s = sin(angle * 3.14159265358979323846 / 180);
	const SVec at = { (float)(c * x - s * z), y, (float)(s * x + c * z) };
	return Add(at, o);
}

// The triangle a, b, c, its corners reordered so that its engine normal points along (dx, dz) in plan.
static STri facing(const SVec& a, const SVec& b, const SVec& c, double dx, double dz)
{
	const STri t = { a, b, c }, rev = { a, c, b };
	const SVec n = Cross(Sub(t.b, t.a), Sub(t.c, t.b));
	return n.x * dx + n.z * dz >= 0 ? t : rev;
}

// A w by w square at height h of two triangles, with four one-sided walls that hang from its edges down to 0
// and face outward: a ledge on every side. Turned by angle and moved by o. top gets the four top corners
// (0,0), (w,0), (w,w), (0,w) in that order; with level_top the corners 1 to 3 take the float height of corner 0.
// f0 is the floor triangle with x + z < w (before the turn), f1 the one with x + z > w.
// Used by platform_rim and box_top. Forced inline: inlined, the compiler folds cos and sin of box_top's constant
// angle; computed at run time under TAS_LIFT_ZONE_PC24 (24 bits) a corner moves by one float step. The printed
// "inside" counts of test_box_top_copies depend on it, and no check reads their exact values.
static __forceinline void ledge_scene(float h, float w, double angle, const SVec& o, bool level_top, SVec top[4], STri& f0, STri& f1, std::vector<STri>& walls)
{
	SVec low[4];
	const float cx[4] = { 0, w, w, 0 }, cz[4] = { 0, 0, w, w };
	for (int i = 0; i < 4; ++i)
	{
		top[i] = turned(cx[i], h, cz[i], angle, o);
		low[i] = turned(cx[i], 0, cz[i], angle, o);
	}
	if (level_top)
		top[1].y = top[2].y = top[3].y = top[0].y;   // one float height for the whole top
	// The floor: up-facing triangles (0,0)-(0,w)-(w,0) and (w,0)-(0,w)-(w,w), as test_diagonal_seam.
	const STri t0 = { top[0], top[3], top[1] }, t1 = { top[1], top[3], top[2] };
	f0 = t0; f1 = t1;
	walls.clear();
	for (int i = 0; i < 4; ++i)
	{
		const int j = (i + 1) % 4;
		// The outward direction of edge i..j of the counter-clockwise (in x, z) square, turned.
		const double ex = cx[j] - cx[i], ez = cz[j] - cz[i];
		const double c = cos(angle * 3.14159265358979323846 / 180), s = sin(angle * 3.14159265358979323846 / 180);
		const double ox = ez, oz = -ex;   // outward of the square 0,0 w,0 w,w 0,w (x right, z up: the inside is on the left)
		const double dx = c * ox - s * oz, dz = s * ox + c * oz;
		walls.push_back(facing(top[i], top[j], low[j], dx, dz));
		walls.push_back(facing(top[i], low[j], low[i], dx, dz));
	}
}

// A 4 m by 4 m platform at height 1 of two triangles (diagonal (0,4)..(4,0)), with four one-sided walls that
// hang from its edges down to 0 and face outward: a ledge on every side. Turned by angle and moved by o.
// Points 2 cm inside each drop-off edge (9 per edge, on both triangles) must pass CleanPoint (the wheel's
// centre is behind every wall) and must be drawn. Returns the drawn count; sets the clean count and rim_gap, the
// smallest plan distance of a zone corner from the line of a drop-off edge (the 1 mm margin of the footprints).
static int platform_rim(double angle, const SVec& o, const SZoneParams& p, int& clean, int& total, float& zone_area, double& rim_gap)
{
	const float h = 1, w = 4;
	SVec top[4];
	STri f0, f1;
	std::vector<STri> walls;
	ledge_scene(h, w, angle, o, false, top, f0, f1, walls);
	std::vector<STri> others0(walls), others1(walls);
	others0.push_back(f1);
	others1.push_back(f0);
	SZoneMesh m0, m1;
	BuildZone(f0, &others0[0], others0.size(), 0, p, m0);
	BuildZone(f1, &others1[0], others1.size(), 0, p, m1);
	zone_area = area(m0) + area(m1);
	rim_gap = 1e30;
	for (int z = 0; z < 2; ++z)
	{
		const SZoneMesh& m = z == 0 ? m0 : m1;
		for (size_t c = 0; c < m.tris.size(); ++c)
			for (int i = 0; i < 4; ++i)
			{
				const SVec& a = top[i]; const SVec& b = top[(i + 1) % 4];
				const double ex = (double)b.x - a.x, ez = (double)b.z - a.z, px = (double)m.tris[c].x - a.x, pz = (double)m.tris[c].z - a.z;
				const double gap = fabs(ex * pz - ez * px) / sqrt(ex * ex + ez * ez);
				if (gap < rim_gap) rim_gap = gap;
			}
	}
	int drawn = 0;
	clean = 0; total = 0;
	const float in = 0.02f;
	for (int e = 0; e < 4; ++e)
		for (int k = 1; k <= 9; ++k)
		{
			const float t = 0.4f * k;
			float x = 0, z = 0;
			if (e == 0) { x = t; z = in; } else if (e == 1) { x = w - in; z = t; } else if (e == 2) { x = t; z = w - in; } else { x = in; z = t; }
			const SVec s = turned(x, h, z, angle, o);
			const bool on0 = x + z < w;   // the triangle under the point
			const STri& floor = on0 ? f0 : f1;
			const std::vector<STri>& others = on0 ? others0 : others1;
			const SZoneMesh& m = on0 ? m0 : m1;
			++total;
			if (CleanPoint(s, floor, &others[0], others.size(), p)) ++clean;
			if (in_zone(m, s, 0.f)) ++drawn;
		}
	// The strict rule on the whole platform: no drawn sample fails CleanPoint.
	g_seed = 99u;
	for (int i = 0; i < 2000; ++i)
	{
		const float x = rnd(0, w), z = rnd(0, w);
		const SVec s = turned(x, h, z, angle, o);
		const bool on0 = x + z < w;
		const STri& floor = on0 ? f0 : f1;
		const std::vector<STri>& others = on0 ? others0 : others1;
		if (in_zone(on0 ? m0 : m1, s, 1e-4f) && !CleanPoint(s, floor, &others[0], others.size(), p)) drawn = -100000;
	}
	return drawn;
}

static void test_platform_rim()   // drop-off edges: the clean floor beside them is drawn (rf-review I1)
{
	const SVec offsets[2] = { { 0, 0, 0 }, { 1150, 150, 500 } };
	const double angles[2] = { 0, 30 };
	for (int pi = 0; pi < 2; ++pi)
	{
		const SZoneParams p = pi == 0 ? P : DefaultZoneParams();
		for (int k = 0; k < 2; ++k)
			for (int a = 0; a < 2; ++a)
			{
				int clean = 0, total = 0; float zone_area = 0; double rim_gap = 0;
				const int drawn = platform_rim(angles[a], offsets[k], p, clean, total, zone_area, rim_gap);
				printf("  platform b=%.2f angle %g at %g,%g,%g: rim %d of %d clean, %d drawn, zone %.4f of 16, nearest zone corner %.4f mm from a rim\n", p.seam_band, angles[a],
					offsets[k].x, offsets[k].y, offsets[k].z, clean, total, drawn, zone_area, rim_gap * 1000);
				CHECK(clean == total && drawn == total);
				CHECK(rim_gap >= 0.0005);                                                       // the 1 mm margin holds
			}
	}
}

// The top of a box: 1 m by 1 m at height 1 of two triangles, with four one-sided walls that hang from its edges
// down to 0, turned by 26.6 degrees and moved by o (as platform_rim). With copies every triangle of the mesh is
// there twice, as the level compiler leaves a model that was put into a level twice (spec 8.10). Returns the
// summed zone area of the two top triangles. inside counts the samples of a 2 cm grid that lie in a zone triangle
// by 0.1 mm, false_marks those of them that fail CleanPoint, clean the samples that pass CleanPoint and covered
// those of them in a zone triangle. segments and lengths get the outline of f0 and of f1: its segment count and
// its summed length.
static float box_top(bool copies, const SVec& o, const SZoneParams& p, int& inside, int& false_marks, int& clean, int& covered,
	size_t segments[2], float lengths[2])
{
	const float h = 1, w = 1;
	const double angle = 26.6;
	SVec top[4];
	STri f0, f1;
	std::vector<STri> walls;
	ledge_scene(h, w, angle, o, true, top, f0, f1, walls);
	std::vector<STri> others0, others1;
	for (int n = 0; n < (copies ? 2 : 1); ++n)
	{
		others0.insert(others0.end(), walls.begin(), walls.end());
		others1.insert(others1.end(), walls.begin(), walls.end());
		others0.push_back(f1);
		others1.push_back(f0);
	}
	if (copies)
	{
		others0.push_back(f0);   // the floor's own copy
		others1.push_back(f1);
	}
	SZoneMesh m0, m1;
	BuildZone(f0, &others0[0], others0.size(), 0, p, m0);
	BuildZone(f1, &others1[0], others1.size(), 0, p, m1);
	segments[0] = m0.lines.size() / 2; segments[1] = m1.lines.size() / 2;
	lengths[0] = length(m0); lengths[1] = length(m1);
	inside = false_marks = clean = covered = 0;
	for (int i = 1; i < 50; ++i)
		for (int j = 1; j < 50; ++j)
		{
			const float x = 0.02f * i, z = 0.02f * j;
			if (i + j == 50) continue;   // on the diagonal
			const SVec s = turned(x, h, z, angle, o);
			const SVec foot = { s.x, top[0].y, s.z };
			const bool on0 = i + j < 50;
			const STri& floor = on0 ? f0 : f1;
			const std::vector<STri>& others = on0 ? others0 : others1;
			const SZoneMesh& m = on0 ? m0 : m1;
			const bool ok = CleanPoint(foot, floor, &others[0], others.size(), p);
			if (ok) { ++clean; if (in_zone(m, foot, 0.f)) ++covered; }
			if (!in_zone(m, foot, 1e-4f)) continue;
			++inside;
			if (!ok) ++false_marks;
		}
	return area(m0) + area(m1);
}

static void test_box_top_copies()   // a model that is in the mesh twice shows the zone of the model that is there once (spec 8.10)
{
	const SVec offsets[2] = { { 0, 0, 0 }, { -247.5f, -24.37f, -135.7f } };   // the origin, and the blue box of save cordonbox
	for (int pi = 0; pi < 2; ++pi)
	{
		const SZoneParams p = pi == 0 ? P : DefaultZoneParams();
		for (int k = 0; k < 2; ++k)
		{
			int in1 = 0, false1 = 0, clean1 = 0, cov1 = 0, in2 = 0, false2 = 0, clean2 = 0, cov2 = 0;
			size_t seg1[2], seg2[2];
			float len1[2], len2[2];
			const float once = box_top(false, offsets[k], p, in1, false1, clean1, cov1, seg1, len1), twice = box_top(true, offsets[k], p, in2, false2, clean2, cov2, seg2, len2);
			printf("  box top b=%.2f at %g,%g,%g: zone %.5f once, %.5f twice; inside %d and %d, false %d and %d, clean %d and %d, covered %d and %d\n", p.seam_band,
				offsets[k].x, offsets[k].y, offsets[k].z, once, twice, in1, in2, false1, false2, clean1, clean2, cov1, cov2);
			CHECK(once > 0.7f && fabsf(twice - once) <= 1e-4f);                         // the copies change nothing
			CHECK(in1 > 0 && in2 > 0 && false1 == 0 && false2 == 0);
			CHECK(clean2 == clean1 && cov2 >= 0.85 * clean2);
			// A copy of an intruder is that intruder (ruling R12): each top triangle's outline is the one without copies.
			for (int f = 0; f < 2; ++f)
			{
				printf("    outline of f%d: %u segments %.5f m once, %u segments %.5f m twice\n", f, (unsigned)seg1[f], len1[f], (unsigned)seg2[f], len2[f]);
				CHECK(seg2[f] == seg1[f] && fabsf(len2[f] - len1[f]) <= 1e-4f);
			}
		}
	}
}

// One-sided intruders and the production band (rf-review I1, M8): the strict rule, and the coverage.
static void test_scene_variants()
{
	const SVec* places[3] = { &c_origin, &c_far[0], &c_far[1] };
	for (int v = 0; v < 3; ++v)
	{
		const SZoneParams p = v == 1 ? P : DefaultZoneParams();
		const bool two_sided = v == 2;
		for (int k = 0; k < 3; ++k)
		{
			const SVec& o = *places[k];
			const SSceneRun random = random_scenes(o, p, two_sided), wall = wall_scene(o, p, two_sided);
			printf("  b=%.2f %s at %g,%g,%g: random %d inside, %d false, %d of %d clean covered; walls %d of %d clean covered, %d false\n", p.seam_band,
				two_sided ? "two-sided" : "one-sided", o.x, o.y, o.z, random.inside, random.false_marks, random.covered, random.clean, wall.covered, wall.clean, wall.false_marks);
			CHECK(random.inside > 0 && random.false_marks == 0);
			CHECK(wall.clean > 0 && wall.covered >= 0.85 * wall.clean && wall.false_marks == 0);
		}
	}
}

// One floor triangle and one intruder, the production parameters, a grid of 1 cm over the floor: the grid
// points inside a zone triangle by 0.1 mm that fail CleanPoint. The clean test comes first (one intruder:
// cheap), the zone test only for the points that fail it.
static long fixed_case_false_marks(const STri& floor, const STri& other)
{
	const SZoneParams p = DefaultZoneParams();
	SZoneMesh m; BuildZone(floor, &other, 1, 0, p, m);
	long bad = 0;
	for (float x = 0.005f; x < 10; x += 0.01f)
		for (float z = 0.005f; x + z < 10; z += 0.01f)
		{
			const SVec s = { floor.a.x + x, floor.a.y, floor.a.z + z };
			if (!CleanPoint(s, floor, &other, 1, p) && in_zone(m, s, 1e-4f)) ++bad;
		}
	return bad;
}

// The fixed cases R1 to R3 of the re-review, with its exact floats: a clip line of Fix A
// that passes a footprint corner within a float step. Each case: no false mark on a 1 cm grid.
static void test_fixed_cases()
{
	const STri floor1 = { { 650, 30, 480 }, { 650, 30, 490 }, { 660, 30, 480 } };
	const STri floor2 = { { 1150, 150, 500 }, { 1150, 150, 510 }, { 1160, 150, 500 } };
	const STri r1 = { { 656.371094f, 28, 484.089569f }, { 655.785583f, 30, 482.609955f }, { 656.132629f, 30, 484.143524f } };             // a leaning wall hanging from the floor's plane
	const STri r2 = { { 1152.65417f, 150.417648f, 503.077789f }, { 1150.75928f, 151.068909f, 505.105194f }, { 1152.58435f, 150.671188f, 505.650604f } };   // a raised triangle
	const STri r3 = { { 1154.30176f, 148, 501.071381f }, { 1154.62427f, 148, 501.487701f }, { 1154.62427f, 150, 501.487701f } };          // a vertical wall hanging to the floor's height
	const long b1 = fixed_case_false_marks(floor1, r1), b2 = fixed_case_false_marks(floor2, r2), b3 = fixed_case_false_marks(floor2, r3);
	printf("  fixed cases: R1 %ld, R2 %ld, R3 %ld false grid points\n", b1, b2, b3);
	CHECK(b1 == 0 && b2 == 0 && b3 == 0);
}

// Turned walls far from the origin: scenes of 4 walls of random direction and length
// 0.3..3 on the floor {(0,0,0),(0,0,10),(10,0,0)} moved by o, the production parameters, samples within 0.45 m
// of a wall in plan. kind 0: rising 0..2; 1: hanging -2..0; 2: leaning, hanging from the floor's plane (the
// top edge moved sideways by up to 0.5 m); 3: leaning, rising. One-sided walls have only their first face.
// Returns the samples inside a zone triangle by 0.1 mm that fail CleanPoint; sets the failing samples and a
// count of drawn ones (every 8th sample is tested for that).
static long turned_walls(int kind, bool two_sided, const SVec& o, int scenes, int samples, long& unclean, long& drawn)
{
	const SZoneParams p = DefaultZoneParams();
	const STri floor = { { o.x, o.y, o.z }, { o.x, o.y, o.z + 10 }, { o.x + 10, o.y, o.z } };
	long bad = 0;
	unclean = 0; drawn = 0;
	for (int scene = 0; scene < scenes; ++scene)
	{
		std::vector<STri> walls;
		for (int k = 0; k < 4; ++k)
		{
			const float x = rnd(1, 7), z = rnd(1, 7), angle = rnd(0, 6.2831853f), len = rnd(0.3f, 3);
			const bool hangs = kind == 1 || kind == 2;
			const float y0 = hangs ? -2.f : 0.f, y1 = hangs ? 0.f : 2.f;
			const float lean = kind >= 2 ? rnd(-0.5f, 0.5f) : 0.f;
			const SVec p0 = { o.x + x, o.y + y0, o.z + z }, p1 = { o.x + x + len * cosf(angle), o.y + y0, o.z + z + len * sinf(angle) };
			SVec p2 = { p1.x, o.y + y1, p1.z }, p3 = { p0.x, o.y + y1, p0.z };
			if (lean != 0) { p2.x += lean * sinf(angle); p2.z -= lean * cosf(angle); p3.x += lean * sinf(angle); p3.z -= lean * cosf(angle); }
			const STri t[4] = { {p0, p1, p2}, {p0, p2, p3}, {p0, p2, p1}, {p0, p3, p2} };
			for (int j = 0; j < (two_sided ? 4 : 2); ++j) walls.push_back(t[j]);
		}
		SZoneMesh m; BuildZone(floor, &walls[0], walls.size(), 0, p, m);
		for (int i = 0; i < samples; ++i)
		{
			const STri& w = walls[(size_t)(rnd(0, 0.9999f) * walls.size())];
			const float u = rnd(-0.15f, 1.15f);
			const SVec s = { w.a.x + u * (w.b.x - w.a.x) + rnd(-0.45f, 0.45f), o.y, w.a.z + u * (w.b.z - w.a.z) + rnd(-0.45f, 0.45f) };
			if (!(s.x > o.x && s.z > o.z && (s.x - o.x) + (s.z - o.z) < 10)) continue;
			if ((i & 7) == 0 && in_zone(m, s, 1e-4f)) ++drawn;
			if (CleanPoint(s, floor, &walls[0], walls.size(), p)) continue;
			++unclean;
			if (in_zone(m, s, 1e-4f)) ++bad;
		}
	}
	return bad;
}

static void test_turned_walls_far()
{
	const SVec places[3] = { { 650, 30, 480 }, { 1150, 150, 500 }, { -1830.5f, -42.25f, 1999.75f } };
	const char* names[4] = { "rising", "hanging", "leaning hanging", "leaning rising" };
	long all = 0;
	for (int kind = 0; kind < 4; ++kind)
		for (int sides = 0; sides < 2; ++sides)
			for (int k = 0; k < 3; ++k)
			{
				g_seed = 9001u + kind * 17 + sides * 5;
				long unclean = 0, drawn = 0;
				const long bad = turned_walls(kind, sides == 1, places[k], 60, 3000, unclean, drawn);
				if (bad || k == 0)
					printf("  turned walls %s %s at %g,%g,%g: %ld false marks of %ld failing samples, %ld drawn of every 8th\n", names[kind], sides ? "two-sided" : "one-sided",
						places[k].x, places[k].y, places[k].z, bad, unclean, drawn);
				CHECK(bad == 0 && unclean > 0 && drawn > 0);
				all += bad;
			}
	printf("  turned walls: %ld false marks in all\n", all);
}

// The triangle a, b, c with its corners in the order that makes it exactly flat and upward (when it is flat).
static STri flat_up(const SVec& a, const SVec& b, const SVec& c)
{
	const STri t = { a, b, c }, rev = { a, c, b };
	return ExactFlatUp(t) ? t : rev;
}

// The plan points of two meshes are the same floats in the same order.
static bool same_points(const std::vector<SPlan>& u, const std::vector<SPlan>& v)
{
	if (u.size() != v.size()) return false;
	for (size_t i = 0; i < u.size(); ++i)
		if (!(u[i].x == v[i].x && u[i].z == v[i].z)) return false;
	return true;
}

// A plate in a floor (plane twins, the tiles of save barplate): the floor A {(0,1,0),(0,1,10),(10,1,0)} and a square
// plate of 0.72 m at A's float height, turned by 23.7 degrees and moved to (3, 3), all moved by o. The plate is two
// triangles: t1 the half with x + z < w before the turn (outer edges (0,0)-(w,0) and (0,w)-(0,0)), t2 the other one;
// the diagonal runs from (w,0) to (0,w). at(x, z) is the plate's own plan point (x, z) on A's height. inside lies in t1
// 1.5 cm from its outer edge z = 0 and 0.37 m from the diagonal; outside 1.5 cm beyond that edge; diagonal in t1 1.5 cm
// from the diagonal.
struct SPlate
{
	STri a, t1, t2;
	SVec inside, outside, diagonal;
	SVec o3;
	SVec at(float x, float z) const { return turned(x, 1, z, 23.7, o3); }
};

static SPlate plate_scene(const SVec& o)
{
	const float w = 0.72f;
	SPlate s;
	const STri origin_floor = { {0, 1, 0}, {0, 1, 10}, {10, 1, 0} };
	s.a = moved(origin_floor, o);
	const SVec o3 = { o.x + 3, o.y, o.z + 3 };
	s.o3 = o3;
	const SVec q0 = s.at(0, 0), q1 = s.at(w, 0), q2 = s.at(w, w), q3 = s.at(0, w);
	const STri t1 = { q0, q3, q1 }, t2 = { q1, q3, q2 };
	s.t1 = t1; s.t2 = t2;
	const float d = 0.015f / 1.41421356f;
	s.inside = s.at(0.18f, 0.015f);
	s.outside = s.at(0.18f, -0.015f);
	s.diagonal = s.at(0.5f * w - d, 0.5f * w - d);
	return s;
}

// Plane twins (spec 7.1, 7.2): which coplanar triangles at the floor's float height count as overlapping it.
static void test_plane_twin()
{
	const SVec places[3] = { c_origin, c_far[0], c_far[1] };
	for (int k = 0; k < 3; ++k)
	{
		const SVec& o = places[k];
		const SPlate s = plate_scene(o);
		CHECK(ExactFlatUp(s.a) && ExactFlatUp(s.t1) && ExactFlatUp(s.t2) && s.t1.a.y == s.a.a.y);
		CHECK(PlaneTwin(s.a, s.t1) && PlaneTwin(s.a, s.t2) && PlaneTwin(s.t1, s.a));          // the plate inside the floor
		CHECK(!PlaneTwin(s.t1, s.t2));                                                          // the plate's own diagonal
		const SVec n0 = { 10, 1, 0 }, n1 = { 0, 1, 10 }, n2 = { 10, 1, 10 };
		const STri nb = flat_up(Add(n0, o), Add(n1, o), Add(n2, o));                            // a neighbour sharing the hypotenuse
		CHECK(!PlaneTwin(s.a, nb) && !PlaneTwin(nb, s.a));
		// A T-junction neighbour beyond A's edge x = 0 whose corner lies 0.5 mm, then 2 mm inside A.
		const SVec j0 = { -1, 1, 2 }, j1 = { 0.0005f, 1, 3 }, j2 = { 0.002f, 1, 3 }, j3 = { -1, 1, 4 };
		const STri tj05 = flat_up(Add(j0, o), Add(j1, o), Add(j3, o)), tj2 = flat_up(Add(j0, o), Add(j2, o), Add(j3, o));
		CHECK(ExactFlatUp(tj05) && ExactFlatUp(tj2) && !PlaneTwin(s.a, tj05) && PlaneTwin(s.a, tj2));
		STri step = s.t1;
		step.a.y = step.b.y = step.c.y = nextafterf(s.t1.a.y, 1e9f);                            // one float step higher
		CHECK(ExactFlatUp(step) && !PlaneTwin(s.a, step));
		const STri rev = { s.a.a, s.a.c, s.a.b }, rot = { s.a.b, s.a.c, s.a.a };
		CHECK(!PlaneTwin(s.a, rev));                                                            // its normal points down
		CHECK(PlaneTwin(s.a, rot));                                                             // a copy in another cyclic order
		CHECK(!PlaneTwin(s.a, s.a));                                                            // a copy (SameFace) is the floor
	}
}

// A plate inside a floor (save barplate): the overlap is drawn once, by the triangle with the smaller id.
static void test_plate_in_floor()
{
	const SVec places[3] = { c_origin, c_far[0], c_far[1] };
	for (int pi = 0; pi < 2; ++pi)
	{
		const SZoneParams p = pi == 0 ? P : DefaultZoneParams();
		for (int k = 0; k < 3; ++k)
		{
			const SVec& o = places[k];
			const SPlate s = plate_scene(o);
			const float w = 0.72f;
			const STri plate[2] = { s.t1, s.t2 };
			// The point rule: inside the plate the plate is the floor's own face; beyond its edge and beside its
			// diagonal it is a seam.
			CHECK(CleanPoint(s.inside, s.a, plate, 2, p) && !CleanPoint(s.outside, s.a, plate, 2, p) && !CleanPoint(s.diagonal, s.a, plate, 2, p));
			// The plate's ids larger than A's (lower 0): A keeps the plate's inside, less the bands of its edges.
			SZoneMesh m; BuildZone(s.a, plate, 2, 0, p, m);
			CHECK(in_zone(m, s.inside, 0.f) && !in_zone(m, s.outside, 0.f) && !in_zone(m, s.diagonal, 0.f));
			// The plate's ids smaller than A's (lower 2): A leaves the plate to it. t1's intruders in id order are t2
			// and A, both later (lower 0); t2's are t1 (earlier) and A (later): lower 1.
			SZoneMesh ma; BuildZone(s.a, plate, 2, 2, p, ma);
			const STri for1[2] = { s.t2, s.a }, for2[2] = { s.t1, s.a };
			SZoneMesh m1, m2; BuildZone(s.t1, for1, 2, 0, p, m1); BuildZone(s.t2, for2, 2, 1, p, m2);
			CHECK(in_zone(m1, s.inside, 0.f) && CleanPoint(s.inside, s.t1, for1, 2, p));
			const int holders = (in_zone(ma, s.inside, 0.f) ? 1 : 0) + (in_zone(m1, s.inside, 0.f) ? 1 : 0) + (in_zone(m2, s.inside, 0.f) ? 1 : 0);
			CHECK(holders == 1);
			// A 1 cm grid over the plate and 0.2 m around it: no fill point fails CleanPoint (each zone with its floor);
			// with the smaller ids A holds no point of the plate, and no point is in two zones.
			int inside = 0, false_marks = 0, on_plate = 0, a_on_plate = 0, twice = 0, small_inside = 0;
			for (int i = -20; i <= 92; ++i)
				for (int j = -20; j <= 92; ++j)
				{
					const float x = 0.01f * i + 0.003f, z = 0.01f * j + 0.003f;
					const SVec pt = s.at(x, z);
					if (in_zone(m, pt, 1e-4f)) { ++inside; if (!CleanPoint(pt, s.a, plate, 2, p)) ++false_marks; }
					const bool ia = in_zone(ma, pt, 1e-4f), i1 = in_zone(m1, pt, 1e-4f), i2 = in_zone(m2, pt, 1e-4f);
					if (ia && !CleanPoint(pt, s.a, plate, 2, p)) ++false_marks;
					if (i1 && !CleanPoint(pt, s.t1, for1, 2, p)) ++false_marks;
					if (i2 && !CleanPoint(pt, s.t2, for2, 2, p)) ++false_marks;
					if (ia || i1 || i2) ++small_inside;
					if ((ia ? 1 : 0) + (i1 ? 1 : 0) + (i2 ? 1 : 0) > 1) ++twice;
					if (x > 0.002f && z > 0.002f && x < w - 0.002f && z < w - 0.002f)
					{
						++on_plate;
						if (in_zone(ma, pt, 0.f)) ++a_on_plate;
					}
				}
			printf("  plate b=%.2f at %g,%g,%g: larger ids %d grid points drawn; smaller ids %d drawn, %d of %d plate points in A's zone, %d in two zones; %d false\n",
				p.seam_band, o.x, o.y, o.z, inside, small_inside, a_on_plate, on_plate, twice, false_marks);
			CHECK(inside > 0 && small_inside > 0 && false_marks == 0 && a_on_plate == 0 && on_plate > 0 && twice == 0);
			// Coverage, with no piece minimum (and no piece limit): every grid point that passes CleanPoint on A, t1 or
			// t2 with 14 mm slack (inside the triangle's plan by 14 mm, and the rule passes at the point and at 8
			// points 14 mm around it, so no band border is closer than 14 mm) is in a zone of A, t1 or t2 (the
			// smaller-id layout). The piece minimum drops fragments under 25 cm2; this checks the cut leaves out no more.
			SZoneParams q = p; q.min_piece_area = 0; q.max_pieces = 100000;
			SZoneMesh qa, q1, q2;
			BuildZone(s.a, plate, 2, 2, q, qa); BuildZone(s.t1, for1, 2, 0, q, q1); BuildZone(s.t2, for2, 2, 1, q, q2);
			const STri floors[3] = { s.a, s.t1, s.t2 };
			const STri* floor_others[3] = { plate, for1, for2 };
			const float slack = 0.014f;
			int clean_far = 0, missed = 0;
			for (int i = -20; i <= 92; ++i)
				for (int j = -20; j <= 92; ++j)
				{
					const SVec pt = s.at(0.01f * i + 0.003f, 0.01f * j + 0.003f);
					bool far = false;
					for (int f = 0; f < 3 && !far; ++f)
					{
						TPoly shape(3);
						shape[0].x = floors[f].a.x; shape[0].z = floors[f].a.z;
						shape[1].x = floors[f].b.x; shape[1].z = floors[f].b.z;
						shape[2].x = floors[f].c.x; shape[2].z = floors[f].c.z;
						MakeCcw(shape);
						const SPlan at = { pt.x, pt.z };
						if (!PointInConvex(shape, at, slack))
							continue;
						bool ok = CleanPoint(pt, floors[f], floor_others[f], 2, q);
						for (int dir = 0; dir < 8 && ok; ++dir)
						{
							const double ang = 0.78539816339744831 * dir;
							const SVec r = { pt.x + slack * (float)cos(ang), pt.y, pt.z + slack * (float)sin(ang) };
							ok = CleanPoint(r, floors[f], floor_others[f], 2, q);
						}
						far = ok;
					}
					if (!far)
						continue;
					++clean_far;
					if (!in_zone(qa, pt, -2e-4f) && !in_zone(q1, pt, -2e-4f) && !in_zone(q2, pt, -2e-4f))
						++missed;
				}
			printf("    no piece minimum: %d grid points clean with 14 mm slack, %d of them in no zone\n", clean_far, missed);
			CHECK(!qa.overflow && !q1.overflow && !q2.overflow && clean_far > 0 && missed == 0);
		}
	}
}

// The overlap test keeps today's zone for a coplanar neighbour; a copy in another cyclic order is a plane twin.
static void test_twin_lower()
{
	const SVec places[3] = { c_origin, c_far[0], c_far[1] };
	for (int k = 0; k < 3; ++k)
	{
		const SVec& o = places[k];
		const SPlate s = plate_scene(o);
		const SVec n0 = { 10, 1, 0 }, n1 = { 0, 1, 10 }, n2 = { 10, 1, 10 };
		const STri nb = flat_up(Add(n0, o), Add(n1, o), Add(n2, o));
		// nb at index 0 with lower 0 (a later triangle) and lower 1 (an earlier one): BuildZone takes the twin path
		// only for a later plane twin, so a zone that changed with lower here would mean a coplanar neighbour that
		// is no twin was cut as one.
		CHECK(!PlaneTwin(s.a, nb));
		SZoneMesh m0, m1; BuildZone(s.a, &nb, 1, 0, P, m0); BuildZone(s.a, &nb, 1, 1, P, m1);
		CHECK(!m0.tris.empty() && same_points(m0.tris, m1.tris) && same_points(m0.lines, m1.lines));
		const STri rot = { s.a.b, s.a.c, s.a.a };
		SZoneMesh lone, r0, r1;
		BuildZone(s.a, NULL, 0, 0, P, lone);
		BuildZone(s.a, &rot, 1, 0, P, r0);
		BuildZone(s.a, &rot, 1, 1, P, r1);
		const float perimeter = 10 + 10 + 14.1421356f;
		printf("  cyclic copy at %g,%g,%g: area %.5f of %.5f with a later copy, %u fill triangles with an earlier one\n", o.x, o.y, o.z, area(r0), area(lone),
			(unsigned)(r1.tris.size() / 3));
		CHECK(area(r0) >= area(lone) - perimeter * 0.0011f && area(r0) < area(lone) && r1.tris.empty());
	}
}

static void test_draw()
{
	SZoneMesh m; m.y = 2.f; m.overflow = false;
	const SPlan t[6] = { {0,0},{0,1},{1,0}, {1,0},{0,1},{1,1} }, l[6] = { {0,0},{0,1}, {0,1},{1,1}, {1,1},{0,0} };
	m.tris.assign(t, t + 6); m.lines.assign(l, l + 6);
	const ui::Color fill = ui::WithAlpha(ui::kWorldLiftZone, ui::kWorldLiftZoneFill), edge = ui::WithAlpha(ui::kWorldLiftZone, ui::kWorldLiftZoneEdge),
		faint = ui::WithAlpha(ui::kWorldLiftZone, ui::kWorldLiftZoneSeeThrough);
	CWorldDrawList world; SLiftZoneBudget b = { 100, 100 };
	CHECK(AppendLiftZone(world, m, false, b));
	CHECK(world.CountColor(false, fill) == 6 && world.CountColor(false, edge) == 6 && world.Tris(true).empty() && world.Lines(true).empty());
	CHECK(b.tri_vertices == 94 && b.line_vertices == 94);
	SVec lo, hi; CHECK(world.PassBounds(false, lo, hi) && lo.y == 2.f && hi.y == 2.f && lo.x == 0.f && hi.z == 1.f);
	CWorldDrawList editor; SLiftZoneBudget e = { 100, 100 };
	CHECK(AppendLiftZone(editor, m, true, e));
	CHECK(editor.CountColor(true, faint) == 6 && editor.Tris(true).empty() && editor.CountColor(false, fill) == 6 && e.line_vertices == 88);
	CWorldDrawList full; SLiftZoneBudget none = { 5, 100 };
	CHECK(!AppendLiftZone(full, m, false, none) && full.VertexCount() == 0 && none.tri_vertices == 5);
	CWorldDrawList once; SLiftZoneBudget outline_once = { 100, 10 };                // the outline (6 vertices) fits once, not twice
	CHECK(!AppendLiftZone(once, m, true, outline_once) && once.VertexCount() == 0 && outline_once.line_vertices == 10);
	CHECK(AppendLiftZone(once, m, false, outline_once) && outline_once.line_vertices == 4);
}

int main()
{
#ifdef TAS_LIFT_ZONE_PC24
	_control87(_PC_24, _MCW_PC);   // the engine's x87 precision (FPU::m24r)
#endif
	run("test_exact_flat", test_exact_flat);
	run("test_measures", test_measures);
	run("test_plan_tools", test_plan_tools);
	run("test_sink", test_sink);
	run("test_lone_triangle", test_lone_triangle);
	run("test_small_lone_triangle", test_small_lone_triangle);
	run("test_diagonal_seam", test_diagonal_seam);
	run("test_wall", test_wall);
	run("test_footprint_seam_is_exact", test_footprint_seam_is_exact);
	run("test_footprint_degenerate", test_footprint_degenerate);
	run("test_reversed_copy", test_reversed_copy);
	run("test_same_face", test_same_face);
	run("test_copy_is_floor", test_copy_is_floor);
	run("test_overflow", test_overflow);
	run("test_no_false_positive", test_no_false_positive);
	run("test_coverage", test_coverage);
	run("test_far_from_origin", test_far_from_origin);
	run("test_platform_rim", test_platform_rim);
	run("test_box_top_copies", test_box_top_copies);
	run("test_scene_variants", test_scene_variants);
	run("test_fixed_cases", test_fixed_cases);
	run("test_turned_walls_far", test_turned_walls_far);
	run("test_plane_twin", test_plane_twin);
	run("test_plate_in_floor", test_plate_in_floor);
	run("test_twin_lower", test_twin_lower);
	run("test_draw", test_draw);
	return finish();
}
