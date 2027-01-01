// Standalone test of the demo editor's handles and world drawing (xrGame/srm_demo/ed/SrmEdGizmo). From Git Bash at the
// root of the repository (one line):
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_ed_gizmo_test ../xrGame/srm_demo/ed/SrmEdGizmo.cpp
//            ../xrGame/srm_demo/ed/SrmEdProject.cpp ../xrGame/srm_demo/ed/SrmEdCamera.cpp ../xrGame/srm_demo/ed/SrmEdPathEdit.cpp"
//   intermediate/srm_tests_bin/srm_ed_gizmo_test/srm_ed_gizmo_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".

#include <stdio.h>
#include <float.h>
#include <map>
#include "xrGame/srm_ui/SrmUiDraw.inl"
#include "xrGame/srm_ui/SrmUiGeometry.inl"
#include "xrGame/srm_ui/SrmUiWorldDraw.inl"
#include "xrGame/srm_ui/SrmSpeedMap.inl"
#include "xrGame/srm_ui/SrmCamPath.inl"
#include "srm_ed_fake_model.h"
#include "xrGame/srm_demo/ed/SrmEdCamera.h"
#include "xrGame/srm_demo/ed/SrmEdGizmo.h"
#include "xrGame/srm_demo/ed/SrmEdPathEdit.h"
#include "xrGame/srm_demo/ed/SrmEdProject.h"

using namespace srmd::ed;
using namespace srmui;

static int g_fail = 0;
#define CHECK(cond) check((cond), #cond, __LINE__)
static void check(bool ok, const char* what, int line) { if (!ok && ++g_fail <= 40) printf("  FAIL line %d: %s\n", line, what); }

static const int64_t kSecond = 1000000;
static SVec V(float x, float y, float z) { const SVec v = { x, y, z }; return v; }
static SVec Axis3(int a) { return V(a == 0 ? 1.f : 0, a == 1 ? 1.f : 0, a == 2 ? 1.f : 0); }
static float Limit01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float Pixels(const float a[2], const float b[2]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1])); }

static SEdViewProj From(float x, float y, float z, float yaw, float pitch, float fov_y = 50.625f, float w = 1920, float h = 1080)
{
	const float pos[3] = { x, y, z };
	SEdCamOut cam = {};
	EdPoseFromAngles(pos, yaw, pitch, 0, 90, cam.pose);
	cam.fov_y_deg = fov_y;
	SEdViewProj vp;
	EdViewProjOf(cam, w, h, 0.2f, 1000, vp);
	return vp;
}
static bool On(const SEdViewProj& vp, const SVec& p, float out[2])
{
	SMat4 view, proj;
	memcpy(view.m, vp.view, sizeof(view.m)); memcpy(proj.m, vp.proj, sizeof(proj.m));
	float d;
	return Project(Mul(view, proj), p, vp.width, vp.height, out[0], out[1], d);
}
static SEdHit At(const SEdProject& p, const SEdSelection& sel, const SEdViewProj& vp, float x, float y, float scale = 1)
{
	SEdHit h;
	EdGizmoHit(p, sel, vp, x, y, scale, h);
	return h;
}
static void Place(SEdProject& p, SEdSelection& sel, int64_t t, float x, float y, float z)
{
	SCamPose pose;
	const float pos[3] = { x, y, z };
	EdPoseFromAngles(pos, 0, 0, 0, 90, pose);
	CHECK(EdKeySet(p, sel, t, pose, 90, eCamAll));
}
static void Select(SEdSelection& sel, int shot, int key) { sel.kind = eSelKeys; sel.shot = shot; sel.keys.assign(1, key); }

// Keys 10 m before the camera of From(0, 2, -10, 25, 15) and around; key 1 is the selected one, at the origin.
static void Scene(SEdProject& p, SEdSelection& sel)
{
	p = EdProjectDefault(); sel = SEdSelection();
	Place(p, sel, 100 * kSecond, -8, 2, 4);
	Place(p, sel, 102 * kSecond, 0, 0, 0);
	Place(p, sel, 104 * kSecond, 8, 1, 3);
	Select(sel, 0, 1);
}

static void test_handle_size()
{
	// The arrow has the same length on the screen at every distance, fov and picture height.
	SEdProject p; SEdSelection sel;
	Scene(p, sel);
	const struct { float distance, fov_y, w, h; } views[] = { { 10, 50.625f, 1920, 1080 }, { 200, 50.625f, 1920, 1080 }, { 1, 50.625f, 1920, 1080 }, { 10, 4, 1920, 1080 }, { 10, 110, 1920, 1080 }, { 10, 50.625f, 1280, 720 } };
	for (int i = 0; i < 6; ++i)
	{
		const SEdViewProj vp = From(0, 0, -views[i].distance, 0, 0, views[i].fov_y, views[i].w, views[i].h);
		const float cx = views[i].w / 2, cy = views[i].h / 2, reach = kEdHandleLength / (2 * 0.47296f) * views[i].h;      // 137 pixels at 1080
		CHECK(At(p, sel, vp, cx + reach - 2, cy + 3).kind == eHitAxis && At(p, sel, vp, cx + reach - 2, cy + 3).axis == 0);
		CHECK(At(p, sel, vp, cx + reach + 11, cy).kind == eHitAxis && At(p, sel, vp, cx + reach + 13.5f, cy).kind != eHitAxis);
		CHECK(At(p, sel, vp, cx, cy - reach * 0.5f).axis == 1);
	}
}

static void test_hit_order()
{
	SEdProject p; SEdSelection sel;
	Scene(p, sel);
	const SEdViewProj vp = From(-4, 5, -9, 24, 27);
	float c[2], tip[2], q[2];
	CHECK(On(vp, V(0, 0, 0), c));
	const float length = kEdHandleLength * sqrtf(16 + 25 + 81);
	// Centre: 12 pixels (kWorldHandleHitPx of the TAS editor), before the axes that all begin there.
	CHECK(At(p, sel, vp, c[0] + 11.5f, c[1]).kind == eHitCentre && At(p, sel, vp, c[0], c[1] - 11.5f).kind == eHitCentre);
	CHECK(At(p, sel, vp, c[0], c[1] - 12.5f).kind == eHitAxis);
	CHECK(At(p, sel, vp, c[0], c[1] + 17).kind != eHitCentre && At(p, sel, vp, c[0], c[1] + 17, 1.5f).kind == eHitCentre);
	for (int a = 0; a < 3; ++a)
	{
		const SVec axis = V(a == 0 ? 1.f : 0, a == 1 ? 1.f : 0, a == 2 ? 1.f : 0);
		CHECK(On(vp, Scale(axis, length), tip));
		const float n = Pixels(tip, c), nx = -(tip[1] - c[1]) / n, ny = (tip[0] - c[0]) / n;
		const float x = c[0] + (tip[0] - c[0]) * 0.9f, y = c[1] + (tip[1] - c[1]) * 0.9f;
		const SEdHit on = At(p, sel, vp, x, y), beside = At(p, sel, vp, x + nx * 11.5f, y + ny * 11.5f), off = At(p, sel, vp, x + nx * 13, y + ny * 13);
		CHECK(on.kind == eHitAxis && on.axis == a && on.shot == 0 && on.key == 1 && on.depth > 5);
		CHECK(beside.kind == eHitAxis && beside.axis == a);
		CHECK(!(off.kind == eHitAxis && off.axis == a));
		const SVec u = V(axis.z, axis.x, axis.y), v = V(axis.y, axis.z, axis.x);       // the other two
		CHECK(On(vp, Scale(Add(u, v), length * kEdHandlePlane), q));
		const SEdHit plane = At(p, sel, vp, q[0], q[1]);
		CHECK(plane.kind == eHitPlane && plane.axis == a);
	}
	// Between two axes the nearer one to the pointer.
	float tx[2], tz[2];
	On(vp, V(length, 0, 0), tx); On(vp, V(0, 0, length), tz);
	const float mx = c[0] + (tx[0] - c[0]) * 0.17f, my = c[1] + (tx[1] - c[1]) * 0.17f;
	CHECK(At(p, sel, vp, mx, my).axis == 0);

	// Key dots before the line, the line within 12 pixels.
	CHECK(On(vp, V(8, 1, 3), q));
	CHECK(At(p, sel, vp, q[0] - 8, q[1] + 8).kind == eHitKey && At(p, sel, vp, q[0] - 8, q[1] + 8).key == 2);
	CCamPath path;
	CHECK(path.Build(p.shots[0].path));
	float at[3];
	path.Position(3 * kSecond, at);
	CHECK(On(vp, V(at[0], at[1], at[2]), q));
	const SEdHit line = At(p, sel, vp, q[0], q[1] + 10);
	CHECK(line.kind == eHitPath && line.shot == 0 && line.key == -1);
	bool close = true;
	for (int i = 0; i <= 40; ++i)                                // the time of the place that the pointer is on, between the samples too
	{
		const int64_t t = 2500 * 1000LL + i * 31000;
		path.Position(t, at);
		CHECK(On(vp, V(at[0], at[1], at[2]), q));
		const SEdHit h = At(p, sel, vp, q[0], q[1]);
		close = close && h.kind == eHitPath && llabs(h.t_us - 100 * kSecond - t) < 8000;
	}
	CHECK(close);
	// Seen along the path from close by, where a step of the samples is far deeper at one end: the time follows the
	// depth, not the pixels.
	{
		const SEdViewProj along = From(-8.9f, 2.6f, 4.3f, 118, 8);
		close = true;
		int seen = 0;
		for (int i = 1; i <= 30; ++i)
		{
			const int64_t t = i * 16667;
			float near_at[3], q2[2];
			path.Position(t, near_at);
			if (!On(along, V(near_at[0], near_at[1], near_at[2]), q2) || q2[0] < 0 || q2[1] < 0 || q2[0] > 1920 || q2[1] > 1080) continue;
			const SEdHit h = At(p, SEdSelection(), along, q2[0], q2[1]);
			if (h.kind != eHitPath && h.kind != eHitKey) continue;
			++seen;
			close = close && (h.kind == eHitKey || llabs(h.t_us - 100 * kSecond - t) < 3000);
		}
		CHECK(close && seen > 10);
	}
	CHECK(On(vp, V(8, 1, 3), q) && At(p, sel, vp, q[0], q[1]).t_us == 104 * kSecond && At(p, sel, vp, c[0], c[1]).kind == eHitCentre && At(p, sel, vp, c[0], c[1]).t_us == 102 * kSecond);
	p.shots[0].kind = eShotFreeze; p.shots[0].t_first = 5 * kSecond;      // its path runs on from where the world stands
	CHECK(At(p, sel, vp, q[0], q[1]).t_us == 109 * kSecond);
	p.shots[0].kind = eShotPath; p.shots[0].t_first = 100 * kSecond;
	CHECK(At(p, sel, vp, q[0], q[1] + 30).kind == eHitNone && At(p, sel, vp, 5, 5).kind == eHitNone);

	// Without a selection the same place is a key dot; a dot behind the camera is not hit.
	sel = SEdSelection();
	CHECK(At(p, sel, vp, c[0], c[1]).kind == eHitKey && At(p, sel, vp, c[0], c[1]).key == 1);
	const SEdViewProj away = From(0, 0, -5, 180, 0);
	for (int x = 0; x < 1920; x += 60) for (int y = 0; y < 1080; y += 60) CHECK(At(p, sel, away, (float)x, (float)y).kind == eHitNone);

	// Two dots at one place on the screen: the nearer to the eye.
	p = EdProjectDefault();
	Place(p, sel, 100 * kSecond, 0, 0, 30); Place(p, sel, 101 * kSecond, 0, 0, 10); Place(p, sel, 102 * kSecond, 0, 0, 20);
	sel = SEdSelection();
	const SEdHit front = At(p, sel, From(0, 0, 0, 0, 0), 960, 540);
	CHECK(front.kind == eHitKey && front.key == 1 && fabsf(front.depth - 10) < 1e-3f);

	std::vector<SEdShotShown> shown(1, 0);                               // a shot that is not drawn is not hit
	SEdHit h;
	EdGizmoHit(p, sel, From(0, 0, 0, 0, 0), 960, 540, 1, shown, h); CHECK(h.kind == eHitNone);
	shown[0] = 1;
	EdGizmoHit(p, sel, From(0, 0, 0, 0, 0), 960, 540, 1, shown, h); CHECK(h.kind == eHitKey);
}

// A plane that is drawn bright can be grabbed: what is left of its square beside centre and axes.
static void test_planes_can_be_grabbed()
{
	SEdProject p = EdProjectDefault(); SEdSelection sel = SEdSelection();
	Place(p, sel, 100 * kSecond, 0, 0, 0);
	int planes = 0, never = 0, places = 0, got = 0, near_centre = 0;
	for (int n = 0; n < 900; ++n)
	{
		const float yaw = (float)(n * 47 % 360) - 180, pitch = (float)(n * 13 % 50), r = 3 + (float)(n % 28), len = kEdHandleLength * r;
		const float a0 = yaw * 0.0174532925f, b0 = pitch * 0.0174532925f, dir[3] = { sinf(a0) * cosf(b0), -sinf(b0), cosf(a0) * cosf(b0) };
		const SEdViewProj vp = From(-dir[0] * r, -dir[1] * r, -dir[2] * r, yaw, pitch);
		for (int a = 0; a < 3; ++a)
		{
			if (fabsf(dir[a]) < sinf(kEdHandleDimDeg * 0.0174532925f) + 1e-4f) continue;
			const SVec u = V(a == 2 ? 1.f : 0, a == 0 ? 1.f : 0, a == 1 ? 1.f : 0), v = V(a == 1 ? 1.f : 0, a == 2 ? 1.f : 0, a == 0 ? 1.f : 0);
			int here = 0;
			float c[2], tip[3][2];
			CHECK(On(vp, V(0, 0, 0), c));
			for (int k = 0; k < 3; ++k) CHECK(On(vp, V(k == 0 ? len : 0, k == 1 ? len : 0, k == 2 ? len : 0), tip[k]));
			for (int k = 0; k < 49; ++k)
			{
				const float lo = kEdHandlePlane - kEdHandlePlaneHalf, step = kEdHandlePlaneHalf * 2 / 7;
				float q[2];
				CHECK(On(vp, Scale(Add(Scale(u, lo + step * ((float)(k % 7) + 0.5f)), Scale(v, lo + step * ((float)(k / 7) + 0.5f))), len), q));
				const SEdHit h = At(p, sel, vp, q[0], q[1]);
				here += h.kind == eHitPlane && h.axis == a;
				// Beside the centre, farther than 8 pixels and away from the axes, the square is the plane's.
				float axis_px = FLT_MAX;
				for (int x = 0; x < 3; ++x)
				{
					const float dx = tip[x][0] - c[0], dy = tip[x][1] - c[1], w = Limit01(((q[0] - c[0]) * dx + (q[1] - c[1]) * dy) / (dx * dx + dy * dy));
					axis_px = std::min(axis_px, sqrtf((c[0] + dx * w - q[0]) * (c[0] + dx * w - q[0]) + (c[1] + dy * w - q[1]) * (c[1] + dy * w - q[1])));
				}
				const float centre_px = Pixels(q, c);
				if (centre_px > 8.5f && centre_px < 11.5f && axis_px > 6.5f) { ++near_centre; CHECK(h.kind == eHitPlane); }
			}
			++planes; never += here == 0; places += 49; got += here;
		}
	}
	printf("  %d bright planes: %.1f %% cannot be grabbed, %.0f %% of their area can\n", planes, 100.f * (float)never / (float)planes, 100.f * (float)got / (float)places);
	CHECK(never * 100 < planes * 3 && got * 100 > places * 85 && near_centre > 20);
}

