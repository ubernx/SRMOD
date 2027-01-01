// The hook entry functions of the srm demo recorder (SRMDemo.h, SRMDemoGame.h, SRMDemoFacts.h; spec C.7.6, C.7.8,
// D.1 to D.5, F.2). Each one copies facts into the ring. The writer thread makes records of them
// (SrmEncEvidence.cpp), so nothing here does float arithmetic, hashing, allocation or disk work, and nothing draws
// from ::Random or touches the floating point control word.
//
// Main thread, except SRMDemoStamp and SRMDemoPush (any thread).

#include "stdafx.h"

#include "../SRMDemo.h"
#include "../SRMDemoGame.h"
#include "SrmRecorder.h"
#include "SrmEncEvidence.h"
#include "SrmEncSealed.h"
#include "SrmSealedSource.h"
#include "../SRMDemoWorldFacts.h"
#include "../SRMDemoHookScope.h"
#include "../../x_ray.h"
#include "../../IGame_Level.h"
#include "../../IGame_Persistent.h"
#include "../../XR_IOConsole.h"
#include "../../xr_ioc_cmd.h"
#include "../../xr_input.h"
#include "../../Render.h"
#ifdef SRM_DEMO_PP_ACCESSOR
#include "../../CameraManager.h"
#endif
#if defined(SRM_DEMO_HOOK_TIMES) || defined(SRMD_HAS_SELFCHECK)
#define SRMD_TEST_BUILD
#include "../SRMDraw2D.h"
#include <new>
#endif

#include <float.h>

ENGINE_API BOOL g_srm_demo_on = FALSE;
ENGINE_API BOOL g_srm_rec_world = FALSE;
ENGINE_API u32 g_srm_overlays_covered = 0;
ENGINE_API BOOL g_srm_consent_notice = FALSE;

using namespace srmd;

