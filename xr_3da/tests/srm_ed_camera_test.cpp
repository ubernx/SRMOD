// Standalone test of the demo editor's views (xrGame/srm_demo/ed/SrmEdCamera). From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_ed_camera_test ../xrGame/srm_demo/ed/SrmEdCamera.cpp"
//   intermediate/srm_tests_bin/srm_ed_camera_test/srm_ed_camera_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".

#include <stdio.h>
#include <float.h>
#include <chrono>
#include <algorithm>
#include "xrGame/srm_ui/SrmUiGeometry.inl"
#include "xrGame/srm_ui/SrmSpeedMap.inl"
#include "xrGame/srm_ui/SrmCamPath.inl"
#include "srm_ed_fake_model.h"
#include "xrGame/srm_demo/ed/SrmEdCamera.h"

using namespace srmd::ed;
using namespace srmui;

static int g_fail = 0;
#define CHECK(cond) check((cond), #cond, __LINE__)
static void check(bool ok, const char* what, int line) { if (!ok && ++g_fail <= 40) printf("  FAIL line %d: %s\n", line, what); }

static const int64_t kSecond = 1000000;
static unsigned g_seed = 777;
static int Random(int n) { g_seed = g_seed * 1103515245u + 12345u; return (int)((g_seed >> 12) % (unsigned)n); }

static float Gap(const float a[3], const float b[3]) { float n = 0; for (int i = 0; i < 3; ++i) n += (a[i] - b[i]) * (a[i] - b[i]); return sqrtf(n); }
static bool Near(float a, float b, float eps) { return fabsf(a - b) <= eps; }
static bool NearTurn(float a, float b, float eps) { return fabsf(WrapDegrees(a - b)) <= eps; }
static bool Square(const SCamPose& p)
{
	const float* v[3] = { p.dir, p.top, p.right };
	for (int i = 0; i < 3; ++i)
		for (int j = i; j < 3; ++j) if (!Near(cam_detail::Dot(v[i], v[j]), i == j ? 1.f : 0.f, 2e-6f)) return false;
	float right[3];
	cam_detail::Cross(p.top, p.dir, right);
	return Gap(right, p.right) < 3e-6f;
}
static void Load(CFakeModel& m, int64_t t) { m.Show(t); while (m.Busy(0)) {} }

static SCamShot PathShot(int64_t t_first, int keys, int look)
{
	SCamShot s = {};
	s.kind = eShotPath; s.t_first = s.t_in = t_first; s.view = EdThirdView(); s.path = CamDefaultPath();
	for (int i = 0; i < keys; ++i)
	{
		SCamKey k = CamDefaultKey();
		k.t_us = i * 2 * kSecond; k.pos[0] = (float)(i * 4 - 8); k.pos[1] = 3 + (float)(i % 3); k.pos[2] = (float)((i * 7) % 5) - 12;
		k.yaw = (float)i * 47; k.pitch = (float)(i % 4) * 9; k.roll = (float)i * 25; k.fov = 60 + (float)(i * 10);
		if (look != eLookNone && i % 2) { k.look_kind = look; k.look_weight = 1; if (look == eLookPuppet) strcpy_s(k.look_name, "actors\\novice\\green_stalker_1"); }
		s.path.key.push_back(k);
	}
	s.t_out = t_first + s.path.key.back().t_us;
	return s;
}

static void test_fov_rule()
{
	CHECK(Near(EdFovY(90, 16.f / 9), 50.625f, 1e-4f) && Near(EdFovY(90, 4.f / 3), 67.5f, 1e-4f) && EdFovY(90, 1) == 90);
	// Portrait: the same formula gives the angle across the short side, the long side follows by the tangent.
	const float v = EdFovY(90, 1080.f / 1920);
	CHECK(Near(v, 80.1162f, 0.001f) && Near(tanf(v * 0.00872664626f) * 0.5625f, tanf(50.625f * 0.00872664626f), 1e-5f));
	CHECK(EdFovY(170, 0.5f) < 170 && Near(EdFovY(90, 0.9999f), EdFovY(90, 1.0001f), 0.02f));
	const float aspects[] = { 16.f / 9, 4.f / 3, 1, 0.75f, 9.f / 16, 21.f / 9 };
	for (int a = 0; a < 6; ++a)
		for (float fov = 5; fov <= 165; fov += 8) CHECK(Near(EdFovOfY(EdFovY(fov, aspects[a]), aspects[a]), fov, 0.01f));
}

static void test_recorded_camera_segments()
{
	SEdSegment s = {};
	s.kind = eSegSequence;
	CHECK(!EdRecordedCameraSegment(s));
	strcpy_s(s.level, "l01_escape");
	CHECK(EdRecordedCameraSegment(s));
	s.kind = eSegLevel;
	CHECK(EdRecordedCameraSegment(s));
	s.kind = eSegLoading;
	CHECK(!EdRecordedCameraSegment(s));
	s.kind = eSegMenu;
	CHECK(!EdRecordedCameraSegment(s));
	s.kind = eSegGap;
	CHECK(!EdRecordedCameraSegment(s));
}

