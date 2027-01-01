// Standalone test of the demo editor's contract (xrGame/srm_demo/ed/SrmEdTypes.h, SrmEdState.h) and of the fake
// model that the editor's tests and preview pages run against. From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_ed_fake_test"
//   intermediate/srm_tests_bin/srm_ed_fake_test/srm_ed_fake_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".

#include <stdio.h>
#include <float.h>
#include <type_traits>
#include "xrGame/srm_ui/SrmSpeedMap.inl"
#include "xrGame/srm_ui/SrmCamPath.inl"
#include "srm_ed_fake_model.h"
#include "xrGame/srm_demo/ed/SrmEdState.h"
#include "srm_demo/format/SrmIndex.h"                 // only here: the editor's numbers must be the file's
#include "srm_demo/format/SrmStructure.h"

using namespace srmd::ed;

static int g_fail = 0;
#define CHECK(cond) check((cond), #cond, __LINE__)
static void check(bool ok, const char* what, int line) { if (!ok && ++g_fail <= 40) printf("  FAIL line %d: %s\n", line, what); }

static const int64_t kSecond = 1000000;

static_assert(eSegMenu == (int)srmd::SEG_MENU && eSegLoading == (int)srmd::SEG_LOADING && eSegLevel == (int)srmd::SEG_LEVEL &&
	eSegSequence == (int)srmd::SEG_SEQUENCE && eSegGap == (int)srmd::SEG_GAP, "segment kinds");
static_assert(eMarkRunStart == (int)srmd::MARK_RUN_START && eMarkSplit == (int)srmd::MARK_SPLIT && eMarkFinish == (int)srmd::MARK_FINISH &&
	eMarkTimerReset == (int)srmd::MARK_TIMER_RESET && eMarkLevelChange == (int)srmd::MARK_LEVEL_CHANGE && eMarkQuickLoad == (int)srmd::MARK_QUICK_LOAD &&
	eMarkSaveWritten == (int)srmd::MARK_SAVE_WRITTEN && eMarkDeath == (int)srmd::MARK_DEATH && eMarkPause == (int)srmd::MARK_PAUSE &&
	eMarkDropped == (int)srmd::MARK_DROPPED && eMarkIgtSetback == (int)srmd::MARK_IGT_SETBACK && eMarkSleepGap == (int)srmd::MARK_SLEEP_GAP &&
	eMarkFeature == (int)srmd::MARK_FEATURE && eMarkTeleport == (int)srmd::MARK_TELEPORT && eMarkVidmode == (int)srmd::MARK_VIDMODE &&
	eMarkSaveLoaded == (int)srmd::MARK_SAVE_LOADED, "mark kinds");
static_assert(eFileClosed == (int)srmd::ST_CLOSED && eFileNotClosed == (int)srmd::ST_NOT_CLOSED && eFileAltered == (int)srmd::ST_ALTERED, "file states");
static_assert(ePickActor == (int)srmui::eLookActor && ePickPuppet == (int)srmui::eLookPuppet && ePickPoint == (int)srmui::eLookPoint, "a pick is a look-at target");
static_assert(std::is_aggregate<SEdState>::value && std::is_aggregate<SEdProject>::value, "plain data");

// Runs the model until the level is there; returns how often it was busy.
static int wait_until_loaded(CFakeModel& m)
{
	int n = 0;
	float percent = -1, last = -1;
	while (m.Busy(&percent)) { CHECK(percent > last && percent < 100); last = percent; if (++n > 1000) break; }
	return n;
}
static bool same(const SEdActor& a, const SEdActor& b) { return !memcmp(a.pos, b.pos, sizeof(a.pos)) && !memcmp(a.vel, b.vel, sizeof(a.vel)) && a.yaw == b.yaw && a.pitch == b.pitch; }

static void test_state_is_plain_data()
{
	SEdState s = {};                                      // how the packages begin: everything zero, nothing selected
	CHECK(s.sel.kind == eSelNone && s.drag.kind == eDragNone && s.dialog == eDialogNone && s.sel.keys.empty());
	s.drag.before.ranges.push_back(SEdRange());
	SEdState copy = s;
	CHECK(copy.drag.before.ranges.size() == 1);
	SEdCmd c = { CMD_SEEK, 0, 5 * kSecond, { 0 }, "" };
	CHECK(c.id < CMD_COUNT && c.t == 5 * kSecond);
}