namespace {

// ---------------------------------------------------------------------------------------------
// State of the hooks
// ---------------------------------------------------------------------------------------------

enum
{
	kMaxString = 512,			// bytes of one string in a fact; the writer treats and cuts it further
	kSnapBytes = 256 << 10,		// one CVARSNAP fact
	kSampleBytes = 512 << 10,	// one fact of the game capture
	kItemsPerFact = 256,		// DIDEVICEOBJECTDATA items per INPUT fact
	kScanPerFrame = 16,			// variables outside the watch list per frame (F.2)
	kFeatures = 64
};

// The commands of policy/cvars.txt (F.2, F.8): their Status() is compared every frame. The verifier's file holds the
// allowed values; this table only names what is watched. Commands that a build does not have are skipped.
const char* const kWatch[] = {
	"ph_frequency", "ph_iterations", "ph_timefactor", "ph_gravity", "time_factor", "g_game_difficulty", "hud_fov", "fov",
	"cam_inert", "cam_slide_inert", "mouse_sens", "mouse_invert", "g_always_run", "g_god", "g_unlimitedammo", "rs_v_sync",
	"snd_volume_eff", "srm_timer_stutter_threshold_ms", "srm_pure"
};

ISrmGameCapture* s_capture = nullptr;
u32 s_origin = 4;					// console origin: engine

// Per take.
volatile bool s_start_pending = false;	// STATE of the take start is not in the ring yet: nothing else may go in
bool s_snap_pending = false;			// the CVARSNAP of the take start is not in the ring yet
CMomentRecords s_moment;		// of WITNESS, beside records A
u64 s_period_actor = 0, s_period_slow = 0, s_period_second = 0;
bool s_rec_input = false;		// srm_demos_record_input when the take began
CRateGate s_gate_actor, s_gate_cam, s_gate_hud, s_gate_pp, s_gate_slow, s_gate_second;
bool s_rendered = false, s_world_tick = false;	// in the frame before
// The turn of a tool's view for the next render camera (SRMDemoNoteViewTurn, SRMDemoNoteViewHud), as float bits: drawn,
// view, and the shift of the first person model. Hook 5 takes them, so a render that was told nothing has none.
u32 s_turn[5] = { 0, 0, 0, 0, 0 };
u64 s_tick_index = ~0ull;
bool s_first_tick = true;			// of the epoch
bool s_level_written = false;		// EVT LEVEL of this epoch
u32 s_actor_present = 0;
bool s_timer_mirror_due = false;
long s_last_hr[2] = { 0, 0 };
char s_sequence[64] = "";

// Last values of the take's facts that STATE needs and the engine does not keep.
char s_save[kMaxString] = "";
char s_title[kMaxString] = "";
float s_time_factor = 1.f;

// Sticky for the process.
u64 s_features = 0;
char s_feature_detail[kFeatures][64];
char s_owner[64] = "";
bool s_owner_set = false;

// Memory of a take, made at the first take of the process.
uint8_t* s_snap = nullptr;
uint8_t* s_sample = nullptr;
CStatusTable s_cvars;
LPCSTR s_scan_pos = nullptr;

// ---------------------------------------------------------------------------------------------
// Self-check (D.3), switched on by srm_demos_selfcheck 1: in Mixed and Debug builds, and in a Release build made with
// SRM_DEMO_SELFCHECK (the way of SRM_DEMO_HOOK_TIMES below; touch SrmDemoConsole.cpp too, it has the command). Every
// timed hook function of this file compares the x87 control word and the ::Random word at its exit with those at its
// entry. At the end of the game the log says how many checks were made.
// ---------------------------------------------------------------------------------------------

u32 RandomWord()
{
#ifdef SRM_DEMO_RANDOM_PEEK
	return (u32)::Random.srm_peek();
#else
	// CRandom holds one word and nothing else. Until hook 31 gives it srm_peek(), the word is read in place: no draw.
	return (u32)*(const volatile s32*)&::Random;
#endif
}

#ifdef SRMD_TEST_BUILD
u32 s_main_thread = 0;
#endif

#ifdef SRMD_HAS_SELFCHECK
// Outside of lockstep the secondary thread runs beside the render block and draws from ::Random. The block begins in front
// of hook 5; the next hook 2 or 3 is the first one that certainly stands behind it.
bool s_render_block = false;
bool s_one_thread = false;			// lockstep runs the work of the secondary thread on the main thread (branch 2 of hook 3)
// Hook 3 reads lockstep at the start of FrameMove, the device reads it again behind FrameMove, and only then decides
// whether the secondary thread runs. When lockstep ends in between (tas_lockstep 0, the level goes away), that thread
// draws beside the render block of a frame that began with branch 2. So a difference found in the block waits for the
// next hook 3: branch 2 again means that lockstep was on all the time, anything else (hook 2 too) drops it.
bool s_block_drew = false;
volatile long s_checks = 0, s_random_checks = 0;	// for the log: without them a run that checked nothing looks the same

struct SSelfCheck
{
	bool on, alone;
	u32 control, random;
	explicit SSelfCheck(bool main_thread) : on(g_srm_rec.selfcheck != 0), alone(main_thread && (s_one_thread || !s_render_block)),
		control(0), random(0)
	{
		if (on) {
			control = _control87(0, 0);
			random = RandomWord();
		}
	}
	~SSelfCheck()
	{
		if (!on)
			return;
		InterlockedIncrement(&s_checks);
		R_ASSERT2(_control87(0, 0) == control, "srm demo hook changed the floating point control word");
		if (alone) {
			InterlockedIncrement(&s_random_checks);
			const bool drew = RandomWord() != random;
			if (s_render_block)
				s_block_drew = s_block_drew || drew;
			else
				R_ASSERT2(!drew, "srm demo hook drew from ::Random");
		}
	}
};

void SelfCheckFrame(bool one_thread)
{
	const bool drew = s_block_drew && one_thread;
	s_render_block = s_block_drew = false;
	s_one_thread = one_thread;
	R_ASSERT2(!drew, "srm demo hook drew from ::Random inside the render block");
}
#define SRMD_SELFCHECK SSelfCheck selfcheck_(true)
#define SRMD_SELFCHECK_ANY_THREAD SSelfCheck selfcheck_(false)
#define SRMD_SELFCHECK_FRAME(one_thread) SelfCheckFrame(one_thread)
#define SRMD_SELFCHECK_BLOCK s_render_block = true
#else
#define SRMD_SELFCHECK
#define SRMD_SELFCHECK_ANY_THREAD
#define SRMD_SELFCHECK_FRAME(one_thread)
#define SRMD_SELFCHECK_BLOCK
#endif

// ---------------------------------------------------------------------------------------------
// Hook times (L.3), only in a test build made with SRM_DEMO_HOOK_TIMES. One way to build the exe with it (Git Bash,
// repository root; the same line without CL=... builds the product again):
//
//     touch xr_3da/srm_demo/rec/SrmHooks.cpp && CL=-DSRM_DEMO_HOOK_TIMES "<MSBuild.exe>" xr_3da/XR_3DA.vcxproj
//         -p:Configuration=Release -p:Platform=Win32 -m -v:m -nologo
//
// Counted is the main thread's time between entry and exit of a hook, summed per frame and per hook number of D.2. A
// frame runs from one hook 2 or 3 to the next and counts when a take was open at its start. Frames with a ready level
// and the others (menu, loading) have a table each; both go to the log at SRMDemoShutdown. The hook functions of xrGame
// (25 to 28) are counted through SRMDemoHookScope.h: build xrGame with the define too (touch SrmGameUnit.cpp). Other
// pushes through SRMDemoPush (39) have the line kPushLine. The walk of the world tick (SampleWorld, inside hook 4) has
// the line kWorldLine and is in no other one (L.3); its mean and its 99th percentile are per tick, not per frame. Not
// counted: hooks 29 (secondary thread), 32 (rare) and the one test at a call site. The clock reads add about 0.1 us to
// every call.
// ---------------------------------------------------------------------------------------------

#ifdef SRM_DEMO_HOOK_TIMES

// Line 0: all hooks of a frame; a bucket is 1 us, the last one is open.
enum { kPushLine = 39, kWorldLine = 42, kTimedHooks = 43, kTimeBuckets = 4096 };

struct SHookLine
{
	u64 calls, sum, max;	// ticks
	u32 bucket[kTimeBuckets];
};

struct SHookTable
{
	u32 frames;
	SHookLine line[kTimedHooks];
};

SHookTable s_times[2];				// 0: a level is ready, 1: menu and loading
u64 s_times_frame[kTimedHooks];		// ticks of the running frame
u32 s_times_calls[kTimedHooks];
int s_times_table = -1;				// of the running frame; -1: it does not count
u32 s_times_depth = 0;				// a hook inside another one belongs to the outer one
u64 s_times_inner = 0;				// ticks inside the running hook that have a line of their own

u64 TimesFreq()
{
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	return (u64)f.QuadPart;
}

u64 TimesNow()
{
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return (u64)t.QuadPart;
}

void TimesFrame()
{
	if (s_times_table >= 0) {
		static const u64 freq = TimesFreq();
		SHookTable& t = s_times[s_times_table];
		++t.frames;
		s_times_frame[0] = 0;
		s_times_calls[0] = 0;
		for (int i = 1; i < kTimedHooks; ++i) {
			if (i == kWorldLine)
				continue;
			s_times_frame[0] += s_times_frame[i];
			s_times_calls[0] += s_times_calls[i];
		}
		for (int i = 0; i < kTimedHooks; ++i) {
			if (i == kWorldLine && !s_times_calls[i])
				continue;			// a frame without a tick
			SHookLine& l = t.line[i];
			const u64 us = s_times_frame[i] * 1000000 / freq;
			l.calls += s_times_calls[i];
			l.sum += s_times_frame[i];
			if (s_times_frame[i] > l.max)
				l.max = s_times_frame[i];
			++l.bucket[us < kTimeBuckets - 1 ? (u32)us : (u32)kTimeBuckets - 1];
		}
	}
	memset(s_times_frame, 0, sizeof(s_times_frame));
	memset(s_times_calls, 0, sizeof(s_times_calls));
	s_times_table = !g_srm_take_open ? -1 : g_pGameLevel && g_pGameLevel->bReady ? 0 : 1;
}

struct CHookTime
{
	u32 hook;
	u64 start;
	explicit CHookTime(u32 n) : hook(0), start(0)
	{
		if (GetCurrentThreadId() != s_main_thread)
			return;
		hook = n;
		if (s_times_depth++)
			return;
		if (n == 2 || n == 3)
			TimesFrame();
		s_times_inner = 0;
		start = TimesNow();
	}
	~CHookTime()
	{
		if (!hook || --s_times_depth)
			return;
		s_times_frame[hook] += TimesNow() - start - s_times_inner;
		++s_times_calls[hook];
	}
};

// Around SampleWorld, inside hook 4.
struct CWorldTime
{
	u64 start;
	CWorldTime() : start(TimesNow()) {}
	~CWorldTime()
	{
		const u64 d = TimesNow() - start;
		s_times_inner += d;
		s_times_frame[kWorldLine] += d;
		++s_times_calls[kWorldLine];
	}
};
#define SRMD_WORLD_TIME CWorldTime world_time_
// The number is checked when it is compiled: one behind the table would write over other memory.
template <u32 n> struct SHookNumber { typedef char in_the_table[n > 0 && n < kTimedHooks ? 1 : -1]; enum { value = n }; };
#define SRMD_HOOK_TIME(n) CHookTime hook_time_(SHookNumber<(n)>::value)

void TimesPrint()
{
	const u64 freq = TimesFreq();
	for (int k = 0; k < 2; ++k) {
		const SHookTable& t = s_times[k];
		const char* const table = k ? "other" : "level";
		Msg("[srm_hook_times] table=%s frames=%u", table, t.frames);
		for (int i = 0; i < kTimedHooks && t.frames; ++i) {
			const SHookLine& l = t.line[i];
			if (!l.calls)
				continue;
			const u64 of = i == kWorldLine ? l.calls : t.frames;
			u64 seen = 0;
			u32 b = 0;
			while (b < kTimeBuckets - 1 && (seen += l.bucket[b]) * 100 < of * 99)
				++b;
			Msg("[srm_hook_times] table=%s hook=%d calls=%I64u mean_ns=%I64u p99_us=%u max_us=%I64u", table, i, l.calls,
				l.sum * 1000 / of * 1000000 / freq, b + 1, l.max * 1000000 / freq);
		}
	}
}

#else
#define SRMD_HOOK_TIME(n)
#define SRMD_WORLD_TIME
#endif

#ifdef SRMD_TEST_BUILD

// The 2D sink (hooks 21 to 24, 33, 36) is called through a pointer that it sets itself at the end of hook 6: this one
// stands in front of it until the next frame, for the times and for the self-check.
#define SRMD_SINK_HOOK(n) SRMD_HOOK_TIME(n); SRMD_SELFCHECK
struct CTestSink : ISrmDraw2DSink
{
	ISrmDraw2DSink* to;
	virtual void Group(u32 group)				{ SRMD_SINK_HOOK(24); to->Group(group); }
	virtual void Scissor(const Irect* r)		{ SRMD_SINK_HOOK(33); to->Scissor(r); }
	virtual void TextMask(BOOL on)				{ SRMD_SINK_HOOK(36); to->TextMask(on); }
	virtual void Quad(const void* s, CTexture* t, const Frect& p, const Frect& uv, u32 c)	{ SRMD_SINK_HOOK(22); to->Quad(s, t, p, uv, c); }
	virtual void QuadRot(const void* s, CTexture* t, const SSrm2DVertex c[4])				{ SRMD_SINK_HOOK(22); to->QuadRot(s, t, c); }
	virtual void Text(CGameFont* f, CTexture* t, float x, float y, float h, float s, u32 c, u32 a, LPCSTR text)
	{
		SRMD_SINK_HOOK(21);
		to->Text(f, t, x, y, h, s, c, a, text);
	}
	virtual void Tris(const void* s, CTexture* t, const SSrm2DVertex* v, u32 n)	{ SRMD_SINK_HOOK(23); to->Tris(s, t, v, n); }
	virtual void Lines(const void* s, const SSrm2DVertex* v, u32 n)				{ SRMD_SINK_HOOK(23); to->Lines(s, v, n); }
	virtual void Video(CTexture* t, u32 ms)		{ SRMD_SINK_HOOK(23); to->Video(t, ms); }
	virtual void TextTag(u32 tag)				{ SRMD_SINK_HOOK(21); to->TextTag(tag); }
};
CTestSink s_test_sink;

void TestFileOpen(LPCSTR name, u32 vfs, u32 ptr, u32 size_real, u32 size_compressed, u32 modif, const void* data, u32 data_size)
{
	SRMD_HOOK_TIME(20);
	SRMD_SELFCHECK_ANY_THREAD;
	SRMDemoOnFileOpen(name, vfs, ptr, size_real, size_compressed, modif, data, data_size);
}

// x_ray.cpp sets the file hook behind SRMDemoStartup, so it is replaced at the first frame.
void TestWrapFiles()
{
	if (g_srm_fs_open_hook == SRMDemoOnFileOpen)
		g_srm_fs_open_hook = TestFileOpen;
}

void TestWrapSink()
{
	if (g_srm_draw2d && g_srm_draw2d != &s_test_sink) {
		s_test_sink.to = g_srm_draw2d;
		g_srm_draw2d = &s_test_sink;
	}
}

// SRMDemoHookScope.h: a hook function of xrGame.
struct SGameScope
{
#ifdef SRM_DEMO_HOOK_TIMES
	CHookTime time;			// first: the self-check lies inside, as in the hooks of this file
#endif
#ifdef SRMD_HAS_SELFCHECK
	SSelfCheck check;
#endif
	explicit SGameScope(u32 hook)
#ifdef SRM_DEMO_HOOK_TIMES
		: time(hook < kTimedHooks ? hook : (u32)kPushLine)
#ifdef SRMD_HAS_SELFCHECK
		, check(GetCurrentThreadId() == s_main_thread)
#endif
#else
		: check(GetCurrentThreadId() == s_main_thread)
#endif
	{
		(void)hook;
	}
};
typedef char the_scope_has_room[sizeof(SGameScope) <= sizeof(SSrmHookScope) ? 1 : -1];

#endif	// SRMD_TEST_BUILD

// ---------------------------------------------------------------------------------------------
// Pushing
// ---------------------------------------------------------------------------------------------

// Counted as dropped by the ring, so the demo says that records are missing here: a length the ring must refuse.
void CountDrop(u16 type, u64 qpc)
{
	RingPush(type, qpc, nullptr, 0xFFFFFFFFu);
}

// While the start of the take is not in the ring, nothing may go before it: STATE has to be the first EVT record.
bool Push(u16 type, u64 qpc, const void* a, u32 na, const void* b = nullptr, u32 nb = 0)
{
	if (s_start_pending) {
		CountDrop(type, qpc);
		return false;
	}
	return RingPush(type, qpc, a, na, b, nb);
}

u16 Len(LPCSTR s)
{
	if (!s)
		return 0;
	size_t n = 0;
	while (n < kMaxString && s[n])
		++n;
	return (u16)n;
}

// A fact with strings: the lengths go into f.len, the bytes behind the struct (SrmEncEvidence.h).
template <class T> bool PushText(u16 type, u64 qpc, T& f, LPCSTR s0, LPCSTR s1 = nullptr, LPCSTR s2 = nullptr, bool force = false)
{
	const int count = (int)(sizeof(f.len) / sizeof(f.len[0]));
	LPCSTR s[3] = { s0, s1, s2 };
	char bytes[3 * kMaxString];
	u32 n = 0;
	for (int i = 0; i < count; ++i) {
		f.len[i] = Len(s[i]);
		if (f.len[i])
			memcpy(bytes + n, s[i], f.len[i]);
		n += f.len[i];
	}
	if (force)
		return RingPush(type, qpc, &f, sizeof(f), bytes, n);
	return Push(type, qpc, &f, sizeof(f), bytes, n);
}

// ---------------------------------------------------------------------------------------------
// What the engine says now
// ---------------------------------------------------------------------------------------------

bool MainMenu()
{
	return g_pGamePersistent && g_pGamePersistent->m_pMainMenu && g_pGamePersistent->m_pMainMenu->IsActive();
}

bool LevelReady() { return g_pGameLevel && g_pGameLevel->bReady; }

// Up to the first frame that is shown behind the loading picture. The hooks in front of a load say so earlier.
void LoadingNow() { FileScanLoading((pApp && pApp->IsLoading()) || Device.dwPrecacheFrame); }

// F.9: a key code is kept only while the level is the top input receiver.
bool LevelOnTop()
{
	return pInput && g_pGameLevel && pInput->CurrentIR() == static_cast<IInputReceiver*>(g_pGameLevel);
}

void FromFacts(SFactTimer& out, const SSrmTimerFacts& t)
{
	memset(&out, 0, sizeof(out));
	out.state = t.state;
	out.start_reason = t.start_reason;
	out.rta_ticks = t.rta_ticks;
	out.igt_ticks = t.igt_ticks;
	out.map_ticks = t.map_ticks;
	out.zero_qpc = t.zero_qpc;
	out.split_index = t.split_index;
	out.split_count = t.split_count;
	out.stutter_ms = t.stutter_threshold_ms;
	memcpy(out.split_name, t.split_name, sizeof(out.split_name));
	out.split_name[sizeof(out.split_name) - 1] = 0;
}

void TimerFacts(SFactTimer& out)
{
	SSrmTimerFacts t;
	SpeedrunTimerGetFacts(t);
	FromFacts(out, t);
}

bool PushState(u64 qpc)
{
	SFactState f;
	memset(&f, 0, sizeof(f));
	const bool loading = pApp && pApp->IsLoading();
	f.flags = (Device.Paused() ? STF_PAUSED : 0) | (MainMenu() ? STF_MENU : 0) | (Device.b_is_Active ? STF_ACTIVE : 0) |
		(loading ? STF_LOADING : 0) | (LevelReady() ? STF_LEVEL_READY : 0) | (s_sequence[0] ? STF_SEQUENCE : 0);
	f.load_stage = pApp ? (u32)pApp->GetLoadStage() : 0;
	f.time_factor = s_time_factor;
	f.features = s_features;
	TimerFacts(f.tf);
	const shared_str level = g_pGameLevel ? g_pGameLevel->name() : shared_str();
	return PushText(EF_STATE, qpc, f, *level, s_save, loading ? s_title : "", true);
}

// Status() of these renderer commands also applies their value to the device (CCC_tf_Aniso, CCC_tf_MipBias in
// xrRender_console.cpp), and each renderer registers the mip bias of the other one too, which it never applies itself.
// Calling it would change the picture (R5). The base class formats the same text without applying anything; the
// renderer itself still relies on Status() applying (xrRender_apply_tf), so the renderer stays as it is (R10).
const char* const kApplyingInt = "r__tf_aniso";			// CCC_Integer
const char* const kApplyingFloat[] = { "r1_tf_mipbias", "r2_tf_mipbias" };	// CCC_Float

bool Applies(LPCSTR name)
{
	return name && (!strcmp(name, kApplyingInt) || !strcmp(name, kApplyingFloat[0]) || !strcmp(name, kApplyingFloat[1]));
}

// Status() of one command, without its terminator.
u32 Status(IConsole_Command* c, IConsole_Command::TStatus& s)
{
	s[0] = 0;
	LPCSTR name = c->Name();
	if (name && !strcmp(name, kApplyingInt))
		static_cast<CCC_Integer*>(c)->CCC_Integer::Status(s);
	else if (Applies(name))
		static_cast<CCC_Float*>(c)->CCC_Float::Status(s);
	else
		c->Status(s);
	s[sizeof(s) - 1] = 0;
	return (u32)strlen(s);
}

// All registered commands with their Status(): the variable snapshot (F.2).
bool PushCvarSnap(u64 qpc, u32 reason, bool force)
{
	if (!Console || !s_snap)
		return true;
	SFactCvarSnap h = { reason, 0 };
	u32 at = sizeof(h);
	for (CConsole::vecCMD_IT it = Console->Commands.begin(); it != Console->Commands.end(); ++it) {
		IConsole_Command* c = it->second;
		IConsole_Command::TStatus s;
		const u32 sn = Status(c, s);
		LPCSTR name = c->Name();
		const u16 nn = Len(name);
		if (at + 4 + nn + sn > (u32)kSnapBytes)
			break;
		const u16 len[2] = { nn, (u16)sn };
		memcpy(s_snap + at, len, sizeof(len));
		memcpy(s_snap + at + 4, name, nn);
		memcpy(s_snap + at + 4 + nn, s, sn);
		at += 4 + nn + sn;
		++h.count;
		s_cvars.Changed((u64)(size_t)c, StatusHash(s, sn));
	}
	memcpy(s_snap, &h, sizeof(h));
	return force ? RingPush(EF_CVARSNAP, qpc, s_snap, at) : Push(EF_CVARSNAP, qpc, s_snap, at);
}

// One command of the scan: a CVAR record when its Status() changed.
void ScanOne(IConsole_Command* c, u64 qpc)
{
	IConsole_Command::TStatus s;
	const u32 sn = Status(c, s);
	if (!s_cvars.Changed((u64)(size_t)c, StatusHash(s, sn)))
		return;
	SFactStrings2 f;
	PushText(EF_CVAR, qpc, f, c->Name(), s);
}

void Scan(u64 qpc)
{
	if (!Console || Console->Commands.empty())
		return;
	CConsole::vecCMD& cmds = Console->Commands;
	for (size_t i = 0; i < sizeof(kWatch) / sizeof(kWatch[0]); ++i) {
		CConsole::vecCMD_IT it = cmds.find(kWatch[i]);
		if (it != cmds.end())
			ScanOne(it->second, qpc);
	}
	CConsole::vecCMD_IT it = s_scan_pos ? cmds.upper_bound(s_scan_pos) : cmds.begin();
	for (int i = 0; i < kScanPerFrame; ++i) {
		if (it == cmds.end())
			it = cmds.begin();
		ScanOne(it->second, qpc);
		s_scan_pos = it->first;
		++it;
	}
}

void PushFeature(u64 qpc, u32 bit, bool before)
{
	SFactFeature f;
	f.bit = bit;
	f.flags = before ? 1 : 0;
	PushText(EF_FEATURE, qpc, f, s_feature_detail[bit], nullptr, nullptr, before);
}

// The complete state as the first facts of a take, repeated in every frame until the ring takes it (review
// m0-w2-r2). Until STATE is in, every other fact of the hooks is refused and counted, so STATE stays the first EVT
// record. The snapshot is tried with it and, if refused, alone in the frames after.
void RetryStart(u64 qpc)
{
	if (s_start_pending) {
		if (!PushState(qpc))
			return;
		s_start_pending = false;
		// STATE must precede the name, and already opens the sequence segment.
		if (s_sequence[0]) {
			SFactSequence s;
			s.start = 1;
			PushText(EF_SEQUENCE, qpc, s, s_sequence);
		}
		s_snap_pending = true;
		for (u32 bit = 0; bit < kFeatures; ++bit)
			if (s_features >> bit & 1)
				PushFeature(qpc, bit, true);
	}
	if (s_snap_pending && PushCvarSnap(qpc, 0, true))
		s_snap_pending = false;
}

void Epoch(u64 qpc)
{
	WriterEpoch();
	PushCvarSnap(qpc, 1, false);
	s_level_written = false;
	s_first_tick = true;
	s_tick_index = ~0ull;
	RecorderEachPart([](ISrmRecorderPart& p, u32) { p.EpochStart(); }, 0);
}

// ---------------------------------------------------------------------------------------------
// The game capture writes straight into a buffer of the recorder
// ---------------------------------------------------------------------------------------------

struct CSampleOut : ISrmSampleOut
{
	u16 type;
	u64 qpc;
	bool tick_taken;			// the ring took a WF_TICK since the flag was cleared
	void* Reserve(u16 ring_type, u32 bytes) override
	{
		if (!s_sample || bytes > (u32)kSampleBytes)
			return nullptr;
		type = ring_type;
		return s_sample;
	}
	void Commit(u32 bytes_used) override
	{
		if (s_sample && bytes_used <= (u32)kSampleBytes && Push(type, qpc, s_sample, bytes_used) && type == WF_TICK)
			tick_taken = true;
	}
};
CSampleOut s_out;

}	// namespace

