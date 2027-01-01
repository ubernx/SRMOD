// The file ledger of the srm demo recorder, engine side (design D.2
// rows 17 and 20, F.2, F.3): the hook entry function of the open hook and the ledger's part of the save hook, the start
// scan and the copy of the parsed configuration on the main thread, and ILedgerIo, the disk and module access of the writer
// thread. What the ledger writes is decided in SrmLedgerClass.cpp.
//
// Threads: SRMDemoOnFileOpen runs on every thread that opens a file (the secondary thread does in play). The recorder
// part runs on the main thread. CLedgerIo runs on the writer thread only. Nothing here hashes on a game thread or
// touches the disk there; the start scan reads the engine's file table, which is memory.

#include "stdafx.h"

#include "../SRMDemo.h"
#include "../SRMDemoGame.h"
#include "SrmRecorder.h"
#include "SrmLedgerClass.h"
#include "SrmSealedSource.h"
#include "SrmSystem.h"

#pragma comment(lib, "version.lib")

using namespace srmd;

namespace {

// ---------------------------------------------------------------------------------------------
// The hook state
// ---------------------------------------------------------------------------------------------

bool Push(u16 type, u64 qpc, const void* a, u32 na, const void* b, u32 nb)
{
	return SRMDemoPush(type, qpc, a, na, b, nb) != FALSE;
}

SLedgerHook s_hook = { 0, 0, { 0 }, 0, { { { 0 } }, { 0 }, 0 }, Push };

// The hooks pass opens to the ledger only between the part's TakeStart and TakeEnd. g_srm_take_open turns true before
// the parts hear of the take (SrmRecorder.cpp), and an open of another thread in that window would take a reference
// from the old take's counter, so a take could hold one reference twice. Such an open is not recorded.
volatile long s_ready = 0;
bool s_prepared = false;

void CopyPath(char* dst, size_t cap, LPCSTR alias)
{
	dst[0] = 0;
	if (FS.path_exist(alias))
		_snprintf_s(dst, cap, _TRUNCATE, "%s", FS.get_path(alias)->m_Path);
}

// LedgerAliasFn: m_Root for the root, not m_Path, which of $level$ changes with every level.
void AliasFolder(const char* alias, bool root, char* out, size_t cap, void*)
{
	if (!root) {
		CopyPath(out, cap, alias);
		return;
	}
	out[0] = 0;
	if (FS.path_exist(alias) && FS.get_path(alias)->m_Root)
		_snprintf_s(out, cap, _TRUNCATE, "%s", FS.get_path(alias)->m_Root);
}

// ---------------------------------------------------------------------------------------------
// The disk and the modules, for the writer thread
// ---------------------------------------------------------------------------------------------

bool Wide(const char* s, wchar_t* out, int cap)
{
	return MultiByteToWideChar(CP_ACP, 0, s, -1, out, cap) > 0;
}

uint32_t UnixTime(const FILETIME& ft)
{
	// _finddata_t, which fills the engine's file table, counts seconds since 1970 (UTC).
	const u64 t = (u64)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
	return t < 116444736000000000ull ? 0 : (uint32_t)((t - 116444736000000000ull) / 10000000ull);
}

bool StatW(const wchar_t* path, uint64_t& size, uint32_t& mtime)
{
	WIN32_FILE_ATTRIBUTE_DATA a;
	if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
		return false;
	size = (u64)a.nFileSizeHigh << 32 | a.nFileSizeLow;
	mtime = UnixTime(a.ftLastWriteTime);
	return true;
}

bool ReadAll(HANDLE h, void* p, u32 n)
{
	u8* b = (u8*)p;
	while (n) {
		DWORD got = 0;
		if (!ReadFile(h, b, n, &got, nullptr) || !got)
			return false;
		b += got;
		n -= got;
	}
	return true;
}

class CLedgerIo : public ILedgerIo
{
public:
	CLedgerIo() : m_buffer(nullptr), m_archives_listed(false), m_archive_count(0), m_module_wait(0)
	{
		m_list.count = 0;
		m_fs_root[0] = m_game_data[0] = 0;
		m_game_folder[0] = 0;
	}

