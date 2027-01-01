// See SrmWriter.h.

#include "SrmWriter.h"
#include "SrmTakeFiles.h"
#include "../format/SrmIndex.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <intrin.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "winmm.lib")

namespace srmd {

namespace {

const uint64_t kGroupUs = 1000000;
// A key group is due every 4 s. Groups can be shorter than a second (epoch, snapshot), so the group nearest to
// the 4 s becomes the key group.
const uint64_t kKeyDueUs = 4000000 - kGroupUs / 2;
const uint64_t kDiskCheckUs = 10 * 1000000ull;
// A take that the size limit never ends (an idle main menu writes about 15 MB per hour) rolls over before its INDEX
// could pass the 4 MiB of a stored block: 262 144 groups give about 3.5 MiB deflated.
const uint64_t kRollOverUs = 48ull * 3600 * 1000000;
const uint32_t kRollOverGroups = 200000;
const uint64_t kDiskSyncUs = 15 * 1000000ull;
const uint32_t kCycleMs = 50;
const uint32_t kLateMs = 500;
const uint32_t kWatchMs = 100;
const uint64_t kSleepGapUs = 1000000;
const uint32_t kStopMs = 3000;
const uint32_t kStopFlushMs = CGroupOut::kMaxHoldMs + CGroupOut::kHoldStepMs;		// and for every flush that is queued

const size_t kMaxBody = kSplitRaw;
const size_t kFraming = 10 + 1 + 5;
const size_t kScratch = kSplitRaw + kMaxBody + kFraming;
const size_t kChunk = 1 << 20;
// A flood of facts closes the group early, so that a group stays small; inside one call of an encoder it may grow.
const size_t kGroupSoft = 4 << 20;
const size_t kGroupHard = 32 << 20;
// What the open group may hold in front of a flush of the sealed stream.
const size_t kFlushBeside = 512 << 10;
// Finished groups that the disk did not take.
const size_t kPendingMax = 32 << 20;
const size_t kPendingKeep = 1 << 20;

const uint32_t kMaxDictText = 16 << 20;

size_t VuSize(uint64_t v)
{
	size_t n = 1;
	while (v >>= 7)
		++n;
	return n;
}

uint32_t AddCapped(uint32_t a, uint32_t b) { return b > 0xFFFFFFFFu - a ? 0xFFFFFFFFu : a + b; }

class CLock
{
public:
	explicit CLock(SRWLOCK& lock) : m_lock(lock), m_priority(WriterHurry()) { AcquireSRWLockExclusive(&m_lock); }
	~CLock()
	{
		ReleaseSRWLockExclusive(&m_lock);
		WriterCalm(m_priority);
	}
private:
	CLock(const CLock&);
	CLock& operator=(const CLock&);
	SRWLOCK& m_lock;
	int m_priority;
};

// ---------------------------------------------------------------------------------------------
// Dictionary hash
// ---------------------------------------------------------------------------------------------

uint32_t HashOf(uint8_t kind, const char* s, size_t n)
{
	uint32_t h = (2166136261u ^ kind) * 16777619u;
	for (size_t i = 0; i < n; ++i)
		h = (h ^ (uint8_t)s[i]) * 16777619u;
	return h ^ h >> 15;
}

}	// namespace

// ---------------------------------------------------------------------------------------------
// CGroupOut
// ---------------------------------------------------------------------------------------------

struct CGroupOut::SRec
{
	SRec* next;
	uint32_t n;
	uint8_t type;
	bool fresh;			// the first record of a block
	uint64_t t_us;
	const uint8_t* Body() const { return (const uint8_t*)(this + 1); }
};

struct CGroupOut::SChunk
{
	SChunk* next;
	size_t used;
	uint64_t data[kChunk / 8];
};

// The grammar of a group, E.2.
static const uint8_t kOrder[] = { BT_DICT, BT_LEDGER, BT_EVT, BT_INPUT, BT_FRAME, BT_ACTOR, BT_CAM, BT_WORLD, BT_ENV, BT_FX,
	BT_UI2D, BT_SND, BT_SEALED };

CGroupOut::CGroupOut() : m_names(), m_start(0), m_frequency(1), m_take_id(), m_head_hash(), m_now(0), m_open_t(0), m_epoch(0), m_frame_time_global(0), m_have_frame_time(false), m_chunks(nullptr),
	m_chunk(nullptr), m_bytes(0), m_framed(0), m_blocks(0), m_closing(false), m_lost(0), m_refused(0), m_hold(0), m_scratch(nullptr), m_next_stream(0),
	m_next(nullptr), m_entries(nullptr), m_entry_count(0), m_entry_room(0), m_text(nullptr), m_text_size(0), m_text_room(0),
	m_table(nullptr), m_table_size(0)
{
	static_assert(sizeof(kOrder) == kStreams, "one list per stream");
	memset(m_stream, 0, sizeof(m_stream));
}

CGroupOut::~CGroupOut()
{
	FreeChunks(0);
	free(m_scratch);
	free(m_entries);
	free(m_text);
	free(m_table);
}

int CGroupOut::StreamOf(uint8_t block_type)
{
	for (int i = 0; i < kStreams; ++i) {
		if (kOrder[i] == block_type)
			return i;
	}
	return -1;
}

void CGroupOut::FreeChunks(int keep)
{
	SChunk** at = &m_chunks;
	for (; *at && keep; --keep)
		at = &(*at)->next;
	SChunk* c = *at;
	*at = nullptr;
	while (c) {
		SChunk* const next = c->next;
		free(c);
		c = next;
	}
}

bool CGroupOut::TakeStart(const SPrivacyNames& names, uint64_t qpc_start, uint64_t qpc_frequency, const uint8_t* take_id,
	const SSha256* head_hash)
{
	memset(m_take_id, 0, sizeof(m_take_id));
	if (take_id)
		memcpy(m_take_id, take_id, sizeof(m_take_id));
	m_head_hash = head_hash ? *head_hash : SSha256();
	m_names = names;
	m_names.user[sizeof(m_names.user) - 1] = m_names.computer[sizeof(m_names.computer) - 1] = 0;
	m_names.app_data_root[sizeof(m_names.app_data_root) - 1] = m_names.fs_root[sizeof(m_names.fs_root) - 1] = 0;
	m_start = qpc_start;
	m_frequency = qpc_frequency ? qpc_frequency : 1;
	m_now = m_open_t = 0;
	m_frame_time_global = 0;
	m_have_frame_time = false;
	m_lost = m_refused = 0;
	m_entry_count = m_text_size = 0;
	if (!m_scratch)
		m_scratch = (uint8_t*)malloc(kScratch);
	if (!m_table && !GrowTable())
		return false;
	memset(m_table, 0, m_table_size * sizeof(*m_table));
	Open(0);
	return m_scratch != nullptr;
}

void CGroupOut::Open(uint32_t epoch)
{
	m_epoch = epoch;
	m_open_t = m_now;
	for (int i = 0; i < kStreams; ++i) {
		m_stream[i].first = m_stream[i].last = nullptr;
		m_stream[i].size = 0;
		m_stream[i].fresh = true;
		m_stream[i].any = false;
	}
	// A quiet second needs one part; the rest of a busy one goes back.
	FreeChunks(2);
	for (SChunk* c = m_chunks; c; c = c->next)
		c->used = 0;
	m_chunk = m_chunks;
	m_bytes = m_framed = m_blocks = 0;
	m_closing = false;
	m_next_stream = 0;
	m_next = nullptr;
}

void CGroupOut::Now(uint64_t t_us)
{
	if (t_us > m_now)
		m_now = t_us;
}

uint64_t TakeTimeUs(uint64_t qpc, uint64_t start, uint64_t frequency)
{
	if (qpc <= start)
		return 0;
	const uint64_t ticks = qpc - start;
	const uint64_t seconds = ticks / frequency;
	if (seconds >= 0x7FFFFFFFFFFFFFFFull / 1000000)
		return 0x7FFFFFFFFFFFFFFFull;
	return seconds * 1000000 + ticks % frequency * 1000000 / frequency;
}

uint64_t CGroupOut::TimeUs(uint64_t qpc) const { return TakeTimeUs(qpc, m_start, m_frequency); }

void* CGroupOut::Room(size_t n)
{
	n = (n + 7) & ~(size_t)7;
	if (n > kChunk || m_bytes + n > kGroupHard + (m_closing ? 4096 : 0))
		return nullptr;
	if (!m_chunk || m_chunk->used + n > kChunk) {
		SChunk* next = m_chunk ? m_chunk->next : m_chunks;
		if (!next) {
			next = (SChunk*)malloc(sizeof(SChunk));
			if (!next)
				return nullptr;
			next->next = nullptr;
			next->used = 0;
			if (m_chunk)
				m_chunk->next = next;
			else
				m_chunks = next;
		}
		m_chunk = next;
	}
	void* const p = (uint8_t*)m_chunk->data + m_chunk->used;
	m_chunk->used += n;
	m_bytes += n;
	return p;
}

bool CGroupOut::Append(int stream, uint64_t t_us, uint8_t rec_type, const void* body, size_t n)
{
	SStream& s = m_stream[stream];
	SRec* const r = n <= kMaxBody ? (SRec*)Room(sizeof(SRec) + n) : nullptr;
	if (!r)
		return false;
	if (t_us > m_now)
		t_us = m_now;
	const uint64_t last = s.last ? s.last->t_us : m_open_t;
	if (t_us < last)
		t_us = last;
	r->next = nullptr;
	r->n = (uint32_t)n;
	r->type = rec_type;
	r->fresh = s.fresh;
	r->t_us = t_us;
	if (n)
		memcpy(r + 1, body, n);
	const size_t size = VuSize(s.fresh ? 0 : t_us - last) + 1 + VuSize(n) + n;
	if (s.fresh) {
		s.size = 0;
		++m_blocks;
	}
	s.size += size;
	m_framed += size;
	if (s.last)
		s.last->next = r;
	else
		s.first = r;
	s.last = r;
	s.fresh = s.size >= kSplitRaw;
	return true;
}

bool CGroupOut::Put(uint8_t block_type, uint64_t t_us, uint8_t rec_type, const void* body, size_t n)
{
	const int stream = StreamOf(block_type);
	if (stream >= 0 && !(block_type == BT_DICT && rec_type == DICT_ENTRY) && Append(stream, t_us, rec_type, body, n))
		return true;
	m_lost = AddCapped(m_lost, 1);
	return false;
}

bool CGroupOut::BlockStart(uint8_t block_type) const
{
	const int stream = StreamOf(block_type);
	return stream < 0 || m_stream[stream].fresh;
}

bool CGroupOut::GrowTable()
{
	const uint32_t size = m_table_size ? m_table_size * 2 : 8192;
	uint32_t* const table = (uint32_t*)calloc(size, sizeof(*table));
	if (!table)
		return false;
	for (uint32_t i = 0; i < m_entry_count; ++i) {
		const SEntry& e = m_entries[i];
		uint32_t k = HashOf(e.kind, m_text + e.offset, e.length) & (size - 1);
		while (table[k])
			k = (k + 1) & (size - 1);
		table[k] = i + 1;
	}
	free(m_table);
	m_table = table;
	m_table_size = size;
	return true;
}

uint32_t CGroupOut::Dict(uint8_t kind, const char* s, size_t n, bool everybodys)
{
	// Without memory for a larger table the old one goes on until it is nearly full, and every call tries again. A free
	// place always has to be left: the search below ends at one.
	if (m_entry_count * 2 > m_table_size)
		GrowTable();
	char text[kMaxTextBytes];
	size_t length = 0;
	bool renamed = false;
	bool good = m_table != nullptr;
	if (good && kind == DK_FILE && everybodys)
		length = TreatKnownPath(s, n, text, sizeof(text));
	else
		good = good && TreatByKind(m_names, kind, s, n, text, length, &renamed);
	if (good && renamed)
		m_refused = AddCapped(m_refused, 1);
	uint32_t slot = 0;
	if (good) {
		slot = HashOf(kind, text, length) & (m_table_size - 1);
		for (; m_table[slot]; slot = (slot + 1) & (m_table_size - 1)) {
			const SEntry& e = m_entries[m_table[slot] - 1];
			if (e.kind == kind && e.length == length && !memcmp(m_text + e.offset, text, length))
				return m_table[slot];
		}
		good = m_entry_count < kMaxDictId && m_text_size + length <= kMaxDictText && m_entry_count * 8ull < m_table_size * 7ull;
	}
	if (good && m_entry_count == m_entry_room) {
		const uint32_t room = m_entry_room ? m_entry_room * 2 : 4096;
		SEntry* const p = (SEntry*)realloc(m_entries, room * sizeof(SEntry));
		good = p != nullptr;
		if (p) {
			m_entries = p;
			m_entry_room = room;
		}
	}
	if (good && m_text_size + length > m_text_room) {
		const uint32_t room = m_text_room ? m_text_room * 2 : 128 << 10;
		char* const p = (char*)realloc(m_text, room);
		good = p != nullptr;
		if (p) {
			m_text = p;
			m_text_room = room;
		}
	}
	if (good) {
		SDictEntry e;
		e.id = m_entry_count + 1;
		e.kind = kind;
		e.s = text;
		e.n = (uint32_t)length;
		uint8_t body[kMaxTextBytes + 16];
		const size_t size = Encode(e, body, sizeof(body));
		// The id exists only when its record does: a reader must never meet a hole.
		good = size && Append(StreamOf(BT_DICT), m_now, DICT_ENTRY, body, size);
	}
	if (!good) {
		m_refused = AddCapped(m_refused, 1);
		return 0;
	}
	SEntry& e = m_entries[m_entry_count++];
	e.offset = m_text_size;
	e.length = (uint16_t)length;
	e.kind = kind;
	memcpy(m_text + m_text_size, text, length);
	m_text_size += (uint32_t)length;
	m_table[slot] = m_entry_count;
	return m_entry_count;
}

bool CGroupOut::Text(uint32_t dict_id, const char*& s, uint32_t& n) const
{
	if (!dict_id || dict_id > m_entry_count)
		return false;
	s = m_text + m_entries[dict_id - 1].offset;
	n = m_entries[dict_id - 1].length;
	return true;
}

// The clock is the real one, also in a test with another clock: it is work that shall not be seen, and that takes real time.
void CGroupOut::HoldSeal(uint32_t ms)
{
	LARGE_INTEGER now, frequency;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&frequency);
	m_hold = (uint64_t)now.QuadPart + (uint64_t)frequency.QuadPart / 1000 * (ms < kMaxHoldMs ? ms : (uint32_t)kMaxHoldMs);
}