// ---------------------------------------------------------------------------------------------
// Between the recorder and the hooks
// ---------------------------------------------------------------------------------------------

namespace srmd {

void HooksFrameBase(u64 qpc)
{
	SFactFrame f;
	memset(&f, 0, sizeof(f));
	f.qpc = qpc;
	f.time_global = Device.dwTimeGlobal;
	f.frame = Device.dwFrame;
	memcpy(&f.ftime_delta, &Device.fTimeDelta, 4);
	f.steps = s_capture ? s_capture->PhysSteps() : 0;
	RingPush(EF_FRAME_BASE, qpc, &f, sizeof(f));
}

void HooksTakeStart(u64 qpc)
{
	// HEAD tag 12, made just before this, names the streams of the whole take. A later change counts from the next take on.
	g_srm_rec_world = g_srm_rec.rec_world != 0;
	s_rec_input = g_srm_rec.rec_input != 0;
	if (!s_snap)
		s_snap = (uint8_t*)malloc(kSnapBytes);
	if (!s_sample)
		s_sample = (uint8_t*)malloc(kSampleBytes);
	static bool table = false;
	if (!table)
		table = s_cvars.Init(4096);
	s_cvars.Clear();
	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	const u64 fq = (u64)frequency.QuadPart;
	s_period_actor = fq / 144;
	s_period_slow = fq / 10;
	s_period_second = fq;
	s_gate_actor.Reset();
	s_moment.Reset();
	s_gate_cam.Reset();
	s_gate_hud.Reset();
	s_gate_pp.Reset();
	s_gate_slow.Reset();
	s_gate_second.Reset();
	s_rendered = s_world_tick = false;
	s_tick_index = ~0ull;
	s_first_tick = true;
	s_level_written = false;
	s_actor_present = 0;
	s_timer_mirror_due = false;
	s_last_hr[0] = s_last_hr[1] = 0;
	const char* seq = g_pGamePersistent ? g_pGamePersistent->GetActiveTutorialName() : nullptr;
	_snprintf_s(s_sequence, _TRUNCATE, "%s", seq ? seq : "");
	HooksFrameBase(qpc);
	s_start_pending = true;
	s_snap_pending = false;
	RetryStart(qpc);
}

u64 HooksFeatures() { return s_features; }
u32 HooksTimeFactorBits() { return FloatBits(s_time_factor); }
bool HooksStatusApplies(LPCSTR name) { return Applies(name); }
u32 HooksStatus(IConsole_Command* c, char (&status)[256]) { return Status(c, status); }

void HooksTakeEnd()
{
	StateEnding();
	SealedEnding();
	const u64 qpc = RingStamp();
	// The part of the recorder's memory that exists only behind the first world tick (gate L.3).
	if (s_capture)
		Msg("srm capture tables %u KiB", (s_capture->TableBytes() + 1023) / 1024);
	if (s_start_pending)
		return;
	s_snap_pending = false;
	PushCvarSnap(qpc, 2, false);
	SFactU32 r = { RandomWord() };
	Push(EF_RANDOM, qpc, &r, sizeof(r));
}

}	// namespace srmd

