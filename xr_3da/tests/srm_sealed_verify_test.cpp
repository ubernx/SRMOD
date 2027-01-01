// Standalone test: what the real writer and the real encoder of the sealed part make passes rule X18 of the verifier, whatever
// the PC does meanwhile. The clock is a fake one, as in srm_writer_test. From Git Bash at the root of the repository, plain and with
// the arithmetic of the game:
//
//   D=../srm_demo; R=../../tools/srm_demo_verify/rules
//   F="$R/SrmVerify.cpp $R/SrmReport.cpp $R/SrmPolicy.cpp $R/SrmRuleTable.cpp $R/SrmRuleX*.cpp $D/rec/SrmEncSealed.cpp $D/format/SrmSealed.cpp
//      $D/format/SrmSealedItems.cpp $D/format/SrmStructure.cpp $D/format/SrmRecordsWorld.cpp" and the files of srm_writer_test
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_sealed_verify_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
//   srm_sealed_verify_test.exe [runs] [first]	random takes, 25 from 0 on without an argument (about 2 minutes: a flush holds its seal in real time)
#include "srm_demo/rec/SrmWriter.h"
#include "srm_demo/rec/SrmEncSealed.h"
#include "../tools/srm_demo_verify/rules/SrmVerify.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <atomic>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (ok) return;
	if (++g_fail < 40) printf("FAIL: %s\n", what.c_str());
}

// ---------------------------------------------------------------------------------------------
// The writer with a fake clock
// ---------------------------------------------------------------------------------------------

static const uint64_t kFrequency = 10000000, kStart = 50000000000ull;
static std::atomic<uint64_t> g_time(kStart);

static uint64_t fake_now() { return g_time; }
static void fake_clocks(uint64_t c[8], bool& preempted)
{
	preempted = false;
	for (int i = 0; i < 8; ++i) c[i] = 1000 + i;
	c[0] = c[5] = g_time;
}
static bool fake_write(void* f, const void* p, uint32_t n) { DWORD got = 0; return WriteFile(f, p, n, &got, nullptr) && got == n; }
static bool fake_space(uint64_t& bytes) { bytes = 1ull << 50; return true; }
static void fake_sync(void*) {}
static const SWriterTest kFake = { fake_now, fake_clocks, fake_write, fake_space, fake_sync, true };

enum { RT_ANY = RT_EVIDENCE + 1, RT_HOLD, RT_FLOOD };
static std::atomic<int> g_hold(0);			// 1: hold when RT_HOLD comes; 2: it holds; 0: go on
static std::atomic<bool> g_no_room(false);	// the next key group is filled to its limit

struct SEvidence : ISrmStreamEncoder
{
	const std::vector<uint8_t> zeros = std::vector<uint8_t>(200000);
	void TakeStart(CGroupOut&) override {}
	void Fact(uint16_t type, uint64_t t, const void* p, uint32_t n, CGroupOut& out) override
	{
		if (type == RT_HOLD) {
			g_hold = 2;
			while (g_hold) Sleep(0);
		} else if (type == RT_FLOOD) {
			uint32_t count;
			memcpy(&count, p, sizeof(count));
			while (count--) out.Put(BT_CAM, t, 100, zeros.data(), zeros.size());
		} else {
			out.Put(BT_INPUT, t, 100, p, n);
		}
	}
	void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) override {}
	void Key(uint64_t t, CGroupOut& out) override
	{
		if (!g_no_room.exchange(false)) return;
		while (out.Put(BT_CAM, t, 100, zeros.data(), zeros.size())) {}
		while (out.Put(BT_CAM, t, 100, zeros.data(), 1)) {}
	}
	void Epoch(uint32_t, CGroupOut&) override {}
	void Idle(uint64_t, CGroupOut&) override {}
	void TakeEnd(CGroupOut&) override {}
};

static std::wstring g_folder;

static void wipe(const std::wstring& folder)
{
	WIN32_FIND_DATAW d;
	const HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &d);
	if (h == INVALID_HANDLE_VALUE) return;
	do {
		const std::wstring n = d.cFileName;
		if (n == L"." || n == L"..") continue;
		if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) wipe(folder + L"\\" + n);
		else DeleteFileW((folder + L"\\" + n).c_str());
	} while (FindNextFileW(h, &d));
	FindClose(h);
	RemoveDirectoryW(folder.c_str());
}

static std::vector<std::wstring> files()
{
	std::vector<std::wstring> all;
	for (const std::wstring& folder : { g_folder, g_folder + L"\\_unsaved" }) {
		WIN32_FIND_DATAW d;
		const HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &d);
		if (h == INVALID_HANDLE_VALUE) continue;
		do if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) all.push_back(folder + L"\\" + d.cFileName);
		while (FindNextFileW(h, &d));
		FindClose(h);
	}
	return all;
}