static void test_poses()
{
	const float pos[3] = { 1, 2, 3 };
	SCamPose a, b;
	for (int i = 0; i < 4000; ++i)
	{
		const float yaw = (float)(Random(72000) - 36000) * 0.01f, pitch = (float)(Random(17600) - 8800) * 0.01f, roll = (float)(Random(35000) - 17500) * 0.01f;
		EdPoseFromAngles(pos, yaw, pitch, roll, 75, a);
		CHECK(Square(a));
		EdPoseFromVectors(pos, a.dir, a.top, 75, b);
		CHECK(Square(b) && NearTurn(b.yaw_deg, yaw, 0.01f) && Near(b.pitch_deg, pitch, 0.01f) && NearTurn(b.roll_deg, roll, 0.01f));
		CHECK(Gap(a.dir, b.dir) < 1e-6f && Gap(a.top, b.top) < 2e-6f && Gap(a.right, b.right) < 2e-6f);
	}
	EdPoseFromAngles(pos, 33, 12, 0, 90, a);                     // positive yaw turns right, positive pitch looks down, positive roll lifts the right side
	CHECK(a.dir[0] > 0 && a.dir[1] < 0 && a.right[1] == 0 && a.top[1] > 0);
	EdPoseFromAngles(pos, 0, 0, 20, 90, a);
	CHECK(a.right[1] > 0.3f);

	// The same basis as a path makes of the same angles.
	SCamPath path = CamDefaultPath();
	SCamKey k = CamDefaultKey();
	k.yaw = -211; k.pitch = 37; k.roll = 63;
	path.key.push_back(k);
	EdBuiltPath(path).Eval(0, 0, b);
	EdPoseFromAngles(k.pos, k.yaw, k.pitch, k.roll, 90, a);
	CHECK(Gap(a.dir, b.dir) < 1e-6f && Gap(a.top, b.top) < 1e-6f && Gap(a.right, b.right) < 1e-6f);

	const float down[3] = { 0, -1, 0 }, east[3] = { 1, 0, 0 };   // straight down with the top to the east
	EdPoseFromVectors(pos, down, east, 90, a);
	CHECK(Square(a) && Near(a.pitch_deg, 90, 1e-3f) && Gap(a.top, east) < 1e-6f);
	EdPoseFromAngles(pos, a.yaw_deg, a.pitch_deg, a.roll_deg, 90, b);
	CHECK(Gap(a.top, b.top) < 1e-5f);
	EdPoseFromVectors(pos, down, down, 90, a);
	CHECK(Square(a));
}

// The rule of the player: whatever came before, a time has one camera. Bits are compared.
static void test_every_view_is_a_function_of_time()
{
	CFakeModel m;
	Load(m, 100 * kSecond);
	SEdProject p = {};
	p.shots.push_back(PathShot(100 * kSecond, 7, eLookActor));
	p.shots.push_back(PathShot(118 * kSecond, 5, eLookPuppet));
	SCamShot s = PathShot(130 * kSecond, 3, eLookNone);
	s.kind = eShotFreeze; s.t_first = kSecond / 2; s.t_out = 140 * kSecond; p.shots.push_back(s);
	const int kinds[3] = { eShotFirst, eShotThird, eShotFollow };
	for (int i = 0; i < 3; ++i)
	{
		s = SCamShot(); s.kind = kinds[i]; s.t_in = (142 + i * 5) * kSecond; s.t_out = s.t_in + 4 * kSecond; s.view = EdThirdView(); s.view.chase = true; s.view.lag = 0.5f; s.path = CamDefaultPath();
		p.shots.push_back(s);
	}
	SEdState state = {};
	EdViewDefaults(state.view);
	state.view.chase = true; state.view.follow_lag = 1; state.view.follow_yaw = 40;
	state.view.free_pos[1] = 5; state.view.free_roll = 12;
	const float aspects[2] = { 16.f / 9, 9.f / 16 };
	const int count = 1400;                                      // 98 to 168 s in steps of 50.021 ms
	for (int view = eViewFree; view <= eViewPath; ++view)
		for (int a = 0; a < 2; ++a)
		{
			state.view.active = view;
			std::vector<SEdCamOut> forward((size_t)count);
			const auto time = [](int i) { return 98 * kSecond + (int64_t)i * 50021; };
			int known = 0;
			for (int i = 0; i < count; ++i)
			{
				SEdCamOut& o = forward[(size_t)i];
				memset(&o, 0, sizeof(o));
				EdCamera(state, p, m, time(i), aspects[a], o);
				CHECK(Square(o.pose) && o.fov_y_deg > 0.5f && o.fov_y_deg < 179);
				known += o.pose.mask != 0;
				// The nominal fov of every view gives its vertical angle: a key set from it shows the same picture.
				if (view == eViewFirst) CHECK(Near(EdFovY(o.pose.fov_deg, aspects[a]), o.fov_y_deg, 0.01f));
			}
			CHECK(known == count);
			const auto equal = [&](int i) {
				SEdCamOut o;
				memset(&o, 0, sizeof(o));
				EdCamera(state, p, m, time(i), aspects[a], o);
				return !memcmp(&o, &forward[(size_t)i], sizeof(o));
			};
			for (int i = count; i-- > 0; ) CHECK(equal(i));
			for (int n = 0; n < 700; ++n) CHECK(equal(Random(count)));
		}
}

static void test_first_person()
{
	CFakeModel m;
	Load(m, 100 * kSecond);
	SEdRecCamera r;
	SEdCamOut o, q;
	CHECK(m.RecCamera(111 * kSecond, r));
	EdCamFirst(m, 111 * kSecond, 16.f / 9, o);
	CHECK(o.pose.mask == eCamAll && Gap(o.pose.pos, r.pos) == 0 && Gap(o.pose.dir, r.dir) < 1e-6f && Gap(o.pose.top, r.top) < 2e-6f);
	CHECK(Near(o.fov_y_deg, 50.625f, 1e-4f) && Near(o.pose.fov_deg, 90, 1e-3f));
	EdCamFirst(m, 111 * kSecond, 9.f / 16, q);                   // the vertical angle of the recording at every aspect
	CHECK(q.fov_y_deg == o.fov_y_deg && Near(EdFovY(q.pose.fov_deg, 9.f / 16), o.fov_y_deg, 0.01f) && q.pose.fov_deg < 60);
	EdCamFirst(m, 10 * kSecond, 16.f / 9, o);                    // the menu
	CHECK(o.pose.mask == 0 && Square(o.pose) && o.shot == -1);
	EdCamThird(m, 10 * kSecond, EdThirdView(), o); CHECK(o.pose.mask == 0);
	EdCamFollow(m, 10 * kSecond, EdThirdView(), o); CHECK(o.pose.mask == 0);
}