// Where the squares of two planes lie over each other, the nearer one is grabbed.
static void test_nearest_plane()
{
	SEdProject p = EdProjectDefault(); SEdSelection sel = SEdSelection();
	Place(p, sel, 100 * kSecond, 0, 0, 0);
	const float lo = kEdHandlePlane - kEdHandlePlaneHalf, hi = kEdHandlePlane + kEdHandlePlaneHalf;
	int both = 0, wrong = 0, low = 0;
	for (int n = 0; n < 600; ++n)
	{
		const float yaw = (float)(n * 47 % 360) - 180, pitch = (float)(n * 13 % 120) - 60, r = 3 + (float)(n % 23);
		const float a0 = yaw * 0.0174532925f, b0 = pitch * 0.0174532925f, dir[3] = { sinf(a0) * cosf(b0), -sinf(b0), cosf(a0) * cosf(b0) };
		const SVec eye = V(-dir[0] * r, -dir[1] * r, -dir[2] * r);
		const SEdViewProj vp = From(eye.x, eye.y, eye.z, yaw, pitch);
		SMat4 view, proj;
		memcpy(view.m, vp.view, sizeof(view.m)); memcpy(proj.m, vp.proj, sizeof(proj.m));
		const float len = kEdHandleLength * r / (proj.m[5] * 0.47296f);
		for (int a = 0; a < 3; ++a)
			for (int k = 0; k < 49; ++k)
			{
				const SVec u = Axis3((a + 1) % 3), v = Axis3((a + 2) % 3);
				const SVec at = Scale(Add(Scale(u, lo + (hi - lo) * ((float)(k % 7) + 0.5f) / 7), Scale(v, lo + (hi - lo) * ((float)(k / 7) + 0.5f) / 7)), len);
				float q[2];
				if (!On(vp, at, q)) continue;
				// The other planes that the ray through this place crosses inside their squares.
				const SVec d = Sub(at, eye);
				for (int b = 0; b < 3; ++b)
				{
					const float e[3] = { eye.x, eye.y, eye.z }, dd[3] = { d.x, d.y, d.z };
					if (b == a || fabsf(dd[b]) < 1e-6f) continue;
					const float t = -e[b] / dd[b];
					const SVec x = Add(eye, Scale(d, t));
					const float xs[3] = { x.x, x.y, x.z }, s1 = xs[(b + 1) % 3] / len, s2 = xs[(b + 2) % 3] / len;
					if (t <= 0 || s1 < lo || s1 > hi || s2 < lo || s2 > hi) continue;
					const float dim = sinf(kEdHandleDimDeg * 0.0174532925f) + 1e-3f;
					if (fabsf(dir[a]) < dim || fabsf(dir[b]) < dim) continue;
					const SEdHit h = At(p, sel, vp, q[0], q[1]);
					if (h.kind != eHitPlane) continue;
					// The nearer by the square's middle, where that and the crossing agree.
					const SVec mid_a = Scale(Add(u, v), kEdHandlePlane * len), mid_b = Scale(Add(Axis3((b + 1) % 3), Axis3((b + 2) % 3)), kEdHandlePlane * len);
					const SVec fwd = V(dir[0], dir[1], dir[2]);
					const bool a_nearer = Dot(Sub(mid_a, eye), fwd) < Dot(Sub(mid_b, eye), fwd);
					if (a_nearer != (t > 1)) continue;
					++both; low += (a_nearer ? a : b) < (a_nearer ? b : a); wrong += h.axis != (a_nearer ? a : b);
				}
			}
	}
	printf("  %d places over two planes, %d where the nearer has the lower number, %d wrong\n", both, low, wrong);
	CHECK(both > 50 && low > 10 && wrong == 0);
}

static void test_dim_parts()
{
	SEdProject p; SEdSelection sel;
	Scene(p, sel);
	// The z axis at 4 and at 6 degrees to the line of sight.
	for (int k = 0; k < 2; ++k)
	{
		const float a = (k ? 6.f : 4.f) * 0.0174532925f, r = 10;
		const SEdViewProj vp = From(-r * sinf(a), 0, -r * cosf(a), k ? 6.f : 4.f, 0);
		float c[2], tip[2];
		CHECK(On(vp, V(0, 0, 0), c) && On(vp, V(0, 0, kEdHandleLength * r), tip));
		const SEdHit h = At(p, sel, vp, tip[0] + (tip[0] < c[0] ? -11.f : 11.f), tip[1]);
		CHECK((h.kind == eHitAxis && h.axis == 2) == (k == 1));
	}
	// The camera stands in the key: no handle, no dot.
	const SEdViewProj in = From(0, 0, -0.2f, 0, 0);
	CHECK(At(p, sel, in, 960, 540).kind != eHitCentre && At(p, sel, in, 960, 540).kind != eHitKey);
	// A key without a position has no handle.
	p.shots[0].path.key[1].mask = eCamDir;
	const SEdViewProj vp = From(0, 0, -10, 0, 0);
	float at[3];
	CHECK(!EdGizmoPosition(p, sel, at) && At(p, sel, vp, 960, 540).kind != eHitCentre);
}

static void test_drags()
{
	const SEdViewProj vp = From(-4, 5, -9, 24, 27);
	const float keys[2][3] = { { 0, 0, 0 }, { 1.234f, -0.4f, 2 } };
	for (int n = 0; n < 2; ++n)
	{
		const float* key = keys[n];
		const SVec at = V(key[0], key[1], key[2]);
		float c[2], q[2], delta[3];
		CHECK(On(vp, at, c));
		for (int a = 0; a < 3; ++a)
		{
			// An axis: the place that was grabbed goes to where the pointer stands on the axis.
			const SEdHit hit = { eHitAxis, 0, 1, a, 10 };
			const SVec axis = V(a == 0 ? 1.f : 0, a == 1 ? 1.f : 0, a == 2 ? 1.f : 0);
			float p0[2], p1[2];
			CHECK(On(vp, Add(at, Scale(axis, 0.6f)), p0) && On(vp, Add(at, Scale(axis, 2.1f)), p1));
			CHECK(EdGizmoDrag(hit, vp, key, p0[0], p0[1], p1[0], p1[1], false, false, delta));
			for (int i = 0; i < 3; ++i) CHECK(fabsf(delta[i] - (i == a ? 1.5f : 0)) < 2e-3f && (i == a || delta[i] == 0));
			CHECK(EdGizmoDrag(hit, vp, key, p0[0], p0[1], p1[0], p1[1], true, false, delta) && fabsf(delta[a] - 0.15f) < 2e-4f);
			CHECK(EdGizmoDrag(hit, vp, key, p0[0], p0[1], p0[0], p0[1], false, false, delta) && delta[a] == 0);
			// Grid: the key lands on it, and nothing else moves.
			CHECK(EdGizmoDrag(hit, vp, key, p0[0], p0[1], p1[0], p1[1], false, true, delta));
			const float to = key[a] + delta[a];
			CHECK(fabsf(to * 10 - floorf(to * 10 + 0.5f)) < 1e-3f && fabsf(delta[a] - 1.5f) < 0.06f && delta[(a + 1) % 3] == 0 && delta[(a + 2) % 3] == 0);
			CHECK(EdGizmoDrag(hit, vp, key, p0[0], p0[1], p1[0], p1[1], true, true, delta));
			const float fine = (key[a] + delta[a]) * 100;
			CHECK(fabsf(fine - floorf(fine + 0.5f)) < 5e-3f && fabsf(delta[a] - 0.15f) < 0.006f);

			// A plane: the grabbed place stays under the pointer.
			const SEdHit plane = { eHitPlane, 0, 1, a, 10 };
			const SVec u = V(axis.z, axis.x, axis.y), v = V(axis.y, axis.z, axis.x);
			const SVec grab = Add(at, Add(Scale(u, 0.36f), Scale(v, 0.36f)));
			CHECK(On(vp, grab, p0) && On(vp, Add(grab, Add(Scale(u, 1), Scale(v, -0.5f))), p1));
			CHECK(EdGizmoDrag(plane, vp, key, p0[0], p0[1], p1[0], p1[1], false, false, delta));
			const SVec want = Add(Scale(u, 1), Scale(v, -0.5f));
			CHECK(fabsf(delta[0] - want.x) < 2e-3f && fabsf(delta[1] - want.y) < 2e-3f && fabsf(delta[2] - want.z) < 2e-3f && delta[a] == 0);
		}
		// The centre: the key itself follows the pointer, at its distance.
		const SEdHit centre = { eHitCentre, 0, 1, -1, 10 };
		CHECK(EdGizmoDrag(centre, vp, key, c[0], c[1], c[0] + 200, c[1] - 120, false, false, delta));
		CHECK(On(vp, V(key[0] + delta[0], key[1] + delta[1], key[2] + delta[2]), q) && fabsf(q[0] - c[0] - 200) < 0.05f && fabsf(q[1] - c[1] + 120) < 0.05f);
		const float forward = delta[0] * vp.view[2] + delta[1] * vp.view[6] + delta[2] * vp.view[10];
		CHECK(fabsf(forward) < 1e-4f);
	}
	// Places without sense: above the horizon of a plane, past the end of an axis, no handle at all.
	float delta[3] = { 7, 7, 7 };
	const float key[3] = { 0, 0, 0 };
	const SEdHit ground = { eHitPlane, 0, 1, 1, 10 }, none = { eHitNone, -1, -1, -1, 0 }, dot = { eHitKey, 0, 1, -1, 10 }, depth = { eHitAxis, 0, 1, 2, 10 };
	const SEdViewProj level = From(0, 2, -10, 10, 5);
	float c[2], end[2];
	CHECK(On(level, V(0, 0, 0), c) && On(level, V(0, 0, 100000), end));
	CHECK(!EdGizmoDrag(ground, level, key, c[0], c[1], c[0], 100, false, false, delta) && !EdGizmoDrag(ground, level, key, c[0], c[1], c[0], end[1] + 0.5f, false, false, delta));
	CHECK(!EdGizmoDrag(depth, level, key, c[0], c[1], end[0] - (c[0] - end[0]) * 0.5f, end[1] - (c[1] - end[1]) * 0.5f, false, false, delta));
	CHECK(!EdGizmoDrag(none, level, key, c[0], c[1], 0, 0, false, false, delta) && !EdGizmoDrag(dot, level, key, c[0], c[1], 0, 0, false, false, delta));
	CHECK(delta[0] == 7 && delta[1] == 7 && delta[2] == 7);
}

static void test_drag_through_the_project()
{
	// As the shell does it: the whole delta on the copy from the press. The way back leads to the start exactly.
	SEdProject p; SEdSelection sel;
	Scene(p, sel);
	sel.keys.push_back(2);
	const SEdProject before = p;
	const SEdViewProj vp = From(-4, 5, -9, 24, 27);
	float at[3], c[2], delta[3];
	CHECK(EdGizmoPosition(p, sel, at) && On(vp, V(at[0], at[1], at[2]), c));
	const SEdHit hit = At(p, sel, vp, c[0] + 3, c[1]);
	CHECK(hit.kind == eHitCentre);
	const float* a; const float* b;
	for (int i = 0; i <= 20; ++i)
	{
		const float way = (float)(i < 10 ? i : 20 - i) * 30;
		CHECK(EdGizmoDrag(hit, vp, at, c[0] + 3, c[1], c[0] + 3 + way, c[1] - way, false, false, delta));
		p = before;
		EdKeyMove(p, sel, delta);
		a = p.shots[0].path.key[1].pos; b = p.shots[0].path.key[2].pos;
		float q[2];
		CHECK(On(vp, V(a[0], a[1], a[2]), q) && fabsf(q[0] - c[0] - way) < 0.1f && fabsf(q[1] - c[1] + way) < 0.1f);
		CHECK(fabsf((b[0] - a[0]) - 8) < 1e-4f && fabsf((b[1] - a[1]) - 1) < 1e-4f && fabsf((b[2] - a[2]) - 3) < 1e-4f);      // all move alike
	}
	std::string x, y;
	CHECK(EdProjectWrite(p, x) && EdProjectWrite(before, y) && x == y);
}