uint64_t CGroupOut::HoldLeftUs() const
{
	LARGE_INTEGER now, frequency;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&frequency);
	const uint64_t at = (uint64_t)now.QuadPart, second = (uint64_t)frequency.QuadPart;
	return at >= m_hold ? 0 : ((m_hold - at) * 1000000 + second - 1) / second;		// rounded up: 0 only when it is over
}

void CGroupOut::HoldStep()
{
	LARGE_INTEGER now, frequency;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&frequency);
	const uint64_t at = (uint64_t)now.QuadPart, step = (uint64_t)frequency.QuadPart / 1000 * kHoldStepMs;
	if (m_hold && at > m_hold)
		m_hold += ((at - m_hold - 1) / step + 1) * step;
}

uint32_t CGroupOut::TakeLost()
{
	const uint32_t n = m_lost;
	m_lost = 0;
	return n;
}

uint32_t CGroupOut::TakeRefused()
{
	const uint32_t n = m_refused;
	m_refused = 0;
	return n;
}

bool CGroupOut::Block(SGroupBlock& out)
{
	while (!m_next) {
		if (m_next_stream == kStreams)
			return false;
		m_next = m_stream[m_next_stream++].first;
	}
	SStream& s = m_stream[m_next_stream - 1];
	out.type = kOrder[m_next_stream - 1];
	out.cont = s.any;
	out.gap = false;
	out.t_us = m_next->t_us;
	s.any = true;
	CRecordWriter w;
	w.Begin(m_scratch, kScratch, out.t_us);
	do {
		w.Put(m_next->t_us, m_next->type, m_next->Body(), m_next->n);
		if (out.type == BT_EVT && m_next->type == EVT_GAP)
			out.gap = true;
		m_next = m_next->next;
	} while (m_next && !m_next->fresh);
	out.payload = m_scratch;
	out.size = w.Size();
	out.records = w.Count();
	return true;
}

// ---------------------------------------------------------------------------------------------
// What the threads share
// ---------------------------------------------------------------------------------------------

namespace {

enum { kEvents = 16 };
enum { RC_DECISION = RT_CONTROL + 1, RC_EPOCH, RC_KEY };

class CWriter;

struct SShared
{
	SRWLOCK lock;
	CWriter* writer;			// null: not started
	DWORD thread_id;
	SWriterStatus status;
	uint64_t last_drain;		// QPC
	uint32_t ends_queued;		// TA_END decisions that the writer has not carried out yet
	uint32_t flushes_queued;	// these and the snapshots
	SWriterLimits limits;
	SWriterEvent events[kEvents];
	uint32_t event_first, event_count;
};

// The limits are the defaults of section J.
SShared g = { SRWLOCK_INIT, nullptr, 0, {}, 0, 0, 0, { 3, 8192ull << 20, 1024ull << 20, 4096ull << 20, 10 } };

ISrmStreamEncoder* g_encoder[256];		// by the high byte of the ring type
SPrivacyNames g_names;
SWriterTest g_test;
void (*g_release_key)(SPrivateKey& out);	// not the key itself: nothing holds it between two signatures
char g_certificate[4096];
uint32_t g_certificate_bytes;
bool g_release;
HANDLE g_wake;							// lives as long as the process: a push may still hold it after WriterStop

void Post(int kind, const wchar_t* path = L"", bool closed = false)
{
	CLock hold(g.lock);
	if (g.event_count == kEvents) {		// nobody asks: the newest are worth more
		g.event_first = (g.event_first + 1) % kEvents;
		--g.event_count;
	}
	SWriterEvent& e = g.events[(g.event_first + g.event_count++) % kEvents];
	e.kind = kind;
	e.closed = closed;
	_snwprintf_s(e.path, _TRUNCATE, L"%ls", path);
}

uint32_t LastError()
{
	const DWORD e = GetLastError();
	return e ? e : ERROR_GEN_FAILURE;
}

STakeDate DateOf(const SYSTEMTIME& t)
{
	const STakeDate d = { t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond };
	return d;
}

STakeDate LocalNow()
{
	SYSTEMTIME t;
	GetLocalTime(&t);
	return DateOf(t);
}

STakeDate DateOf(uint64_t filetime, int32_t bias_min)
{
	const uint64_t local = filetime - (uint64_t)((int64_t)bias_min * 600000000);
	const FILETIME f = { (DWORD)local, (DWORD)(local >> 32) };
	SYSTEMTIME t;
	return FileTimeToSystemTime(&f, &t) ? DateOf(t) : STakeDate();
}

uint32_t Seconds(uint64_t us)
{
	const uint64_t s = us / 1000000;
	return s < 0x7FFFFFFF ? (uint32_t)s : 0x7FFFFFFF;
}

// ---------------------------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------------------------

// Finished blocks wait here until the disk has taken them. The blocks of a group and its seal go out in one write, so a
// file ends behind a seal whenever the process dies outside of that write, and a write that failed can be tried again
// with the same bytes: no key ever signs two seals.
struct SBlockBuffer : ISrmByteSink
{
	uint8_t* p;
	size_t n, cap;
	uint64_t base;			// file offset of the first byte

	SBlockBuffer() : p(nullptr), n(0), cap(0), base(0) {}
	~SBlockBuffer() { free(p); }
	SBlockBuffer(const SBlockBuffer&) = delete;
	SBlockBuffer& operator=(const SBlockBuffer&) = delete;

	bool Reserve(size_t more)
	{
		if (cap - n >= more)
			return true;
		size_t room = cap ? cap : 256 << 10;
		while (room - n < more) {
			if (room > (size_t)128 << 20)
				return false;
			room *= 2;
		}
		uint8_t* const q = (uint8_t*)realloc(p, room);
		if (!q)
			return false;
		p = q;
		cap = room;
		return true;
	}
	virtual bool Write(const void* from, size_t count)
	{
		if (!Reserve(count))
			return false;
		memcpy(p + n, from, count);
		n += count;
		return true;
	}
	virtual uint64_t Tell() const { return base + n; }
	void Empty(uint64_t at)
	{
		n = 0;
		base = at;
		if (cap > kPendingKeep) {
			free(p);
			p = nullptr;
			cap = 0;
		}
	}
};

bool WriteAll(HANDLE file, const void* p, size_t n)
{
	if (g_test.write) {
		if (g_test.write(file, p, (uint32_t)n))
			return true;
		SetLastError(ERROR_DISK_FULL);
		return false;
	}
	DWORD written = 0;
	if (!WriteFile(file, p, (DWORD)n, &written, nullptr))
		return false;
	if (written == n)
		return true;
	SetLastError(ERROR_DISK_FULL);
	return false;
}

bool SeekTo(HANDLE file, uint64_t offset)
{
	LARGE_INTEGER at;
	at.QuadPart = (LONGLONG)offset;
	return SetFilePointerEx(file, at, nullptr, FILE_BEGIN) != 0;
}

HANDLE OpenForReading(const wchar_t* path)
{
	// The running file is written through another handle, and it may be renamed or deleted meanwhile.
	return CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
}

struct SFileSource : ISrmByteSource
{
	HANDLE h;