	// Main thread, before the writer thread runs: FS is not safe on the writer (a script's append_path inserts into
	// the same map), so the two folders are copied here. The engine registers $fs_root$ as "" when fsgame.ltx lies in
	// the working directory (LocatorAPI.cpp, _initialize): names of files then begin with nothing, as "gamedata\...",
	// and only the modules, which Windows names by their full path, need the folder itself.
	void SetRoots(const char* fs_root, const char* game_data)
	{
		_snprintf_s(m_fs_root, _TRUNCATE, "%s", fs_root);
		wchar_t root[MAX_PATH * 2];
		const bool given = fs_root[0] && Wide(fs_root, root, MAX_PATH * 2);
		const DWORD n = GetFullPathNameW(given ? root : L".", MAX_PATH * 2, m_game_folder, nullptr);
		if (!n || n >= MAX_PATH * 2)
			m_game_folder[0] = 0;
		_snprintf_s(m_game_data, _TRUNCATE, "%s", game_data);
	}

	bool Archive(uint32_t i, char* path, size_t cap) override
	{
		if (!m_archives_listed) {
			m_archives_listed = true;
			List();
		}
		if (i >= m_archive_count)
			return false;
		_snprintf_s(path, cap, _TRUNCATE, "%s", m_archive[i]);
		return true;
	}

	bool Stat(const char* path, uint64_t& size, uint32_t& mtime) override
	{
		wchar_t w[MAX_PATH * 2];
		return Wide(path, w, MAX_PATH * 2) && StatW(w, size, mtime);
	}

	bool ReadAt(const char* path, uint64_t offset, void* p, uint32_t n) override
	{
		wchar_t w[MAX_PATH * 2];
		if (!Wide(path, w, MAX_PATH * 2))
			return false;
		uint32_t none = 0;			// no waiting: a file that is held is asked for again later
		const HANDLE h = OpenRead(w, &none);
		if (h == INVALID_HANDLE_VALUE)
			return false;
		LARGE_INTEGER at;
		at.QuadPart = (LONGLONG)offset;
		const bool ok = SetFilePointerEx(h, at, nullptr, FILE_BEGIN) && ReadAll(h, p, n);
		CloseHandle(h);
		return ok;
	}

	EHashFile HashFile(const char* path, uint32_t most, uint64_t& size, uint32_t& mtime, SSha256& out) override
	{
		wchar_t w[MAX_PATH * 2];
		uint32_t none = 0;
		if (!Wide(path, w, MAX_PATH * 2) || !Begin(m_loose, w, &none))
			return HF_FAILED;
		size = m_loose.size;
		mtime = m_loose.mtime;
		if (size > most) {
			m_loose.Close();
			return HF_MORE;
		}
		return Go(m_loose, ~0ull, out);
	}

	EHashFile HashPiece(const char* path, bool first, uint32_t most, uint64_t& size, uint32_t& mtime, SSha256& out) override
	{
		wchar_t w[MAX_PATH * 2];
		uint32_t none = 0;
		if (first && (!Wide(path, w, MAX_PATH * 2) || !Begin(m_long, w, &none)))
			return HF_FAILED;
		size = m_long.size;
		mtime = m_long.mtime;
		return Go(m_long, most, out);
	}

	void HashPieceEnd() override { m_long.Close(); }

	bool Gone(const char* path) override
	{
		wchar_t w[MAX_PATH * 2];
		if (!Wide(path, w, MAX_PATH * 2))
			return true;
		const HANDLE look = OpenLook(w);
		if (look != INVALID_HANDLE_VALUE) {
			CloseHandle(look);
			return false;
		}
		const DWORD error = GetLastError();
		return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_INVALID_NAME || error == ERROR_BAD_PATHNAME;
	}

	bool Decompress(const void* in, uint32_t n, void* out, uint32_t out_n) override
	{
		// The engine's own call (file_from_archive); its work memory is thread-local (rt_compressor.cpp).
		return rtc_decompress(out, out_n, in, n) == out_n;
	}

