// Standalone unit test of the demo editor's core arithmetic (not part of any vcxproj): vectors,
// matrices and ray tests, the editor camera, the timeline's tick-to-pixel mapping and the table
// of the editor's own key bindings.
// Build and run from the repository root in Git Bash:
//   xr_3da/tests/build_srm_test.bat srm_math_test && intermediate/srm_tests_bin/srm_math_test/srm_math_test.exe
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include "xrGame/srm_ui/SrmUiGeometry.inl"
#include "xrGame/srm_ui/SrmUiCamera.inl"
#include "xrGame/srm_ui/SrmUiTimelineMath.inl"
#include "xrGame/srm_ui/SrmUiKeys.inl"
#include "xrGame/srm_ui/SrmUiWorldDraw.inl"

using namespace srmui;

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

static const float kPi = 3.14159265f;
static float Rad(float degrees) { return degrees * kPi / 180; }
static bool close_to(float a, float b, float eps = 1e-4f) { return fabsf(a - b) <= eps; }
static SVec V(float x, float y, float z) { SVec v = { x, y, z }; return v; }
static bool close_to(const SVec& a, const SVec& b, float eps = 1e-4f) { return close_to(a.x, b.x, eps) && close_to(a.y, b.y, eps) && close_to(a.z, b.z, eps); }

// p * M for a matrix that does not project.
static SVec Apply(const SMat4& m, const SVec& p)
{
	return V(p.x * m.m[0] + p.y * m.m[4] + p.z * m.m[8] + m.m[12], p.x * m.m[1] + p.y * m.m[5] + p.z * m.m[9] + m.m[13], p.x * m.m[2] + p.y * m.m[6] + p.z * m.m[10] + m.m[14]);
}

static bool SameMatrix(const SMat4& m, const float expected[16], float eps = 1e-5f)
{
	for (int i = 0; i < 16; ++i)
		if (!close_to(m.m[i], expected[i], eps)) { printf("  m[%d] is %g, not %g\n", i, m.m[i], expected[i]); return false; }
	return true;
}

// ---------------------------------------------------------------------------------------------
// Vectors and matrices
// ---------------------------------------------------------------------------------------------
static void vector_basics()
{
	const SVec a = V(1, 2, 3), b = V(-4, 5, 0.5f);
	CHECK(close_to(Add(a, b), V(-3, 7, 3.5f)));
	CHECK(close_to(Sub(a, b), V(5, -3, 2.5f)));
	CHECK(close_to(Scale(a, -2), V(-2, -4, -6)));
	CHECK(close_to(Dot(a, b), 7.5f));
	// The world is left-handed, x right, y up, z forward: right cross up is forward.
	CHECK(close_to(Cross(V(1, 0, 0), V(0, 1, 0)), V(0, 0, 1)));
	CHECK(close_to(Cross(V(0, 1, 0), V(0, 0, 1)), V(1, 0, 0)));
	CHECK(close_to(Cross(a, b), V(-14, -12.5f, 13)));
	CHECK(close_to(Length(V(3, 4, 12)), 13));
	CHECK(close_to(Normalize(V(0, 3, 4)), V(0, 0.6f, 0.8f)));
	CHECK(close_to(Normalize(V(0, 0, 0)), V(0, 0, 0)));              // nothing to normalize, and no NaN
	CHECK(close_to(Lerp(a, b, 0), a) && close_to(Lerp(a, b, 1), b) && close_to(Lerp(a, b, 0.25f), V(-0.25f, 2.75f, 2.375f)));
}

static void matrix_mul_applies_the_left_one_first()
{
	// Row vectors: p * (A * B) does A, then B.
	SMat4 move = Identity();
	move.m[12] = 5; move.m[13] = -1; move.m[14] = 2;
	SMat4 turn = Identity();                                       // a quarter turn to the right about y: +z becomes +x, +x becomes -z
	turn.m[0] = 0; turn.m[2] = -1; turn.m[8] = 1; turn.m[10] = 0;
	const SVec p = V(1, 2, 3);
	CHECK(close_to(Apply(Identity(), p), p));
	CHECK(close_to(Apply(move, p), V(6, 1, 5)));
	CHECK(close_to(Apply(turn, p), V(3, 2, -1)));
	CHECK(close_to(Apply(Mul(move, turn), p), V(5, 1, -6)));
	CHECK(close_to(Apply(Mul(turn, move), p), V(8, 1, 1)));
	CHECK(SameMatrix(Mul(Identity(), turn), turn.m) && SameMatrix(Mul(move, Identity()), move.m));
}

static void look_to_matches_hand_computed_matrix()
{
	// Looking along +z with y up, the axes of the view are the axes of the world: only the eye is subtracted.
	const float forward[16] = { 1, 0, 0, 0,   0, 1, 0, 0,   0, 0, 1, 0,   -1, -2, -3, 1 };
	CHECK(SameMatrix(LookTo(V(1, 2, 3), V(0, 0, 1), V(0, 1, 0)), forward));

	// Looking along +x from (1, 2, 3). As D3DXMatrixLookAtLH: zaxis = (1, 0, 0), xaxis = up cross zaxis
	// = (0, 0, -1), yaxis = zaxis cross xaxis = (0, 1, 0); the columns are the axes, the last row is
	// minus the eye along each axis: -dot(xaxis, eye) = 3, -dot(yaxis, eye) = -2, -dot(zaxis, eye) = -1.
	const float to_the_right[16] = { 0, 0, 1, 0,   0, 1, 0, 0,   -1, 0, 0, 0,   3, -2, -1, 1 };
	const SMat4 view = LookTo(V(1, 2, 3), V(1, 0, 0), V(0, 1, 0));
	CHECK(SameMatrix(view, to_the_right));
	CHECK(close_to(Apply(view, V(6, 2, 3)), V(0, 0, 5)));           // five metres ahead
	CHECK(close_to(Apply(view, V(1, 2, 2)), V(1, 0, 0)));           // one metre to the right of that view is towards -z
	CHECK(close_to(Apply(view, V(1, 3, 3)), V(0, 1, 0)));

	// Looking down a slope from (0, 10, 0); the direction does not have to be a unit vector.
	// zaxis = (0, -0.6, 0.8), xaxis = (1, 0, 0), yaxis = (0, 0.8, 0.6); last row (0, -8, 6).
	const float downhill[16] = { 1, 0, 0, 0,   0, 0.8f, -0.6f, 0,   0, 0.6f, 0.8f, 0,   0, -8, 6, 1 };
	CHECK(SameMatrix(LookTo(V(0, 10, 0), V(0, -3, 4), V(0, 1, 0)), downhill));

	// Straight down with the world's up, which is along the view: +z is taken as up, so the picture
	// has +x to the right and +z at the top, as a map has.
	const float down[16] = { 1, 0, 0, 0,   0, 0, -1, 0,   0, 1, 0, 0,   -5, -7, 30, 1 };
	CHECK(SameMatrix(LookTo(V(5, 30, 7), V(0, -1, 0), V(0, 1, 0)), down));
}

static void perspective_maps_near_and_far()
{
	// As D3DXMatrixPerspectiveFovLH(60 degrees, 16 / 9, 0.5, 100): yScale = cot(30 degrees),
	// xScale = yScale / aspect, m33 = zf / (zf - zn), m34 = 1, m43 = -zn * zf / (zf - zn).
	const float aspect = 16.f / 9;
	const float y_scale = 1.7320508f, x_scale = y_scale / aspect;
	const float expected[16] = { x_scale, 0, 0, 0,   0, y_scale, 0, 0,   0, 0, 100 / 99.5f, 1,   0, 0, -50 / 99.5f, 0 };
	const SMat4 proj = Perspective(60, aspect, 0.5f, 100);
	CHECK(SameMatrix(proj, expected));

	// With no view matrix the camera sits in the origin and looks along +z.
	float x, y, depth;
	CHECK(Project(proj, V(0, 0, 0.5f), 1920, 1080, x, y, depth));
	CHECK(close_to(x, 960) && close_to(y, 540) && close_to(depth, 0, 1e-5f));          // the near plane
	CHECK(Project(proj, V(0, 0, 100), 1920, 1080, x, y, depth));
	CHECK(close_to(x, 960) && close_to(y, 540) && close_to(depth, 1, 1e-5f));          // the far plane
	float nearer = -1, further = -1;
	CHECK(Project(proj, V(0, 0, 2), 1920, 1080, x, y, nearer) && Project(proj, V(0, 0, 50), 1920, 1080, x, y, further));
	CHECK(nearer > 0 && nearer < further && further < 1);

	// The edges of the view: 30 degrees up is the top row, y grows downwards; the sides are aspect times as far out.
	const float edge = 10 * tanf(Rad(30));
	CHECK(Project(proj, V(0, edge, 10), 1920, 1080, x, y, depth) && close_to(x, 960, 0.01f) && close_to(y, 0, 0.01f));
	CHECK(Project(proj, V(0, -edge, 10), 1920, 1080, x, y, depth) && close_to(y, 1080, 0.01f));
	CHECK(Project(proj, V(edge * aspect, 0, 10), 1920, 1080, x, y, depth) && close_to(x, 1920, 0.01f) && close_to(y, 540, 0.01f));
	CHECK(Project(proj, V(-edge * aspect, 0, 10), 1920, 1080, x, y, depth) && close_to(x, 0, 0.01f));

	// Behind the camera, and in its own plane, there is nothing to project; the outputs are left alone.
	x = y = depth = -77;
	CHECK(!Project(proj, V(0, 0, -1), 1920, 1080, x, y, depth));
	CHECK(!Project(proj, V(3, 4, 0), 1920, 1080, x, y, depth));
	CHECK(x == -77 && y == -77 && depth == -77);
	// Between the eye and the near plane a point still projects; its depth is below 0.
	CHECK(Project(proj, V(0, 0, 0.25f), 1920, 1080, x, y, depth) && depth < 0);
}

// ---------------------------------------------------------------------------------------------
// Rays
// ---------------------------------------------------------------------------------------------
static void project_and_ray_agree()
{
	const SVec eye = V(10, 5, -3);
	const float yaw = 0.7f, pitch = 0.35f;
	const SVec dir = V(sinf(yaw) * cosf(pitch), -sinf(pitch), cosf(yaw) * cosf(pitch));
	const SVec right = Normalize(Cross(V(0, 1, 0), dir)), up = Cross(dir, right);
	const SMat4 view = LookTo(eye, dir, V(0, 1, 0));
	const float sizes[2][2] = { { 1920, 1080 }, { 1280, 720 } };
	for (int s = 0; s < 2; ++s)
	{
		const float w = sizes[s][0], h = sizes[s][1];
		const SMat4 proj = Perspective(50.625f, w / h, 0.1f, 500);
		const SMat4 view_proj = Mul(view, proj);
		float x, y, depth, t;
		SVec origin, ray;

		// The point straight ahead is the middle of the screen, and the ray through the middle is the view direction.
		CHECK(Project(view_proj, Add(eye, Scale(dir, 20)), w, h, x, y, depth));
		CHECK(close_to(x, w / 2, 0.01f) && close_to(y, h / 2, 0.01f) && depth > 0 && depth < 1);
		ScreenRay(view, proj, w, h, w / 2, h / 2, origin, ray);
		CHECK(close_to(origin, eye, 1e-3f) && close_to(ray, dir));

		// Points all over the view (metres ahead, to the right, up): the ray through the pixel a point
		// projects to starts in the eye and passes through the point.
		const float offsets[5][3] = { { 20, 3, -2 }, { 5, -4, 1.5f }, { 120, 60, 30 }, { 0.5f, 0.1f, -0.1f }, { 300, -200, -100 } };
		for (int i = 0; i < 5; ++i)
		{
			const SVec p = Add(eye, Add(Scale(dir, offsets[i][0]), Add(Scale(right, offsets[i][1]), Scale(up, offsets[i][2]))));
			const float distance = Length(Sub(p, eye));
			CHECK(Project(view_proj, p, w, h, x, y, depth));
			CHECK((x > w / 2) == (offsets[i][1] > 0) && (y < h / 2) == (offsets[i][2] > 0));      // right is right, up is up
			ScreenRay(view, proj, w, h, x, y, origin, ray);
			CHECK(close_to(origin, eye, 1e-3f) && close_to(Length(ray), 1, 1e-5f));
			CHECK(RayPointDistance(origin, ray, p, t) < 1e-3f * distance + 1e-4f);
			CHECK(close_to(t, distance, 1e-3f * distance + 1e-4f));
		}

		// And the other way round: a point on the ray through a corner projects to that corner.
		const float corners[4][2] = { { 0, 0 }, { w, 0 }, { 0, h }, { w, h } };
		for (int i = 0; i < 4; ++i)
		{
			ScreenRay(view, proj, w, h, corners[i][0], corners[i][1], origin, ray);
			CHECK(Project(view_proj, Add(origin, Scale(ray, 10)), w, h, x, y, depth));
			CHECK(close_to(x, corners[i][0], 0.02f) && close_to(y, corners[i][1], 0.02f));
		}
		CHECK(!Project(view_proj, Sub(eye, Scale(dir, 5)), w, h, x, y, depth));
	}
}