// ---------------------------------------------------------------------------------------------
// Hooks
// ---------------------------------------------------------------------------------------------

void SRMDemoStartup()
{
#ifdef SRMD_TEST_BUILD
	s_main_thread = GetCurrentThreadId();
#endif
	// The commands of -start and -load ran before this (HEAD tag 9). g_srm_fs_open_hook and g_srm_fatal_hook are
	// set where P08 defines them. fsgame.ltx is read and hashed here, before the game runs, not at the first take (R5).
	HeadPrepare();
	LedgerPrepare();
	ConsentAsk();
	FileScanPrepare();
	RecorderEvent(TE_PROCESS_START, nullptr);
}

void SRMDemoShutdown()
{
#ifdef SRM_DEMO_HOOK_TIMES
	TimesPrint();
#endif
#ifdef SRMD_HAS_SELFCHECK
	if (s_checks)
		Msg("[srm_selfcheck] %d checks, %d of them with ::Random", s_checks, s_random_checks);
#endif
	if (!g_srm_demo_on)
		return;
	FileScanStop();
	RecorderEvent(TE_QUIT, nullptr);
	RecorderPoll();
	StateStop();
	if (!WriterStop())
		Msg("[srm_demo] the writer did not end in time (slow disk?): the take may have no END");
	g_srm_take_open = false;
	g_srm_demo_on = FALSE;
}

