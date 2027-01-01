#include "SrmLedgerClass.h"

#include <intrin.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <thread>

namespace srmd {

namespace {

char Low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

bool Same(const char* a, size_t an, const char* b)
{
	const size_t bn = strlen(b);
	if (an != bn)
		return false;
	for (size_t i = 0; i < an; ++i)
		if (Low(a[i]) != b[i])
			return false;
	return true;
}

bool StartsWith(const char* s, size_t n, const char* prefix, size_t pn)
{
	if (!pn || n < pn)
		return false;
	for (size_t i = 0; i < pn; ++i) {
		char a = Low(s[i]), b = Low(prefix[i]);
		if (a == '/') a = '\\';
		if (b == '/') b = '\\';
		if (a != b)
			return false;
	}
	return true;
}

bool EndsWith(const char* s, size_t n, const char* suffix)
{
	const size_t m = strlen(suffix);
	return n >= m && Same(s + n - m, m, suffix);
}

bool Contains(const char* s, size_t n, const char* part)
{
	const size_t m = strlen(part);
	for (size_t i = 0; i + m <= n; ++i)
		if (Same(s + i, m, part))
			return true;
	return false;
}

uint64_t Fnv(uint64_t h, const void* p, size_t n)
{
	const uint8_t* b = (const uint8_t*)p;
	for (size_t i = 0; i < n; ++i)
		h = (h ^ b[i]) * 1099511628211ull;
	return h;
}

const uint64_t kFnvStart = 14695981039346656037ull;

uint64_t NonZero(uint64_t k) { return k ? k : 1; }

template <class T> bool Emit(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type, const T& v)
{
	uint8_t buf[512];
	const size_t n = Encode(v, buf, sizeof(buf));
	return out.Put(block, t_us, type, n ? buf : nullptr, n ? n : SIZE_MAX);
}

void Lost(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type)
{
	out.Put(block, t_us, type, nullptr, SIZE_MAX);
}

// The adapter between ILedgerIo and the archive reader.
struct SArchiveFile : IArchiveSource
{
	ILedgerIo& io;
	const char* path;
	uint64_t size;
	SArchiveFile(ILedgerIo& i, const char* p, uint64_t s) : io(i), path(p), size(s) {}
	uint64_t Size() override { return size; }
	bool ReadAt(uint64_t offset, void* p, uint32_t n) override { return io.ReadAt(path, offset, p, n); }
};

}	// namespace

// ---------------------------------------------------------------------------------------------
// Classes
// ---------------------------------------------------------------------------------------------

const char* const kLedgerContentAliases[] = {
	"$game_data$", "$game_ai$", "$game_spawn$", "$game_anims$", "$game_levels$", "$game_meshes$", "$game_dm$",
	"$game_shaders$", "$game_sounds$", "$game_textures$", "$game_scripts$", "$game_config$", nullptr
};

void LedgerContentAdd(SLedgerContent& c, const char* path)
{
	if (!path || !path[0] || c.count >= kLedgerContentMax)
		return;
	const size_t n = strlen(path);
	if (n >= sizeof(c.path[0]))
		return;
	memcpy(c.path[c.count], path, n + 1);
	c.n[c.count] = n;
	++c.count;
}

const char* const kLedgerLevelAlias = "$level$";

void LedgerContentFill(SLedgerContent& c, LedgerAliasFn fn, void* user)
{
	char path[520];
	for (const char* const* alias = kLedgerContentAliases; *alias; ++alias) {
		path[0] = 0;
		fn(*alias, false, path, sizeof(path), user);
		path[sizeof(path) - 1] = 0;
		LedgerContentAdd(c, path);
	}
	// The root as it stands, with or without a last backslash: the engine joins it with the level's name the same way.
	path[0] = 0;
	fn(kLedgerLevelAlias, true, path, sizeof(path), user);
	path[sizeof(path) - 1] = 0;
	LedgerContentAdd(c, path);
}

namespace {

// Below one of the content folders of fsgame.ltx.
bool InContent(const char* name, size_t n, const SLedgerContent* c)
{
	if (!c)
		return false;
	for (size_t i = 0; i < c->count && i < kLedgerContentMax; ++i)
		if (StartsWith(name, n, c->path[i], c->n[i]))
			return true;
	return false;
}

}	// namespace

uint8_t LedgerClass(const char* name, size_t n, const char* app_data_root, size_t root_n, const SLedgerContent* content)
{
	size_t at = n;
	while (at && name[at - 1] != '\\' && name[at - 1] != '/')
		--at;
	const char* base = name + at;
	const size_t base_n = n - at;
	size_t dot = base_n;
	while (dot && base[dot - 1] != '.')
		--dot;
	const char* ext = dot ? base + dot - 1 : base + base_n;	// with its dot; empty without one
	const size_t ext_n = dot ? base_n - dot + 1 : 0;
	const auto is = [&](const char* e) { return Same(ext, ext_n, e); };

	if (Same(base, base_n, "level.cform"))
		return FC_CFORM;
	if (is(".ltx"))
		return root_n && StartsWith(name, n, app_data_root, root_n) && !InContent(name, n, content)
			? FC_CONSOLE : FC_CONFIG;
	if (is(".xml"))
		return FC_XML;
	if (is(".script"))
		return FC_SCRIPT;
	if (is(".spawn") || is(".graph") || is(".ai") || is(".gct"))
		return FC_SPAWN;
	if (Same(base, base_n, "level") || (base_n > 6 && Same(base, 6, "level.")))
		return FC_GEOMETRY;
	if (is(".ogf") || is(".omf") || is(".anm"))
		return FC_MODEL;
	// The game materials hold friction, bounce and damage factors: a gameplay file, not a shader.
	if (Same(base, base_n, "gamemtl.xr"))
		return FC_CONFIG;
	if (is(".xr") || is(".vs") || is(".ps") || is(".s") || Contains(name, n, "\\shaders\\"))
		return FC_SHADER;
	if (is(".dds") || is(".thm") || is(".tga") || is(".seq"))
		return FC_TEXTURE;
	if (is(".ogg") || is(".wav"))
		return FC_SOUND;
	if (is(".sav"))
		return FC_SAVE;
	return FC_OTHER;
}

bool LedgerSplitTable(const char* name, size_t n)
{
	static const char root[] = "$fs_root$\\";
	if (StartsWith(name, n, root, sizeof(root) - 1)) {
		name += sizeof(root) - 1;
		n -= sizeof(root) - 1;
	}
	return Same(name, n, "gamedata\\speedrun\\timer.ltx") || Same(name, n, "gamedata\\config\\speedrun\\timer.ltx") || Same(name, n, "gamedata\\config\\timer.ltx");
}

bool LedgerHashed(uint8_t cls)
{
	return (cls >= FC_CONFIG && cls <= FC_CFORM) || cls == FC_MODEL || cls == FC_SAVE || cls == FC_CONSOLE;
}

uint32_t LedgerCopyLimit(uint8_t cls)
{
	if (cls == FC_CONFIG || cls == FC_XML || cls == FC_SCRIPT || cls == FC_CONSOLE)
		return 1u << 20;
	return LedgerHashed(cls) ? 256u << 10 : 0;
}

bool LedgerModuleWantsHash(const char* name, size_t n, uint8_t where)
{
	return where != 1 || Same(name, n, "d3d9.dll") || Same(name, n, "dinput8.dll") || EndsWith(name, n, "oal.dll");
}

// ---------------------------------------------------------------------------------------------
// The open hook
// ---------------------------------------------------------------------------------------------

namespace {

uint16_t NameLength(const char* s)
{
	size_t n = 0;
	while (s[n] && n < 1024)
		++n;
	return (uint16_t)n;
}

uint32_t NextBlob(SLedgerHook& h)
{
	uint32_t id = (uint32_t)_InterlockedIncrement(&h.blob);
	if (!id)
		id = (uint32_t)_InterlockedIncrement(&h.blob);
	return id;
}

void Abort(SLedgerHook& h, uint64_t qpc, uint32_t blob)
{
	const SLedgerFactAbort a = { blob };
	h.push(LF_ABORT, qpc, &a, sizeof(a), nullptr, 0);
}

}	// namespace

uint32_t LedgerOpen(SLedgerHook& h, uint64_t qpc, const char* name, uint32_t vfs, uint32_t ptr, uint32_t size_real,
                    uint32_t size_compressed, uint32_t modif, const void* data, uint32_t data_size, uint8_t flags)
{
	if (!h.push || !name)
		return 0;
	const uint16_t len = NameLength(name);
	SLedgerFactOpen f;
	f.cls = LedgerClass(name, len, h.app_data_root, h.root_n, &h.content);
	const bool copy = data && data_size && data_size <= LedgerCopyLimit(f.cls);
	f.ref = (uint32_t)_InterlockedIncrement(&h.ref);
	f.blob = copy ? NextBlob(h) : 0;
	f.vfs = vfs;
	f.ptr = ptr;
	f.size_real = size_real;
	f.size_compressed = size_compressed;
	f.modif = modif;
	f.flags = flags;
	f.len[0] = len;
	if (!h.push(LF_OPEN, qpc, &f, sizeof(f), name, len))
		return 0;
	if (copy) {
		const uint8_t* p = (const uint8_t*)data;
		for (uint32_t at = 0; at < data_size;) {
			const uint32_t piece = data_size - at < (uint32_t)kBlobPiece ? data_size - at : (uint32_t)kBlobPiece;
			if (!BlobPush(f.blob, p + at, piece, at + piece == data_size)) {
				Abort(h, qpc, f.blob);
				break;
			}
			at += piece;
		}
	}
	return f.ref;
}

uint32_t LedgerSave(SLedgerHook& h, uint64_t qpc, const char* name, const void* stored, uint32_t stored_n, uint32_t raw)
{
	if (!h.push || !name)
		return 0;
	const uint16_t len = NameLength(name);
	SLedgerFactSave f;
	const bool copy = stored || !stored_n;
	f.ref = (uint32_t)_InterlockedIncrement(&h.ref);
	f.blob = copy ? NextBlob(h) : 0;
	f.stored = stored_n;
	f.raw = raw;
	f.len[0] = len;
	if (!h.push(LF_SAVE, qpc, &f, sizeof(f), name, len))
		return 0;
	if (copy) {
		// The file: u32 raw, then the stored bytes (alife_storage_manager.cpp).
		uint8_t head[4] = { (uint8_t)raw, (uint8_t)(raw >> 8), (uint8_t)(raw >> 16), (uint8_t)(raw >> 24) };
		bool ok = BlobPush(f.blob, head, 4, stored_n == 0);
		const uint8_t* p = (const uint8_t*)stored;
		for (uint32_t at = 0; ok && at < stored_n;) {
			const uint32_t piece = stored_n - at < (uint32_t)kBlobPiece ? stored_n - at : (uint32_t)kBlobPiece;
			ok = BlobPush(f.blob, p + at, piece, at + piece == stored_n);
			at += piece;
		}
		if (!ok)
			Abort(h, qpc, f.blob);
	}
	return f.ref;
}

// ---------------------------------------------------------------------------------------------
// Queues of opens: FIFO with names in a text buffer of their own
// ---------------------------------------------------------------------------------------------

namespace {

typedef CLedgerEncoder::SOpen SOpen;
typedef CLedgerEncoder::SQueue SQueue;

const char* NameOf(const SQueue& q, const SOpen& o) { return q.text + o.name_at; }

bool QPush(SQueue& q, const SOpen& o, const char* name, uint32_t n)
{
	if (q.count - q.head >= (uint32_t)CLedgerEncoder::kMaxQueue)
		return false;
	if (q.count == q.cap) {
		const uint32_t cap = q.cap ? q.cap * 2 : 256;
		SOpen* const items = (SOpen*)realloc(q.items, cap * sizeof(SOpen));
		if (!items)
			return false;
		q.items = items;
		q.cap = cap;
	}
	if (q.text_cap - q.text_n < n + 1) {
		uint32_t cap = q.text_cap ? q.text_cap : 16384;
		while (cap - q.text_n < n + 1)
			cap *= 2;
		char* const text = (char*)realloc(q.text, cap);
		if (!text)
			return false;
		q.text = text;
		q.text_cap = cap;
	}
	SOpen& x = q.items[q.count++];
	x = o;
	x.name_at = q.text_n;
	x.name_n = n;
	memcpy(q.text + q.text_n, name, n);
	q.text[q.text_n + n] = 0;
	q.text_n += n + 1;
	return true;
}

// Drops the done items at the front; moves the rest down when the front has grown large.
void QTrim(SQueue& q)
{
	while (q.head < q.count && q.items[q.head].done)
		++q.head;
	if (q.head == q.count) {
		q.head = q.count = 0;
		q.text_n = 0;
		return;
	}
	if (q.head >= 1024 && q.head * 2 >= q.count) {
		// Names were appended in the order of the items, so the live ones lie behind the name of the first live item.
		const uint32_t from = q.items[q.head].name_at;
		memmove(q.text, q.text + from, q.text_n - from);
		q.text_n -= from;
		memmove(q.items, q.items + q.head, (q.count - q.head) * sizeof(SOpen));
		q.count -= q.head;
		q.head = 0;
		for (uint32_t i = 0; i < q.count; ++i)
			q.items[i].name_at -= from;
	}
}

void QFree(SQueue& q)
{
	free(q.items);
	free(q.text);
	memset(&q, 0, sizeof(q));
}

// F.3 keys the cache by (table hash, offset, size). The archive's size and time go in too: an archive whose data was
// replaced under an unchanged table must not give the old hash.
uint64_t EntryKey(const SSha256& table, uint64_t archive_size, uint32_t archive_mtime, uint32_t ptr, uint32_t size_real,
                  uint32_t size_compressed)
{
	uint64_t h = Fnv(kFnvStart, table.b, sizeof(table.b));
	h = Fnv(h, &archive_size, 8);
	h = Fnv(h, &archive_mtime, 4);
	h = Fnv(h, &ptr, 4);
	h = Fnv(h, &size_real, 4);
	return NonZero(Fnv(h, &size_compressed, 4));
}

// All that is known of a module but its bytes. Whoever makes a DLL chooses its name, its size and its times, so two that differ in the path alone are
// two, and the key is a hash for which nobody can make another module.
SSha256 ModuleKey(const SLedgerModuleInfo& m)
{
	uint8_t b[32 + 13 + sizeof(m.name)];
	const size_t n = strnlen(m.name, sizeof(m.name));
	memcpy(b, m.path.b, 32);
	b[32] = m.where;
	memcpy(b + 33, &m.size, 4);
	memcpy(b + 37, &m.link_time, 4);
	memcpy(b + 41, &m.mtime, 4);
	memcpy(b + 45, m.name, n);
	return Sha256(b, 45 + n);
}

}	// namespace

// ---------------------------------------------------------------------------------------------
// The encoder
// ---------------------------------------------------------------------------------------------

CLedgerEncoder::CLedgerEncoder(ILedgerIo& io)
	: m_io(io), m_budget(4u << 20), m_started(false), m_head_due(false), m_modules_due(false), m_modules_cut(false), m_now(0), m_last_repeat(0),
	  m_last_module_check(0), m_files(nullptr), m_file_count(0), m_repeats_due(false),
	  m_entries(nullptr), m_entry_count(0), m_module_hashes(nullptr), m_module_hash_count(0), m_modules_written(nullptr),
	  m_modules_written_count(0), m_paths_written(nullptr), m_paths_written_count(0), m_archives(nullptr), m_archive_count(0), m_archives_loaded(false), m_hasher(nullptr),
	  m_piece(nullptr),
	  m_cfg_run(0xFFFFFFFFu), m_cfg_seq(0), m_cfg_ok(false), m_config_sink(nullptr)
{
	memset(&m_wait, 0, sizeof(m_wait));
	memset(m_reread, 0, sizeof(m_reread));
	memset(m_hasher_used, 0, sizeof(m_hasher_used));
}

CLedgerEncoder::~CLedgerEncoder()
{
	free(m_files);
	free(m_entries);
	free(m_module_hashes);
	free(m_modules_written);
	free(m_paths_written);
	if (m_archives) {
		for (uint32_t i = 0; i < (uint32_t)kMaxArchives; ++i)
			m_archives[i].table.~CArchiveTable();
		free(m_archives);
	}
	delete[] m_hasher;
	free(m_piece);
	QFree(m_wait);
	for (SQueue& q : m_reread)
		QFree(q);
}

void CLedgerEncoder::TakeStart(CGroupOut&)
{
	// Memory once per process; a take that finds none records without the repeat count.
	if (!m_files)
		m_files = (SFile*)malloc(kFileSlots * sizeof(SFile));
	if (!m_entries)
		m_entries = (SEntryHash*)calloc(kEntrySlots, sizeof(SEntryHash));
	if (!m_module_hashes)
		m_module_hashes = (SModuleHash*)calloc(kModuleSlots, sizeof(SModuleHash));
	if (!m_modules_written)
		m_modules_written = (SSha256*)calloc(kModuleSlots, sizeof(SSha256));
	if (!m_paths_written)
		m_paths_written = (SSha256*)calloc(kModuleSlots, sizeof(SSha256));
	if (!m_hasher)
		m_hasher = new (std::nothrow) CSha256Fast[kHashers];
	if (!m_piece)
		m_piece = (uint8_t*)malloc(kRereadPiece);
	if (m_files)
		memset(m_files, 0, kFileSlots * sizeof(SFile));
	m_file_count = 0;
	m_wait.head = m_wait.count = m_wait.text_n = 0;
	for (SQueue& q : m_reread)
		q.head = q.count = q.text_n = 0;
	m_io.HashPieceEnd();
	memset(m_hasher_used, 0, sizeof(m_hasher_used));
	m_started = true;
	m_long_game = false;
	m_head_due = true;
	m_modules_due = false;
	m_repeats_due = false;
	m_now = m_last_repeat = m_last_module_check = 0;
	m_modules_written_count = m_paths_written_count = 0;
	m_cfg_run = 0xFFFFFFFFu;
	m_cfg_ok = false;
	LoadArchives();
}

void CLedgerEncoder::LoadArchives()
{
	if (!m_archives) {
		m_archives = (SArchive*)calloc(kMaxArchives, sizeof(SArchive));
		if (!m_archives)
			return;
		for (uint32_t i = 0; i < kMaxArchives; ++i)
			new (&m_archives[i].table) CArchiveTable();
	}
	if (!m_archives_loaded) {
		m_archives_loaded = true;
		// Keep room for archives that only the engine knows (placeholders).
		char path[520];
		for (uint32_t i = 0; m_archive_count < kMaxArchives - 8 && m_io.Archive(i, path, sizeof(path)); ++i) {
			SArchive& a = m_archives[m_archive_count++];
			strncpy_s(a.path, path, _TRUNCATE);
			// The engine's base: the path without its extension, then a backslash (LocatorAPI.cpp ProcessArchive).
			size_t n = strlen(a.path), dot = n;
			while (dot && a.path[dot - 1] != '.' && a.path[dot - 1] != '\\' && a.path[dot - 1] != '/')
				--dot;
			const size_t stem = dot && a.path[dot - 1] == '.' ? dot - 1 : n;
			if (stem + 1 >= sizeof(a.base))
				a.base_n = 0;
			else {
				for (size_t k = 0; k < stem; ++k)
					a.base[k] = Low(a.path[k]) == '/' ? '\\' : Low(a.path[k]);
				a.base[stem] = '\\';
				a.base[stem + 1] = 0;
				a.base_n = (uint32_t)stem + 1;
			}
			a.vfs = kLedgerNoArchive;
			a.placeholder = false;
			a.size = 0;
			a.mtime = 0;
			if (m_io.Stat(a.path, a.size, a.mtime)) {
				SArchiveFile f(m_io, a.path, a.size);
				a.table.Read(f);
			}
		}
		return;
	}
	// Later takes: the engine read the tables once, but a file that changed on disk since is read again, so the
	// ARCHIVE record describes the file as it is now.
	for (uint32_t i = 0; i < m_archive_count; ++i) {
		SArchive& a = m_archives[i];
		if (a.placeholder)
			continue;
		uint64_t size = 0;
		uint32_t mtime = 0;
		const bool there = m_io.Stat(a.path, size, mtime);
		if (there && size == a.size && mtime == a.mtime && a.table.HashKnown())
			continue;
		a.size = there ? size : 0;
		a.mtime = there ? mtime : 0;
		a.table.Clear();
		if (there) {
			SArchiveFile f(m_io, a.path, a.size);
			a.table.Read(f);
		}
	}
}

void CLedgerEncoder::WriteArchive(uint32_t i, uint64_t t_us, CGroupOut& out)
{
	const SArchive& a = m_archives[i];
	SLedgerArchive v;
	v.index = i;
	v.name = out.Dict(DK_FILE, a.path, strlen(a.path));
	v.size = a.size;
	v.table_hash = a.table.TableHash();
	if (!v.name)
		Lost(out, BT_LEDGER, t_us, LEDGER_ARCHIVE);
	else
		Emit(out, BT_LEDGER, t_us, LEDGER_ARCHIVE, v);
}

void CLedgerEncoder::WriteModules(uint64_t t_us, CGroupOut& out, bool all)
{
	if (all) {
		m_modules_written_count = 0;
		m_modules_cut = false;
	}
	bool whole = true;
	const uint32_t count = m_io.Modules(whole);
	if (!whole && !m_modules_cut) {
		m_modules_cut = true;
		Lost(out, BT_LEDGER, t_us, LEDGER_MODULE);		// nobody knows which one it is
	}
	for (uint32_t i = 0; i < count; ++i) {
		SLedgerModuleInfo m;
		memset(&m, 0, sizeof(m));
		if (!m_io.Module(i, m))
			continue;
		m.name[sizeof(m.name) - 1] = 0;
		const auto known = [](const SSha256* of, uint32_t n, const SSha256& x) {
			for (uint32_t k = 0; of && k < n; ++k)
				if (!memcmp(of[k].b, x.b, sizeof(x.b)))
					return true;
			return false;
		};
		// A module that went away while the list was made stands in this take with all that is known of it. One that never did is told by its name.
		const bool told = known(m_paths_written, m_paths_written_count, m.path);
		if (m.gone && told)
			continue;
		if (!told && m_paths_written && m_paths_written_count < (uint32_t)kModuleSlots)
			m_paths_written[m_paths_written_count++] = m.path;
		const SSha256 key = ModuleKey(m);
		if (known(m_modules_written, m_modules_written_count, key))
			continue;
		if (m_modules_written && m_modules_written_count < (uint32_t)kModuleSlots)
			m_modules_written[m_modules_written_count++] = key;

		const size_t name_n = strlen(m.name);
		SLedgerModule v;
		memset(&v, 0, sizeof(v));
		v.where = m.where > 2 ? 2 : m.where;
		v.renamed = !DictNameOk(DK_MODULE, m.name, name_n);		// the dictionary writes another one then
		v.size = m.size;
		v.link_time = m.link_time;
		memcpy(v.version, m.version, sizeof(v.version));
		if (LedgerModuleWantsHash(m.name, name_n, v.where)) {
			// The hash of a module file is kept for the process: the same file is not read again at every take.
			uint32_t slot;
			memcpy(&slot, key.b, sizeof(slot));
			slot %= kModuleSlots;
			bool found = false;
			for (uint32_t probe = 0; m_module_hashes && probe < (uint32_t)kModuleSlots; ++probe, slot = (slot + 1) % kModuleSlots) {
				if (!m_module_hashes[slot].used)
					break;
				if (!memcmp(m_module_hashes[slot].key.b, key.b, sizeof(key.b))) {
					v.hash = m_module_hashes[slot].hash;
					v.has_hash = found = true;
					break;
				}
			}
			if (!found && m_io.HashModule(i, v.hash)) {
				v.has_hash = true;
				if (m_module_hashes && m_module_hash_count < (uint32_t)kModuleSlots * 7 / 8 && !m_module_hashes[slot].used) {
					m_module_hashes[slot].used = true;
					m_module_hashes[slot].key = key;
					m_module_hashes[slot].hash = v.hash;
					++m_module_hash_count;
				}
			}
		}
		v.name = out.Dict(DK_MODULE, m.name, name_n);
		if (!v.name)
			Lost(out, BT_LEDGER, t_us, LEDGER_MODULE);
		else
			Emit(out, BT_LEDGER, t_us, LEDGER_MODULE, v);
	}
	m_last_module_check = t_us;
}

// The records that open the ledger of a take: archive tables and modules, before the first OPEN.
void CLedgerEncoder::Begin(uint64_t t_us, CGroupOut& out)
{
	if (t_us > m_now)
		m_now = t_us;
	if (m_head_due) {
		m_head_due = false;
		for (uint32_t i = 0; i < m_archive_count; ++i)
			WriteArchive(i, m_now, out);
		m_modules_due = true;
	}
	if (m_modules_due) {
		m_modules_due = false;
		WriteModules(m_now, out, true);
	}
}

CLedgerEncoder::SFile* CLedgerEncoder::FindFile(uint64_t key, bool insert)
{
	if (!m_files)
		return nullptr;
	uint32_t slot = (uint32_t)(key & (kFileSlots - 1));
	for (uint32_t probe = 0; probe < (uint32_t)kFileSlots; ++probe, slot = (slot + 1) & (kFileSlots - 1)) {
		SFile& f = m_files[slot];
		if (f.key == key)
			return &f;
		if (!f.key) {
			if (!insert || m_file_count >= (uint32_t)kFileSlots / 8 * 7)
				return nullptr;
			++m_file_count;
			memset(&f, 0, sizeof(f));
			f.key = key;
			return &f;
		}
	}
	return nullptr;
}

void CLedgerEncoder::FlushRepeat(SFile& f, uint64_t t_us, CGroupOut& out)
{
	if (!f.repeats)
		return;
	SLedgerRepeat v;
	v.ref = f.ref;
	v.count = f.repeats;
	f.repeats = 0;
	Emit(out, BT_LEDGER, t_us, LEDGER_REPEAT, v);
}

void CLedgerEncoder::FlushRepeats(uint64_t t_us, CGroupOut& out)
{
	if (!m_repeats_due || !m_files)
		return;
	m_repeats_due = false;
	for (uint32_t i = 0; i < (uint32_t)kFileSlots; ++i)
		if (m_files[i].repeats)
			FlushRepeat(m_files[i], t_us, out);
}

bool CLedgerEncoder::Hides(const char* name, uint32_t n) const
{
	for (uint32_t i = 0; i < m_archive_count; ++i) {
		const SArchive& a = m_archives[i];
		if (a.placeholder || !a.table.Ok() || !StartsWith(name, n, a.base, a.base_n))
			continue;
		if (a.table.Find(ArchiveNameKey(name + a.base_n, n - a.base_n)))
			return true;
	}
	return false;
}

// Index + 1 of the archive of an entry the engine opened. The engine gives only its own index (vfs); the entry's
// name, place and sizes tell which of the listed archives that is. Two archives may hold an entry alike: gamedata.db0
// and the patch gamedata.dba of the game both have gamemtl.xr, 310494 bytes at 0x894b83, and a process opens it before
// any other file of an archive. Such an entry binds nothing: an index on the wrong archive would stay there and send
// every later file to the wrong bytes. This one open goes to the last of them in the list, because the engine's file table
// keeps the entry of the archive it read last (LocatorAPI.cpp Register, the list is in its order); the index waits for an
// entry that only one archive has.
uint32_t CLedgerEncoder::MapArchive(const SOpen& o, const char* name, CGroupOut& out)
{
	for (uint32_t i = 0; i < m_archive_count; ++i)
		if (m_archives[i].vfs == o.vfs)
			return i + 1;
	uint32_t found = 0, alike = 0;
	for (uint32_t i = 0; i < m_archive_count; ++i) {
		const SArchive& a = m_archives[i];
		if (a.placeholder || a.vfs != kLedgerNoArchive || !a.table.Ok() || !StartsWith(name, o.name_n, a.base, a.base_n))
			continue;
		const CArchiveTable::SItem* e = a.table.Find(ArchiveNameKey(name + a.base_n, o.name_n - a.base_n));
		if (e && e->ptr == o.ptr && e->size_real == o.size_real && e->size_compressed == o.size_compressed) {
			found = i + 1;
			++alike;
		}
	}
	if (alike == 1)
		m_archives[found - 1].vfs = o.vfs;
	if (found)
		return found;
	// Not one of the listed archives: an ARCHIVE record without a table; its entries cannot be re-read.
	if (!m_archives || m_archive_count >= (uint32_t)kMaxArchives)
		return m_archive_count;		// the last placeholder stands for all others
	SArchive& a = m_archives[m_archive_count];
	sprintf_s(a.path, "?vfs%u", o.vfs);
	a.base[0] = 0;
	a.base_n = 0;
	a.size = 0;
	a.mtime = 0;
	a.vfs = o.vfs;
	a.placeholder = true;
	a.table.Clear();
	WriteArchive(m_archive_count, m_now, out);
	return ++m_archive_count;
}

void CLedgerEncoder::Resolve(SOpen& o, const char* name, const SSha256* exact, CGroupOut& out)
{
	Begin(o.t_us, out);
	const uint64_t key = NonZero(ArchiveNameKey(name, o.name_n));
	const uint32_t archive = o.vfs != kLedgerNoArchive ? MapArchive(o, name, out) : 0;
	uint8_t flags = o.flags;
	if (!archive && !o.kind && Hides(name, o.name_n))
		flags |= OPF_HIDES_ARCHIVE;

	SFile* f = FindFile(key, false);
	if (!o.kind && f && f->size == o.size_real && f->stored == o.size_compressed && f->mtime == o.modif && f->vfs == o.vfs &&
		f->ptr == o.ptr && (!exact || (f->has_hash && !memcmp(f->hash, exact->b, sizeof(f->hash))))) {
		// An entry of the start scan is no open of the game: it adds nothing to the count.
		if (!(o.flags & OPF_START_SCAN) && f->repeats != 0xFFFFFFFFu) {
			++f->repeats;
			if (!m_repeats_due)
				m_last_repeat = o.t_us;		// the first count since the last REPEAT records
			m_repeats_due = true;
		}
		return;
	}

	SLedgerOpen v;
	v.ref = o.ref;
	// A name that an archive has, or one of the split tables, is nobody's: no account or PC is looked for in it.
	bool everybodys = archive || (flags & OPF_HIDES_ARCHIVE);
	if (!everybodys && !o.kind) {
		char shown[kMaxTextBytes];
		everybodys = LedgerSplitTable(shown, out.TreatKnownPath(name, o.name_n, shown, sizeof(shown)));
	}
	v.file = out.Dict(DK_FILE, name, o.name_n, everybodys);
	v.cls = o.cls;
	v.flags = flags;
	v.archive = archive;
	v.offset = o.ptr;
	v.size = o.size_real;
	v.stored = o.size_compressed;
	v.mtime = o.modif;
	if (!v.file) {
		Lost(out, BT_LEDGER, o.t_us, LEDGER_OPEN);
		return;
	}
	if (!Emit(out, BT_LEDGER, o.t_us, LEDGER_OPEN, v))
		return;

	if (!f)
		f = FindFile(key, true);
	if (f) {
		FlushRepeat(*f, o.t_us, out);
		f->ref = o.ref;
		f->size = o.size_real;
		f->stored = o.size_compressed;
		f->mtime = o.modif;
		f->vfs = o.vfs;
		f->ptr = o.ptr;
		f->has_hash = exact ? 1 : 0;
		if (exact)
			memcpy(f->hash, exact->b, sizeof(f->hash));
	}
	if (exact) {
		SLedgerHash h;
		h.ref = o.ref;
		h.status = HASH_EXACT;
		h.hash = *exact;
		Emit(out, BT_LEDGER, o.t_us, LEDGER_HASH, h);
	} else if (LedgerHashed(o.cls)) {
		SOpen q = o;
		q.archive = archive;
		q.flags = flags;
		q.done = false;
		q.received = q.length = 0;
		q.due_us = 0;
		q.tries = 0;
		ToReread(q, name, !(flags & OPF_START_SCAN) ? LANE_GAME : archive || (flags & OPF_HIDES_ARCHIVE) ? LANE_KNOWN : LANE_OTHER, out);
	}
}

void CLedgerEncoder::ToReread(const SOpen& o, const char* name, ELane lane, CGroupOut& out)
{
	if (!QPush(m_reread[lane], o, name, o.name_n))
		Lost(out, BT_LEDGER, o.t_us, LEDGER_HASH);
}

bool CLedgerEncoder::HashStored(const char* path, uint32_t offset, uint32_t size, SSha256& out)
{
	if (!m_piece)
		return false;
	// A second pass with the portable code when CNG failed in the middle of the message.
	for (int pass = 0; pass < 2; ++pass) {
		CSha256 portable;
		for (uint32_t at = 0; at < size;) {
			const uint32_t n = size - at < (uint32_t)kRereadPiece ? size - at : (uint32_t)kRereadPiece;
			if (!m_io.ReadAt(path, (uint64_t)offset + at, m_piece, n)) {
				if (!pass)
					m_one.Reset();	// drops the running message
				return false;
			}
			if (pass)
				portable.Update(m_piece, n);
			else
				m_one.Update(m_piece, n);
			at += n;
		}
		if (pass) {
			out = portable.Final();
			return true;
		}
		out = m_one.Final();
		if (m_one.Ok())
			return true;
	}
	return false;
}

// The status of a loose file that was read, by its size and time when it was opened for that.
uint8_t CLedgerEncoder::FileStatus(const SOpen& o, uint64_t size, uint32_t mtime)
{
	// A save written by the game has no time in its OPEN; its size is still compared.
	return size != o.size_real || (!o.kind && (mtime & ~3u) != (o.modif & ~3u)) ? HASH_CHANGED : HASH_REREAD;
}

bool CLedgerEncoder::Reread(const SOpen& o, const char* name, CGroupOut& out, uint32_t& bytes)
{
	const bool last = o.tries >= (uint8_t)kHeldTries;
	SLedgerHash h;
	h.ref = o.ref;
	h.status = HASH_UNREADABLE;
	h.hash = SSha256();
	if (!o.archive) {
		uint64_t size = 0;
		uint32_t mtime = 0;
		const ILedgerIo::EHashFile read = m_io.HashFile(name, kFilePiece, size, mtime, h.hash);
		if (read == ILedgerIo::HF_MORE && size <= (uint32_t)kMaxReread) {
			SOpen q = o;
			q.length = (uint32_t)size;
			ToReread(q, name, LANE_LONG, out);
			return true;
		}
		if (read == ILedgerIo::HF_FAILED && !last && !m_io.Gone(name))
			return false;
		if (read == ILedgerIo::HF_DONE) {
			bytes += (uint32_t)size;
			h.status = FileStatus(o, size, mtime);
		}
	} else {
		const SArchive& a = m_archives[o.archive - 1];
		if (!a.placeholder && a.table.HashKnown() && o.size_real <= (uint32_t)kMaxReread && o.size_compressed <= (uint32_t)kMaxReread) {
			const uint64_t key = EntryKey(a.table.TableHash(), a.size, a.mtime, o.ptr, o.size_real, o.size_compressed);
			uint32_t slot = (uint32_t)(key & (kEntrySlots - 1));
			SEntryHash* free_slot = nullptr;
			for (uint32_t probe = 0; m_entries && probe < (uint32_t)kEntrySlots; ++probe, slot = (slot + 1) & (kEntrySlots - 1)) {
				if (m_entries[slot].key == key) {
					h.status = HASH_CACHED;
					h.hash = m_entries[slot].hash;
					break;
				}
				if (!m_entries[slot].key) {
					free_slot = &m_entries[slot];
					break;
				}
			}
			if (h.status != HASH_CACHED) {
				bool ok, read = true;
				uint8_t* stored = nullptr;
				uint8_t* real = nullptr;
				if (o.size_real == o.size_compressed) {
					// Stored entries are the large ones (level.cform 45.8 MB, stalker_animation.omf 30.3 MB): in pieces
					// through one buffer, so a level load never needs a block of that size in the game's address space.
					ok = read = HashStored(a.path, o.ptr, o.size_real, h.hash);
				} else {
					// Compressed entries are small in this game; the engine's decompressor wants the whole entry.
					stored = (uint8_t*)malloc(o.size_compressed ? o.size_compressed : 1);
					read = !stored || !o.size_compressed || m_io.ReadAt(a.path, o.ptr, stored, o.size_compressed);
					ok = stored && read;
					if (ok) {
						real = (uint8_t*)malloc(o.size_real ? o.size_real : 1);
						ok = real && m_io.Decompress(stored, o.size_compressed, real, o.size_real);
					}
					if (ok) {
						m_one.Update(real, o.size_real);
						h.hash = m_one.Final();
						if (!m_one.Ok())
							h.hash = Sha256(real, o.size_real);
					}
				}
				if (ok) {
					h.status = HASH_REREAD;
					bytes += o.size_compressed;
					if (free_slot && m_entry_count < (uint32_t)kEntrySlots / 8 * 7) {
						free_slot->key = key;
						free_slot->hash = h.hash;
						++m_entry_count;
					}
				}
				free(stored);
				free(real);
				if (!read && !last && !m_io.Gone(a.path))
					return false;
			}
		}
	}
	HashRecord(o, name, h, out);
	return true;
}

// A file that another program holds leaves its list, so that it holds up nobody there.
void CLedgerEncoder::Held(const SOpen& o, const char* name, CGroupOut& out)
{
	SOpen q = o;
	q.received = 0;
	if (!q.tries)
		q.held_us = m_now;
	q.due_us = m_now + ((uint64_t)kHeldUs << q.tries);
	++q.tries;
	ToReread(q, name, LANE_HELD, out);
}

// The held files whose time has come: at least one, then until so many bytes or the time are used up. ending: all of them, whatever
// their time, and one that is still held stays in the list.
void CLedgerEncoder::DrainHeld(CGroupOut& out, uint32_t budget, STime end, bool ending)
{
	SQueue& q = m_reread[LANE_HELD];
	uint32_t bytes = 0;
	for (uint32_t i = q.head; i < q.count; ++i) {
		SOpen& o = q.items[i];
		if (o.done || (!ending && o.due_us > m_now))
			continue;
		if (Reread(o, NameOf(q, o), out, bytes))		// a long one goes to its own list: this one does not move
			o.done = true;
		else if (!ending)
			o.due_us = m_now + ((uint64_t)kHeldUs << o.tries++);
		if (bytes >= budget || std::chrono::steady_clock::now() >= end)
			break;
	}
	QTrim(q);
}

CLedgerEncoder::ELane CLedgerEncoder::LongKind(const SOpen& o)
{
	return !(o.flags & OPF_START_SCAN) ? LANE_GAME : (o.flags & OPF_HIDES_ARCHIVE) ? LANE_KNOWN : LANE_OTHER;
}

// The next piece of a long file: of the one that was begun, else of the shortest of its kind. Those that the game opened and those
// that an archive knows take turns, the game's first; the others come last. So no long file waits for a longer one. kind: only of
// this ELane, also when another one was begun; -1: of any. False: there is none.
bool CLedgerEncoder::RereadPiece(int kind, CGroupOut& out)
{
	SQueue& q = m_reread[LANE_LONG];
	SOpen* o = nullptr;
	SOpen* begun = nullptr;
	const auto rank = [this](const SOpen& x) {
		const ELane k = LongKind(x);
		return k == LANE_OTHER ? 2 : (k == LANE_GAME) == m_long_game ? 1 : 0;
	};
	for (uint32_t i = q.head; i < q.count; ++i) {
		SOpen& x = q.items[i];
		if (x.done)
			continue;
		if (x.received)
			begun = &x;
		if ((kind < 0 || kind == LongKind(x)) && (!o || (rank(x) != rank(*o) ? rank(x) < rank(*o) : x.length < o->length)))
			o = &x;
	}
	if (begun && (kind < 0 || kind == LongKind(*begun)))
		o = begun;
	if (!o)
		return false;
	if (begun && begun != o)
		begun->received = 0;		// HashPiece goes on with one file only: this one begins again
	SLedgerHash h;
	h.ref = o->ref;
	h.status = HASH_UNREADABLE;
	h.hash = SSha256();
	uint64_t size = 0;
	uint32_t mtime = 0;
	const ILedgerIo::EHashFile read = m_io.HashPiece(NameOf(q, *o), !o->received, kFilePiece, size, mtime, h.hash);
	if (read == ILedgerIo::HF_MORE && size <= (uint32_t)kMaxReread) {
		o->received += kFilePiece;
		return true;
	}
	if (read == ILedgerIo::HF_DONE)
		h.status = FileStatus(*o, size, mtime);
	else if (read == ILedgerIo::HF_MORE)
		m_io.HashPieceEnd();			// longer than kMaxReread
	if (read == ILedgerIo::HF_FAILED && o->tries < (uint8_t)kHeldTries && !m_io.Gone(NameOf(q, *o)))
		Held(*o, NameOf(q, *o), out);
	else
		HashRecord(*o, NameOf(q, *o), h, out);
	m_long_game = LongKind(*o) == LANE_GAME;
	o->done = true;
	QTrim(q);
	return true;
}

void CLedgerEncoder::HashRecord(const SOpen& o, const char* name, SLedgerHash h, CGroupOut& out)
{
	if (o.tries && h.status == HASH_REREAD) {
		h.status = HASH_HELD;
		h.held_ms = HeldMs(o);
	}
	Emit(out, BT_LEDGER, m_now > o.t_us ? m_now : o.t_us, LEDGER_HASH, h);
	if (h.status != HASH_UNREADABLE) {
		SFile* f = FindFile(NonZero(ArchiveNameKey(name, o.name_n)), false);
		if (f && f->ref == o.ref) {
			f->has_hash = 1;
			memcpy(f->hash, h.hash.b, sizeof(f->hash));
		}
	}
}

uint32_t CLedgerEncoder::HeldMs(const SOpen& o) const
{
	const uint64_t ms = m_now > o.held_us ? (m_now - o.held_us) / 1000 : 0;
	return ms < 0xFFFFFFFFu ? (uint32_t)ms : 0xFFFFFFFFu;
}

// A copy that will not be complete: the OPEN goes out now, the hash comes from a re-read.
void CLedgerEncoder::Abort(SOpen& o, CGroupOut& out)
{
	if (o.done)
		return;
	o.done = true;
	if (o.hasher >= 0) {
		m_hasher_used[o.hasher] = false;
		o.hasher = -1;
	}
	SOpen copy = o;
	copy.blob = 0;
	Resolve(copy, NameOf(m_wait, o), nullptr, out);
}

uint32_t CLedgerEncoder::Waiting() const
{
	uint32_t n = 0;
	for (uint32_t i = m_wait.head; i < m_wait.count; ++i)
		n += m_wait.items[i].done ? 0 : 1;
	return n;
}

uint32_t CLedgerEncoder::Queued() const
{
	uint32_t n = 0;
	for (const SQueue& q : m_reread)
		for (uint32_t i = q.head; i < q.count; ++i)
			n += q.items[i].done ? 0 : 1;
	return n;
}

CLedgerEncoder::SOpen* CLedgerEncoder::FindWaiting(uint32_t blob)
{
	for (uint32_t i = m_wait.head; i < m_wait.count; ++i)
		if (!m_wait.items[i].done && m_wait.items[i].blob == blob)
			return &m_wait.items[i];
	return nullptr;
}

void CLedgerEncoder::Timeouts(uint64_t t_us, CGroupOut& out)
{
	for (uint32_t i = m_wait.head; i < m_wait.count; ++i) {
		SOpen& o = m_wait.items[i];
		if (!o.done && t_us > o.t_us + (uint64_t)kWaitUs)
			Abort(o, out);
	}
	QTrim(m_wait);
}

// One list, not that of the long files or of the held ones: at least one file, then until so many bytes or the time are used up. Gives the bytes.
uint32_t CLedgerEncoder::Drain(CGroupOut& out, ELane lane, uint32_t budget, STime end)
{
	uint32_t bytes = 0;
	SQueue& q = m_reread[lane];
	while (q.head < q.count) {
		const SOpen copy = q.items[q.head];
		if (!Reread(copy, NameOf(q, copy), out, bytes))
			Held(copy, NameOf(q, copy), out);
		q.items[q.head].done = true;
		QTrim(q);
		if (bytes >= budget || std::chrono::steady_clock::now() >= end)
			break;
	}
	return bytes;
}

void CLedgerEncoder::Config(const SLedgerFactConfig& f, const uint8_t* bytes, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	if (f.run != m_cfg_run) {
		m_cfg_run = f.run;
		m_cfg_seq = 0;
		m_cfg_ok = f.seq == 0;
		m_cfg.Reset();
	}
	if (!m_cfg_ok)
		return;
	if (f.seq != m_cfg_seq) {
		m_cfg_ok = false;
		if (m_config_sink)
			m_config_sink->ConfigEnd(nullptr);
		return;
	}
	++m_cfg_seq;
	m_cfg.Update(bytes, n);
	if (m_config_sink)
		m_config_sink->ConfigPiece(!f.seq, bytes, n, t_us);
	if (!f.last)
		return;
	m_cfg_ok = false;
	SLedgerConfig v;
	v.which = 0;
	v.hash = m_cfg.Final();
	if (m_config_sink)
		m_config_sink->ConfigEnd(m_cfg.Ok() ? &v.hash : nullptr);
	if (m_cfg.Ok())
		Emit(out, BT_LEDGER, t_us, LEDGER_CONFIG, v);
	else
		Lost(out, BT_LEDGER, t_us, LEDGER_CONFIG);
}

void CLedgerEncoder::Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out)
{
	if (!m_started)
		return;
	Begin(t_us, out);
	const uint8_t* const bytes = (const uint8_t*)p;
	switch (ring_type) {
	case LF_OPEN: {
		SLedgerFactOpen f;
		if (n < sizeof(f))
			break;
		memcpy(&f, p, sizeof(f));
		if (f.len[0] > n - sizeof(f) || !f.ref) {
			Lost(out, BT_LEDGER, t_us, LEDGER_OPEN);
			break;
		}
		SOpen o;
		memset(&o, 0, sizeof(o));
		o.t_us = t_us;
		o.ref = f.ref;
		o.blob = f.blob;
		o.vfs = f.vfs;
		o.ptr = f.ptr;
		o.size_real = f.size_real;
		o.size_compressed = f.size_compressed;
		o.modif = f.modif;
		o.cls = f.cls > FC_CONSOLE ? (uint8_t)FC_OTHER : f.cls;
		o.flags = f.flags;
		o.hasher = -1;
		o.name_n = f.len[0];
		const char* name = (const char*)bytes + sizeof(f);
		if (!o.blob || !QPush(m_wait, o, name, o.name_n)) {
			o.blob = 0;
			Resolve(o, name, nullptr, out);
		}
		break;
	}
	case LF_ABORT: {
		SLedgerFactAbort f;
		if (n < sizeof(f))
			break;
		memcpy(&f, p, sizeof(f));
		if (SOpen* w = FindWaiting(f.blob))
			Abort(*w, out);
		QTrim(m_wait);
		break;
	}
	case LF_SAVE: {
		SLedgerFactSave f;
		if (n < sizeof(f))
			break;
		memcpy(&f, p, sizeof(f));
		if (f.len[0] > n - sizeof(f) || !f.ref) {
			Lost(out, BT_EVT, t_us, EVT_SAVE_WRITTEN);
			break;
		}
		const char* name = (const char*)bytes + sizeof(f);
		SEvtSaveWritten e;
		e.save = out.Dict(DK_SAVE, name, f.len[0]);
		e.raw = f.raw;
		e.stored = f.stored;
		e.open_ref = f.ref;
		if (e.save)
			Emit(out, BT_EVT, t_us, EVT_SAVE_WRITTEN, e);
		else
			Lost(out, BT_EVT, t_us, EVT_SAVE_WRITTEN);
		SOpen o;
		memset(&o, 0, sizeof(o));
		o.t_us = t_us;
		o.ref = f.ref;
		o.blob = f.blob;
		o.vfs = kLedgerNoArchive;
		o.size_real = o.size_compressed = f.stored > 0xFFFFFFFBu ? 0xFFFFFFFFu : f.stored + 4;
		o.raw = f.raw;
		o.cls = FC_SAVE;
		o.flags = OPF_WRITTEN;
		o.kind = 1;
		o.hasher = -1;
		o.name_n = f.len[0];
		if (!o.blob || !QPush(m_wait, o, name, o.name_n)) {
			o.blob = 0;
			Resolve(o, name, nullptr, out);
		}
		break;
	}
	case LF_CONFIG: {
		SLedgerFactConfig f;
		if (n < sizeof(f))
			break;
		memcpy(&f, p, sizeof(f));
		Config(f, bytes + sizeof(f), n - (uint32_t)sizeof(f), t_us, out);
		break;
	}
	default:
		out.Put(BT_LEDGER, t_us, 0, nullptr, SIZE_MAX);
		break;
	}
}

