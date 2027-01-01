// srm_demo_verify policy make: the allow list of one gamedata for rule X10 (design
// F.8, F.6 X10, E.6a LEDGER).
//
//   srm_demo_verify policy make --game <dir> --gamedata <dir> --out files_<id>.txt [--keep-hidden]
//
// X10 is useless without a list, because the mod itself ships loose files. The list says which hashes belong to the
// game: the hash of every file of a hashed class as the game would get it, from the archives and the loose files.
// It is made with the recorder's own archive reader and class rules (srm_demo/rec/SrmArchive, SrmLedgerClass), so
// generator and recorder cannot disagree about a table hash or a class.
//
// What the game gets: the engine's registration (xrCore/LocatorAPI.cpp _initialize, Recurse, ProcessOne,
// ProcessArchive, Register) under the shipped fsgame.ltx of the mod's game folder:
//
//   $game_data$ = false| true| $fs_root$| gamedata\        (first field "recurse": false)
//   $game_ai$ ai\, $game_spawn$ spawns\, $game_anims$ anims\, $game_levels$ levels\, $game_meshes$ meshes\,
//   $game_dm$ meshes\, $game_shaders$ shaders\, $game_sounds$ sounds\, $game_textures$ textures\,
//   $game_scripts$ scripts\, $game_config$ config\         (all recursive, below $game_data$)
//   $level$ = false| false| $game_levels$                   (levels\ once more, flat)
//
// So: the archives of the game folder (flat, by name); then --gamedata flat, an archive or a loose file where it
// stands; then the alias folders in the order of these lines, recursively, every folder by the names of its entries.
// A later registration of a name replaces the earlier one, so a loose file hides an archive entry of the same name.
// An archive is registered once (ProcessArchive skips a path it has), a loose file at every scan. So in a folder the
// entries of "a.db0" replace the loose files of "a\" (the folder sorts first), but meshes\ is scanned twice and there
// the loose files register last. Archives below --gamedata register their entries under the folder their name gives
// (patch.db0 -> patch\). A loose file below a folder that no alias names is never registered and replaces nothing;
// the mod opens such files by path, so it is listed beside the archive entry of its name. An archive there is never
// registered either; its entries are not listed.
// The archives line counts the archives as the recorder finds them for its ARCHIVE records (SrmLedger.cpp List):
// extension beginning with ".db", the game folder flat, --gamedata recursively.
//
// The list (F.8): first line "archives <sha256>", the SHA-256 over the table hashes of all those archives sorted
// bytewise and joined; then "<class> <sha256> <size> <name>", sorted by name. Listed: every file of a hashed class
// but saves and console configuration (X10 does not look those up), and every loose file of another class that
// hides an archive entry (X10 judges those by name and size). The name is what the recorder writes for the file:
// $fs_root$\gamedata\... (SrmSanitise.cpp AddPath, the shipped fsgame.ltx), small letters. Archive entries are hashed
// after decompression (the engine's LZO through the in-tree xrCompress\lzo), and their CRC is compared with the table.
//
// --keep-hidden: the archive's own entry of a hashed file that a loose file hides is listed too, in front of that file's
// line, when its bytes differ. A player who lacks that loose file runs the unchanged game. For the list of a few
// files over the archives; in a list of the whole gamedata of the mod it would accept any mixture with the archives.
//
// The game folder and the gamedata are the author's own files, but they are read like any other input: every offset
// and size is checked before use. Nothing is written when a hashed file cannot be read: a list with a hole would
// give honest takes a finding.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "../../xr_3da/srm_demo/rec/SrmArchive.h"
#include "../../xr_3da/srm_demo/rec/SrmLedgerClass.h"
#include "../../xr_3da/srm_demo/format/SrmDeflate.h"
#include "rules/SrmPolicy.h"
#include "../../xrCompress/lzo/lzo1x.h"