// A gate as the editor shows it: half_axis[0] along its width, [1] up, [2] along the way it faces.
static SBox MakeGate(const SVec& center, float yaw_deg, float width, float height, float thickness)
{
	float dx, dz;
	DirectionFromYaw(yaw_deg, dx, dz);
	SBox box;
	box.center = center;
	box.half_axis[0] = V(dz * width / 2, 0, -dx * width / 2);
	box.half_axis[1] = V(0, height / 2, 0);
	box.half_axis[2] = V(dx * thickness / 2, 0, dz * thickness / 2);
	return box;
}

static void ray_box_hits_rotated_zone()
{
	// The default gate, 2 wide, 3 high and 0.2 thick, turned 30 degrees: it faces (0.5, 0, 0.866).
	const SVec center = V(10, 1.5f, 20);
	const SBox gate = MakeGate(center, 30, 2, 3, 0.2f);
	const SVec across = Normalize(gate.half_axis[0]), facing = Normalize(gate.half_axis[2]);
	CHECK(close_to(facing, V(0.5f, 0, 0.8660254f)) && close_to(across, V(0.8660254f, 0, -0.5f)));
	float t = -1; int face = -1;

	// Head on from the front, 5 m from the middle: the +a2 face is 0.1 nearer. From behind: the -a2 face.
	CHECK(RayBox(Add(center, Scale(facing, 5)), Scale(facing, -1), gate, t, face));
	CHECK(close_to(t, 4.9f) && face == 5);
	CHECK(RayBox(Sub(center, Scale(facing, 5)), facing, gate, t, face));
	CHECK(close_to(t, 4.9f) && face == 4);
	// The same ray with a direction of length 2: t counts in lengths of the direction.
	CHECK(RayBox(Add(center, Scale(facing, 5)), Scale(facing, -2), gate, t, face));
	CHECK(close_to(t, 2.45f) && face == 5);

	// From somewhere in front towards a point near a corner of the front face.
	const SVec origin = V(14, 3, 30);
	const SVec on_face = Add(center, Add(Scale(across, 0.9f), Add(V(0, -1.4f, 0), Scale(facing, 0.1f))));
	CHECK(RayBox(origin, Normalize(Sub(on_face, origin)), gate, t, face));
	CHECK(close_to(t, Length(Sub(on_face, origin)), 1e-3f) && face == 5);
	// A little past the edge of the face it misses.
	const SVec past_edge = Add(center, Add(Scale(across, 1.15f), Add(V(0, -1.4f, 0), Scale(facing, 0.1f))));
	CHECK(!RayBox(origin, Normalize(Sub(past_edge, origin)), gate, t, face));

	// Down from above: the top (+a1) of the gate, 7 m below. The same ray through a corner of the
	// box that the gate's sides span along the world's axes passes the turned gate.
	CHECK(RayBox(V(10, 10, 20), V(0, -1, 0), gate, t, face));
	CHECK(close_to(t, 7) && face == 3);
	CHECK(RayBox(V(10, -10, 20), V(0, 1, 0), gate, t, face) && close_to(t, 10) && face == 2);
	CHECK(!RayBox(V(10.9f, 10, 20.55f), V(0, -1, 0), gate, t, face));
	// Along the gate from its side: the +a0 end.
	CHECK(RayBox(Add(center, Scale(across, 6)), Scale(across, -1), gate, t, face) && close_to(t, 5) && face == 1);
	CHECK(RayBox(Sub(center, Scale(across, 6)), across, gate, t, face) && close_to(t, 5) && face == 0);

	// A gate behind the ray is not hit, and a miss leaves the outputs alone.
	t = -77; face = -77;
	CHECK(!RayBox(Add(center, Scale(facing, 5)), facing, gate, t, face));
	CHECK(!RayBox(origin, V(0, 0, 0), gate, t, face));               // no direction, no ray
	CHECK(t == -77 && face == -77);
	// From inside the ray meets the face it leaves through.
	CHECK(RayBox(center, across, gate, t, face) && close_to(t, 1) && face == 1);
	CHECK(RayBox(center, Scale(facing, -1), gate, t, face) && close_to(t, 0.1f) && face == 4);
}

static void ray_box_plane_when_axis_is_zero()
{
	// No thickness: a rectangle, 4 wide and 2 high, in the plane z = 5. Its normal is a0 cross a1, +z.
	SBox plate;
	plate.center = V(0, 1, 5);
	plate.half_axis[0] = V(2, 0, 0); plate.half_axis[1] = V(0, 1, 0); plate.half_axis[2] = V(0, 0, 0);
	float t = -1; int face = -1;
	CHECK(RayBox(V(1, 1.5f, 0), V(0, 0, 1), plate, t, face));
	CHECK(close_to(t, 5) && face == 4);                              // travelling along the normal it meets the -a2 side
	CHECK(RayBox(V(1, 1.5f, 9), V(0, 0, -1), plate, t, face));
	CHECK(close_to(t, 4) && face == 5);
	// At a slant, just inside a corner, and just outside.
	CHECK(RayBox(V(0, 1, 0), Normalize(V(1.9f, 0.9f, 5)), plate, t, face));
	CHECK(close_to(t, sqrtf(1.9f * 1.9f + 0.9f * 0.9f + 25)) && face == 4);
	CHECK(!RayBox(V(0, 1, 0), Normalize(V(2.1f, 0.9f, 5)), plate, t, face));
	CHECK(!RayBox(V(0, 1, 0), Normalize(V(1.9f, 1.1f, 5)), plate, t, face));
	CHECK(!RayBox(V(2.5f, 1, 0), V(0, 0, 1), plate, t, face));        // beside it
	CHECK(!RayBox(V(1, 1.5f, 6), V(0, 0, 1), plate, t, face));        // behind the ray
	CHECK(!RayBox(V(0, 1, 0), V(1, 0, 0), plate, t, face));          // parallel to it
	CHECK(!RayBox(V(-5, 1, 5), V(1, 0, 0), plate, t, face));         // inside its plane: an edge is not a hit

	// Any axis may be the flat one; the normal is the cross product of the other two in turn (a1 cross a2 here, +x).
	SBox wall;
	wall.center = V(3, 0, 0);
	wall.half_axis[0] = V(0, 0, 0); wall.half_axis[1] = V(0, 1, 0); wall.half_axis[2] = V(0, 0, 2);
	CHECK(RayBox(V(0, 0.5f, 1), V(1, 0, 0), wall, t, face) && close_to(t, 3) && face == 0);
	CHECK(RayBox(V(7, 0.5f, 1), V(-1, 0, 0), wall, t, face) && close_to(t, 4) && face == 1);
	CHECK(!RayBox(V(0, 0.5f, 2.5f), V(1, 0, 0), wall, t, face));

	// Two flat axes leave a line and three a point: nothing to hit.
	SBox line = wall; line.half_axis[1] = V(0, 0, 0);
	CHECK(!RayBox(V(0, 0, 0), V(1, 0, 0), line, t, face));
	SBox point = line; point.half_axis[2] = V(0, 0, 0);
	CHECK(!RayBox(V(0, 0, 0), V(1, 0, 0), point, t, face));
}

static void ray_point_and_plane()
{
	float t = -1;
	// The nearest point of the ray to (3, 4, 10) is 10 along it, 5 away.
	CHECK(close_to(RayPointDistance(V(0, 0, 0), V(0, 0, 1), V(3, 4, 10), t), 5) && close_to(t, 10));
	CHECK(close_to(RayPointDistance(V(0, 0, 0), V(0, 0, 2), V(3, 4, 10), t), 5) && close_to(t, 5));      // t in lengths of the direction
	// Behind the origin the origin itself is the nearest point.
	CHECK(close_to(RayPointDistance(V(0, 0, 0), V(0, 0, 1), V(3, 4, -10), t), sqrtf(125)) && t == 0);
	CHECK(close_to(RayPointDistance(V(1, 1, 1), V(0, 0, 0), V(1, 4, 5), t), 5) && t == 0);               // no direction: the distance to the origin

	// The ground plane y = 2 from above, at 45 degrees; the normal may point either way and have any length.
	const SVec down = Normalize(V(1, -1, 0));
	CHECK(RayPlane(V(0, 5, 0), down, V(100, 2, -50), V(0, 1, 0), t) && close_to(t, 3 * sqrtf(2.f)));
	CHECK(RayPlane(V(0, 5, 0), down, V(100, 2, -50), V(0, -3, 0), t) && close_to(t, 3 * sqrtf(2.f)));
	CHECK(RayPlane(V(0, 5, 0), V(2, -2, 0), V(0, 2, 0), V(0, 1, 0), t) && close_to(t, 1.5f));
	t = -77;
	CHECK(!RayPlane(V(0, 5, 0), V(1, 0, 0), V(0, 2, 0), V(0, 1, 0), t));          // parallel
	CHECK(!RayPlane(V(0, 5, 0), V(1, 1, 0), V(0, 2, 0), V(0, 1, 0), t));          // the plane is behind the ray
	CHECK(!RayPlane(V(0, 5, 0), V(0, 0, 0), V(0, 2, 0), V(0, 1, 0), t));
	CHECK(t == -77);
}

// ---------------------------------------------------------------------------------------------
// Snapping and angles
// ---------------------------------------------------------------------------------------------
static void snap_value()
{
	CHECK(close_to(SnapValue(0.26f, 0.25f), 0.25f) && close_to(SnapValue(0.38f, 0.25f), 0.5f) && close_to(SnapValue(-0.26f, 0.25f), -0.25f));
	CHECK(close_to(SnapValue(37.4f, 15), 30) && close_to(SnapValue(37.6f, 15), 45) && close_to(SnapValue(-52, 15), -45) && close_to(SnapValue(-53, 15), -60));
	CHECK(close_to(SnapValue(7.5f, 5), 10) && close_to(SnapValue(-7.5f, 5), -5));          // halves go up
	CHECK(close_to(SnapValue(12.34f, 0.1f), 12.3f) && SnapValue(3, 1) == 3);
	CHECK(SnapValue(12.34f, 0) == 12.34f && SnapValue(12.34f, -1) == 12.34f);            // no step, no snapping
}

static void wrap_degrees()
{
	CHECK(WrapDegrees(0) == 0 && WrapDegrees(90) == 90 && WrapDegrees(-90) == -90 && WrapDegrees(179.5f) == 179.5f && WrapDegrees(-179.5f) == -179.5f);
	CHECK(WrapDegrees(180) == 180 && WrapDegrees(-180) == 180);                          // the range is (-180, 180]
	CHECK(WrapDegrees(190) == -170 && WrapDegrees(-190) == 170 && WrapDegrees(270) == -90 && WrapDegrees(-270) == 90);
	CHECK(WrapDegrees(360) == 0 && WrapDegrees(-360) == 0 && WrapDegrees(540) == 180 && WrapDegrees(-540) == 180 && WrapDegrees(720) == 0);
	CHECK(close_to(WrapDegrees(3645), 45) && close_to(WrapDegrees(-3645), -45) && close_to(WrapDegrees(366.5f), 6.5f));
}

static void fov_convention()
{
	// The engine's camera fov is the vertical angle times width over height (CCameraManager builds
	// the projection from fFov * fAspect with fAspect = height / width).
	CHECK(close_to(VerticalFovDeg(90, 16.f / 9), 50.625f));
	CHECK(close_to(VerticalFovDeg(90, 4.f / 3), 67.5f));
	CHECK(close_to(VerticalFovDeg(90, 1), 90));
	// The camera starts with the game's default.
	CEditorCamera cam;
	CHECK(cam.Pose().fov_deg == 90);
}