static void test_world_lists()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdProject p; SEdSelection sel;
	Scene(p, sel);
	Place(p, sel, 900 * kSecond, 0, 1, 0);                       // a shot on the second level (T with a selection extends the shot, so select none)
	p.shots[0].path.key.pop_back(); p.shots[0].t_out = 104 * kSecond;
	sel = SEdSelection();
	Place(p, sel, 900 * kSecond, 0, 1, 0); Place(p, sel, 903 * kSecond, 5, 1, 0);
	CHECK(p.shots.size() == 2);
	std::vector<SEdShotShown> shown;
	EdShotsShown(p, SEdSelection(), m, 103 * kSecond, shown); CHECK(shown.size() == 2 && shown[0] && !shown[1]);
	EdShotsShown(p, SEdSelection(), m, 1701 * kSecond, shown); CHECK(!shown[0] && shown[1]);          // the same level behind the gap
	EdShotsShown(p, SEdSelection(), m, 10 * kSecond, shown); CHECK(!shown[0] && !shown[1]);

	SEdState s = {};
	EdViewDefaults(s.view);
	s.play.t_us = 103 * kSecond; s.view.active = eViewFree;
	Select(s.sel, 0, 1);
	const SEdViewProj vp = From(-6, 7, -16, 20, 22);
	const SEdHit none = { eHitNone, -1, -1, -1, 0 };
	CWorldDrawList depth, see;
	EdWorldDraw(s, p, m, vp, none, depth, see);
	CHECK(!depth.Tris(false).empty() && depth.Tris(true).empty() && see.Tris(false).empty() && !see.Tris(true).empty());      // each list has its one pass
	const size_t all = depth.VertexCount() + see.VertexCount();
	CHECK(all < 40000);                                          // the budget of the TAS editor's trail
	const ui::Color path = ui::kCatMacro, faint = ui::WithAlpha(path, 0.35f);
	CHECK(depth.CountColor(false, path) > 100 && see.CountColor(true, faint) == depth.CountColor(false, path) && see.CountColor(true, ui::kAccent) > 0 && depth.CountColor(false, ui::kAccent) == 0);
	// One tick for every whole second between the first and the last key: 1, 2 and 3 s of film at speed 1.
	const ui::Color tick = ui::WithAlpha(ui::Mix(path, ui::kWhite, 0.55f), 1);
	CHECK(depth.CountColor(false, tick) == 3 * 6);
	const SSpeedKey slow = { 0, 0.5f };
	p.speed.push_back(slow);                                     // half speed: twice as much film
	depth.Clear(); see.Clear();
	EdWorldDraw(s, p, m, vp, none, depth, see);
	CHECK(depth.CountColor(false, tick) == 7 * 6);
	p.speed.clear();

	const SEdHit hot = { eHitAxis, 0, 1, 0, 10 };
	CWorldDrawList depth2, see2;
	EdWorldDraw(s, p, m, vp, hot, depth2, see2);
	const ui::Color red = 0xFFFF4D5E, light = ui::Mix(red, ui::kWhite, 0.45f);
	CHECK(see.CountColor(true, light) == 0 && see2.CountColor(true, light) > 0 && see2.CountColor(true, red) < see.CountColor(true, red));

	s.view.active = eViewPath; s.play.playing = true;            // a shot plays: nothing in the picture
	depth.Clear(); see.Clear();
	EdWorldDraw(s, p, m, vp, none, depth, see);
	CHECK(depth.VertexCount() == 0 && see.VertexCount() == 0);
	s.play.playing = false;
	s.play.t_us = 10 * kSecond;                                  // the menu: no trail, no path
	EdWorldDraw(s, p, m, vp, none, depth, see);
	CHECK(depth.VertexCount() == 0 && see.VertexCount() == 0);

	// From inside the path and from everywhere else: finite numbers, nothing huge at the eye.
	s.play.t_us = 103 * kSecond; s.view.active = eViewFree;
	for (int i = 0; i < 300; ++i)
	{
		SEdCamOut cam;
		EdCamShot(p.shots[0], m, (100 * kSecond) + i * 14000, cam);
		SEdViewProj in;
		cam.fov_y_deg = 50;
		EdViewProjOf(cam, 1920, 1080, 0.2f, 1000, in);
		depth.Clear(); see.Clear();
		EdWorldDraw(s, p, m, in, none, depth, see);
		for (int l = 0; l < 2; ++l)
		{
			const std::vector<SWorldVertex>& t = l ? see.Tris(true) : depth.Tris(false);
			bool ok = true;
			for (size_t k = 0; k < t.size(); ++k) ok = ok && fabsf(t[k].x) < 60 && fabsf(t[k].y) < 60 && fabsf(t[k].z) < 60;
			CHECK(ok);
		}
	}
}

static size_t Vertices(const SEdState& s, const SEdProject& p, const IEdModel& m, const SEdViewProj& vp, bool see, ui::Color c, SEdHit hover = SEdHit())
{
	CWorldDrawList depth, top;
	EdWorldDraw(s, p, m, vp, hover, depth, top);
	return see ? top.CountColor(true, c) : depth.CountColor(false, c);
}

// One count for each part of the world drawing that has a colour of its own.
static void test_world_parts()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdProject p; SEdSelection sel;
	Scene(p, sel);
	SEdState s = {};
	EdViewDefaults(s.view);
	s.play.t_us = 110 * kSecond; s.view.active = eViewFree;          // behind the shot: no camera at the playhead
	s.sel = sel;
	const SEdViewProj vp = From(-6, 7, -16, 20, 22);

	// A frustum of every key that is not selected: eight lines and the wedge. The selected one is half as strong under its handle.
	const ui::Color plain = ui::WithAlpha(ui::Mix(ui::kCatMacro, ui::kWhite, 0.25f), 0.9f), half = ui::WithAlpha(ui::kAccent, 0.5f);
	CHECK(Vertices(s, p, m, vp, false, plain) == 2 * (8 * 6 + 3) && Vertices(s, p, m, vp, true, half) > 50);
	s.sel.keys.push_back(2);
	CHECK(Vertices(s, p, m, vp, false, plain) == 8 * 6 + 3 && Vertices(s, p, m, vp, true, half) > 50 && Vertices(s, p, m, vp, true, ui::kAccent) > 50);
	s.sel.keys.pop_back();

	// Keys that stand on each other: one frustum, but always that of the selected key.
	SEdProject crowd = p;
	for (int i = 0; i < 30; ++i) { SCamKey k = crowd.shots[0].path.key.back(); k.t_us += 100000; k.pos[0] += 0.02f; crowd.shots[0].path.key.push_back(k); }
	CHECK(Vertices(s, crowd, m, vp, false, plain) < 5 * (8 * 6 + 3));
	Select(s.sel, 0, 20);
	CHECK(Vertices(s, crowd, m, vp, true, half) > 50);
	s.sel = sel;

	// The look-at line in dashes; its ring only for the selected key.
	const ui::Color strong = ui::kCatLook, weak = ui::WithAlpha(ui::kCatLook, 0.6f);
	CHECK(Vertices(s, p, m, vp, false, strong) == 0 && Vertices(s, p, m, vp, false, weak) == 0);
	p.shots[0].path.key[1].look_kind = eLookPoint; p.shots[0].path.key[1].look_weight = 1; p.shots[0].path.key[1].look_point[0] = 3;
	const size_t with_ring = Vertices(s, p, m, vp, false, strong);
	CHECK(with_ring > 0 && Vertices(s, p, m, vp, false, weak) == 0);
	Select(s.sel, 0, 2);
	const size_t line_only = Vertices(s, p, m, vp, false, weak);
	CHECK(line_only > 0 && line_only % 6 == 0 && with_ring >= line_only + 24 * 6);
	p.shots[0].path.key[1].look_kind = eLookNone;
	s.sel = sel;

	// Seen along Z that arrow is dim; seen from the side no part is.
	const ui::Color blue = 0xFF4D8DFF, dim = ui::WithAlpha(blue, 0.25f);
	CHECK(Vertices(s, p, m, From(0, 0, -10, 0, 0), true, dim) > 0 && Vertices(s, p, m, vp, true, dim) == 0);

	// The camera at the playhead: white, only while the shot lasts, and not over a selected key that stands there.
	CHECK(Vertices(s, p, m, vp, true, ui::kWhite) == 0);
	s.play.t_us = 103 * kSecond;
	CHECK(Vertices(s, p, m, vp, true, ui::kWhite) > 50);
	s.play.t_us = 102 * kSecond;
	CHECK(Vertices(s, p, m, vp, true, ui::kWhite) == 0);
	s.sel = SEdSelection();
	CHECK(Vertices(s, p, m, vp, true, ui::kWhite) > 50);
	// Beside the selected key, a frame after it, it would lie over the handle: there it is a quarter as strong.
	const ui::Color quarter = ui::WithAlpha(ui::kWhite, 0.25f);
	s.play.t_us = 102 * kSecond + 16667;
	CHECK(Vertices(s, p, m, vp, true, ui::kWhite) > 50 && Vertices(s, p, m, vp, true, quarter) == 0);       // nothing selected: no handle
	s.sel = sel;
	CHECK(Vertices(s, p, m, vp, true, ui::kWhite) == 0 && Vertices(s, p, m, vp, true, quarter) > 50);
	s.play.t_us = 103 * kSecond + kSecond / 2;
	CHECK(Vertices(s, p, m, vp, true, ui::kWhite) > 50 && Vertices(s, p, m, vp, true, quarter) == 0);
}

struct SJump : CFakeModel                                        // at 103 s the actor is somewhere else
{
	bool Actor(int64_t t_us, SEdActor& out) const override { const bool ok = CFakeModel::Actor(t_us, out); if (t_us >= 103 * kSecond) out.pos[0] += 30; return ok; }
};
struct SStep : CFakeModel
{
	bool Actor(int64_t t_us, SEdActor& out) const override { const bool ok = CFakeModel::Actor(t_us, out); if (t_us >= 103 * kSecond) out.pos[0] += 0.3f; return ok; }
	bool ActorCut(int64_t t0, int64_t t1) const override { return t0 < 103 * kSecond && t1 >= 103 * kSecond; }
};
static void test_trail()
{
	// 10 s to both sides at ten places a second, one band between two places. Nothing over a teleport.
	SJump jump;
	CFakeModel plain;
	SStep step;                                                  // a teleport of 0.3 m, which only the recording knows
	CFakeModel* const models[3] = { &plain, &jump, &step };
	for (int i = 0; i < 3; ++i)
	{
		models[i]->Show(100 * kSecond); while (models[i]->Busy(0)) {}
		SEdState s = {};
		EdViewDefaults(s.view);
		s.play.t_us = 102 * kSecond;
		CWorldDrawList depth, see;
		const SEdHit none = SEdHit();
		EdWorldDraw(s, EdProjectDefault(), *models[i], From(0, 60, -60, 0, 45), none, depth, see);
		CHECK(depth.VertexCount() == 0);                         // off until the user asks for it
		s.trail = true;
		EdWorldDraw(s, EdProjectDefault(), *models[i], From(0, 60, -60, 0, 45), none, depth, see);
		CHECK(depth.VertexCount() == (i ? 199u : 200u) * 6 && see.VertexCount() == 0);
		float longest = 0;
		const std::vector<SWorldVertex>& t = depth.Tris(false);
		for (size_t k = 0; k + 1 < t.size(); k += 3) longest = std::max(longest, fabsf(t[k].x - t[k + 1].x));
		CHECK(longest < 2);
	}
}

static void test_key_places_and_the_end()
{
	SEdProject p; SEdSelection sel;
	Scene(p, sel);
	const SEdViewProj vp = From(-4, 5, -14, 24, 22);
	std::vector<SEdShotShown> shown(1, 1);
	std::vector<SEdKeyPlace> places(9);
	EdKeyPlaces(p, SEdSelection(), vp, shown, places);
	CHECK(places.size() == 3);
	for (size_t i = 0; i < places.size(); ++i)
	{
		float q[2];
		const float* at = p.shots[0].path.key[i].pos;
		CHECK(On(vp, V(at[0], at[1], at[2]), q) && places[i].shot == 0 && places[i].key == (int)i && fabsf(places[i].x - q[0]) < 0.01f && fabsf(places[i].y - q[1]) < 0.01f);
		CHECK(At(p, SEdSelection(), vp, places[i].x, places[i].y).key == (int)i && fabsf(At(p, SEdSelection(), vp, places[i].x, places[i].y).depth - places[i].depth) < 1e-3f);
	}
	EdKeyPlaces(p, SEdSelection(), From(0, 0, -5, 180, 0), shown, places); CHECK(places.empty());           // behind the camera
	// Before the camera but beside the picture: no place.
	const SEdViewProj narrow = From(-4, 5, -14, 24, 22, 8);
	int beside = 0;
	for (int k = 0; k < 3; ++k)
	{
		float q[2];
		const float* at = p.shots[0].path.key[k].pos;
		beside += On(narrow, V(at[0], at[1], at[2]), q) && (q[0] < 0 || q[1] < 0 || q[0] >= 1920 || q[1] >= 1080);
	}
	EdKeyPlaces(p, SEdSelection(), narrow, shown, places);
	CHECK(beside > 0 && places.size() == 3 - (size_t)beside);
	for (size_t i = 0; i < places.size(); ++i) CHECK(places[i].x >= 0 && places[i].y >= 0 && places[i].x < 1920 && places[i].y < 1080);
	shown[0] = 0; EdKeyPlaces(p, SEdSelection(), vp, shown, places); CHECK(places.empty());
	shown.clear(); EdKeyPlaces(p, SEdSelection(), vp, shown, places); CHECK(places.empty());

	// A key at the very end of the take: its path is shown.
	CFakeModel m;
	p = EdProjectDefault(); sel = SEdSelection();
	Place(p, sel, m.info.length_us, 0, 0, 0);
	EdShotsShown(p, SEdSelection(), m, m.info.length_us, shown); CHECK(shown.size() == 1 && shown[0]);
	EdShotsShown(p, SEdSelection(), m, 1701 * kSecond, shown); CHECK(!shown[0]);
	p.shots[0].t_first = 812 * kSecond;                          // the end of a segment inside the take belongs to the next one, here a load
	EdShotsShown(p, SEdSelection(), m, 700 * kSecond, shown); CHECK(!shown[0]);
}

