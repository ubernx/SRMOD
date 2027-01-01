// The file scan (SrmFileScan.h), engine side: copies what the scan has to know of the engine's file system on the main thread and
// hands its results to the sealed stream. The copy is made once at the start of the process, before the first frame. The scan looks at
// the files then; it reads nothing before the first take. While a take runs, what the engine registers later follows, a little of it
// per frame.

#include "stdafx.h"

#include "SrmRecorder.h"
#include "SrmTestCommands.h"
#include "SrmFileScan.h"
#include "../SRMFrameHost.h"
#include "../../IGame_Level.h"
#include "../../XR_IOConsole.h"
#include "../../xr_ioc_cmd.h"

using namespace srmd;

namespace {

enum { kEntriesPerFrame = 256 };	// of the engine's file table, which has about 31000

bool Unpack(const void* in, uint32_t n, void* out, uint32_t out_n) { return rtc_decompress_safe(out, out_n, in, n); }

// Called on the scan's thread: only whether the pointer is there.
bool LevelLoaded() { return g_pGameLevel != nullptr; }

// While the process begins, before the engine reads a file.
const SBeginning s_began = TheBeginning();

CFileScan& s_scan = *new CFileScan();		// never destroyed, see its destructor

#if SRMD_EVIDENCE_TESTS
// Only with -srm_test, for the test scenarios: how far the scan has come. With the word quit the game also ends itself when the scan has
// been done for 45 s; with hold the scan stands still until the word run.
bool s_quit_when_done = false;

class CCC_SrmTestScan : public IConsole_Command
{
public:
	CCC_SrmTestScan(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args)
	{
		if (!xr_strcmp(args, "quit"))
			s_quit_when_done = true;
		if (!xr_strcmp(args, "hold") || !xr_strcmp(args, "run"))
			s_scan.Hold(!xr_strcmp(args, "hold"));
		static const char* const states[] = { "not begun", "runs", "done", "failed" };
		SSealedScan v;
		s_scan.Progress(v);
		Msg("srm_demos_test: scan %s, archives %u/%u, extents %u/%u, MB %u/%u, loose files %u/%u, %s, waits for%s%s%s%s%s%s%s", states[v.state & 3], v.archives_done, v.archives,
			v.extents_done, v.extents, (u32)(v.bytes_done / 1000000), (u32)(v.bytes / 1000000), v.loose_done, v.loose, v.slowed ? "slowed" : "not slowed",
			v.waits & SCW_PROCESSOR ? " processor" : "", v.waits & SCW_DISK ? " disk" : "", v.waits & SCW_ENCODER ? " encoder" : "",
			v.waits & SCW_HELD ? " test" : "", v.waits & SCW_LOAD ? " level" : "", v.waits & SCW_OUTSIDE ? " nothing any more, it was stopped from outside" : "", v.waits ? "" : " nothing");
		if (v.trickles)
			Msg("srm_demos_test: scan trickles");
	}
	virtual void Save(IWriter*) {}
};
#endif

class CFileScanPart : public ISrmRecorderPart
{
public:
	CFileScanPart() : m_input(nullptr), m_more(nullptr), m_archives(0), m_serial(0), m_mark(0), m_files(0), m_walks(false), m_done_at(0) { m_cursor[0] = 0; }