static void test_third_person()
{
	CFakeModel m;
	Load(m, 100 * kSecond);
	SEdCamOut o;
	SCamView v = EdThirdView();
	CHECK(v.distance == 2.5f && v.height == 1.5f && v.lag == 0.15f);
	int shortened = 0;
	for (int i = 0; i < 400; ++i)
	{
		const int64_t t = 100 * kSecond + i * 100000;
		SEdActor actor; SEdRecCamera r;
		m.Actor(t, actor); m.RecCamera(t, r);
		const float target[3] = { actor.pos[0], actor.pos[1] + 1.5f, actor.pos[2] };
		v = EdThirdView(); v.lag = 0;
		EdCamThird(m, t, v, o);
		CHECK(Near(Gap(o.pose.pos, target), 2.5f, 1e-4f) && Gap(o.pose.dir, r.dir) < 1e-4f && o.pose.roll_deg == 0);      // nothing in the way at 2.5 m
		float back[3];
		for (int a = 0; a < 3; ++a) back[a] = target[a] - o.pose.pos[a] - 2.5f * o.pose.dir[a];
		CHECK(sqrtf(cam_detail::Dot(back, back)) < 1e-4f);
		v.distance = 25;                                         // now the wall and the floor are
		EdCamThird(m, t, v, o);
		const float d = Gap(o.pose.pos, target);
		CHECK(o.pose.pos[1] > 0 && d <= 25.001f);
		const bool inside = o.pose.pos[0] > -10 && o.pose.pos[0] < 10 && o.pose.pos[1] < 4 && o.pose.pos[2] > 14 && o.pose.pos[2] < 14.5f;
		CHECK(!inside);
		if (d < 24.9f) { ++shortened; const float dir[3] = { -o.pose.dir[0], -o.pose.dir[1], -o.pose.dir[2] }; CHECK(Near(m.RayStatic(target, dir, 100) - d, kEdWallGap, 1e-3f)); }
	}
	CHECK(shortened > 20);
}

// An actor that turns on the spot of time: travel along +z before 200 s, along +x after it.
class CTurnModel : public CFakeModel
{
public:
	float speed; CTurnModel() : speed(5) {}
	bool Actor(int64_t t_us, SEdActor& out) const override
	{
		if (!CFakeModel::Actor(t_us, out)) return false;
		const bool after = t_us >= 200 * kSecond;
		out.vel[0] = after ? speed : 0; out.vel[1] = 0; out.vel[2] = after ? 0 : speed;
		out.yaw = after ? 90.f : 0.f;
		return true;
	}
};

static void test_follow_and_lag()
{
	CFakeModel m;
	Load(m, 100 * kSecond);
	SEdCamOut o;
	SEdView view;
	EdViewDefaults(view);
	const SCamView v = EdFollowView(view);
	SEdActor actor;
	m.Actor(103 * kSecond, actor);
	EdCamFollow(m, 103 * kSecond, v, o);
	const float target[3] = { actor.pos[0], actor.pos[1] + 1.2f, actor.pos[2] };
	CHECK(Near(Gap(o.pose.pos, target), v.distance, 1e-4f) && o.pose.yaw_deg == 0 && Near(o.pose.pitch_deg, 26.565f, 1e-3f) && o.pose.pos[1] > target[1]);

	CTurnModel t;
	Load(t, 100 * kSecond);
	SCamView c = v;
	c.chase = true;
	for (int k = 0; k < 4; ++k)
	{
		c.lag = k == 0 ? 0.f : k == 1 ? 0.15f : k == 2 ? 0.5f : 1.f;
		float last = -1;
		for (int i = -5; i < 400; ++i)
		{
			const int64_t at = 200 * kSecond + i * 20000;
			EdCamFollow(t, at, c, o);
			const float u = (float)i * 0.02f, keep = i < 0 ? 1 : c.lag > 0 ? expf(-u / c.lag) : 0;       // the part of the kernel that still sees the old way
			const float expect = atan2f(1 - keep, keep) * 57.2957795f;
			CHECK(Near(o.pose.yaw_deg, expect, 3.5f) && o.pose.yaw_deg >= last - 1e-3f);
			last = o.pose.yaw_deg;
		}
		CHECK(Near(last, 90, 0.5f));
	}
	t.speed = 0;                                                 // he stands: the orbit turns with his look
	EdCamFollow(t, 250 * kSecond, c, o);
	CHECK(Near(o.pose.yaw_deg, 90, 0.01f));

	// No jump anywhere, also where the kernel reaches over the begin of the level.
	for (int lag = 0; lag < 2; ++lag)
	{
		c.lag = lag ? 1.f : 0.15f;
		const int64_t begin = 53500000;
		float before = 0, worst = 0;
		for (int i = 0; i < 9000; ++i)
		{
			EdCamFollow(m, begin + i * 1000, c, o);
			CHECK(o.pose.mask == eCamAll);
			if (i) worst = std::max(worst, fabsf(WrapDegrees(o.pose.yaw_deg - before)));
			before = o.pose.yaw_deg;
		}
		SEdActor a; m.Actor(begin, a);
		CHECK(worst < 0.08f);                                    // the figure turns at most at about 70 degrees a second
		EdCamFollow(m, begin, c, o);
		CHECK(NearTurn(o.pose.yaw_deg, a.yaw, 0.01f));
	}
}