// From close by no step of the line is longer on the screen than about 20 pixels, so a bend has no corners.
static void test_path_from_close_by()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdProject p; SEdSelection sel = SEdSelection();
	p = EdProjectDefault();
	for (int i = 0; i < 4; ++i) Place(p, sel, 100 * kSecond + i * 400000, (float)i * 4, i % 2 ? 3.f : 0, (float)i);
	SEdState s = {};
	EdViewDefaults(s.view);
	s.play.t_us = 110 * kSecond;
	const SEdViewProj vp = From(5, 1.5f, -4, 0, 0);
	CWorldDrawList depth, see;
	const SEdHit none = SEdHit();
	EdWorldDraw(s, p, m, vp, none, depth, see);
	const std::vector<SWorldVertex>& t = depth.Tris(false);
	const ui::Color pale = ui::WithAlpha(ui::kCatMacro, ui::kWorldPaleAlpha);
	int steps = 0; float longest = 0;
	for (size_t k = 0; k + 5 < t.size(); k += 3)
	{
		if (t[k].color != pale || t[k + 3].color != pale || t[k + 5].color != pale || t[k].x != t[k + 3].x) continue;      // the two halves of a band
		float a[2], b[2];
		if (!On(vp, V(t[k].x, t[k].y, t[k].z), a) || !On(vp, V(t[k + 1].x, t[k + 1].y, t[k + 1].z), b)) continue;
		if (a[0] < 0 || a[0] > 1920 || a[1] < 0 || a[1] > 1080) continue;
		++steps; longest = std::max(longest, Pixels(a, b));
	}
	CHECK(steps > 40 && longest < 30);
}

// A path shot from t_in to t_out with one key at its start, at a place.
static SCamShot PathShot(int64_t t_in, int64_t t_out, float x, float y, float z)
{
	SCamShot shot = {};
	shot.kind = eShotPath; shot.view = EdThirdView(); shot.path = CamDefaultPath();
	shot.t_in = shot.t_first = t_in; shot.t_out = t_out;
	SCamKey key = CamDefaultKey();
	key.pos[0] = x; key.pos[1] = y; key.pos[2] = z;
	shot.path.key.push_back(key);
	return shot;
}
// The shown shots as a set of indices in order.
static std::string Shown(const SEdProject& p, const SEdSelection& sel, const IEdModel& m, int64_t t_us)
{
	std::vector<SEdShotShown> shown;
	EdShotsShown(p, sel, m, t_us, shown);
	CHECK(shown.size() == p.shots.size());
	std::string out;
	for (size_t i = 0; i < shown.size(); ++i)
		if (shown[i]) { char n[16]; sprintf_s(n, "%d ", (int)i); out += n; }
	return out;
}

// One level over a take that is long enough for shots that are far apart.
struct SOneLevel : CFakeModel
{
	SOneLevel() { segments.resize(4); segments.erase(segments.begin(), segments.begin() + 3); segments[0].t0_us = 0; segments[0].t1_us = info.length_us = 100000 * kSecond; }
};
// A shot with a key at both ends. Of one of 200 s: 2009 of the limit of 16384, so eight of them fit.
static SCamShot LongShot(int64_t t_in, int64_t t_out)
{
	SCamShot shot = PathShot(t_in, t_out, 0, 0, 10);
	SCamKey key = shot.path.key[0];
	key.t_us = t_out - t_in;
	shot.path.key.push_back(key);
	return shot;
}
// The numbers from first to before end, as Shown writes them.
static std::string Range(int first, int end)
{
	std::string out;
	for (int i = first; i < end; ++i) { char n[16]; sprintf_s(n, "%d ", i); out += n; }
	return out;
}

// The world shows every path of the level. Of a project that costs too much: those of the 4 last and 4 next points,
// of the shot at the playhead and of the selection, then the nearest.
static void test_shots_near_the_playhead()
{
	SOneLevel m;
	const SEdSelection none = SEdSelection();
	CHECK(kEdPointsNear == 4);
	// 30 cheap shots of 8 s, one every 10 s from 100 s on: all of them, wherever the playhead is.
	SEdProject p = EdProjectDefault();
	for (int i = 0; i < 30; ++i) p.shots.push_back(PathShot((100 + 10 * i) * kSecond, (108 + 10 * i) * kSecond, (float)i * 3, 0, 10));
	CHECK(Shown(p, none, m, 60 * kSecond) == Range(0, 30));
	CHECK(Shown(p, none, m, 254 * kSecond) == Range(0, 30));
	CHECK(Shown(p, none, m, 5000 * kSecond) == Range(0, 30));

	// 20 shots of 200 s, one every 500 s from 1000 s on.
	SEdProject big = EdProjectDefault();
	for (int i = 0; i < 20; ++i) big.shots.push_back(LongShot((1000 + 500 * i) * kSecond, (1200 + 500 * i) * kSecond));
	CHECK(Shown(big, none, m, 500 * kSecond) == Range(0, 8));                          // before all of them
	// Inside shot 10. The points make 8 to 12, then the nearest: of 7 and 13, equally far, both, then the later of 6 and 14.
	CHECK(Shown(big, none, m, 6100 * kSecond) == Range(7, 15));
	CHECK(Shown(big, none, m, 50000 * kSecond) == Range(12, 20));                      // after all of them
	// The selected shot is always there and counts towards the limit; one that is near takes no second place.
	SEdSelection sel = SEdSelection();
	sel.kind = eSelShot; sel.shot = 0;
	CHECK(Shown(big, sel, m, 6100 * kSecond) == "0 " + Range(7, 14));
	sel.kind = eSelKeys; sel.keys.assign(1, 0); sel.shot = 10;
	CHECK(Shown(big, sel, m, 6100 * kSecond) == Range(7, 15));
	sel.kind = eSelRange; sel.shot = 0;                                                // another kind of selection says nothing of a shot
	CHECK(Shown(big, sel, m, 6100 * kSecond) == Range(7, 15));

	// Over each other: of equals the one that begins last, then the higher index (as EdShotAt picks). The points of 0 to 3
	// and of 8 to 11 are kept: of the shots that begin and end together the last to the earlier side, the first to the later.
	SEdProject over = EdProjectDefault();
	for (int i = 0; i < 12; ++i) over.shots.push_back(LongShot(2000 * kSecond, 2200 * kSecond));
	CHECK(Shown(over, none, m, 2100 * kSecond) == Range(0, 4) + Range(8, 12));

	// The 4 last and 4 next points are there when their shots are farther away than many others. 20 shots lie over the
	// playhead with points 150 s away; one short shot 100 s before and one 100 s after hold nearer points. The nearest
	// come first and the first that does not fit ends the list, so the cheap shot far behind is not taken.
	SEdProject far_points = EdProjectDefault();
	const int64_t t = 5000 * kSecond;
	for (int i = 0; i < 20; ++i) far_points.shots.push_back(LongShot(t - (150 + i) * kSecond, t + (150 + i) * kSecond));
	far_points.shots.push_back(PathShot(t - 100 * kSecond, t - 95 * kSecond, 0, 0, 10));      // 20
	far_points.shots.push_back(PathShot(t + 100 * kSecond, t + 105 * kSecond, 0, 0, 10));      // 21
	far_points.shots.push_back(PathShot(t + 900 * kSecond, t + 905 * kSecond, 0, 0, 10));      // 22
	CHECK(Shown(far_points, none, m, t) == Range(0, 5) + "20 21 ");
	// All 4 of each side, though farther than the cheap shot behind. The last of them is that of a freeze shot: it begins
	// 500 s before the playhead, its path 370 s into it.
	for (int i = 1; i <= 3; ++i) far_points.shots.push_back(PathShot(t - (100 + 10 * i) * kSecond, t - (95 + 10 * i) * kSecond, 0, 0, 10));     // 23 to 25
	far_points.shots[25] = PathShot(t - 500 * kSecond, t - 499 * kSecond, 0, 0, 10);
	far_points.shots[25].kind = eShotFreeze; far_points.shots[25].t_first = 370 * kSecond;     // its point at t - 130
	for (int i = 1; i <= 3; ++i) far_points.shots.push_back(PathShot(t + (100 + 10 * i) * kSecond, t + (105 + 10 * i) * kSecond, 0, 0, 10));     // 26 to 28
	CHECK(Shown(far_points, none, m, t) == Range(0, 5) + "20 21 " + Range(23, 29));

	// The shot at the playhead is there, though its points are far and those of the others alone cost too much.
	SEdProject top = EdProjectDefault();
	for (int i = 1; i <= 4; ++i) top.shots.push_back(LongShot(t - (500 + 10 * i) * kSecond, t - 10 * i * kSecond));     // 0 to 3
	for (int i = 1; i <= 4; ++i) top.shots.push_back(LongShot(t + 10 * i * kSecond, t + (500 + 10 * i) * kSecond));     // 4 to 7
	top.shots.push_back(PathShot(t - 2000 * kSecond, t + 2000 * kSecond, 0, 0, 10));                                    // 8
	CHECK(EdShotAt(top, t) == 8 && Shown(top, none, m, t) == Range(0, 9));

	// The keys count: a shot of 8 s with 81 keys costs 405, so 40 of them fit.
	SEdProject keys = EdProjectDefault();
	SCamShot full = PathShot(100 * kSecond, 108 * kSecond, 0, 0, 10);
	for (int k = 1; k <= 80; ++k) { SCamKey key = full.path.key[0]; key.t_us = k * (kSecond / 10); full.path.key.push_back(key); }
	for (int i = 0; i < 100; ++i)
	{
		full.t_in = full.t_first = (100 + 10 * i) * kSecond; full.t_out = full.t_in + 8 * kSecond;
		keys.shots.push_back(full);
	}
	CHECK(Shown(keys, none, m, 50 * kSecond) == Range(0, 40));

	// Keys that look at what moves make the player read the take, 4 s of it each: of them no more than 200 are filled in,
	// wherever they lie. Far ones that cost little are shown.
	SEdProject look = EdProjectDefault();
	const auto add = [&look](int64_t from, int keys_n, int kind, float weight)
	{
		SCamShot shot = PathShot(from * kSecond, (from + 8) * kSecond, 0, 0, 10);
		shot.path.key[0].look_kind = kind; shot.path.key[0].look_weight = weight;
		for (int k = 1; k < keys_n; ++k) { SCamKey key = shot.path.key[0]; key.t_us = k * (kSecond / 10); shot.path.key.push_back(key); }
		look.shots.push_back(shot);
	};
	for (int i = 0; i < 14; ++i) add(1000 + 1000 * i, 1, i & 1 ? eLookActor : eLookPuppet, 0.5f);
	CHECK(Shown(look, none, m, 1000 * kSecond) == Range(0, 14));
	look.shots.clear();
	for (int i = 0; i < 30; ++i) add(1000 + 10 * i, 10, eLookActor, 1);      // 0 to 29
	add(5000, 10, eLookActor, 0);                                            // 30: looks at nothing
	add(5000, 10, eLookPoint, 1);                                            // 31: a point does not move
	add(5000, 10, eLookNone, 1);                                             // 32
	CHECK(Shown(look, none, m, 900 * kSecond) == Range(0, 20) + "30 31 32 ");
	// The selected shot is there and counts; those of the 4 last and next points are there whatever they hold.
	sel = SEdSelection(); sel.kind = eSelShot; sel.shot = 29;
	CHECK(Shown(look, sel, m, 900 * kSecond) == Range(0, 19) + "29 30 31 32 ");
	add(5100, 201, eLookActor, 1);                                           // 33: more than the limit alone
	sel.shot = 33;
	CHECK(Shown(look, sel, m, 900 * kSecond) == "0 30 31 32 33 ");           // 0 holds the 4 next points
	// Only the keys that look count: one among 10 in each of 30 shots is 30 reads, all are shown.
	look.shots.clear();
	for (int i = 0; i < 30; ++i) { add(1000 + 10 * i, 10, eLookNone, 1); look.shots.back().path.key[5].look_kind = eLookActor; }
	CHECK(Shown(look, none, m, 900 * kSecond) == Range(0, 30));

	// Shots of another level, without a path and without a key take no place, however near.
	CFakeModel two;
	two.Show(100 * kSecond); while (two.Busy(0)) {}
	SEdProject mixed = p;
	mixed.shots.push_back(PathShot(900 * kSecond, 908 * kSecond, 0, 0, 10));           // the second level
	SCamShot first = PathShot(500 * kSecond, 508 * kSecond, 0, 0, 10);
	first.kind = eShotFirst; first.path.key.clear();
	mixed.shots.push_back(first);
	SCamShot empty = PathShot(500 * kSecond, 508 * kSecond, 0, 0, 10);
	empty.path.key.clear();
	mixed.shots.push_back(empty);
	CHECK(Shown(mixed, none, two, 500 * kSecond) == Range(0, 30));
	sel = SEdSelection(); sel.kind = eSelShot; sel.shot = 30;                          // selected, but of another level
	CHECK(Shown(mixed, sel, two, 500 * kSecond) == Range(0, 30));

	// A shot that is not shown is not hit.
	p = EdProjectDefault();
	for (int i = 0; i < 10; ++i) p.shots.push_back(PathShot(((i < 8 ? 100 : 900) + 20 * i) * kSecond, ((i < 8 ? 105 : 905) + 20 * i) * kSecond, (float)i * 2 - 9, 3, 6));
	const SEdViewProj vp = From(0, 3, -12, 0, 0);
	std::vector<SEdShotShown> shown;
	EdShotsShown(p, none, two, 100 * kSecond, shown);
	CHECK(shown[7] && !shown[8] && !shown[9]);
	for (int i = 0; i < 10; ++i)
	{
		float q[2];
		CHECK(On(vp, V((float)i * 2 - 9, 3, 6), q));
		SEdHit h;
		EdGizmoHit(p, none, vp, q[0], q[1], 1, shown, h);
		CHECK(i < 8 ? h.kind == eHitKey && h.shot == i : h.kind == eHitNone);
	}
}