	explicit SFileSource(const wchar_t* path) : h(OpenForReading(path)) {}
	~SFileSource() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
	SFileSource(const SFileSource&) = delete;
	SFileSource& operator=(const SFileSource&) = delete;

	virtual bool ReadAt(uint64_t offset, void* p, size_t n)
	{
		DWORD got = 0;
		return h != INVALID_HANDLE_VALUE && SeekTo(h, offset) && ReadFile(h, p, (DWORD)n, &got, nullptr) && got == n;
	}
	virtual uint64_t Size() const
	{
		LARGE_INTEGER size;
		return h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &size) ? (uint64_t)size.QuadPart : 0;
	}
};

bool BlockAt(ISrmByteSource& in, uint64_t offset, SBlockRef& b)
{
	uint8_t header[kBlockHeaderSize];
	memset(&b, 0, sizeof(b));
	b.offset = offset;
	return in.ReadAt(offset, header, sizeof(header)) && DecodeBlockHeader(header, b.h);
}

// The text of a dictionary entry. Looks into the first blocks only: the first level of a take stands there.
void ReadDictText(ISrmByteSource& in, CBlockScanner& scan, const CIndexView& index, uint32_t id, char (&out)[64])
{
	CInflater z;
	for (uint32_t i = 0; i < index.Dicts() && i < 4096; ++i) {
		uint64_t offset;
		SBlockRef b;
		if (!index.Dict(i, offset) || !BlockAt(in, offset, b) || b.h.type != BT_DICT)
			return;
		uint8_t* const p = (uint8_t*)malloc(b.h.raw + 1);
		if (!p)
			return;
		CRecordReader r;
		r.Begin(p, scan.Payload(b, z, p, b.h.raw) ? b.h.raw : 0, 0);
		uint64_t t;
		uint8_t type;
		const uint8_t* body;
		size_t n;
		bool found = false;
		while (!found && r.Next(t, type, body, n)) {
			SDictEntry e;
			if (type != DICT_ENTRY || !Decode(body, n, e) || e.id != id)
				continue;
			const size_t length = e.n < sizeof(out) - 1 ? e.n : sizeof(out) - 1;
			memcpy(out, e.s, length);
			out[length] = 0;
			found = true;
		}
		free(p);
		if (found)
			return;
	}
}

// The facts of a take in a file. False: it has no readable INDEX (a take that was cut off); 'started' is set all the same
// when the HEAD can be read.
bool ReadFacts(const wchar_t* path, STakeFileFacts& out, bool want_level)
{
	memset(&out, 0, sizeof(out));
	SFileSource in(path);
	CBlockScanner scan;
	SPrologue prologue;
	SBlockRef b;
	if (!scan.Open(in, prologue))
		return false;
	if (scan.Next(b) == SCAN_BLOCK && b.h.type == BT_HEAD) {
		uint8_t* const head = (uint8_t*)malloc(kMaxHead);
		CHeadReader tags;
		const uint8_t* p;
		size_t n;
		SHeadClock clock;
		if (head && scan.Stored(b, head, kMaxHead) && tags.Open(head, b.h.stored) && tags.Find(HT_CLOCK, p, n) && Decode(p, n, clock))
			out.started = DateOf(clock.utc_filetime, clock.bias_min);
		free(head);
	}
	uint8_t trailer[kTrailerSize];
	uint64_t offset;
	const uint64_t size = in.Size();
	if (size < kTrailerSize || !in.ReadAt(size - kTrailerSize, trailer, sizeof(trailer)) || !DecodeTrailer(trailer, offset))
		return false;
	if (!BlockAt(in, offset, b) || b.h.type != BT_INDEX)
		return false;
	uint8_t* const p = (uint8_t*)malloc(b.h.raw + 1);
	CInflater z;
	CIndexView index;
	SIndexSummary sum = SIndexSummary();
	const bool good = p && scan.Payload(b, z, p, b.h.raw) && index.Open(p, b.h.raw) && index.Summary(sum);
	if (good) {
		out.run_finished = (sum.run_state & TFS_FINISHED) != 0;
		out.has_run = sum.run_rta_us || (sum.run_state & (TFS_RUNNING | TFS_FINISHED));
		out.run_s = Seconds(sum.run_rta_us);
		SIndexMark m;
		for (uint32_t i = 0; i < index.Marks(); ++i) {
			if (!index.Mark(i, m))
				continue;
			out.has_run = out.has_run || m.kind == MARK_RUN_START || m.kind == MARK_FINISH;
			out.run_finished = out.run_finished || m.kind == MARK_FINISH;
		}
		if (want_level && sum.first_level)
			ReadDictText(in, scan, index, sum.first_level, out.level);
	}
	free(p);
	return good;
}

// ---------------------------------------------------------------------------------------------
// Copy thread
// ---------------------------------------------------------------------------------------------

struct SCopyJob
{
	SCopyJob* next;
	HANDLE from;			// opened by the writer: the running file may have another name when its turn comes
	uint64_t bytes;			// of the running file
	uint64_t min_free;
	uint8_t* tail;			// INDEX, END and TRAILER
	size_t tail_bytes;
	STakeDate started;
	SDemoBaseName name;
};

void FreeJob(SCopyJob* job)
{
	if (!job)
		return;
	if (job->from != INVALID_HANDLE_VALUE)
		CloseHandle(job->from);
	free(job->tail);
	free(job);
}

// Copies snapshots, one after the other, on a thread that lives as long as there is one to copy.
class CCopier
{
public:
	SRWLOCK files;		// a finished copy must not be pruned before it has moved to demos

	CCopier() : m_jobs(nullptr), m_thread(nullptr), m_running(false), m_cancel(false)
	{
		InitializeSRWLock(&files);
		InitializeSRWLock(&m_lock);
	}

	void Folder(const CTakeFiles& f) { m_files = f; }

	// The job belongs to the copier afterwards, unless the result is false.
	bool Add(SCopyJob* job)
	{
		CLock hold(m_lock);
		job->next = nullptr;
		SCopyJob** at = &m_jobs;
		while (*at)
			at = &(*at)->next;
		*at = job;
		if (m_running)
			return true;
		if (m_thread)
			CloseHandle(m_thread);		// it found no job and touches nothing any more
		m_thread = CreateThread(nullptr, 0, Proc, this, CREATE_SUSPENDED, nullptr);
		if (!m_thread) {
			*at = nullptr;
			return false;
		}
		SetThreadPriority(m_thread, THREAD_PRIORITY_BELOW_NORMAL);
		m_running = true;
		ResumeThread(m_thread);
		return true;
	}

	bool Busy()
	{
		CLock hold(m_lock);
		return m_running;
	}

	// After the writer thread has ended. False: still running. The half copy stays in _unsaved then, as *.copy,
	// which no list of takes knows and the next take deletes; the take itself is there as well.
	bool Stop(uint32_t timeout_ms)
	{
		if (!m_thread)
			return true;
		const uint32_t last = timeout_ms < 200 ? timeout_ms : 200;		// for a copy to notice the cancel
		if (WaitForSingleObject(m_thread, timeout_ms - last) != WAIT_OBJECT_0) {
			m_cancel = true;
			if (WaitForSingleObject(m_thread, last) != WAIT_OBJECT_0)
				return false;
		}
		CloseHandle(m_thread);
		m_thread = nullptr;
		return true;
	}

private:
	static DWORD WINAPI Proc(void* p)
	{
		((CCopier*)p)->Run();
		return 0;
	}

	void Run()
	{
		for (;;) {
			SCopyJob* job;
			{
				CLock hold(m_lock);
				job = m_jobs;
				if (!job) {
					m_running = false;
					return;
				}
				m_jobs = job->next;
			}
			SDemoPath saved;
			wchar_t name[kDemoBaseMax];
			_snwprintf_s(name, _TRUNCATE, L"%hs", job->name.s);
			if (Copy(*job, saved))
				Post(WE_SAVED, saved.s, true);
			else
				Post(WE_SAVE_FAILED, name);
			FreeJob(job);
		}
	}

	bool Copy(const SCopyJob& job, SDemoPath& saved)
	{
		uint64_t room = 0;
		const bool known = g_test.free_space ? g_test.free_space(room) : !m_files.FreeSpace(room);
		if (known && room < job.bytes + job.tail_bytes + job.min_free)
			return false;
		// It grows in _unsaved under a name that is not one of a take, so a crash leaves no half file among the demos.
		SDemoFileName name;
		void* out;
		if (m_files.CreateCopy(job.started, name, out))
			return false;
		const DWORD part = 1 << 20;
		uint8_t* const buffer = (uint8_t*)malloc(part);
		bool good = buffer != nullptr;
		for (uint64_t left = job.bytes; good && left;) {
			const DWORD n = left < part ? (DWORD)left : part;
			DWORD got = 0;
			good = !m_cancel && ReadFile(job.from, buffer, n, &got, nullptr) && got == n && WriteAll(out, buffer, n);
			left -= n;
		}
		good = good && WriteAll(out, job.tail, job.tail_bytes) && FlushFileBuffers(out);
		free(buffer);
		CLock hold(files);
		CloseHandle(out);
		good = good && !m_files.MoveToDemos(name.s, job.name, saved);
		if (!good)
			m_files.DeleteHeld(name.s);
		return good;
	}

	SRWLOCK m_lock;
	SCopyJob* m_jobs;
	HANDLE m_thread;
	bool m_running;
	volatile bool m_cancel;
	CTakeFiles m_files;
};

// The payload of RC_DECISION; the bytes of the head follow.
struct SDecision
{
	STakeDecision d;
	uint64_t blob_head;		// the bytes of files before this position belong to the time before the decision
	SPrologue prologue;
	uint32_t head_bytes;	// 0: no next take
	char name[kDemoBaseMax];
};

struct SHeld { SDemoFileName name; STakeFileFacts facts; };

// ---------------------------------------------------------------------------------------------
// The writer
// ---------------------------------------------------------------------------------------------

class CWriter
{
public:
	HANDLE thread, ready;
	HANDLE watch, watch_end;		// the watcher, see Watch
	HANDLE disk, disk_go, disk_idle;	// the thread that waits for the disk, see SyncDisk
	volatile bool started, stop;
	volatile bool failing;		// WriterFatal runs
	volatile LONG sync_wanted, sync_done;
	CRITICAL_SECTION cycle;			// held while a thread runs Cycle
	CCopier copier;

