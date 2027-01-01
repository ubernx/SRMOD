// What the recorder itself has for the sealed stream (format/SrmSealedItems.h), the part on the main thread: CONDITIONS and
// PURE, the text of the console settings, and the sample for WITNESS. SrmSealedSource.h is the part on the writer thread.
//
// Everything here reads. Work that takes long is cut into slices of a frame; an item that the ring refuses is tried again in
// the next one.

#include "stdafx.h"

#include "SrmRecorder.h"
#include "SrmSealedPush.h"
#include "SrmSealedSource.h"
#include "SrmFileScan.h"
#include "../format/SrmRecords.h"
#include "../SRMDemoFacts.h"
#include "../SRMDemoGame.h"
#include "../../SrmPure.h"
#include "../../XR_IOConsole.h"
#include "../../xr_ioc_cmd.h"
#include "../../IGame_Level.h"
#include "../../IGame_Persistent.h"

#include <new>

using namespace srmd;

namespace {

enum
{
	kConditionsBytes = 12 << 10,
	kPureItems = 128, kPureBytes = 24 << 10,
	kConsoleBytes = 96 << 10,
	kSliceUs = 200				// of the console text in one frame
};

void (*s_random_source)(char solver[64], char seeds[128]) = nullptr;

// The files outside of the content of the game that scripts took, since the game began: what each held at that moment, ready for the stream. A file that is
// taken away later is here all the same. Every take has all of them.
struct SScriptFiles
{
	enum { kMost = 32, kLargest = 16 << 20 };
	struct SOne { uint8_t* body; size_t n; };
	SOne of[kMost];
	u32 count;

	static void Fill(LPSTR to, size_t cap, LPCSTR alias)
	{
		char full[520];
		LPCSTR path = FS.path_exist(alias) ? FS.get_path(alias)->m_Path : "";
		const DWORD n = GetFullPathNameA(path[0] ? path : ".", sizeof(full), full, nullptr);
		if (n && n < sizeof(full))
			strncpy_s(to, cap, full, _TRUNCATE);
	}
	void Add(LPCSTR path, uint8_t how)
	{
		char full[520];
		const DWORD length = GetFullPathNameA(path, sizeof(full), full, nullptr);
		if (count >= kMost || !length || length >= sizeof(full))
			return;
		SPrivacyNames names;
		memset(&names, 0, sizeof(names));
		strncpy_s(names.user, Core.UserName, _TRUNCATE);
		strncpy_s(names.computer, Core.CompName, _TRUNCATE);
		Fill(names.app_data_root, sizeof(names.app_data_root), "$app_data_root$");
		Fill(names.fs_root, sizeof(names.fs_root), "$fs_root$");
		char shown[kSealedScriptFileName];
		SSealedScriptFile v = SSealedScriptFile();
		v.how = how;
		v.name.s = shown;
		v.name.n = TreatPath(names, full, length, shown, sizeof(shown));

		char* bytes = nullptr;
		char* text = nullptr;
		CScanHeap heap;
		const HANDLE h = CreateFileA(full, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
		LARGE_INTEGER size;
		DWORD got = 0;
		if (h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &size) && size.QuadPart <= kLargest && (bytes = (char*)heap.Get((size_t)size.QuadPart + 1)) != nullptr &&
			ReadFile(h, bytes, (DWORD)size.QuadPart, &got, nullptr) && got == (DWORD)size.QuadPart) {
			v.flags |= SFF_READ;
			v.size = got;
			v.hash = Sha256(bytes, got);
			const size_t part = got < (DWORD)kSealedScriptFileText ? got : (size_t)kSealedScriptFileText;
			size_t n = 0;
			uint32_t changed = 0;
			if (TreatLines(heap, names, bytes, part, &text, &n, &changed)) {
				v.text.s = text;
				v.text.n = n < (size_t)kSealedScriptFileText ? n : (size_t)kSealedScriptFileText;
				if (part < got || v.text.n < n)
					v.flags |= SFF_CUT;
				if (changed)
					v.flags |= SFF_REPLACED;
			}
		}
		if (h != INVALID_HANDLE_VALUE)
			CloseHandle(h);
		const size_t cap = kSealedScriptFileHead + v.name.n + v.text.n;
		SOne one = { (uint8_t*)malloc(cap), 0 };
		one.n = one.body && v.name.n ? Encode(v, one.body, cap) : 0;
		bool known = !one.n;		// the same file with the same content once
		for (u32 i = 0; i < count && !known; ++i)
			known = of[i].n == one.n && !memcmp(of[i].body, one.body, one.n);
		if (known)
			free(one.body);
		else
			of[count++] = one;
		heap.Give(text);
		heap.Give(bytes);
	}
};
SScriptFiles s_script_files;

// The text of cfg_save goes here. What does not fit is cut off at a line.
struct CTextWriter : public IWriter
{
	char* p;
	u32 n;
	virtual void seek(u32) {}
	virtual u32 tell() { return n; }
	virtual void w(const void* from, u32 count)
	{
		if (count > (u32)kConsoleBytes - n)
			return;
		memcpy(p + n, from, count);
		n += count;
	}
};

// Never destroyed: the memory of the engine is gone when the static objects of the exe go.
CTextWriter& Writer()
{
	alignas(CTextWriter) static char place[sizeof(CTextWriter)];
	static CTextWriter* const writer = new (place) CTextWriter();
	return *writer;
}

class CSealedPart : public ISrmRecorderPart
{
public:
	CSealedPart() : m_level_at_start(false), m_at(nullptr), m_seen(0), m_console(false), m_always(false), m_position(nullptr),
		m_text(nullptr), m_files(0) {}