// A tutorial over a level: a sequence segment with the level's name, and the world goes on being shown.
struct STutorial : CFakeModel
{
	STutorial()
	{
		const SEdSegment level = segments[3];                // l01_escape, 53.5 to 812 s
		SEdSegment tutorial = level, after = level;
		segments[3].t1_us = tutorial.t0_us = 300 * kSecond;
		tutorial.kind = eSegSequence;
		tutorial.t1_us = after.t0_us = 400 * kSecond;
		segments.insert(segments.begin() + 4, tutorial);
		segments.insert(segments.begin() + 5, after);
	}
};
static void test_paths_in_sequences_and_held_pictures()
{
	STutorial m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	const SEdSelection none = SEdSelection();
	SEdProject p = EdProjectDefault();
	p.shots.push_back(PathShot(200 * kSecond, 250 * kSecond, -3, 1, 0));     // before the sequence
	p.shots.push_back(PathShot(320 * kSecond, 350 * kSecond, 0, 1, 0));      // begins inside it
	p.shots.push_back(PathShot(500 * kSecond, 550 * kSecond, 3, 1, 0));      // behind it
	const int64_t at[3] = { 220 * kSecond, 330 * kSecond, 520 * kSecond };
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	s.trail = true;
	for (int i = 0; i < 3; ++i)
	{
		CHECK(Shown(p, none, m, at[i]) == "0 1 2 ");
		s.play.t_us = at[i];
		CWorldDrawList depth, see;
		EdWorldDraw(s, p, m, From(0, 3, -12, 0, 5), SEdHit(), depth, see);
		SEdActor actor;
		CHECK(see.VertexCount() > 0 && m.Actor(at[i], actor));                 // the path, and the actor for the trail
	}
	CHECK(Shown(p, none, m, 30 * kSecond) == "");                            // the sequence of the menu has no level

	CFakeModel held;                                                         // the level still loads and shows the picture it came from
	held.held_from = 812 * kSecond; held.held_to = 820 * kSecond;
	CHECK(Shown(p, none, held, 815 * kSecond) == "0 1 2 ");
	CFakeModel plain;
	CHECK(Shown(p, none, plain, 815 * kSecond) == "");                       // a load that shows nothing of before
}

// The shown shots with the keys that are drawn of each: "shot:first-end ".
static std::string Points(const SEdProject& p, const SEdSelection& sel, const IEdModel& m, int64_t t_us)
{
	std::vector<SEdShotShown> shown;
	EdShotsShown(p, sel, m, t_us, shown);
	std::string out;
	for (size_t i = 0; i < shown.size(); ++i)
		if (shown[i])
		{
			char n[48];
			sprintf_s(n, "%d:%d-%d ", (int)i, shown[i].first, std::min(shown[i].end, (int)p.shots[i].path.key.size()));
			out += n;
		}
	return out;
}
// A path shot with count keys, 10 s and 2 m apart.
static SCamShot Keys(int64_t t_in, int count, float x, float y)
{
	SCamShot shot = PathShot(t_in, t_in + (count - 1) * 10 * kSecond, x, y, 6);
	shot.path.curve = eCurveLinear;
	for (int k = 1; k < count; ++k)
	{
		SCamKey key = shot.path.key[0];
		key.t_us = k * 10 * kSecond; key.pos[0] = x + 2.f * (float)k;
		shot.path.key.push_back(key);
	}
	return shot;
}

// srm_demos_shotpath_limit: so many points of all paths of the level, those nearest to the playhead.
static void test_point_limit()
{
	SOneLevel m;
	const SEdSelection none = SEdSelection();
	const int64_t t = 1000 * kSecond;
	SEdProject p = EdProjectDefault();
	p.shots.push_back(Keys(t, 10, -9, 3));                                   // points at 1000 to 1090 s
	p.shots.push_back(Keys(t + 200 * kSecond, 4, -3, 7));                    // at 1200 to 1230 s
	CHECK(EdProjectValid(p));
	const auto at = [&](int limit, int64_t seconds) { m.point_limit = limit; return Points(p, none, m, seconds * kSecond); };
	const std::string all = "0:0-10 1:0-4 ";
	CHECK(at(0, 500) == all && at(0, 1045) == all);
	// Before all points: the next ones have the whole limit. The shot at the playhead is shown without a point too.
	CHECK(at(1, 500) == "0:0-1 " && at(2, 500) == "0:0-2 " && at(3, 500) == "0:0-3 " && at(8, 500) == "0:0-8 ");
	CHECK(at(1, 1040) == "0:4-5 " && at(2, 1040) == "0:4-6 ");              // on a point: it is the last one
	CHECK(at(1, 1045) == "0:4-5 " && at(2, 1045) == "0:4-6 " && at(3, 1045) == "0:3-6 " && at(8, 1045) == "0:1-9 ");
	CHECK(at(8, 1005) == "0:0-8 ");                                          // one last point: the next ones get the rest
	CHECK(at(8, 1225) == "0:6-10 1:0-4 ");                                   // one next point
	CHECK(at(1, 5000) == "1:3-4 " && at(8, 5000) == "0:6-10 1:0-4 ");
	CHECK(at(14, 1045) == all && at(4096, 500) == all);
	// Over each other, and a freeze shot by the times of its path.
	SEdProject over = p;
	over.shots.push_back(Keys(t + 5 * kSecond, 3, -5, 5));                   // 1005 to 1025 s
	over.shots.push_back(Keys(t + 500 * kSecond, 2, -5, 1));
	over.shots[3].kind = eShotFreeze; over.shots[3].t_first = 100 * kSecond;  // its world at 1500 s, its points at 1600 and 1610 s
	CHECK(EdProjectValid(over));
	m.point_limit = 4;
	CHECK(Points(over, none, m, 1016 * kSecond) == "0:1-3 2:1-3 ");
	m.point_limit = 2;
	CHECK(Points(over, none, m, 1605 * kSecond) == "3:0-2 ");
	// Points of another level do not count.
	CFakeModel two;
	two.Show(100 * kSecond); while (two.Busy(0)) {}
	two.point_limit = 1;
	SEdProject mixed = EdProjectDefault();
	mixed.shots.push_back(Keys(100 * kSecond, 2, -9, 3));
	mixed.shots.push_back(Keys(900 * kSecond, 2, -9, 3));                    // the second level
	CHECK(Points(mixed, none, two, 500 * kSecond) == "0:1-2 ");
	// In a tutorial over a level and on a held picture.
	STutorial tutorial;
	tutorial.Show(100 * kSecond); while (tutorial.Busy(0)) {}
	tutorial.point_limit = 1;
	SEdProject seq = EdProjectDefault();
	seq.shots.push_back(PathShot(200 * kSecond, 250 * kSecond, -3, 1, 0));
	seq.shots.push_back(PathShot(320 * kSecond, 350 * kSecond, 0, 1, 0));
	seq.shots.push_back(PathShot(500 * kSecond, 550 * kSecond, 3, 1, 0));
	CHECK(Points(seq, none, tutorial, 330 * kSecond) == "1:0-1 ");
	CFakeModel held;
	held.held_from = 812 * kSecond; held.held_to = 820 * kSecond; held.point_limit = 1;
	CHECK(Points(seq, none, held, 815 * kSecond) == "2:0-1 ");

	// A selected shot gets no point for it; a selected key is drawn however far away, numbered, hit and has its handle.
	SEdSelection sel = SEdSelection();
	sel.kind = eSelShot; sel.shot = 0;
	m.point_limit = 1;
	CHECK(Points(p, sel, m, 5000 * kSecond) == "0:0-0 1:3-4 ");
	const SEdViewProj vp = From(0, 5, -12, 0, 0);
	std::vector<SEdShotShown> shown;
	std::vector<SEdKeyPlace> places;
	EdShotsShown(p, sel, m, 5000 * kSecond, shown);
	EdKeyPlaces(p, sel, vp, shown, places);
	CHECK(places.size() == 1 && places[0].shot == 1 && places[0].key == 3);
	sel.kind = eSelKeys; sel.keys.assign(1, 0); sel.keys.push_back(2);
	EdShotsShown(p, sel, m, 5000 * kSecond, shown);
	EdKeyPlaces(p, sel, vp, shown, places);
	CHECK(places.size() == 3 && places[0].shot == 0 && places[0].key == 0 && places[1].key == 2);
	const auto hit_at = [&](float x, float y, float z)
	{
		float q[2];
		CHECK(On(vp, V(x, y, z), q));
		SEdHit h;
		EdGizmoHit(p, sel, vp, q[0], q[1], 1, shown, h);
		return h;
	};
	CHECK(hit_at(-9, 3, 6).kind == eHitCentre);                              // the handle
	SEdHit h = hit_at(-5, 3, 6);
	CHECK(h.kind == eHitKey && h.shot == 0 && h.key == 2);
	CHECK(hit_at(-3, 3, 6).kind == eHitNone && hit_at(-2, 3, 6).kind == eHitNone);      // a hidden point, a hidden line
	CHECK(hit_at(-1, 7, 6).kind == eHitNone && hit_at(-2, 7, 6).kind == eHitNone);      // of the other shot too
	CHECK(hit_at(3, 7, 6).kind == eHitKey);

	// The line and the ticks go from the first shown point to the last one; what is not drawn cannot be hit.
	SEdProject one = EdProjectDefault();
	one.shots.push_back(Keys(t, 10, -9, 3));
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	s.play.t_us = t + 45 * kSecond;
	const auto extent = [&](int limit, float& lo, float& hi)
	{
		m.point_limit = limit;
		CWorldDrawList depth, see;
		EdWorldDraw(s, one, m, vp, SEdHit(), depth, see);
		lo = 1e9f; hi = -1e9f;
		for (int pass = 0; pass < 2; ++pass)
		{
			const std::vector<SWorldVertex>& a = depth.Tris(pass != 0); const std::vector<SWorldVertex>& b = see.Tris(pass != 0);
			for (size_t i = 0; i < a.size(); ++i) { lo = std::min(lo, a[i].x); hi = std::max(hi, a[i].x); }
			for (size_t i = 0; i < b.size(); ++i) { lo = std::min(lo, b[i].x); hi = std::max(hi, b[i].x); }
		}
		return depth.VertexCount() + see.VertexCount();
	};
	float lo, hi;
	const size_t two_points = extent(2, lo, hi);
	CHECK(fabsf(lo + 1) < 0.5f && fabsf(hi - 1) < 0.5f);                    // keys 4 and 5, at x -1 and 1
	const size_t one_point = extent(1, lo, hi);
	CHECK(one_point < two_points && fabsf(lo + 1) < 0.5f);
	const size_t every = extent(0, lo, hi);
	CHECK(extent(10, lo, hi) == every && lo < -8.5f && hi > 8.5f);
	m.point_limit = 2;
	EdShotsShown(one, none, m, s.play.t_us, shown);
	std::vector<SEdTickPlace> ticks;
	EdTickPlaces(one, vp, shown, ticks);
	CHECK(ticks.size() == 3 && ticks[0].seconds == 40 && ticks[2].seconds == 50);
	EdGizmoHit(one, none, vp, 0, 0, 1, shown, h);
	float q[2];
	CHECK(On(vp, V(0, 3, 6), q));
	EdGizmoHit(one, none, vp, q[0], q[1], 1, shown, h); CHECK(h.kind == eHitPath && h.t_us == t + 45 * kSecond);
	CHECK(On(vp, V(4, 3, 6), q));
	EdGizmoHit(one, none, vp, q[0], q[1], 1, shown, h); CHECK(h.kind == eHitNone);

	// The cost rule stays: of a huge project with a large limit the nearest, and always the 4 last and 4 next points.
	SEdProject big = EdProjectDefault();
	for (int i = 0; i < 20; ++i) big.shots.push_back(LongShot((1000 + 500 * i) * kSecond, (1200 + 500 * i) * kSecond));
	m.point_limit = 4096;
	CHECK(Shown(big, none, m, 6100 * kSecond) == Range(7, 15));
	// What is drawn of a shot counts: a limit of 24 draws 12 shots whole, which cost too much; 2 draws two points.
	m.point_limit = 24;
	CHECK(Shown(big, none, m, 6100 * kSecond) == Range(7, 15));
	m.point_limit = 2;
	CHECK(Points(big, none, m, 6100 * kSecond) == "10:0-2 ");
}