	uint32_t Modules(bool& whole) override
	{
		if (!ListModules(m_list))
			m_list.count = 0;
		whole = m_list.count && m_list.whole;
		m_module_wait = 2 * kOpenPatienceMs;
		for (uint32_t i = 0; i < m_list.count; ++i) {
			SLedgerModuleInfo& m = m_module[i];
			const wchar_t* const path = m_list.Path(i);
			memset(&m, 0, sizeof(m));
			FileNameOf(path, m.name, sizeof(m.name));
			m.path = Sha256(path, wcslen(path) * sizeof(wchar_t));
			// The game unloads DLLs while this runs, at its end most of all. The answers are not those of the module then.
			for (int k = 0; k < kLooksAtModule; ++k) {
				Look(i, path, m);
				if (m.link_time && (m.where != 2 || !SystemPath(path)))
					break;
				if (!StillLoaded(m_list.one[i].base, path)) {
					m.where = !m.where ? 0 : SystemPath(path) ? 1 : 2;
					m.size = m_list.one[i].size;
					m.link_time = m.mtime = 0;
					memset(m.version, 0, sizeof(m.version));
					m.gone = true;
					break;
				}
			}
		}
		return m_list.count;
	}

	// Where a module lies, and what its file says.
	void Look(uint32_t i, const wchar_t* path, SLedgerModuleInfo& m)
	{
		m.where = Under(path, m_game_folder) ? 0 : SystemModule(m_list.one[i].base, path) ? 1 : 2;
		m.size = m_list.one[i].size;
		const wchar_t* const now = ModuleFile(m_list.one[i].base, path, m_module_path, &m_module_wait);
		if (!now)
			return;
		const HANDLE look = OpenLook(now);
		BY_HANDLE_FILE_INFORMATION fi;
		if (look != INVALID_HANDLE_VALUE) {
			if (GetFileInformationByHandle(look, &fi)) {
				m.size = fi.nFileSizeHigh ? 0xFFFFFFFFu : fi.nFileSizeLow;
				m.mtime = UnixTime(fi.ftLastWriteTime);
			}
			CloseHandle(look);
		}
		// Version opens the file by itself, as Windows does. While this handle is open no other program can get an oplock that this would wait for.
		const HANDLE file = OpenRead(now, &m_module_wait);
		if (file != INVALID_HANDLE_VALUE) {
			m.link_time = LinkTime(file);
			Version(now, m.version);
			CloseHandle(file);
		}
	}

	bool Module(uint32_t i, SLedgerModuleInfo& out) override
	{
		if (i >= m_list.count)
			return false;
		out = m_module[i];
		return true;
	}

	bool HashModule(uint32_t i, SSha256& out) override
	{
		const wchar_t* const now = i < m_list.count ? ModuleFile(m_list.one[i].base, m_list.Path(i), m_module_path, &m_module_wait) : nullptr;
		if (!now || !Begin(m_module_file, now, &m_module_wait))
			return false;
		// Another module may have come to the place of this one since the list was made.
		if (m_module_file.size != m_module[i].size || m_module_file.mtime != m_module[i].mtime) {
			m_module_file.Close();
			return false;
		}
		return Go(m_module_file, ~0ull, out) == HF_DONE;
	}

private:
	enum { kArchives = 48, kChunk = 256 << 10 };
	struct SReading		// a file on its way through SHA-256
	{
		HANDLE file;
		u64 size, left;
		uint32_t mtime;
		CSha256Fast hash;

		SReading() : file(INVALID_HANDLE_VALUE), size(0), left(0), mtime(0) {}
		void Close()
		{
			if (file != INVALID_HANDLE_VALUE)
				CloseHandle(file);
			file = INVALID_HANDLE_VALUE;
		}
	};

	// What the engine registers as archives (LocatorAPI.cpp ProcessOne): files whose extension begins with ".db".
	// The vanilla layout keeps them in $fs_root$; a mod may put them below $game_data$. Archives in other folders of
	// fsgame.ltx become placeholders when an open shows them.
	void List()
	{
		Find(m_fs_root, false, 0);		// empty: the working directory
		if (m_game_data[0])
			Find(m_game_data, true, 0);
	}