	void TakeStart() override
	{
		if (!m_text)
			m_text = (char*)malloc(sizeof(SFactConsole) + kConsoleBytes);
		m_level_at_start = g_pGameLevel != nullptr;
		m_pace.Sent(SrmPureSerial(), RingStamp());
		m_seen = SrmPureSerial();
		m_was.Restart(nullptr, 0);
		Active(false);
		m_at = "start";
		m_files = 0;
		ConsoleStart(true);
	}

	void TakeEnd() override
	{
		m_at = nullptr;
		m_console = false;
	}

	void FrameMove() override
	{
		// What is active is asked at a change only, and not in every frame.
		if (m_seen != SrmPureSerial()) {
			m_seen = SrmPureSerial();
			Active(false);
		}
		if (!m_at && m_pace.Due(SrmPureSerial(), RingStamp(), CPU::qpc_freq))
			m_at = "change";
		if (m_at && Conditions(m_at))
			m_at = nullptr;
		if (m_console)
			ConsoleSlice(false);
		ScriptFiles();
	}

	void Present(u32) override {}

	void EpochStart() override
	{
		if (!m_at)
			m_at = "epoch";
		if (!m_console)			// else the first text of the take is still on its way
			ConsoleStart(false);
	}

	// In front of an end and of a snapshot; behind a snapshot the take goes on.
	void Ending()
	{
		Conditions("end");
		ConsoleStart(true);
		ConsoleSlice(true);
		ScriptFiles();
	}

private:
	// Those that this take does not have yet. One that the ring refuses comes again.
	void ScriptFiles()
	{
		while (m_files < s_script_files.count && SealedPush(SI_SCRIPTFILE, 1, RingStamp(), s_script_files.of[m_files].body, s_script_files.of[m_files].n))
			++m_files;
	}

	// The names that are active now join those since the item before, or begin them anew.
	void Active(bool anew)
	{
		LPCSTR names[CNamesSince::kMost];
		const u32 total = SrmPureActive(names, CNamesSince::kMost), n = total < (u32)CNamesSince::kMost ? total : (u32)CNamesSince::kMost;
		if (anew)
			m_was.Restart(names, n);
		else
			m_was.Add(names, n);
	}

	// CONDITIONS, and PURE behind it. False: the ring refused one of them, and both have to come again. The first may be in the
	// stream already, so a CONDITIONS without its PURE is possible there.
	bool Conditions(LPCSTR at)
	{
		const u32 serial = SrmPureSerial();
		const u64 qpc = RingStamp();
		static char text[kConditionsBytes];
		static char lines[kPureBytes];
		static SSrmPureItem items[kPureItems];
		CSealedText t(text, sizeof(text));
		char solver[64] = "unknown", seeds[128] = "unknown", hex[20];
		if (s_random_source)
			s_random_source(solver, seeds);
		t.Pair("at", at);
		t.Pair("changes", m_pace.Changes(serial));		// since the pair before
		static char was[4 << 10];
		Active(false);
		m_was.Text(was, sizeof(was));
		t.Pair("was_active", was);
		t.Pair("pure", SrmPureOn() ? "1" : "0");
		t.Pair("solver_order", solver);
		t.Pair("random_seeds", seeds);
		sprintf_s(hex, "%016I64x", HooksFeatures());
		t.Pair("features", hex);
		sprintf_s(hex, "%08x", HooksTimeFactorBits());
		t.Pair("time_factor", hex);
		const shared_str level = g_pGameLevel ? g_pGameLevel->name() : shared_str();
		t.Pair("level", *level);
		t.Pair("level_when_take_began", m_level_at_start ? "1" : "0");
		FILETIME created, unused[3], now;
		if (GetProcessTimes(GetCurrentProcess(), &created, &unused[0], &unused[1], &unused[2])) {
			GetSystemTimeAsFileTime(&now);
			const u64 from = (u64)created.dwHighDateTime << 32 | created.dwLowDateTime, to = (u64)now.dwHighDateTime << 32 | now.dwLowDateTime;
			t.Pair("process_age_ms", to > from ? (to - from) / 10000 : 0);
		}
		HeadConditions(t);

		CSealedText p(lines, sizeof(lines));
		const u32 count = SrmPureItems(items, kPureItems);
		for (u32 i = 0; i < count && i < (u32)kPureItems; ++i) {
			const SSrmPureItem& from = items[i];
			SSealedPure v;
			v.name.s = from.name;
			v.name.n = strlen(from.name);
			v.effective.s = from.effective;
			v.effective.n = strnlen(from.effective, sizeof(from.effective));
			v.user.s = from.user;
			v.user.n = strnlen(from.user, sizeof(from.user));
			v.flags = (from.flags & (SPL_HELPER | SPL_FLOAT | SPL_TEXT)) | (from.fact ? SPL_FACT : 0);
			v.active = from.active != FALSE;
			PutPure(p, v);
		}
		if (!SealedPush(SI_CONDITIONS, 1, qpc, text, t.Size()) || !SealedPush(SI_PURE, 1, qpc, lines, p.Size()))
			return false;
		m_pace.Sent(serial, qpc);
		Active(true);
		return true;
	}