static void yaw_direction_roundtrip()
{
	// The script's convention: yaw(0) looks along +z, yaw(90) along +x; positive yaw turns to the right.
	float dx, dz;
	DirectionFromYaw(0, dx, dz);    CHECK(close_to(dx, 0, 1e-6f) && close_to(dz, 1, 1e-6f));
	DirectionFromYaw(90, dx, dz);   CHECK(close_to(dx, 1, 1e-6f) && close_to(dz, 0, 1e-6f));
	DirectionFromYaw(-90, dx, dz);  CHECK(close_to(dx, -1, 1e-6f) && close_to(dz, 0, 1e-6f));
	DirectionFromYaw(180, dx, dz);  CHECK(close_to(dx, 0, 1e-6f) && close_to(dz, -1, 1e-6f));
	// yaw(-44): what the engine's first-person camera makes of a yaw of -44 degrees and no pitch
	// (CCameraFirstEye::Update, worked through by hand): (-0.6947, 0, 0.7193).
	DirectionFromYaw(-44, dx, dz);  CHECK(close_to(dx, -0.694658f, 1e-5f) && close_to(dz, 0.719340f, 1e-5f));

	const float yaws[] = { 0, 90, -44, 180, -90, 135, -135, 0.1f, 179.9f, -179.9f, 33.3f };
	for (int i = 0; i < (int)(sizeof(yaws) / sizeof(yaws[0])); ++i)
	{
		DirectionFromYaw(yaws[i], dx, dz);
		CHECK(close_to(dx * dx + dz * dz, 1, 1e-5f));
		CHECK(close_to(YawFromDirection(dx, dz), yaws[i], 1e-3f));
		CHECK(close_to(YawFromDirection(dx * 7, dz * 7), yaws[i], 1e-3f));                // any length
	}
	// Angles outside the range come back inside it; straight back is 180, never -180.
	DirectionFromYaw(450, dx, dz);  CHECK(close_to(YawFromDirection(dx, dz), 90, 1e-3f));
	DirectionFromYaw(-180, dx, dz); CHECK(close_to(YawFromDirection(dx, dz), 180, 1e-3f));
	CHECK(YawFromDirection(0, 1) == 0 && YawFromDirection(1, 0) == 90 && YawFromDirection(-1, 0) == -90 && YawFromDirection(0, -1) == 180);
	CHECK(YawFromDirection(-0.f, -1) == 180 && close_to(YawFromDirection(3, 3), 45) && close_to(YawFromDirection(-2, -2), -135));
	CHECK(YawFromDirection(0, 0) == 0);                                                // no direction: no yaw, and no NaN
}

// ---------------------------------------------------------------------------------------------
// Cameras
// ---------------------------------------------------------------------------------------------
static SCameraInput NoInput(float dt)
{
	SCameraInput in;
	in.forward = in.right = in.up = 0; in.fast = false; in.look_dx = in.look_dy = 0; in.wheel = 0; in.dt = dt;
	return in;
}

static bool SamePose(const SCameraPose& a, const SCameraPose& b)
{
	return close_to(a.position, b.position) && close_to(a.yaw, b.yaw, 1e-5f) && close_to(a.pitch, b.pitch, 1e-5f) && close_to(a.fov_deg, b.fov_deg);
}

static const SVec kNowhere = { 0, 0, 0 };

static void camera_vectors_match_the_engine_camera()
{
	// The pose's angles are the ones of the engine's camera (CCameraBase::yaw and pitch, radians).
	// For yaw 30 and pitch 20 degrees CCameraFirstEye::Update gives the direction (0.4698, -0.3420,
	// 0.8138) and the normal (0.1710, 0.9397, 0.2962); the right vector is normal cross direction.
	CEditorCamera cam;
	SVec dir, up, right;
	const SCameraPose level = { { 1, 2, 3 }, 0, 0, 60 };
	cam.SetPose(level);
	CHECK(SamePose(cam.Pose(), level));
	cam.Vectors(dir, up, right);
	CHECK(close_to(dir, V(0, 0, 1)) && close_to(up, V(0, 1, 0)) && close_to(right, V(1, 0, 0)));      // yaw 0 looks along +z

	const SCameraPose turned = { { 1, 2, 3 }, Rad(90), 0, 60 };
	cam.SetPose(turned);
	cam.Vectors(dir, up, right);
	CHECK(close_to(dir, V(1, 0, 0)) && close_to(up, V(0, 1, 0)) && close_to(right, V(0, 0, -1)));     // positive yaw turns to the right, towards +x

	const SCameraPose down = { { 1, 2, 3 }, 0, Rad(90), 60 };
	cam.SetPose(down);
	cam.Vectors(dir, up, right);
	CHECK(close_to(dir, V(0, -1, 0)) && close_to(up, V(0, 0, 1)) && close_to(right, V(1, 0, 0)));     // positive pitch looks down

	const SCameraPose both = { { 1, 2, 3 }, Rad(30), Rad(20), 60 };
	cam.SetPose(both);
	cam.Vectors(dir, up, right);
	CHECK(close_to(dir, V(0.469846f, -0.342020f, 0.813798f), 1e-5f));
	CHECK(close_to(up, V(0.171010f, 0.939693f, 0.296198f), 1e-5f));
	CHECK(close_to(right, Cross(up, dir), 1e-5f) && close_to(right, V(0.866025f, 0, -0.5f), 1e-5f));
	// The three vectors are what LookTo wants: the view matrix has them as its columns.
	const SMat4 view = LookTo(both.position, dir, up);
	CHECK(close_to(V(view.m[0], view.m[4], view.m[8]), right, 1e-5f) && close_to(V(view.m[1], view.m[5], view.m[9]), up, 1e-5f) && close_to(V(view.m[2], view.m[6], view.m[10]), dir, 1e-5f));
}

static void camera_free_moves_on_real_time()
{
	const SVec actor = V(100, 0, 100);
	const SCameraPose start = { { 0, 10, 0 }, 0, 0, 60 };
	const float look = camera_detail::kLookRadiansPerUnit;
	CEditorCamera cam;
	cam.SetPose(start);
	const float speed = cam.FlySpeed();
	CHECK(speed == 10);

	// Forward for 50 ms of real time: speed times time along the view. Nothing else is read: not
	// the actor, not the focus, and there is no tick in sight.
	SCameraInput in = NoInput(0.05f);
	in.forward = 1;
	cam.Update(eCameraFree, in, actor, 1, 1, V(5, 5, 5));
	CHECK(close_to(cam.Pose().position, V(0, 10, speed * 0.05f)));
	CHECK(cam.Pose().yaw == 0 && cam.Pose().pitch == 0 && cam.Pose().fov_deg == 60);

	// The same time in two frames ends in the same place, and a frame without time does not move.
	CEditorCamera halves;
	halves.SetPose(start);
	in.dt = 0.025f;
	halves.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	halves.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(halves.Pose().position, cam.Pose().position, 1e-5f));
	in.dt = 0;
	halves.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	in.dt = -1;
	halves.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(halves.Pose().position, cam.Pose().position, 1e-5f));
	// Time alone does not move it either.
	halves.Update(eCameraFree, NoInput(0.05f), actor, 0, 0, kNowhere);
	CHECK(close_to(halves.Pose().position, cam.Pose().position, 1e-5f));

	// Back, right, up: along the view backwards, along the camera's right, along the world's up.
	cam.SetPose(start);
	in = NoInput(0.05f); in.forward = -1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, V(0, 10, -0.5f)));
	in = NoInput(0.05f); in.right = 1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, V(0.5f, 10, -0.5f)));
	in = NoInput(0.05f); in.up = 1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, V(0.5f, 10.5f, -0.5f)));
	// Two keys at once are not faster than one.
	cam.SetPose(start);
	in = NoInput(0.05f); in.forward = 1; in.right = 1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(Length(Sub(cam.Pose().position, start.position)), 0.5f));
	CHECK(close_to(cam.Pose().position.x, cam.Pose().position.z) && cam.Pose().position.x > 0);
	// Fly fast is four times the speed.
	cam.SetPose(start);
	in = NoInput(0.05f); in.forward = 1; in.fast = true;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, V(0, 10, 2)));
	// A frame that took seconds (a loading hitch) moves as a quarter of a second does.
	cam.SetPose(start);
	in = NoInput(5); in.forward = 1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, V(0, 10, 2.5f)));

	// The look deltas turn it, whatever the frame time: to the right and down for positive deltas.
	cam.SetPose(start);
	in = NoInput(0); in.look_dx = 200; in.look_dy = 80;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().yaw, 200 * look, 1e-5f) && close_to(cam.Pose().pitch, 80 * look, 1e-5f));
	CHECK(close_to(cam.Pose().position, start.position));
	in = NoInput(0.05f);
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);              // no look input: it keeps looking where it looked
	CHECK(close_to(cam.Pose().yaw, 200 * look, 1e-5f) && close_to(cam.Pose().pitch, 80 * look, 1e-5f));
	// Forward follows the view: after a quarter turn to the right it is +x, and looking down it descends.
	const SCameraPose east = { { 0, 10, 0 }, Rad(90), 0, 60 };
	cam.SetPose(east);
	in = NoInput(0.05f); in.forward = 1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, V(0.5f, 10, 0)));
	const SCameraPose diving = { { 0, 10, 0 }, 0, Rad(30), 60 };
	cam.SetPose(diving);
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, V(0, 10 - 0.25f, 0.5f * cosf(Rad(30)))));
	// The pitch stops short of straight up and straight down; the yaw goes round and stays in (-pi, pi].
	cam.SetPose(start);
	in = NoInput(0); in.look_dy = 1e6f;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(cam.Pose().pitch > Rad(85) && cam.Pose().pitch < Rad(89.9f));
	in.look_dy = -2e6f;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(cam.Pose().pitch < -Rad(85) && cam.Pose().pitch > -Rad(89.9f));
	cam.SetPose(start);
	in = NoInput(0); in.look_dx = Rad(350) / look;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().yaw, -Rad(10), 1e-4f));

	// Coming from another mode the flight starts where the camera is.
	cam.Reset(actor, 0.5f);
	cam.Update(eCameraFollow, NoInput(0.05f), actor, 0.5f, 0, kNowhere);
	const SCameraPose from_follow = cam.Pose();
	cam.Update(eCameraFree, NoInput(0.05f), V(-300, 0, 7), 2, 0, kNowhere);
	CHECK(SamePose(cam.Pose(), from_follow));
}

static void camera_follow_orbits_actor()
{
	SVec actor = V(10, 0, 20);
	const float actor_yaw = 0.5f;
	const float look = camera_detail::kLookRadiansPerUnit;
	const SVec ahead = V(sinf(actor_yaw), 0, cosf(actor_yaw));          // where the actor looks
	CEditorCamera cam;
	cam.Reset(actor, actor_yaw);

	// The default: 6 m behind the actor and 3 m above, looking at it.
	const SVec behind = Add(Sub(actor, Scale(ahead, 6)), V(0, 3, 0));
	CHECK(close_to(cam.Pose().position, behind));                      // Reset alone puts it there
	cam.Update(eCameraFollow, NoInput(0.016f), actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, behind));
	CHECK(close_to(cam.Pose().yaw, actor_yaw, 1e-5f) && close_to(cam.Pose().pitch, atanf(0.5f), 1e-5f));
	SVec dir, up, right;
	cam.Vectors(dir, up, right);
	CHECK(close_to(dir, Normalize(Sub(actor, cam.Pose().position))));
	const float distance = sqrtf(45.f);

	// The actor moves: the camera goes with it. The actor turns: the camera does not swing round.
	actor = V(-4, 2, 31);
	cam.Update(eCameraFollow, NoInput(0.016f), actor, actor_yaw + 2, 1, kNowhere);
	CHECK(close_to(cam.Pose().position, Add(Sub(actor, Scale(ahead, 6)), V(0, 3, 0))));
	CHECK(close_to(cam.Pose().yaw, actor_yaw, 1e-5f));

	// The look deltas turn it round the actor: the distance stays and it keeps looking at the actor.
	SCameraInput in = NoInput(0.016f);
	in.look_dx = 240; in.look_dy = -100;
	cam.Update(eCameraFollow, in, actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(cam.Pose().yaw, actor_yaw + 240 * look, 1e-5f) && close_to(cam.Pose().pitch, atanf(0.5f) - 100 * look, 1e-5f));
	CHECK(close_to(Length(Sub(actor, cam.Pose().position)), distance));
	cam.Vectors(dir, up, right);
	CHECK(close_to(dir, Normalize(Sub(actor, cam.Pose().position))));
	in = NoInput(0.016f); in.look_dy = 1e6f;
	cam.Update(eCameraFollow, in, actor, actor_yaw, 0, kNowhere);
	CHECK(cam.Pose().pitch > Rad(85) && cam.Pose().pitch < Rad(89.9f));                 // from above at most, never over the top
	CHECK(cam.Pose().position.y > actor.y + distance * 0.99f);
	in = NoInput(0.016f); in.look_dy = -1e6f;
	cam.Update(eCameraFollow, in, actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(cam.Pose().pitch, -Rad(10), 1e-5f));                                  // from below at most 10 degrees
	CHECK(cam.Pose().position.y < actor.y && cam.Pose().position.y > actor.y - distance * 0.18f);

	// The wheel changes the distance by a factor of 1.25 a notch, towards the actor when turned up, between 2 and 30 m.
	in = NoInput(0.016f); in.wheel = 1;
	cam.Update(eCameraFollow, in, actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(Length(Sub(actor, cam.Pose().position)), distance / 1.25f));
	in.wheel = -2;
	cam.Update(eCameraFollow, in, actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(Length(Sub(actor, cam.Pose().position)), distance * 1.25f));
	in.wheel = 100;
	cam.Update(eCameraFollow, in, actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(Length(Sub(actor, cam.Pose().position)), 2));
	in.wheel = -100;
	cam.Update(eCameraFollow, in, actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(Length(Sub(actor, cam.Pose().position)), 30, 1e-3f));
	// The fly keys do not move a camera that follows.
	const SVec held = cam.Pose().position;
	in = NoInput(0.05f); in.forward = 1; in.right = 1; in.up = 1; in.fast = true;
	cam.Update(eCameraFollow, in, actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, held));

	// Reset brings the default back, behind the actor as it stands now.
	cam.Reset(actor, -1);
	cam.Update(eCameraFollow, NoInput(0.016f), actor, -1, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, Add(Sub(actor, Scale(V(sinf(-1.f), 0, cosf(-1.f)), 6)), V(0, 3, 0))));
}