void CLedgerEncoder::Blob(uint32_t open_ref, const void* bytes, uint32_t n, bool last, CGroupOut& out)
{
	if (!m_started)
		return;
	SOpen* const w = FindWaiting(open_ref);
	if (!w)
		return;
	SOpen& o = *w;
	if (n > o.size_real - o.received) {		// more bytes than the file has: not what the hook sends
		Abort(o, out);
		QTrim(m_wait);
		return;
	}
	SSha256 h;
	if (last && !o.received) {
		m_one.Update(bytes, n);
		h = m_one.Final();
		if (!m_one.Ok())
			h = Sha256(bytes, n);
	} else {
		if (o.hasher < 0) {
			for (int i = 0; i < kHashers && o.hasher < 0; ++i)
				if (m_hasher && !m_hasher_used[i]) {
					m_hasher_used[i] = true;
					o.hasher = (int8_t)i;
					m_hasher[i].Reset();
				}
			if (o.hasher < 0) {
				Abort(o, out);
				QTrim(m_wait);
				return;
			}
		}
		m_hasher[o.hasher].Update(bytes, n);
		o.received += n;
		if (!last)
			return;
		h = m_hasher[o.hasher].Final();
		const bool ok = m_hasher[o.hasher].Ok();
		m_hasher_used[o.hasher] = false;
		o.hasher = -1;
		if (!ok) {
			Abort(o, out);
			QTrim(m_wait);
			return;
		}
	}
	o.done = true;
	SOpen copy = o;
	Resolve(copy, NameOf(m_wait, o), &h, out);
	QTrim(m_wait);
}