static void test_take()
{
	CFakeModel m;
	SEdInfo info; m.Info(info);
	CHECK(info.length_us == (43 * 60 + 12) * kSecond && info.state == eFileNotClosed);
	CHECK(info.sealed_us < info.length_us);

	int levels = 0, loads = 0, gaps = 0; int64_t end = 0; std::vector<std::string> names;
	for (int i = 0; i < m.SegmentCount(); ++i)
	{
		SEdSegment s; m.Segment(i, s);
		CHECK(s.t0_us == end && s.t1_us > s.t0_us);       // without a hole
		end = s.t1_us;
		if (s.kind == eSegLoading) ++loads;
		if (s.kind == eSegGap) ++gaps;
		if (s.kind != eSegLevel) continue;
		CHECK(s.level[0] != 0);
		++levels;
		if (names.empty() || names.back() != s.level) names.push_back(s.level);
	}
	CHECK(end == info.length_us && names.size() == 3 && levels == 4 && loads == 3 && gaps == 1);   // the gap cuts one level in two

	unsigned kinds = 0; int64_t before = 0; bool tail = false;
	for (int i = 0; i < m.MarkCount(); ++i)
	{
		SEdMark k; m.Mark(i, k);
		CHECK(k.t_us >= before && k.t_us <= info.length_us && k.text[0]);
		CHECK(k.unsealed == (k.t_us > info.sealed_us));
		before = k.t_us; kinds |= 1u << k.kind; tail = tail || k.unsealed;
	}
	CHECK(kinds == 0x1FFFEu && tail);                     // 1 to 16
	SEdSegment s; memset(&s, 1, sizeof(s)); m.Segment(99, s); CHECK(s.t1_us == 0);
	SEdMark k; memset(&k, 1, sizeof(k)); m.Mark(-1, k); CHECK(k.kind == 0 && k.t_us == 0);
}

static void test_show_and_busy()
{
	CFakeModel m;
	float percent;
	CHECK(m.ShownTime() == 0 && !m.Busy(&percent));
	m.Show(5 * kSecond);                                  // the menu needs no level
	CHECK(!m.Busy(&percent) && m.ShownTime() == 5 * kSecond);
	SEdActor a; CHECK(!m.Actor(5 * kSecond, a) && !a.present);
	m.Show(100 * kSecond);                                // the first level: a load
	CHECK(!m.Actor(100 * kSecond, a) && m.ShownTime() == 5 * kSecond);
	CHECK(wait_until_loaded(m) == m.busy_calls && m.ShownTime() == 100 * kSecond);
	CHECK(m.Actor(100 * kSecond, a) && a.present);
	m.Show(700 * kSecond); CHECK(!m.Busy(0));             // the same level
	m.Show(900 * kSecond); CHECK(m.Busy(0));              // another one, and back before it is there
	m.Show(701 * kSecond); CHECK(!m.Busy(0) && m.ShownTime() == 701 * kSecond && m.Actor(701 * kSecond, a));
	m.Show(900 * kSecond); CHECK(m.Busy(0)); m.Show(910 * kSecond);          // another time of the level while it loads: the load goes on
	CHECK(wait_until_loaded(m) == m.busy_calls - 1 && m.ShownTime() == 910 * kSecond);
	CHECK(!m.Actor(700 * kSecond, a) && m.Actor(1750 * kSecond, a));     // outside the loaded level; behind the gap
	CHECK(!m.Actor(1500 * kSecond, a));                   // the gap
	m.Show(1750 * kSecond); CHECK(!m.Busy(0));
	m.Show(815 * kSecond); CHECK(!m.Busy(0) && m.Actor(900 * kSecond, a));   // a loading screen leaves the level where it is
	m.Show(-5); CHECK(m.ShownTime() == 0);
	m.Show(99999 * kSecond); wait_until_loaded(m); CHECK(m.ShownTime() == (43 * 60 + 12) * kSecond);

	CFakeModel n;                                         // a level that is not installed
	for (size_t i = 0; i < n.segments.size(); ++i) if (n.segments[i].kind == eSegLevel) n.segments[i].installed = false;
	n.Show(100 * kSecond);
	CHECK(!n.Busy(0) && n.ShownTime() == 100 * kSecond && !n.Actor(100 * kSecond, a));
}