static uint32_t g_ordinal = 0;

struct SOpen
{
	STakeOpen open;
	uint8_t head[4096];
	SOpen()
	{
		memset(&open, 0, sizeof(open));
		RandomBytes(open.prologue.take_id, 16);
		memset(open.prologue.process_id, 7, 16);
		open.prologue.ordinal = g_ordinal++;
		CHeadWriter w;
		w.Begin(head, sizeof(head));
		static const char text[] = "schema=2\nbuilt=2026-12-14\n";
		w.Text(HT_SCHEMA, text, sizeof(text) - 1);
		const uint8_t prev[48] = {};
		w.Bin(HT_PREV, prev, sizeof(prev));
		SHeadClock c = SHeadClock();
		c.qpc = g_time;
		c.qpc_frequency = kFrequency;
		c.utc_filetime = 134100000000000000ull;
		uint8_t body[128];
		w.Bin(HT_CLOCK, body, Encode(c, body, sizeof(body)));
		w.Bin(HT_PRIVACY, "\1\0\0\0", 4);
		open.head = head;
		open.head_bytes = (uint32_t)w.Size();
	}
};

static void decide(uint32_t actions, uint8_t reason, const STakeOpen* open = nullptr, const char* name = nullptr)
{
	STakeDecision d = STakeDecision();
	d.actions = actions;
	d.end_reason = reason;
	WriterDecision(d, open, name);
}
// Long: copies that were asked for while the writer stood hold back a seal each, more than a second in real time.
static void sync() { check(WriterTestSync(120000), "the writer answers"); }
// The time goes on in cycles of the writer.
static void step(uint64_t ms)
{
	for (uint64_t n; ms; ms -= n) {
		n = ms < 50 ? ms : 50;
		g_time += n * 10000;
		sync();
	}
}

static void begin()
{
	wipe(g_folder);
	g_time = kStart;
	g_hold = 0;
	g_no_room = false;
	WriterTest(kFake);
	const SWriterLimits limits = { 1000, 1ull << 40, 1000, 1ull << 40, 10 };
	WriterSetLimits(limits);
	check(WriterStart(g_folder.c_str()), "the writer starts");
}
static void start(uint32_t more = 0)
{
	SOpen o;
	decide(TA_START | more, more ? TER_TIMER : 0, &o.open);
}

// ---------------------------------------------------------------------------------------------
// The verifier
// ---------------------------------------------------------------------------------------------

struct SOut : IVerifyOut
{
	int count[4] = {};
	std::string text;
	void Line(const SVerifyLine& l) override
	{
		if (strcmp(l.rule, "X18")) return;
		++count[l.result & 3];
		text += " | " + std::to_string(l.result) + " " + l.text;
	}
	void Report(const char*) override {}
};

// Every file: the rule passes and finds nothing. The number of files; 'unknown': of those with something that was counted as lost.
static int verify(const std::string& what, int& unknown)
{
	int n = 0;
	for (const std::wstring& f : files()) {
		SOut o;
		const SVerifyOptions options = { nullptr, nullptr, nullptr, nullptr };
		check(!VerifyFile(f.c_str(), options, o), what + ": read");
		check(!o.count[VR_FINDING] && o.count[VR_PASS] == 1, what + ", file " + std::to_string(n) + o.text);
		unknown += o.count[VR_UNKNOWN] != 0;
		++n;
	}
	return n;
}

// ---------------------------------------------------------------------------------------------

// The group with the bundle that is due at 5, 10 or 35 s has no room, and the end or a snapshot comes soon or late.
static void test_no_room()
{
	for (int k : { 1, 2, 7 })
		for (int behind : { 600, 7000 })
			for (int snapshot = 0; snapshot < 2; ++snapshot) {
				begin();
				start();
				sync();
				step(k * 5000 - 200);
				g_no_room = true;
				WriterKey();
				step(300);
				check(!g_no_room, "a key group without room");
				step(behind);
				if (snapshot) {
					decide(TA_SNAPSHOT, TER_SNAPSHOT, nullptr, "copy");
					sync();
					step(3000);
				}
				decide(TA_END, TER_STOP);
				sync();
				WriterStop();
				int unknown = 0;
				const std::string what = "no room at " + std::to_string(k * 5) + " s, " + (snapshot ? "a snapshot " : "the end ") + std::to_string(behind) + " ms later";
				const int n = verify(what, unknown);
				check(n == 1 + snapshot && unknown == n, what + ": the loss is told");
			}
}

