// Standalone test of srm_demo/dev/SrmTrueRta.h (the true RTA of a lockstep take, the design,
// R5 and R10): the panel's time text read and written as the timer writes it,
// the end of the run from the marks, and W(e) - W(e - v) over a real pace map. From the root of the repository, the
// second one as the game calculates:
//
//   cmd /c "xr_3da\tests\build_srm_test.bat srm_true_rta_test ../srm_demo/dev/SrmPaceMap.cpp"
//   set SRM_TEST_OUT=srm_true_rta_test_x87 and the same with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//   intermediate/srm_tests_bin/srm_true_rta_test/srm_true_rta_test.exe
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <random>
#include <string>
#include <vector>
#include "srm_demo/dev/SrmPaceMap.h"
#include "srm_demo/dev/SrmTrueRta.h"
#include "srm_demo/format/SrmIndex.h"
#include "srm_demo/format/SrmRecordsWorld.h"

using namespace srmd;

static int g_failed = 0, g_checks = 0;

static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_failed <= 60)
		printf("FAIL: %s\n", what.c_str());
	return ok;
}
static std::string num(int64_t v) { return std::to_string(v); }

static_assert(kRunMarkStart == MARK_RUN_START && kRunMarkFinish == MARK_FINISH && kRunMarkReset == MARK_TIMER_RESET, "mark kinds");

// The panel's own writer (SpeedrunTimer.cpp, format_time_value), with the double it uses, at 53 bits as the panel draws
// (SSrmPrecise).
static std::string panel(uint64_t us, int precision)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_53, _MCW_PC);
#endif
	const double seconds = double(us) / 1e6;
	static const unsigned factors[] = { 1, 10, 100, 1000, 10000 };
	const unsigned factor = factors[precision];
	const unsigned long long total = (unsigned long long)floor(seconds * double(factor) + 1e-6);
	const unsigned long long minutes = total / (60ULL * factor);
	const unsigned s = (unsigned)((total / factor) % 60ULL), f = (unsigned)(total % factor);
	char b[64];
	if (precision > 0)
		snprintf(b, sizeof(b), "%llu:%02u.%0*u", minutes, s, precision, f);
	else
		snprintf(b, sizeof(b), "%llu:%02u", minutes, s);
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	return b;
}

static void test_text()
{
	uint64_t us = 0;
	uint32_t d = 0;
	char out[64];
	check(PanelTimeParse("9:31.691", us, d) && us == 571691000 && d == 3, "parse 9:31.691");
	check(PanelTimeParse("0:00", us, d) && us == 0 && d == 0, "parse 0:00");
	check(PanelTimeParse("0:59.9999", us, d) && us == 59999900 && d == 4, "parse 4 decimals");
	check(PanelTimeParse("123:05.5", us, d) && us == (123 * 60 + 5) * 1000000ULL + 500000 && d == 1, "parse 123 minutes");
	const char* const bad[] = { "", "RTA", "1:5", "1:60", "01:00", "1:00.", "1:00.12345", "-1:00", "1:00 ", " 1:00", "1:00:00",
		"1.00", ":00", "1:0a", "1234567890:00", "1:00.1x", "+(0:01.000)" };
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
		check(!PanelTimeParse(bad[i], us, d), std::string("not a panel time: '") + bad[i] + "'");
	check(PanelTimeFormat(571691000, 3, out, sizeof(out)) && !strcmp(out, "9:31.691"), "format 9:31.691");
	check(PanelTimeFormat(571691999, 0, out, sizeof(out)) && !strcmp(out, "9:31"), "format truncates");
	check(PanelTimeFormat(0, 4, out, sizeof(out)) && !strcmp(out, "0:00.0000"), "format 0");
	check(!PanelTimeFormat(571691000, 3, out, 8) && !out[0], "format: too small a buffer");
	check(PanelTimeFormat(571691000, 3, out, 9) == 8, "format: just enough");

	// Every precision, values over the whole range: the text of the panel's own writer reads back and is written again
	// unchanged, and it reads as the value the panel truncated to.
	std::mt19937_64 rng(7);
	for (int precision = 0; precision <= 4; ++precision)
		for (int i = 0; i < 20000; ++i) {
			const uint64_t ms = i < 100 ? uint64_t(i) * 999 : rng() % (100ULL * 3600 * 1000);
			const std::string text = panel(ms * 1000, precision);
			const bool ok = PanelTimeParse(text.c_str(), us, d) && d == uint32_t(precision) && PanelTimeFormat(us, d, out, sizeof(out)) &&
				text == out;
			if (!check(ok, "panel text " + text + " reads and writes back"))
				break;
			uint64_t unit = 1000;
			for (int k = 0; k < precision && k < 3; ++k)
				unit /= 10;
			const uint64_t want = ms / unit * unit;			// ms of the value, truncated as the panel does
			if (!check(us == want * 1000, "panel text " + text + " is " + num(want) + " ms"))
				break;
		}
}