// The vertices of one colour. All of part's that lie between x0 and x1 are in whole's too.
static std::vector<SWorldVertex> Of(const CWorldDrawList& list, ui::Color c, float x0, float x1)
{
	std::vector<SWorldVertex> out;
	const std::vector<SWorldVertex>& t = list.Tris(false);
	for (size_t i = 0; i < t.size(); ++i) if (t[i].color == c && t[i].x > x0 && t[i].x < x1) out.push_back(t[i]);
	return out;
}
static bool Within(const std::vector<SWorldVertex>& part, const std::vector<SWorldVertex>& whole)
{
	for (size_t i = 0, j; i < part.size(); ++i)
	{
		for (j = 0; j < whole.size(); ++j)
			if (fabsf(part[i].x - whole[j].x) + fabsf(part[i].y - whole[j].y) + fabsf(part[i].z - whole[j].z) < 1e-4f) break;
		if (j == whole.size()) return false;
	}
	return !part.empty();
}
// What the limit leaves as it was, and what it counts.
static void test_point_limit_keeps()
{
	SOneLevel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	const SEdSelection none = SEdSelection();
	const int64_t t = 1000 * kSecond;
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	SEdViewProj vp = From(0, 5, -80, 0, 0);
	const auto draw = [&](const SEdProject& p, int limit, int64_t at, const SEdSelection& sel, const SEdHit& hover, CWorldDrawList& depth)
	{
		m.point_limit = limit; s.play.t_us = at; s.sel = sel;
		CWorldDrawList see;
		depth.Clear();
		EdWorldDraw(s, p, m, vp, hover, depth, see);
		return depth.VertexCount() + see.VertexCount();
	};

	// Ticks that are thinned stand where those of the whole path do.
	SEdProject one = EdProjectDefault();
	one.shots.push_back(Keys(t, 10, -9, 3));
	CWorldDrawList part, whole;
	const ui::Color tick = ui::WithAlpha(ui::Mix(ui::kCatMacro, ui::kWhite, 0.55f), ui::kWorldPaleAlpha);
	draw(one, 4, t + 45 * kSecond, none, SEdHit(), part);                   // keys 3 to 6
	draw(one, 0, t + 45 * kSecond, none, SEdHit(), whole);
	CHECK(Within(Of(part, tick, -100, 100), Of(whole, tick, -100, 100)));
	// The line between them too: its samples are those of the whole path, its step that of a path of 900 s.
	SEdProject grid = one;
	std::vector<SCamKey>& key = grid.shots[0].path.key;
	for (int k = 1; k < 10; ++k) { key[k].t_us = k * 1003700; key[k].pos[1] = k % 2 ? 4.f : 3.f; }
	key.push_back(key.back());
	key.back().t_us = 900 * kSecond; key.back().pos[0] = 200;
	grid.shots[0].path.curve = eCurveSmooth; grid.shots[0].t_out = t + 900 * kSecond;
	CHECK(EdProjectValid(grid));
	vp = From(0, 5, -12, 0, 0);
	const ui::Color line = ui::WithAlpha(ui::kCatMacro, ui::kWorldPaleAlpha);
	draw(grid, 4, t + 4500000, none, SEdHit(), part);
	draw(grid, 0, t + 4500000, none, SEdHit(), whole);
	CHECK(Within(Of(part, line, -2.5f, 2.5f), Of(whole, line, -100, 100)));
	CHECK(Of(part, line, -100, -3.15f).empty() && !Of(whole, line, -100, -3.15f).empty());      // it begins at key 3, x -3
	// The pointer on a key that is not drawn draws nothing, and one point has no tick label.
	SEdHit hover;
	hover.kind = eHitKey; hover.shot = 0; hover.key = 0;
	CHECK(draw(one, 2, t + 45 * kSecond, none, hover, part) == draw(one, 2, t + 45 * kSecond, none, SEdHit(), part));
	std::vector<SEdShotShown> shown;
	std::vector<SEdTickPlace> ticks;
	m.point_limit = 1;
	EdShotsShown(one, none, m, t + 45 * kSecond, shown);
	EdTickPlaces(one, vp, shown, ticks);
	CHECK(ticks.empty());
	// Keys that are not drawn crowd out none: of ten close ones the last looks as a single one there.
	SEdProject close = one, single = one;
	for (int k = 1; k < 10; ++k) close.shots[0].path.key[k].pos[0] = -9 + 0.01f * k;
	single.shots[0].path.key.resize(1); single.shots[0].path.key[0].pos[0] = -9 + 0.01f * 9;
	CHECK(draw(close, 1, t + 95 * kSecond, none, SEdHit(), part) == draw(single, 1, t + 95 * kSecond, none, SEdHit(), part));

	// The cost is that of what is drawn: two close points of each of 30 long paths with many keys.
	SEdProject dear = EdProjectDefault();
	for (int i = 0; i < 30; ++i)
	{
		SCamShot shot = LongShot(t + i, t + i + 400 * kSecond);
		for (int k = 199; k > 0; --k) { SCamKey near_ = shot.path.key[0]; near_.t_us = k * 100000; shot.path.key.insert(shot.path.key.begin() + 1, near_); }
		dear.shots.push_back(shot);
	}
	m.point_limit = 60;
	CHECK(Shown(dear, none, m, t - 1) == Range(0, 30));
	// So is the limit of the keys that look: 2 of each shot here, 10 of each after the last one.
	SEdProject looks = EdProjectDefault();
	for (int i = 0; i < 10; ++i)
	{
		SCamShot shot = LongShot(t + i, t + i + 60 * kSecond);
		shot.path.key[0].look_kind = eLookActor; shot.path.key[0].look_weight = 1;
		for (int k = 49; k > 0; --k) { SCamKey near_ = shot.path.key[0]; near_.t_us = k * 100000; shot.path.key.insert(shot.path.key.begin() + 1, near_); }
		shot.path.key.back() = shot.path.key[0]; shot.path.key.back().t_us = 60 * kSecond;
		looks.shots.push_back(shot);
	}
	m.point_limit = 20;
	CHECK(Shown(looks, none, m, t - 1) == Range(0, 10));
	m.point_limit = 100;
	CHECK(Shown(looks, none, m, t + 100 * kSecond) == Range(0, 10));
	// The 4 next points are there whatever they cost: four paths of 500 s cost more than the limit.
	SEdProject over = EdProjectDefault();
	for (int i = 0; i < 5; ++i) over.shots.push_back(LongShot(t + i, t + i + 500 * kSecond));
	m.point_limit = 10;
	CHECK(Shown(over, none, m, t - 1) == Range(0, 4));
	// The shot at the playhead without a shown point has its white camera.
	SEdProject late = EdProjectDefault();
	late.shots.push_back(Keys(t, 3, -9, 3));
	late.shots.push_back(Keys(t + 5 * kSecond, 3, -9, 5));
	late.shots[1].path.key[1].t_us = 15 * kSecond; late.shots[1].path.key[2].t_us = 30 * kSecond; late.shots[1].t_out = t + 35 * kSecond;
	m.point_limit = 1;
	CHECK(Points(late, none, m, t + 12 * kSecond) == "0:1-2 1:0-0 ");
	s.play.t_us = t + 12 * kSecond; s.sel = none;
	CHECK(Vertices(s, late, m, vp, true, ui::kWhite) > 50);

	// Selected keys beyond the N count for the limit of the keys that look: with them no more shots than with 0.
	SEdProject many = EdProjectDefault();
	for (int i = 0; i < 21; ++i)
	{
		SCamShot shot = Keys(t + (i ? 1000 + 100 * i : 50000) * kSecond, i ? 10 : 180, -9, 3);
		for (size_t k = 0; k < shot.path.key.size(); ++k) { shot.path.key[k].look_kind = eLookActor; shot.path.key[k].look_weight = 1; }
		many.shots.push_back(shot);
	}
	SEdSelection all = SEdSelection();
	all.kind = eSelKeys;
	for (int k = 0; k < 180; ++k) all.keys.push_back(k);
	m.point_limit = 0;
	const std::string at_0 = Shown(many, all, m, t + 2000 * kSecond);
	m.point_limit = 200;
	const std::string at_200 = Shown(many, all, m, t + 2000 * kSecond);
	CHECK(at_0.size() < Range(0, 21).size() && at_200 == at_0);
}

// Whether a list has a vertex of this colour within near of a place.
static bool Has(const CWorldDrawList& list, bool see, ui::Color c, const float at[3], float near)
{
	const std::vector<SWorldVertex>& t = list.Tris(see);
	for (size_t i = 0; i < t.size(); ++i)
		if (t[i].color == c && fabsf(t[i].x - at[0]) < near && fabsf(t[i].y - at[1]) < near && fabsf(t[i].z - at[2]) < near) return true;
	return false;
}

// Long shots that together want more vertices than there are: every shown one keeps its whole path, only coarser.
static void test_no_shot_vanishes()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	s.play.t_us = 250 * kSecond;
	const SEdViewProj vp = From(0, 19, -100, 0, 0);
	const SEdHit none = SEdHit();
	const int counts[2] = { 8, 20 };
	for (int round = 0; round < 2; ++round)
	{
		const int shots = counts[round];
		SEdProject p = EdProjectDefault();
		for (int i = 0; i < shots; ++i)
		{
			SCamShot shot = PathShot(200 * kSecond, 380 * kSecond, -30, (float)i * 2, 0);
			shot.path.curve = eCurveSmooth;
			for (int k = 1; k <= 60; ++k)
			{
				SCamKey key = CamDefaultKey();
				key.t_us = k * 3 * kSecond; key.pos[0] = k % 2 ? 30.f : -30.f; key.pos[1] = (float)i * 2; key.pos[2] = (float)k * 0.5f;
				shot.path.key.push_back(key);
			}
			p.shots.push_back(shot);
		}
		CHECK(EdProjectValid(p));
		for (int selected = 0; selected < 2; ++selected)
		{
			s.sel = SEdSelection();
			if (selected) { s.sel.kind = eSelShot; s.sel.shot = 0; }
			std::vector<SEdShotShown> shown;
			EdShotsShown(p, s.sel, m, s.play.t_us, shown);
			CWorldDrawList depth, see;
			EdWorldDraw(s, p, m, vp, none, depth, see);
			int count = 0, whole = 0;
			for (int i = 0; i < shots; ++i)
			{
				if (!shown[i]) continue;
				++count;
				const ui::Color c = ui::WithAlpha(selected && i == 0 ? ui::kCatMacro : ui::WithAlpha(ui::kCatMacro, ui::kWorldPaleAlpha), 0.35f);
				whole += Has(see, true, c, p.shots[i].path.key.front().pos, 0.6f) && Has(see, true, c, p.shots[i].path.key.back().pos, 0.6f);
			}
			const size_t n = depth.VertexCount() + see.VertexCount();
			printf("  %d long shots%s: %d shown, %d whole, %u vertices\n", shots, selected ? ", one selected" : "", count, whole, (unsigned)n);
			// 2045 each of the limit of 16384: 8 of the 20 fit, the selected one among those of the points.
			CHECK(count == (shots < 8 ? shots : 8) && whole == count && n <= kEdWorldVertices);
		}
	}
}

// One shot with more keys than there is room for: those near the playhead have their dots. Which keys are too crowded
// does not depend on the playhead.
static void test_keys_near_the_playhead()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	const int keys = kCamMaxKeys;                              // 4096, the most of one path
	const int64_t start = 60 * kSecond;
	SEdProject p = EdProjectDefault();
	SCamShot shot = PathShot(start, start + (keys - 1) * 100000LL, 0, 0, 0);
	shot.path.key.clear();
	for (int k = 0; k < keys; ++k)                              // pairs on a grid of 64 by 32; the second of a pair crowds the first
	{
		SCamKey key = CamDefaultKey();
		key.t_us = k * 100000LL;
		key.pos[0] = (float)(k / 2 % 64) * 1.2f + (k % 2 ? 0.03f : 0); key.pos[1] = (float)(k / 128) * 0.6f;
		shot.path.key.push_back(key);
	}
	p.shots.push_back(shot);
	CHECK(EdProjectValid(p));
	const SEdViewProj vp = From(38, 10, -62, 0, 0);
	const ui::Color dot = ui::WithAlpha(ui::kCatMacro, ui::kWorldPaleAlpha);
	const SEdHit none = SEdHit();
	for (int end = 0; end < 2; ++end)
	{
		s.play.t_us = start + (end ? keys - 40 : 40) * 100000LL;
		CWorldDrawList depth, see;
		EdWorldDraw(s, p, m, vp, none, depth, see);
		const size_t n = depth.VertexCount() + see.VertexCount();
		int near_first = 0, near_second = 0, far_first = 0;
		for (int k = 0; k < 400; ++k)
		{
			const int near_key = end ? keys - 1 - k : k, far_key = end ? k : keys - 1 - k;
			const float* at = shot.path.key[near_key].pos;
			(near_key % 2 ? near_second : near_first) += Has(see, true, dot, at, 0.01f);
			far_first += far_key % 2 == 0 && Has(see, true, dot, shot.path.key[far_key].pos, 0.01f);
		}
		printf("  playhead at the %s: %u vertices, dots of 200 near pairs %d, of their seconds %d, of 200 far pairs %d\n", end ? "end" : "start", (unsigned)n, near_first, near_second, far_first);
		CHECK(n <= kEdWorldVertices + 3000 && near_first == 200 && near_second == 0 && far_first == 0);
	}
	// The hovered key comes before all others, however far from the playhead.
	{
		s.play.t_us = start + (keys - 40) * 100000LL;
		SEdHit hover = SEdHit();
		hover.kind = eHitKey; hover.shot = 0; hover.key = 0;
		CWorldDrawList without_depth, without_see, depth, see;
		EdWorldDraw(s, p, m, vp, none, without_depth, without_see);
		EdWorldDraw(s, p, m, vp, hover, depth, see);
		// The dot of a hovered key is larger and of another strength, so it is looked for by its place alone.
		const auto around = [](const CWorldDrawList& list, const float at[3])
		{
			int n = 0;
			const std::vector<SWorldVertex>& v = list.Tris(true);
			for (size_t i = 0; i < v.size(); ++i)
				n += fabsf(v[i].x - at[0]) < 0.3f && fabsf(v[i].y - at[1]) < 0.3f && fabsf(v[i].z - at[2]) < 0.3f;
			return n;
		};
		const int before = around(without_see, shot.path.key[0].pos), after = around(see, shot.path.key[0].pos);
		printf("  hovered far key: %d vertices around it, %d without the pointer\n", after, before);
		CHECK(after > before);
	}
	// Selected keys go last, however far from the playhead.
	s.sel.kind = eSelKeys; s.sel.shot = 0; s.sel.keys.assign(1, 0);
	s.play.t_us = start + (keys - 40) * 100000LL;
	CWorldDrawList depth, see;
	EdWorldDraw(s, p, m, vp, none, depth, see);
	CHECK(Has(see, true, ui::kAccent, shot.path.key[0].pos, 0.01f));
	// With all keys selected it is again the playhead that says which of them stay.
	s.sel.keys.clear();
	for (int k = 0; k < keys; ++k) s.sel.keys.push_back(k);
	CWorldDrawList all_depth, all_see;
	EdWorldDraw(s, p, m, vp, none, all_depth, all_see);
	int near_dots = 0, far_dots = 0;
	for (int k = 0; k < 400; k += 2)
	{
		near_dots += Has(all_see, true, ui::kAccent, shot.path.key[keys - 2 - k].pos, 0.0001f);
		far_dots += Has(all_see, true, ui::kAccent, shot.path.key[k].pos, 0.0001f);
	}
	printf("  all selected, playhead at the end: dots of 200 near pairs %d, of 200 far pairs %d\n", near_dots, far_dots);
	CHECK(near_dots == 200 && far_dots == 0);
}

static bool Same(const std::vector<SWorldVertex>& a, const std::vector<SWorldVertex>& b)
{
	return a.size() == b.size() && (a.empty() || !memcmp(&a[0], &b[0], a.size() * sizeof(a[0])));
}