static void camera_top_looks_down()
{
	const SVec actor = V(100, 0, 100), focus = V(5, 1, -7);
	CEditorCamera cam;
	cam.Reset(actor, 0.8f);
	cam.Update(eCameraTop, NoInput(0.016f), actor, 0.8f, 0.2f, focus);
	// 25 m above the focus, straight down, with +z at the top of the picture and +x to the right.
	CHECK(close_to(cam.Pose().position, V(5, 26, -7)));
	SVec dir, up, right;
	cam.Vectors(dir, up, right);
	CHECK(close_to(dir, V(0, -1, 0)) && close_to(up, V(0, 0, 1)) && close_to(right, V(1, 0, 0)));
	const SMat4 view_proj = Mul(LookTo(cam.Pose().position, dir, up), Perspective(VerticalFovDeg(cam.Pose().fov_deg, 16.f / 9), 16.f / 9, 0.1f, 500));
	float x, y, depth;
	CHECK(Project(view_proj, focus, 1920, 1080, x, y, depth) && close_to(x, 960, 0.01f) && close_to(y, 540, 0.01f));
	CHECK(Project(view_proj, Add(focus, V(3, 0, 0)), 1920, 1080, x, y, depth) && x > 970 && close_to(y, 540, 0.01f));
	CHECK(Project(view_proj, Add(focus, V(0, 0, 3)), 1920, 1080, x, y, depth) && close_to(x, 960, 0.01f) && y < 530);

	// The focus moves, the camera stays above it. Looking around and flying do nothing here.
	SCameraInput in = NoInput(0.05f);
	in.look_dx = 300; in.look_dy = 200; in.forward = 1; in.right = 1; in.up = 1;
	cam.Update(eCameraTop, in, actor, 0, 0, V(-20, 4, 60));
	CHECK(close_to(cam.Pose().position, V(-20, 29, 60)));
	cam.Vectors(dir, up, right);
	CHECK(close_to(dir, V(0, -1, 0)) && close_to(up, V(0, 0, 1)));

	// The wheel changes the height by a factor of 1.25 a notch, down when turned up, within limits.
	in = NoInput(0.016f); in.wheel = 1;
	cam.Update(eCameraTop, in, actor, 0, 0, focus);
	CHECK(close_to(cam.Pose().position, V(5, 1 + 20, -7)));
	in.wheel = -2;
	cam.Update(eCameraTop, in, actor, 0, 0, focus);
	CHECK(close_to(cam.Pose().position, V(5, 1 + 31.25f, -7)));
	in.wheel = 100;
	cam.Update(eCameraTop, in, actor, 0, 0, focus);
	CHECK(close_to(cam.Pose().position.y, 1 + camera_detail::kTopMin));
	in.wheel = -100;
	cam.Update(eCameraTop, in, actor, 0, 0, focus);
	CHECK(close_to(cam.Pose().position.y, 1 + camera_detail::kTopMax, 1e-3f));
	// Reset puts it back at 25 m.
	cam.Reset(actor, 0);
	cam.Update(eCameraTop, NoInput(0.016f), actor, 0, 0, focus);
	CHECK(close_to(cam.Pose().position, V(5, 26, -7)));
}

static void camera_first_person_is_the_eye_pose()
{
	const SVec eye = V(12.5f, 1.62f, -40);
	CEditorCamera cam;
	cam.Reset(eye, 0.3f);
	const float fov = cam.Pose().fov_deg;
	SCameraInput in = NoInput(0.05f);
	in.forward = 1; in.look_dx = 50; in.look_dy = 50; in.wheel = 3;
	cam.Update(eCameraFirstPerson, in, eye, 7.5f, -0.25f, V(1, 2, 3));
	// Unchanged: the same numbers, not even wrapped.
	CHECK(cam.Pose().position.x == eye.x && cam.Pose().position.y == eye.y && cam.Pose().position.z == eye.z);
	CHECK(cam.Pose().yaw == 7.5f && cam.Pose().pitch == -0.25f && cam.Pose().fov_deg == fov);
	// A glide does not delay the actor's own view.
	const SCameraPose far_away = { { 500, 50, 500 }, 1, 1, 90 };
	cam.GlideFrom(far_away, 2);
	cam.Update(eCameraFirstPerson, NoInput(0.05f), eye, 0.3f, 0.1f, kNowhere);
	CHECK(cam.Pose().position.x == eye.x && cam.Pose().yaw == 0.3f && cam.Pose().pitch == 0.1f && cam.Pose().fov_deg == fov);
	// Back in follow mode the camera is behind the actor again, at once.
	cam.Update(eCameraFollow, NoInput(0.05f), eye, 0.3f, 0.1f, kNowhere);
	CHECK(close_to(cam.Pose().position, Add(Sub(eye, Scale(V(sinf(0.3f), 0, cosf(0.3f)), 6)), V(0, 3, 0))));
}

// Where a sphere sits in the camera's picture of aspect by 1 (1080 pixels high): its centre as
// pixels from the middle of the picture, and the larger of the part of the picture's height between
// its highest and lowest point and the part of its width between its leftmost and rightmost point.
static void SphereOnScreen(const CEditorCamera& cam, float aspect, const SVec& center, float radius, float& out_x, float& out_y, float& out_part)
{
	const float h = 1080, w = h * aspect;
	SVec dir, up, right;
	cam.Vectors(dir, up, right);
	const SMat4 view_proj = Mul(LookTo(cam.Pose().position, dir, up), Perspective(VerticalFovDeg(cam.Pose().fov_deg, aspect), aspect, 0.1f, 2000));
	float x = 0, y = 0, top = 0, bottom = 0, left = 0, rightmost = 0, depth = 0;
	out_x = out_y = out_part = -1;
	if (!Project(view_proj, center, w, h, x, y, depth)) return;
	if (!Project(view_proj, Add(center, Scale(up, radius)), w, h, out_x, top, depth)) return;
	if (!Project(view_proj, Sub(center, Scale(up, radius)), w, h, out_x, bottom, depth)) return;
	if (!Project(view_proj, Sub(center, Scale(right, radius)), w, h, left, out_y, depth)) return;
	if (!Project(view_proj, Add(center, Scale(right, radius)), w, h, rightmost, out_y, depth)) return;
	out_x = x - w / 2;
	out_y = y - h / 2;
	const float tall = (bottom - top) / h, wide = (rightmost - left) / w;
	out_part = tall > wide ? tall : wide;
}

static void focus_frames_selection_at(float aspect)
{
	const SVec actor = V(0, 0, 0);
	const SVec center = V(30, 1, 40);
	const float radius = 2;
	const SCameraPose start = { { 0, 2, 0 }, 0.3f, 0.2f, 50 };
	float x, y, part;

	// Free: the camera flies to where the sphere fills the view, looking the way it looked.
	CEditorCamera cam;
	cam.SetAspect(aspect);
	cam.SetPose(start);
	cam.Update(eCameraFree, NoInput(0.016f), actor, 0, 0, kNowhere);
	cam.Focus(center, radius);
	CHECK(close_to(cam.Pose().position, start.position));             // nothing moves before time passes
	// Eased over a quarter of a second of Update time: on the way after 0.1 s, there after 0.26 s.
	cam.Update(eCameraFree, NoInput(0.1f), actor, 0, 0, kNowhere);
	const SVec on_the_way = cam.Pose().position;
	cam.Update(eCameraFree, NoInput(0.1f), actor, 0, 0, kNowhere);
	cam.Update(eCameraFree, NoInput(0.06f), actor, 0, 0, kNowhere);
	const SVec there = cam.Pose().position;
	CHECK(Length(Sub(on_the_way, start.position)) > 1 && Length(Sub(there, on_the_way)) > 1);
	cam.Update(eCameraFree, NoInput(0.1f), actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, there, 1e-5f));               // and there it stays
	CHECK(close_to(cam.Pose().yaw, 0.3f, 1e-5f) && close_to(cam.Pose().pitch, 0.2f, 1e-5f) && cam.Pose().fov_deg == 50);
	// The sphere is in the middle and takes most of the height without touching the edges.
	SphereOnScreen(cam, aspect, center, radius, x, y, part);
	CHECK(close_to(x, 0, 0.5f) && close_to(y, 0, 0.5f));
	CHECK(part > 0.5f && part < 0.95f);
	// A point is framed from a few metres away, not from inside it.
	cam.Focus(center, 0);
	for (int i = 0; i < 3; ++i) cam.Update(eCameraFree, NoInput(0.1f), actor, 0, 0, kNowhere);
	CHECK(Length(Sub(center, cam.Pose().position)) >= 1.99f && Length(Sub(center, cam.Pose().position)) < 10);
	SphereOnScreen(cam, aspect, center, 0.1f, x, y, part);
	CHECK(close_to(x, 0, 0.5f) && close_to(y, 0, 0.5f));

	// Looking round during the ease ends it where it is, as flying does.
	cam.SetPose(start);
	cam.Focus(center, radius);
	cam.Update(eCameraFree, NoInput(0.1f), actor, 0, 0, kNowhere);
	SCameraInput turn = NoInput(0.05f);
	turn.look_dx = 10;
	cam.Update(eCameraFree, turn, actor, 0, 0, kNowhere);
	const SVec stopped = cam.Pose().position;
	cam.Update(eCameraFree, NoInput(0.1f), actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, stopped, 1e-5f) && Length(Sub(stopped, start.position)) > 1);

	// Follow: the camera stays on the actor, and the distance frames a sphere of that radius around it.
	CEditorCamera follow;
	follow.SetAspect(aspect);
	follow.Reset(actor, 0);
	follow.Update(eCameraFollow, NoInput(0.016f), actor, 0, 0, kNowhere);
	follow.Focus(V(1, 1, 1), 3);
	for (int i = 0; i < 3; ++i) follow.Update(eCameraFollow, NoInput(0.1f), actor, 0, 0, kNowhere);
	SphereOnScreen(follow, aspect, actor, 3, x, y, part);
	CHECK(close_to(x, 0, 0.5f) && close_to(y, 0, 0.5f) && part > 0.5f && part < 0.95f);
	follow.Focus(actor, 1000);
	for (int i = 0; i < 3; ++i) follow.Update(eCameraFollow, NoInput(0.1f), actor, 0, 0, kNowhere);
	CHECK(close_to(Length(Sub(follow.Pose().position, actor)), 30, 1e-3f));          // within the orbit's limits
	follow.Focus(actor, 0.01f);
	for (int i = 0; i < 3; ++i) follow.Update(eCameraFollow, NoInput(0.1f), actor, 0, 0, kNowhere);
	CHECK(close_to(Length(Sub(follow.Pose().position, actor)), 2, 1e-3f));

	// Top: the height frames the sphere around the focus point.
	CEditorCamera top;
	top.SetAspect(aspect);
	top.Reset(actor, 0);
	top.Update(eCameraTop, NoInput(0.016f), actor, 0, 0, center);
	top.Focus(center, 10);
	top.Update(eCameraTop, NoInput(0.1f), actor, 0, 0, center);
	CHECK(top.Pose().position.y > center.y + 25.5f || top.Pose().position.y < center.y + 24.5f);      // on its way from 25 m
	for (int i = 0; i < 3; ++i) top.Update(eCameraTop, NoInput(0.1f), actor, 0, 0, center);
	SphereOnScreen(top, aspect, center, 10, x, y, part);
	CHECK(close_to(x, 0, 0.5f) && close_to(y, 0, 0.5f) && part > 0.5f && part < 0.95f);

	// First person has nothing to frame: the view stays the actor's.
	CEditorCamera eyes;
	eyes.SetAspect(aspect);
	eyes.Update(eCameraFirstPerson, NoInput(0.016f), V(1, 2, 3), 0.5f, 0.1f, kNowhere);
	eyes.Focus(center, radius);
	eyes.Update(eCameraFirstPerson, NoInput(0.1f), V(1, 2, 3), 0.5f, 0.1f, kNowhere);
	CHECK(eyes.Pose().position.x == 1 && eyes.Pose().position.y == 2 && eyes.Pose().position.z == 3 && eyes.Pose().yaw == 0.5f);
}