static void test_run_end()
{
	uint64_t e = 0;
	// Review finding 8: a take without a mark of a run is inside one run; the panel measures it from the list's time, as
	// the browser does from the end of the sealed records.
	check(RunEnd(nullptr, 0, 5) == 5, "no marks: the list's time");
	const SRunMark other[] = { { 10, MARK_SPLIT, 10 }, { 20, MARK_LEVEL_CHANGE, 20 } };
	check(RunEnd(other, 2, 50) == 50, "no run marks: the list's time");
	// Run 1 from 100 to its finish at 500, a reset at 600, run 2 from 700, a reset at 900, run 3 from 1000.
	const SRunMark m[] = { { 50, MARK_LEVEL_CHANGE, 50 }, { 100, MARK_RUN_START, 100 }, { 300, MARK_SPLIT, 300 }, { 500, MARK_FINISH, 500 },
		{ 600, MARK_TIMER_RESET, 600 }, { 700, MARK_RUN_START, 700 }, { 900, MARK_TIMER_RESET, 900 }, { 1000, MARK_RUN_START, 1000 } };
	const size_t n = sizeof(m) / sizeof(m[0]);
	const uint64_t at[][2] = { { 0, 0 }, { 99, 99 }, { 100, 100 }, { 499, 499 }, { 500, 500 }, { 501, 500 }, { 650, 500 },
		{ 700, 700 }, { 899, 899 }, { 900, 900 }, { 950, 900 }, { 1000, 1000 }, { 5000, 5000 } };
	for (size_t i = 0; i < sizeof(at) / sizeof(at[0]); ++i)
		check((e = RunEnd(m, n, at[i][0])) == at[i][1], "end of the run at " + num(at[i][0]) + ": " + num(e) + ", not " + num(at[i][1]));
	// A take that began inside a run: its finish ends it.
	const SRunMark late[] = { { 400, MARK_FINISH, 400 } };
	check((e = RunEnd(late, 1, 300)) == 300, "run before the take: running");
	check((e = RunEnd(late, 1, 450)) == 400, "run before the take: finished");
	// The RTA of a finish was taken at its last list before the mark: from the mark on the run ends there; before the
	// mark the list's own time counts (also the list at that time itself).
	const SRunMark taken[] = { { 100, MARK_RUN_START, 100 }, { 500, MARK_FINISH, 387 }, { 600, MARK_TIMER_RESET, 590 } };
	const uint64_t at2[][2] = { { 386, 386 }, { 387, 387 }, { 450, 450 }, { 500, 387 }, { 550, 387 }, { 700, 387 } };
	for (size_t i = 0; i < sizeof(at2) / sizeof(at2[0]); ++i)
		check((e = RunEnd(taken, 3, at2[i][0])) == at2[i][1], "taken: end at " + num(at2[i][0]) + ": " + num(e) + ", not " + num(at2[i][1]));
	const SRunMark odd[] = { { 500, MARK_FINISH, 900 } };
	check((e = RunEnd(odd, 1, 700)) == 500, "taken after its mark: the mark");
}