// The writer stands still while a bundle becomes due. Then one cycle closes groups that are full, all of the same epoch.
static void test_stall()
{
	for (int groups = 1; groups <= 4; ++groups) {
		begin();
		start();
		sync();
		step(4600);
		g_hold = 1;
		RingPush(RT_HOLD, RingStamp(), "", 0);
		for (int i = 0; g_hold != 2 && i < 5000; ++i) Sleep(1);
		check(g_hold == 2, "the writer holds");
		g_time += 500 * 10000;
		for (int i = 0; i < groups; ++i) {
			const uint32_t count = 22;		// a little more than 4 MiB
			g_time += 1200 * 10000;
			check(RingPush(RT_FLOOD, RingStamp(), &count, sizeof(count)), "the ring takes it");
		}
		g_time += 1180 * 10000;
		g_hold = 0;
		sync();
		step(9000);
		decide(TA_END, TER_STOP);
		sync();
		WriterStop();
		int unknown = 0;
		const int n = verify("a stall with " + std::to_string(groups) + " full groups", unknown);
		check(n == 1 && !unknown, "a stall: one file, nothing lost");
	}
}

// Stalls, sleeps, epochs, snapshots, a full ring, takes in a row, the end of a failing process.
static void test_random(int runs, int first)
{
	int all = 0, unknown = 0;
	const std::vector<uint8_t> zeros(1 << 20);
	for (int run = first; run < first + runs; ++run) {
		std::mt19937 random(run);
		const auto pick = [&](uint32_t n) { return uint32_t(random() % n); };
		const auto any = [&](uint32_t n) { return RingPush(RT_ANY, RingStamp(), zeros.data(), n); };
		begin();
		start();
		sync();
		int copies = 0;
		bool held = false;
		const auto copy = [&] { decide(TA_SNAPSHOT, TER_SNAPSHOT, nullptr, ("s" + std::to_string(copies++)).c_str()); };
		for (uint32_t s = 5 + pick(100); s; --s) {
			const uint32_t long_one = pick(100), what = pick(100);
			uint64_t us = pick(3) ? pick(1100000) : pick(50000);
			if (long_one < 3) us = 5000000 + pick(300000000);
			else if (long_one == 3) us = 1500000 + pick(6000000);
			g_time += us * 10;
			if (what < 9) {
				for (uint32_t i = what < 6 ? 1 : 1 + pick(3); i; --i) {
					WriterEpoch();
					g_time += pick(2) ? 0 : pick(1300000) * 10;
				}
			} else if (what < 16) {
				copy();
			} else if (what < 18) {
				copy();
				copy();
			} else if (what < 21) {
				start(TA_END);
			} else if (what < 26) {
				const uint32_t count = 1 + pick(40);
				RingPush(RT_FLOOD, RingStamp(), &count, sizeof(count));
			} else if (what < 30 && !held) {
				for (int i = 0; i < 9; ++i) any(100000 + pick(150000));
			} else if (what < 32) {
				g_hold = 0;
				held = false;
				WriterFatal(false);
			} else {
				any(pick(3000));
			}
			if (held && !pick(6)) {
				g_hold = 0;
				held = false;
				sync();
			} else if (!held && !pick(12)) {
				sync();
				g_hold = 1;
				held = RingPush(RT_HOLD, RingStamp(), "", 0);
				for (int i = 0; held && g_hold != 2 && i < 5000; ++i) Sleep(1);
				if (!pick(4)) while (any(200000)) {}
			} else if (!held && pick(5)) {
				sync();
			}
		}
		const uint32_t end = pick(5);
		if (pick(2)) {
			g_hold = 0;
			held = false;
			sync();
		}
		if (end < 3) decide(TA_END, TER_QUIT);
		g_hold = 0;
		if (end == 4) WriterFatal(true);
		WriterStop();
		all += verify("run " + std::to_string(run), unknown);
	}
	printf("%d random takes and copies, %d of them with lost records\n", all, unknown);
}

int wmain(int argc, wchar_t** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	g_folder = std::wstring(temp) + L"srm_sealed_verify_test_" + std::to_wstring(GetCurrentProcessId());
	CAgreementKey key;
	check(key.Generate(), "a key");
	static SEvidence evidence;
	static CSealedEncoder sealed(&key.Public());
	WriterRegister(RT_EVIDENCE, &evidence);
	WriterRegister(RT_SEALED, &sealed);

	test_no_room();
	test_stall();
	test_random(argc > 1 ? _wtoi(argv[1]) : 25, argc > 2 ? _wtoi(argv[2]) : 0);

	wipe(g_folder);
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