void CLedgerEncoder::Key(uint64_t, CGroupOut&)
{
	// LEDGER carries no state (E.6).
}

void CLedgerEncoder::Epoch(uint32_t, CGroupOut&)
{
	// The module list again at every epoch (F.2: take start and every KERNEL:start).
	if (m_started)
		m_modules_due = true;
}

void CLedgerEncoder::Idle(uint64_t t_us, CGroupOut& out)
{
	if (!m_started)
		return;
	Begin(t_us, out);
	Timeouts(t_us, out);
	// Half of the bytes and of the time each for what the game opened and for what an archive knows. What they leave goes to all in this
	// order, and one of the others is read in every call.
	const auto now = [] { return std::chrono::steady_clock::now(); };
	const std::chrono::milliseconds half(kRereadMs / 2);
	const STime end = now() + 2 * half;
	uint32_t bytes = Drain(out, LANE_GAME, m_budget / 2, now() + half);
	bytes += Drain(out, LANE_KNOWN, m_budget / 2, now() + half);
	for (ELane lane : { LANE_GAME, LANE_KNOWN })
		if (bytes < m_budget && now() < end)
			bytes += Drain(out, lane, m_budget - bytes, end);
	const STime held = now() + std::chrono::milliseconds(kHeldMs);
	DrainHeld(out, m_budget / 4, held < end ? held : end, false);
	Drain(out, LANE_OTHER, bytes < m_budget ? m_budget - bytes : 0, end);
	// One piece in every call, so that neither the long files nor the others wait for the end of the other list.
	RereadPiece(-1, out);
	if (m_repeats_due && t_us >= m_last_repeat + (uint64_t)kRepeatUs)
		FlushRepeats(t_us, out);
}