// Lists of a fake reader for RtaTakenUs: the list at or before t, and its time.
struct SFakeLists
{
	struct SL { uint64_t t; bool panel; };
	std::vector<SL> lists;
	uint64_t last;
	S2DCmd cmd[2];
	bool List2D(uint64_t t, S2DList& out)
	{
		const SL* found = nullptr;
		for (const SL& l : lists) if (l.t <= t) found = &l;
		if (!found) return false;
		last = found->t;
		memset(cmd, 0, sizeof(cmd));
		cmd[0].prim = PRIM_TEXT; cmd[0].group = found->panel ? 11 : 3; snprintf(cmd[0].text, sizeof(cmd[0].text), "RTA");
		cmd[1].prim = PRIM_TEXT; cmd[1].group = 11; snprintf(cmd[1].text, sizeof(cmd[1].text), "%s", found->panel ? "9:31.691" : "Loading");
		out.count = 2;
		out.cmd = cmd;
		return true;
	}
	uint64_t List2DTime() const { return last; }
};

// Review finding 8: the RTA a finish ends a run with was taken at the last list that shows the panel's label, not at a
// loading screen drawn after it; no such list: the mark's time.
static void test_taken()
{
	static_assert(kPanelPrimText == PRIM_TEXT && kPanelGroup == 11, "the panel's group and text");
	SFakeLists r;
	r.last = 0;
	r.lists = { { 100, true }, { 200, true }, { 300, false }, { 350, false }, { 400, true } };
	S2DList list;
	check(RtaTakenUs(r, 380, list) == 200, "taken: the loading lists after the panel's last list are passed (" + num(RtaTakenUs(r, 380, list)) + ")");
	check(RtaTakenUs(r, 250, list) == 200 && RtaTakenUs(r, 200, list) == 200 && RtaTakenUs(r, 450, list) == 400, "taken: a list with the panel");
	check(RtaTakenUs(r, 50, list) == 50, "taken: no list before: the mark's time");
	r.lists = { { 300, false }, { 350, false } };
	check(RtaTakenUs(r, 380, list) == 380, "taken: no list with the panel: the mark's time");
	r.lists.clear();
	for (uint64_t i = 1; i <= 100; ++i) r.lists.push_back({ i * 10, i == 1 });
	check(RtaTakenUs(r, 1000, list) == 1000, "taken: at most kRtaListsBack lists back");
	// A take without run marks: the panel's end at its last list and the browser's at the sealed end both are the
	// time asked for, so both measure W(e) - W(e - v) of a running run.
	const SRunMark none[] = { { 10, MARK_SPLIT, 10 } };
	check(RunEnd(none, 1, 777) == 777 && RunEnd(none, 0, 999) == 999, "no run marks: panel and browser measure a running run");
}

// W of the reader as TrueRtaUs takes it.
struct SW
{
	const CPaceMap& m;
	uint64_t PacedUs(uint64_t f) const { return m.Map(f); }
	uint64_t FileUs(uint64_t p) const { return m.Unmap(p); }
};

static const uint32_t kGame = FRF_ACTIVE | FRF_LEVEL_READY | FRF_RENDERED | FRF_TIMERS_DRIVEN | FRF_DRIVEN_BRANCH;

// 1000 frames of 10 ms ticks from 1 s on, the pictures 2 ms behind the F records; frames 301 to 336 took 15.25 ms each
// (the PC slowed down); then a 5 s load (real); then 1000 frames of 10 ms ticks that took 5 ms each (lockstep without
// real time). pic1, pic2: the pictures of both stretches.
static void build(CPaceMap& w, std::vector<uint64_t>& pic1, std::vector<uint64_t>& pic2)
{
	w.Begin(1u << 24);
	uint64_t t = 1000000;
	uint32_t tg = 100000, frame = 1;
	for (int i = 0; i < 1000; ++i) {
		t += !i ? 0 : i > 300 && i <= 336 ? 15250 : 10000;
		tg += i ? 10 : 0;
		SPaceFrame f = { t, t + 2000, kGame, tg, 10, frame++, 0 };
		pic1.push_back(f.picture_us);
		w.Frame(f);
	}
	t += 5000000;
	w.LoadStep();
	for (int i = 0; i < 1000; ++i) {
		t += i ? 5000 : 0;
		tg += i ? 10 : 50;
		SPaceFrame f = { t, t + 1000, kGame, tg, 10, frame++, 0 };
		pic2.push_back(f.picture_us);
		w.Frame(f);
	}
	w.End();
}