void SRMDemoOnLoadStep()
{
	SRMD_HOOK_TIME(2);
	SRMD_SELFCHECK_FRAME(false);
	SRMD_SELFCHECK;
	FileScanLoading(true);
	if (g_srm_take_open) {
		const u64 qpc = RingStamp();
		RetryStart(qpc);
		SFactU32 f = { pApp ? (u32)pApp->GetLoadStage() : 0 };
		Push(EF_LOADSTEP, qpc, &f, sizeof(f));
		// No record A in a load, so a moment waits until the actor is gone or the frames go on.
		const bool due = SealedWitnessDue(qpc);
		if (s_moment.LoadStep(due, LevelReady()))
			SealedWitness(s_capture, qpc);
	}
	RecorderPoll();
}

void SRMDemoOnFrameMove(float measured_sec, u32 branch)
{
	SRMD_HOOK_TIME(3);
	SRMD_SELFCHECK_FRAME(branch == 2);
	SRMD_SELFCHECK;
#ifdef SRMD_TEST_BUILD
	TestWrapFiles();
#endif
	LoadingNow();
	if (!g_srm_take_open) {
		RecorderPoll();
		return;
	}
	{
		const u64 qpc = RingStamp();
		RetryStart(qpc);

		const bool ready = LevelReady();
		SFactFrame f;
		f.qpc = qpc;
		f.flags = (Device.Paused() ? FRF_PAUSED : 0) | (Device.b_is_Active ? FRF_ACTIVE : 0) |
			(Device.dwPrecacheFrame ? FRF_PRECACHE : 0) | (MainMenu() ? FRF_MENU : 0) | (ready ? FRF_LEVEL_READY : 0) |
			(s_rendered ? FRF_RENDERED : 0) | (Device.GetTimerGlobal()->IsDriven() ? FRF_TIMERS_DRIVEN : 0) |
			(s_world_tick ? FRF_WORLD_TICK : 0) | (branch == 1 ? FRF_CONSTANT_FPS : 0) | (branch == 2 ? FRF_DRIVEN_BRANCH : 0);
		f.time_global = Device.dwTimeGlobal;
		memcpy(&f.ftime_delta, &Device.fTimeDelta, 4);
		memcpy(&f.measured, &measured_sec, 4);
		f.time_delta = Device.dwTimeDelta;
		f.frame = Device.dwFrame;
		f.steps = s_capture ? s_capture->PhysSteps() : 0;
		Push(EF_FRAME, qpc, &f, sizeof(f));
		s_rendered = s_world_tick = false;

		Scan(qpc);

		if (s_capture && ready && s_gate_slow.Pass(qpc, s_period_slow)) {
			SSrmActorSample a;
			memset(&a, 0, sizeof(a));
			s_capture->SampleActor(a, TRUE);
			if (a.present) {
				SFactActorSlow s;
				memcpy(&s.health, &a.health, 7 * sizeof(float));
				s.weight = a.weight;
				s.slot = a.slot;
				s.ammo_magazine = a.ammo_magazine;
				s.ammo_total = a.ammo_total;
				s.fire_mode = a.fire_mode;
				s.zoom = a.zoom;
				s.items = a.item_count;
				s.money = a.money;
				s.dialog = a.dialog_kind;
				a.active_section[sizeof(a.active_section) - 1] = 0;
				PushText(EF_ACTOR_SLOW, qpc, s, a.active_section);
			}
		}

		if (s_gate_second.Pass(qpc, s_period_second)) {
			SFactU32 r = { RandomWord() };
			Push(EF_RANDOM, qpc, &r, sizeof(r));
			s_timer_mirror_due = true;
		}
		if (s_timer_mirror_due) {
			SFactTimer t;
			TimerFacts(t);
			if (Push(EF_TIMER_MIRROR, qpc, &t, sizeof(t)))
				s_timer_mirror_due = false;
		}

		// Intro, ending and tutorial films (D.1): the persistent object names the one that plays.
		const char* seq = g_pGamePersistent ? g_pGamePersistent->GetActiveTutorialName() : nullptr;
		if (!seq)
			seq = "";
		if (strncmp(seq, s_sequence, sizeof(s_sequence) - 1)) {
			SFactSequence s;
			if (s_sequence[0]) {
				s.start = 0;
				PushText(EF_SEQUENCE, qpc, s, s_sequence);
			}
			if (seq[0]) {
				s.start = 1;
				PushText(EF_SEQUENCE, qpc, s, seq);
			}
			_snprintf_s(s_sequence, _TRUNCATE, "%s", seq);
		}

		if (ready && !s_level_written) {
			SFactStrings1 l;
			const shared_str name = g_pGameLevel->name();
			if (PushText(EF_LEVEL, qpc, l, *name))
				s_level_written = true;
		}

		RecorderEachPart([](ISrmRecorderPart& p, u32) { p.FrameMove(); }, 0);
		if (s_moment.Frame(s_moment.NoPoint() && !s_start_pending && SealedWitnessDue(qpc)))
			SealedWitness(s_capture, qpc);
	}
	RecorderPoll();
}