static void focus_frames_selection()
{
	// The framing uses the true angles of the view: wide, old square-ish, and taller than wide.
	focus_frames_selection_at(16.f / 9);
	focus_frames_selection_at(4.f / 3);
	focus_frames_selection_at(3.f / 4);
}

static void glide_reaches_target()
{
	// The opening of a session (spec X1): from the actor's eyes out to the follow pose in 1.2 s.
	SVec actor = V(10, 1.6f, 20);
	const float actor_yaw = 0.5f;
	CEditorCamera settled;
	settled.Reset(actor, actor_yaw);
	settled.Update(eCameraFollow, NoInput(0.1f), actor, actor_yaw, 0, kNowhere);
	const SCameraPose target = settled.Pose();

	CEditorCamera cam;
	cam.Reset(actor, actor_yaw);
	const SCameraPose eyes = { actor, actor_yaw, -0.1f, 67 };
	cam.GlideFrom(eyes, 1.2f);
	CHECK(SamePose(cam.Pose(), eyes));                                 // it starts in the eyes
	float left = Length(Sub(eyes.position, target.position));
	for (int i = 1; i <= 3; ++i)
	{
		cam.Update(eCameraFollow, NoInput(0.3f), actor, actor_yaw, 0, kNowhere);
		const float now = Length(Sub(cam.Pose().position, target.position));
		CHECK(now < left - 0.1f && now > 0.1f);                        // nearer with every frame, and not there before the time
		left = now;
		if (i == 2)                                                    // half the time: half the way, in every part of the pose
		{
			CHECK(close_to(cam.Pose().position, Lerp(eyes.position, target.position, 0.5f)));
			CHECK(close_to(cam.Pose().pitch, (eyes.pitch + target.pitch) / 2, 1e-5f) && close_to(cam.Pose().fov_deg, (67 + target.fov_deg) / 2));
		}
	}
	cam.Update(eCameraFollow, NoInput(0.3f), actor, actor_yaw, 0, kNowhere);
	cam.Update(eCameraFollow, NoInput(0.3f), actor, actor_yaw, 0, kNowhere);
	CHECK(SamePose(cam.Pose(), target));                               // there, exactly, and no further
	// It starts and ends gently: the first and the last tenth of the time cover far less than a tenth of the way.
	cam.GlideFrom(eyes, 1);
	cam.Update(eCameraFollow, NoInput(0.1f), actor, actor_yaw, 0, kNowhere);
	const float whole = Length(Sub(eyes.position, target.position));
	CHECK(Length(Sub(cam.Pose().position, eyes.position)) < 0.05f * whole);
	for (int i = 0; i < 8; ++i) cam.Update(eCameraFollow, NoInput(0.1f), actor, actor_yaw, 0, kNowhere);
	CHECK(Length(Sub(cam.Pose().position, target.position)) < 0.05f * whole && Length(Sub(cam.Pose().position, target.position)) > 0);

	// The target may move while the camera glides: it ends where the mode puts it then.
	cam.Reset(actor, actor_yaw);
	cam.GlideFrom(eyes, 0.5f);
	cam.Update(eCameraFollow, NoInput(0.25f), actor, actor_yaw, 0, kNowhere);
	actor = V(14, 1.6f, 26);
	cam.Update(eCameraFollow, NoInput(0.3f), actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, Add(target.position, V(4, 0, 6))));

	// The yaw takes the short way round: from 3 to -3 radians through pi, not through 0.
	cam.Reset(actor, -3);
	const SCameraPose other_side = { actor, 3, 0, 67 };
	cam.GlideFrom(other_side, 1);
	cam.Update(eCameraFollow, NoInput(0.5f), actor, -3, 0, kNowhere);
	CHECK(fabsf(cam.Pose().yaw) > 3.1f);
	cam.Update(eCameraFollow, NoInput(0.6f), actor, -3, 0, kNowhere);
	CHECK(close_to(cam.Pose().yaw, -3, 1e-5f));

	// No time, no glide: the pose is the mode's at the next update.
	cam.Reset(actor, actor_yaw);
	cam.GlideFrom(eyes, 0);
	cam.Update(eCameraFollow, NoInput(0.016f), actor, actor_yaw, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, Add(target.position, V(4, 0, 6))) && close_to(cam.Pose().fov_deg, target.fov_deg));
}

static void fly_speed_limits()
{
	const SVec actor = V(0, 0, 0);
	CEditorCamera cam;
	CHECK(cam.FlySpeed() == 10);
	SCameraInput in = NoInput(0.016f);
	// One notch is a factor of 1.25, up is faster.
	in.wheel = 1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.FlySpeed(), 12.5f));
	in.wheel = -1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.FlySpeed(), 10));
	in.wheel = 3;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.FlySpeed(), 10 * 1.25f * 1.25f * 1.25f));
	// 2 to 200 m/s.
	in.wheel = 100;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(cam.FlySpeed() == 200);
	in.wheel = 1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(cam.FlySpeed() == 200);
	in.wheel = -1000;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(cam.FlySpeed() == 2);
	in.wheel = -1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(cam.FlySpeed() == 2);

	// The speed is what the camera flies at; fly fast multiplies it by four without changing it.
	const SCameraPose start = { { 0, 0, 0 }, 0, 0, 60 };
	cam.SetPose(start);
	in = NoInput(0.1f); in.forward = 1;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, V(0, 0, 0.2f)));
	in.fast = true;
	cam.Update(eCameraFree, in, actor, 0, 0, kNowhere);
	CHECK(close_to(cam.Pose().position, V(0, 0, 1)) && cam.FlySpeed() == 2);
	// In the other modes the wheel belongs to the distance and the height: the speed is left alone, also by Reset.
	in = NoInput(0.016f); in.wheel = 5;
	cam.Update(eCameraFollow, in, actor, 0, 0, kNowhere);
	cam.Update(eCameraTop, in, actor, 0, 0, kNowhere);
	cam.Update(eCameraFirstPerson, in, actor, 0, 0, kNowhere);
	cam.Reset(actor, 0);
	CHECK(cam.FlySpeed() == 2);
}

// ---------------------------------------------------------------------------------------------
// Timeline
// ---------------------------------------------------------------------------------------------
static void tick_x_roundtrip()
{
	const STimelineMap m = { 100, 1100, 50, 500 };                     // two pixels per tick
	CHECK(close_to(TickToX(m, 50), 100) && close_to(TickToX(m, 550), 1100) && close_to(TickToX(m, 300), 600) && close_to(TickToX(m, 300.5f), 601));
	CHECK(close_to(XToTick(m, 100), 50) && close_to(XToTick(m, 1100), 550) && close_to(XToTick(m, 600), 300));
	CHECK(close_to(TickToX(m, 0), 0) && close_to(XToTick(m, 0), 0) && close_to(TickToX(m, 600), 1200));      // the line goes on outside the panel
	for (float tick = -20; tick < 700; tick += 37.5f) CHECK(close_to(XToTick(m, TickToX(m, tick)), tick, 1e-3f));
	for (float x = 0; x < 1300; x += 77) CHECK(close_to(TickToX(m, XToTick(m, x)), x, 1e-3f));
	// A map with nothing in it gives its left edge and its first tick, not a division by zero.
	const STimelineMap empty = { 100, 100, 50, 0 };
	CHECK(TickToX(empty, 70) == 100 && XToTick(empty, 400) == 50);
}

static void zoom_keeps_anchor()
{
	const float total = 2000, anchor = 750;
	float first = 600, visible = 400;
	const STimelineMap before = { 0, 1000, first, visible };
	const float x = TickToX(before, anchor);                           // where the pointer is
	ZoomAround(first, visible, anchor, 2, total);                      // twice as large: half the ticks
	CHECK(close_to(visible, 200) && close_to(first, 675));
	const STimelineMap closer = { 0, 1000, first, visible };
	CHECK(close_to(TickToX(closer, anchor), x, 1e-3f));
	ZoomAround(first, visible, anchor, 0.25f, total);                  // and out, further than it was
	CHECK(close_to(visible, 800) && close_to(first, 450));
	const STimelineMap wider = { 0, 1000, first, visible };
	CHECK(close_to(TickToX(wider, anchor), x, 1e-3f));
	// An anchor at the left edge keeps the first tick, one at the right edge the last.
	first = 600; visible = 400;
	ZoomAround(first, visible, 600, 4, total);
	CHECK(close_to(first, 600) && close_to(visible, 100));
	first = 600; visible = 400;
	ZoomAround(first, visible, 1000, 4, total);
	CHECK(close_to(first + visible, 1000) && close_to(visible, 100));
}

static void zoom_limits()
{
	// In: never fewer than 20 ticks, still around the anchor.
	float first = 600, visible = 400;
	ZoomAround(first, visible, 750, 1000, 2000);
	CHECK(close_to(visible, 20) && close_to(first, 750 - 0.375f * 20));
	// Out: never more than the whole path and a twentieth of it, which then starts at the left edge.
	ZoomAround(first, visible, 750, 0.0001f, 2000);
	CHECK(close_to(visible, 2100) && first == 0);
	// The view does not leave the path: it stops at tick 0 and where a twentieth of free room is left after the end.
	first = 0; visible = 400;
	ZoomAround(first, visible, 380, 0.5f, 2000);                       // the anchor alone would ask for -380
	CHECK(close_to(visible, 800) && first == 0);
	first = 1700; visible = 400;
	ZoomAround(first, visible, 1720, 0.5f, 2000);                      // the anchor alone would ask for 1680
	CHECK(close_to(visible, 800) && close_to(first, 1300));
	// A path shorter than the minimum is shown with 20 ticks from its start; so is no path at all.
	first = 0; visible = 20;
	ZoomAround(first, visible, 5, 0.5f, 10);
	CHECK(close_to(visible, 20) && first == 0);
	ZoomAround(first, visible, 5, 4, 10);
	CHECK(close_to(visible, 20) && first == 0);
	first = 3; visible = 50;
	ZoomAround(first, visible, 10, 0.5f, 0);
	CHECK(close_to(visible, 20) && first == 0);
	// A factor that is no factor changes nothing.
	first = 600; visible = 400;
	ZoomAround(first, visible, 750, 0, 2000);
	ZoomAround(first, visible, 750, -2, 2000);
	CHECK(first == 600 && visible == 400);
}

static void pan_stays_on_the_path()
{
	float first = 100;
	Pan(first, 400, 50, 2000);
	CHECK(first == 150);
	Pan(first, 400, -500, 2000);
	CHECK(first == 0);
	Pan(first, 400, 5000, 2000);
	CHECK(close_to(first, 1700));                                      // the path and a twentieth, less the 400 in view
	first = 300;
	Pan(first, 3000, 10, 2000);                                        // a view wider than the path stays at its start
	CHECK(first == 0);
}

static void ruler_steps()
{
	// The smallest step whose labels are at least 80 pixels apart, on a ruler of 1000 pixels.
	CHECK(RulerStepSeconds(0.12f, 1000) == 0.01f);                     // 83 px per 0.01 s
	CHECK(RulerStepSeconds(0.13f, 1000) == 0.05f);                     // 77 px: too close, the next step
	CHECK(RulerStepSeconds(0.6f, 1000) == 0.05f);
	CHECK(RulerStepSeconds(0.7f, 1000) == 0.1f);
	CHECK(RulerStepSeconds(1, 1000) == 0.1f);
	CHECK(RulerStepSeconds(1.3f, 1000) == 0.5f);
	CHECK(RulerStepSeconds(5, 1000) == 0.5f);
	CHECK(RulerStepSeconds(7, 1000) == 1);
	CHECK(RulerStepSeconds(12, 1000) == 1);
	CHECK(RulerStepSeconds(13, 1000) == 5);
	CHECK(RulerStepSeconds(60, 1000) == 5);
	CHECK(RulerStepSeconds(65, 1000) == 10);
	CHECK(RulerStepSeconds(120, 1000) == 10);
	CHECK(RulerStepSeconds(130, 1000) == 30);
	CHECK(RulerStepSeconds(370, 1000) == 30);
	CHECK(RulerStepSeconds(380, 1000) == 60);
	CHECK(RulerStepSeconds(700, 1000) == 60);
	// The width of the ruler counts as much as the time on it.
	CHECK(RulerStepSeconds(1, 2000) == 0.05f && RulerStepSeconds(1, 500) == 0.5f && RulerStepSeconds(60, 1720) == 5 && RulerStepSeconds(60, 1100) == 5 && RulerStepSeconds(60, 900) == 10);
	// A view too long for a label every minute goes on with 2, 5, 10, 30 and 60 minutes.
	CHECK(RulerStepSeconds(800, 1000) == 120);
	CHECK(RulerStepSeconds(1800, 1000) == 300);
	CHECK(RulerStepSeconds(4000, 1000) == 600);
	CHECK(RulerStepSeconds(20000, 1000) == 1800);
	CHECK(RulerStepSeconds(40000, 1000) == 3600);
	CHECK(RulerStepSeconds(1e6f, 1000) == 3600);                       // the last step there is
	// Nothing to label, or nowhere to put a label.
	CHECK(RulerStepSeconds(0, 1000) == 0.01f && RulerStepSeconds(-1, 1000) == 0.01f);
	CHECK(RulerStepSeconds(10, 0) == 3600);
}