static void test_true_rta()
{
	CPaceMap id;
	id.Identity();
	const SW wi = { id };
	char out[64];
	std::mt19937_64 rng(11);
	for (int i = 0; i < 20000; ++i) {
		const uint64_t e = rng() % 4000000000ULL, v = rng() % 5000000000ULL;
		if (!check(TrueRtaUs(wi, e, v) == v, "identity: true RTA is the recorded one (" + num(e) + ", " + num(v) + ")"))
			break;
		const int precision = int(rng() % 5);
		const std::string text = panel(v / 1000 * 1000, precision);
		if (!check(TrueRtaText(wi, e, text.c_str(), out, sizeof(out)) && text == out, "identity: the text " + text + " stays"))
			break;
	}

	CPaceMap w;
	std::vector<uint64_t> pic1, pic2;
	build(w, pic1, pic2);
	const SW ww = { w };
	check(!w.IsIdentity(), "the test map is not the identity");
	const int64_t slow = w.RemovedUs(pic1[300], pic1[336]);
	check(slow == 36 * 5250, "the slow frames lose their extra time: " + num(slow));
	check(w.Map(pic1[0]) == pic1[0] && w.Map(500000) == 500000, "W is the identity up to the first picture");
	// Runs to the last picture of the first stretch: the slowdown is not in them, the time before the take is.
	const uint64_t end_file = pic1[999];
	const uint64_t end = w.Map(end_file);
	check(TrueRtaUs(ww, end, end_file - 500000) == end_file - 500000 - 36 * 5250, "a run that began before the take");
	check(TrueRtaUs(ww, end, end_file - 2000000) == end_file - 2000000 - 36 * 5250, "a run over the slowdown");
	check(TrueRtaUs(ww, end, 1000000) == 1000000, "a run after the slowdown");
	check(TrueRtaUs(ww, end, end_file + 3000000) == end_file + 3000000 - 36 * 5250, "a run that began 3 s before the take");
	// The second stretch is fast: its true RTA is longer than the raw one; the load stays as it was.
	const uint64_t last_file = pic2[998];
	const uint64_t last = w.Map(last_file);
	const uint64_t v = last_file - 1000000;
	check(TrueRtaUs(ww, last, v) == v - 36 * 5250 + 998 * 5000, "a fast stretch counts its game time: " + num(TrueRtaUs(ww, last, v)));
	// Everywhere: W(e) - W(e - v) is v less what W takes out of [e - v, e].
	for (int i = 0; i < 20000; ++i) {
		const uint64_t ef = rng() % (last_file + 2000000), vf = rng() % (ef + 1);
		const uint64_t ep = w.Map(ef), e_back = w.Unmap(ep);
		const int64_t want = int64_t(vf) - w.RemovedUs(e_back - vf, e_back);
		if (!check(int64_t(TrueRtaUs(ww, ep, vf)) == want, "true RTA at " + num(ef) + " of " + num(vf)))
			break;
	}
	// The text: a run from 1 s, recorded at the end of the first stretch, shows the paced value in the same form.
	const std::string raw = panel(end_file - 1000000, 3);
	check(raw == "0:10.181", "raw text " + raw);
	const char* const texts[][2] = { { raw.c_str(), "0:09.992" }, { "0:10.18", "0:09.99" }, { "0:10", "0:09" } };
	for (int i = 0; i < 3; ++i) {
		const bool ok = TrueRtaText(ww, end, texts[i][0], out, sizeof(out));
		check(ok && !strcmp(out, texts[i][1]), std::string("true text of ") + texts[i][0] + ": " + (ok ? out : "none") + ", not " + texts[i][1]);
	}
	memcpy(out, "keep", 5);
	check(!TrueRtaText(ww, end, "RTA", out, sizeof(out)) && !strcmp(out, "keep"), "a text that is no time stays");
	check(!TrueRtaText(ww, end, raw.c_str(), out, 8) && !strcmp(out, "keep"), "a buffer too small: nothing written");
}