static void test_shots_and_fallback()
{
	CFakeModel m;
	Load(m, 100 * kSecond);
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewPath; s.view.free_pos[0] = 55;
	SEdProject p = {};
	SEdCamOut o, q;
	EdCamera(s, p, m, 100 * kSecond, 16.f / 9, o);               // no shot: first person
	EdCamFirst(m, 100 * kSecond, 16.f / 9, q);
	CHECK(Gap(o.pose.pos, q.pose.pos) == 0 && o.shot == -1);

	p.shots.push_back(PathShot(110 * kSecond, 4, eLookNone));    // to 116 s
	p.shots.push_back(PathShot(114 * kSecond, 2, eLookNone));    // to 116 s, begins later: in front
	CHECK(EdShotAt(p, 109 * kSecond) == -1 && EdShotAt(p, 110 * kSecond) == 0 && EdShotAt(p, 113999999) == 0 && EdShotAt(p, 114 * kSecond) == 1 && EdShotAt(p, 116 * kSecond) == 1 && EdShotAt(p, 116000001) == -1);
	EdCamera(s, p, m, 112 * kSecond, 16.f / 9, o);
	CHECK(o.shot == 0 && !o.cut && Gap(o.pose.pos, p.shots[0].path.key[1].pos) < 1e-3f && Near(o.fov_y_deg, 70 * 0.5625f, 0.01f));
	CHECK(EdCameraKind(s.view.active, p, 112 * kSecond, o.shot) == eShotPath);
	EdCamera(s, p, m, 114 * kSecond, 16.f / 9, o); CHECK(o.shot == 1 && o.cut);
	EdCamera(s, p, m, 112 * kSecond, 9.f / 16, o); CHECK(Near(o.fov_y_deg, EdFovY(70, 9.f / 16), 1e-3f) && Near(o.pose.fov_deg, 70, 1e-3f));

	const SEdRange r = { "r", 120 * kSecond, 130 * kSecond, "", eViewFree };
	p.ranges.push_back(r);
	EdCamera(s, p, m, 125 * kSecond, 16.f / 9, o); CHECK(o.pose.pos[0] == 55 && o.shot == -1);
	EdCamera(s, p, m, 131 * kSecond, 16.f / 9, o); CHECK(o.pose.pos[0] != 55);
	p.shots[0].path.key.clear(); p.shots[1].t_in = p.shots[1].t_out;
	EdCamera(s, p, m, 112 * kSecond, 16.f / 9, o);               // a shot without keys yet
	EdCamFirst(m, 112 * kSecond, 16.f / 9, q);
	CHECK(o.shot == 0 && Gap(o.pose.pos, q.pose.pos) == 0);
	CHECK(EdCameraKind(s.view.active, p, 112 * kSecond, o.shot) == eShotFirst);

	const SEdRange first = { "first", 110 * kSecond, 112 * kSecond, "", eViewFirst };
	const SEdRange third = { "third", 111 * kSecond, 115 * kSecond, "", eViewThird };
	p.ranges.push_back(first);
	p.ranges.push_back(third);
	EdCamera(s, p, m, 112 * kSecond, 16.f / 9, o);               // first matching range, including its end
	CHECK(o.shot == 0 && Gap(o.pose.pos, q.pose.pos) == 0);
	CHECK(EdCameraKind(s.view.active, p, 112 * kSecond, o.shot) == eShotFirst);
	EdCamera(s, p, m, 113 * kSecond, 16.f / 9, o);
	EdCamThird(m, 113 * kSecond, EdThirdViewOf(s.view), q);
	CHECK(o.shot == 0 && o.pose.mask == eCamAll && Gap(o.pose.pos, q.pose.pos) == 0);
	CHECK(EdCameraKind(s.view.active, p, 113 * kSecond, o.shot) == eShotThird);

	// A freeze shot: the target stands still while the camera goes on.
	SCamShot f = PathShot(0, 3, eLookActor), g = f;
	f.kind = eShotFreeze; f.t_in = 150 * kSecond; f.t_out = 160 * kSecond; f.t_first = 0;
	float at[3];
	m.Target(eLookActor, "", 0, 150 * kSecond, at);
	EdCamShot(f, m, 152 * kSecond, o);                           // its second key looks at the actor
	float to[3];
	for (int i = 0; i < 3; ++i) to[i] = at[i] - o.pose.pos[i];
	cam_detail::DirectionOf(atan2f(to[0], to[2]) * 57.2957795f, atan2f(-to[1], sqrtf(to[0] * to[0] + to[2] * to[2])) * 57.2957795f, to);
	CHECK(Gap(to, o.pose.dir) < 1e-4f);
	g.t_first = g.t_in = 150 * kSecond;                          // as a plain path it follows him
	EdCamShot(g, m, 152 * kSecond, q);
	CHECK(Gap(q.pose.dir, o.pose.dir) > 0.05f && Gap(q.pose.pos, o.pose.pos) < 1e-5f);
}

static void test_cache()
{
	SCamPath a = PathShot(0, 6, eLookNone).path;
	SCamPose p = {}, q = {};
	EdBuiltPath(a).Eval(3 * kSecond, 0, p);
	a.key[1].pos[0] += 1;
	EdBuiltPath(a).Eval(3 * kSecond, 0, q);
	CHECK(p.pos[0] != q.pos[0]);
	a.key[1].pos[0] -= 1;
	EdBuiltPath(a).Eval(3 * kSecond, 0, q);
	CHECK(!memcmp(&p, &q, sizeof(p)));
	a.curve = eCurveLinear; EdBuiltPath(a).Eval(3 * kSecond, 0, q); CHECK(p.pos[0] != q.pos[0] || p.pos[2] != q.pos[2]);
	a.curve = eCurveSmooth;
	for (int i = 0; i < 40; ++i)                                 // far more than it keeps
	{
		SCamPath big = CamDefaultPath();
		for (int k = 0; k < 1000; ++k) { SCamKey key = CamDefaultKey(); key.t_us = k * kSecond; key.pos[0] = (float)(k * i % 17); big.key.push_back(key); }
		EdBuiltPath(big).Eval(999 * kSecond, 0, q);
		CHECK(q.pos[0] == (float)(999 * i % 17));
	}
	EdBuiltPath(a).Eval(3 * kSecond, 0, q);
	CHECK(!memcmp(&p, &q, sizeof(p)));
	SCamPath bad = a;
	bad.key[0].mask = 0;
	CHECK(EdBuiltPath(bad).Length() == 0);
	EdBuiltPath(CamDefaultPath()).Eval(0, 0, q);
	CHECK(q.mask == 0);
}