// ---------------------------------------------------------------------------------------------
// Key table
// ---------------------------------------------------------------------------------------------
// The key names of the engine's bind command: a copy of the name column of keyboards[] in
// xr_3da/xrGame/xr_level_controller.cpp, in its order.
static const char* const kEngineKeyNames[] = {
	"kESCAPE", "k1", "k2", "k3", "k4", "k5", "k6", "k7", "k8", "k9", "k0", "kMINUS", "kEQUALS", "kBACK", "kTAB", "kQ", "kW", "kE", "kR", "kT", "kY",
	"kU", "kI", "kO", "kP", "kLBRACKET", "kRBRACKET", "kRETURN", "kLCONTROL", "kA", "kS", "kD", "kF", "kG", "kH", "kJ", "kK", "kL", "kSEMICOLON",
	"kAPOSTROPHE", "kGRAVE", "kLSHIFT", "kBACKSLASH", "kZ", "kX", "kC", "kV", "kB", "kN", "kM", "kCOMMA", "kPERIOD", "kSLASH", "kRSHIFT", "kMULTIPLY",
	"kLMENU", "kSPACE", "kCAPITAL", "kF1", "kF2", "kF3", "kF4", "kF5", "kF6", "kF7", "kF8", "kF9", "kF10", "kNUMLOCK", "kSCROLL", "kNUMPAD7", "kNUMPAD8",
	"kNUMPAD9", "kSUBTRACT", "kNUMPAD4", "kNUMPAD5", "kNUMPAD6", "kADD", "kNUMPAD1", "kNUMPAD2", "kNUMPAD3", "kNUMPAD0", "kDECIMAL", "kF11", "kF12",
	"kF13", "kF14", "kF15", "kKANA", "kCONVERT", "kNOCONVERT", "kYEN", "kNUMPADEQUALS", "kCIRCUMFLEX", "kAT", "kCOLON", "kUNDERLINE", "kKANJI", "kSTOP",
	"kAX", "kUNLABELED", "kNUMPADENTER", "kRCONTROL", "kNUMPADCOMMA", "kDIVIDE", "kSYSRQ", "kRMENU", "kHOME", "kUP", "kPRIOR", "kLEFT", "kRIGHT", "kEND",
	"kDOWN", "kNEXT", "kINSERT", "kDELETE", "kLWIN", "kRWIN", "kAPPS", "kPAUSE", "mouse1", "mouse2", "mouse3" };
static const int kEngineKeyCount = (int)(sizeof(kEngineKeyNames) / sizeof(kEngineKeyNames[0]));

static bool IsEngineKey(const std::string& name)
{
	for (int i = 0; i < kEngineKeyCount; ++i)
		if (name == kEngineKeyNames[i]) return true;
	return false;
}

// An action table to test with, and the functions under their short names for that table.
enum EEditorAction { eActFlyForward = 0, eActFlyBack, eActFlyLeft, eActFlyRight, eActFlyUp, eActFlyDown, eActFlyFast, eActLook, eActFocus,
	eActCameraFree, eActCameraFollow, eActCameraFirstPerson, eActCameraTop, eActToggleSnap, eActNextSnap, eActToggleOutline, eActToggleInspector, eActToggleStats,
	eActTogglePalette, eActHidePanels, eActPlayPause, eActStepForward, eActStepBack, eActStep10Forward, eActStep10Back, eActNextNode, eActPrevNode, eActToStart, eActToEnd,
	eActLiveRun, eActDelete, eActUndo, eActRedo, eActSave, eActCopy, eActPaste, eActDuplicate,
	eActInsertGate, eActInsertTimer, eActAddJump, eActAddMark, eActToggleMark, eActToggleForward, eActToggleBack, eActToggleLeft, eActToggleRight,
	eActYawFineMinus, eActYawFinePlus, eActYawCoarseMinus, eActYawCoarsePlus, eActTimerMinus, eActTimerPlus, eActStopReturn, eActPlayFromSelection, eActLoopSelection,
	eActVerify, eActSelectAll,
	eActBookmarkLoad1, eActBookmarkLoad2, eActBookmarkLoad3, eActBookmarkLoad4, eActBookmarkSave1, eActBookmarkSave2, eActBookmarkSave3, eActBookmarkSave4,
	eActCount };
static const SActionInfo kActions[eActCount] = {
	{ "fly_forward", "Fly forward", false, true, "kW", "" },
	{ "fly_back", "Fly back", false, true, "kS", "" },
	{ "fly_left", "Fly left", false, true, "kA", "" },
	{ "fly_right", "Fly right", false, true, "kD", "" },
	{ "fly_up", "Fly up", false, true, "kE", "" },
	{ "fly_down", "Fly down", false, true, "kQ", "" },
	{ "fly_fast", "Fly fast", false, true, "kLSHIFT", "" },
	{ "look", "Look", false, true, "mouse2", "", true },
	{ "focus", "Focus selection", false, false, "kF", "" },
	{ "camera_free", "Free camera", false, false, "k1", "" },
	{ "camera_follow", "Follow camera", false, false, "k2", "" },
	{ "camera_first_person", "First person camera", false, false, "k3", "" },
	{ "camera_top", "Top camera", false, false, "k4", "" },
	{ "toggle_snap", "Toggle snapping", false, false, "kG", "" },
	{ "next_snap", "Next snap mode", false, false, "kH", "" },
	{ "toggle_outline", "Toggle outline", false, false, "kO", "" },
	{ "toggle_inspector", "Toggle inspector", false, false, "kI", "" },
	{ "toggle_stats", "Toggle statistics", false, false, "kU", "" },
	{ "toggle_palette", "Toggle palette", false, false, "kP", "" },
	{ "hide_panels", "Hide all panels", false, false, "kTAB", "" },
	{ "play_pause", "Play or pause", false, false, "kSPACE", "" },
	{ "step_forward", "Step forward", false, false, "kRIGHT", "" },
	{ "step_back", "Step back", false, false, "kLEFT", "" },
	{ "step10_forward", "Step 10 forward", false, false, "kUP", "" },
	{ "step10_back", "Step 10 back", false, false, "kDOWN", "" },
	{ "next_node", "Next node", false, false, "kNEXT", "" },
	{ "prev_node", "Previous node", false, false, "kPRIOR", "" },
	{ "to_start", "To start", false, false, "kHOME", "" },
	{ "to_end", "To end", false, false, "kEND", "" },
	{ "live_run", "Live run", false, false, "kF5", "" },
	{ "delete", "Delete", false, false, "kDELETE", "" },
	{ "undo", "Undo", true, false, "kZ", "" },
	{ "redo", "Redo", true, false, "kY", "" },
	{ "save", "Save", true, false, "kS", "" },
	{ "copy", "Copy", true, false, "kC", "" },
	{ "paste", "Paste", true, false, "kV", "" },
	{ "duplicate", "Duplicate", true, false, "kD", "" },
	{ "insert_gate", "Insert gate", false, false, "kT", "" },
	{ "insert_timer", "Insert timer", false, false, "kY", "" },
	{ "add_jump", "Add jump", false, false, "kJ", "" },
	{ "add_mark", "Add mark", false, false, "kK", "" },
	{ "toggle_mark", "Toggle mark", false, false, "kB", "" },
	{ "toggle_forward", "Toggle forward", false, false, "kNUMPAD8", "" },
	{ "toggle_back", "Toggle back", false, false, "kNUMPAD5", "" },
	{ "toggle_left", "Toggle left", false, false, "kNUMPAD4", "" },
	{ "toggle_right", "Toggle right", false, false, "kNUMPAD6", "" },
	{ "yaw_fine_minus", "Yaw fine minus", false, false, "kCOMMA", "" },
	{ "yaw_fine_plus", "Yaw fine plus", false, false, "kPERIOD", "" },
	{ "yaw_coarse_minus", "Yaw coarse minus", false, false, "kLBRACKET", "" },
	{ "yaw_coarse_plus", "Yaw coarse plus", false, false, "kRBRACKET", "" },
	{ "timer_minus", "Timer minus one tick", false, false, "kSUBTRACT", "" },
	{ "timer_plus", "Timer plus one tick", false, false, "kADD", "" },
	{ "stop_return", "Stop and return", false, false, "kBACK", "" },
	{ "play_from_selection", "Play from selection", false, false, "kRETURN", "" },
	{ "loop_selection", "Loop selection", false, false, "kL", "" },
	{ "verify", "Verify", false, false, "kF6", "" },
	{ "select_all", "Select all", true, false, "kA", "" },
	{ "camera_bookmark_1", "Camera bookmark 1", false, false, "kF1", "" },
	{ "camera_bookmark_2", "Camera bookmark 2", false, false, "kF2", "" },
	{ "camera_bookmark_3", "Camera bookmark 3", false, false, "kF3", "" },
	{ "camera_bookmark_4", "Camera bookmark 4", false, false, "kF4", "" },
	{ "save_camera_bookmark_1", "Save camera bookmark 1", true, false, "kF1", "" },
	{ "save_camera_bookmark_2", "Save camera bookmark 2", true, false, "kF2", "" },
	{ "save_camera_bookmark_3", "Save camera bookmark 3", true, false, "kF3", "" },
	{ "save_camera_bookmark_4", "Save camera bookmark 4", true, false, "kF4", "" } };
static const SActionTable kTable = { kActions, eActCount, "Test key bindings" };
static const SActionInfo& ActionInfo(int a) { return ActionInfo(kTable, a); }
static void DefaultKeys(SKeyTable& out) { DefaultKeys(kTable, out); }
static bool ParseKeys(const std::string& file_text, SKeyTable& out) { return ParseKeys(kTable, file_text, out); }
static std::string WriteKeys(const SKeyTable& table) { return WriteKeys(kTable, table); }
static void BindKey(SKeyTable& table, int a, int slot, const char* key_name) { BindKey(kTable, table, a, slot, key_name); }
static int ActionForKey(const SKeyTable& table, const char* key_name, bool ctrl_down) { return ActionForKey(kTable, table, key_name, ctrl_down); }

// The defaults, in the order of EEditorAction.
static const char* const kSpecDefault[eActCount] = {
	"kW", "kS", "kA", "kD", "kE", "kQ", "kLSHIFT", "mouse2", "kF",                                    // fly forward, back, left, right, up, down; fly fast; look; focus
	"k1", "k2", "k3", "k4", "kG", "kH", "kO", "kI", "kU",                                           // camera free, follow, first person, top; snapping, snap mode; outline, inspector, statistics
	"kP", "kTAB", "kSPACE", "kRIGHT", "kLEFT", "kUP", "kDOWN", "kNEXT", "kPRIOR", "kHOME", "kEND",       // palette; hide panels; play; step forward, back; 10 forward, back; next, previous node; start; end
	"kF5", "kDELETE", "kZ", "kY", "kS", "kC", "kV", "kD",                                           // live run; delete; undo, redo, save, copy, paste, duplicate (all with Ctrl)
	"kT", "kY", "kJ", "kK", "kB", "kNUMPAD8", "kNUMPAD5", "kNUMPAD4", "kNUMPAD6",                     // insert gate, timer; add jump, mark; toggle mark; toggle forward, back, left, right
	"kCOMMA", "kPERIOD", "kLBRACKET", "kRBRACKET", "kSUBTRACT", "kADD", "kBACK", "kRETURN", "kL",       // yaw fine minus, plus; coarse minus, plus; timer minus, plus; stop and return; play from selection; loop
	"kF6", "kA",                                                                                  // verify; select all (with Ctrl)
	"kF1", "kF2", "kF3", "kF4", "kF1", "kF2", "kF3", "kF4" };                                       // camera bookmark 1 to 4; save camera bookmark 1 to 4 (with Ctrl)

static bool WantsCtrl(int a)
{
	return a == eActUndo || a == eActRedo || a == eActSave || a == eActCopy || a == eActPaste || a == eActDuplicate || a == eActSelectAll
		|| (a >= eActBookmarkSave1 && a <= eActBookmarkSave4);
}