static void test_facts_are_functions_of_time()
{
	CFakeModel m;
	m.Show(100 * kSecond); wait_until_loaded(m);
	std::vector<SEdActor> forward;
	for (int i = 0; i < 400; ++i) { SEdActor a; CHECK(m.Actor(100 * kSecond + i * 100000, a)); forward.push_back(a); }
	for (int i = 399; i >= 0; --i) { SEdActor a; CHECK(m.Actor(100 * kSecond + i * 100000, a) && same(a, forward[i])); }
	float far_x = 0, worst = 0;
	for (int i = 0; i < 399; ++i)
	{
		const SEdActor& a = forward[i]; const SEdActor& b = forward[i + 1];
		far_x = fabsf(a.pos[0]) > far_x ? fabsf(a.pos[0]) : far_x;
		for (int c = 0; c < 3; ++c)                       // the velocity is that of the track
		{
			const float off = fabsf((b.pos[c] - a.pos[c]) - 0.05f * (a.vel[c] + b.vel[c]));
			worst = off > worst ? off : worst;
		}
		const float yaw = a.yaw * 0.0174532925f;
		CHECK(fabsf(sinf(yaw) * a.vel[2] - cosf(yaw) * a.vel[0]) < 1e-3f && sinf(yaw) * a.vel[0] + cosf(yaw) * a.vel[2] > 0);    // looks where it walks
	}
	CHECK(far_x > 5 && worst < 2e-3f);

	SEdRecCamera r;
	CHECK(m.RecCamera(100 * kSecond, r) && r.present && r.fov > 1 && r.aspect == 0.5625f);
	float len = 0, dot = 0;
	for (int c = 0; c < 3; ++c) { len += r.dir[c] * r.dir[c]; dot += r.dir[c] * r.top[c]; }
	CHECK(fabsf(len - 1) < 1e-5f && fabsf(dot) < 1e-5f && r.pos[1] > forward[0].pos[1] + 1);

	float p[3], q[3];
	CHECK(m.Target(srmui::eLookActor, "", 0, 100 * kSecond, p) && p[0] == forward[0].pos[0]);
	CHECK((int)m.puppets.size() == 3);
	CHECK(m.Target(srmui::eLookPuppet, m.puppets[0].name, 0, 100 * kSecond, p) && m.Target(srmui::eLookPuppet, m.puppets[0].name, 1, 100 * kSecond, q) && p[0] != q[0]);
	CHECK(m.Target(srmui::eLookPuppet, m.puppets[0].name, 0, 101 * kSecond, q) && p[0] != q[0]);      // it moves
	CHECK(!m.Target(srmui::eLookPuppet, "nobody", 0, 100 * kSecond, p));
	const SFakePuppet& shortlived = m.puppets[2];
	CHECK(m.Target(srmui::eLookPuppet, shortlived.name, shortlived.ordinal, shortlived.t0_us, p));
	CHECK(!m.Target(srmui::eLookPuppet, shortlived.name, shortlived.ordinal, shortlived.t1_us, p));
}

static void test_rays()
{
	CFakeModel m;
	m.Show(100 * kSecond); wait_until_loaded(m);
	const float up[3] = { 0, 10, 0 }, down[3] = { 0, -1, 0 }, sky[3] = { 0, 1, 0 };
	CHECK(fabsf(m.RayStatic(up, down, 50) - 10) < 1e-4f);
	CHECK(m.RayStatic(up, down, 4) == 4 && m.RayStatic(up, sky, 50) == 50);
	const float inside[3] = { 0, 1.5f, 0 }, north[3] = { 0, 0, 1 };
	CHECK(fabsf(m.RayStatic(inside, north, 50) - kFakeWallMin[2]) < 1e-4f);      // the wall

	SEdPick pick;
	SEdActor a; m.Actor(100 * kSecond, a);
	const float above[3] = { a.pos[0], 20, a.pos[2] };
	CHECK(m.Pick(above, down, 100 * kSecond, pick) && pick.kind == ePickActor && fabsf(pick.distance - (20 - 1 - kFakeRadius)) < 1e-3f);
	float p[3];
	CHECK(m.Target(srmui::eLookPuppet, m.puppets[1].name, m.puppets[1].ordinal, 100 * kSecond, p));
	const float over[3] = { p[0], 20, p[2] };
	CHECK(m.Pick(over, down, 100 * kSecond, pick) && pick.kind == ePickPuppet && pick.ordinal == m.puppets[1].ordinal && !strcmp(pick.name, m.puppets[1].name));
	const float aside[3] = { 80, 20, 80 };
	CHECK(m.Pick(aside, down, 100 * kSecond, pick) && pick.kind == ePickPoint && fabsf(pick.point[1]) < 1e-4f && pick.point[0] == 80);
	CHECK(!m.Pick(aside, sky, 100 * kSecond, pick) && pick.kind == ePickNothing);
}