// Paths that differ only at their end cost a lookup no more than paths that differ at their start: a project file can be
// made so (256 shots of 32 keys, the last byte of the last key), and the editor looks every path up several times a frame.
static double LookupsMs(const std::vector<SCamPath>& paths)
{
	double best = 1e9;
	for (int round = 0; round < 4; ++round)
	{
		const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		for (size_t i = 0; i < paths.size(); ++i) EdBuiltPath(paths[i]);
		if (round) best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
	}
	return best;
}
static void test_cache_of_alike_paths()
{
	std::vector<SCamPath> start(256), end(256);
	for (int i = 0; i < 256; ++i)
	{
		start[i] = end[i] = CamDefaultPath();
		for (int k = 0; k < 32; ++k) { SCamKey key = CamDefaultKey(); key.t_us = k * kSecond; key.pos[0] = (float)k; start[i].key.push_back(key); end[i].key.push_back(key); }
		start[i].key[0].look_weight = end[i].key.back().look_weight = 0.001f * (float)i;
	}
	const double at_start = LookupsMs(start), at_end = LookupsMs(end);
	printf("  256 paths looked up: %.2f ms when they differ at the start, %.2f ms at the end\n", at_start, at_end);
	CHECK(at_end < at_start * 2 + 1);
	CHECK(&EdBuiltPath(end[3]) == &EdBuiltPath(end[3]) && &EdBuiltPath(end[3]) != &EdBuiltPath(end[4]));       // found again, not built again
	SCamPose p = {};
	for (int i = 0; i < 256; i += 85) { EdBuiltPath(end[i]).Eval(31 * kSecond, 0, p); CHECK(p.mask != 0 && p.pos[0] == 31); }
}

static void test_flying()
{
	SEdView v;
	EdViewDefaults(v);
	v.active = eViewFree;
	SEdHeld none = {}, h = {};
	EdFreeCamStep(v, none, 400, 200, 0, 0.016f);                 // 0.0025 rad per unit, as in the TAS editor
	CHECK(Near(v.free_yaw, 57.29578f, 1e-3f) && Near(v.free_pitch, 28.64789f, 1e-3f));
	EdFreeCamStep(v, none, 0, 5000, 0, 0.016f);  CHECK(v.free_pitch == 89);
	EdFreeCamStep(v, none, 0, -9000, 0, 0.016f); CHECK(v.free_pitch == -89);
	v.free_yaw = v.free_pitch = 0;
	h.forward = true;
	EdFreeCamStep(v, h, 0, 0, 0, 0.1f);          CHECK(Near(v.free_pos[2], 1, 1e-5f));
	h.right = true; h.fast = true;               // two keys at once: not faster
	EdFreeCamStep(v, h, 0, 0, 0, 0.1f);          CHECK(Near(v.free_pos[0], 2.828427f, 1e-4f) && Near(v.free_pos[2], 3.828427f, 1e-4f));
	h = none; h.up = true;
	EdFreeCamStep(v, h, 0, 0, 0, 5);             CHECK(Near(v.free_pos[1], 2.5f, 1e-4f));        // a hitch counts as 0.25 s
	EdFreeCamStep(v, none, 0, 0, 1, 0.016f);     CHECK(v.fly_speed == 12.5f);
	EdFreeCamStep(v, none, 0, 0, 40, 0.016f);    CHECK(v.fly_speed == 200);
	EdFreeCamStep(v, none, 0, 0, -90, 0.016f);   CHECK(v.fly_speed == 2);
	h = none; h.alt = true;
	EdFreeCamStep(v, h, 0, 0, 3, 0.016f);        CHECK(v.free_fov == 87 && v.fly_speed == 2);
	EdFreeCamStep(v, h, 0, 0, 500, 0.016f);      CHECK(v.free_fov == 5);
	EdFreeCamStep(v, h, 0, 0, -500, 0.016f);     CHECK(v.free_fov == 170);

	// Roll: eased, 45 degrees a second, the same at every frame rate.
	const int rates[4] = { 10, 60, 144, 1000 };
	for (int fast = 0; fast < 2; ++fast)
	{
		float rolled[4];
		for (int r = 0; r < 4; ++r)
		{
			SEdView w;
			EdViewDefaults(w);
			h = none; h.roll_right = true; h.fast = fast != 0;
			for (int i = 0; i < rates[r]; ++i) EdFreeCamStep(w, h, 0, 0, 0, 1.f / (float)rates[r]);
			CHECK(Near(w.roll_speed, fast ? 180.f : 45.f, 0.01f));
			for (int i = 0; i < rates[r]; ++i) EdFreeCamStep(w, none, 0, 0, 0, 1.f / (float)rates[r]);
			CHECK(w.roll_speed == 0);
			rolled[r] = w.free_roll;
			SEdView start;                                       // also in the middle of the ease: 0.1 s in one step or in many
			EdViewDefaults(start);
			for (int i = 0; i < rates[r] / 10; ++i) EdFreeCamStep(start, h, 0, 0, 0, 0.1f / (float)(rates[r] / 10));
			CHECK(Near(start.free_roll, (fast ? 180.f : 45.f) * (0.1f - 0.05f * (1 - expf(-2))), 0.01f));
			CHECK(Near(w.free_roll, fast ? 180.f : 45.f, 0.02f) && Near(w.free_roll, rolled[0], 0.02f));
		}
	}
	EdViewDefaults(v);
	h = none; h.roll_left = true;
	EdFreeCamStep(v, h, 0, 0, 0, 0.15f);         CHECK(v.roll_speed < -42 && v.roll_speed > -44 && v.free_roll < 0);

	EdViewDefaults(v);
	v.active = eViewFollow;
	EdFreeCamStep(v, none, 100, 10000, 0, 0.016f); CHECK(Near(v.follow_yaw, 14.3239f, 1e-3f) && v.follow_pitch == 89 && v.free_yaw == 0);
	EdFreeCamStep(v, none, 0, -10000, 0, 0.016f);  CHECK(v.follow_pitch == -10);
	EdFreeCamStep(v, none, 0, 0, 1, 0.016f);       CHECK(Near(v.follow_dist, 6.7082039f / 1.25f, 1e-5f) && v.fly_speed == 10);
	EdFreeCamStep(v, none, 0, 0, 90, 0.016f);      CHECK(v.follow_dist == 0.5f);
	EdFreeCamStep(v, none, 0, 0, -90, 0.016f);     CHECK(v.follow_dist == 30);
}