static void test_loading_rows()
{
	S2DCmd cmd[13] = {};
	S2DVertex vtx[13] = {};
	const uint32_t labels[] = { 0, 3, 7, 9, 11 };
	const uint32_t value_indices[] = { 1, 6, 8, 10, 12 };
	const char* const values[] = { "0:10.179", "0:10.180", "0:10.181", "0:10.182", "IGT" };
	for (uint32_t i = 0; i < 5; ++i) {
		const uint32_t label = labels[i], value = value_indices[i];
		cmd[label].prim = cmd[value].prim = PRIM_TEXT;
		cmd[label].group = cmd[value].group = kPanelGroup;
		cmd[label].vertex_count = cmd[value].vertex_count = 1;
		cmd[label].first_vertex = label;
		cmd[value].first_vertex = value;
		vtx[label].x = 10.f;
		vtx[value].x = 90.f;
		snprintf(cmd[label].text, sizeof(cmd[label].text), "RTA");
		snprintf(cmd[value].text, sizeof(cmd[value].text), "%s", values[i]);
	}
	cmd[2].prim = PRIM_QUAD;
	cmd[2].group = 14;	// recorded level intro between the first and later passes
	cmd[4].prim = PRIM_QUAD;
	cmd[4].group = kPanelGroup;
	cmd[5].prim = PRIM_TEXT;
	cmd[5].group = 12;
	vtx[9].y = vtx[10].y = 30.f;	// a different row position

	S2DList list = { 1920, 1080, 0, 13, cmd, vtx, 13 };
	std::vector<uint32_t> hidden;
	const auto hide = [&hidden](uint32_t label, uint32_t value) { hidden.push_back(label); hidden.push_back(value); };
	const uint32_t kept = FindRtaValue(list, hide);
	check(kept == 8 && hidden == std::vector<uint32_t>{ 0, 1, 3, 6 },
		"only the last valid RTA at the panel position survives, even with commands between label and value");
	CPaceMap w;
	std::vector<uint64_t> pic1, pic2;
	build(w, pic1, pic2);
	char out[64];
	check(kept < list.count && TrueRtaText(SW{ w }, w.Map(pic1.back()), cmd[kept].text, out, sizeof(out)) && !strcmp(out, "0:09.992"),
		"the surviving loading row uses the last pass's value minus the 189 ms slowdown");

	hidden.clear();
	cmd[8].first_vertex = list.vertex_total;
	check(FindRtaValue(list, hide) == 6 && hidden == std::vector<uint32_t>{ 0, 1 },
		"an out-of-range vertex cannot identify a duplicate");

	hidden.clear();
	cmd[8].first_vertex = 8;
	memset(cmd[8].text, '0', sizeof(cmd[8].text));
	memcpy(cmd[8].text, "5:03.", 5);
	check(FindRtaValue(list, hide) == 6 && hidden == std::vector<uint32_t>{ 0, 1 },
		"an unterminated value cannot replace the last valid RTA");

	hidden.clear();
	list.cmd = cmd + 3;
	list.count = 4;
	check(FindRtaValue(list, hide) == 3 && hidden.empty(), "a single RTA row can also span intervening commands");
	cmd[5].group = kPanelGroup;
	snprintf(cmd[5].text, sizeof(cmd[5].text), "IGT");
	check(FindRtaValue(list, hide) == list.count && hidden.empty(), "panel text ends the search for that RTA label");
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	test_text();
	test_run_end();
	test_taken();
	test_true_rta();
	test_loading_rows();
	printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "passed", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