	CWriter() : thread(nullptr), ready(nullptr), watch(nullptr), watch_end(nullptr), disk(nullptr), disk_go(nullptr), disk_idle(nullptr),
		started(false), stop(false), failing(false), sync_wanted(0), sync_done(0),
		m_file(INVALID_HANDLE_VALUE), m_open(false), m_broken(false), m_take(), m_blocks(m_buffer, m_deflate), m_held(nullptr),
		m_held_count(0), m_held_room(0), m_old(false), m_old_closed(false), m_old_name(), m_error(0), m_ends_done(0), m_flushes_done(0), m_key_group(false), m_key_wanted(false), m_after_seal(false),
		m_last_chain(), m_pub_seals(0), m_pub_bytes(0), m_pub_chain(), m_prev(), m_tsc(0), m_tsc_qpc(0), m_frequency(0), m_have_clock(false), m_gap_qpc(0), m_gap_unbiased(0),
		m_swapped((LONG64)RingStamp()), m_late_ticks(0)
	{
		InitializeCriticalSection(&cycle);
		LARGE_INTEGER f;
		QueryPerformanceFrequency(&f);
		m_late_ticks = (uint64_t)f.QuadPart * kLateMs / 1000;
	}

	~CWriter()
	{
		StopHelpers();
		DeleteCriticalSection(&cycle);
		if (thread)
			CloseHandle(thread);
		if (ready)
			CloseHandle(ready);
		free(m_held);
	}

	CWriter(const CWriter&) = delete;
	CWriter& operator=(const CWriter&) = delete;

	bool Folder(const wchar_t* demos)
	{
		const uint32_t e = m_files.Init(demos);
		copier.Folder(m_files);
		return !e;
	}

	static DWORD WINAPI Proc(void* p)
	{
		((CWriter*)p)->Run();
		return 0;
	}

