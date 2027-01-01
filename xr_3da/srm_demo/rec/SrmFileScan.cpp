// See SrmFileScan.h.

#include "SrmFileScan.h"
#include "SrmSystem.h"
#include "../format/SrmHeapSort.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#include <atomic>
#include <new>
#include <string.h>

namespace srmd {

namespace {

const uint32_t kPieceExtents = 2048;		// of one EXTENTS item; fewer when that takes longer than kPieceMs
const uint32_t kPieceMs = 4000;
const uint32_t kEndLookMs = 50;			// for the look at the disk at the end of a take: a part of the time that a flush has (SrmEncSealed.cpp)
const uint64_t kMinuteUs = 60000000;
const uint64_t kExtra = 16 << 20;			// what the extents of an archive may cost beside twice its size, as long as the 64 MiB
const uint64_t kExtras = 64 << 20;			// for all archives of the process last
const uint32_t kMostIncludes = 1 << 20;		// names
const uint32_t kRoundStep = 256;			// files of an archive that come before those of another one with the same rank (Order)
const uint32_t kRoundMs = 5000, kRoundStepMs = 250, kRoundFiles = 16;	// the looks at the loose files behind the end
const uint32_t kQuickLooks = 64;			// at the normal priority, when the process begins
const uint32_t kQuickMs = 2000;				// at the normal priority, behind the tables: the includes and the first loose files
const uint32_t kLooks = 128, kLooksMs = 1000;	// of one part of the first MOUNT
const DWORD kLoadLookMs = 20;				// between two looks whether a level still loads
const uint32_t kLooksStep = 16;				// looks that are one slice of work
const size_t kLoosePart = 48 << 10;			// of a MOUNT with loose files: a part that is begun keeps the archives of a later one waiting

char Small(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }

bool Begins(const char* s, const char* with)
{
	for (; *with; ++s, ++with)
		if (Small(*s) != Small(*with))
			return false;
	return true;
}

bool Same(const char* a, const char* b) { return strlen(a) == strlen(b) && Begins(a, b); }

bool EndsWith(const char* s, size_t n, const char* with)
{
	const size_t k = strlen(with);
	if (n < k)
		return false;
	for (size_t i = 0; i < k; ++i)
		if (Small(s[n - k + i]) != with[i])
			return false;
	return true;
}

bool Absolute(const char* s) { return (s[0] && s[1] == ':') || (s[0] == '\\' && s[1] == '\\'); }

// False: it does not fit.
bool Copy(char* to, size_t cap, const char* a, const char* b = "")
{
	const size_t n = strlen(a), k = strlen(b);
	to[0] = 0;
	if (n + k >= cap)
		return false;
	memcpy(to, a, n);
	memcpy(to + n, b, k + 1);
	return true;
}

template <class T> bool Grow(CScanHeap& heap, T*& p, uint32_t n, uint32_t& cap)
{
	if (n < cap)
		return true;
	const uint32_t more = cap ? cap * 2 : 64;
	T* const q = more <= (64u << 20) / sizeof(T) ? (T*)heap.More(p, more * sizeof(T)) : nullptr;
	if (!q)
		return false;
	p = q;
	cap = more;
	return true;
}

uint64_t Time(const FILETIME& f) { return (uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime; }

uint64_t Now()
{
	FILETIME f;
	GetSystemTimeAsFileTime(&f);
	return Time(f);
}

// As the engine reads: a locked range is no obstacle.
bool ReadMapped(HANDLE h, uint64_t offset, void* p, uint32_t n)
{
	const HANDLE map = CreateFileMappingW(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
	if (!map)
		return false;
	const uint32_t in_front = (uint32_t)offset & 0xFFFF;		// a view begins at a multiple of 64 KiB
	const uint64_t from = offset - in_front;
	const uint8_t* const view = (const uint8_t*)MapViewOfFile(map, FILE_MAP_READ, (DWORD)(from >> 32), (DWORD)from, in_front + (size_t)n);
	const bool good = view && CopyView(p, view + in_front, n);
	if (view)
		UnmapViewOfFile(view);
	CloseHandle(map);
	return good;
}

// Reads at a place of a file, without the pointer of the handle. False: fewer bytes than asked for. 'locked' is set, never cleared,
// when another program has locked a part of them.
bool ReadAt(HANDLE h, uint64_t offset, void* p, uint32_t n, bool& locked)
{
	uint8_t* to = (uint8_t*)p;
	while (n) {
		OVERLAPPED at;
		memset(&at, 0, sizeof(at));
		at.Offset = (DWORD)offset;
		at.OffsetHigh = (DWORD)(offset >> 32);
		DWORD got = 0;
		if (!ReadFile(h, to, n, &got, &at)) {
			if (GetLastError() != ERROR_LOCK_VIOLATION)
				return false;
			locked = true;
			return ReadMapped(h, offset, to, n);
		}
		if (!got)
			return false;
		to += got;
		offset += got;
		n -= got;
	}
	return true;
}

// Of an archive. The writer thread may end a call that was no longer the one it meant.
bool ReadArchive(HANDLE h, uint64_t offset, void* p, uint32_t n, bool& locked, const std::atomic<bool>& ending)
{
	while (!ReadAt(h, offset, p, n, locked))
		if (ending || GetLastError() != ERROR_OPERATION_ABORTED)
			return false;
	return true;
}

struct SHandleSource : IArchiveSource
{
	HANDLE h;
	uint64_t size;
	bool locked;
	const std::atomic<bool>* ending;		// the reads end with the process
	std::atomic<uint32_t>* steps;
	uint64_t Size() override { return size; }
	bool ReadAt(uint64_t offset, void* p, uint32_t n) override
	{
		++*steps;
		return !*ending && offset <= size && n <= size - offset && ReadArchive(h, offset, p, n, locked, *ending);
	}
};

// The last entry about a file or folder in the change journal of its volume.
bool Usn(HANDLE h, uint64_t& usn)
{
	__declspec(align(8)) uint8_t record[1024];
	DWORD n = 0;
	usn = 0;
	if (!DeviceIoControl(h, FSCTL_READ_FILE_USN_DATA, nullptr, 0, record, sizeof(record), &n, nullptr) || n < 48)
		return false;
	uint16_t major;
	memcpy(&major, record + 4, 2);
	if (major != 2 && major != 3)
		return false;
	memcpy(&usn, record + (major == 2 ? 24 : 40), 8);
	return true;
}

// Whether another program can write into a file, through a handle or a view: an open that allows no writer is refused then. The new
// handle is closed at once (about 0.06 ms), so nobody is kept from writing for longer than that. In the background mode a busy PC could
// stop the thread in between, so it is left for the moment.
void Writer(HANDLE h, SDiskFacts& out, uint32_t* patience)
{
	const bool background = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END) != FALSE;		// it fails outside of the mode
	bool held;
	DWORD error;
	const HANDLE alone = OpenAgain(h, FILE_SHARE_READ | FILE_SHARE_DELETE, held, error, patience);
	const bool good = alone != INVALID_HANDLE_VALUE;
	out.writer = !good && error == ERROR_SHARING_VIOLATION;
	out.writer_known = (good && !held) || out.writer;
	if (good)
		CloseHandle(alone);
	if (background)
		SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
}

// Which file it is.
struct SFileId { bool known; uint32_t volume; uint64_t index; };
bool Equal(const SFileId& a, const SFileId& b) { return a.volume == b.volume && a.index == b.index; }

SFileId IdOf(HANDLE h)
{
	SFileId id = { false, 0, 0 };
	BY_HANDLE_FILE_INFORMATION a;
	if (h != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, &a)) {
		id.known = true;
		id.volume = a.dwVolumeSerialNumber;
		id.index = (uint64_t)a.nFileIndexHigh << 32 | a.nFileIndexLow;
	}
	return id;
}

SFileId IdOf(const wchar_t* path)
{
	const HANDLE h = OpenLook(path);
	const SFileId id = IdOf(h);
	if (h != INVALID_HANDLE_VALUE)
		CloseHandle(h);
	return id;
}

// What every handle tells. USNs only of one volume.
bool Facts(HANDLE h, const SBeginning& began, SDiskFacts& out, SFileId& id)
{
	BY_HANDLE_FILE_INFORMATION a;
	FILE_BASIC_INFO b;
	out = SDiskFacts();
	id = SFileId();
	if (!GetFileInformationByHandle(h, &a) || !GetFileInformationByHandleEx(h, FileBasicInfo, &b, sizeof(b)))
		return false;
	out.known = true;
	out.size = (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow;
	out.written = (uint64_t)b.LastWriteTime.QuadPart;
	out.changed = (uint64_t)b.ChangeTime.QuadPart;
	id.known = true;
	id.volume = a.dwVolumeSerialNumber;
	id.index = (uint64_t)a.nFileIndexHigh << 32 | a.nFileIndexLow;
	out.usn_known = began.known && id.volume == began.volume && Usn(h, out.usn);
	return true;
}

bool Equal(const SDiskFacts& a, const SDiskFacts& b)
{
	return a.known == b.known && a.size == b.size && a.written == b.written && a.changed == b.changed && a.usn_known == b.usn_known &&
		a.usn == b.usn && a.folders_known == b.folders_known && a.folders == b.folders && a.elsewhere_known == b.elsewhere_known &&
		a.elsewhere == b.elsewhere && a.first_known == b.first_known && a.first == b.first &&
		a.writer_known == b.writer_known && a.writer == b.writer;
}

// The path of an open file with all links followed, without a separator at its end. 0: unknown or too long.
size_t FinalPath(HANDLE h, wchar_t* out, size_t cap)
{
	size_t n = h == INVALID_HANDLE_VALUE ? 0 : GetFinalPathNameByHandleW(h, out, (DWORD)cap, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
	if (n >= cap)
		n = 0;
	while (n && out[n - 1] == L'\\')
		--n;
	out[n] = 0;
	return n;
}

size_t FinalPath(const wchar_t* path, wchar_t* out, size_t cap)
{
	const HANDLE h = OpenLook(path);
	const size_t n = FinalPath(h, out, cap);
	if (h != INVALID_HANDLE_VALUE)
		CloseHandle(h);
	return n;
}

// The highest USN of the folders of the file before: the names come in order.
struct SFolders { char folder[1100]; bool known; uint64_t usn; };

SSha256 HashOf(CSha256Fast& fast, const void* p, size_t n)
{
	fast.Reset();
	fast.Update(p, n);
	const SSha256 h = fast.Final();
	return fast.Ok() ? h : Sha256(p, n);
}

// A set of names by their keys: filled, sorted, asked. Each key has a number.
struct SKeys
{
	CScanHeap& heap;
	struct SKey { uint64_t key; uint32_t at; };
	SKey* p;
	uint32_t n, cap;

	explicit SKeys(CScanHeap& h) : heap(h), p(nullptr), n(0), cap(0) {}
	~SKeys() { heap.Give(p); }
	SKeys(const SKeys&) = delete;
	SKeys& operator=(const SKeys&) = delete;
	void Add(uint64_t key, uint32_t at = 0)
	{
		const SKey k = { key, at };
		if (Grow(heap, p, n, cap))
			p[n++] = k;
	}
	void Sort() { HeapSort(p, n, [](const SKey& a, const SKey& b) { return a.key != b.key ? a.key < b.key : a.at < b.at; }); }
	// The first one with this key, or null.
	const SKey* Find(uint64_t key) const
	{
		uint32_t low = 0, high = n;
		while (low < high) {
			const uint32_t mid = low + (high - low) / 2;
			if (p[mid].key < key)
				low = mid + 1;
			else
				high = mid;
		}
		return low < n && p[low].key == key ? p + low : nullptr;
	}
	bool Has(uint64_t key) const { return Find(key) != nullptr; }
	// Each number that the key has, once, in rising order. 'at' is the first one to look for. Null: no more.
	const SKey* From(uint64_t key, uint32_t at) const
	{
		uint32_t low = 0, high = n;
		while (low < high) {
			const uint32_t mid = low + (high - low) / 2;
			if (p[mid].key < key || (p[mid].key == key && p[mid].at < at))
				low = mid + 1;
			else
				high = mid;
		}
		return low < n && p[low].key == key ? p + low : nullptr;
	}
};

uint64_t KeyOf(const char* s) { return ArchiveNameKey(s, strlen(s)); }

// The engine's name of an entry. 'base' is the path of the archive without its extension. False: longer than any path that can be opened.
bool EntryName(const char* base, uint32_t base_n, const SArchiveEntry& e, char (&out)[2200])
{
	if (base_n > 1000 || e.name_n > 1100)
		return false;
	memcpy(out, base, base_n);
	out[base_n] = '\\';
	memcpy(out + base_n + 1, e.name, e.name_n);
	out[base_n + 1 + e.name_n] = 0;
	return true;
}

// Where the marks of this process begin: another number in every process.
uint64_t MarkBegin()
{
	static const uint64_t v = [] {
		uint64_t n = 0;
		if (!RandomBytes(&n, sizeof(n))) {
			LARGE_INTEGER t;
			QueryPerformanceCounter(&t);
			n = (uint64_t)t.QuadPart ^ Now();
		}
		return n;
	}();
	return v;
}

// One item, ready for the stream. Never changed and never freed once it is in the list.
struct SResult
{
	std::atomic<SResult*> next;
	uint16_t type;
	ESealedClass cls;
	uint32_t n;
	uint8_t* Bytes() { return (uint8_t*)(this + 1); }
};

// A list of them. The scan's thread adds behind 'last', everybody reads from 'first'.
struct SResults
{
	SResult first;
	std::atomic<SResult*> last;
	SResult* given;			// of the writer thread: the last one that the take has
	SResults() : last(&first), given(&first)
	{
		first.next = nullptr;
		first.type = 0;
		first.cls = SC_BY_TYPE;
		first.n = 0;
	}
};

// The loose files that have no lines. Never changed.
struct SRest { uint32_t n; SSha256 hash; };

enum EProbe { PROBE_FREE, PROBE_ASKED, PROBE_READY };

// A list that one thread adds to while another one reads it: nothing in it moves, and an item is seen when it is complete.
template <class T> class CGrowing
{
public:
	CGrowing() : m_block(), m_n(0) {}
	uint32_t Count() const { return m_n.load(std::memory_order_acquire); }
	T& operator[](uint32_t i) const
	{
		uint32_t block = 0;
		for (i += 64; i >> (block + 7); ++block) {}
		return m_block[block][i - (64u << block)];
	}
	// Room for the next one, all zero, which Added makes visible. Null: no memory.
	T* Next(CScanHeap& heap)
	{
		uint32_t block = 0;
		const uint32_t i = m_n + 64;
		while (i >> (block + 7)) ++block;
		if (block >= kBlocks || (!m_block[block] && !(m_block[block] = (T*)heap.Zeroed((64u << block) * sizeof(T)))))
			return nullptr;
		return &(*this)[m_n];
	}
	void Added() { m_n.fetch_add(1, std::memory_order_release); }
private:
	enum { kBlocks = 18 };
	T* m_block[kBlocks];			// of 64, 128, 256 ... items
	std::atomic<uint32_t> m_n;
};

}	// namespace

CScanHeap::CScanHeap() : m_heap(HeapCreate(0, 0, 0)) {}
CScanHeap::~CScanHeap() { if (m_heap) HeapDestroy(m_heap); }
void* CScanHeap::Get(size_t n) { return m_heap ? HeapAlloc(m_heap, 0, n) : nullptr; }
void* CScanHeap::Zeroed(size_t n) { return m_heap ? HeapAlloc(m_heap, HEAP_ZERO_MEMORY, n) : nullptr; }
void* CScanHeap::More(void* p, size_t n) { return p ? HeapReAlloc(m_heap, 0, p, n) : Get(n); }
void CScanHeap::Give(void* p) { if (p) HeapFree(m_heap, 0, p); }

// ---------------------------------------------------------------------------------------------
// The input
// ---------------------------------------------------------------------------------------------

CScanInput::CScanInput() : m_archive(nullptr), m_alias(nullptr), m_loose(nullptr), m_archives(0), m_aliases(0), m_loose_files(0), m_other(0),
	m_missing(0), m_mark(MarkBegin()), m_names(), m_began(), m_config(0), m_config_n(0), m_config_known(false), m_ok(true), m_content(), m_text(nullptr), m_text_n(0),
	m_text_mark(0), m_text_cap(0), m_archive_cap(0),
	m_alias_cap(0), m_loose_cap(0)
{
	m_game[0] = m_working[0] = m_config_folder[0] = m_app_data_root[0] = 0;
}

CScanInput::~CScanInput()
{
	// The heap goes with everything in it.
}

void CScanInput::Folders(const char* game, const char* working)
{
	// With one backslash at the end.
	char* const to[2] = { m_game, m_working };
	const char* const from[2] = { game, working };
	for (int i = 0; i < 2; ++i) {
		const size_t n = strlen(from[i]);
		Copy(to[i], sizeof(m_game), from[i], n && from[i][n - 1] != '\\' ? "\\" : "");
	}
}

void CScanInput::Config(const void* bytes, size_t n)
{
	m_config_known = n < 1 << 20;
	if (m_config_known)
		m_config = Keep(bytes, m_config_n = (uint32_t)n, m_config_known);
}

// The place of the bytes; 0 is an empty text.
uint32_t CScanInput::Keep(const void* p, uint32_t n, bool& ok)
{
	const uint32_t first = m_text_n ? 0 : 1;
	if (m_text_cap - m_text_n < n + first) {
		uint32_t cap = m_text_cap ? m_text_cap : 65536;
		while (cap - m_text_n < n + first && cap < 64u << 20)
			cap *= 2;
		char* const more = cap - m_text_n >= n + first ? (char*)m_heap.More(m_text, cap) : nullptr;
		if (!more) {
			ok = false;
			return 0;
		}
		m_text = more;
		m_text_cap = cap;
	}
	if (first)
		m_text[m_text_n++] = 0;
	const uint32_t at = m_text_n;
	memcpy(m_text + at, p, n);
	m_text_n += n;
	return at;
}

uint32_t CScanInput::Keep(const char* s, bool& ok) { return Keep(s, (uint32_t)strlen(s) + 1, ok); }

void CScanInput::Again()
{
	m_archives = m_loose_files = m_other = m_missing = 0;
	m_mark = MarkBegin();
	m_text_n = m_text_mark;
	m_ok = true;
}

void CScanInput::Alias(const char* name, uint32_t flags, const char* path, const char* root)
{
	bool content = false;
	for (const char* const* c = kLedgerContentAliases; *c && !content; ++c)
		content = Same(name, *c);
	if (content)
		LedgerContentAdd(m_content, path);
	if (Same(name, kLedgerLevelAlias))
		LedgerContentAdd(m_content, root);
	if (Same(name, "$game_config$"))
		Copy(m_config_folder, sizeof(m_config_folder), path);
	if (Same(name, "$app_data_root$"))
		Copy(m_app_data_root, sizeof(m_app_data_root), path);
	if (!Grow(m_heap, m_alias, m_aliases, m_alias_cap)) {
		m_ok = false;
		return;
	}
	const SAlias a = { Keep(name, m_ok), Keep(path, m_ok), flags, content };
	m_alias[m_aliases++] = a;
	m_text_mark = m_text_n;
}

void CScanInput::Archive(const char* path, void* file, uint64_t size, bool writer_at_mount)
{
	if (!Grow(m_heap, m_archive, m_archives, m_archive_cap)) {
		m_ok = false;
		return;
	}
	// The engine puts the entries below the path without its last extension (LocatorAPI.cpp, ProcessArchive).
	const char* const dot = strrchr(path, '.');
	const SArchive a = { Keep(path, m_ok), uint32_t(dot ? dot - path : strlen(path)), file, size, Now(), writer_at_mount };
	m_archive[m_archives++] = a;
}

void CScanInput::Loose(const char* name, uint32_t size, uint32_t mtime, bool used)
{
	const size_t n = strlen(name);
	if (!n || name[n - 1] == '\\')
		return;			// a folder
	bool content = false;
	for (size_t i = 0; i < m_content.count && !content; ++i)
		content = Begins(name, m_content.path[i]);
	if (!content) {
		++m_other;
		return;
	}
	m_mark = (m_mark ^ KeyOf(name)) * 1099511628211ull;
	m_mark = (m_mark ^ size) * 1099511628211ull;
	m_mark = (m_mark ^ mtime) * 1099511628211ull;
	m_mark = (m_mark ^ (used ? 1 : 0)) * 1099511628211ull;
	bool ok = Grow(m_heap, m_loose, m_loose_files, m_loose_cap);
	const uint32_t kept = ok ? Keep(name, ok) : 0;
	if (!ok) {
		++m_missing;
		return;
	}
	const SLoose f = { kept, size, mtime, LedgerClass(name, n, m_app_data_root, strlen(m_app_data_root), &m_content), used };
	m_loose[m_loose_files++] = f;
}

size_t CScanInput::Shown(const char* path, char out[kSealedMaxName], bool file_name, bool plain) const
{
	char full[1100], text[1100];
	bool good = Copy(full, sizeof(full), Absolute(path) ? "" : m_working, path) && !strstr(full, "\\..\\");
	if (good && m_game[0] && Begins(full, m_game))
		good = Copy(text, sizeof(text), full + strlen(m_game));
	else if (good) {
		// The longest content folder that holds it.
		size_t best = 0;
		for (uint32_t i = 0; i < m_aliases; ++i) {
			const char* const folder = Text(m_alias[i].path);
			const size_t n = strlen(folder);
			if (m_alias[i].content && n > best && Begins(path, folder) && !Same(path, folder)) {
				best = n;
				good = Copy(text, sizeof(text), Text(m_alias[i].name), "\\") && Copy(full, sizeof(full), text, path + n) &&
					Copy(text, sizeof(text), full);
			}
		}
		good = good && best;
	}
	const size_t n = good ? strlen(text) : 0;
	if (n && n <= (size_t)kSealedMaxName && (plain || LedgerSplitTable(text, n))) {
		memcpy(out, text, n);
		return n;
	}
	if (!good) {
		const char* const slash = strrchr(path, '\\');
		if (!file_name || !Copy(text, sizeof(text), "outside\\", slash ? slash + 1 : path))
			Copy(text, sizeof(text), "outside");
	}
	if (!text[0])
		Copy(text, sizeof(text), ".");		// the folder of the game itself
	return TreatPath(m_names, text, strlen(text), out, kSealedMaxName);
}

bool CScanInput::Wide(const char* path, wchar_t* out, size_t cap) const
{
	return MultiByteToWideChar(CP_ACP, 0, path, -1, out, (int)cap) > 0;
}

SBeginning TheBeginning()
{
	SBeginning v = SBeginning();
	const HANDLE h = OpenLook(L".");
	const SFileId id = IdOf(h);
	__declspec(align(8)) uint8_t data[128];
	DWORD n = 0;
	if (id.known && DeviceIoControl(h, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, data, sizeof(data), &n, nullptr) && n >= sizeof(USN_JOURNAL_DATA_V0)) {
		USN_JOURNAL_DATA_V0 j;
		memcpy(&j, data, sizeof(j));
		v.known = true;
		v.volume = id.volume;
		v.next = (uint64_t)j.NextUsn;
	}
	v.folder = h == INVALID_HANDLE_VALUE ? nullptr : h;
	return v;
}

// ---------------------------------------------------------------------------------------------
// The scan
// ---------------------------------------------------------------------------------------------

struct SArchiveLook { SDiskFacts disk; bool same_known, same; };

namespace {

// Around everything that asks the system for something of a loose file: the writer thread ends a call that lasts too long.
struct SCall
{
	std::atomic<ULONGLONG>& since;
	explicit SCall(std::atomic<ULONGLONG>& s) : since(s) { since = GetTickCount64(); }
	~SCall() { since = 0; }
	SCall(const SCall&) = delete;
	SCall& operator=(const SCall&) = delete;
};

// How early a loose file comes, by its class and whether an archive has its name or a configuration in one includes it.
enum ERank { RK_KNOWN_TEXT, RK_KNOWN_SHAPE, RK_KNOWN, RK_TEXT, RK_SHAPE, RK_REST, RK_COUNT };
ERank RankOf(uint8_t cls, bool known)
{
	if (cls == FC_CONFIG || cls == FC_XML || cls == FC_SCRIPT)
		return known ? RK_KNOWN_TEXT : RK_TEXT;
	if (cls >= FC_SPAWN && cls <= FC_SHADER)
		return known ? RK_KNOWN_SHAPE : RK_SHAPE;
	return known ? RK_KNOWN : RK_REST;
}
// How many files there may be when one of this rank is taken. The archives of the game have fewer names than there are places; with others
// beside them the places are shared out (Order).
uint32_t MostOf(uint32_t rank)
{
	return (uint32_t)kSealedMostLoose - (rank <= RK_KNOWN ? 0 : rank == RK_TEXT ? kSealedKeptKnown : kSealedKeptLoose);
}
bool MayBeEarly(uint32_t rank) { return rank <= RK_TEXT; }

}	// namespace

struct CFileScan::SState
{
	CScanHeap heap;					// first: the others give their memory back to it. Only the scan's thread takes from it
	CScanHeap writer_heap;			// only the writer thread
	const CScanInput* in;
	ScanUnpackFn unpack;
	bool (*level)();
	HANDLE thread, stop, work;
	std::atomic<bool> ending, go, open;		// open: a take runs
	std::atomic<const CScanInput*> more;	// the later input, until the scan's thread has taken it
	std::atomic<uint32_t> engine_archives;
	std::atomic<bool> engine_behind;

	// Counts for the SCAN items.
	std::atomic<uint8_t> state;
	std::atomic<uint32_t> archives_done, extents_done, extents, loose_done, loose_all, steps;
	std::atomic<uint32_t> slices;	// each at most a MiB, or some files; 'steps' also counts the smallest extents
	std::atomic<uint64_t> bytes_done, bytes;
	std::atomic<uint8_t> waits;
	std::atomic<bool> trickle, hold, was_held;	// the writer thread asks for it, the scan's thread ends it; the tests
	std::atomic<bool> outside;		// SCW_OUTSIDE
	std::atomic<uint32_t> trickles;
	std::atomic<ULONGLONG> load;	// since when a level loads; 0: none does
	std::atomic<ULONGLONG> loaded;	// how long all loads before it took, each load_ms at most
	std::atomic<bool> rested;		// for it, since the last SCAN
	std::atomic<ULONGLONG> call;	// since when the scan's thread is in a call about a loose file; 0: in none

	// The results: a list for each class of the encoder that they go to, and one for the tables. One that finds no room keeps only its own list
	// waiting. So a reader may rely on no order between them (SrmSealedFiles.h), but for LOOSE and its text (Give).
	enum { LI_SHORT, LI_LARGE, LI_TEXT, LI_NAMES, LI_LATE, LI_TABLES, LI_COUNT };
	SResults results[LI_COUNT];
	std::atomic<uint32_t> results_n;

	// The request for a block. Whoever finds the state that is his may touch the rest.
	std::atomic<int> probe;
	uint32_t probe_take;
	uint64_t probe_value;
	SSealedProbe probe_result;

	// Which extents of an archive are read: those that cost less than 'most', and 'equal' of those that cost as much.
	struct SPlan { bool all; uint64_t most; uint32_t equal; uint64_t bytes; };

	// The files. The writer thread reads what stands in the first line of MOUNT, once 'mounted' is set; the rest belongs to the
	// scan's thread.
	struct SArchive
	{
		const char* path;
		uint32_t base_n;
		HANDLE file, h;				// of the engine; of the scan
		uint64_t size, noticed;
		bool writer_at_mount, locked;
		SSha256 table;
		bool table_known;
		SArchiveLook look;

		uint8_t status;
		uint8_t* stored;			// the table chunk
		uint32_t stored_n;
		bool compressed, done;
		uint32_t extents;
		bool shared_out, late;		// late: its EXTENTS are SC_LATE
		bool holes;
		SPlan plan;
	};
	struct SLoose
	{
		const char* name;
		uint32_t size, mtime;
		uint8_t cls;
		bool used, plain, early;	// plain: the name is given as it is
		SDiskFacts disk;
		SFileId id;					// of the first look

		uint32_t size_now, mtime_now;	// as the engine has registered it last
		bool used_now;
		SDiskFacts now;
		uint8_t again, writers;
		bool unread, put_off;		// LOS_NOT_READABLE; large, to be hashed behind the looks

		SLoose Newest() const { SLoose f = *this; f.size = size_now; f.mtime = mtime_now; f.used = used_now; return f; }
		ESealedClass Class() const { return early ? SC_LARGE : SC_NAMES; }
	};
	struct SLook { bool known; SFileId id; SDiskFacts disk; };
	CGrowing<SArchive> archive;
	CGrowing<SLoose> loose;
	std::atomic<uint32_t> missing, other;
	std::atomic<const SRest*> rest;
	std::atomic<uint32_t> mounts;	// how many MOUNT there are; both threads make some
	std::atomic<bool> mounted;
	SSha256 config;
	wchar_t place[2][1100];			// the final paths of the working directory and of the game folder
	size_t place_n[2];

	// Of the scan's thread.
	SKeys entries, included, names;	// of the archives, and what a configuration in one includes, with its number; of the loose files, with theirs
	// The loose files of the first input: their numbers in the order of the looks, and what the looks before Go have found. Until all have lines.
	uint32_t *order, order_n, order_at;
	uint8_t* rank;					// ERank of every one, 0x80: it is in 'order'
	SLook* first;
	uint32_t* first_at;				// by their numbers in the input: place in 'first' from 1
	bool looks_open;				// some have no line yet
	SMountHead first_mount;				// of the first MOUNT, as far as it is written
	uint32_t early_n, hash_at, large_at;	// the next ones to be hashed, and of those that were put off
	uint64_t loose_bytes;
	bool archives_taken;			// of the later input
	uint32_t tables, early_digests;	// bytes of them in the class SC_LARGE
	bool table_behind;				// from now on they come last
	uint32_t patience;				// for oplocks, ms
	bool of_loose, aborted;			// what Bytes reads; a call was ended by the writer thread
	uint64_t idle, total;			// time of all processors when the steps of the trickle began to come in time
	SFolders folders;
	CSha256Fast hash;
	uint8_t* window;				// kFileScanSlice bytes of window_h from window_at on
	HANDLE window_h;
	uint64_t window_at;
	uint32_t window_n;
	uint64_t ahead;					// how many bytes may still be read that nobody has asked for
	uint64_t extras;				// what is left of kExtras
	bool locked;					// Bytes has met a locked range
	uint32_t texts, new_texts, writer_lines;
	int64_t frequency, due;			// of the limit: when the next slice may be read
	uint32_t still_ms, trickle_ms, call_ms, load_ms;
	bool background, trickling;		// the modes of the thread; trickling: one step, then a rest
	ULONGLONG quick;				// until then the background mode waits; 0: it does not
	uint32_t in_time;				// steps
	ULONGLONG stepped;
	uint32_t round_at;				// the next loose file to look at behind the end
	DWORD round_start;

	// Of the writer thread.
	uint32_t given_n, take, asked, end_at;
	uint32_t still_slices;			// what it saw when the scan moved last, when that was, and the processor time of the thread then
	ULONGLONG still_since;
	uint64_t still_time;
	ULONGLONG still_loaded;			// Loaded() then

	SState();
	static DWORD WINAPI Thread(void* p) { ((SState*)p)->Run(); return 0; }
	void Run();
	bool Slice(uint32_t n);
	bool Loads() const { const ULONGLONG since = load, now = GetTickCount64(); return since && (now < since || now - since < load_ms); }
	ULONGLONG LoadTime(ULONGLONG since, ULONGLONG now) const { return !since || now < since ? 0 : now - since < load_ms ? now - since : load_ms; }
	ULONGLONG Loaded(ULONGLONG now) const { return loaded + LoadTime(load, now); }	// the time of all loads up to now
	void Rest();
	void Background(bool on);
	void Trickle(bool on);
	void QuickEnds() { if (quick) { quick = 0; Background(true); } }
	bool Spare();
	void Watch();
	bool GiveFrom(SResults& list, const SResult* until, bool again, IScanOut& out, uint32_t& n);
	void Serve();
	SResult* Room(uint16_t type, size_t n, ESealedClass cls);
	void Add(SResult* r, size_t n);

	bool TakeArchive(const CScanInput& from, uint32_t i);
	bool TakeLoose(const CScanInput& from, uint32_t i, const SLook* look, bool early);
	bool Plain(const char* name) const { return InArchive(name); }		// its name is given as it is
	bool InArchive(const char* name) const { const uint64_t key = KeyOf(name); return entries.Has(key) || included.Has(key); }
	void Rest(CLooseRest& hash, uint32_t& n, const CScanInput& from, uint32_t i) const;
	bool SetRest(CLooseRest& hash, uint32_t n);
	void KeepNames(uint32_t i);
	SLoose* Known(const char* name, uint32_t& i) const;
	bool Order(bool tables);
	bool Rounds(uint32_t known, uint32_t* round);
	void LookFirst(const CScanInput& from, uint32_t i, SLook& out);
	bool FirstLook();
	bool Choose();
	bool LookOn();
	bool LooseLeft();
	bool LooseTurn(bool begins);
	void Open(uint32_t i);
	void ShareOut(uint32_t from);
	bool Sooner(const SArchive& a, const SArchive& b) const { return a.holes != b.holes ? b.holes : a.size < b.size; }
	bool Readable(const SLoose& f);
	void MakePlan(const CExtentTable& rows, uint64_t size, SPlan& out);
	void Mount();
	bool TakeMore();
	bool Round();

	void LookAtArchive(const SArchive& a, SArchiveLook& out) const;
	void LookAtLoose(const SLoose& f, HANDLE h, SFolders& folders, SDiskFacts& out, uint32_t* patience) const;
	SMountHead Head(EMountKind kind) const;

	// A MOUNT in as many parts as it needs. Lines, then End. The loose files of each class have parts of their own.
	struct CMountItem
	{
		SState& s;
		CScanHeap& heap;
		SMountHead head;
		IScanOut* out;				// null: it becomes a result
		CMountLines lines, early, names;

		CMountItem(SState& state, CScanHeap& h, const SMountHead& v, IScanOut* to) : s(state), heap(h), head(v), out(to), lines(&h), early(&h), names(&h) {}
		void Line(uint32_t i, const SArchive& a, const SArchiveLook& look);
		void Line(const SLoose& f, const SDiskFacts& disk);
		void Aliases();
		void Full(CMountLines& of, size_t most);
		void Write(CMountLines& of, bool more);
		void End(bool more = false);		// more: another CMountItem goes on with 'head'
	};

	const uint8_t* Bytes(HANDLE h, uint64_t size, uint64_t offset, uint32_t n);
	bool Load(HANDLE h, uint64_t size, const SArchiveExtent& e, uint8_t*& out, uint8_t& status, SSha256* stored);
	bool HashRange(HANDLE h, uint64_t size, uint64_t offset, uint64_t n, SSha256& out);
	bool Includes();
	bool LooseFile(uint32_t i);
	bool Archive(uint32_t i);
	void MountAtEnd(IScanOut& out);
};

CFileScan::SState::SState() : in(nullptr), unpack(nullptr), level(nullptr), thread(nullptr), stop(nullptr), work(nullptr), ending(false), go(false),
	open(false), more(nullptr), engine_archives(0), engine_behind(false), state(SCAN_NOT_BEGUN), archives_done(0), extents_done(0), extents(0),
	loose_done(0), loose_all(0), steps(0), slices(0), bytes_done(0), bytes(0), waits(0), trickle(false), hold(false), was_held(false), outside(false), trickles(0), load(0), loaded(0), rested(false), call(0), results_n(0),
	probe(PROBE_FREE), probe_take(0), probe_value(0), probe_result(), missing(0),
	other(0), rest(nullptr), mounts(0), mounted(false), config(), place(), place_n(), entries(heap), included(heap), names(heap),
	order(nullptr), order_n(0), order_at(0), rank(nullptr), first(nullptr), first_at(nullptr), looks_open(false), first_mount(), early_n(0), hash_at(0),
	large_at(0), loose_bytes(0), archives_taken(false), tables(0), early_digests(0), table_behind(false), patience(kFileScanPatienceMs), of_loose(false), aborted(false), idle(0), total(0),
	folders(), window(nullptr), window_h(nullptr),
	window_at(0), window_n(0), ahead(0), extras(kExtras), locked(false), texts(0), new_texts(0), writer_lines(0), frequency(1), due(0),
	still_ms(kFileScanStillMs), trickle_ms(kFileScanTrickleMs), call_ms(kFileScanCallMs), load_ms(kFileScanLoadMs), background(false), trickling(false), quick(0), in_time(0), stepped(0),
	round_at(0), round_start(0), given_n(0), take(0), asked(0), end_at(0), still_slices(0), still_since(0), still_time(0), still_loaded(0)
{
}

// The scan's thread, whose other mode is the normal priority.
void CFileScan::SState::Background(bool on)
{
	if (on != background)
		SetThreadPriority(GetCurrentThread(), on ? THREAD_MODE_BACKGROUND_BEGIN : THREAD_MODE_BACKGROUND_END);
	background = on;
}

// Outside of the background mode it takes little: one step, then a rest.
void CFileScan::SState::Trickle(bool on)
{
	if (on ? trickling : !trickling && !trickle)
		return;
	trickling = on;
	quick = 0;
	in_time = 0;
	stepped = GetTickCount64();
	// The writer thread may have changed the priority inside the background mode, so that is begun anew.
	Background(false);
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
	if (on) {
		++trickles;
		Spare();
	}
	else {
		Background(true);
		trickle = false;
	}
}

// Whether the processors have had a tenth of their time to spare since the last call: at the normal priority the steps come in time on a
// full PC as well.
bool CFileScan::SState::Spare()
{
	FILETIME a, b, c;
	if (!GetSystemTimes(&a, &b, &c))
		return true;
	const uint64_t idle_now = Time(a), total_now = Time(b) + Time(c);		// the time of the kernel holds the idle time
	const bool spare = (idle_now - idle) * 10 >= total_now - total;
	idle = idle_now;
	total = total_now;
	return spare;
}

// In front of a step: while a level loads there is none, for load_ms at most.
void CFileScan::SState::Rest()
{
	const ULONGLONG begin = Loads() ? GetTickCount64() : 0;
	while (Loads() && !ending) {
		rested = true;
		WaitForSingleObject(stop, kLoadLookMs);
	}
	if (begin && quick)
		quick += GetTickCount64() - begin;
}

// Between two slices: a level that loads, a request, the limit, the end. False: the process ends.
bool CFileScan::SState::Slice(uint32_t n)
{
	Rest();
	if (probe == PROBE_ASKED)
		Serve();
	while (hold && !ending)
		WaitForSingleObject(stop, 20);
	if (ending)
		return false;
	++slices;
	Trickle(trickle);
	if (quick && GetTickCount64() >= quick)
		QuickEnds();
	if (trickling) {
		const ULONGLONG at = GetTickCount64(), next = stepped + trickle_ms;
		if (next > at)
			WaitForSingleObject(stop, (DWORD)(next - at));
		stepped = GetTickCount64();
		in_time = stepped < next + trickle_ms ? in_time + 1 : 0;
		if (in_time >= kFileScanInTime) {
			in_time = 0;
			if (Spare())
				Trickle(false);
		}
		due = 0;
		return !ending;
	}
	if (!level || !level()) {
		due = 0;
		return true;
	}
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (due < now.QuadPart)
		due = now.QuadPart;
	const int64_t wait = (due - now.QuadPart) * 1000 / frequency;
	due += (int64_t)n * frequency / kFileScanRate;
	if (wait > 0)
		WaitForSingleObject(stop, (DWORD)(wait < 1000 ? wait : 1000));
	return !ending;
}

// Reads the block that the writer thread asked for.
void CFileScan::SState::Serve()
{
	SSealedProbe r = SSealedProbe();
	r.number = probe_result.number;
	// Of the archives that the engine began with.
	uint64_t* const sizes = (uint64_t*)heap.Zeroed((in->m_archives + 1) * sizeof(uint64_t));
	uint8_t* const block = (uint8_t*)heap.Get(kProbeBlock);
	if (sizes && block) {
		for (uint32_t i = 0; i < in->m_archives; ++i)
			sizes[i] = i < archive.Count() ? archive[i].size : in->m_archive[i].size;
		uint32_t size;
		bool block_locked = false;
		if (ProbePlace(probe_value, sizes, in->m_archives, r.archive, r.offset, size) && r.archive < archive.Count() && archive[r.archive].h &&
			ReadArchive(archive[r.archive].h, r.offset, block, size, block_locked, ending)) {
			r.hash = Sha256(block, size);
			r.size = size;
		}
		r.flags = block_locked ? SRF_LOCKED : 0;
	}
	heap.Give(sizes);
	heap.Give(block);
	probe_result = r;
	probe = PROBE_READY;
}

SResult* CFileScan::SState::Room(uint16_t type, size_t n, ESealedClass cls)
{
	SResult* const r = n <= (size_t)kFileScanMostResult ? (SResult*)heap.Get(sizeof(SResult) + n) : nullptr;
	if (r) {
		new (&r->next) std::atomic<SResult*>(nullptr);
		r->type = type;
		r->cls = cls;
		r->n = 0;
	}
	return r;
}

// n: what Encode gave.
void CFileScan::SState::Add(SResult* r, size_t n)
{
	if (!r)
		return;
	if (!n) {
		heap.Give(r);
		return;
	}
	r->n = (uint32_t)n;
	++results_n;
	SResults& list = results[r->type == SI_TABLE ? LI_TABLES : r->cls == SC_SHORT ? LI_SHORT : r->cls == SC_LARGE ? LI_LARGE : r->cls == SC_NAMES ? LI_NAMES :
		r->cls == SC_LATE ? LI_LATE : LI_TEXT];
	list.last.load(std::memory_order_relaxed)->next.store(r, std::memory_order_release);
	list.last.store(r, std::memory_order_release);
}

void CFileScan::SState::LookAtArchive(const SArchive& a, SArchiveLook& out) const
{
	out = SArchiveLook();
	SFileId mine;
	if (!a.h || !Facts(a.h, in->m_began, out.disk, mine))
		return;
	wchar_t path[1100];
	const HANDLE there = in->Wide(a.path, path, 1100) ? OpenLook(path) : INVALID_HANDLE_VALUE;
	if (there == INVALID_HANDLE_VALUE) {
		// Nothing there any more is an answer; everything else is none.
		const DWORD e = GetLastError();
		out.same_known = e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
		return;
	}
	const SFileId id = IdOf(there);
	out.same_known = id.known;
	out.same = id.known && Equal(id, mine);
	CloseHandle(there);
}

// h: the file when it is open already.
// patience: as in OpenAgain; the writer thread has none.
void CFileScan::SState::LookAtLoose(const SLoose& f, HANDLE h, SFolders& cache, SDiskFacts& out, uint32_t* patience_ms) const
{
	out = SDiskFacts();
	wchar_t path[1100], final_path[1100];
	const HANDLE mine = h != INVALID_HANDLE_VALUE ? INVALID_HANDLE_VALUE : in->Wide(f.name, path, 1100) ? OpenLook(path) : INVALID_HANDLE_VALUE;
	if (h == INVALID_HANDLE_VALUE)
		h = mine;
	SFileId id;
	if (h == INVALID_HANDLE_VALUE || !Facts(h, in->m_began, out, id)) {
		if (mine != INVALID_HANDLE_VALUE)
			CloseHandle(mine);
		return;
	}
	out.first_known = f.id.known;
	out.first = f.id.known && Equal(id, f.id);
	Writer(h, out, patience_ms);

	// Below the working directory or the game folder: where it should be, and the folders on the way.
	const size_t game = strlen(in->m_game);
	const int base = !Absolute(f.name) ? 0 : game && Begins(f.name, in->m_game) ? 1 : -1;
	if (base >= 0 && !strstr(f.name, ".\\")) {
		const size_t skip = base ? game : 0, n = place_n[base];
		const size_t final_n = n ? FinalPath(h, final_path, 1100) : 0;
		if (final_n && in->Wide(f.name + skip, path, 1100)) {
			out.elsewhere_known = true;
			out.elsewhere = final_n < n + 1 || CompareStringOrdinal(final_path, (int)n, place[base], (int)n, TRUE) != CSTR_EQUAL ||
				final_path[n] != L'\\' || CompareStringOrdinal(final_path + n + 1, -1, path, -1, TRUE) != CSTR_EQUAL;
		}
		const char* const slash = strrchr(f.name, '\\');
		const size_t folder_n = slash ? size_t(slash - f.name) : 0;
		if (out.usn_known && folder_n > skip && folder_n < sizeof(cache.folder)) {
			if (strncmp(cache.folder, f.name, folder_n) || cache.folder[folder_n]) {
				memcpy(cache.folder, f.name, folder_n);
				cache.folder[folder_n] = 0;
				cache.known = true;
				cache.usn = 0;
				char folder[sizeof(cache.folder)];
				for (size_t i = skip + 1; i <= folder_n && cache.known; ++i) {
					if (i != folder_n && f.name[i] != '\\')
						continue;
					memcpy(folder, f.name, i);
					folder[i] = 0;
					const HANDLE at = in->Wide(folder, path, 1100) ? OpenLook(path) : INVALID_HANDLE_VALUE;
					uint64_t usn = 0;
					const SFileId of = IdOf(at);
					cache.known = of.known && of.volume == in->m_began.volume && Usn(at, usn);
					if (usn > cache.usn)
						cache.usn = usn;
					if (at != INVALID_HANDLE_VALUE)
						CloseHandle(at);
				}
			}
			out.folders_known = cache.known;
			out.folders = cache.known ? cache.usn : 0;
		}
	}
	if (mine != INVALID_HANDLE_VALUE)
		CloseHandle(mine);
}

// ---------------------------------------------------------------------------------------------
// MOUNT
// ---------------------------------------------------------------------------------------------

SMountHead CFileScan::SState::Head(EMountKind kind) const
{
	SMountHead h = SMountHead();
	h.kind = kind;
	h.now = Now();
	FILETIME created, exited, kernel, user;
	if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
		h.process_start = Time(created);
	h.config_known = in->m_config_known;
	h.config = config;
	h.archives = engine_archives;
	h.aliases = in->m_aliases;
	h.loose = loose_all;
	h.other = other;
	h.missing = missing;
	wchar_t path[1100];
	const SFileId here = in->m_began.folder ? IdOf((HANDLE)in->m_began.folder) : SFileId(), there = in->Wide(in->m_working, path, 1100) ? IdOf(path) : SFileId();
	h.folder_known = here.known;
	h.folder_same = here.known && there.known && Equal(here, there);
	h.usn_known = in->m_began.known;
	h.usn = in->m_began.next;
	h.behind = engine_behind || more.load() != nullptr;
	if (const SRest* const r = rest) {
		h.rest = r->n;
		h.rest_known = r->n != 0;
		h.rest_hash = r->hash;
	}
	return h;
}

void CFileScan::SState::CMountItem::Line(uint32_t i, const SArchive& a, const SArchiveLook& look)
{
	char name[kSealedMaxName];
	SMountArchive v = SMountArchive();
	v.index = i;
	v.name = name;
	v.name_n = (uint32_t)s.in->Shown(a.path, name, true);
	v.size = a.size;
	v.table_known = a.table_known;
	v.table = a.table;
	v.writer_at_mount = a.writer_at_mount;
	v.disk = look.disk;
	v.same_known = look.same_known;
	v.same = look.same;
	v.noticed = a.noticed;
	Full(lines, kSealedMountPart);
	AddLine(lines, v);
}

void CFileScan::SState::CMountItem::Line(const SLoose& f, const SDiskFacts& disk)
{
	char name[kSealedMaxName];
	SMountLoose v = SMountLoose();
	v.name = name;
	v.name_n = (uint32_t)s.in->Shown(f.name, name, false, f.plain);
	v.cls = f.cls;
	v.size = f.size;
	v.mtime = f.mtime;
	v.disk = disk;
	v.used = f.used;
	CMountLines& to = f.early ? early : names;
	Full(to, kLoosePart);
	AddLine(to, v);
}

void CFileScan::SState::CMountItem::Aliases()
{
	for (uint32_t i = 0; i < s.in->m_aliases; ++i) {
		char path[kSealedMaxName];
		const CScanInput::SAlias& a = s.in->m_alias[i];
		SMountAlias v = SMountAlias();
		v.name = s.in->Text(a.name);
		v.name_n = (uint32_t)strlen(v.name);
		if (v.name_n > (uint32_t)kSealedMaxName)
			v.name_n = kSealedMaxName;
		v.flags = a.flags;
		v.path = path;
		v.path_n = (uint32_t)s.in->Shown(s.in->Text(a.path), path);
		Full(lines, kSealedMountPart);
		AddLine(lines, v);
	}
}

// Before a line: when the part could not take it any more, it is written.
void CFileScan::SState::CMountItem::Full(CMountLines& of, size_t most)
{
	const size_t kLine = 1024;		// more than any line; the first one stands in front of the others
	if (of.Size() + 2 * kLine > most)
		Write(of, true);
}

void CFileScan::SState::CMountItem::End(bool more)
{
	const bool a = early.Size() != 0, b = names.Size() != 0;
	if (lines.Size() || !(a || b))
		Write(lines, more || a || b);
	if (a)
		Write(early, more || b);
	if (b)
		Write(names, more);
}

void CFileScan::SState::CMountItem::Write(CMountLines& of, bool more)
{
	head.more = more;
	if (!head.part)
		head.mount = s.mounts++;
	CMountLines front(&heap);
	AddLine(front, head);
	++head.part;
	const ESealedClass cls = &of == &names ? SC_NAMES : &of == &early ? SC_LARGE : SC_SHORT;
	const size_t n = front.Size() + of.Size();
	if (front.Ok() && of.Ok()) {
		SResult* const r = out ? nullptr : s.Room(SI_MOUNT, n, cls);
		uint8_t* const to = out ? (uint8_t*)heap.Get(n) : r ? r->Bytes() : nullptr;
		if (to) {
			memcpy(to, front.Text(), front.Size());
			if (of.Size())
				memcpy(to + front.Size(), of.Text(), of.Size());
			if (out) {
				out->Item(SI_MOUNT, to, n, cls);
				heap.Give(to);
			}
			else
				s.Add(r, n);
		}
	}
	of.Clear();
}

// ---------------------------------------------------------------------------------------------
// The files
// ---------------------------------------------------------------------------------------------

// A handle of its own on the file that the engine has open. No path is opened.
bool CFileScan::SState::TakeArchive(const CScanInput& from, uint32_t i)
{
	const CScanInput::SArchive& of = from.m_archive[i];
	SArchive* const a = archive.Next(heap);
	const size_t n = strlen(from.Text(of.path)) + 1;
	char* const path = a ? (char*)heap.Get(n) : nullptr;
	if (!path)
		return false;
	memcpy(path, from.Text(of.path), n);
	*a = SArchive();
	a->path = path;
	a->base_n = of.base_n;
	a->file = (HANDLE)of.file;
	a->size = of.size;
	a->writer_at_mount = of.writer_at_mount;
	a->noticed = of.noticed;
	// Somebody who writes would refuse a handle that does not share it.
	const HANDLE h = ReOpenFile(a->file, GENERIC_READ, FILE_SHARE_READ | (a->writer_at_mount ? FILE_SHARE_WRITE : 0), FILE_FLAG_SEQUENTIAL_SCAN);
	a->h = h == INVALID_HANDLE_VALUE ? nullptr : h;
	// The engine keeps 32 bits of the size. What it reads does not end there.
	LARGE_INTEGER whole;
	if (a->h && GetFileSizeEx(a->h, &whole))
		a->size = (uint64_t)whole.QuadPart;
	FILE_STANDARD_INFO on_disk;
	a->holes = a->h && a->size > (uint64_t)kFileScanSlice && GetFileInformationByHandleEx(a->h, FileStandardInfo, &on_disk, sizeof(on_disk)) &&
		(uint64_t)on_disk.AllocationSize.QuadPart < a->size / 2;
	LookAtArchive(*a, a->look);
	return true;		// Open and Added follow
}

// look: what a look before has found, or null. False: no memory.
bool CFileScan::SState::TakeLoose(const CScanInput& from, uint32_t i, const SLook* look, bool early)
{
	const CScanInput::SLoose& of = from.m_loose[i];
	SLoose* const f = loose.Next(heap);
	const size_t n = strlen(from.Text(of.name)) + 1;
	char* const name = f ? (char*)heap.Get(n) : nullptr;
	if (!name) {
		++missing;
		return false;
	}
	memcpy(name, from.Text(of.name), n);
	SLook now;
	if (!look || !look->known) {
		LookFirst(from, i, now);
		look = &now;
	}
	*f = SLoose();
	f->name = name;
	f->size = f->size_now = of.size;
	f->mtime = f->mtime_now = of.mtime;
	f->cls = of.cls;
	f->used = f->used_now = of.used;
	f->plain = Plain(name);
	f->early = early;
	f->id = look->id;
	f->disk = f->now = look->disk;
	early_n += early ? 1 : 0;
	loose.Added();
	return true;
}

// A loose file that gets no line of its own.
void CFileScan::SState::Rest(CLooseRest& of, uint32_t& n, const CScanInput& from, uint32_t i) const
{
	char name[kSealedMaxName];
	const char* const own = from.Text(from.m_loose[i].name);
	const size_t k = in->Shown(own, name, false, Plain(own));
	of.Add(name, k, from.m_loose[i].size, from.m_loose[i].mtime);
	++n;
}

// True: they are others than before.
bool CFileScan::SState::SetRest(CLooseRest& of, uint32_t n)
{
	const SRest* const old = rest;
	const SSha256 now = of.Final();
	if (old ? old->n == n && !memcmp(old->hash.b, now.b, sizeof(now.b)) : !n)
		return false;
	SRest* const r = (SRest*)heap.Get(sizeof(SRest));		// the old one stays: the writer thread may read it
	if (!r)
		return false;
	r->n = n;
	r->hash = now;
	rest = r;
	return true;
}

// The names of the loose files from number i on.
void CFileScan::SState::KeepNames(uint32_t i)
{
	for (; i < loose.Count(); ++i)
		names.Add(KeyOf(loose[i].name), i);
	names.Sort();
}

// The loose file with this name, or null.
CFileScan::SState::SLoose* CFileScan::SState::Known(const char* name, uint32_t& i) const
{
	const uint64_t key = KeyOf(name);
	for (const SKeys::SKey* k = names.Find(key); k && k < names.p + names.n && k->key == key; ++k)
		if (Same(loose[k->at].name, name))
			return &loose[i = k->at];
	return nullptr;
}

// The known files are taken in rounds: one of each archive in each. 'order' has them by rank; round: by their numbers in the input. A file that
// several archives know counts for all of them and has the best of its rounds, so no archive can push out what others know. False: no memory.
bool CFileScan::SState::Rounds(uint32_t known, uint32_t* round)
{
	const uint32_t archives = archive.Count();
	uint32_t* const counts = (uint32_t*)heap.Zeroed(2 * (size_t)archives * sizeof(uint32_t));		// entries, then includes
	if (!counts)
		return false;
	for (uint32_t k = 0; k < known; ++k) {
		const uint32_t i = order[k];
		const uint64_t key = KeyOf(in->Text(in->m_loose[i].name));
		round[i] = 0xFFFFFFFFu;
		for (int include = 0; include < 2; ++include) {
			const SKeys& keys = include ? included : entries;
			for (const SKeys::SKey* s = keys.From(key, 0); s; s = keys.From(key, s->at + 1)) {
				const uint32_t mine = counts[include * archives + s->at]++;
				round[i] = mine < round[i] ? mine : round[i];
			}
		}
	}
	heap.Give(counts);
	return true;
}

// Which loose files of the first input get lines, and in which order: by their rank, the known ones of a rank by their round in steps of
// kRoundStep, then as in the engine's table. tables: the names of the archives and the includes are known. False: no memory.
bool CFileScan::SState::Order(bool tables_known)
{
	const uint32_t n = in->m_loose_files;
	if (!order)
		order = (uint32_t*)heap.Get(n * sizeof(uint32_t));
	if (!rank)
		rank = (uint8_t*)heap.Get(n);
	order_n = order_at = 0;
	if (!order || !rank)
		return false;
	uint32_t at[RK_COUNT + 1] = {};
	for (uint32_t i = 0; i < n; ++i) {
		const CScanInput::SLoose& f = in->m_loose[i];
		rank[i] = (uint8_t)RankOf(f.cls, tables_known && InArchive(in->Text(f.name)));
		++at[rank[i] + 1];
	}
	for (uint32_t r = 0; r < RK_COUNT; ++r)
		at[r + 1] += at[r];
	for (uint32_t i = 0; i < n; ++i)
		order[at[rank[i]]++] = i;
	uint32_t known = 0;
	while (known < n && rank[order[known]] <= RK_KNOWN)
		++known;
	uint32_t last = 0xFFFFFFFFu, places = 0;		// the round that not all of have a place, and how many have
	uint32_t* const round = known ? (uint32_t*)heap.Get(n * sizeof(uint32_t)) : nullptr;
	if (known) {
		uint32_t* const counts = round && Rounds(known, round) ? (uint32_t*)heap.Zeroed(known * sizeof(uint32_t)) : nullptr;
		if (!counts) {
			heap.Give(round);
			return false;
		}
		for (uint32_t k = 0; k < known; ++k)
			++counts[round[order[k]]];
		uint32_t sum = 0;
		for (uint32_t r = 0; r < known && last == 0xFFFFFFFFu; ++r) {
			if (counts[r] > MostOf(RK_KNOWN) - sum) {
				last = r;
				places = MostOf(RK_KNOWN) - sum;
			}
			sum += counts[r];
		}
		heap.Give(counts);
		const uint8_t* const ranks = rank;
		HeapSort(order, known, [ranks, round](uint32_t a, uint32_t b) {
			const uint32_t ra = round[a] / kRoundStep, rb = round[b] / kRoundStep;
			return ranks[a] != ranks[b] ? ranks[a] < ranks[b] : ra != rb ? ra < rb : a < b;
		});
	}
	for (uint32_t k = 0; k < n; ++k) {
		const uint32_t i = order[k];
		if (k < known ? round[i] < last || (round[i] == last && places && places--) : order_n < MostOf(rank[i])) {
			order[order_n++] = i;
			rank[i] |= 0x80;
		}
	}
	heap.Give(round);
	return true;
}

void CFileScan::SState::LookFirst(const CScanInput& from, uint32_t i, SLook& out)
{
	SLoose f = SLoose();
	f.name = from.Text(from.m_loose[i].name);
	wchar_t path[1100];
	{
		const SCall in_call(call);
		f.id = in->Wide(f.name, path, 1100) ? IdOf(path) : SFileId();
		LookAtLoose(f, INVALID_HANDLE_VALUE, folders, out.disk, &patience);
	}
	out.id = f.id;
	out.known = true;
	++steps;
}

// The archives, then the loose files until Go. False: the process ends.
bool CFileScan::SState::FirstLook()
{
	wchar_t path[1100];
	place_n[0] = in->m_began.folder ? FinalPath((HANDLE)in->m_began.folder, place[0], 1100) : 0;
	place_n[1] = in->m_game[0] && in->Wide(in->m_game, path, 1100) ? FinalPath(path, place[1], 1100) : 0;
	missing = in->m_missing;
	other = in->m_other;
	for (uint32_t i = 0; i < in->m_archives; ++i) {
		Rest();
		if (ending || !TakeArchive(*in, i))
			return false;
		archive.Added();
	}
	if (go || !in->m_loose_files || !Order(false))
		return true;
	first = (SLook*)heap.Zeroed(order_n * sizeof(SLook));
	first_at = (uint32_t*)heap.Zeroed(in->m_loose_files * sizeof(uint32_t));
	for (uint32_t k = 0; first && first_at && k < order_n && !go && !ending; ++k) {
		Rest();
		if (k == kQuickLooks)
			Background(true);
		LookFirst(*in, order[k], first[k]);
		first_at[order[k]] = k + 1;
	}
	Background(false);
	return !ending;
}

// With the names of the archives: the final choice, and those that get no line. False: the process ends.
bool CFileScan::SState::Choose()
{
	if (!Order(true))
		missing += in->m_loose_files;
	loose_all = order_n;
	if (order_n) {
		CLooseRest others;
		uint32_t n = 0;
		for (uint32_t i = 0; i < in->m_loose_files; ++i)
			if (!(rank[i] & 0x80))
				Rest(others, n, *in, i);
		SetRest(others, n);
	}
	const SMountHead before = first_mount;
	first_mount = Head(MNT_START);
	first_mount.mount = before.mount;
	first_mount.part = before.part;
	folders.folder[0] = 0;
	return !ending;
}

// The next lines of the first MOUNT. False: the process ends.
bool CFileScan::SState::LookOn()
{
	CMountItem item(*this, heap, first_mount, nullptr);
	const DWORD begin = GetTickCount();
	for (uint32_t k = 0; order_at < order_n && k < kLooks && GetTickCount() - begin < kLooksMs; ++k) {
		if (!(k % kLooksStep) && !Slice(0))
			return false;
		const uint32_t i = order[order_at++];
		const bool early = early_n < (uint32_t)kSealedEarlyLoose && MayBeEarly(rank[i] & 0x7F);
		if (!TakeLoose(*in, i, first && first_at && first_at[i] ? first + (first_at[i] - 1) : nullptr, early)) {
			--loose_all;
			continue;
		}
		item.head.looked_at = in->m_archives + loose.Count();
		item.Line(loose[loose.Count() - 1], loose[loose.Count() - 1].disk);
	}
	looks_open = order_at < order_n;
	item.End(looks_open);
	first_mount = item.head;
	if (!looks_open) {
		heap.Give(order);
		heap.Give(rank);
		heap.Give(first);
		heap.Give(first_at);
		order = first_at = nullptr;
		rank = nullptr;
		first = nullptr;
		KeepNames(0);
	}
	return !ending;
}

// Whether there is anything to do for loose files.
bool CFileScan::SState::LooseLeft()
{
	while (large_at < hash_at && !loose[large_at].put_off)
		++large_at;
	return looks_open || hash_at < loose.Count() || large_at < hash_at;
}

// Looks and hashes for a while. begins: in front of the first archive, only what comes early. False: the process ends.
bool CFileScan::SState::LooseTurn(bool begins)
{
	const ULONGLONG since = GetTickCount64();
	const uint64_t bytes_before = loose_bytes;
	uint32_t n = 0;
	while (LooseLeft()) {
		if (GetTickCount64() - since >= (ULONGLONG)(begins ? kFileScanFirstTurnMs : kFileScanTurnMs) || loose_bytes - bytes_before >= (uint64_t)kFileScanTurn)
			break;
		uint32_t i = hash_at;
		if (i < loose.Count()) {
			SLoose& f = loose[i];
			if (begins && !f.early)
				break;
			++hash_at;
			if (f.disk.known && f.disk.size > (uint64_t)kFileScanSmall) {
				f.put_off = true;
				continue;
			}
		}
		else if (looks_open) {
			if (!LookOn())
				return false;
			continue;
		}
		else {
			i = large_at;
			loose[i].put_off = false;
		}
		// Files without bytes, or that cannot be read, take time as well.
		if (!(++n % kLooksStep) && !Slice(0))
			return false;
		if (!LooseFile(i))
			return false;
		++loose_done;
	}
	return !ending;
}

// Its table.
void CFileScan::SState::Open(uint32_t i)
{
	SArchive& a = archive[i];
	a.status = ARC_NO_HANDLE;
	if (!a.h)
		return;
	a.status = ARC_NO_TABLE;
	a.plan.bytes = 0;
	SHandleSource source;
	source.h = a.h;
	source.size = a.size;
	source.locked = false;
	source.ending = &ending;
	source.steps = &steps;
	STableChunk chunk;
	bool cut;
	uint8_t* stored = nullptr;
	if (ArchiveFindTable(source, chunk, &cut) && chunk.size && chunk.size <= (uint32_t)kArchiveMaxTable) {
		stored = (uint8_t*)heap.Get(chunk.size);
		if (stored && !source.ReadAt(chunk.offset, stored, chunk.size)) {
			heap.Give(stored);
			stored = nullptr;
		}
	}
	if (stored) {
		a.table = HashOf(hash, stored, chunk.size);
		a.table_known = true;
		SSealedTable t = SSealedTable();
		t.archive = i;
		t.flags = uint8_t((chunk.compressed ? STF_COMPRESSED : 0) | (cut ? STF_CUT : 0));
		t.size = chunk.size;
		t.bytes = stored;
		if (chunk.size > (uint32_t)kSealedMaxTable)
			t.flags |= STF_LEFT_OUT;
		const size_t room = kSealedTableHead + (t.flags & STF_LEFT_OUT ? 0 : chunk.size);
		// Those of the game have about 560 KB in all. Once one waits behind everything, all others do: a cut item is ended in front of the
		// next one of its type.
		table_behind = table_behind || room > (uint32_t)kFileScanTables - tables;
		if (!table_behind)
			tables += (uint32_t)room;
		if (SResult* const r = Room(SI_TABLE, room, table_behind ? SC_LAST : SC_LARGE))
			Add(r, Encode(t, r->Bytes(), room));
		CExtentTable rows(&heap);
		if (rows.Read(stored, chunk.size, chunk.compressed)) {
			a.stored = stored;
			a.stored_n = chunk.size;
			a.compressed = chunk.compressed;
			stored = nullptr;
			MakePlan(rows, a.size, a.plan);
			a.status = uint8_t(!a.plan.all ? ARC_LEFT_OUT : rows.Damaged() || cut ? ARC_DAMAGED : ARC_OK);
			extents += rows.Count();
			a.extents = rows.Count();
			char name[2200];
			for (uint32_t k = 0; k < rows.Rows(); ++k)
				if (rows.ExtentOf(k) != kNoExtent && EntryName(a.path, a.base_n, rows.Row(k), name))
					entries.Add(KeyOf(name), i);
		}
		heap.Give(stored);
	}
	a.locked = source.locked;
	if (a.status != ARC_OK)
		a.plan.bytes += a.size;		// the whole file
	bytes += a.plan.bytes;
}

// Which of the archives from this number on have their EXTENTS among the early items: those with the fewest, as long as kFileScanDigests lasts.
void CFileScan::SState::ShareOut(uint32_t from)
{
	const uint32_t n = archive.Count();
	for (uint32_t k = from; k < n; ++k) {
		uint32_t next = n;
		for (uint32_t i = from; i < n; ++i)
			if (!archive[i].shared_out && (next == n || archive[i].extents < archive[next].extents))
				next = i;
		SArchive& a = archive[next];
		a.shared_out = true;
		a.late = a.extents > ((uint32_t)kFileScanDigests - early_digests) / 8;
		if (!a.late)
			early_digests += a.extents * 8;
	}
}

namespace {

bool Outside(const SArchiveExtent& e, uint64_t size) { return e.ptr > size || e.stored > size - e.ptr; }
bool Stored(const SArchiveExtent& e) { return e.stored == e.real; }		// as it is, so it can be read in pieces
bool TooLarge(const SArchiveExtent& e) { return !Stored(e) && (e.stored > (uint32_t)kSealedMaxReadable || e.real > (uint32_t)kSealedMaxReadable); }

// Reading and hashing a byte, or unpacking about eight.
uint64_t Cost(const SArchiveExtent& e, uint64_t size)
{
	if (Outside(e, size))
		return 0;
	return TooLarge(e) || e.real / 8 <= e.stored ? e.stored : e.real / 8;
}

}	// namespace

// The extents of an archive may cost twice its size and a little more, of which there is only so much for all archives; when they
// cost more, the cheapest are read. The archives of the game have none that lie over each other.
void CFileScan::SState::MakePlan(const CExtentTable& rows, uint64_t size, SPlan& out)
{
	const uint64_t budget = 2 * size + (extras < kExtra ? extras : kExtra);
	const uint32_t n = rows.Count();
	uint64_t sum = 0;
	out = SPlan();
	for (uint32_t k = 0; k < n; ++k) {
		const uint64_t cost = Cost(rows.At(k), size);
		sum += cost;
		if (cost)
			out.bytes += rows.At(k).stored;
	}
	out.all = sum <= budget;
	const uint64_t used = out.all ? sum : budget;
	if (used > 2 * size)
		extras -= used - 2 * size;
	if (out.all)
		return;
	out.bytes = 0;
	uint64_t* const costs = (uint64_t*)heap.Get(n * sizeof(uint64_t));
	if (!costs)
		return;			// none is read, only the whole file
	for (uint32_t k = 0; k < n; ++k)
		costs[k] = Cost(rows.At(k), size);
	HeapSort(costs, n, [](uint64_t a, uint64_t b) { return a < b; });
	sum = 0;
	uint32_t k = 0;
	for (; k < n && sum + costs[k] <= budget; ++k)
		sum += costs[k];
	out.most = costs[k];		// there is one, the sum of all is above the budget
	while (k && costs[k - 1] == out.most) {
		--k;
		++out.equal;
	}
	heap.Give(costs);
	uint32_t equal = out.equal;
	for (k = 0; k < n; ++k) {
		const uint64_t cost = Cost(rows.At(k), size);
		if (cost && (cost < out.most || (cost == out.most && equal)))
			out.bytes += rows.At(k).stored;
		if (cost == out.most && equal)
			--equal;
	}
}

// The beginning of the first item: archives and aliases. The loose files follow with LookOn.
void CFileScan::SState::Mount()
{
	first_mount = Head(MNT_START);
	first_mount.looked_at = in->m_archives;
	CMountItem item(*this, heap, first_mount, nullptr);
	for (uint32_t i = 0; i < archive.Count(); ++i)
		item.Line(i, archive[i], archive[i].look);
	item.Aliases();
	looks_open = in->m_loose_files != 0;
	item.End(looks_open);
	first_mount = item.head;
	mounted = true;
}

// What the engine has registered since. While the looks at the first loose files go on, only its archives. False: the process ends.
bool CFileScan::SState::TakeMore()
{
	const CScanInput* const from = more.load(std::memory_order_acquire);
	if (!from || (archives_taken && looks_open))
		return !ending;
	Rest();
	const uint32_t archives = archive.Count(), files = loose.Count();
	bool any = false;
	for (uint32_t i = 0; !archives_taken && i < from->m_archives && !ending; ++i) {
		if (!TakeArchive(*from, i))
			break;
		// The next one of the list is at its place before anybody sees it.
		state = SCAN_RUNS;
		Open(archive.Count());
		archive.Added();
		any = true;
	}
	archives_taken = true;
	if (archives != archive.Count())
		entries.Sort();
	ShareOut(archives);
	uint32_t* changed = nullptr;
	uint32_t n = 0;
	if (!looks_open) {
		other = from->m_other;
		if (from->m_missing > missing)
			missing = from->m_missing;
		changed = (uint32_t*)heap.Get((from->m_loose_files + (size_t)1) * sizeof(uint32_t));
		const ERank turns[] = { RK_KNOWN, RK_TEXT, RK_REST };
		// New ones, those first that may take the most places.
		for (const ERank turn : turns)
			for (uint32_t i = 0; i < from->m_loose_files && loose.Count() < MostOf(turn) && !ending; ++i) {
				const CScanInput::SLoose& of = from->m_loose[i];
				uint32_t at;
				if (Known(from->Text(of.name), at) || MostOf(RankOf(of.cls, InArchive(from->Text(of.name)))) != MostOf(turn))
					continue;
				if (TakeLoose(*from, i, nullptr, MayBeEarly(turn) && early_n < (uint32_t)kSealedEarlyLoose)) {
					++loose_all;
					any = true;
				}
			}
		if (files != loose.Count())
			KeepNames(files);
		CLooseRest others;
		uint32_t others_n = 0;
		for (uint32_t i = 0; i < from->m_loose_files && !ending; ++i) {
			const CScanInput::SLoose& of = from->m_loose[i];
			uint32_t at = 0;
			SLoose* const f = Known(from->Text(of.name), at);
			if (!f)
				Rest(others, others_n, *from, i);
			else if (at < files && changed && (f->size_now != of.size || f->mtime_now != of.mtime || f->used_now != of.used))
				changed[n++] = i;
		}
		if (!ending)
			any = SetRest(others, others_n) || any;
	}
	CMountItem item(*this, heap, Head(MNT_LATER), nullptr);
	for (uint32_t i = archives; i < archive.Count(); ++i)
		item.Line(i, archive[i], archive[i].look);
	uint32_t again = 0;
	for (uint32_t k = 0; k < n && !ending; ++k) {
		Rest();
		const CScanInput::SLoose& of = from->m_loose[changed[k]];
		uint32_t at = 0;
		SLoose& f = *Known(from->Text(of.name), at);
		const bool other_file = f.size_now != of.size || f.mtime_now != of.mtime;
		f.size_now = of.size;
		f.mtime_now = of.mtime;
		f.used_now = of.used;
		{
			const SCall in_call(call);
			LookAtLoose(f, INVALID_HANDLE_VALUE, folders, f.now, &patience);
		}
		item.Line(f.Newest(), f.now);
		if (other_file)
			changed[again++] = at;
		any = true;
	}
	for (uint32_t i = files; i < loose.Count(); ++i)
		item.Line(loose[i], loose[i].disk);
	if (!looks_open) {
		archives_taken = false;
		more.store(nullptr, std::memory_order_release);
	}
	if (any) {
		state = SCAN_RUNS;
		item.End();
	}
	for (uint32_t k = 0; k < again && !ending; ++k)
		if (loose[changed[k]].again < kFileScanAgain) {
			++loose[changed[k]].again;
			LooseFile(changed[k]);
		}
	heap.Give(changed);
	return !ending;
}

// n bytes of a file, at most a slice of them, through the window: small extents that lie one behind the other are read with one
// call, as long as 'ahead' lasts. Null: outside of the file, not readable, or the process ends.
const uint8_t* CFileScan::SState::Bytes(HANDLE h, uint64_t size, uint64_t offset, uint32_t n)
{
	if (offset > size || n > size - offset || n > (uint32_t)kFileScanSlice)
		return nullptr;
	if (h != window_h || offset < window_at || offset + n > window_at + window_n) {
		uint32_t k = size - offset < (uint64_t)kFileScanSlice ? (uint32_t)(size - offset) : (uint32_t)kFileScanSlice;
		if (k - n > ahead)
			k = n;
		else
			ahead -= k - n;
		window_h = nullptr;
		if (!Slice(k))
			return nullptr;
		if (of_loose) {
			const SCall in_call(call);
			if (!ReadAt(h, offset, window, k, locked)) {
				aborted = GetLastError() == ERROR_OPERATION_ABORTED;
				return nullptr;
			}
		}
		else if (!ReadArchive(h, offset, window, k, locked, ending))
			return nullptr;
		++steps;
		window_h = h;
		window_at = offset;
		window_n = k;
	}
	return window + (offset - window_at);
}

bool CFileScan::SState::HashRange(HANDLE h, uint64_t size, uint64_t offset, uint64_t n, SSha256& out)
{
	out = SSha256();
	hash.Reset();
	while (n) {
		const uint32_t k = n < (uint64_t)kFileScanSlice ? (uint32_t)n : (uint32_t)kFileScanSlice;
		const uint8_t* const p = Bytes(h, size, offset, k);
		if (!p)
			return false;
		hash.Update(p, k);
		offset += k;
		n -= k;
	}
	const SSha256 v = hash.Final();
	if (!hash.Ok())
		return false;
	out = v;
	return true;
}

// The unpacked bytes of a compressed extent, from the heap of the scan. 'stored' gets the hash of the compressed ones.
bool CFileScan::SState::Load(HANDLE h, uint64_t size, const SArchiveExtent& e, uint8_t*& out, uint8_t& status, SSha256* stored)
{
	out = nullptr;
	uint8_t* const raw = (uint8_t*)heap.Get(e.stored + (size_t)1);
	status = uint8_t(raw ? EXT_READ_ERROR : EXT_NO_MEMORY);
	bool good = raw != nullptr;
	for (uint32_t at = 0; good && at < e.stored;) {
		const uint32_t n = e.stored - at < (uint32_t)kFileScanSlice ? e.stored - at : (uint32_t)kFileScanSlice;
		const uint8_t* const p = Bytes(h, size, (uint64_t)e.ptr + at, n);
		good = p != nullptr;
		if (good)
			memcpy(raw + at, p, n);
		at += n;
	}
	if (good && stored)
		*stored = HashOf(hash, raw, e.stored);
	if (good) {
		uint8_t* const real = (uint8_t*)heap.Get(e.real + (size_t)1);
		status = uint8_t(real ? EXT_NOT_UNPACKED : EXT_NO_MEMORY);
		if (real && e.stored && unpack && unpack(raw, e.stored, real, e.real)) {
			out = real;
			status = EXT_OK;
		}
		else
			heap.Give(real);
	}
	heap.Give(raw);
	return out != nullptr;
}

namespace {
struct SIncluded { SKeys& keys; uint32_t archive; };
void AddKey(void* ctx, const char* name)
{
	const SIncluded& to = *(const SIncluded*)ctx;
	if (to.keys.n < kMostIncludes)
		to.keys.Add(KeyOf(name), to.archive);
}
}

// The names that the configurations of the archives include. Only when there is a loose file that this can concern.
bool CFileScan::SState::Includes()
{
	bool wanted = false;
	for (uint32_t i = 0; i < in->m_loose_files && !wanted; ++i) {
		const CScanInput::SLoose& f = in->m_loose[i];
		wanted = (f.cls == FC_CONFIG || f.cls == FC_XML) && !entries.Has(KeyOf(in->Text(f.name)));
	}
	uint64_t left = kFileScanIncludes;
	ahead = kFileScanIncludes;
	for (uint32_t i = 0; wanted && i < archive.Count(); ++i) {
		const SArchive& a = archive[i];
		SIncluded to = { included, i };
		CExtentTable rows(&heap);
		if (!a.stored || !rows.Read(a.stored, a.stored_n, a.compressed))
			continue;
		char name[2200];
		for (uint32_t k = 0; k < rows.Rows(); ++k) {
			const SArchiveEntry& row = rows.Row(k);
			if (rows.ExtentOf(k) == kNoExtent || !(EndsWith(row.name, row.name_n, ".ltx") || EndsWith(row.name, row.name_n, ".xml")))
				continue;
			const SArchiveExtent& e = rows.At(rows.ExtentOf(k));
			const uint32_t cost = e.real > e.stored ? e.real : e.stored;
			if (cost > (uint32_t)kFileScanInclude || cost > left || !EntryName(a.path, a.base_n, row, name))
				continue;
			left -= cost;
			if (e.stored == e.real) {
				const uint8_t* const p = Bytes(a.h, a.size, e.ptr, e.stored);
				if (p)
					FindIncludes(name, (const char*)p, e.stored, in->m_config_folder, AddKey, &to);
			}
			else {
				uint8_t* real;
				uint8_t status;
				if (Load(a.h, a.size, e, real, status, nullptr))
					FindIncludes(name, (const char*)real, e.real, in->m_config_folder, AddKey, &to);
				heap.Give(real);
			}
			if (ending)
				return false;
		}
	}
	included.Sort();
	return !ending;
}

// Hash and text come from the same read. When the file is not the one that the last line of MOUNT tells of, a new line goes in front.
bool CFileScan::SState::LooseFile(uint32_t i)
{
	SLoose& f = loose[i];
	char shown[kSealedMaxName];
	SSealedLoose v = SSealedLoose();
	v.status = LOS_NOT_READABLE;
	v.cls = f.cls;
	v.name = shown;
	v.name_n = (uint32_t)in->Shown(f.name, shown, false, f.plain);
	const uint64_t key = KeyOf(f.name);
	if (entries.Has(key))
		v.flags |= LOF_HIDES;
	if (included.Has(key))
		v.flags |= LOF_INCLUDED;

	char* text = nullptr;
	size_t text_n = 0;
	uint32_t changed = 0;
	HANDLE h = INVALID_HANDLE_VALUE;
	SDiskFacts disk;
	bool held = false;
	aborted = false;
	{
		const SCall in_call(call);
		wchar_t path[1100];
		// By the name, for the attributes alone, which waits for no oplock; then the file itself through this handle.
		const HANDLE there = in->Wide(f.name, path, 1100) ? OpenLook(path) : INVALID_HANDLE_VALUE;
		if (there != INVALID_HANDLE_VALUE) {
			DWORD error;
			h = OpenAgain(there, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, held, error, &patience);
			aborted = error == ERROR_OPERATION_ABORTED;
			CloseHandle(there);
			if (held) {
				CloseHandle(h);
				h = INVALID_HANDLE_VALUE;
			}
		}
		else
			aborted = GetLastError() == ERROR_OPERATION_ABORTED;
		LookAtLoose(f, h, folders, disk, &patience);
	}
	if (!Equal(disk, f.now)) {
		f.now = disk;
		CMountItem item(*this, heap, Head(MNT_LATER), nullptr);
		item.Line(f.Newest(), disk);
		item.End();
	}
	LARGE_INTEGER size;
	if (h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &size)) {
		v.size = (uint64_t)size.QuadPart;
		if (v.size > (uint64_t)kSealedMaxReadable || EndsWith(f.name, strlen(f.name), ".srdm"))
			v.status = LOS_NAMED_ONLY;
		else {
			window_h = nullptr;
			locked = false;
			of_loose = true;
			if (HashRange(h, v.size, 0, v.size, v.hash))
				v.status = LOS_OK;
			of_loose = false;
			loose_bytes += v.size;
			if (locked)
				v.flags |= LOF_LOCKED;
			// The window still holds all of a file that is so small.
			if (f.early && v.status == LOS_OK && v.size && v.size <= (uint64_t)kSealedMaxText &&
				(v.cls == FC_CONFIG || v.cls == FC_XML || v.cls == FC_SCRIPT) && window_h == h &&
				TreatLines(heap, in->m_names, (const char*)window, (size_t)v.size, &text, &text_n, &changed) && text_n <= kFileScanTexts - texts &&
				(v.flags & (LOF_HIDES | LOF_INCLUDED) || text_n <= kFileScanNewTexts - new_texts))
				v.flags |= LOF_TEXT;
			window_h = nullptr;
		}
	}
	if (h != INVALID_HANDLE_VALUE)
		CloseHandle(h);
	f.unread = v.status == LOS_NOT_READABLE;
	if (held || aborted)
		v.flags |= LOF_HELD;
	v.hashed_at = Now();
	if (!ending) {
		// The LOOSE says whether its text follows, so there has to be room for both.
		const size_t room = kSealedLooseTextHead + v.name_n + text_n;
		SResult* const r = Room(SI_LOOSE, kSealedLooseMax, f.Class());
		SResult* const with = r && v.flags & LOF_TEXT ? Room(kSealedItemLooseText, room, SC_TEXT) : nullptr;
		if (!with)
			v.flags &= ~LOF_TEXT;
		if (r)
			Add(r, Encode(v, r->Bytes(), kSealedLooseMax));
		if (with) {
			SSealedLooseText t;
			t.name = shown;
			t.name_n = v.name_n;
			t.text = text;
			t.text_n = (uint32_t)text_n;
			t.changed = changed;
			Add(with, Encode(t, with->Bytes(), room));
			texts += (uint32_t)text_n;
			if (!(v.flags & (LOF_HIDES | LOF_INCLUDED)))
				new_texts += (uint32_t)text_n;
		}
		++steps;
	}
	heap.Give(text);
	return !ending;
}

bool CFileScan::SState::Archive(uint32_t i)
{
	SArchive& a = archive[i];
	const DWORD start = GetTickCount();
	SSealedArchive v = SSealedArchive();
	v.archive = i;
	v.size = a.size;
	v.status = a.status;
	CExtentTable rows(&heap);
	SExtentBad* bad = nullptr;
	uint8_t* digests = nullptr;
	bool whole = v.status != ARC_OK && v.status != ARC_NO_HANDLE;
	ahead = 2 * a.size + (a.size < kExtra ? a.size : kExtra);
	window_h = nullptr;		// what Includes has left in it says nothing about a locked range
	locked = false;
	if (a.stored) {
		bad = (SExtentBad*)heap.Get(kPieceExtents * sizeof(SExtentBad));
		digests = (uint8_t*)heap.Get(kPieceExtents * 8);
		if (!bad || !digests || !rows.Read(a.stored, a.stored_n, a.compressed)) {
			v.status = ARC_NO_TABLE;
			whole = true;
		}
		else {
			v.rows = rows.Rows();
			v.extents = rows.Count();
			CArchiveRoot root;
			root.Begin(a.size, a.table, rows.Count());
			uint32_t begin = 0, bad_n = 0, equal = a.plan.equal;
			DWORD piece = GetTickCount();
			for (uint32_t k = 0; k < rows.Count(); ++k) {
				const SArchiveExtent& e = rows.At(k);
				const uint64_t cost = Cost(e, a.size);
				uint8_t status = EXT_OK;
				SSha256 stored = SSha256(), real = SSha256();
				if (Outside(e, a.size))
					status = EXT_OUTSIDE;
				else if (!a.plan.all && (cost > a.plan.most || (cost == a.plan.most && !equal)))
					status = EXT_LEFT_OUT;
				else if (Stored(e) || TooLarge(e)) {
					if (!HashRange(a.h, a.size, e.ptr, e.stored, stored))
						status = EXT_READ_ERROR;
					else if (TooLarge(e))
						status = EXT_TOO_LARGE;
					real = stored;
				}
				else {
					uint8_t* unpacked;
					if (Load(a.h, a.size, e, unpacked, status, &stored))
						real = HashOf(hash, unpacked, e.real);
					heap.Give(unpacked);
				}
				if (ending)
					break;
				if (status != EXT_OUTSIDE && status != EXT_LEFT_OUT) {
					bytes_done += e.stored;
					if (!a.plan.all && cost == a.plan.most)
						--equal;
				}
				root.Add(stored);
				const uint32_t at = k - begin;
				memset(digests + 8 * at, 0, 8);
				if (status) {
					bad[bad_n].at = at;
					bad[bad_n++].status = status;
					++v.unreadable;
				}
				else
					memcpy(digests + 8 * at, real.b, 8);
				++extents_done;
				++steps;
				if (at + 1 == kPieceExtents || k + 1 == rows.Count() || GetTickCount() - piece >= kPieceMs) {
					const size_t room = kSealedExtentsHead + 5 * (size_t)bad_n + 8 * (size_t)(at + 1);
					if (SResult* const r = Room(SI_EXTENTS, room, a.late ? SC_LATE : SC_LARGE))
						Add(r, Encode(i, begin, at + 1, bad, bad_n, digests, r->Bytes(), room));
					begin = k + 1;
					bad_n = 0;
					piece = GetTickCount();
				}
			}
			v.root = root.Final();
		}
	}
	heap.Give(bad);
	heap.Give(digests);
	if (whole && !ending) {
		window_h = nullptr;
		HashRange(a.h, a.size, 0, a.size, v.root);
		bytes_done += a.size;
	}
	if (ending)
		return false;
	heap.Give(a.stored);
	a.stored = nullptr;
	a.done = true;
	v.flags = a.locked || locked ? SRF_LOCKED : 0;
	v.hashed_at = Now();
	v.ms = GetTickCount() - start;
	if (SResult* const r = Room(SI_ARCHIVE, kSealedArchiveSize, SC_SHORT))
		Add(r, Encode(v, r->Bytes(), kSealedArchiveSize));
	++archives_done;
	return true;
}

// Whether it would be of use to try a file again that could not be read.
bool CFileScan::SState::Readable(const SLoose& f)
{
	const SCall in_call(call);
	wchar_t path[1100];
	const HANDLE there = in->Wide(f.name, path, 1100) ? OpenLook(path) : INVALID_HANDLE_VALUE;
	if (there == INVALID_HANDLE_VALUE)
		return false;
	bool held;
	DWORD error;
	const HANDLE h = OpenAgain(there, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, held, error, &patience);
	CloseHandle(there);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	CloseHandle(h);
	return !held;
}

// Behind the end, while a take runs: a few loose files.
bool CFileScan::SState::Round()
{
	if (round_at >= loose.Count()) {
		if (GetTickCount() - round_start < kRoundMs)
			return !ending;
		round_at = 0;
	}
	if (!round_at) {
		round_start = GetTickCount();
		folders.folder[0] = 0;
		if (patience < 200)
			patience = 200;
	}
	for (uint32_t k = 0; k < kRoundFiles && round_at < loose.Count() && !ending; ++k, ++round_at) {
		Rest();
		SLoose& f = loose[round_at];
		SDiskFacts now;
		{
			const SCall in_call(call);
			LookAtLoose(f, INVALID_HANDLE_VALUE, folders, now, &patience);
		}
		const bool back = f.unread && now.writer_known && f.again < kFileScanAgain && Readable(f);
		if (Equal(now, f.now) && !back)
			continue;
		SDiskFacts but_writer = now;
		but_writer.writer_known = f.now.writer_known;
		but_writer.writer = f.now.writer;
		if (Equal(but_writer, f.now) && !back) {
			// Nobody has written yet. A program that opens files only for a moment must not use up the times that they are hashed again.
			if (f.writers < kFileScanWriters && writer_lines < kFileScanWriterLines) {
				++f.writers;
				++writer_lines;
				f.now = now;
				CMountItem item(*this, heap, Head(MNT_LATER), nullptr);
				item.Line(f.Newest(), now);
				item.End();
			}
			continue;
		}
		if (f.again >= kFileScanAgain)
			continue;
		++f.again;
		LooseFile(round_at);
	}
	return !ending;
}

void CFileScan::SState::Run()
{
	// The first looks, the tables and the first items cost about 0.1 s in all and are made at the normal priority. On a PC without free time any
	// lower one would keep them waiting for longer than a short take lasts.
	DWORD_PTR mine = 0, system = 0;
	if (GetProcessAffinityMask(GetCurrentProcess(), &mine, &system) && (mine & ~(DWORD_PTR)1))
		SetThreadAffinityMask(GetCurrentThread(), mine & ~(DWORD_PTR)1);

	const HANDLE both[2] = { stop, work };
	bool good = in->m_ok && FirstLook();
	while (!go && WaitForMultipleObjects(2, both, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {}
	if (ending)
		return;
	window = good ? (uint8_t*)heap.Get(kFileScanSlice) : nullptr;
	if (!window) {
		state = SCAN_FAILED;
		return;
	}
	if (in->m_config_known)
		config = Sha256(in->Text(in->m_config), in->m_config_n);
	for (uint32_t i = 0; i < archive.Count(); ++i) {
		Rest();
		if (ending)
			return;
		Open(i);
	}
	entries.Sort();
	ShareOut(0);
	Mount();
	quick = GetTickCount64() + kQuickMs;
	good = Includes() && Choose();
	for (bool begins = true; good; begins = false) {
		good = TakeMore() && (!LooseLeft() || LooseTurn(begins));
		if (!good)
			break;
		QuickEnds();
		// The small archives first: they are done when a short take ends. Those that are mostly holes are read last.
		uint32_t next = archive.Count();
		for (uint32_t i = 0; i < archive.Count(); ++i)
			if (!archive[i].done && (next == archive.Count() || Sooner(archive[i], archive[next])))
				next = i;
		if (next < archive.Count()) {
			good = Archive(next);
			continue;
		}
		if (LooseLeft())
			continue;
		state = SCAN_DONE;
		Trickle(false);
		const DWORD woken = WaitForMultipleObjects(2, both, FALSE, open ? kRoundStepMs : INFINITE);
		if (woken == WAIT_OBJECT_0 || woken == WAIT_FAILED)
			break;
		Rest();
		if (probe == PROBE_ASKED)
			Serve();
		if (open)
			good = Round();
	}
}

// ---------------------------------------------------------------------------------------------
// The other two threads
// ---------------------------------------------------------------------------------------------

CFileScan::CFileScan() : m(new (std::nothrow) SState()) {}

CFileScan::~CFileScan()
{
	if (!m || !Stop(INFINITE))
		return;
	for (uint32_t i = 0; i < m->archive.Count(); ++i)
		if (m->archive[i].h)
			CloseHandle(m->archive[i].h);
	const HANDLE handles[3] = { m->thread, m->stop, m->work };
	for (const HANDLE h : handles)
		if (h)
			CloseHandle(h);
	delete m;		// and the heap with all results
}

bool CFileScan::Start(const CScanInput* input, ScanUnpackFn unpack, bool (*level)())
{
	if (!m || m->thread)
		return false;
	m->in = input;
	m->unpack = unpack;
	m->level = level;
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	m->frequency = f.QuadPart;
	m->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	m->work = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	m->engine_archives = input->m_archives;
	m->thread = m->stop && m->work ? CreateThread(nullptr, 256 << 10, SState::Thread, m, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr) : nullptr;
	if (!m->thread)
		m->state = SCAN_FAILED;
	return m->thread != nullptr;
}

void CFileScan::Go()
{
	if (!m || !m->thread || m->go)
		return;
	m->go = true;
	uint8_t none = SCAN_NOT_BEGUN;
	m->state.compare_exchange_strong(none, SCAN_RUNS);		// it may have failed already
	SetThreadPriority(m->thread, THREAD_PRIORITY_NORMAL);	// it may be looking at files in the background mode, on a full PC
	SetEvent(m->work);
}

void CFileScan::More(const CScanInput* input)
{
	if (!m || !m->thread)
		return;
	m->more.store(input, std::memory_order_release);
	SetEvent(m->work);
}

bool CFileScan::MoreFree() const { return m && !m->more.load(std::memory_order_acquire); }

void CFileScan::Engine(uint32_t archives, bool behind)
{
	if (!m)
		return;
	m->engine_archives = archives;
	m->engine_behind = behind;
}

void CFileScan::Loading(bool on)
{
	const ULONGLONG since = m ? m->load.load() : 0, now = GetTickCount64();
	if (!m || on == (since != 0))
		return;
	m->load = on ? now : 0;
	m->loaded += m->LoadTime(since, now);
}

void CFileScan::Times(uint32_t still_ms, uint32_t trickle_ms, uint32_t call_ms, uint32_t load_ms)
{
	if (!m)
		return;
	m->still_ms = still_ms;
	m->trickle_ms = trickle_ms;
	m->call_ms = call_ms;
	m->load_ms = load_ms;
}

uint32_t CFileScan::Trickles() const { return m ? m->trickles.load() : 0; }
void* CFileScan::Thread() const { return m ? m->thread : nullptr; }

void CFileScan::Hold(bool on)
{
	if (!m)
		return;
	if (on)
		m->was_held = true;
	m->hold = on;
}

bool CFileScan::Stop(uint32_t ms)
{
	if (!m || !m->thread)
		return true;
	m->ending = true;
	SetEvent(m->stop);
	CancelSynchronousIo(m->thread);
	return WaitForSingleObject(m->thread, ms) == WAIT_OBJECT_0;
}

void CFileScan::Progress(SSealedScan& out) const
{
	out = SSealedScan();
	out.state = m ? m->state.load() : (uint8_t)SCAN_FAILED;
	out.waits = uint8_t(m ? m->waits | (m->was_held ? SCW_HELD : 0) | (m->outside ? SCW_OUTSIDE : 0) : 0);
	if (!m || out.state == SCAN_NOT_BEGUN)
		return;
	if (out.state == SCAN_DONE && m->more && !m->ending)
		out.state = SCAN_RUNS;
	out.slowed = m->level && m->level() ? 1 : 0;
	out.trickles = m->trickle ? 1 : 0;
	out.steps = m->steps;
	out.archives_done = m->archives_done;
	out.archives = m->archive.Count();
	out.extents_done = m->extents_done;
	out.extents = m->extents;
	out.bytes_done = m->bytes_done;
	out.bytes = m->bytes;
	out.loose_done = m->loose_done;
	out.loose = m->loose_all;
	out.looked = m->loose.Count();
}

// What has changed on the disk since the first lines. Without the time for all of them the next look goes on where this one ends. No look
// waits for another program (OpenAgain).
void CFileScan::SState::MountAtEnd(IScanOut& out)
{
	const DWORD begin = GetTickCount();
	const uint32_t archives = archive.Count(), all = archives + loose.Count();
	SMountHead head = Head(MNT_END);
	if (end_at >= all)
		end_at = 0;
	head.looked_from = end_at;
	CMountItem item(*this, writer_heap, head, &out);
	SFolders* const cache = (SFolders*)writer_heap.Zeroed(sizeof(SFolders));
	for (; cache && item.head.looked_at < all && GetTickCount() - begin < kEndLookMs; ++item.head.looked_at) {
		const uint32_t i = end_at;
		end_at = i + 1 < all ? i + 1 : 0;
		if (i < archives) {
			const SArchive& a = archive[i];
			SArchiveLook now;
			LookAtArchive(a, now);
			if (!Equal(now.disk, a.look.disk) || now.same_known != a.look.same_known || now.same != a.look.same)
				item.Line(i, a, now);
		}
		else {
			SLoose f = loose[i - archives];
			SDiskFacts now;
			LookAtLoose(f, INVALID_HANDLE_VALUE, *cache, now, nullptr);
			if (!Equal(now, f.disk) || f.used != f.used_now) {
				f.used = f.used_now;
				item.Line(f, now);
			}
		}
	}
	writer_heap.Give(cache);
	item.End();
}

// Whether the scan moves, and what keeps it when not. The time since which it is looked at goes on as long as it does less than half of the slices
// of a trickle, and less than a quarter while it trickles: on a full PC some come now and then. The time of loads does not count, but it does not
// begin the count anew either: else a scan that gets no processor time would never trickle beside levels that load again and again.
void CFileScan::SState::Watch()
{
	const ULONGLONG now = GetTickCount64(), since = call;
	if (since && now > since && now - since >= call_ms)
		CancelSynchronousIo(thread);		// it may be the next call already: that one is made again, or its file is tried again later
	FILETIME created, exited, kernel, user;
	const uint64_t time = thread && GetThreadTimes(thread, &created, &exited, &kernel, &user) ? Time(kernel) + Time(user) : 0;
	const uint32_t done = slices;
	uint8_t why = waits & SCW_ENCODER;
	const bool rests = rested.exchange(false) || Loads();
	// The game thread ends a load in two steps, so a look between them can have counted more than there is now.
	const ULONGLONG loaded_now = Loaded(now), loads = loaded_now > still_loaded ? loaded_now - still_loaded : 0;
	const ULONGLONG all = now - still_since, ms = all > loads ? all - loads : 0;
	const bool begins = state != SCAN_RUNS || hold || !still_since;
	if (!begins && ms < 1000 && ms < still_ms)
		why = waits & ~SCW_LOAD;		// two looks may lie close together
	else if (begins || (uint64_t)(done - still_slices) * trickle_ms * (trickle ? 4 : 2) >= ms) {
		still_slices = done;
		still_since = now;
		still_time = time;
		still_loaded = loaded_now;
	}
	else if ((time - still_time) / 10000 * 50 < ms) {		// less than 2 % of a processor
		BOOL reads = FALSE;
		why |= GetThreadIOPendingFlag(thread, &reads) && reads ? SCW_DISK : SCW_PROCESSOR;
		if (ms >= still_ms && !trickle) {
			// The thread cannot do it itself. The rest of the background mode ends with its next step.
			trickle = true;
			SetThreadPriority(thread, THREAD_PRIORITY_NORMAL);
		}
	}
	waits = uint8_t(rests && state == SCAN_RUNS ? why | SCW_LOAD : why);
}

// Up to 'until'. again: there will be another beat for what finds no room now, so nothing is lost. False: no room, and more waits.
bool CFileScan::SState::GiveFrom(SResults& list, const SResult* until, bool again, IScanOut& out, uint32_t& n)
{
	while (list.given != until) {
		SResult* const r = list.given->next.load(std::memory_order_acquire);
		if ((again && !out.Room(r->type, r->n, r->cls)) || !out.Item(r->type, r->Bytes(), r->n, r->cls))
			return false;
		list.given = r;
		++given_n;
		++n;
	}
	return true;
}

void CFileScan::Awake()
{
	// The thread ends when Stop asks for it, or when it cannot begin. The event alone may have been set by somebody else.
	if (m && StoppedFromOutside(m->thread) && !m->ending && m->state != SCAN_FAILED)
		m->outside = true;				// when it was suspended it goes on now, which may be too late for this take
}

void CFileScan::Give(ESealedAsk why, uint64_t t_us, IScanOut& out)
{
	uint8_t body[kSealedProbeSize > kSealedScanSize ? kSealedProbeSize : kSealedScanSize];
	SSealedScan scan = SSealedScan();
	if (m) {
		if (why == SA_TAKE_START) {
			for (SResults& list : m->results)
				list.given = &list.first;
			m->given_n = 0;
			m->still_since = 0;
			m->waits = 0;
			m->asked = 0;
			++m->take;
			m->open = true;
			if (m->work)
				SetEvent(m->work);
		}
		// An item that finds no room comes again with the next beat, and nothing of its list goes in front of it.
		// A text must not go in front of its LOOSE, which is made before it. So the ends of the lists are read from the last one to the first, and
		// the texts wait when a LOOSE does.
		uint32_t given = 0;
		bool all = true;
		const SResult* until[SState::LI_COUNT];
		for (int i = SState::LI_COUNT; i--;)
			until[i] = m->results[i].last.load(std::memory_order_acquire);
		for (int i = 0; i < SState::LI_COUNT; ++i)
			if (i != SState::LI_TEXT || m->results[SState::LI_LARGE].given == until[SState::LI_LARGE])
				all = m->GiveFrom(m->results[i], until[i], why != SA_TAKE_END, out, given) && all;
		m->waits = uint8_t(!all && !given ? m->waits | SCW_ENCODER : m->waits & ~SCW_ENCODER);
		Awake();
		m->Watch();
	}
	Progress(scan);
	if (m) {
		scan.waiting = m->results_n - m->given_n;
		if (m->probe == PROBE_READY) {
			if (m->probe_take == m->take)
				out.Item(SI_PROBE, body, Encode(m->probe_result, body, sizeof(body)), SC_BEAT);
			m->probe = PROBE_FREE;
		}
		if (why == SA_BEAT && m->thread && t_us / kMinuteUs >= m->asked && m->probe == PROBE_FREE) {
			const uint32_t number = (uint32_t)(t_us / kMinuteUs);
			m->probe_take = m->take;
			m->probe_result.number = number;
			if (out.ProbeValue(number, m->probe_value)) {
				m->asked = number + 1;
				m->probe = PROBE_ASKED;
				SetEvent(m->work);
			}
		}
		if ((why == SA_TAKE_END || why == SA_SNAPSHOT) && m->mounted)
			m->MountAtEnd(out);
		if (why == SA_TAKE_END)
			m->open = false;
	}
	if (why != SA_TAKE_START) {
		scan.queued = out.Waiting();
		out.Item(SI_SCAN, body, Encode(scan, body, sizeof(body)), SC_BEAT);
	}
}

// ---------------------------------------------------------------------------------------------
// Texts
// ---------------------------------------------------------------------------------------------

namespace {

// Characters that neither a path nor the name of an account holds.
bool HoldsNoName(char c) { return c == '"' || c == '<' || c == '>' || c == '|'; }

// Whether an absolute path may begin here: a drive, or two separators.
bool MayBeginPath(const char* s, const char* end)
{
	return end - s >= 2 && (s[1] == '\\' || s[1] == '/') && (s[0] == ':' || s[0] == '\\' || s[0] == '/');
}

bool Blank(char c) { return (unsigned char)c <= 32; }

bool Holds(const char* s, const char* end, const char* what)
{
	const size_t n = strlen(what);
	for (; (size_t)(end - s) >= n; ++s)
		if (!memcmp(s, what, n))
			return true;
	return false;
}

}	// namespace

void FindIncludes(const char* name, const char* text, size_t n, const char* config, void (*each)(void* ctx, const char* name), void* ctx)
{
	const bool xml = EndsWith(name, strlen(name), ".xml");
	char folder[1100];
	if (!Copy(folder, sizeof(folder), xml ? config : name))
		return;
	if (!xml) {
		char* const slash = strrchr(folder, '\\');
		(slash ? slash + 1 : folder)[0] = 0;
	}
	const char* const end = text + n;
	for (const char* p = text; p < end;) {
		const char* line = p;
		while (p < end && *p != '\r' && *p != '\n') ++p;
		const char* stop = p;
		while (p < end && (*p == '\r' || *p == '\n')) ++p;
		if (!xml) {
			while (line < stop && Blank(*line)) ++line;
			for (const char* c = line; c < stop; ++c)
				if (*c == ';' || (*c == '/' && c + 1 < stop && c[1] == '/')) stop = c;
		}
		if (line == stop || *line != '#' || !Holds(line, stop, "#include"))
			continue;
		const char* from = (const char*)memchr(line, '"', size_t(stop - line));
		if (!from++)
			continue;
		const char* to = (const char*)memchr(from, '"', size_t(stop - from));
		if (!to)
			to = stop;
		while (from < to && Blank(*from)) ++from;
		while (to > from && Blank(to[-1])) --to;
		char inc[256], full[1400];
		const size_t k = size_t(to - from);
		if (!k || k >= sizeof(inc) - 8)
			continue;
		memcpy(inc, from, k);
		inc[k] = 0;
		if (Copy(full, sizeof(full), folder, inc))
			each(ctx, full);
		if (!xml || strncmp(inc, "ui\\", 3))
			continue;
		// ui_core::get_xml_name: another file for a wide screen, and an extension that may be missing.
		char* const dot = strrchr(inc, '.');
		if (dot) {
			memcpy(dot, "_16.xml", 8);
			if (Copy(full, sizeof(full), folder, inc))
				each(ctx, full);
		}
		else {
			memcpy(inc + k, "_16", 4);
			if (Copy(full, sizeof(full), folder, inc))
				each(ctx, full);
			memcpy(inc + k, ".xml", 5);
			if (Copy(full, sizeof(full), folder, inc))
				each(ctx, full);
		}
	}
}

bool TreatLines(CScanHeap& heap, const SPrivacyNames& names, const char* text, size_t n, char** out, size_t* out_n, uint32_t* changed)
{
	// TreatText takes and gives less than 2048 bytes; what it puts in for a name is at most twice as long.
	const size_t kPiece = 1000, kRoom = 2040;
	*out = nullptr;
	*out_n = 0;
	uint32_t places = 0;
	size_t cap = n + n / 8 + 2 * kRoom, size = 0;
	char* to = (char*)heap.Get(cap);
	for (size_t at = 0; to && at < n;) {
		size_t end = at;
		while (end < n && end - at < kPiece && text[end] != '\n' && text[end] != '\r') ++end;
		if (end < n && text[end] != '\n' && text[end] != '\r') {
			// A line that is too long is cut where neither a name nor a path goes on. In front of the first path that is also behind one
			// of , ; and =, which no name of an account holds; a path may hold them.
			size_t cut = at;
			bool path = false;
			for (size_t i = at; i < end; ++i) {
				if (HoldsNoName(text[i])) {
					path = false;
					cut = i + 1;
				}
				else if (MayBeginPath(text + i, text + n))
					path = true;
				else if (!path && (text[i] == ',' || text[i] == ';' || text[i] == '='))
					cut = i + 1;
			}
			if (cut > at)
				end = cut;
			else		// no such place: TreatText shortens it
				while (end < n && text[end] != '\n' && text[end] != '\r' && !HoldsNoName(text[end])) ++end;
		}
		if (cap - size < kRoom + 2) {
			char* const more = (char*)heap.More(to, cap *= 2);
			if (!more)
				break;
			to = more;
		}
		uint32_t here = 0;
		size += TreatText(names, text + at, end - at, to + size, kRoom, &here);
		places += here;
		for (at = end; at < n && (text[at] == '\n' || text[at] == '\r'); ++at) {
			if (cap - size < kRoom + 2)
				break;
			to[size++] = text[at];
		}
		if (at == n) {
			*out = to;
			*out_n = size;
			if (changed)
				*changed = places;
			return true;
		}
	}
	const bool empty = to && !n;
	if (empty)
		*out = to;
	else
		heap.Give(to);
	return empty;
}

}	// namespace srmd