	void Find(const char* folder, bool recurse, int depth)
	{
		if (depth > 16)
			return;
		char pattern[520];
		_snprintf_s(pattern, _TRUNCATE, "%s*", folder);
		WIN32_FIND_DATAA fd;
		const HANDLE h = FindFirstFileA(pattern, &fd);
		if (h == INVALID_HANDLE_VALUE)
			return;
		do {
			if (fd.cFileName[0] == '.' || (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN))
				continue;
			char path[520];
			_snprintf_s(path, _TRUNCATE, "%s%s", folder, fd.cFileName);
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
				if (recurse) {
					strcat_s(path, "\\");
					Find(path, true, depth + 1);
				}
				continue;
			}
			const char* ext = strrchr(fd.cFileName, '.');
			if (ext && !_strnicmp(ext, ".db", 3) && m_archive_count < kArchives) {
				// Lower case as the engine's names (ProcessOne: xr_strlwr).
				_snprintf_s(m_archive[m_archive_count], _TRUNCATE, "%s", path);
				_strlwr_s(m_archive[m_archive_count]);
				++m_archive_count;
			}
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}

	static bool Begin(SReading& f, const wchar_t* path, uint32_t* budget = nullptr)
	{
		f.Close();
		f.file = OpenRead(path, budget);
		BY_HANDLE_FILE_INFORMATION fi;
		if (f.file == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(f.file, &fi)) {
			f.Close();
			return false;
		}
		f.size = f.left = (u64)fi.nFileSizeHigh << 32 | fi.nFileSizeLow;
		f.mtime = UnixTime(fi.ftLastWriteTime);
		f.hash.Reset();
		return true;
	}

	EHashFile Go(SReading& f, u64 most, SSha256& out)
	{
		if (!m_buffer)
			m_buffer = (u8*)malloc(kChunk);
		bool ok = f.file != INVALID_HANDLE_VALUE && m_buffer != nullptr;
		while (ok && f.left && most) {
			const u64 k = f.left < most ? f.left : most;
			const u32 n = k < (u64)kChunk ? (u32)k : (u32)kChunk;
			ok = ReadAll(f.file, m_buffer, n);
			if (ok)
				f.hash.Update(m_buffer, n);
			f.left -= n;
			most -= n;
		}
		if (ok && f.left)
			return HF_MORE;
		f.Close();
		if (!ok)
			return HF_FAILED;
		out = f.hash.Final();
		return f.hash.Ok() ? HF_DONE : HF_FAILED;
	}

	// The link time stamp from the file's PE header (the loaded image could go away while it is read).
	static u32 LinkTime(HANDLE file)
	{
		u8 head[4096];
		DWORD got = 0;
		if (!ReadFile(file, head, sizeof(head), &got, nullptr) || got < 64)
			return 0;
		u32 pe;
		memcpy(&pe, head + 0x3C, 4);
		if (pe > got - 12 || memcmp(head + pe, "PE\0\0", 4))
			return 0;
		u32 stamp;
		memcpy(&stamp, head + pe + 8, 4);
		return stamp;
	}

	static void Version(const wchar_t* path, u16 out[4])
	{
		DWORD unused = 0;
		const DWORD n = GetFileVersionInfoSizeW(path, &unused);
		if (!n || n > 1 << 20)
			return;
		void* const data = malloc(n);
		VS_FIXEDFILEINFO* fixed = nullptr;
		UINT fixed_n = 0;
		if (data && GetFileVersionInfoW(path, 0, n, data) && VerQueryValueW(data, L"\\", (void**)&fixed, &fixed_n) &&
			fixed && fixed_n >= sizeof(VS_FIXEDFILEINFO)) {
			out[0] = HIWORD(fixed->dwFileVersionMS);
			out[1] = LOWORD(fixed->dwFileVersionMS);
			out[2] = HIWORD(fixed->dwFileVersionLS);
			out[3] = LOWORD(fixed->dwFileVersionLS);
		}
		free(data);
	}