	// Before the writer thread, so that a slow start is watched too.
	bool StartHelpers()
	{
		watch_end = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		disk_go = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		disk_idle = CreateEventW(nullptr, TRUE, TRUE, nullptr);
		if (!watch_end || !disk_go || !disk_idle)
			return false;
		watch = CreateThread(nullptr, 64 << 10, WatchProc, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
		disk = CreateThread(nullptr, 64 << 10, DiskProc, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
		if (watch) {
			SetThreadPriority(watch, THREAD_PRIORITY_TIME_CRITICAL);
			DWORD_PTR process, system;
			if (GetProcessAffinityMask(GetCurrentProcess(), &process, &system) && (process & ~(DWORD_PTR)1))
				SetThreadAffinityMask(watch, process & ~(DWORD_PTR)1);
		}
		if (disk)
			SetThreadPriority(disk, THREAD_PRIORITY_HIGHEST);
		return watch && disk;
	}

	// The writer has ended or never ran, so no file is open and the disk thread is idle.
	void StopHelpers()
	{
		if (watch_end)
			SetEvent(watch_end);
		HANDLE* const all[5] = { &watch, &disk, &watch_end, &disk_go, &disk_idle };
		for (int i = 0; i < 5; ++i) {
			if (i < 2 && *all[i])
				WaitForSingleObject(*all[i], INFINITE);
			if (*all[i])
				CloseHandle(*all[i]);
			*all[i] = nullptr;
		}
	}

	// Everything that is in the ring goes into the group, and a second after the last seal into the file.
	void Cycle()
	{
		const uint64_t limit = BlobHead();		// before the swap: the facts about these bytes are in the batch
		const uint64_t now = RingStamp();		// before it too: what is pushed later is hardly ever stamped earlier
		SRingBatch batch;
		RingSwap(batch);
		InterlockedExchange64(&m_swapped, (LONG64)now);
		SRingRecord r;
		const uint8_t* p;
		while (RingNext(batch, r, p))
			Fact(r, p);
		Blobs(limit);
		if (m_open) {
			m_out.Now(m_out.TimeUs(now));
			for (int i = 1; i < 256 && !m_broken; ++i) {
				if (g_encoder[i])
					g_encoder[i]->Idle(m_out.Now(), m_out);
			}
			if (m_out.Now() - m_take.sealed_us >= kGroupUs) {
				CloseGroup();
				OpenGroup();
			}
			if (m_after_seal) {
				m_after_seal = false;
				for (int i = 1; i < 256 && !m_broken; ++i) {
					if (g_encoder[i])
						g_encoder[i]->AfterSeal(m_out.Now(), m_out);
				}
			}
			FlushUnlessBusy();		// what is left from before
			Limits();
		}
		Publish(now);
	}

	// From the thread that fails. 'terminating': the process ends after this call. Then the next private key of the
	// ratchet is destroyed behind the fatal seal, so that a memory dump of the crash holds no key that could go on with
	// the take, and the take writes nothing more.
	void FatalCycle(bool terminating)
	{
		Cycle();
		if (!m_open)
			return;
		CloseGroup();
		OpenGroup();
		Flush();
		FlushFileBuffers(m_file);
		if (terminating) {
			m_key.Destroy();
			WipeKeys();
			m_broken = true;
		}
	}

	// The writer thread itself fails, perhaps in the middle of a cycle: nothing more can be written.
	void FatalOwnThread(bool terminating)
	{
		if (m_open)
			FlushFileBuffers(m_file);
		if (terminating)
			FatalKeys();
	}

	// The keys without a cycle. The caller is the writer thread, or holds 'cycle'.
	void FatalKeys()
	{
		WipeKeysNow();
		m_broken = true;
		m_key.Destroy();		// the last, because it needs the heap
	}

	// For any thread, whatever the writer does.
	static void WipeKeysNow()
	{
		for (int i = 1; i < 256; ++i) {
			if (g_encoder[i])
				g_encoder[i]->WipeNow();
		}
	}

private:
	static DWORD WINAPI WatchProc(void* p)
	{
		((CWriter*)p)->Watch();
		return 0;
	}

	// On a busy machine a thread below normal may get no processor for seconds, and the next seal comes too late for the
	// verifier (X16). It cannot raise itself then, and the threads of the game cannot do it for it: in a long frame they
	// push nothing, and a push that raises the writer may lose its own processor inside the ring lock. So a thread of the
	// highest priority looks ten times a second whether the ring has waited too long, and raises the writer (D.3): after
	// 500 ms to normal, after one second above it, because programs that read files are put above normal by Windows for a
	// moment, again and again. It asks every time, since a lock of the writer may put the old priority back (WriterCalm).
	// The writer lowers itself when it has emptied the ring. It never runs on the processor of the main thread, unless the
	// process is bound to one; then it takes the rest of a late cycle from it, because a late seal costs the player more.
	// (It cannot tell a writer without a processor from one in a long cycle, a re-read of a large file for example.)
	// It runs on the processors of the writer, not on that of the main thread.
	// No lock here: whoever holds one may be the thread that gets no processor.
	void Watch()
	{
		while (WaitForSingleObject(watch_end, kWatchMs) == WAIT_TIMEOUT) {
			const uint64_t now = RingStamp(), swapped = (uint64_t)InterlockedCompareExchange64(&m_swapped, 0, 0);
			const uint64_t waited = now > swapped ? now - swapped : 0;
			if (thread && (stop || waited > m_late_ticks))
				SetThreadPriority(thread, waited > 2 * m_late_ticks ? THREAD_PRIORITY_HIGHEST : THREAD_PRIORITY_NORMAL);
		}
	}

	static DWORD WINAPI DiskProc(void* p)
	{
		((CWriter*)p)->SyncDisk();
		return 0;
	}

	// FlushFileBuffers can wait for seconds when other programs keep the disk busy, and the next seal would wait with it.
	// So this thread does it. Every write to the same file would wait too: until it is done the writer keeps its sealed
	// groups in memory. A crash loses no more than it did when the writer itself stood still.
	void SyncDisk()
	{
		const HANDLE on[2] = { watch_end, disk_go };
		while (WaitForMultipleObjects(2, on, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
			if (g_test.sync_disk)
				g_test.sync_disk(m_file);
			else
				FlushFileBuffers(m_file);
			SetEvent(disk_idle);
		}
	}

	// Windows is asked, because the watcher may have raised the writer, also after it had caught up.
	static void Lower()
	{
		if (GetThreadPriority(GetCurrentThread()) != THREAD_PRIORITY_BELOW_NORMAL)
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
	}

	void Run()
	{
		started = Prepare();
		SetEvent(ready);
		if (!started)
			return;
		Lower();		// not before this: the game waits for Prepare
		for (;;) {
			WaitForSingleObject(g_wake, WaitMs());
			const bool last = stop;
			if (last)
				WriterHurry();		// the cycle before may have lowered it after WriterStop
			const LONG sync = sync_wanted;
			EnterCriticalSection(&cycle);
			Cycle();
			if (last && m_open) {
				// A stop without an END: the file ends behind a seal, like that of a process that died.
				TakeEnd();
				CloseGroup();
				CloseFile();
				WipeKeys();
				Hold(STakeRun());
				Publish(RingStamp());
			}
			LeaveCriticalSection(&cycle);
			if (!last)
				Lower();
			sync_done = sync;
			if (last)
				return;
		}
	}

	bool Prepare()
	{
		typedef HRESULT(WINAPI* FnDescribe)(HANDLE, PCWSTR);
		const FnDescribe describe = (FnDescribe)(void*)GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetThreadDescription");
		if (describe)
			describe(GetCurrentThread(), L"SRM demo writer");
		// The main thread of the game is bound to processor 0.
		DWORD_PTR process, system;
		if (GetProcessAffinityMask(GetCurrentProcess(), &process, &system) && (process & ~(DWORD_PTR)1))
			SetThreadAffinityMask(GetCurrentThread(), process & ~(DWORD_PTR)1);
		LARGE_INTEGER q;
		if (!m_deflate.Init(6) || !m_buffer.Reserve(64 << 10) || !RingOpen(g_wake))
			return false;
		QueryPerformanceCounter(&q);
		m_tsc_qpc = (uint64_t)q.QuadPart;
		m_tsc = __rdtsc();
		InterlockedExchange64(&m_swapped, (LONG64)RingStamp());
		Rescan();
		Publish(RingStamp());
		return true;
	}

	DWORD WaitMs() const
	{
		if (!m_open)
			return kCycleMs;
		// So that a group ends one second after the one before and not up to a cycle later.
		const uint64_t now = m_out.TimeUs(RingStamp()), due = m_take.sealed_us + kGroupUs;
		if (now >= due)
			return 0;
		const uint64_t ms = (due - now + 999) / 1000;
		return ms < kCycleMs ? (DWORD)ms : (DWORD)kCycleMs;
	}

	// ----- facts

	void Fact(const SRingRecord& r, const uint8_t* p)
	{
		if (m_open)
			m_out.Now(m_out.TimeUs(r.qpc));
		if (r.type < RT_CONTROL + 0x100) {
			Control(r, p);
			return;
		}
		if (!m_open)
			return;
		ISrmStreamEncoder* const e = g_encoder[r.type >> 8];
		if (m_broken || !e) {
			m_take.lost = AddCapped(m_take.lost, 1);
			return;
		}
		e->Fact(r.type, m_out.Now(), p, r.len, m_out);
		TooLarge();
	}

	void TooLarge()
	{
		if (m_out.Bytes() < kGroupSoft)
			return;
		CloseGroup();
		OpenGroup();
	}

	void Control(const SRingRecord& r, const uint8_t* p)
	{
		switch (r.type) {
		case RT_DROPPED: {
			uint32_t n;
			memcpy(&n, p, sizeof(n));
			if (m_open)
				m_take.lost = AddCapped(m_take.lost, n);
			break;
		}
		case RC_DECISION: {
			SDecision c;
			memcpy(&c, p, sizeof(c));
			Decide(c, p + sizeof(c));
			break;
		}
		case RC_EPOCH:
			if (!m_open)
				break;
			CloseGroup();
			++m_take.epoch;
			OpenGroup(true);
			break;
		case RC_KEY:
			m_key_wanted = true;
			break;
		}
	}

	// Hands the bytes of files to the ledger up to a position. Without a take they belong to nobody.
	void Blobs(uint64_t limit)
	{
		uint32_t ref, n;
		const uint8_t* p;
		bool last;
		while (BlobFront(limit, ref, p, n, last)) {
			if (m_open && !m_broken && g_encoder[RT_LEDGER >> 8]) {
				g_encoder[RT_LEDGER >> 8]->Blob(ref, p, n, last, m_out);
				TooLarge();
			}
			BlobPop();
		}
	}

	// ----- decisions

	void Decide(const SDecision& c, const uint8_t* head)
	{
		const uint32_t a = c.d.actions;
		bool ended = false, closed = false;
		if (a & TA_END) {
			const bool linked = (a & TA_START) && c.head_bytes && (c.d.end_reason == TER_TIMER || c.d.end_reason == TER_SIZE);
			if (m_open) {
				Blobs(c.blob_head);
				closed = End(c.d, linked ? c.prologue.take_id : nullptr);
				ended = true;
			}
			++m_ends_done;
			++m_flushes_done;
		}
		if ((a & TA_SAVE_ENDED) && ended) {
			// This take and no other one, and only with its END (D.6).
			const SHeld* const h = closed ? Find(m_take.name.s) : nullptr;
			if (h)
				Move(h->name, h->facts, c.name);
			else
				Post(WE_SAVE_FAILED, m_take.name.s);
		}
		if (a & TA_START) {
			Prune();
			Blobs(c.blob_head);
			Start(c, head);
		}
		if (a & TA_SNAPSHOT) {
			Snapshot(c);
			++m_flushes_done;
		}
		if (a & TA_MOVE_HELD)
			SaveHeld(c.name);
		if (a & TA_MOVE_OLD)
			OldTake(c.name, false);
		if (a & TA_DELETE_HELD)
			DeleteHeld();
		if (a & TA_DELETE_OLD)
			OldTake(nullptr, true);
		if (a & TA_NOTHING_TO_SAVE)
			Post(WE_NOTHING_TO_SAVE);
	}

	void Start(const SDecision& c, const uint8_t* head)
	{
		if (m_open)
			return;				// two starts without an end: the take runs on
		m_take = STake();
		m_take.prologue = c.prologue;
		m_take.started = LocalNow();
		m_take.blob_refused = BlobRefused();
		m_take.epoch_first = true;
		m_broken = false;
		m_after_seal = false;
		m_last_chain = SSha256();
		m_pub_seals = 0;
		m_pub_bytes = 0;
		m_pub_chain = SSha256();

		uint8_t* const buffer = (uint8_t*)malloc(kMaxHead);
		size_t n = 0;
		SHeadClock clock = SHeadClock();
		void* file = nullptr;
		uint32_t error = 0;
		if (!buffer)
			error = ERROR_NOT_ENOUGH_MEMORY;
		else if (!m_key.Generate())
			error = ERROR_ENCRYPTION_FAILED;
		else if (!(n = Head(head, c.head_bytes, c.prologue, buffer, clock)))
			error = ERROR_INVALID_DATA;
		else {
			const SSha256 head_hash = Sha256(buffer, n);
			if (!m_out.TakeStart(g_names, clock.qpc, clock.qpc_frequency, c.prologue.take_id, &head_hash))
				error = ERROR_NOT_ENOUGH_MEMORY;
			else
				error = m_files.CreateRunning(m_take.started, m_take.name, file);
		}
		if (error) {
			free(buffer);
			m_key.Destroy();
			WipeKeys();
			m_error = error;
			Post(WE_WRITE_ERROR);
			return;
		}
		m_file = (HANDLE)file;
		m_open = true;
		m_take.disk_sync_us = kDiskSyncUs;
		m_index.Reset();
		m_index.Frequency(clock.qpc_frequency);
		m_frequency = clock.qpc_frequency;
		m_have_clock = false;
		m_buffer.Empty(0);
		if (!m_blocks.Begin(c.prologue) || !m_blocks.Put(BT_HEAD, 1, 0, 0, 0, 0, buffer, n, false))
			Broken(ERROR_NOT_ENOUGH_MEMORY);
		free(buffer);
		Flush();
		uint64_t clocks[8];
		bool unused = false;
		Sample(clocks, unused);
		SleepGap(clocks);		// only the start of the comparison
		for (int i = 1; i < 256; ++i) {
			if (g_encoder[i])
				g_encoder[i]->TakeStart(m_out);
		}
		if (m_broken)
			WipeKeys();
		Keys();
	}

	// The tags of the recorder and those that only the writer knows. 0: something is wrong with them.
	size_t Head(const uint8_t* head, size_t n, const SPrologue& prologue, uint8_t* out, SHeadClock& clock) const
	{
		CHeadReader tags;
		const uint8_t* p;
		size_t length;
		if (!n || !tags.Open(head, n) || !tags.Find(HT_CLOCK, p, length) || !Decode(p, length, clock))
			return 0;
		uint8_t prev[64];
		const size_t prev_size = Encode(m_prev, prev, sizeof(prev));
		CHeadWriter w;
		w.Begin(out, kMaxHead);
		for (uint16_t tag = 1; tag < HT_SIGNATURE; ++tag) {
			if (tag == HT_KEY0)
				w.Bin(tag, m_key.Public().xy, sizeof(m_key.Public().xy));
			else if (tag == HT_PREV)
				w.Bin(tag, prev, prev_size);
			else if (tag == HT_CERTIFICATE) {
				if (g_release)
					w.Text(tag, g_certificate, g_certificate_bytes);
			}
			else if (tags.Find(tag, p, length))
				w.Bin(tag, p, length);
		}
		if (g_release) {
			const uint8_t none[64] = {};
			w.Bin(HT_SIGNATURE, none, sizeof(none));
			uint8_t bytes[kPrologueSize];
			EncodePrologue(prologue, bytes);
			SPrivateKey secret;
			g_release_key(secret);
			CSigningKey key;
			SSignature sig;
			const bool imported = key.Import(secret);
			SecureWipe(&secret, sizeof(secret));
			if (!w.Ok() || !imported || !key.Sign(TakeDigest(bytes, out, w.Size()), sig))
				return 0;
			memcpy(out + w.Size() - sizeof(sig.rs), sig.rs, sizeof(sig.rs));
		}
		return w.Ok() ? w.Size() : 0;
	}

	// The keys of the encoders. Those of the ratchet are m_key's.
	static void WipeKeys()
	{
		for (int i = 1; i < 256; ++i) {
			if (g_encoder[i])
				g_encoder[i]->Wipe();
		}
	}

	// A flush of the sealed stream is up to 3 MiB long, and the group must stay below the 4 MiB that a torn write may have.
	void FlushRoom()
	{
		if (!g_encoder[RT_SEALED >> 8] || m_out.Bytes() <= kFlushBeside)
			return;
		CloseGroup();
		OpenGroup();
	}

	void TakeEnd()
	{
		FlushRoom();
		for (int i = 1; i < 256 && !m_broken; ++i) {
			if (g_encoder[i])
				g_encoder[i]->TakeEnd(m_out);
		}
		WaitHold();
	}

	// CGroupOut::HoldSeal. The thread that reports a fatal error waits for the end of this cycle, or runs it itself.
	void WaitHold()
	{
		m_out.HoldStep();
		while (!m_out.HoldOver() && !failing && !g_test.no_hold)
			Sleep(2);
		m_out.HoldDone();
	}

	// False: the file has no END.
	bool End(const STakeDecision& d, const uint8_t* next_take)
	{
		TakeEnd();
		CloseGroup();
		const bool ended = !m_broken && Tail(m_blocks, m_buffer, d.end_reason, next_take);
		m_key.Destroy();
		WipeKeys();
		const bool closed = CloseFile() && ended;
		// Without its END a file keeps the name that says so.
		if (closed) {
			const uint32_t e = m_files.MarkClosed(m_take.name);
			if (e)
				m_error = e;
		}
		memcpy(m_prev.take_id, m_take.prologue.take_id, sizeof(m_prev.take_id));
		m_prev.chain = closed ? m_blocks.Chain().Head() : SSha256();
		Hold(d.run);
		return closed;
	}

	// False: the disk did not take the last bytes.
	bool CloseFile()
	{
		const bool good = Flush();
		for (int tries = 20; m_take.torn && tries; --tries) {
			Sleep(10);
			Cut();
		}
		if (good)
			FlushFileBuffers(m_file);
		CloseHandle(m_file);
		m_file = INVALID_HANDLE_VALUE;
		m_open = false;
		m_buffer.Empty(0);
		return good;
	}

	// INDEX, END and TRAILER behind the last seal. False: none of them is in the buffer.
	bool Tail(CBlockWriter& blocks, SBlockBuffer& buffer, uint8_t reason, const uint8_t* next_take) const
	{
		const size_t at = buffer.n;
		if (TryTail(blocks, buffer, reason, next_take))
			return true;
		buffer.n = at;
		return false;
	}

	bool TryTail(CBlockWriter& blocks, SBlockBuffer& buffer, uint8_t reason, const uint8_t* next_take) const
	{
		// A reader takes any reason from 1 to 255 (E.11); this writer writes only those it knows.
		if (reason < TER_STOP || reason > TER_TAS_SESSION)
			return false;
		SEndPayload end = SEndPayload();
		end.raw_bytes = blocks.RawBytes();
		end.t_us = m_take.sealed_us;
		const uint64_t offset = buffer.Tell();
		const size_t at = buffer.n + kBlockHeaderSize;
		const size_t cap = m_index.Bound();
		uint8_t* const index = (uint8_t*)malloc(cap);
		const size_t n = index ? m_index.Finish(index, cap) : 0;
		const bool good = n && buffer.Reserve(n + 2 * kBlockHeaderSize + kEndSize + kTrailerSize) &&
			blocks.Put(BT_INDEX, 1, 0, m_take.epoch, end.t_us, 0, index, n, true);
		free(index);
		if (!good)
			return false;
		end.index_hash = Sha256(buffer.p + at, buffer.n - at);
		end.chain = blocks.Chain().Head();
		end.reason = reason;
		end.seq = blocks.NextSeq();
		end.seals = m_take.seals;
		end.dropped = m_take.dropped;
		end.features = m_take.features;
		if (next_take)
			memcpy(end.next_take, next_take, sizeof(end.next_take));
		end.epoch = m_take.epoch;
		uint8_t payload[kEndSize], trailer[kTrailerSize];
		EncodeTrailer(offset, trailer);
		return Encode(end, payload, sizeof(payload)) == kEndSize && m_key.Sign(EndDigest(m_take.prologue.take_id, payload), end.sig) &&
			Encode(end, payload, sizeof(payload)) == kEndSize &&
			blocks.Put(BT_END, 1, 0, m_take.epoch, end.t_us, 0, payload, kEndSize, false) && buffer.Write(trailer, sizeof(trailer));
	}

	void Snapshot(const SDecision& c)
	{
		if (!m_open) {
			Post(WE_NOTHING_TO_SAVE);
			return;
		}
		Blobs(c.blob_head);
		FlushRoom();
		for (int i = 1; i < 256 && !m_broken; ++i) {
			if (g_encoder[i])
				g_encoder[i]->Snapshot(m_out);
		}
		WaitHold();
		CloseGroup();
		if (!TrySnapshot(c))
			Post(WE_SAVE_FAILED, m_take.name.s);
		OpenGroup();
	}

	bool TrySnapshot(const SDecision& c)
	{
		if (m_broken || !Flush())
			return false;
		SBlockBuffer tail;
		tail.base = m_buffer.Tell();
		CBlockWriter blocks(tail, m_deflate);
		blocks.Resume(m_blocks.NextSeq(), m_blocks.Chain(), m_blocks.RawBytes());
		SDemoPath path;
		if (!Tail(blocks, tail, TER_SNAPSHOT, nullptr) || m_files.UnsavedPath(m_take.name.s, path))
			return false;
		SCopyJob* const job = (SCopyJob*)calloc(1, sizeof(SCopyJob));
		if (!job)
			return false;
		job->from = OpenForReading(path.s);
		if (job->from == INVALID_HANDLE_VALUE) {
			FreeJob(job);
			return false;
		}
		job->bytes = tail.base;
		job->tail = tail.p;
		job->tail_bytes = tail.n;
		tail.p = nullptr;
		job->started = m_take.started;
		job->min_free = Wanted().min_free_bytes;
		SavedDemoName(c.name, Facts(c.d.run), job->name);
		if (copier.Add(job))
			return true;
		FreeJob(job);
		return false;
	}

	// ----- groups

	void Keys()
	{
		m_key_group = true;
		m_key_wanted = false;
		m_take.key_us = m_out.Now();
		for (int i = 1; i < 256 && !m_broken; ++i) {
			if (g_encoder[i])
				g_encoder[i]->Key(m_out.Now(), m_out);
		}
	}

	void OpenGroup(bool epoch_start = false)
	{
		m_out.Open(m_take.epoch);
		m_take.epoch_first = epoch_start;
		m_key_group = false;
		for (int i = 1; i < 256 && epoch_start && !m_broken; ++i) {
			if (g_encoder[i])
				g_encoder[i]->Epoch(m_take.epoch, m_out);
		}
		if (epoch_start || m_key_wanted || m_out.Now() - m_take.key_us >= kKeyDueUs)
			Keys();
	}

	template <class T> void PutEvt(uint8_t type, const T& v)
	{
		uint8_t body[32];
		m_out.Put(BT_EVT, m_out.Now(), type, body, Encode(v, body, sizeof(body)));
	}

	void Note(uint8_t kind, uint32_t count)
	{
		const SEvtNote v = { kind, count };
		if (count)
			PutEvt(EVT_NOTE, v);
	}

	// Ends the group with a seal. Everything is made in memory and handed to the disk in one piece.
	void CloseGroup()
	{
		const size_t before = m_buffer.n;
		if (!m_broken && !TryCloseGroup()) {
			m_buffer.n = before;		// no half group
			Broken(ERROR_NOT_ENOUGH_MEMORY);
		}
		if (m_broken)
			m_take.sealed_us = m_out.Now();
		else
			FlushUnlessBusy();
	}

	bool TryCloseGroup()
	{
		SSealPayload seal = SSealPayload();
		bool preempted = false;
		Sample(seal.clock, preempted);
		SleepGap(seal.clock);

		m_out.Closing();
		// The writer's own records come last: in a key group the STATE has to be the first one of the block.
		const uint32_t refused = BlobRefused();
		Note(NOTE_BLOB_FULL, refused - m_take.blob_refused);
		m_take.blob_refused = refused;
		Note(NOTE_DICT_FULL, m_out.TakeRefused());
		const uint32_t dropped = AddCapped(m_take.lost, m_out.TakeLost());
		m_take.lost = 0;
		m_take.dropped = AddCapped(m_take.dropped, dropped);
		if (dropped) {
			const SEvtGap v = { dropped };
			PutEvt(EVT_GAP, v);
		}

		// What can fail comes first.
		CSigningKey next;
		if (!m_buffer.Reserve(m_out.Bound() + kBlockHeaderSize + kSealSize) || !next.Generate())
			return false;

		bool loading = m_take.loading;
		uint64_t loading_from = 0;
		SGroupBlock b;
		while (m_out.Block(b)) {
			uint8_t flags = 0;
			if (b.cont)
				flags |= BF_CONT;
			else if (m_key_group && IsState(b.type))
				flags |= BF_KEY;
			if (b.gap)
				flags |= BF_GAP;
			if (m_take.epoch_first)
				flags |= BF_EPOCH_FIRST;
			const uint64_t offset = m_buffer.Tell();
			const uint32_t seq = m_blocks.NextSeq();
			if (!m_blocks.Put(b.type, 1, flags, m_take.epoch, b.t_us, b.records, b.payload, b.size, b.type != BT_SEALED))	// what is encrypted does not deflate
				return false;
			m_index.Block(b.type, flags, seq, m_take.epoch, b.t_us, offset);
			if (b.type != BT_EVT && b.type != BT_FRAME)
				continue;
			CRecordReader r;
			r.Begin(b.payload, b.size, b.t_us);
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t n;
			while (r.Next(t, type, body, n)) {
				m_index.Record(b.type, t, type, body, n, true);
				if (b.type == BT_EVT)
					WatchEvt(t, type, body, n, loading_from);
				else if (type == FRAME_LOADSTEP)
					loading = true;
				else
					WatchFrame(t, type, body, n, loading_from);
				loading = loading || m_take.loading;
			}
		}

		seal.index = m_take.seals;
		seal.seq = m_blocks.NextSeq();
		seal.blocks = seal.seq - m_take.after_seal;
		seal.chain = m_blocks.Chain().Head();
		seal.t_us = m_out.Now();
		seal.flags = (dropped ? SEF_DROPPED : 0) | (loading ? SEF_LOADING : 0) | (preempted ? SEF_PREEMPTED : 0) |
			(m_key_group ? SEF_KEY_GROUP : 0);
		seal.dropped = dropped;
		seal.next_key = next.Public();
		seal.epoch = m_take.epoch;
		uint8_t payload[kSealSize];
		const uint64_t offset = m_buffer.Tell();
		if (Encode(seal, payload, sizeof(payload)) != kSealSize || !m_key.Sign(SealDigest(m_take.prologue.take_id, payload), seal.sig) ||
			Encode(seal, payload, sizeof(payload)) != kSealSize ||
			!m_blocks.Put(BT_SEAL, 1, 0, m_take.epoch, seal.t_us, 0, payload, kSealSize, false))
			return false;
		m_index.Block(BT_SEAL, 0, seal.seq, m_take.epoch, seal.t_us, offset);
		m_key = static_cast<CSigningKey&&>(next);		// from here on nobody can sign this group again
		m_last_chain = seal.chain;
		m_take.after_seal = seal.seq + 1;
		m_take.sealed_us = seal.t_us;
		++m_take.seals;
		m_after_seal = true;
		return true;
	}

	static bool IsState(uint8_t type)
	{
		return type == BT_CAM || type == BT_WORLD || type == BT_ENV || type == BT_FX || type == BT_UI2D || type == BT_SND;
	}

	// What the seal, the END and the name of the file need to know of the records.
	void WatchEvt(uint64_t t, uint8_t type, const uint8_t* body, size_t n, uint64_t& loading_from)
	{
		if (type == EVT_KERNEL) {
			SEvtKernel v;
			if (!Decode(body, n, v))
				return;
			m_take.loading = v.kind == KERNEL_START;
			loading_from = t;
		}
		else if (type == EVT_STATE) {
			SEvtState v;
			if (!Decode(body, n, v))
				return;
			m_take.loading = (v.flags & STF_LOADING) != 0;
			loading_from = t;
			m_take.features |= v.features;
			if (!m_take.level)
				m_take.level = v.level;
		}
		else if (type == EVT_LEVEL) {
			SEvtLevel v;
			if (Decode(body, n, v) && !m_take.level)
				m_take.level = v.level;
		}
		else if (type == EVT_FEATURE) {
			SEvtFeature v;
			if (Decode(body, n, v))
				m_take.features |= 1ull << v.bit;
		}
	}

	// The FRAME blocks of a group stand behind its EVT blocks: a frame from before the load does not end the load.
	void WatchFrame(uint64_t t, uint8_t type, const uint8_t* body, size_t n, uint64_t loading_from)
	{
		SFrameRec f;
		if (m_take.loading && type == FRAME_F && t >= loading_from && Decode(body, n, SFrameAnchor(), f) && (f.flags & FRF_LEVEL_READY))
			m_take.loading = false;
	}

	// ----- disk

	void FlushUnlessBusy()
	{
		if (WaitForSingleObject(disk_idle, 0) == WAIT_OBJECT_0 || m_buffer.n > kPendingMax)
			Flush();
	}

	// False: the disk did not take everything; the bytes wait for the next try.
	bool Flush()
	{
		const HANDLE done[2] = { disk_idle, disk };		// an exit of the process may have ended the thread
		WaitForMultipleObjects(2, done, FALSE, INFINITE);
		if (!m_buffer.n)
			return true;
		if (m_take.torn && !Cut())
			return false;
		if (WriteAll(m_file, m_buffer.p, m_buffer.n)) {
			m_buffer.Empty(m_buffer.Tell());
			m_take.on_disk = true;
			return true;
		}
		m_error = LastError();
		Cut();
		Report(WE_WRITE_ERROR);
		if (m_buffer.n > kPendingMax) {
			m_broken = true;
			WipeKeys();
		}
		return false;
	}

	// A write that failed may have left a part in the file: back to the end of what is good. Windows refuses that while
	// another program, a virus scanner for example, has the file mapped.
	bool Cut()
	{
		m_take.torn = !SeekTo(m_file, m_buffer.base) || !SetEndOfFile(m_file);
		return !m_take.torn;
	}

	// The take cannot go on. The file stays as it is behind its last seal.
	void Broken(uint32_t error)
	{
		m_broken = true;
		WipeKeys();
		m_error = error;
		Report(WE_WRITE_ERROR);
	}

	// Each report once per take.
	void Report(int kind)
	{
		const uint32_t bit = 1u << kind;
		if (m_take.reported & bit)
			return;
		m_take.reported |= bit;
		Post(kind);
	}

	void Limits()
	{
		const SWriterLimits l = Wanted();
		if ((l.max_take_bytes && m_buffer.Tell() > l.max_take_bytes) || m_out.Now() >= kRollOverUs ||
			m_take.seals >= kRollOverGroups)
			Report(WE_SIZE_LIMIT);
		if (m_out.Now() >= m_take.disk_check_us) {
			m_take.disk_check_us = m_out.Now() + kDiskCheckUs;
			uint64_t room = 0;
			const bool known = g_test.free_space ? g_test.free_space(room) : !m_files.FreeSpace(room);
			if (known && room < l.min_free_bytes)
				Report(WE_DISK_LOW);
		}
		if (m_out.Now() >= m_take.disk_sync_us && WaitForSingleObject(disk_idle, 0) == WAIT_OBJECT_0) {
			m_take.disk_sync_us = m_out.Now() + kDiskSyncUs;
			ResetEvent(disk_idle);
			SetEvent(disk_go);
		}
	}

	static SWriterLimits Wanted()
	{
		CLock hold(g.lock);
		return g.limits;
	}

	// ----- held takes

	STakeFileFacts Facts(const STakeRun& run) const
	{
		STakeFileFacts f = STakeFileFacts();
		f.started = m_take.started;
		const char* s;
		uint32_t n;
		if (m_out.Text(m_take.level, s, n))
			memcpy(f.level, s, n < sizeof(f.level) ? n : sizeof(f.level) - 1);
		f.has_run = run.has_run;
		f.run_finished = run.finished;
		f.run_s = Seconds(run.rta_us);
		return f;
	}

	void Hold(const STakeRun& run)
	{
		if (!m_take.on_disk) {
			m_files.DeleteHeld(m_take.name.s);		// the disk never took a byte: there is nothing to hold
			return;
		}
		if (m_held_count == m_held_room) {
			const uint32_t room = m_held_room ? m_held_room * 2 : 16;
			SHeld* const p = (SHeld*)realloc(m_held, room * sizeof(SHeld));
			if (!p)
				return;			// it counts as a file of an earlier process then
			m_held = p;
			m_held_room = room;
		}
		m_held[m_held_count].name = m_take.name;
		m_held[m_held_count++].facts = Facts(run);
	}

	const SHeld* Find(const wchar_t* name) const
	{
		for (uint32_t i = 0; i < m_held_count; ++i) {
			if (!_wcsicmp(m_held[i].name.s, name))
				return &m_held[i];
		}
		return nullptr;
	}

	// What is in the folder now: somebody else may have moved or deleted files.
	void Rescan()
	{
		CHeldList list;
		if (m_files.ListHeld(nullptr, nullptr, list))
			return;
		m_old = false;
		for (int i = 0; i < list.Count() && !m_old; ++i) {		// newest first
			if (list[i].in_use || Find(list[i].name.s))
				continue;
			m_old = true;
			m_old_closed = list[i].closed;
			m_old_name = list[i].name;
		}
		uint32_t kept = 0;
		for (uint32_t i = 0; i < m_held_count; ++i) {
			bool there = false;
			for (int k = 0; k < list.Count() && !there; ++k)
				there = !_wcsicmp(list[k].name.s, m_held[i].name.s);
			if (there)
				m_held[kept++] = m_held[i];
		}
		m_held_count = kept;
	}

	static bool FactsOf(void* context, const wchar_t* path, STakeFileFacts& out)
	{
		const wchar_t* const slash = wcsrchr(path, L'\\');
		const SHeld* const held = ((const CWriter*)context)->Find(slash ? slash + 1 : path);
		if (!held)
			return ReadFacts(path, out, false);
		out = held->facts;		// the longest run of the take; its INDEX knows only the last one
		return true;
	}

	void Prune()
	{
		const SWriterLimits l = Wanted();
		{
			CLock hold(copier.files);
			m_files.DeleteCopies();		// what a process that died has left
			CHeldList list;
			if (m_files.ListHeld(FactsOf, this, list))
				return;
			SPruneResult result;
			m_files.Prune(list, m_held_count ? m_held[m_held_count - 1].name.s : nullptr, l.keep_unsaved, l.unsaved_max_bytes,
				l.autosave_min_s, result);
			if (result.finished_left > 0)
				Post(WE_UNSAVED_RUNS);
		}
		Rescan();
	}

	void SaveHeld(const char* user_name)
	{
		Rescan();		// a file that the player has moved away by hand is not the current demo any more
		if (!m_held_count) {
			Post(WE_NOTHING_TO_SAVE);
			return;
		}
		const SHeld& h = m_held[m_held_count - 1];
		Move(h.name, h.facts, user_name);
	}

	void Move(const SDemoFileName name, const STakeFileFacts& facts, const char* user_name)
	{
		SDemoBaseName base;
		SavedDemoName(user_name, facts, base);
		SDemoPath saved;
		const uint32_t e = m_files.MoveToDemos(name.s, base, saved);
		if (e)
			m_error = e;
		// The saved file is always called .srdm; only the held name tells a take that was never closed.
		const size_t n = wcslen(name.s);
		Post(e ? WE_SAVE_FAILED : WE_SAVED, e ? name.s : saved.s, n < 5 || _wcsicmp(name.s + n - 5, L".part") != 0);
		Rescan();
	}

	void Delete(const SDemoFileName name)
	{
		const uint32_t e = m_files.DeleteHeld(name.s);
		if (e) {
			m_error = e;
			Post(WE_SAVE_FAILED, name.s);
		}
		Rescan();
	}

	void DeleteHeld()
	{
		Rescan();
		if (m_held_count)
			Delete(m_held[m_held_count - 1].name);
		else
			Post(WE_NOTHING_TO_SAVE);
	}

	// The newest take of an earlier process.
	void OldTake(const char* user_name, bool remove)
	{
		CLock hold(copier.files);
		CHeldList list;
		m_files.ListHeld(nullptr, nullptr, list);
		for (int i = 0; i < list.Count(); ++i) {
			const SHeldTake& t = list[i];
			if (t.in_use || Find(t.name.s))
				continue;
			if (remove) {
				Delete(t.name);
				return;
			}
			SDemoPath path;
			STakeFileFacts facts = STakeFileFacts();
			if (!m_files.UnsavedPath(t.name.s, path))
				ReadFacts(path.s, facts, true);
			if (!facts.started.year)
				facts.started = DateOf(t.mtime, 0);
			Move(t.name, facts, user_name);
			return;
		}
		Post(WE_NOTHING_TO_SAVE);
	}

	// ----- clocks

	void Sample(uint64_t clock[8], bool& preempted) const
	{
		if (g_test.clocks) {
			g_test.clocks(clock, preempted);
			return;
		}
		const uint64_t before = __rdtsc();
		SampleClocks(clock, preempted);
		const uint64_t ticks = __rdtsc() - before;
		// 200 us in ticks of rdtsc, measured on the way since the thread began.
		LARGE_INTEGER f;
		QueryPerformanceFrequency(&f);
		const uint64_t ms = (clock[0] - m_tsc_qpc) / ((uint64_t)f.QuadPart / 1000 + 1);
		if (ms >= 10)
			preempted = ticks > (before - m_tsc) / ms / 5;
	}

	// While the PC sleeps QPC goes on and the unbiased interrupt time stands.
	void SleepGap(const uint64_t clock[8])
	{
		if (m_have_clock && clock[0] > m_gap_qpc && clock[5] >= m_gap_unbiased) {
			const uint64_t ticks = clock[0] - m_gap_qpc;
			const uint64_t real = ticks / m_frequency * 1000000 + ticks % m_frequency * 1000000 / m_frequency;
			const uint64_t awake = (clock[5] - m_gap_unbiased) / 10;
			if (real > awake + kSleepGapUs) {
				// The gap ends at the record, and the PC may have slept after the ring was emptied.
				m_out.Now(m_out.TimeUs(clock[0]));
				const SEvtSleepGap v = { real - awake };
				PutEvt(EVT_SLEEPGAP, v);
			}
		}
		m_have_clock = true;
		m_gap_qpc = clock[0];
		m_gap_unbiased = clock[5];
	}

	void Publish(uint64_t now)
	{
		CLock hold(g.lock);
		SWriterStatus& s = g.status;
		s.take_open = m_open;
		s.held_take = m_held_count != 0;
		s.old_file = m_old;
		s.old_closed = m_old && m_old_closed;
		_snwprintf_s(s.old_name, _TRUNCATE, L"%ls", m_old ? m_old_name.s : L"");
		s.last_error = m_error;
		if (m_open) {
			s.t_us = m_out.Now();
			// Seals and size only when nothing waits for the disk: the status must not name a seal that a killed process
			// would not leave in the file (the chain code of F.7 is made from it).
			if (!m_buffer.n) {
				m_pub_seals = m_take.seals;
				m_pub_bytes = m_buffer.Tell();
				m_pub_chain = m_last_chain;
			}
			s.file_bytes = m_pub_bytes;
			s.dropped = AddCapped(m_take.dropped, m_take.lost);
			s.seals = m_pub_seals;
			s.chain = m_pub_chain;
			memcpy(s.take_id, m_take.prologue.take_id, sizeof(s.take_id));
		}
		g.last_drain = now;
		g.ends_queued -= m_ends_done < g.ends_queued ? m_ends_done : g.ends_queued;
		g.flushes_queued -= m_flushes_done < g.flushes_queued ? m_flushes_done : g.flushes_queued;
		m_ends_done = m_flushes_done = 0;
	}

	struct STake
	{
		SPrologue prologue;
		SDemoFileName name;
		STakeDate started;
		uint32_t epoch;
		bool epoch_first;		// this group is the first of its epoch
		uint32_t seals;
		uint32_t after_seal;	// sequence number of the first block behind the last seal
		uint64_t sealed_us, key_us;
		uint32_t lost;			// since the last seal
		uint32_t dropped;		// in all sealed groups
		uint32_t blob_refused;
		uint64_t features;
		uint32_t level;			// dictionary id of the first level
		bool loading;
		bool on_disk;			// at least the HEAD
		bool torn;				// the file may hold a part of a write that failed
		uint32_t reported;
		uint64_t disk_check_us;
		uint64_t disk_sync_us;
	};

	CTakeFiles m_files;
	HANDLE m_file;
	bool m_open;				// a take is open
	bool m_broken;				// and nothing more can be written to it
	STake m_take;
	CGroupOut m_out;
	CDeflater m_deflate;
	SBlockBuffer m_buffer;
	CBlockWriter m_blocks;
	CIndexBuilder m_index;
	CSigningKey m_key;			// signs the next seal, or the END
	SHeld* m_held;				// ended in this process and still in _unsaved, the newest last
	uint32_t m_held_count, m_held_room;
	bool m_old, m_old_closed;	// of an earlier process, the newest
	SDemoFileName m_old_name;
	uint32_t m_error;
	uint32_t m_ends_done, m_flushes_done;
	bool m_key_group, m_key_wanted;
	bool m_after_seal;			// a seal was written, and the encoders have not been told
	SSha256 m_last_chain;
	uint32_t m_pub_seals;		// what the status says: the state of the file as the last write left it
	uint64_t m_pub_bytes;
	SSha256 m_pub_chain;
	SHeadPrev m_prev;			// the take before, for HEAD tag 5
	uint64_t m_tsc, m_tsc_qpc;
	uint64_t m_frequency;
	bool m_have_clock;
	uint64_t m_gap_qpc, m_gap_unbiased;
	volatile LONG64 m_swapped;	// when the ring was last emptied, or the start; the watcher reads it
	uint64_t m_late_ticks;
};

}	// namespace

// ---------------------------------------------------------------------------------------------
// Clocks
// ---------------------------------------------------------------------------------------------

// A KSYSTEM_TIME in the page that the kernel shares with every process. Its second high part is written first, so equal
// parts mean a whole value.
static uint64_t SharedTime(uint32_t offset)
{
	const volatile uint32_t* const p = (const volatile uint32_t*)(uintptr_t)(0x7FFE0000u + offset);
	for (int i = 0; i < 1000; ++i) {
		const uint32_t high = p[1], low = p[0];
		if (high == p[2])
			return (uint64_t)high << 32 | low;
		YieldProcessor();
	}
	return 0;
}

void SampleClocks(uint64_t clock[8], bool& preempted)
{
	typedef VOID(WINAPI* FnPrecise)(LPFILETIME);
	static const FnPrecise precise = (FnPrecise)(void*)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetSystemTimePreciseAsFileTime");
	LARGE_INTEGER before, after, frequency;
	QueryPerformanceFrequency(&frequency);
	QueryPerformanceCounter(&before);
	clock[0] = (uint64_t)before.QuadPart;
	clock[1] = __rdtsc();
	clock[2] = GetTickCount64();
	clock[3] = timeGetTime();
	FILETIME f = { 0, 0 };
	if (precise)
		precise(&f);
	clock[4] = (uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime;
	ULONGLONG unbiased = 0;
	QueryUnbiasedInterruptTime(&unbiased);
	clock[5] = unbiased;
	clock[6] = SharedTime(0x08);
	clock[7] = SharedTime(0x14);
	QueryPerformanceCounter(&after);
	preempted = (after.QuadPart - before.QuadPart) * 5000 > frequency.QuadPart;
}

// ---------------------------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------------------------

static CWriter* Running()
{
	CLock hold(g.lock);
	return g.writer;
}

void WriterRegister(uint16_t first_ring_type, ISrmStreamEncoder* encoder)
{
	if (first_ring_type >> 8)
		g_encoder[first_ring_type >> 8] = encoder;
}

void WriterSetLimits(const SWriterLimits& l)
{
	CLock hold(g.lock);
	g.limits = l;
}

void WriterSetNames(const SPrivacyNames& names) { g_names = names; }

void WriterSetRelease(void (*key)(SPrivateKey& out), const char* certificate, uint32_t n)
{
	g_release = key && n && n <= sizeof(g_certificate);
	if (!g_release)
		return;
	g_release_key = key;
	memcpy(g_certificate, certificate, n);
	g_certificate_bytes = n;
}

void WriterTest(const SWriterTest& t)
{
	g_test = t;
	RingTestClock(t.now);
}

bool WriterStart(const wchar_t* demos_folder)
{
	if (Running())
		return false;
	if (!g_wake)
		g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	void* const memory = malloc(sizeof(CWriter));
	if (!g_wake || !memory) {
		free(memory);
		return false;
	}
	CWriter* const w = new (memory) CWriter();
	DWORD id = 0;
	w->ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if (w->ready && w->Folder(demos_folder) && w->StartHelpers()) {
		CLock hold(g.lock);
		memset(&g.status, 0, sizeof(g.status));
		g.event_count = g.ends_queued = g.flushes_queued = 0;
		g.last_drain = RingStamp();
		w->thread = CreateThread(nullptr, 0, CWriter::Proc, w, CREATE_SUSPENDED, &id);
	}
	if (w->thread) {
		ResumeThread(w->thread);
		// The thread itself allocates and touches the memory and looks into the folder. If that takes too long, it is
		// slow and not dead: it works as soon as it is ready.
		if (WaitForSingleObject(w->ready, 5000) == WAIT_TIMEOUT || w->started) {
			CLock hold(g.lock);
			g.writer = w;
			g.thread_id = id;
			return true;
		}
		WaitForSingleObject(w->thread, INFINITE);
	}
	w->~CWriter();
	free(memory);
	return false;
}

bool WriterStop()
{
	CWriter* const w = Running();
	if (!w)
		return true;
	const DWORD begin = GetTickCount();
	DWORD limit = kStopMs;
	{
		CLock hold(g.lock);
		limit += g.flushes_queued * kStopFlushMs;
	}
	w->stop = true;
	SetThreadPriority(w->thread, THREAD_PRIORITY_NORMAL);		// the game waits for it; Watch repeats this
	SetEvent(g_wake);
	if (WaitForSingleObject(w->thread, limit) != WAIT_OBJECT_0)
		return false;		// its memory has to stay: it goes on writing until the process ends
	w->StopHelpers();
	const DWORD spent = GetTickCount() - begin;
	const bool copied = w->copier.Stop(spent < limit ? limit - spent : 0);
	RingClose();
	{
		CLock hold(g.lock);
		g.writer = nullptr;
	}
	if (copied) {
		w->~CWriter();
		free(w);
	}
	return true;
}

static bool Queue(uint16_t type, const void* a, uint32_t na, const void* b, uint32_t nb)
{
	const bool good = RingPush(type, RingStamp(), a, na, b, nb);
	if (good)
		SetEvent(g_wake);
	else if (Running())
		Post(WE_WRITE_ERROR);		// even the room for decisions is full: the writer stands still for good
	return good;
}

void WriterDecision(const STakeDecision& d, const STakeOpen* next_or_null, const char* name_or_null)
{
	SDecision c;
	memset(&c, 0, sizeof(c));
	c.d = d;
	c.blob_head = BlobHead();
	if (next_or_null && next_or_null->head && next_or_null->head_bytes <= kMaxHead) {
		c.prologue = next_or_null->prologue;
		c.head_bytes = next_or_null->head_bytes;
	}
	if (name_or_null)
		_snprintf_s(c.name, _TRUNCATE, "%s", name_or_null);
	// Counted before the push: the writer may be done with it before this function returns.
	const uint32_t ends = d.actions & TA_END ? 1 : 0, flushes = ends + (d.actions & TA_SNAPSHOT ? 1 : 0);
	{
		CLock hold(g.lock);
		g.ends_queued += ends;
		g.flushes_queued += flushes;
	}
	if (Queue(RC_DECISION, &c, sizeof(c), c.head_bytes ? next_or_null->head : nullptr, c.head_bytes))
		return;
	CLock hold(g.lock);
	g.ends_queued -= ends;
	g.flushes_queued -= flushes;
}

void WriterEpoch() { Queue(RC_EPOCH, nullptr, 0, nullptr, 0); }
void WriterKey() { Queue(RC_KEY, nullptr, 0, nullptr, 0); }

void WriterFatal(bool terminating)
{
	// The thread that fails may have failed inside any function of the recorder, so no lock is waited for without end. When
	// one does not come free, the keys of the encoders go all the same. The one of the ratchet stays then: the writer may
	// be signing with it.
	for (int tries = 100; !TryAcquireSRWLockExclusive(&g.lock); --tries) {
		if (!tries) {
			if (terminating)
				CWriter::WipeKeysNow();
			return;
		}
		Sleep(1);
	}
	CWriter* const w = g.writer;
	const DWORD id = g.thread_id;
	ReleaseSRWLockExclusive(&g.lock);
	if (!w)
		return;
	w->failing = true;		// no waiting from here on
	if (GetCurrentThreadId() == id) {
		w->FatalOwnThread(terminating);
		return;
	}
	for (int tries = 600; !TryEnterCriticalSection(&w->cycle); --tries) {
		if (!tries) {
			if (terminating)
				CWriter::WipeKeysNow();
			return;
		}
		Sleep(1);
	}
	if (RingUsable(200))
		w->FatalCycle(terminating);
	else if (terminating)
		w->FatalKeys();
	w->failing = terminating;
	LeaveCriticalSection(&w->cycle);
}

void WriterStatus(SWriterStatus& out)
{
	const uint64_t now = RingStamp();
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	CLock hold(g.lock);
	out = g.status;
	out.held_take = out.held_take || g.ends_queued;
	out.lag_ms = 0;
	if (g.writer && now > g.last_drain) {
		const uint64_t ms = (now - g.last_drain) / ((uint64_t)f.QuadPart / 1000 + 1);
		out.lag_ms = ms < 0xFFFFFFFFu ? (uint32_t)ms : 0xFFFFFFFFu;
	}
}

bool WriterPoll(SWriterEvent& out)
{
	CLock hold(g.lock);
	if (!g.event_count)
		return false;
	out = g.events[g.event_first];
	g.event_first = (g.event_first + 1) % kEvents;
	--g.event_count;
	return true;
}

bool WriterTestSync(uint32_t timeout_ms)
{
	CWriter* const w = Running();
	if (!w)
		return false;
	const LONG wanted = InterlockedIncrement(&w->sync_wanted);
	const DWORD begin = GetTickCount();
	while (w->sync_done < wanted || w->copier.Busy()) {
		if (GetTickCount() - begin > timeout_ms)
			return false;
		SetEvent(g_wake);
		Sleep(1);
	}
	return true;
}

}	// namespace srmd