	void Prepare()
	{
		if (m_input)
			return;
		// Never deleted: the scan may still read them while the process ends.
		m_input = Input();
		m_more = Input();
		if (!m_input || !m_more)
			return;
#if SRMD_EVIDENCE_TESTS
		if (SRMTestFlag())
			CMD1(CCC_SrmTestScan, SRMD_TEST_SCAN);
#endif
		m_serial = FS.table_serial();
		Archives(*m_input);
		m_cursor[0] = 0;
		while (!Entries(*m_input)) {}
		m_mark = m_input->Mark();
		m_files = Files(*m_input);
		if (!s_scan.Start(m_input, Unpack, LevelLoaded))
			Msg("! srm_demos: the scan of the game files could not start");
	}
	void TakeStart() override
	{
		Prepare();
		s_scan.Go();
	}
	void FrameMove() override
	{
		Watch(false);
#if SRMD_EVIDENCE_TESTS
		if (s_quit_when_done)
			QuitWhenDone();
#endif
	}
	void TakeEnd() override { Watch(true); }
	void Present(u32) override {}
	void EpochStart() override {}

private:
	// What the engine has registered since the last time. all: in this frame, not a piece of it.
	void Watch(bool all)
	{
		if (!m_input || !m_more)
			return;
		if (!m_walks && m_serial != FS.table_serial() && s_scan.MoreFree()) {
			m_serial = FS.table_serial();
			m_more->Again();
			Archives(*m_more);		// their time is that of this frame
			m_cursor[0] = 0;
			m_walks = true;
		}
		bool end = false;
		while (m_walks && !end) {
			end = Entries(*m_more);
			if (!all)
				break;
		}
		if (end) {
			m_walks = false;
			Archives(*m_more);
			// Most of what the engine registers is a file that it has written itself, such as a save.
			if (m_more->m_archives || m_more->Mark() != m_mark || Files(*m_more) != m_files) {
				m_mark = m_more->Mark();
				m_files = Files(*m_more);
				s_scan.More(m_more);
			}
		}
		s_scan.Engine(FS.archive_count(), m_walks || m_serial != FS.table_serial());
	}
	static u32 Files(const CScanInput& of) { return of.m_loose_files + of.m_missing; }
	// The archives that no input had yet.
	void Archives(CScanInput& to)
	{
		CLocatorAPI::archive_info_t archive;
		for (; FS.archive_info(m_archives, archive); ++m_archives)
			to.Archive(archive.path, archive.file, archive.size, archive.writer_at_mount != FALSE);
	}
	// The next rows of the engine's file table. True: that was the end.
	bool Entries(CScanInput& to)
	{
		CLocatorAPI::loose_info entries[kEntriesPerFrame];
		bool end = false;
		const u32 n = FS.loose_entries(m_cursor, entries, kEntriesPerFrame, end);
		for (u32 i = 0; i < n; ++i)
			to.Loose(entries[i].name, entries[i].size, entries[i].modif, true);
		// The files behind an entry of an archive: hardly ever there.
		CLocatorAPI::loose_info hidden;
		string_path at = "";
		while (end && FS.hidden_loose(at, hidden))
			if (hidden.name)
				to.Loose(hidden.name, hidden.size, hidden.modif, false);
		return end;
	}
#if SRMD_EVIDENCE_TESTS
	void QuitWhenDone()
	{
		SSealedScan v;
		s_scan.Progress(v);
		if (v.state < SCAN_DONE)
			m_done_at = GetTickCount();
		else if (GetTickCount() - m_done_at > 45000) {
			s_quit_when_done = false;
			Console->Execute("quit");
		}
	}
#endif
	// Folders, names and aliases.
	static CScanInput* Input()
	{
		CScanInput* const input = new (std::nothrow) CScanInput();
		if (!input)
			return nullptr;
		char working[520], game[520];
		DWORD n = GetCurrentDirectoryA(sizeof(working), working);
		if (!n || n >= sizeof(working))
			working[0] = 0;
		// "" when fsgame.ltx lies in the working directory.
		LPCSTR root = FS.path_exist("$fs_root$") ? FS.get_path("$fs_root$")->m_Path : "";
		n = GetFullPathNameA(root[0] ? root : ".", sizeof(game), game, nullptr);
		if (!n || n >= sizeof(game))
			game[0] = 0;
		input->Folders(game, working);
		input->Began(s_began);

		SPrivacyNames names;
		memset(&names, 0, sizeof(names));
		_snprintf_s(names.user, _TRUNCATE, "%s", Core.UserName);
		_snprintf_s(names.computer, _TRUNCATE, "%s", Core.CompName);
		if (FS.path_exist("$app_data_root$"))
			_snprintf_s(names.app_data_root, _TRUNCATE, "%s", FS.get_path("$app_data_root$")->m_Path);
		_snprintf_s(names.fs_root, _TRUNCATE, "%s", game);
		input->Names(names);

		u32 size = 0;
		if (const void* const text = FS.config_text(size))
			input->Config(text, size);
		LPCSTR name;
		for (u32 i = 0; const FS_Path* const path = FS.alias_info(i, name); ++i)
			input->Alias(name, path->m_Flags.flags, path->m_Path ? path->m_Path : "", path->m_Root ? path->m_Root : "");
		return input;
	}

	CScanInput *m_input, *m_more;		// at the start; what came later
	u32 m_archives, m_serial;			// archives that the scan knows; the state of the engine's table that it knows
	uint64_t m_mark;					// of the loose files that it knows
	u32 m_files;						// how many they are
	bool m_walks;						// through the table, for m_more
	DWORD m_done_at;
	string_path m_cursor;
};
CFileScanPart s_part;

struct SBeat : ISealedBeat
{
	struct SOut : IScanOut
	{
		CSealedEncoder& encoder;
		uint64_t t_us;
		SOut(CSealedEncoder& e, uint64_t t) : encoder(e), t_us(t) {}
		bool Item(uint16_t type, const void* bytes, size_t n, ESealedClass cls) override { return encoder.Item(type, 1, t_us, bytes, n, cls); }
		bool Room(uint16_t type, size_t n, ESealedClass cls) override { return encoder.Room(type, n, cls); }
		uint32_t Waiting() override { return encoder.Count(); }
		bool ProbeValue(uint32_t number, uint64_t& value) override { return encoder.ProbeValue(number, value); }
	};
	void Beat(ESealedAsk why, uint64_t t_us, CSealedEncoder& encoder) override
	{
		SOut out(encoder, t_us);
		s_scan.Give(why, t_us, out);
	}
	SBeat()
	{
		SealedEncoder().AddBeat(this);
		RecorderAddPart(&s_part);
	}
} s_beat;

}	// namespace

void srmd::FileScanPrepare()
{
	s_part.Prepare();
}

void srmd::FileScanLoading(bool on)
{
	s_scan.Loading(on);
}

void srmd::FileScanAwake()
{
	s_scan.Awake();
}

void srmd::FileScanStop()
{
	s_scan.Stop(200);
}