	u8* m_buffer;
	char m_fs_root[520], m_game_data[520];
	wchar_t m_game_folder[MAX_PATH * 2];	// $fs_root$ as a full path
	SReading m_loose, m_long, m_module_file;	// the second is read in pieces, and the others may be asked for in between
	bool m_archives_listed;
	char m_archive[kArchives][520];
	u32 m_archive_count;
	SModuleList m_list;
	wchar_t m_module_path[kModuleFileRoom];
	uint32_t m_module_wait;		// what is left of the time that a program which holds files of m_list may cost, their hashes included
	SLedgerModuleInfo m_module[SModuleList::kMost];		// as m_list
};

// ---------------------------------------------------------------------------------------------
// The recorder part: start scan and configuration dump in slices, on the main thread
// ---------------------------------------------------------------------------------------------

class CLedgerPart : public ISrmRecorderPart
{
public:
	enum { kScanSlice = 256, kConfigSlice = 64, kPiece = 60 << 10 };

	CLedgerPart() : m_scan_folder(0), m_scan_list(nullptr), m_scan_at(0), m_cfg_active(false), m_cfg_run(0), m_cfg_seq(0),
		m_cfg_section(0), m_fill(0) {}

	void TakeStart() override
	{
		// SRMDemoStartup prepared the folders; this call only matters for a build that does not call it there.
		LedgerPrepare();
		InterlockedExchange(&s_hook.ref, 0);
		InterlockedExchange(&s_ready, 1);
		StopScan();
		m_scan_folder = 0;
		m_scan_at = 0;
		ConfigStart();
	}

	void TakeEnd() override
	{
		InterlockedExchange(&s_ready, 0);
		StopScan();
		m_scan_folder = kFolders;
		m_cfg_active = false;
	}

	void FrameMove() override
	{
		Scan();
		if (SealedSource().ConfigAgain())
			ConfigStart();
		ConfigSlice();
	}

	void Present(u32) override {}

	// F.2: the parsed configuration again at every KERNEL:start; the epoch is the nearest the part is told of.
	void EpochStart() override { ConfigStart(); }

private:
	enum { kFolders = 3 };

	void StopScan()
	{
		if (m_scan_list)
			FS.file_list_close(m_scan_list);
		m_scan_list = nullptr;
	}

	// F.3 (2): the entries of config\, scripts\ and spawns\ in the engine's file table, as OPEN with the flag
	// "start scan"; the writer re-reads them. A refused push is tried again in the next frame.
	void Scan()
	{
		static const char* const folders[kFolders] = { "$game_config$", "$game_scripts$", "$game_spawn$" };
		u32 done = 0;
		while (m_scan_folder < kFolders && done < kScanSlice) {
			if (!m_scan_list) {
				if (FS.path_exist(folders[m_scan_folder]))
					m_scan_list = FS.file_list_open(folders[m_scan_folder], "", FS_ListFiles);
				m_scan_at = 0;
				if (!m_scan_list) {
					++m_scan_folder;
					continue;
				}
			}
			if (m_scan_at >= m_scan_list->size()) {
				StopScan();
				++m_scan_folder;
				continue;
			}
			string_path full;
			FS.update_path(full, folders[m_scan_folder], (*m_scan_list)[m_scan_at]);
			xr_strlwr(full);
			const CLocatorAPI::file* d = FS.exist(full);
			if (d && !LedgerOpen(s_hook, RingStamp(), full, d->vfs, d->ptr, d->size_real, d->size_compressed, d->modif, nullptr, 0,
				OPF_START_SCAN))
				return;
			++m_scan_at;
			++done;
		}
	}

	void ConfigStart()
	{
		m_cfg_active = pSettings != nullptr;
		++m_cfg_run;
		m_cfg_seq = 0;
		m_cfg_section = 0;
		m_fill = 0;
	}

	bool Flush(bool last)
	{
		SLedgerFactConfig f = { m_cfg_run, m_cfg_seq, last ? 1u : 0u, 0 };
		if (!SRMDemoPush(LF_CONFIG, RingStamp(), &f, sizeof(f), m_buffer, m_fill))
			return false;
		++m_cfg_seq;
		m_fill = 0;
		return true;
	}