// Which keys come first when they do not all fit says nothing of how they lie on each other: the lists are painted
// without a depth write, so the order of the vertices is seen. With room for all, the playhead changes nothing.
static void test_keys_keep_their_order()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	SEdProject p = EdProjectDefault();
	SCamShot shot = PathShot(200 * kSecond, 260 * kSecond, 0, 0, 0);
	for (int k = 1; k < 13; ++k)
	{
		SCamKey key = CamDefaultKey();
		key.t_us = k * 5 * kSecond; key.pos[0] = (float)k * 0.06f;              // they lie over each other
		shot.path.key.push_back(key);
	}
	p.shots.push_back(shot);
	CHECK(EdProjectValid(p));
	s.sel.kind = eSelKeys; s.sel.shot = 0; s.sel.keys.push_back(3); s.sel.keys.push_back(4);
	SEdHit hover = SEdHit();
	hover.kind = eHitKey; hover.shot = 0; hover.key = 6;
	const SEdViewProj vp = From(0.4f, 1, -8, 0, 5);
	CWorldDrawList depth[2], see[2];
	for (int i = 0; i < 2; ++i)
	{
		s.play.t_us = (i ? 300 : 150) * kSecond;               // before and after the shot: no white camera
		EdWorldDraw(s, p, m, vp, hover, depth[i], see[i]);
	}
	CHECK(see[0].VertexCount() > 0);
	CHECK(Same(depth[0].Tris(false), depth[1].Tris(false)) && Same(see[0].Tris(true), see[1].Tris(true)));
}

// A long shot that runs at the playhead is near, whenever it began.
static void test_long_shot_at_the_playhead()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdProject p = EdProjectDefault();
	p.shots.push_back(PathShot(100 * kSecond, 400 * kSecond, 0, 0, 10));
	// Nine short shots whose second key is 200 s later: 2009 each, so the limit holds eight. Their points make 1 to 4 and
	// 6 to 9. Shot 0 runs at the playhead and comes before 5, which ended 25 s ago.
	for (int i = 0; i < 9; ++i)
	{
		SCamShot shot = PathShot((305 + 9 * i) * kSecond, (310 + 9 * i) * kSecond, 0, 0, 10);
		SCamKey key = shot.path.key[0];
		key.t_us = 200 * kSecond;
		shot.path.key.push_back(key);
		p.shots.push_back(shot);
	}
	CHECK(Shown(p, SEdSelection(), m, 380 * kSecond) == "0 1 2 3 4 6 7 8 9 ");
}

// The keys of a freeze shot stand on film time after t_in.
static void test_freeze_keys_near_the_playhead()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	const int keys = kCamMaxKeys;
	SEdProject p = EdProjectDefault();
	SCamShot shot = PathShot(300 * kSecond, 300 * kSecond, 0, 0, 0);
	shot.kind = eShotFreeze; shot.t_first = 0;
	shot.path.key.clear();
	for (int k = 0; k < keys; ++k)
	{
		SCamKey key = CamDefaultKey();
		key.t_us = k * 100000LL;
		key.pos[0] = (float)(k % 64) * 1.2f; key.pos[1] = (float)(k / 64) * 0.6f;
		shot.path.key.push_back(key);
	}
	p.shots.push_back(shot);
	CHECK(EdProjectValid(p));
	s.play.t_us = 300 * kSecond;                              // the still frame: its first keys are the near ones
	CWorldDrawList depth, see;
	EdWorldDraw(s, p, m, From(38, 20, -90, 0, 0), SEdHit(), depth, see);
	const ui::Color dot = ui::WithAlpha(ui::kCatMacro, ui::kWorldPaleAlpha);
	int first = 0, last = 0;
	for (int k = 0; k < 400; ++k)
	{
		first += Has(see, true, dot, shot.path.key[k].pos, 0.0001f);
		last += Has(see, true, dot, shot.path.key[keys - 1 - k].pos, 0.0001f);
	}
	printf("  freeze shot: dots of the first 400 keys %d, of the last 400 %d\n", first, last);
	CHECK(first == 400 && last == 0);
}

// Where the first vertex of this colour stands at a place; the end of the list: none.
static size_t Where(const CWorldDrawList& list, ui::Color c, const float at[3])
{
	const std::vector<SWorldVertex>& t = list.Tris(true);
	for (size_t i = 0; i < t.size(); ++i)
		if (t[i].color == c && t[i].x == at[0] && t[i].y == at[1] && t[i].z == at[2]) return i;
	return t.size();
}

// Of two shots the nearer in time lies on the farther, whatever their place in the project; the selected one lies on both.
static void test_shots_lie_by_nearness()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	s.play.t_us = 150 * kSecond;
	const ui::Color pale = ui::WithAlpha(ui::kCatMacro, ui::kWorldPaleAlpha);
	for (int swapped = 0; swapped < 2; ++swapped)
	{
		SEdProject p = EdProjectDefault();
		p.shots.push_back(PathShot(200 * kSecond, 210 * kSecond, 0, 0, 0));
		p.shots.push_back(PathShot(400 * kSecond, 410 * kSecond, 0.1f, 0, 0));
		if (swapped) std::swap(p.shots[0], p.shots[1]);
		const int near_shot = swapped, far_shot = 1 - swapped;
		s.sel = SEdSelection();
		CWorldDrawList depth, see;
		EdWorldDraw(s, p, m, From(0, 1, -8, 0, 5), SEdHit(), depth, see);
		const size_t n = Where(see, pale, p.shots[near_shot].path.key[0].pos), f = Where(see, pale, p.shots[far_shot].path.key[0].pos);
		CHECK(f < n && n < see.Tris(true).size());
		s.sel.kind = eSelShot; s.sel.shot = far_shot;
		depth.Clear(); see.Clear();
		EdWorldDraw(s, p, m, From(0, 1, -8, 0, 5), SEdHit(), depth, see);
		const size_t picked = Where(see, ui::kCatMacro, p.shots[far_shot].path.key[0].pos), other = Where(see, pale, p.shots[near_shot].path.key[0].pos);
		CHECK(other < picked && picked < see.Tris(true).size());
	}
}

// The largest project: the lists stay within their limit, whatever is on the screen and selected.
static void test_world_limit()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdState s = {};
	EdViewDefaults(s.view);
	s.play.t_us = 100 * kSecond;
	for (int round = 0; round < 3; ++round)
	{
		SEdProject p = EdProjectDefault();
		const int shots = round == 0 ? kEdMaxShots : 2, keys = kEdMaxKeys / shots;
		for (int i = 0; i < shots; ++i)
		{
			SCamShot shot = {};
			shot.kind = eShotPath; shot.view = EdThirdView(); shot.path = CamDefaultPath();
			shot.t_in = shot.t_first = 60 * kSecond; shot.t_out = shot.t_in + (keys - 1) * 100000LL;
			for (int k = 0; k < keys; ++k)
			{
				SCamKey key = CamDefaultKey();
				const float a = (float)(i * keys + k) * 2.4f, r = 1 + 0.0035f * (float)(i * keys + k);          // all over the picture
				key.t_us = k * 100000LL; key.pos[0] = r * cosf(a); key.pos[1] = r * sinf(a); key.pos[2] = (float)(k % 7);
				key.look_kind = eLookPoint; key.look_weight = 1;
				shot.path.key.push_back(key);
			}
			p.shots.push_back(shot);
		}
		CHECK(EdProjectValid(p));
		s.sel = SEdSelection();
		if (round == 2) { s.sel.kind = eSelKeys; s.sel.shot = 1; for (int k = 0; k < keys; ++k) s.sel.keys.push_back(k); }
		CWorldDrawList depth, see;
		const SEdHit none = SEdHit();
		EdWorldDraw(s, p, m, From(0, 0, -50, 0, 0), none, depth, see);
		const size_t n = depth.VertexCount() + see.VertexCount();
		printf("  %d shots of %d keys%s: %u vertices\n", shots, keys, round == 2 ? ", all of one selected" : "", (unsigned)n);
		CHECK(n > 1000 && n < kEdWorldVertices + 3000);
		if (round == 2) CHECK(see.CountColor(true, ui::kAccent) > 0);       // the other shot leaves room for the selected one
	}
}

// The triangles of both lists, sorted, without the white of the camera at the playhead.
static std::vector<std::string> Triangles(const CWorldDrawList& depth, const CWorldDrawList& see)
{
	std::vector<std::string> out;
	for (int pass = 0; pass < 2; ++pass)
	{
		const std::vector<SWorldVertex>& t = pass ? see.Tris(true) : depth.Tris(false);
		for (size_t i = 0; i + 2 < t.size(); i += 3)
			if ((t[i].color & 0xFFFFFF) != 0xFFFFFF) out.push_back(std::string(1, (char)('0' + pass)) + std::string((const char*)&t[i], 3 * sizeof(t[0])));
	}
	std::sort(out.begin(), out.end());
	return out;
}
// What one shot of a project draws when it has the budget to itself.
static std::vector<std::string> Alone(const SEdState& s, const SEdProject& p, int shot, const IEdModel& m, const SEdViewProj& vp, const SEdHit& hover = SEdHit())
{
	SEdProject one = EdProjectDefault();
	one.shots.push_back(p.shots[shot]);
	SEdState own = s;
	own.sel = SEdSelection();
	if ((s.sel.kind == eSelShot || s.sel.kind == eSelKeys) && s.sel.shot == shot) { own.sel = s.sel; own.sel.shot = 0; }
	CWorldDrawList depth, see;
	SEdHit over = SEdHit();
	if (hover.kind == eHitKey && hover.shot == shot) { over = hover; over.shot = 0; }
	EdWorldDraw(own, one, m, vp, over, depth, see);
	return Triangles(depth, see);
}

// Makes the camera of a key look at a point.
static void LookAt(SCamKey& key, float x, float y, float z)
{
	key.look_kind = eLookPoint; key.look_weight = 1;
	key.look_point[0] = x; key.look_point[1] = y; key.look_point[2] = z;
}

// One shot that needs much and seven that need little, all of which fit together: each is drawn as if it had the budget to
// itself. What the light ones do not use is not lost, though the far shot is drawn before them.
static void test_uneven_shots_that_fit()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	// Places on a way that bends at random, one a quarter second.
	std::vector<SVec> way;
	unsigned seed = 7;
	const auto random = [&seed]() { seed = seed * 1664525u + 1013904223u; return (float)(seed >> 8) / 16777216.f; };
	float x = 0, z = 0, a = 0;
	for (int i = 0; i <= 740; ++i)
	{
		way.push_back(V(x, 1.6f + sinf((float)i * 0.2f), z));
		a += (random() - 0.5f) * 1.6f;
		if (x * x + z * z > 100 * 100) a = atan2f(-z, -x) + (random() - 0.5f);
		x += cosf(a) * 6; z += sinf(a) * 6;
	}
	SEdProject p = EdProjectDefault();
	SCamShot far_shot = PathShot(60 * kSecond, 240 * kSecond, 0, 0, 0);
	far_shot.path.curve = eCurveSmooth; far_shot.path.key.clear();
	for (int k = 0; k < 121; ++k)
	{
		const SVec& at = way[(k * 180 / 120) * 4 % 740];
		const float f = (float)k * 1.5f;
		SCamKey key = CamDefaultKey();
		key.t_us = (int64_t)(f * 1000) * 1000;
		key.pos[0] = at.x + 3 * sinf(f * 2.f); key.pos[1] = at.y + 1; key.pos[2] = at.z + 3 * cosf(f * 1.7f);
		far_shot.path.key.push_back(key);
	}
	p.shots.push_back(far_shot);
	for (int i = 0; i < 7; ++i)
	{
		SCamShot light = PathShot((300 + i * 10) * kSecond, (308 + i * 10) * kSecond, 0, 0, 0);
		light.path.key.clear();
		for (int k = 0; k < 4; ++k)
		{
			const SVec& at = way[i * 60 + k * 8];
			SCamKey key = CamDefaultKey();
			key.t_us = k * 2 * kSecond; key.pos[0] = at.x; key.pos[1] = at.y + 2; key.pos[2] = at.z;
			light.path.key.push_back(key);
		}
		p.shots.push_back(light);
	}
	CHECK(EdProjectValid(p));
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	const SEdViewProj vp = From(0, 120, -160, 0, 35);
	std::vector<std::string> whole;
	s.play.t_us = 330 * kSecond;
	for (int i = 0; i < 8; ++i) { const std::vector<std::string> one = Alone(s, p, i, m, vp); whole.insert(whole.end(), one.begin(), one.end()); }
	std::sort(whole.begin(), whole.end());
	const ui::Color dot = ui::WithAlpha(ui::kCatMacro, ui::kWorldPaleAlpha);
	const int when[2] = { 330, 150 };                            // behind the far shot and inside it
	for (int i = 0; i < 2; ++i)
	{
		s.play.t_us = when[i] * kSecond;
		CWorldDrawList depth, see;
		EdWorldDraw(s, p, m, vp, SEdHit(), depth, see);
		int dots = 0;
		for (int k = 0; k < 121; ++k) dots += Has(see, true, dot, far_shot.path.key[k].pos, 0.0001f);
		const bool same = Triangles(depth, see) == whole;
		printf("  playhead at %d s: %u vertices, %d dots of the far shot, %s\n", when[i], (unsigned)(depth.VertexCount() + see.VertexCount()), dots, same ? "all whole" : "not whole");
		CHECK(dots == 121 && same);
	}
	// Seven longer shots with a look-at key each second. Their lines take far fewer vertices than the most a line can, and
	// their paths leave more than half of their room to the rest: all of it still fits and must be drawn.
	for (int i = 1; i < 8; ++i)
	{
		SCamShot& shot = p.shots[i];
		shot.t_out = shot.t_in + 40 * kSecond;
		shot.path.curve = eCurveSmooth;
		shot.path.key.clear();
		for (int k = 0; k <= 40; ++k)
		{
			const SVec& at = way[((i - 1) * 60 + k) % 740];
			SCamKey key = CamDefaultKey();
			key.t_us = k * kSecond; key.pos[0] = at.x + 3; key.pos[1] = at.y + 2; key.pos[2] = at.z + 3;
			LookAt(key, at.x, 1, at.z);
			shot.path.key.push_back(key);
		}
	}
	CHECK(EdProjectValid(p));
	s.play.t_us = 330 * kSecond;
	whole.clear();
	for (int i = 0; i < 8; ++i) { const std::vector<std::string> one = Alone(s, p, i, m, vp); whole.insert(whole.end(), one.begin(), one.end()); }
	std::sort(whole.begin(), whole.end());
	CWorldDrawList depth, see;
	EdWorldDraw(s, p, m, vp, SEdHit(), depth, see);
	int dots = 0;
	for (int k = 0; k < 121; ++k) dots += Has(see, true, dot, far_shot.path.key[k].pos, 0.0001f);
	const bool same = Triangles(depth, see) == whole;
	printf("  with look-at keys: %u vertices, %d dots of the far shot, %s\n", (unsigned)(depth.VertexCount() + see.VertexCount()), dots, same ? "all whole" : "not whole");
	CHECK(dots == 121 && same);
}