	void ConsoleStart(bool always)
	{
		m_console = Console && m_text;
		m_always = always;
		m_position = nullptr;
		Writer().p = m_text + sizeof(SFactConsole);
		Writer().n = 0;
	}

	// The loop of cfg_save, some commands per frame. 'whole': all that is left, now.
	void ConsoleSlice(bool whole)
	{
		if (!m_console)
			return;
		static const u64 budget = CPU::qpc_freq * kSliceUs / 1000000;
		const u64 begin = RingStamp();
		CTextWriter& w = Writer();
		CConsole::vecCMD& commands = Console->Commands;
		CConsole::vecCMD_IT it = m_position ? commands.upper_bound(m_position) : commands.begin();
		for (; it != commands.end(); ++it) {
			IConsole_Command& c = *it->second;
			IConsole_Command::TStatus s;
			// Save asks Status, and for these that would change the picture (HooksStatus).
			if (HooksStatusApplies(c.Name())) {
				if (HooksStatus(&c, s))
					w.w_printf("%s %s\r\n", c.Name(), s);
			}
			else
				SrmPureSave(c, &w);
			m_position = it->first;
			if (!whole && RingStamp() - begin > budget)
				return;
		}
		const SFactConsole f = { m_always ? 1u : 0u };
		memcpy(m_text, &f, sizeof(f));
		if (RingPush(RF_CONSOLE, RingStamp(), m_text, sizeof(f) + w.n) || whole)
			m_console = false;
	}

	bool m_level_at_start;
	LPCSTR m_at;				// why CONDITIONS and PURE are due; NULL: they are not
	CChangePace m_pace;			// of the changes that make a pair
	u32 m_seen;					// SrmPureSerial when m_was was looked at last
	CNamesSince m_was;			// what was active at any time since the pair before
	bool m_console, m_always;	// the text is being made; it is sent also when it is the same as the last one
	LPCSTR m_position;			// the last command that is in it
	char* m_text;				// SFactConsole, then the text
	u32 m_files;				// so many of s_script_files are in this take
};

CSealedPart s_part;

struct SRegister
{
	SRegister() { RecorderAddPart(&s_part); }
} s_register;

}	// namespace

void SRMDemoOnScriptFile(LPCSTR path, u32 how)
{
	if (path && path[0])
		s_script_files.Add(path, (uint8_t)how);
}

void SRMDemoSetRandomSource(void (*words)(char solver[64], char seeds[128])) { s_random_source = words; }

void srmd::SealedEnding() { s_part.Ending(); }

bool srmd::SealedWitnessDue(u64 qpc) { return SealedSource().WitnessDue(qpc); }

// At the begin of a frame.
void srmd::SealedWitness(ISrmGameCapture* capture, u64 qpc)
{
	SSealedWitness v;
	memset(&v, 0, sizeof(v));
	v.t_us = TakeTimeUs(qpc, g_srm_take_qpc, CPU::qpc_freq);
	v.time_global = Device.dwTimeGlobal;
	SSrmActorSample a;
	memset(&a, 0, sizeof(a));
	if (capture && g_pGameLevel && g_pGameLevel->bReady)
		capture->SampleActor(a, TRUE);
	if (a.present) {
		v.flags |= SWF_ACTOR;
		memcpy(v.position, &a.position, sizeof(v.position));
		memcpy(v.velocity, &a.velocity, sizeof(v.velocity));
		v.state_real = a.state_real;
		v.state_wishful = a.state_wishful;
		v.state_flags = a.flags | ACF_PRESENT;		// the record A has this bit from 'present'
		memcpy(&v.health, &a.health, 4);
		memcpy(&v.power, &a.power, 4);
	}
	SWriterStatus w;
	WriterStatus(w);
	if (w.take_open && w.seals && !memcmp(w.take_id, g_srm_take_id, sizeof(w.take_id))) {
		v.flags |= SWF_SEAL;
		v.seal = w.seals - 1;
		memcpy(v.chain, w.chain.b, sizeof(v.chain));
	}
	uint8_t body[kSealedWitnessSize];
	SealedPush(SI_WITNESS, 1, qpc, body, Encode(v, body, sizeof(body)));
}