static bool SameTable(const SKeyTable& a, const SKeyTable& b)
{
	bool same = true;
	for (int i = 0; i < eActCount; ++i)
		for (int slot = 0; slot < 2; ++slot)
			if (a.key[i][slot] != b.key[i][slot])
			{
				printf("  %s, slot %d: [%s] and [%s]\n", ActionInfo((EEditorAction)i).id, slot, a.key[i][slot].c_str(), b.key[i][slot].c_str());
				same = false;
			}
	return same;
}

static bool Has(const std::string& text, const char* piece) { return text.find(piece) != std::string::npos; }

static void keys_roundtrip_and_defaults()
{
	SKeyTable defaults;
	DefaultKeys(defaults);
	CHECK(eActCount == 65 && eActInsertGate == 37 && eActBookmarkLoad1 == 57);
	for (int a = 0; a < eActCount; ++a)
	{
		const SActionInfo& info = ActionInfo((EEditorAction)a);
		CHECK(defaults.key[a][0] == kSpecDefault[a] && defaults.key[a][1].empty());
		CHECK(defaults.key[a][0] == info.default_primary && defaults.key[a][1] == info.default_secondary);
		CHECK(info.ctrl == WantsCtrl(a));
		CHECK(info.hold == (a <= eActLook));                           // the six fly keys, fly fast and look act while they are held
		// An id is one lower-case word for the file, a title is for people; no two actions share either.
		CHECK(info.id[0] != 0 && info.title[0] != 0 && strlen(info.id) == strspn(info.id, "abcdefghijklmnopqrstuvwxyz0123456789_"));
		for (int b = 0; b < a; ++b)
			CHECK(strcmp(info.id, ActionInfo((EEditorAction)b).id) != 0 && strcmp(info.title, ActionInfo((EEditorAction)b).title) != 0);
	}
	CHECK(!strcmp(ActionInfo(eActFlyForward).id, "fly_forward") && !strcmp(ActionInfo(eActSelectAll).id, "select_all") && !strcmp(ActionInfo(eActUndo).title, "Undo"));
	CHECK(ActionInfo(eActCount).id[0] == 0 && ActionInfo((EEditorAction)-1).id[0] == 0);      // not an action: an empty description

	// The file: one line per action, "action primary [secondary]", and it reads back as it was written.
	const std::string text = WriteKeys(defaults);
	CHECK(Has(text, "\r\nfly_forward kW\r\n") && Has(text, "\r\nlook mouse2\r\n") && Has(text, "\r\nsave kS\r\n") && Has(text, "\r\nselect_all kA\r\n"));
	int lines = 0;
	for (int a = 0; a < eActCount; ++a)
	{
		const std::string line = std::string("\r\n") + ActionInfo((EEditorAction)a).id + " " + kSpecDefault[a] + "\r\n";
		if (Has(text, line.c_str())) ++lines;
	}
	CHECK(lines == eActCount);
	SKeyTable back;
	CHECK(ParseKeys(text, back));
	CHECK(SameTable(back, defaults));

	// So does a table that was changed: a second key, a key in the second slot alone, and an action
	// that was unbound and stays unbound instead of getting its default back.
	SKeyTable changed = defaults;
	BindKey(changed, eActFocus, 1, "kNUMPAD0");
	BindKey(changed, eActPlayPause, 0, "");
	BindKey(changed, eActLiveRun, 0, 0);
	BindKey(changed, eActLiveRun, 1, "kF9");
	BindKey(changed, eActSave, 0, "kW");
	CHECK(changed.key[eActFocus][0] == "kF" && changed.key[eActFocus][1] == "kNUMPAD0" && changed.key[eActPlayPause][0].empty());
	CHECK(changed.key[eActLiveRun][0].empty() && changed.key[eActLiveRun][1] == "kF9" && changed.key[eActSave][0] == "kW");
	const std::string changed_text = WriteKeys(changed);
	CHECK(Has(changed_text, "\r\nfocus kF kNUMPAD0\r\n") && Has(changed_text, "\r\nplay_pause none\r\n") && Has(changed_text, "\r\nlive_run none kF9\r\n"));
	CHECK(ParseKeys(changed_text, back));
	CHECK(SameTable(back, changed));
	// Line ends of either kind read the same.
	std::string unix_text;
	for (size_t i = 0; i < changed_text.size(); ++i)
		if (changed_text[i] != '\r') unix_text += changed_text[i];
	CHECK(ParseKeys(unix_text, back) && SameTable(back, changed));

	// A file without a single binding is no key file: the answer is no, and the table holds the defaults.
	back = changed;
	CHECK(!ParseKeys("", back) && SameTable(back, defaults));
	back = changed;
	CHECK(!ParseKeys("; nothing here\r\n\r\nfoo bar\r\n", back) && SameTable(back, defaults));
	// A file of an older build without the newer actions: they keep their defaults.
	CHECK(ParseKeys("fly_forward kUP\r\n", back));
	SKeyTable expected = defaults;
	expected.key[eActFlyForward][0] = "kUP";
	expected.key[eActStep10Forward][0] = "";                           // the file's key wins over another action's default
	CHECK(SameTable(back, expected));
}

static void binding_moves_key_inside_group()
{
	SKeyTable table;
	DefaultKeys(table);
	// G toggles snapping. Bound to the next action it moves there; the key that was there is free.
	BindKey(table, eActNextSnap, 0, "kG");
	CHECK(table.key[eActNextSnap][0] == "kG" && table.key[eActToggleSnap][0].empty());
	CHECK(ActionForKey(table, "kG", false) == eActNextSnap && ActionForKey(table, "kH", false) == -1);
	// The second slot takes a key from another action just the same, and keeps the first.
	BindKey(table, eActFocus, 1, "kO");
	CHECK(table.key[eActFocus][0] == "kF" && table.key[eActFocus][1] == "kO" && table.key[eActToggleOutline][0].empty());
	CHECK(ActionForKey(table, "kO", false) == eActFocus && ActionForKey(table, "kF", false) == eActFocus);
	// Between the slots of one action a key moves as well: it is never there twice.
	BindKey(table, eActFocus, 0, "kO");
	CHECK(table.key[eActFocus][0] == "kO" && table.key[eActFocus][1].empty());
	// A key in a second slot is taken from there too.
	BindKey(table, eActFocus, 1, "kNUMPAD0");
	BindKey(table, eActLiveRun, 0, "kNUMPAD0");
	CHECK(table.key[eActFocus][1].empty() && table.key[eActLiveRun][0] == "kNUMPAD0" && ActionForKey(table, "kF5", false) == -1);

	// Actions with Ctrl and actions without are two sets: Z alone and Ctrl+Z are different chords.
	BindKey(table, eActFocus, 0, "kZ");
	CHECK(table.key[eActFocus][0] == "kZ" && table.key[eActUndo][0] == "kZ");
	CHECK(ActionForKey(table, "kZ", false) == eActFocus && ActionForKey(table, "kZ", true) == eActUndo);
	BindKey(table, eActSave, 0, "kZ");                                 // among the Ctrl actions it moves
	CHECK(table.key[eActSave][0] == "kZ" && table.key[eActUndo][0].empty() && table.key[eActFocus][0] == "kZ");
	CHECK(ActionForKey(table, "kZ", true) == eActSave && ActionForKey(table, "kS", true) == -1 && ActionForKey(table, "kS", false) == eActFlyBack);

	// Names are taken in any case and kept in the engine's spelling; an empty name unbinds.
	BindKey(table, eActVerify, 0, "KNUMPADENTER");
	BindKey(table, eActVerify, 1, "KF7");
	CHECK(table.key[eActVerify][0] == "kNUMPADENTER" && table.key[eActVerify][1] == "kF7");
	BindKey(table, eActVerify, 1, "");
	CHECK(table.key[eActVerify][0] == "kNUMPADENTER" && table.key[eActVerify][1].empty());
	// What is not a key, not a slot or not an action changes nothing.
	const SKeyTable before = table;
	BindKey(table, eActVerify, 0, "kFOO");
	BindKey(table, eActVerify, 0, "F6");
	BindKey(table, eActVerify, 0, "mouse4");
	BindKey(table, eActVerify, 2, "kX");
	BindKey(table, eActVerify, -1, "kX");
	BindKey(table, eActCount, 0, "kX");
	BindKey(table, (EEditorAction)-1, 0, "kX");
	CHECK(SameTable(table, before));
}

static void ctrl_actions_need_ctrl()
{
	SKeyTable table;
	DefaultKeys(table);
	// Letters that have both: the plain action without Ctrl, the Ctrl action with it.
	CHECK(ActionForKey(table, "kS", false) == eActFlyBack && ActionForKey(table, "kS", true) == eActSave);
	CHECK(ActionForKey(table, "kD", false) == eActFlyRight && ActionForKey(table, "kD", true) == eActDuplicate);
	CHECK(ActionForKey(table, "kA", false) == eActFlyLeft && ActionForKey(table, "kA", true) == eActSelectAll);
	CHECK(ActionForKey(table, "kY", false) == eActInsertTimer && ActionForKey(table, "kY", true) == eActRedo);
	// Ctrl actions do nothing without Ctrl, the others nothing with it.
	CHECK(ActionForKey(table, "kZ", true) == eActUndo && ActionForKey(table, "kZ", false) == -1);
	CHECK(ActionForKey(table, "kC", true) == eActCopy && ActionForKey(table, "kC", false) == -1);
	CHECK(ActionForKey(table, "kV", true) == eActPaste && ActionForKey(table, "kV", false) == -1);
	CHECK(ActionForKey(table, "kW", false) == eActFlyForward && ActionForKey(table, "kW", true) == -1);
	CHECK(ActionForKey(table, "kSPACE", false) == eActPlayPause && ActionForKey(table, "kSPACE", true) == -1);
	CHECK(ActionForKey(table, "mouse2", false) == eActLook && ActionForKey(table, "mouse2", true) == -1);
	CHECK(ActionForKey(table, "kDELETE", false) == eActDelete && ActionForKey(table, "kDELETE", true) == -1);
	// Every default finds its action, in its set and in no other.
	for (int a = 0; a < eActCount; ++a)
	{
		CHECK(ActionForKey(table, kSpecDefault[a], WantsCtrl(a)) == a);
		CHECK(ActionForKey(table, kSpecDefault[a], !WantsCtrl(a)) != a);
	}
	// The second slot counts like the first.
	BindKey(table, eActUndo, 1, "kBACK");
	CHECK(ActionForKey(table, "kBACK", true) == eActUndo && ActionForKey(table, "kBACK", false) == eActStopReturn);
	// No key, an unknown key, a key nobody has: no action. The name's case does not matter.
	CHECK(ActionForKey(table, 0, false) == -1 && ActionForKey(table, "", false) == -1 && ActionForKey(table, "kFOO", false) == -1 && ActionForKey(table, "kX", false) == -1);
	CHECK(ActionForKey(table, "ks", false) == eActFlyBack && ActionForKey(table, "KS", true) == eActSave && ActionForKey(table, "MOUSE2", false) == eActLook);
	// A Ctrl key is not its own modifier: bound to an action, it does that action when it goes down.
	BindKey(table, eActFlyDown, 0, "kLCONTROL");
	CHECK(ActionForKey(table, "kLCONTROL", true) == eActFlyDown && ActionForKey(table, "kLCONTROL", false) == eActFlyDown);
	CHECK(ActionForKey(table, "kRCONTROL", true) == -1);
}

static void esc_and_console_key_cannot_be_bound()
{
	SKeyTable table;
	DefaultKeys(table);
	const SKeyTable defaults = table;
	BindKey(table, eActFocus, 0, "kESCAPE");
	BindKey(table, eActFocus, 1, "kESCAPE");
	BindKey(table, eActFocus, 0, "kGRAVE");
	BindKey(table, eActUndo, 1, "kGRAVE");
	BindKey(table, eActUndo, 0, "kescape");
	BindKey(table, eActPlayPause, 1, "KGRAVE");
	CHECK(SameTable(table, defaults));
	CHECK(ActionForKey(table, "kESCAPE", false) == -1 && ActionForKey(table, "kESCAPE", true) == -1 && ActionForKey(table, "kGRAVE", false) == -1 && ActionForKey(table, "kGRAVE", true) == -1);
	// Not through a file either: the slot keeps what it had, the rest of the line is read.
	CHECK(ParseKeys("focus kESCAPE\r\nundo kGRAVE kT\r\nplay_pause kGRAVE kESCAPE\r\n", table));
	SKeyTable expected = defaults;
	expected.key[eActUndo][1] = "kT";
	CHECK(SameTable(table, expected));
	CHECK(ActionForKey(table, "kESCAPE", false) == -1 && ActionForKey(table, "kGRAVE", true) == -1);
}