// The module check (60 s) runs behind a written seal, never between a due seal and its writing (D.3): the walk over the
// module list may take a while, and a late seal is a gap in the file.
void CLedgerEncoder::AfterSeal(uint64_t t_us, CGroupOut& out)
{
	if (!m_started)
		return;
	if (t_us >= m_last_module_check + (uint64_t)kModuleCheckUs) {
		if (m_modules_written)				// else it is not known which ones are new
			WriteModules(t_us, out, false);
		m_last_module_check = t_us;
	}
}

void CLedgerEncoder::TakeEnd(CGroupOut& out)
{
	if (!m_started)
		return;
	Begin(m_now, out);
	for (uint32_t i = m_wait.head; i < m_wait.count; ++i)
		Abort(m_wait.items[i], out);
	m_wait.head = m_wait.count = m_wait.text_n = 0;
	// The same shares as in Idle, with the long files of each kind behind the others of it.
	const STime start = std::chrono::steady_clock::now(), end = start + std::chrono::milliseconds(kRereadEndMs);
	const auto share = [&](ELane lane, STime until) {
		if (std::chrono::steady_clock::now() < until)
			Drain(out, lane, 0xFFFFFFFFu, until);
		while (std::chrono::steady_clock::now() < until && RereadPiece(lane, out)) {}
	};
	share(LANE_GAME, start + std::chrono::milliseconds(kRereadEndMs / 2));
	share(LANE_KNOWN, end);
	share(LANE_GAME, end);
	share(LANE_OTHER, end);
	// A program that holds a file only as long as nobody asks for it gives it back within milliseconds.
	for (int i = 0; i < (int)kHeldEndLooks && m_reread[LANE_HELD].count && std::chrono::steady_clock::now() < end; ++i) {
		if (i)
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		DrainHeld(out, 0xFFFFFFFFu, end, true);
		while (std::chrono::steady_clock::now() < end && RereadPiece(-1, out)) {}
	}
	for (SQueue& q : m_reread) {
		for (; q.head < q.count; ++q.head) {
			const SOpen& o = q.items[q.head];
			if (o.done)
				continue;
			if (&q == &m_reread[LANE_HELD]) {
				// Known, and no lost record: the group may have a list of the modules too, and a count says nothing of what is missing.
				SLedgerHash h;
				memset(&h, 0, sizeof(h));
				h.ref = o.ref;
				h.status = HASH_STILL_HELD;
				h.held_ms = HeldMs(o);
				Emit(out, BT_LEDGER, m_now, LEDGER_HASH, h);
			} else
				Lost(out, BT_LEDGER, m_now, LEDGER_HASH);
		}
		QTrim(q);
	}
	m_io.HashPieceEnd();
	m_repeats_due = true;
	FlushRepeats(m_now, out);
	m_started = false;
}

// The one call that comes at every end of a take, also when the file cannot be written any more. No keys here, but the handle of the long file.
void CLedgerEncoder::Wipe()
{
	m_io.HashPieceEnd();
	SQueue& q = m_reread[LANE_LONG];
	for (uint32_t i = q.head; i < q.count; ++i)
		q.items[i].received = 0;		// it would have to begin again
}

}	// namespace srmd