// A recording with mouse jitter: the yaw shakes by 2 degrees at 25 Hz around the fake's own direction.
class CJitterModel : public CFakeModel
{
public:
	bool RecCamera(int64_t t_us, SEdRecCamera& out) const override
	{
		if (!CFakeModel::RecCamera(t_us, out)) return false;
		const float shake = 2 * 0.0174532925f * sinf(6.28318531f * 25 * (float)(t_us % kSecond) * 1e-6f), c = cosf(shake), s = sinf(shake);
		const float x = out.dir[0], z = out.dir[2], tx = out.top[0], tz = out.top[2];
		out.dir[0] = x * c + z * s; out.dir[2] = z * c - x * s;
		out.top[0] = tx * c + tz * s; out.top[2] = tz * c - tx * s;
		return true;
	}
};

// Field by field: the padding of the structs is not compared.
static bool SameOut(const SEdCamOut& a, const SEdCamOut& b)
{
	return !memcmp(a.pose.pos, b.pose.pos, sizeof(float) * 16) && a.pose.mask == b.pose.mask && a.pose.target_missing == b.pose.target_missing &&
	       a.fov_y_deg == b.fov_y_deg && a.cut == b.cut && a.shot == b.shot;
}

static float Angle(const float a[3], const float b[3]) { const float d = cam_detail::Dot(a, b); return acosf(d > 1 ? 1 : d < -1 ? -1 : d) * 57.29578f; }

// P26c, extra K.1: the first person view smoothed by a centred kernel over demo time, per shot.
const int64_t kCutAt = 103 * kSecond;
class CCutModel : public CFakeModel                              // stands still and looks along z, from the cut on along x
{
public:
	bool RecCamera(int64_t t_us, SEdRecCamera& out) const override
	{
		if (!CFakeModel::RecCamera(t_us, out)) return false;
		const float z[3] = { 0, 0, 1 }, x[3] = { 1, 0, 0 }, up[3] = { 0, 1, 0 };
		memcpy(out.dir, t_us < kCutAt ? z : x, sizeof(out.dir)); memcpy(out.top, up, sizeof(up));
		return true;
	}
	void CameraSpan(int64_t t_us, int64_t reach_us, int64_t& t0_us, int64_t& t1_us) const override
	{
		CFakeModel::CameraSpan(t_us, reach_us, t0_us, t1_us);
		if (t_us < kCutAt) t1_us = std::min(t1_us, kCutAt - 1); else t0_us = std::max(t0_us, kCutAt);
	}
};
// Looks along 'from' degrees, turns by 'turn' degrees in 'time', then stands again.
class CFlickModel : public CFakeModel
{
public:
	float from, turn, pitch; int64_t begin, time;
	bool RecCamera(int64_t t_us, SEdRecCamera& out) const override
	{
		if (!CFakeModel::RecCamera(t_us, out)) return false;
		const float part = t_us <= begin ? 0.f : t_us >= begin + time ? 1.f : (float)(t_us - begin) / (float)time;
		SCamPose p;
		EdPoseFromAngles(out.pos, from + turn * part, pitch, 0, 60, p);
		memcpy(out.dir, p.dir, sizeof(out.dir)); memcpy(out.top, p.top, sizeof(out.top));
		return true;
	}
};
// A fast turn (review of round 1): never more in one picture than the triangle gives, always forward, the whole way.
static void test_smooth_flick()
{
	struct SCase { float from, turn, pitch; int64_t time; float most; };
	// most: of the recorded step of one picture at 60 a second. A triangle of 0.3 s takes 0.89 of the speed of a turn that
	// lasts 200 ms, 0.56 of 100 ms, 0.31 of 50 ms, so half is in reach of the short one only.
	const SCase cases[] = { { 10, 180, 0, 50000, 0.35f }, { 10, -180, 5, 50000, 0.35f }, { 170, 179, 20, 100000, 0.6f }, { -100, 300, 10, 200000, 0.93f }, { 100, -300, -60, 200000, 0.93f } };
	for (const SCase& c : cases)
	{
		CFlickModel m;
		Load(m, 100 * kSecond);
		m.from = c.from; m.turn = c.turn; m.pitch = c.pitch; m.begin = 101 * kSecond; m.time = c.time;
		const int64_t picture = 16667;
		const float recorded = fabsf(c.turn) * (float)std::min(picture, c.time) / (float)c.time, sign = c.turn < 0 ? -1.f : 1.f;
		float most = 0, least = 0, sum = 0, last = 0;
		for (int i = -15; i <= 35; ++i)
		{
			SEdCamOut o;
			EdCamFirstSmooth(m, m.begin + i * picture, 16.f / 9, 0.3f, o);
			CHECK(Square(o.pose) && Near(o.pose.pitch_deg, c.pitch, 0.01f) && Near(o.pose.roll_deg, 0, 0.01f));
			const float yaw = atan2f(o.pose.dir[0], o.pose.dir[2]) * 57.29578f;
			float step = yaw - last;
			step -= 360 * floorf(step / 360 + 0.5f);
			last = yaw;
			if (i == -15) continue;
			most = std::max(most, step * sign); least = std::min(least, step * sign); sum += step;
		}
		printf("  turn %.0f in %d ms: %.1f degrees in a picture recorded, %.1f smooth\n", c.turn, (int)(c.time / 1000), recorded, most);
		CHECK(most < recorded * c.most && least > -0.01f && Near(sum, c.turn, 0.05f));
	}
}
static void test_smooth_first_person()
{
	CJitterModel m;
	Load(m, 100 * kSecond);
	SEdCamOut raw, flat, smooth, again;
	// No kernel: the recording itself.
	EdCamFirstSmooth(m, 101 * kSecond, 16.f / 9, 0, flat);
	EdCamFirst(m, 101 * kSecond, 16.f / 9, raw);
	CHECK(SameOut(raw, flat));
	// 0.2 s: the shake is gone to a tenth, the position stays the recorded one, the picture stays square.
	float worst_raw = 0, worst_smooth = 0;
	for (int i = 0; i < 200; ++i)
	{
		const int64_t t = 101 * kSecond + i * 7919;
		CFakeModel calm;                                         // the same take without the shake
		Load(calm, 100 * kSecond);
		SEdCamOut truth;
		EdCamFirst(calm, t, 16.f / 9, truth);
		EdCamFirst(m, t, 16.f / 9, raw);
		EdCamFirstSmooth(m, t, 16.f / 9, 0.2f, smooth);
		worst_raw = std::max(worst_raw, Angle(raw.pose.dir, truth.pose.dir));
		worst_smooth = std::max(worst_smooth, Angle(smooth.pose.dir, truth.pose.dir));
		CHECK(Gap(smooth.pose.pos, raw.pose.pos) == 0 && Square(smooth.pose) && smooth.fov_y_deg == raw.fov_y_deg);
	}
	printf("  shake %.3f degrees raw, %.3f smoothed\n", worst_raw, worst_smooth);
	CHECK(worst_raw > 1.5f && worst_smooth < worst_raw * 0.1f);
	// A pure function of t: the same bytes in any order of the times.
	std::vector<int64_t> times;
	for (int i = 0; i < 200; ++i) times.push_back(100 * kSecond + Random(300 * 1000) * 1000LL);
	std::vector<SEdCamOut> forward(times.size());
	for (size_t i = 0; i < times.size(); ++i) EdCamFirstSmooth(m, times[i], 16.f / 9, 0.3f, forward[i]);
	for (size_t i = times.size(); i-- > 0;) { EdCamFirstSmooth(m, times[i], 16.f / 9, 0.3f, again); CHECK(SameOut(again, forward[i])); }
	// The widest kernel is 0.3 s; a shot of kind first uses its view.lag.
	EdCamFirstSmooth(m, 101 * kSecond, 16.f / 9, 0.3f, smooth);
	EdCamFirstSmooth(m, 101 * kSecond, 16.f / 9, 5.f, again);
	CHECK(SameOut(smooth, again));
	SCamShot shot = {};
	shot.kind = eShotFirst; shot.t_in = 100 * kSecond; shot.t_out = 110 * kSecond; shot.view.lag = 0.3f; shot.path = CamDefaultPath();
	EdCamShot(shot, m, 101 * kSecond, again);
	CHECK(Gap(again.pose.dir, smooth.pose.dir) < 1e-6f);
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewPath;
	SEdProject p = {};
	p.shots.push_back(shot);
	EdCamera(s, p, m, 101 * kSecond, 16.f / 9, again);
	CHECK(Gap(again.pose.dir, smooth.pose.dir) < 1e-6f && again.shot == 0);
	// Near a cut nothing of the other side comes in, the turn of 90 degrees stays a jump, and near it the
	// smoothing goes down to the recording itself.
	CCutModel cut;
	Load(cut, 100 * kSecond);
	for (int side = 0; side < 2; ++side)
	{
		const int64_t at[] = { kCutAt - 1, kCutAt - 20000, kCutAt - 100000, kCutAt, kCutAt + 20000, kCutAt + 100000 };
		for (int i = 0; i < 3; ++i)
		{
			const int64_t t = at[side * 3 + i];
			EdCamFirst(cut, t, 16.f / 9, raw);
			EdCamFirstSmooth(cut, t, 16.f / 9, 0.3f, smooth);
			CHECK(Angle(raw.pose.dir, smooth.pose.dir) < 0.01f);
		}
	}
	// Near the end of a level the kernel keeps to what the model knows: no sample of the load.
	EdCamFirstSmooth(m, 812 * kSecond - 1000, 16.f / 9, 0.3f, smooth);
	CHECK(smooth.pose.mask != 0 && Square(smooth.pose));
}