// While a host makes the frames neither hook 2 nor hook 3 comes, and a whole demo session can pass: the lines about a
// save or a write error must not wait for its end.
void SRMDemoOnHostFrame()
{
	LoadingNow();
	RecorderPoll();
}

void SRMDemoOnSamplePoint()
{
	SRMD_HOOK_TIME(4);
	SRMD_SELFCHECK;
	if (!g_srm_take_open || s_start_pending)
		return;
	const u64 qpc = RingStamp();
	s_out.qpc = qpc;
	const bool ready = LevelReady();
	const bool moment = s_moment.SamplePoint(SealedWitnessDue(qpc));
	if (s_capture && ready) {
		// A world tick: floor(dwTimeGlobal x hz / 1000) changed (D.4).
		const u32 hz = g_srm_rec.world_hz < 10 ? 10 : g_srm_rec.world_hz > 60 ? 60 : (u32)g_srm_rec.world_hz;
		const u64 tick = (u64)Device.dwTimeGlobal * hz / 1000;
		if (tick != s_tick_index) {
			s_tick_index = tick;
			if (g_srm_rec_world) {
				// The first tick of an epoch or a take is repeated until the ring took its WF_TICK (C.7.4): the
				// capture empties its table on the flag, the encoder despawns, and the effects are sent again.
				s_out.tick_taken = false;
				{
					SRMD_WORLD_TIME;
					s_capture->SampleWorld(s_out, s_first_tick ? 1 : 0);
				}
				s_world_tick = true;
				if (s_out.tick_taken)
					s_first_tick = false;
			}
		}
		if (s_gate_actor.Pass(qpc, s_period_actor) || moment) {
			SSrmActorSample a;
			memset(&a, 0, sizeof(a));
			s_capture->SampleActor(a, FALSE);
			if (a.present || s_actor_present) {
				SFactActor f;
				memcpy(&f.word[AW_POSITION], &a.position, 12);
				memcpy(&f.word[AW_VELOCITY], &a.velocity, 12);
				memcpy(&f.word[AW_YAW], &a.cam_yaw, 4);
				memcpy(&f.word[AW_PITCH], &a.cam_pitch, 4);
				f.word[AW_REAL_STATE] = a.state_real;
				f.word[AW_WISHFUL_STATE] = a.state_wishful;
				f.word[AW_FLAGS] = (a.flags & ~(u32)ACF_PRESENT) | (a.present ? ACF_PRESENT : 0);
				Push(EF_ACTOR, qpc, &f, sizeof(f));
			}
			s_actor_present = a.present;
		}
		if (g_srm_rec_world && s_gate_hud.Pass(qpc, s_period_actor))
			s_capture->SampleHud(s_out);
	}
#ifdef SRM_DEMO_PP_ACCESSOR
	if (g_srm_rec_world && g_pGameLevel && s_gate_pp.Pass(qpc, s_period_actor)) {
		const SPPInfo& pp = CCameraManager::SrmAppliedPP();
		const float v[16] = { pp.blur, pp.gray, pp.duality.h, pp.duality.v, pp.noise.intensity, pp.noise.grain, pp.noise.fps,
			pp.color_base.r, pp.color_base.g, pp.color_base.b, pp.color_gray.r, pp.color_gray.g, pp.color_gray.b,
			pp.color_add.r, pp.color_add.g, pp.color_add.b };
		SFactPp f;
		memcpy(f.value, v, sizeof(v));
		Push(EF_PP, qpc, &f, sizeof(f));
	}
#endif
}

void SRMDemoOnRenderCamera()
{
	SRMD_HOOK_TIME(5);
	SRMD_SELFCHECK_BLOCK;
	SRMD_SELFCHECK;
	u32 turn[5];
	memcpy(turn, s_turn, sizeof(turn));
	memset(s_turn, 0, sizeof(s_turn));
	if (!g_srm_take_open)
		return;
	s_rendered = true;
	if (!g_srm_rec_world || s_start_pending)
		return;
	const u64 qpc = RingStamp();
	if (!s_gate_cam.Pass(qpc, s_period_actor))
		return;
	SFactCam c;
	c.flags = Device.dwPrecacheFrame ? CAF_PRECACHE : 0;
	memcpy(c.position, &Device.vCameraPosition, 12);
	memcpy(c.direction, &Device.vCameraDirection, 12);
	memcpy(c.top, &Device.vCameraTop, 12);
	memcpy(c.right, &Device.vCameraRight, 12);
	c.fov = Device.fFOV;
	c.aspect = Device.fASPECT;
	memcpy(c.proj, &Device.mProject, sizeof(c.proj));
	memcpy(&c.turn_drawn, &turn[0], 4);
	memcpy(&c.turn_view, &turn[1], 4);
	memcpy(c.turn_hud, &turn[2], 12);
	Push(EF_CAM, qpc, &c, sizeof(c));
}

void SRMDemoOnPresent(u32 kind)
{
	SRMD_HOOK_TIME(6);
	SRMD_SELFCHECK;
	if (!g_srm_take_open) {
		if (g_srm_consent_notice && !kind)
			NoticePresent();
		return;
	}
	RecorderEachPart([](ISrmRecorderPart& p, u32 k) { p.Present(k); }, kind);
#ifdef SRMD_TEST_BUILD
	TestWrapSink();
#endif
}

void SRMDemoCaptureNextUI2DPresentation();