namespace srmd {

namespace {

const char kRoot[] = "$fs_root$\\gamedata\\";
const uint32_t kMaxEntry = 256u << 20;	// as the recorder's re-read (CLedgerEncoder::kMaxReread)
const int kMaxDepth = 16;				// as the recorder's archive search

class CFile : public IArchiveSource
{
public:
	CFile() : m_h(INVALID_HANDLE_VALUE), m_size(0) {}
	~CFile()
	{
		if (m_h != INVALID_HANDLE_VALUE)
			CloseHandle(m_h);
	}
	CFile(const CFile&) = delete;
	CFile& operator=(const CFile&) = delete;

	bool Open(const std::wstring& path)
	{
		m_h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
			nullptr);
		LARGE_INTEGER n;
		if (m_h == INVALID_HANDLE_VALUE || !GetFileSizeEx(m_h, &n) || n.QuadPart < 0)
			return false;
		m_size = uint64_t(n.QuadPart);
		return true;
	}
	uint64_t Size() override { return m_size; }
	bool ReadAt(uint64_t offset, void* p, uint32_t n) override
	{
		if (offset > m_size || n > m_size - offset)
			return false;
		uint8_t* at = static_cast<uint8_t*>(p);
		while (n) {
			OVERLAPPED o;
			memset(&o, 0, sizeof(o));
			o.Offset = DWORD(offset);
			o.OffsetHigh = DWORD(offset >> 32);
			DWORD got = 0;
			if (!ReadFile(m_h, at, n, &got, &o) || !got)
				return false;
			at += got;
			offset += got;
			n -= got;
		}
		return true;
	}

private:
	HANDLE m_h;
	uint64_t m_size;
};

struct SEntry { std::string name; uint32_t size_real, size_compressed, crc, ptr; };

struct SArchive
{
	std::wstring path;
	std::string key;			// the path in small letters, to find the archive again by path
	SSha256 table;
	std::vector<SEntry> entries;
	bool registered;			// the engine registers an archive once
};

// The file the game gets under one name: an archive entry or a loose file.
struct SWinner
{
	int archive;				// index into the archives, -1: loose
	uint32_t entry;
	std::wstring loose;
	uint64_t loose_size;
	bool hides;					// a loose file that replaced an archive entry
	int hidden_archive;			// that entry, as 'archive' and 'entry'
	uint32_t hidden_entry;
};

struct SState
{
	FILE* log;
	std::vector<SArchive> archives;
	std::map<std::string, SWinner> files;				// what the file system gives under a name
	std::vector<std::pair<std::string, SWinner>> by_path;	// loose files below no alias folder: never registered
	uint32_t crc_mismatch;
	uint32_t decoded;			// entries stored with LZO
	bool failed;
};

std::string Narrow(const std::wstring& w)
{
	if (w.empty())
		return std::string();
	const int n = WideCharToMultiByte(CP_ACP, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
	std::string s(size_t(n > 0 ? n : 0), '\0');
	if (n > 0)
		WideCharToMultiByte(CP_ACP, 0, w.c_str(), int(w.size()), &s[0], n, nullptr, nullptr);
	return s;
}

// Small letters as the engine's xr_strlwr, separators as the engine writes them.
std::string Lower(std::string s)
{
	for (char& c : s) {
		if (c >= 'A' && c <= 'Z')
			c = char(c - 'A' + 'a');
		else if (c == '/')
			c = '\\';
	}
	return s;
}

bool IsArchiveName(const std::wstring& name)
{
	const size_t dot = name.rfind(L'.');
	return dot != std::wstring::npos && name.size() - dot >= 3 && _wcsnicmp(name.c_str() + dot, L".db", 3) == 0;
}

void Fail(SState& s, const char* what, const std::wstring& path)
{
	fprintf(s.log, "policy make: %s: %s\n", what, Narrow(path).c_str());
	s.failed = true;
}

struct SFill { std::vector<SEntry>* out; };

void OneEntry(void* ctx, const SArchiveEntry& e)
{
	SEntry x;
	x.name.assign(e.name, e.name_n);
	x.size_real = e.size_real;
	x.size_compressed = e.size_compressed;
	x.crc = e.crc;
	x.ptr = e.ptr;
	static_cast<SFill*>(ctx)->out->push_back(x);
}

// The table as CArchiveTable::Read reads it (its hash over the stored chunk), but with the names kept.
bool ReadTable(CFile& in, SArchive& a)
{
	STableChunk c;
	if (!ArchiveFindTable(in, c) || !c.size || c.size > uint32_t(kArchiveMaxTable))
		return false;
	std::vector<uint8_t> stored(c.size);
	if (!in.ReadAt(c.offset, stored.data(), c.size))
		return false;
	a.table = Sha256(stored.data(), stored.size());
	uint8_t* table = stored.data();
	size_t table_n = stored.size();
	uint8_t* decoded = nullptr;
	if (c.compressed) {
		ArchiveUnscramble(table, table_n);
		if (!LzhufDecode(table, table_n, &decoded, &table_n))
			return false;
		table = decoded;
	}
	SFill f = { &a.entries };
	const int parsed = ArchiveParseTable(table, table_n, OneEntry, &f);
	free(decoded);
	return parsed >= 0;
}

// One archive as the recorder lists it: its table, kept for the archives line and for a later registration.
void ReadArchive(SState& s, const std::wstring& path)
{
	SArchive a;
	a.path = path;
	a.key = Lower(Narrow(path));
	a.registered = false;
	CFile in;
	if (!in.Open(path) || !ReadTable(in, a)) {
		Fail(s, "the table of an archive cannot be read", path);
		return;
	}
	s.archives.push_back(a);
}

// An archive where the engine registers it: its entries under the folder its name gives (gamedata.db0 ->
// gamedata\), each replacing what stood under that name. A second scan of its folder registers nothing.
void RegisterArchive(SState& s, const std::wstring& path, const std::string& base)
{
	const std::string key = Lower(Narrow(path));
	for (size_t index = 0; index < s.archives.size(); ++index) {
		SArchive& a = s.archives[index];
		if (a.key != key)
			continue;
		if (a.registered)
			return;
		a.registered = true;
		for (uint32_t i = 0; i < a.entries.size(); ++i) {
			const SEntry& e = a.entries[i];
			// A folder of the table: the engine registers it as a folder, the game never opens it.
			if (e.name.empty() || e.name.back() == '\\' || e.name.back() == '/')
				continue;
			SWinner w;
			w.archive = int(index);
			w.entry = i;
			w.loose_size = 0;
			w.hides = false;
			w.hidden_archive = -1;
			w.hidden_entry = 0;
			s.files[base + Lower(e.name)] = w;
		}
		return;
	}
}

struct SFound { std::wstring name; bool folder; uint64_t size; };

// The entries of one folder in the engine's order: by name (xr_strcmp on the names as found), without hidden ones,
// "." and ".." and ".svn". Names beginning with '.' are skipped as the recorder's archive search skips them.
std::vector<SFound> List(const std::wstring& folder)
{
	std::vector<SFound> out;
	WIN32_FIND_DATAW fd;
	const HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE)
		return out;
	do {
		if (fd.cFileName[0] == L'.' || (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN))
			continue;
		SFound f;
		f.name = fd.cFileName;
		f.folder = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
		f.size = (uint64_t(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
		out.push_back(f);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	std::sort(out.begin(), out.end(), [](const SFound& a, const SFound& b) { return Narrow(a.name) < Narrow(b.name); });
	return out;
}

std::string Stem(const std::string& name) { return name.substr(0, name.rfind('.')); }

// Every archive below --gamedata, as the recorder's search finds them (SrmLedger.cpp List).
void FindArchives(SState& s, const std::wstring& folder, int depth)
{
	if (depth > kMaxDepth) {
		Fail(s, "folders nested too deep", folder);
		return;
	}
	for (const SFound& f : List(folder)) {
		const std::wstring path = folder + L"\\" + f.name;
		if (f.folder)
			FindArchives(s, path, depth + 1);
		else if (IsArchiveName(f.name))
			ReadArchive(s, path);
	}
}

// 'before': what the file system had under the name, or NULL.
SWinner Loose(const std::wstring& path, uint64_t size, const SWinner* before)
{
	SWinner w;
	w.archive = -1;
	w.entry = 0;
	w.loose = path;
	w.loose_size = size;
	w.hides = before && (before->archive >= 0 || before->hides);
	w.hidden_archive = w.hides ? before->archive >= 0 ? before->archive : before->hidden_archive : -1;
	w.hidden_entry = w.hides ? before->archive >= 0 ? before->entry : before->hidden_entry : 0;
	return w;
}

// One scan of the file system (CLocatorAPI::Recurse): 'rel' is the path below --gamedata with a closing backslash,
// or empty. Without 'recurse' the subfolders are skipped (bNoRecurse).
void Scan(SState& s, const std::wstring& folder, const std::string& rel, bool recurse, int depth)
{
	if (depth > kMaxDepth)
		return;	// FindArchives has failed already
	for (const SFound& f : List(folder)) {
		const std::wstring path = folder + L"\\" + f.name;
		const std::string name = Lower(Narrow(f.name));
		if (f.folder) {
			if (recurse)
				Scan(s, path, rel + name + "\\", true, depth + 1);
			continue;
		}
		if (IsArchiveName(f.name)) {
			RegisterArchive(s, path, kRoot + rel + Stem(name) + "\\");
			continue;
		}
		const std::string full = kRoot + rel + name;
		auto it = s.files.find(full);
		s.files[full] = Loose(path, f.size, it != s.files.end() ? &it->second : nullptr);
	}
}

// The folders of the alias lines of the shipped fsgame.ltx below $game_data$, in their order; "" is $game_data$.
struct SAlias { const wchar_t* folder; bool recurse; };
const SAlias kAliases[] = {
	{ L"", false },			// $game_data$
	{ L"ai", true },		// $game_ai$
	{ L"spawns", true },	// $game_spawn$
	{ L"anims", true },		// $game_anims$
	{ L"levels", true },	// $game_levels$
	{ L"meshes", true },	// $game_meshes$
	{ L"meshes", true },	// $game_dm$
	{ L"shaders", true },	// $game_shaders$
	{ L"sounds", true },	// $game_sounds$
	{ L"textures", true },	// $game_textures$
	{ L"scripts", true },	// $game_scripts$
	{ L"config", true },	// $game_config$
	{ L"levels", false },	// $level$
};

bool IsAliasFolder(const std::wstring& name)
{
	for (const SAlias& a : kAliases)
		if (a.folder[0] && _wcsicmp(a.folder, name.c_str()) == 0)
			return true;
	return false;
}

// The loose files below a folder that no alias names: never registered, opened by the mod by path.
void ByPath(SState& s, const std::wstring& folder, const std::string& rel, int depth)
{
	if (depth > kMaxDepth)
		return;
	for (const SFound& f : List(folder)) {
		const std::wstring path = folder + L"\\" + f.name;
		const std::string name = Lower(Narrow(f.name));
		if (f.folder)
			ByPath(s, path, rel + name + "\\", depth + 1);
		else if (!IsArchiveName(f.name)) {
			const std::string full = kRoot + rel + name;
			auto it = s.files.find(full);
			s.by_path.push_back(std::make_pair(full, Loose(path, f.size,
				it != s.files.end() && it->second.archive >= 0 ? &it->second : nullptr)));
		}
	}
}

bool HashLoose(const std::wstring& path, SSha256& out, uint64_t& size)
{
	CFile in;
	if (!in.Open(path))
		return false;
	size = in.Size();
	CSha256 h;
	std::vector<uint8_t> piece(1u << 20);
	for (uint64_t at = 0; at < size;) {
		const uint32_t n = uint32_t(size - at < piece.size() ? size - at : piece.size());
		if (!in.ReadAt(at, piece.data(), n))
			return false;
		h.Update(piece.data(), n);
		at += n;
	}
	out = h.Final();
	return true;
}

// The bytes the game gets for one entry: stored as they are, or LZO (xrCore/rt_compressor.cpp rtc_decompress) when
// the two sizes differ.
bool HashEntry(SState& s, CFile& in, const SEntry& e, SSha256& out)
{
	if (e.size_real > kMaxEntry || e.size_compressed > kMaxEntry || uint64_t(e.ptr) + e.size_compressed > in.Size())
		return false;
	std::vector<uint8_t> stored(e.size_compressed ? e.size_compressed : 1);
	if (e.size_compressed && !in.ReadAt(e.ptr, stored.data(), e.size_compressed))
		return false;
	const uint8_t* real = stored.data();
	std::vector<uint8_t> decoded;
	if (e.size_real != e.size_compressed) {
		decoded.resize(e.size_real ? e.size_real : 1);
		lzo_uint n = e.size_real;
		if (lzo1x_decompress_safe(stored.data(), e.size_compressed, decoded.data(), &n, nullptr) != LZO_E_OK
			|| n != e.size_real)
			return false;
		real = decoded.data();
		++s.decoded;
	}
	if (Crc32(0, real, e.size_real) != e.crc)
		++s.crc_mismatch;
	out = Sha256(real, e.size_real);
	return true;
}

void Hex(std::string& to, const uint8_t* p, size_t n)
{
	static const char kDigits[] = "0123456789abcdef";
	for (size_t i = 0; i < n; ++i) {
		to += kDigits[p[i] >> 4];
		to += kDigits[p[i] & 15];
	}
}

// The hash and the size of an entry; 'open' holds the archives that were opened, by their index.
bool HashOf(SState& s, std::vector<CFile*>& open, int archive, uint32_t entry, SSha256& h, uint64_t& size)
{
	const SArchive& a = s.archives[size_t(archive)];
	CFile*& f = open[size_t(archive)];
	if (!f) {
		f = new CFile;
		if (!f->Open(a.path)) {
			delete f;
			f = nullptr;
			Fail(s, "an archive cannot be opened", a.path);
			return false;
		}
	}
	size = a.entries[entry].size_real;
	return HashEntry(s, *f, a.entries[entry], h);
}

void Line(std::string& text, uint8_t cls, const SSha256& h, uint64_t size, const std::string& name)
{
	char head[48];
	snprintf(head, sizeof(head), "%u ", unsigned(cls));
	text += head;
	Hex(text, h.b, 32);
	snprintf(head, sizeof(head), " %llu ", (unsigned long long)size);
	text += head;
	text += name;
	text += '\n';
}

}	// namespace

// 0: the list was written; 1: an archive or a listed file cannot be read, or the list cannot be written. Messages go
// to 'log'. Nothing is written on 1.
int PolicyMake(const wchar_t* game, const wchar_t* gamedata, const wchar_t* out_path, bool keep_hidden, FILE* log)
{
	SState s;
	s.log = log;
	s.crc_mismatch = 0;
	s.decoded = 0;
	s.failed = false;
	std::wstring root = game, data = gamedata;
	while (!root.empty() && (root.back() == L'\\' || root.back() == L'/'))
		root.pop_back();
	while (!data.empty() && (data.back() == L'\\' || data.back() == L'/'))
		data.pop_back();
	const DWORD ra = GetFileAttributesW(root.c_str()), da = GetFileAttributesW(data.c_str());
	if (ra == INVALID_FILE_ATTRIBUTES || !(ra & FILE_ATTRIBUTE_DIRECTORY) || da == INVALID_FILE_ATTRIBUTES
		|| !(da & FILE_ATTRIBUTE_DIRECTORY)) {
		fprintf(log, "policy make: --game and --gamedata must name folders\n");
		return 1;
	}

	// Every archive the recorder lists, its table read once.
	for (const SFound& f : List(root))
		if (!f.folder && IsArchiveName(f.name))
			ReadArchive(s, root + L"\\" + f.name);
	FindArchives(s, data, 0);
	if (s.failed)
		return 1;
	// The registration. The game folder: archives only (flat), in the order of their names; its loose files are no
	// gamedata. gamedata.db0 -> $fs_root$\gamedata\ (the engine: the archive's path without its extension).
	for (const SFound& f : List(root))
		if (!f.folder && IsArchiveName(f.name))
			RegisterArchive(s, root + L"\\" + f.name, "$fs_root$\\" + Stem(Lower(Narrow(f.name))) + "\\");
	for (const SAlias& a : kAliases) {
		const std::wstring folder = a.folder[0] ? data + L"\\" + a.folder : data;
		std::string rel = Lower(Narrow(a.folder));
		if (!rel.empty())
			rel += '\\';
		Scan(s, folder, rel, a.recurse, 1);
	}
	for (const SFound& f : List(data))
		if (f.folder && !IsAliasFolder(f.name))
			ByPath(s, data + L"\\" + f.name, Lower(Narrow(f.name)) + "\\", 1);
	if (s.archives.empty()) {
		fprintf(log, "policy make: no archive (*.db*) in the game folder or the gamedata\n");
		return 1;
	}

	std::vector<SSha256> tables;
	for (const SArchive& a : s.archives)
		tables.push_back(a.table);
	std::sort(tables.begin(), tables.end(), [](const SSha256& a, const SSha256& b) { return memcmp(a.b, b.b, 32) < 0; });
	CSha256 id;
	for (const SSha256& t : tables)
		id.Update(t.b, 32);
	const SSha256 archives = id.Final();

	std::string text = "archives ";
	Hex(text, archives.b, 32);
	text += '\n';
	uint32_t listed = 0, loose = 0, kept = 0;
	std::vector<CFile*> open(s.archives.size(), nullptr);
	// The registered names and the loose files by path in one order of names; under one name the archive entry first.
	std::vector<std::pair<std::string, SWinner>> all(s.files.begin(), s.files.end());
	all.insert(all.end(), s.by_path.begin(), s.by_path.end());
	std::stable_sort(all.begin(), all.end(), [](const std::pair<std::string, SWinner>& a,
		const std::pair<std::string, SWinner>& b) { return a.first < b.first; });
	for (const auto& kv : all) {
		const std::string& name = kv.first;
		const SWinner& w = kv.second;
		const uint8_t cls = LedgerClass(name.c_str(), name.size(), "", 0, nullptr);
		const bool hashed = LedgerHashed(cls) && cls != FC_SAVE && cls != FC_CONSOLE;
		if (!hashed && !(w.archive < 0 && w.hides))
			continue;
		SSha256 h;
		uint64_t size = 0;
		bool ok;
		if (w.archive < 0) {
			ok = HashLoose(w.loose, h, size);
			++loose;
		} else {
			ok = HashOf(s, open, w.archive, w.entry, h, size);
		}
		// Not for a file by path (by_path): the entry of its name is registered and has its own line.
		SSha256 hidden = h;
		uint64_t hidden_size = 0;
		if (ok && keep_hidden && hashed && w.hides && s.files[name].archive < 0)
			ok = HashOf(s, open, w.hidden_archive, w.hidden_entry, hidden, hidden_size);
		bool bad_name = name.size() >= sizeof(SPolicyFile().name);
		for (char c : name)
			bad_name = bad_name || (unsigned char)c < 32;
		if (!ok || bad_name) {
			fprintf(log, "policy make: %s: %s\n", ok ? "a name the list cannot hold" : "cannot be read", name.c_str());
			s.failed = true;
			continue;
		}
		if (memcmp(hidden.b, h.b, 32) != 0) {
			Line(text, cls, hidden, hidden_size, name);
			++listed;
			++kept;
		}
		Line(text, cls, h, size, name);
		++listed;
	}
	for (CFile* f : open)
		delete f;
	if (s.failed)
		return 1;

	FILE* f = nullptr;
	if (_wfopen_s(&f, out_path, L"wb") != 0 || !f) {
		fprintf(log, "policy make: cannot write %s\n", Narrow(out_path).c_str());
		return 1;
	}
	const bool written = fwrite(text.data(), 1, text.size(), f) == text.size();
	if (fclose(f) != 0 || !written) {
		DeleteFileW(out_path);
		fprintf(log, "policy make: cannot write %s\n", Narrow(out_path).c_str());
		return 1;
	}
	fprintf(log, "policy make: %u archives, %u files listed (%u loose, %u decompressed)", unsigned(s.archives.size()),
		listed, loose, s.decoded);
	if (kept)
		fprintf(log, ", %u hidden archive entries kept", kept);
	if (s.crc_mismatch)
		fprintf(log, ", %u archive entries whose CRC differs from their table (listed as the game gets them)",
			s.crc_mismatch);
	fputc('\n', log);
	return 0;
}

}	// namespace srmd