// Needs that are uneven and do not fit: the light shots are whole and the heavy ones get equal parts of what they leave,
// with and without a selected shot, a key under the pointer and the trail.
static void test_uneven_shots_that_do_not_fit()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdProject p = EdProjectDefault();
	for (int i = 0; i < 8; ++i)                                  // over each other in time: two of 1024 keys, six of 20
	{
		const int keys = i < 2 ? 1024 : 20;
		SCamShot shot = PathShot(200 * kSecond, 303 * kSecond, 0, 0, 0);
		shot.path.key.clear();
		for (int k = 0; k < keys; ++k)
		{
			SCamKey key = CamDefaultKey();
			key.t_us = k * 100000LL;
			key.pos[0] = i < 2 ? (float)(k % 64 - 32) * 1.2f : (float)(k - 10) * 3;
			key.pos[1] = i < 2 ? (float)(k / 64) * 0.6f : (float)i * 2 + 12;
			key.pos[2] = i == 1 ? 6.f : 0;
			if (i >= 2) LookAt(key, key.pos[0] + 5, key.pos[1], 20);
			shot.path.key.push_back(key);
		}
		p.shots.push_back(shot);
	}
	CHECK(EdProjectValid(p));
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	s.play.t_us = 305 * kSecond;                                 // after all of them: no white camera
	const SEdViewProj vp = From(0, 12, -75, 0, 0);
	const int selected[5] = { -1, 0, 3, -1, -1 };
	for (int round = 0; round < 5; ++round)
	{
		s.sel = SEdSelection();
		if (selected[round] >= 0) { s.sel.kind = eSelShot; s.sel.shot = selected[round]; }
		SEdHit hover = SEdHit();
		if (round == 3) { hover.kind = eHitKey; hover.shot = 2; hover.key = 10; }
		s.trail = round == 4;
		CWorldDrawList depth, see;
		EdWorldDraw(s, p, m, vp, hover, depth, see);
		const std::vector<std::string> drawn = Triangles(depth, see);
		int whole = 0, there = 0, dots[2] = { 0, 0 };
		for (int i = 0; i < 8; ++i)
		{
			const std::vector<std::string> one = Alone(s, p, i, m, vp, hover);
			if (i >= 2) whole += std::includes(drawn.begin(), drawn.end(), one.begin(), one.end());
			const ui::Color c = ui::WithAlpha(i == selected[round] ? ui::kCatMacro : ui::WithAlpha(ui::kCatMacro, ui::kWorldPaleAlpha), 0.35f);
			there += Has(see, true, c, p.shots[i].path.key.front().pos, 0.6f) && Has(see, true, c, p.shots[i].path.key.back().pos, 0.6f);
			const ui::Color dot = ui::WithAlpha(ui::kCatMacro, i == selected[round] ? 1 : ui::kWorldPaleAlpha);
			for (size_t k = 0; i < 2 && k < p.shots[i].path.key.size(); ++k) dots[i] += Has(see, true, dot, p.shots[i].path.key[k].pos, 0.0001f);
		}
		const size_t n = depth.VertexCount() + see.VertexCount();
		printf("  round %d: %u vertices, %d of 8 there, %d of 6 light ones whole, dots of the heavy ones %d and %d\n", round, (unsigned)n, there, whole, dots[0], dots[1]);
		CHECK(there == 8 && whole == 6);
		CHECK(n <= kEdWorldVertices && n > kEdWorldVertices / 4 * 3 * 99 / 100);
		if (selected[round] != 0) CHECK(dots[0] > 100 && dots[1] > 100 && std::abs(dots[0] - dots[1]) <= dots[0] / 20);
		if (round == 4)
		{
			s.trail = false;
			CWorldDrawList without, without_see;
			EdWorldDraw(s, p, m, vp, hover, without, without_see);
			CHECK(Triangles(without, without_see) != drawn);      // the trail is there to be counted
		}
	}
}

// Long paths with few keys that nearly fill the budget of the unselected shots: each path needs far more than half of
// the room that is left for it, and takes it, for its keys want little.
static void test_long_paths_that_nearly_fill_the_budget()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdProject p = EdProjectDefault();
	for (int i = 0; i < 8; ++i)                                  // over and back over 72 m at 6 m a second, one above the other
	{
		SCamShot shot = PathShot(200 * kSecond, 375 * kSecond, 0, 0, 0);
		shot.path.curve = eCurveLinear;
		shot.path.key.clear();
		for (int k = 0; k <= 14; ++k)
		{
			SCamKey key = CamDefaultKey();
			key.t_us = k * 12 * kSecond + (k == 14 ? 7 * kSecond : 0);
			key.pos[0] = k % 2 ? 36.f : -36.f; key.pos[1] = (float)i * 3;
			shot.path.key.push_back(key);
		}
		p.shots.push_back(shot);
	}
	CHECK(EdProjectValid(p));
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	s.play.t_us = 500 * kSecond;                                 // after all of them: no white camera
	const SEdViewProj vp = From(0, 12, -75, 0, 0);
	std::vector<std::string> whole;
	for (int i = 0; i < 8; ++i) { const std::vector<std::string> one = Alone(s, p, i, m, vp); whole.insert(whole.end(), one.begin(), one.end()); }
	std::sort(whole.begin(), whole.end());
	CWorldDrawList depth, see;
	EdWorldDraw(s, p, m, vp, SEdHit(), depth, see);
	const size_t n = depth.VertexCount() + see.VertexCount();
	const bool same = Triangles(depth, see) == whole;
	printf("  %u vertices, %s\n", (unsigned)n, same ? "all whole" : "not whole");
	CHECK(n > kEdWorldVertices / 4 * 3 * 9 / 10 && same);
}

// The budget counts on what one part of the drawing takes at the most; drawing that gets more must say so.
static void test_vertices_of_the_parts()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	s.play.t_us = 500 * kSecond;
	const SEdViewProj vp = From(0, 1, -8, 0, 5);
	SEdProject p = EdProjectDefault();
	p.shots.push_back(PathShot(200 * kSecond, 210 * kSecond, 0, 0, 0));
	const auto draw = [&](const SEdHit& hover, size_t& depth_n, size_t& see_n)
	{
		CWorldDrawList depth, see;
		EdWorldDraw(s, p, m, vp, hover, depth, see);
		depth_n = depth.VertexCount(); see_n = see.VertexCount();
	};
	size_t depth_n, see_n, hot_depth, hot_see;
	draw(SEdHit(), depth_n, see_n);
	CHECK(depth_n == kEdFrustumVertices && see_n == kEdDotVertices);
	SEdHit hover = SEdHit();
	hover.kind = eHitKey; hover.shot = 0; hover.key = 0;
	draw(hover, hot_depth, hot_see);
	CHECK(hot_see == kEdDotVertices + kEdHotDotVertices);
	SCamKey& key = p.shots[0].path.key[0];                       // a long look-at line: the most dashes
	key.look_kind = eLookPoint; key.look_weight = 1; key.look_point[0] = 500; key.look_point[2] = 20;
	draw(SEdHit(), hot_depth, hot_see);
	CHECK(hot_depth - depth_n == kEdLookVertices);
	// A path of two keys ten seconds apart: each tick is two bands in the depth list, each step one band there for the rim,
	// one for the core and one see-through.
	key.look_kind = eLookNone; key.look_weight = 0;
	SCamKey second = CamDefaultKey();
	second.t_us = 10 * kSecond; second.pos[0] = 4;
	p.shots[0].path.key.push_back(second);
	CWorldDrawList depth, see;
	EdWorldDraw(s, p, m, vp, SEdHit(), depth, see);
	const ui::Color pale = ui::WithAlpha(ui::kCatMacro, ui::kWorldPaleAlpha), tick = ui::WithAlpha(ui::Mix(ui::kCatMacro, ui::kWhite, 0.55f), ui::kWorldPaleAlpha);
	const size_t steps = see.CountColor(true, ui::WithAlpha(pale, 0.35f)) / 6, ticks = depth.CountColor(false, tick) / 6;
	CHECK(steps > 0 && ticks == 9);
	CHECK(depth.VertexCount() + see.VertexCount() == steps * kEdStepVertices + ticks * kEdTickVertices + 2 * kEdFrustumVertices + 2 * kEdDotVertices);
}

// The game model reads the take in intervals of 4 s and keeps 64 of them, the one unused longest goes.
struct SReads : CFakeModel
{
	mutable std::vector<int64_t> kept;                           // the one used last at the back
	mutable std::map<int64_t, int> reads;
	bool Target(int kind, const char* name, int ordinal, int64_t t_us, float out[3]) const override
	{
		const int64_t at = t_us / (4 * kSecond);
		const std::vector<int64_t>::iterator found = std::find(kept.begin(), kept.end(), at);
		if (found != kept.end()) kept.erase(found);
		else
		{
			++reads[at];
			if (kept.size() == 64) kept.erase(kept.begin());
		}
		kept.push_back(at);
		return CFakeModel::Target(kind, name, ordinal, t_us, out);
	}
};

// Keys that look at the actor or a puppet, over more time of the take than the model keeps: a frame reads none of it
// twice, and the picture is the one of keys that look at the points where these stand at that time.
static void test_take_is_read_once_a_frame()
{
	SReads m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdProject p = EdProjectDefault(), still = p;                // still: the same with points
	for (int i = 0; i < 8; ++i)
	{
		SCamShot shot = PathShot((60 + i * 45) * kSecond, (100 + i * 45) * kSecond, 0, 0, 0);
		shot.path.key.clear();
		for (int k = 0; k <= 20; ++k)
		{
			SCamKey key = CamDefaultKey();
			key.t_us = k * 2 * kSecond;
			key.pos[0] = (float)(k - 10) * 4; key.pos[1] = 2 + (float)i * 3;
			key.pos[2] = -20;                                     // never above them: there the roll goes by how they move
			key.look_kind = i % 2 ? eLookPuppet : eLookActor; key.look_weight = 1;
			if (i % 2) snprintf(key.look_name, sizeof(key.look_name), "%s", m.puppets[0].name);
			shot.path.key.push_back(key);
		}
		p.shots.push_back(shot);
		for (size_t k = 0; k < shot.path.key.size(); ++k)
		{
			SCamKey& key = shot.path.key[k];
			CHECK(m.Target(key.look_kind, key.look_name, key.look_ordinal, shot.t_first + key.t_us, key.look_point));
			key.look_kind = eLookPoint; key.look_name[0] = 0;
		}
		still.shots.push_back(shot);
	}
	CHECK(EdProjectValid(p) && EdProjectValid(still));
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	s.play.t_us = 500 * kSecond;                                 // after all of them: no white camera
	const SEdViewProj vp = From(0, 12, -75, 0, 0);
	for (int frame = 0; frame < 2; ++frame)
	{
		m.reads.clear();
		CWorldDrawList depth, see;
		EdWorldDraw(s, p, m, vp, SEdHit(), depth, see);
		int most = 0;
		for (std::map<int64_t, int>::const_iterator it = m.reads.begin(); it != m.reads.end(); ++it) most = std::max(most, it->second);
		printf("  frame %d: %u intervals, each read %d times at the most\n", frame, (unsigned)m.reads.size(), most);
		CHECK((frame ? m.reads.size() > 64 : !m.reads.empty()) && most == 1);
		CWorldDrawList still_depth, still_see;
		EdWorldDraw(s, still, m, vp, SEdHit(), still_depth, still_see);
		CHECK(depth.VertexCount() > 0 && Same(depth.Tris(false), still_depth.Tris(false)) && Same(see.Tris(true), still_see.Tris(true)));
	}
}

static void run(const char* name, void (*test)())
{
	const int before = g_fail;
	test();
	printf("%s: %s\n", g_fail == before ? "ok" : "FAIL", name);
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	run("handle_size", test_handle_size);
	run("hit_order", test_hit_order);
	run("planes_can_be_grabbed", test_planes_can_be_grabbed);
	run("nearest_plane", test_nearest_plane);
	run("dim_parts", test_dim_parts);
	run("drags", test_drags);
	run("drag_through_the_project", test_drag_through_the_project);
	run("world_lists", test_world_lists);
	run("world_parts", test_world_parts);
	run("trail", test_trail);
	run("key_places_and_the_end", test_key_places_and_the_end);
	run("path_from_close_by", test_path_from_close_by);
	run("world_limit", test_world_limit);
	run("shots_near_the_playhead", test_shots_near_the_playhead);
	run("paths_in_sequences_and_held_pictures", test_paths_in_sequences_and_held_pictures);
	run("point_limit", test_point_limit);
	run("point_limit_keeps", test_point_limit_keeps);
	run("no_shot_vanishes", test_no_shot_vanishes);
	run("keys_near_the_playhead", test_keys_near_the_playhead);
	run("keys_keep_their_order", test_keys_keep_their_order);
	run("long_shot_at_the_playhead", test_long_shot_at_the_playhead);
	run("freeze_keys_near_the_playhead", test_freeze_keys_near_the_playhead);
	run("shots_lie_by_nearness", test_shots_lie_by_nearness);
	run("uneven_shots_that_fit", test_uneven_shots_that_fit);
	run("uneven_shots_that_do_not_fit", test_uneven_shots_that_do_not_fit);
	run("long_paths_that_nearly_fill_the_budget", test_long_paths_that_nearly_fill_the_budget);
	run("vertices_of_the_parts", test_vertices_of_the_parts);
	run("take_is_read_once_a_frame", test_take_is_read_once_a_frame);
	if (g_fail) { printf("FAILED: %d checks\n", g_fail); return 1; }
	printf("all ok\n");
	return 0;
}