void SRMDemoOnPause(BOOL on, BOOL timer, BOOL sound, LPCSTR reason)
{
	SRMD_HOOK_TIME(7);
	SRMD_SELFCHECK;
	if (!g_srm_take_open)
		return;
	SFactPause f;
	f.on = on ? 1 : 0;
	f.timer = timer ? 1 : 0;
	f.sound = sound ? 1 : 0;
	PushText(EF_PAUSE, RingStamp(), f, reason);
	if (on && reason && strcmp(reason, "CChangeLevelWnd_show") == 0) {
		SRMDemoCaptureNextUI2DPresentation();
#ifdef SRMD_TEST_BUILD
		TestWrapSink();
#endif
	}
}

void SRMDemoOnFocus(BOOL active)
{
	SRMD_HOOK_TIME(8);
	SRMD_SELFCHECK;
	if (!g_srm_take_open)
		return;
	SFactU32 f = { active ? 1u : 0u };
	Push(EF_FOCUS, RingStamp(), &f, sizeof(f));
}

void SRMDemoOnVidMode()
{
	SRMD_HOOK_TIME(37);
	SRMD_SELFCHECK;
	if (!g_srm_take_open)
		return;
	SFactVidMode f;
	f.width = Device.dwWidth;
	f.height = Device.dwHeight;
	f.fullscreen = psDeviceFlags.is(rsFullscreen) ? 1 : 0;
	f.renderer = ::Render && ::Render->get_generation() == IRender_interface::GENERATION_R2 ? 2 : 1;
	Fcolor balance;
	Device.Gamma.GetIP(f.gamma, f.brightness, f.contrast, balance);
	Push(EF_VIDMODE, RingStamp(), &f, sizeof(f));
	// Fonts, scale and layouts change: the next group is a key group.
	WriterKey();
}

void SRMDemoOnKernel(u32 kind, LPCSTR a, LPCSTR b)
{
	SRMD_HOOK_TIME(9);
	SRMD_SELFCHECK;
	if (kind == 1 || kind == 2)
		FileScanLoading(true);
	if (!g_srm_take_open)
		return;
	const u64 qpc = RingStamp();
	SFactKernel f;
	f.kind = kind;
	PushText(EF_KERNEL, qpc, f, a, b);
	// KERNEL first, then the epoch: the encoder's mirror is loading before the Key of the new epoch (P05).
	if (kind == 1 || kind == 2)
		Epoch(qpc);
}

void SRMDemoOnConsole(LPCSTR name, LPCSTR args, BOOL enabled, u32 depth)
{
	SRMD_HOOK_TIME(10);
	SRMD_SELFCHECK;
	if (!g_srm_take_open)
		return;
	SFactCmd f;
	f.enabled = enabled ? 1 : 0;
	f.depth = depth;
	f.origin = s_origin;
	PushText(EF_CMD, RingStamp(), f, name, args);
}

u32 SRMDemoConsoleOrigin(u32 origin)
{
	const u32 old = s_origin;
	s_origin = origin;
	return old;
}

void SRMDemoOnDeviceData(u32 device, const void* records, u32 stride, u32 count, long hresult)
{
	SRMD_HOOK_TIME(11);
	SRMD_SELFCHECK;
	if (!g_srm_take_open || !s_rec_input || device > 1)
		return;
	// An empty poll is written only when its result changes (a background window fails every poll).
	if (!count && hresult == s_last_hr[device])
		return;
	s_last_hr[device] = hresult;
	if (stride < 16 || (count && !records))
		return;
	const u64 qpc = RingStamp();
	SFactDevice h;
	h.device = device;
	h.hresult = (s32)hresult;
	h.masked = device == 0 && !LevelOnTop() ? 1 : 0;
	u32 done = 0;
	do {
		SFactInputItem items[kItemsPerFact];
		const u32 n = count - done < (u32)kItemsPerFact ? count - done : (u32)kItemsPerFact;
		// DIDEVICEOBJECTDATA: dwOfs, dwData, dwTimeStamp, dwSequence, then uAppData.
		for (u32 i = 0; i < n; ++i)
			memcpy(&items[i], (const u8*)records + (size_t)(done + i) * stride, 16);
		h.count = n;
		Push(EF_DEVICE, qpc, &h, sizeof(h), items, n * (u32)sizeof(SFactInputItem));
		done += n;
	} while (done < count);
}

void SRMDemoOnInputDelivered(u32 kind, int key, int dx, int dy)
{
	SRMD_HOOK_TIME(12);
	SRMD_SELFCHECK;
	if (!g_srm_take_open || !s_rec_input)
		return;
	SFactDelivered f;
	f.kind = kind;
	f.masked = kind <= 2 && !LevelOnTop() ? 1 : 0;
	f.key = key;
	f.dx = dx;
	f.dy = dy;
	Push(EF_DELIVERED, RingStamp(), &f, sizeof(f));
}

void SRMDemoOnLevelInput(u32 kind, int dik, int action, int dx, int dy)
{
	SRMD_HOOK_TIME(13);
	SRMD_SELFCHECK;
	if (!g_srm_take_open || !s_rec_input)
		return;
	SFactLevelInput f = { kind, dik, action, dx, dy };
	Push(EF_LEVEL_INPUT, RingStamp(), &f, sizeof(f));
}

void SRMDemoOnMouseLook(int dx, int dy, float scale_x, float scale_y, float yaw0, float pitch0, float yaw1, float pitch1)
{
	SRMD_HOOK_TIME(34);
	SRMD_SELFCHECK;
	if (!g_srm_take_open || !s_rec_input)
		return;
	SFactLook f;
	f.dx = dx;
	f.dy = dy;
	f.scale_x = scale_x;
	f.scale_y = scale_y;
	f.yaw0 = yaw0;
	f.pitch0 = pitch0;
	f.yaw1 = yaw1;
	f.pitch1 = pitch1;
	Push(EF_LOOK, RingStamp(), &f, sizeof(f));
}

void SRMDemoOnLoadTitle(LPCSTR title)
{
	SRMD_HOOK_TIME(15);
	SRMD_SELFCHECK;
	// Kept also without a take: STATE of a take that starts later names it.
	_snprintf_s(s_title, _TRUNCATE, "%s", title ? title : "");
	if (!g_srm_take_open)
		return;
	SFactStrings1 f;
	PushText(EF_LOADTITLE, RingStamp(), f, title);
}

void SRMDemoOnQuickLoad(LPCSTR save_name)
{
	SRMD_HOOK_TIME(15);
	SRMD_SELFCHECK;
	FileScanLoading(true);
	_snprintf_s(s_save, _TRUNCATE, "%s", save_name ? save_name : "");
	if (!g_srm_take_open)
		return;
	const u64 qpc = RingStamp();
	SFactStrings1 f;
	PushText(EF_QUICKLOAD, qpc, f, save_name);
	Epoch(qpc);
}

void SRMDemoOnMenu(BOOL on)
{
	SRMD_HOOK_TIME(16);
	SRMD_SELFCHECK;
	if (!g_srm_take_open)
		return;
	SFactU32 f = { on ? 1u : 0u };
	Push(EF_MENU, RingStamp(), &f, sizeof(f));
}