// P26c: the third person view moves like follow: the wheel sets the distance, the right drag the offsets.
static void test_third_orbit()
{
	SEdView v;
	EdViewDefaults(v);
	SCamView third = EdThirdViewOf(v);
	CHECK(third.distance == 2.5f && third.height == 1.5f && third.lag == 0.15f && third.yaw == 0 && third.pitch == 0);
	SEdView zero = {};
	third = EdThirdViewOf(zero);
	CHECK(third.distance == 2.5f && third.height == 1.5f);       // a state that never had the defaults
	SEdHeld none = {};
	v.active = eViewThird;
	EdFreeCamStep(v, none, 0, 0, 1, 0.016f);  CHECK(Near(v.third_dist, 2.0f, 1e-5f));
	EdFreeCamStep(v, none, 0, 0, 100, 0.016f); CHECK(v.third_dist == kEdFollowMin);
	EdFreeCamStep(v, none, 0, 0, -100, 0.016f); CHECK(v.third_dist == kEdFollowMax);
	const float fly = v.fly_speed, follow = v.follow_dist;
	EdFreeCamStep(v, none, 400, 200, 0, 0.016f);
	CHECK(Near(v.third_yaw, 57.29578f, 1e-3f) && Near(v.third_pitch, 28.64789f, 1e-3f) && v.fly_speed == fly && v.follow_dist == follow && v.follow_yaw == 0);
	EdFreeCamStep(v, none, 0, 9000, 0, 0.016f); CHECK(v.third_pitch == kEdMaxPitch);
	EdFreeCamStep(v, none, 0, -90000, 0, 0.016f); CHECK(v.third_pitch == -kEdMaxPitch);
	zero.active = eViewThird;
	EdFreeCamStep(zero, none, 0, 0, 1, 0.016f);
	CHECK(Near(zero.third_dist, 2.0f, 1e-5f) && zero.third_height == 1.5f);
	// The view's camera is EdCamThird with these values.
	CFakeModel m;
	Load(m, 100 * kSecond);
	SEdState s = {};
	s.view = v; s.view.third_pitch = 12; s.view.third_dist = 6;
	SEdProject p = {};
	SEdCamOut o, q;
	EdCamera(s, p, m, 103 * kSecond, 16.f / 9, o);
	EdCamThird(m, 103 * kSecond, EdThirdViewOf(s.view), q);
	CHECK(SameOut(o, q) || (!memcmp(o.pose.pos, q.pose.pos, sizeof(float) * 16) && o.pose.mask == q.pose.mask));
	s.view.third_yaw = 0; s.view.third_pitch = 0;
	SEdCamOut level;
	EdCamera(s, p, m, 103 * kSecond, 16.f / 9, level);
	s.view.third_yaw = 30;
	EdCamera(s, p, m, 103 * kSecond, 16.f / 9, o);
	CHECK(NearTurn(o.pose.yaw_deg - level.pose.yaw_deg, 30, 1e-2f));
}