static void test_commands_are_logged()
{
	CFakeModel m;
	m.Show(7 * kSecond);
	m.SetHud(0x3800, true);
	m.SetSound(true);
	SEdProject p = {}; SEdRange range = {}; strcpy_s(range.name, "r1"); range.t_in = 100 * kSecond; range.t_out = 110 * kSecond;
	p.ranges.push_back(range);
	SEdRenderParams r = {}; r.width = 1920; r.height = 1080; r.fps_num = 60; r.fps_den = 1;
	SEdJob job;
	m.StartRender(p, 1, r); m.Job(job); CHECK(!job.running && job.message[0]);        // no such range
	m.StartRender(p, 0, r); m.Job(job); CHECK(job.running && job.frames == 600 && job.frame == 0);
	m.job.frame = 30; m.Job(job); CHECK(job.frame == 30);
	m.CancelRender(); m.Job(job); CHECK(!job.running);
	// P26c: the probe and memory check, pending first when asked to; pictures need no encoder. One picture (K.5).
	SEdRenderCheck answer;
	m.check_pending = 1;
	m.RenderCheck(p, 0, r, answer); CHECK(answer.encoder == 0 && answer.memory == 0);
	m.RenderCheck(p, 0, r, answer); CHECK(answer.encoder == 1 && answer.memory == 1 && answer.frames == 600 && answer.largest_mib == 455);
	m.check_answer.encoder = 2; strcpy_s(m.check_answer.message, "no encoder");
	r.output = eOutPng;
	m.RenderCheck(p, -1, r, answer); CHECK(answer.encoder == 1 && !strcmp(answer.encoder_name, "image sequence") && !answer.message[0]);
	m.StartFrame(p, 0, 103 * kSecond, r); m.Job(job); CHECK(job.running && job.frames == 1 && strstr(job.message, ".png"));
	m.job.running = false;

	char text[2048] = "x";
	m.StartCheck();
	int polls = 0;
	while (!m.CheckText(text, sizeof(text)) && polls < 100) { CHECK(text[0] == 0); ++polls; }
	CHECK(polls == m.check_calls && strstr(text, "does not decide whether a run is valid"));
	char small_text[8]; CHECK(m.CheckText(small_text, sizeof(small_text)) && strlen(small_text) == 7);

	std::string s;
	CHECK(!m.ReadFile(eFolderProjects, "a_b-1", s) && m.WriteFile(eFolderProjects, "a_b-1", "text") && m.ReadFile(eFolderProjects, "a_b-1", s) && s == "text");
	CHECK(!m.ReadFile(eFolderCampaths, "a_b-1", s) && s == "text");                   // another folder; out untouched
	CHECK(!m.WriteFile(eFolderProjects, "..\\up", "x") && !m.WriteFile(5, "a", "x") && !m.WriteFile(eFolderProjects, "", "x"));
	m.WriteFile(eFolderProjects, "0", "x");
	char names[4][64];
	CHECK(m.ListFiles(eFolderProjects, names, 4) == 2 && !strcmp(names[0], "0") && !strcmp(names[1], "a_b-1"));
	CHECK(m.ListFiles(eFolderProjects, names, 1) == 1 && m.ListFiles(eFolderKeys, names, 4) == 0);
	m.CloseDemo();

	const char* expected[] = { "Show 7000000", "SetHud 3800 1", "SetSound 1", "StartRender 1 1920x1080", "StartRender 0 1920x1080", "CancelRender",
		"RenderCheck 0 1920x1080 0", "RenderCheck 0 1920x1080 0", "RenderCheck -1 1920x1080 3", "StartFrame 0 103000000 1920x1080 3 0", "StartCheck",
		"ReadFile 0 a_b-1", "WriteFile 0 a_b-1", "ReadFile 0 a_b-1", "ReadFile 1 a_b-1", "WriteFile 0 ..\\up", "WriteFile 5 a", "WriteFile 0 ", "WriteFile 0 0",
		"ListFiles 0", "ListFiles 0", "ListFiles 3", "CloseDemo" };
	CHECK(m.log.size() == sizeof(expected) / sizeof(expected[0]));
	for (size_t i = 0; i < m.log.size() && i < sizeof(expected) / sizeof(expected[0]); ++i)
		if (m.log[i] != expected[i]) { printf("  log %d: \"%s\"\n", (int)i, m.log[i].c_str()); CHECK(false); }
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
	run("state_is_plain_data", test_state_is_plain_data);
	run("take", test_take);
	run("show_and_busy", test_show_and_busy);
	run("facts_are_functions_of_time", test_facts_are_functions_of_time);
	run("rays", test_rays);
	run("commands_are_logged", test_commands_are_logged);
	if (g_fail) { printf("FAILED: %d checks\n", g_fail); return 1; }
	printf("all ok\n");
	return 0;
}