void SRMDemoOnSaveWritten(LPCSTR name, const void* stored_bytes, u32 stored, u32 raw)
{
	SRMD_HOOK_TIME(17);
	SRMD_SELFCHECK;
	LedgerSaveWritten(name, stored_bytes, stored, raw);
}

void SRMDemoOnSaveLoad(LPCSTR name)
{
	SRMD_HOOK_TIME(17);
	SRMD_SELFCHECK;
	_snprintf_s(s_save, _TRUNCATE, "%s", name ? name : "");
	if (!g_srm_take_open)
		return;
	SFactStrings1 f;
	PushText(EF_SAVE_LOAD, RingStamp(), f, name);
}

void SRMDemoOnTeleport(const Fvector& position)
{
	SRMD_HOOK_TIME(18);
	SRMD_SELFCHECK;
	if (!g_srm_take_open)
		return;
	SFactFloat3 f;
	memcpy(f.value, &position, 12);
	Push(EF_TELEPORT, RingStamp(), &f, sizeof(f));
}

void SRMDemoOnTimeFactor(float factor)
{
	SRMD_HOOK_TIME(19);
	SRMD_SELFCHECK;
	s_time_factor = factor;
	if (!g_srm_take_open)
		return;
	SFactFloat f = { factor };
	Push(EF_TIMEFACTOR, RingStamp(), &f, sizeof(f));
}

void SRMDemoOnActorEvent(u32 kind, LPCSTR section, float value, const void* who)
{
	SRMD_HOOK_TIME(28);
	SRMD_SELFCHECK;
	if (!g_srm_take_open)
		return;
	const u64 qpc = RingStamp();
	switch (kind) {
	case 0: {
		SFactHit f = { value, 0, (u32)(size_t)who };		// the world encoder knows its puppet
		Push(EF_HIT, qpc, &f, sizeof(f));
		break;
	}
	case 1:
		Push(EF_DEATH, qpc, nullptr, 0);
		break;
	case 2:
	case 3: {
		SFactItem f;
		f.op = kind == 3 ? 1 : 0;
		PushText(EF_ITEM, qpc, f, section);
		break;
	}
	case 4: {
		SFactStrings1 f;
		PushText(EF_SHOT, qpc, f, section);
		break;
	}
	case 5: {
		SFactStrings1 f;
		PushText(EF_USE, qpc, f, section);
		break;
	}
	default:
		break;
	}
}

// Ends the take for good: no END, the next ratchet key destroyed. xrDebug::backend calls its handler before the
// dialog, and in a DEBUG build the dialog returns after Retry or Ignore (xrDebugNew.cpp), so P08 calls this only where
// the handler does not return, never in front of that dialog (review close-2026-12-15 B1).
void SRMDemoOnFatal()
{
	if (g_srm_demo_on)
		WriterFatal(true);
}

void SRMDemoOnTimer(u32 kind, const SSrmTimerFacts& facts)
{
	SRMD_HOOK_TIME(14);
	SRMD_SELFCHECK;
	if (g_srm_take_open) {
		SFactTimerEvent f;
		memset(&f, 0, sizeof(f));
		f.kind = kind;
		FromFacts(f.tf, facts);
		Push(EF_TIMER, RingStamp(), &f, sizeof(f));
		s_timer_mirror_due = true;
	}
	if (kind == SRM_TIMER_RESET || kind == SRM_TIMER_RELOAD_CONFIG) {
		// The facts from before the reset decide whether the take ends and whether mode 2 saves it (D.6).
		RecorderTimerFacts(&facts);
		RecorderEvent(TE_TIMER_RESET, nullptr);
		RecorderTimerFacts(nullptr);
	} else if (kind == SRM_TIMER_START)
		RecorderEvent(TE_TIMER_START, nullptr);
}

// ---------------------------------------------------------------------------------------------
// SRMDemoFacts.h
// ---------------------------------------------------------------------------------------------

void SRMDemoNoteFeature(u32 bit, LPCSTR detail)
{
	SRMD_HOOK_TIME(35);
	SRMD_SELFCHECK;
	if (bit >= (u32)kFeatures)
		return;
	const bool known = (s_features >> bit & 1) != 0;
	s_features |= 1ull << bit;
	if (!known || detail)
		_snprintf_s(s_feature_detail[bit], _TRUNCATE, "%s", detail ? detail : "");
	if (g_srm_take_open && (!known || detail))
		PushFeature(RingStamp(), bit, false);
	if (bit == SRMD_FEATURE_PLUGIN)
		RecorderEvent(TE_PLUGIN, nullptr);
}

BOOL SRMDemoExclusiveSet(LPCSTR owner_or_null)
{
	SRMD_HOOK_TIME(35);
	SRMD_SELFCHECK;
	ETakeEvent e = TE_EDITOR_CLOSED;
	const EOwnerChange change = OwnerChange(s_owner_set ? s_owner : nullptr, owner_or_null, e);
	if (change == OC_REFUSED)
		return FALSE;
	// The owner first: the event may start a take, and what it starts sees the new owner.
	s_owner_set = owner_or_null != nullptr;
	if (owner_or_null != s_owner)
		_snprintf_s(s_owner, _TRUNCATE, "%s", owner_or_null ? owner_or_null : "");
	if (change == OC_EVENT)
		RecorderEvent(e, nullptr);
	return TRUE;
}

LPCSTR SRMDemoExclusiveOwner()
{
	return s_owner_set ? s_owner : nullptr;
}

// Copies of the bits only: no float arithmetic in a hook.
void SRMDemoNoteViewTurn(float drawn, float view)
{
	memcpy(&s_turn[0], &drawn, 4);
	memcpy(&s_turn[1], &view, 4);
}

void SRMDemoNoteViewHud(const Fvector& shift)
{
	memcpy(&s_turn[2], &shift, 12);
}

// ---------------------------------------------------------------------------------------------
// SRMDemoGame.h
// ---------------------------------------------------------------------------------------------

// The values of the running game (SRMDemoGame.h); the sealed stream reads them.
ISrmParamSource* g_srm_param_source = nullptr;
void SRMDemoSetParamSource(ISrmParamSource* source_or_null) { g_srm_param_source = source_or_null; }

BOOL SRMDemoTintWord(u32& slot, u32& bits)
{
	uint32_t at = 0, word = 0;
	const bool good = g_srm_take_open && SealedTintWord(g_srm_take_id, RingStamp(), at, word);
	slot = at;
	bits = word;
	return good ? TRUE : FALSE;
}

void SRMDemoSetGameCapture(ISrmGameCapture* capture_or_null)
{
	s_capture = capture_or_null;
}

u64 SRMDemoStamp()
{
	return RingStamp();
}

#ifdef SRMD_TEST_BUILD
void SRMDemoScopeOpen(SSrmHookScope& scope, u32 hook) { new (scope.room) SGameScope(hook); }
void SRMDemoScopeClose(SSrmHookScope& scope) { ((SGameScope*)scope.room)->~SGameScope(); }
#endif

BOOL SRMDemoPush(u16 ring_type, u64 qpc, const void* a, u32 na, const void* b, u32 nb)
{
	SRMD_HOOK_TIME(kPushLine);
	SRMD_SELFCHECK_ANY_THREAD;
	if (!g_srm_take_open)
		return FALSE;
	return Push(ring_type, qpc, a, na, b, nb) ? TRUE : FALSE;
}