	bool Add(const char* s, size_t n)
	{
		while (n) {
			if (m_fill == kPiece && !Flush(false))
				return false;
			const size_t k = n < kPiece - m_fill ? n : kPiece - m_fill;
			memcpy(m_buffer + m_fill, s, k);
			m_fill += (u32)k;
			s += k;
			n -= k;
		}
		return true;
	}

	bool AddZ(const shared_str& s)
	{
		const char* p = *s ? *s : "";
		return Add(p, strlen(p) + 1);
	}

	// F.2: SHA-256 over the canonical dump of pSettings, copied here and hashed on the writer. Sections and keys are
	// in the engine's sorted order; each key is "section\0key\0value\0", an empty section "section\0\0\0". A refused
	// piece starts a new run in the next frame; the writer drops a run with a missing piece.
	void ConfigSlice()
	{
		if (!m_cfg_active)
			return;
		CInifile::Root& root = pSettings->sections();
		bool ok = true;
		for (u32 k = 0; ok && k < kConfigSlice && m_cfg_section < root.size(); ++k, ++m_cfg_section) {
			CInifile::Sect* s = root[m_cfg_section];
			if (!s)
				continue;
			if (s->Data.empty())
				ok = AddZ(s->Name) && Add("\0\0", 2);
			for (CInifile::SectIt it = s->Data.begin(); ok && it != s->Data.end(); ++it)
				ok = AddZ(s->Name) && AddZ(it->first) && AddZ(it->second);
		}
		if (ok && m_cfg_section >= root.size()) {
			ok = Flush(true);
			if (ok)
				m_cfg_active = false;
		}
		if (!ok)
			ConfigStart();
	}

	u32 m_scan_folder;
	xr_vector<LPSTR>* m_scan_list;
	u32 m_scan_at;
	bool m_cfg_active;
	u32 m_cfg_run, m_cfg_seq, m_cfg_section;
	u32 m_fill;
	char m_buffer[kPiece];
};

CLedgerIo s_io;
CLedgerEncoder s_encoder(s_io);
CLedgerPart s_part;

struct SRegister
{
	SRegister()
	{
		WriterRegister(RT_LEDGER, &s_encoder);
		s_encoder.SetConfigSink(&SealedSource());
		RecorderAddPart(&s_part);
	}
} s_register;

}	// namespace

void srmd::LedgerPrepare()
{
	if (s_prepared)
		return;
	s_prepared = true;
	CopyPath(s_hook.app_data_root, sizeof(s_hook.app_data_root), "$app_data_root$");
	s_hook.root_n = strlen(s_hook.app_data_root);
	// Every content folder, not only $game_data$: one line of fsgame.ltx may put $game_config$ (or any other content
	// alias, or the root of $level$, through which level.ltx is read) below $app_data_root$, and the game's
	// configuration read from there is no console configuration.
	LedgerContentFill(s_hook.content, &AliasFolder, 0);
	char root[520], game_data[520];
	CopyPath(root, sizeof(root), "$fs_root$");
	CopyPath(game_data, sizeof(game_data), "$game_data$");
	s_io.SetRoots(root, game_data);
}

// ---------------------------------------------------------------------------------------------
// Hooks
// ---------------------------------------------------------------------------------------------

void SRMDemoOnFileOpen(LPCSTR name, u32 vfs, u32 ptr, u32 size_real, u32 size_compressed, u32 modif, const void* data, u32 data_size)
{
	if (!g_srm_take_open || !s_ready)
		return;
	LedgerOpen(s_hook, RingStamp(), name, vfs, ptr, size_real, size_compressed, modif, data, data_size, data ? 0 : OPF_STREAM);
}

void srmd::LedgerSaveWritten(LPCSTR name, const void* stored_bytes, u32 stored, u32 raw)
{
	if (!g_srm_take_open || !s_ready)
		return;
	LedgerSave(s_hook, RingStamp(), name, stored_bytes, stored, raw);
}