// P26c, extra K.2: a freeze shot holds the world at its begin in the path view; the model is told only when that changes.
static void test_freeze_world()
{
	CFakeModel m;
	Load(m, 100 * kSecond);
	SEdProject p = {};
	p.shots.push_back(PathShot(110 * kSecond, 3, eLookNone));   // 110 to 114 s
	SCamShot freeze = PathShot(0, 3, eLookNone);
	freeze.kind = eShotFreeze; freeze.t_in = 120 * kSecond; freeze.t_out = 130 * kSecond; freeze.t_first = 0;
	p.shots.push_back(freeze);
	CHECK(EdFrozenAt(p, 119 * kSecond) == -1 && EdFrozenAt(p, 112 * kSecond) == -1 && EdFrozenAt(p, 120 * kSecond) == 120 * kSecond);
	CHECK(EdFrozenAt(p, 125 * kSecond) == 120 * kSecond && EdFrozenAt(p, 130 * kSecond) == 120 * kSecond && EdFrozenAt(p, 130 * kSecond + 1) == -1);
	SEdState s = {};
	EdViewDefaults(s.view);
	CHECK(EdWorldTime(s, p, 125 * kSecond) == 125 * kSecond);  // first person: the world goes on
	s.view.active = eViewPath;
	CHECK(EdWorldTime(s, p, 125 * kSecond) == 120 * kSecond && EdWorldTime(s, p, 112 * kSecond) == 112 * kSecond);
	m.log.clear();
	s.play.t_us = 121 * kSecond; EdShowWorld(s, p, m, true);
	s.play.t_us = 123 * kSecond; EdShowWorld(s, p, m, true);  // the world stands: nothing new to show
	s.play.t_us = 129 * kSecond; EdShowWorld(s, p, m, false);
	CHECK(m.log.size() == 1 && m.log[0] == "Show 120000000" && s.play.frozen && s.play.frozen_us == 120 * kSecond);
	s.play.t_us = 131 * kSecond; EdShowWorld(s, p, m, true);
	CHECK(m.log.size() == 2 && m.log[1] == "Show 131000000" && !s.play.frozen);
	s.play.t_us = 132 * kSecond; EdShowWorld(s, p, m, false);  // no seek, no freeze: the caller showed it
	CHECK(m.log.size() == 2);
	// A switch of the view in the freeze, without a seek, is shown.
	s.play.t_us = 125 * kSecond; EdShowWorld(s, p, m, true);
	s.view.active = eViewFirst; EdShowWorld(s, p, m, false);
	CHECK(m.log.size() == 4 && m.log[2] == "Show 120000000" && m.log[3] == "Show 125000000" && !s.play.frozen);
	s.view.active = eViewPath; EdShowWorld(s, p, m, false);
	CHECK(m.log.size() == 5 && m.log[4] == "Show 120000000");
	// Past the end of its level the freeze shot's camera runs on, though the picture of a later time would be held.
	m.held_from = 812 * kSecond; m.held_to = 813 * kSecond;
	p.shots[1].t_in = 810 * kSecond; p.shots[1].t_out = 816 * kSecond;
	SEdCamOut at, want;
	EdCamera(s, p, m, 812 * kSecond + kSecond / 2, 16.f / 9, at);
	EdCamShot(p.shots[1], m, 812 * kSecond + kSecond / 2, want);
	CHECK(want.pose.mask != 0 && !memcmp(at.pose.pos, want.pose.pos, sizeof(at.pose.pos)));
}

// The camera's speed along a path (the inspector and the hover read-out show it).
static void test_path_speed()
{
	SCamShot shot = {};
	shot.kind = eShotPath; shot.t_in = shot.t_first = 50 * kSecond; shot.t_out = 55 * kSecond; shot.path = CamDefaultPath();
	shot.path.curve = eCurveLinear;
	SCamKey k = CamDefaultKey();
	shot.path.key.push_back(k);
	k.t_us = 5 * kSecond; k.pos[0] = 6; k.pos[2] = 8;           // 10 m in 5 s
	shot.path.key.push_back(k);
	CHECK(Near(EdPathSpeed(shot, 52 * kSecond), 2, 0.02f) && Near(EdPathSpeed(shot, 50 * kSecond), 2, 0.02f) && Near(EdPathSpeed(shot, 55 * kSecond), 2, 0.02f));
	CHECK(EdPathSpeed(shot, 49 * kSecond) == 0 && EdPathSpeed(shot, 56 * kSecond) == 0);
	shot.path.key[1].mask = eCamDir;                            // no position channel at the second key: the camera stands
	shot.path.key[0].mask = eCamDir;
	CHECK(EdPathSpeed(shot, 52 * kSecond) == 0);
	shot.kind = eShotThird;
	CHECK(EdPathSpeed(shot, 52 * kSecond) == 0);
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
	run("fov_rule", test_fov_rule);
	run("recorded_camera_segments", test_recorded_camera_segments);
	run("poses", test_poses);
	run("every_view_is_a_function_of_time", test_every_view_is_a_function_of_time);
	run("first_person", test_first_person);
	run("third_person", test_third_person);
	run("follow_and_lag", test_follow_and_lag);
	run("shots_and_fallback", test_shots_and_fallback);
	run("cache", test_cache);
	run("cache_of_alike_paths", test_cache_of_alike_paths);
	run("flying", test_flying);
	run("smooth_flick", test_smooth_flick);
	run("smooth_first_person", test_smooth_first_person);
	run("third_orbit", test_third_orbit);
	run("freeze_world", test_freeze_world);
	run("path_speed", test_path_speed);
	if (g_fail) { printf("FAILED: %d checks\n", g_fail); return 1; }
	printf("all ok\n");
	return 0;
}