static void mouse_buttons_keep_their_roles()
{
	SKeyTable table;
	DefaultKeys(table);
	const SKeyTable defaults = table;
	// mouse1 and mouse3 belong to no action, mouse2 to Look alone (spec X12).
	for (int a = 0; a < eActCount; ++a)
	{
		BindKey(table, (EEditorAction)a, 1, "mouse1");
		BindKey(table, (EEditorAction)a, 1, "MOUSE3");
		if (a != eActLook) BindKey(table, (EEditorAction)a, 1, "mouse2");
	}
	CHECK(SameTable(table, defaults));
	CHECK(ParseKeys("focus mouse2 mouse1\nverify kF7 mouse3\n", table));
	SKeyTable expected = defaults;
	expected.key[eActVerify][0] = "kF7";
	CHECK(SameTable(table, expected));
	// Look may have it in either slot.
	DefaultKeys(table);
	BindKey(table, eActLook, 1, "mouse2");
	CHECK(table.key[eActLook][0].empty() && table.key[eActLook][1] == "mouse2" && ActionForKey(table, "mouse2", false) == eActLook);
}

static void console_key_is_the_tables()
{
	// The console key comes from the table, not from a fixed name; it is not part of the file. (kF9: no
	// editor action has it by default; plan 3 Task 24 gave F1 to F4 to the camera bookmarks.)
	SKeyTable table;
	DefaultKeys(table);
	CHECK(table.console_key == "kGRAVE");
	table.console_key = "kF9";
	BindKey(table, eActVerify, 1, "kF9");
	BindKey(table, eActVerify, 0, "kf9");
	CHECK(table.key[eActVerify][0] == "kF6" && table.key[eActVerify][1].empty() && ActionForKey(table, "kF9", false) == -1);
	BindKey(table, eActVerify, 1, "kGRAVE");
	CHECK(table.key[eActVerify][1] == "kGRAVE" && ActionForKey(table, "kGRAVE", false) == eActVerify);
	CHECK(!Has(WriteKeys(table), "kF9") && !Has(WriteKeys(table), "console"));
	CHECK(ParseKeys("verify kF9\n", table) && table.key[eActVerify][0] == "kF6" && table.console_key == "kF9");
}

static void unknown_lines_are_skipped()
{
	SKeyTable defaults;
	DefaultKeys(defaults);
	const std::string text =
		"; a comment\r\n"
		"\r\n"
		"# another kind of comment\n"
		"fly_sideways kW\n"                          // no such action
		"focus kFOO\n"                               // no such key: the slot keeps its key
		"   toggle_snap\tkX  \t ; now on X\r\n"       // blanks and a comment around a binding
		"this is not a binding at all\n"
		"hide_panels\n"                              // no key named: not a binding
		"undo kU kNOPE\n"                            // the key that exists is taken, the other one is skipped
		"PLAY_PAUSE None\n"                          // unbound on purpose; words are read in any case
		"next_snap kn km and more\n"                 // what follows the two keys is ignored
		"\tverify\tkF7";                             // the last line needs no line end
	SKeyTable table;
	CHECK(ParseKeys(text, table));
	SKeyTable expected = defaults;
	expected.key[eActToggleSnap][0] = "kX";
	expected.key[eActUndo][0] = "kU";
	expected.key[eActPlayPause][0] = "";
	expected.key[eActNextSnap][0] = "kN"; expected.key[eActNextSnap][1] = "kM";
	expected.key[eActVerify][0] = "kF7";
	CHECK(SameTable(table, expected));
	CHECK(table.key[eActToggleStats][0] == "kU");                      // U without Ctrl is still the statistics drawer

	// A later line wins a key from an earlier one and from a default, so two actions can swap keys.
	CHECK(ParseKeys("focus kT\ninsert_gate kF\n", table));
	expected = defaults;
	expected.key[eActFocus][0] = "kT"; expected.key[eActInsertGate][0] = "kF";
	CHECK(SameTable(table, expected));
	CHECK(ParseKeys("focus kT\n", table));
	expected = defaults;
	expected.key[eActFocus][0] = "kT"; expected.key[eActInsertGate][0] = "";
	CHECK(SameTable(table, expected));
	CHECK(ParseKeys("focus kT\nfly_up kT\nfocus kR kT\nfly_up kQ\n", table));
	expected = defaults;
	expected.key[eActFocus][0] = "kR"; expected.key[eActFocus][1] = "kT"; expected.key[eActInsertGate][0] = "";
	expected.key[eActFlyUp][0] = "kQ"; expected.key[eActFlyDown][0] = "";
	CHECK(SameTable(table, expected));
}

static void every_default_key_name_is_in_the_engine_table()
{
	CHECK(kEngineKeyCount == 124);
	SKeyTable defaults;
	DefaultKeys(defaults);
	int unbound = 0;
	for (int a = 0; a < eActCount; ++a)
	{
		const SActionInfo& info = ActionInfo((EEditorAction)a);
		for (int slot = 0; slot < 2; ++slot)
		{
			const std::string name = slot ? info.default_secondary : info.default_primary;
			if (name.empty()) { if (slot == 0) { ++unbound; printf("  %s has no default key\n", info.id); } continue; }
			// The engine's spelling, letter for letter, and never one of the two fixed keys.
			if (!IsEngineKey(name)) printf("  %s: [%s] is not a key name of the engine\n", info.id, name.c_str());
			CHECK(IsEngineKey(name));
			CHECK(name != "kESCAPE" && name != "kGRAVE");
			// In its set (with Ctrl or without) a default key belongs to this action alone.
			for (int b = 0; b < a; ++b)
				if (ActionInfo((EEditorAction)b).ctrl == info.ctrl)
					CHECK(defaults.key[b][0] != name && defaults.key[b][1] != name);
		}
	}
	CHECK(unbound == 0);                                               // the engine has a name for every default of the spec

	// The table knows every key the engine knows, and no other: each engine name can be bound, except the two fixed ones and the mouse buttons.
	for (int i = 0; i < kEngineKeyCount; ++i)
	{
		SKeyTable table;
		DefaultKeys(table);
		BindKey(table, eActVerify, 1, kEngineKeyNames[i]);
		const bool fixed = !strcmp(kEngineKeyNames[i], "kESCAPE") || !strcmp(kEngineKeyNames[i], "kGRAVE") || !strncmp(kEngineKeyNames[i], "mouse", 5);
		if ((table.key[eActVerify][1] == kEngineKeyNames[i]) == fixed) printf("  [%s] is %s\n", kEngineKeyNames[i], fixed ? "bound" : "refused");
		CHECK((table.key[eActVerify][1] == kEngineKeyNames[i]) != fixed);
	}
	const char* const strangers[] = { "mouse0", "mouse4", "kOEM_102", "kF16", "kWW", "W", "k", "none", "kNUMPAD", "kESC" };
	for (int i = 0; i < (int)(sizeof(strangers) / sizeof(strangers[0])); ++i)
	{
		SKeyTable table;
		DefaultKeys(table);
		BindKey(table, eActVerify, 1, strangers[i]);
		CHECK(table.key[eActVerify][1].empty());
	}
}

// The table of actions is the caller's: its size, its file title and which action may have mouse2.
static void action_table_is_the_callers()
{
	static const SActionInfo two[] = { { "turn", "Turn", false, true, "kX", "" }, { "aim", "Aim", false, true, "mouse2", "kY", true } };
	static const SActionTable actions = { two, 2, "Two keys" };
	SKeyTable table;
	BindKey(actions, table, 0, 0, "kZ");                               // a table nobody filled: nothing happens
	CHECK(table.key.empty() && ActionForKey(actions, table, "kX", false) == -1);
	CHECK(WriteKeys(actions, table) == "; Two keys: action primary [secondary], key names as for bind\r\n");
	DefaultKeys(actions, table);
	CHECK(table.key.size() == 2 && ActionForKey(actions, table, "mouse2", false) == 1 && ActionForKey(actions, table, "kY", false) == 1);
	CHECK(WriteKeys(actions, table) == "; Two keys: action primary [secondary], key names as for bind\r\nturn kX\r\naim mouse2 kY\r\n");
	BindKey(actions, table, 0, 1, "mouse2");
	CHECK(table.key[0][1].empty() && table.key[1][0] == "mouse2");
	CHECK(ParseKeys(actions, "aim kB\nfly_forward kW\n", table) && table.key.size() == 2 && table.key[1][0] == "kB" && table.key[1][1].empty());
	// A table of other actions does not fit this one.
	DefaultKeys(table);
	BindKey(actions, table, 0, 0, "kZ");
	CHECK(table.key[0][0] == "kW" && ActionForKey(actions, table, "kW", false) == -1);
	CHECK(ActionInfo(actions, 1).look && ActionInfo(actions, 2).id[0] == 0 && ActionInfo(actions, -1).id[0] == 0);
}

// ---------------------------------------------------------------------------------------------
// The 3D draw list
// ---------------------------------------------------------------------------------------------
static void world_list_keeps_its_passes_apart()
{
	CWorldDrawList list;
	const ui::Color red = 0xFFFF0000, blue = 0x800000FF, clear = 0x00FFFFFF;
	SVec low, high;
	CHECK(!list.PassBounds(false, low, high) && list.VertexCount() == 0);
	list.Tri(false, V(0, 0, 0), V(1, 0, 0), V(0, 2, 0), red);
	list.Quad(true, V(0, 0, 5), V(3, 0, 5), V(3, 1, 5), V(0, 1, 5), blue);
	list.Line(true, V(-1, 0, 5), V(0, 0, 5), red);
	list.Tri(false, V(0, 0, 0), V(9, 0, 0), V(0, 9, 0), clear);        // nothing to see: not in the list
	list.Line(false, V(0, 0, 0), V(9, 0, 0), clear);
	CHECK(list.Tris(false).size() == 3 && list.Lines(false).empty() && list.Tris(true).size() == 6 && list.Lines(true).size() == 2 && list.VertexCount() == 11);
	CHECK(list.CountColor(false, red) == 3 && list.CountColor(true, red) == 2 && list.CountColor(true, blue) == 6 && list.CountColor(false, blue) == 0);
	CHECK(list.PassBounds(false, low, high) && close_to(low, V(0, 0, 0)) && close_to(high, V(1, 2, 0)));
	CHECK(list.PassBounds(true, low, high) && close_to(low, V(-1, 0, 5)) && close_to(high, V(3, 1, 5)));
	list.Clear();
	CHECK(list.VertexCount() == 0);
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);          // the arithmetic of the game
#endif
	run("vector_basics", vector_basics);
	run("matrix_mul_applies_the_left_one_first", matrix_mul_applies_the_left_one_first);
	run("look_to_matches_hand_computed_matrix", look_to_matches_hand_computed_matrix);
	run("perspective_maps_near_and_far", perspective_maps_near_and_far);
	run("project_and_ray_agree", project_and_ray_agree);
	run("ray_box_hits_rotated_zone", ray_box_hits_rotated_zone);
	run("ray_box_plane_when_axis_is_zero", ray_box_plane_when_axis_is_zero);
	run("ray_point_and_plane", ray_point_and_plane);
	run("snap_value", snap_value);
	run("wrap_degrees", wrap_degrees);
	run("fov_convention", fov_convention);
	run("yaw_direction_roundtrip", yaw_direction_roundtrip);
	run("camera_vectors_match_the_engine_camera", camera_vectors_match_the_engine_camera);
	run("camera_free_moves_on_real_time", camera_free_moves_on_real_time);
	run("camera_follow_orbits_actor", camera_follow_orbits_actor);
	run("camera_top_looks_down", camera_top_looks_down);
	run("camera_first_person_is_the_eye_pose", camera_first_person_is_the_eye_pose);
	run("focus_frames_selection", focus_frames_selection);
	run("glide_reaches_target", glide_reaches_target);
	run("fly_speed_limits", fly_speed_limits);
	run("tick_x_roundtrip", tick_x_roundtrip);
	run("zoom_keeps_anchor", zoom_keeps_anchor);
	run("zoom_limits", zoom_limits);
	run("pan_stays_on_the_path", pan_stays_on_the_path);
	run("ruler_steps", ruler_steps);
	run("keys_roundtrip_and_defaults", keys_roundtrip_and_defaults);
	run("binding_moves_key_inside_group", binding_moves_key_inside_group);
	run("ctrl_actions_need_ctrl", ctrl_actions_need_ctrl);
	run("esc_and_console_key_cannot_be_bound", esc_and_console_key_cannot_be_bound);
	run("mouse_buttons_keep_their_roles", mouse_buttons_keep_their_roles);
	run("console_key_is_the_tables", console_key_is_the_tables);
	run("unknown_lines_are_skipped", unknown_lines_are_skipped);
	run("every_default_key_name_is_in_the_engine_table", every_default_key_name_is_in_the_engine_table);
	run("action_table_is_the_callers", action_table_is_the_callers);
	run("world_list_keeps_its_passes_apart", world_list_keeps_its_passes_apart);
	if (g_fail)
	{
		printf("FAILED: %d checks\n", g_fail);
		return 1;
	}
	printf("all ok\n");
	return 0;
}
