// Standalone unit test of srm_demo/rec/SrmRing and SrmWriter (not part of any vcxproj). From Git Bash at the root of the
// repository, plain and with the arithmetic of the game (srm_zlib.lib is built by MSBuild from xr_3da/srm_zlib):
//
//   D=../srm_demo; F="$D/rec/SrmRing.cpp $D/rec/SrmWriter.cpp $D/rec/SrmSanitise.cpp $D/rec/SrmTakeFiles.cpp $D/rec/SrmTakeMachine.cpp"
//   F="$F $D/format/SrmContainer.cpp $D/format/SrmCodec.cpp $D/format/SrmRecords.cpp $D/format/SrmIndex.cpp $D/format/SrmDeflate.cpp"
//   F="$F $D/rec/SrmEncSealed.cpp $D/format/SrmSealed.cpp $D/format/SrmSealedItems.cpp"
//   F="$F $D/format/SrmStructure.cpp $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp ../../libraries/Release/srm_zlib.lib"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_writer_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
//   srm_writer_test.exe            all checks, about 50 s; the last part starts itself as a second process and kills it
//   srm_writer_test.exe bench      what a push costs
//
// The fake encoders know nothing of the game: one writes numbered records with a base per block, one keeps a table that
// key groups repeat, one hashes the bytes of files. The files are read with the block scanner, and everything that E.2 to
// E.8 say about chain, keys, seals, INDEX and END is checked again here with code of its own, beside CheckStructure.
#include "srm_demo/rec/SrmWriter.h"
#include "srm_demo/rec/SrmTakeFiles.h"
#include "srm_demo/rec/SrmEncSealed.h"
#include "srm_demo/rec/SrmSealedPush.h"
#include "srm_demo/format/SrmSealedItems.h"
#include "srm_demo/format/SrmIndex.h"
#include "srm_demo/format/SrmStructure.h"

#if defined(_WINDOWS_) || defined(_WINDEF_)
#error a header of srm_demo/rec includes a Windows header
#endif

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <atomic>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (ok) return;
	if (++g_fail < 60) printf("FAIL: %s\n", what.c_str());
}

static void eq(uint64_t got, uint64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}

// ---------------------------------------------------------------------------------------------
// Fake clock and disk
// ---------------------------------------------------------------------------------------------

static const uint64_t kFrequency = 10000000;	// as on Windows 10: 10 ticks per microsecond
static const uint64_t kStart = 5000000000ull * 10;
static std::atomic<uint64_t> g_time(kStart);
static std::atomic<uint64_t> g_slept(0);		// ticks that the unbiased clock does not see

static uint64_t fake_now() { return g_time; }

static std::atomic<bool> g_preempted(false);
static void fake_clocks(uint64_t c[8], bool& preempted)
{
	preempted = g_preempted;
	for (int i = 0; i < 8; ++i) c[i] = 1000 + i;
	c[0] = g_time;
	c[5] = g_time - g_slept;	// 100 ns, the same unit
}

static std::atomic<int> g_sync_running(0), g_writes_beside_sync(0), g_syncs_on_closed(0);
static std::atomic<int> g_write_mode(0);	// 0 good, 1 fails, 2 writes the half and fails
static std::atomic<bool> g_hold_copy(false);	// the copy thread waits before it writes
static std::atomic<DWORD> g_writer_thread(0);
static bool fake_write(void* file, const void* p, uint32_t n)
{
	while (g_hold_copy && GetCurrentThreadId() != g_writer_thread) Sleep(1);
	if (g_sync_running) ++g_writes_beside_sync;		// the writer must not touch the file while the disk thread syncs it
	DWORD got = 0;
	const int mode = g_write_mode;
	if (mode == 1) return false;
	if (mode == 2) { WriteFile(file, p, n / 2, &got, nullptr); return false; }
	return WriteFile(file, p, n, &got, nullptr) && got == n;
}

static std::atomic<uint64_t> g_room(1ull << 50);
static bool fake_space(uint64_t& bytes) { bytes = g_room; return true; }

static std::atomic<int> g_hold_disk(0);		// 1: the next wait for the disk makes it 2 and lasts until it is 0
static void fake_sync(void* file)
{
	g_sync_running = 1;
	if (g_hold_disk) g_hold_disk = 2;
	while (g_hold_disk) Sleep(1);
	DWORD flags = 0;
	if (!GetHandleInformation(file, &flags)) ++g_syncs_on_closed;		// closed beside a running sync
	g_sync_running = 0;
}

static const SWriterTest kFake = { fake_now, fake_clocks, fake_write, fake_space, fake_sync, false };
static const SWriterTest kFakeNoHold = { fake_now, fake_clocks, fake_write, fake_space, fake_sync, true };

// ---------------------------------------------------------------------------------------------
// Fake encoders
// ---------------------------------------------------------------------------------------------

enum
{
	RT_NUMBERED = RT_EVIDENCE + 1,	// u32 source, u32 number, any bytes
	RT_STATE, RT_EVENT,				// SEvtState; u8 record type, body
	RT_FRAME_FACT,					// u32 flags of a frame
	RT_TEXT,						// u8 dictionary kind, text
	RT_FILL,						// as many bytes as the group takes
	RT_TOO_LONG,					// a record over the limit
	RT_DIE,							// the writer thread itself fails here
	RT_TABLE = RT_WORLD + 1,		// u32 key, u32 value
	RT_MANY = RT_WORLD + 2,			// u32 count: so many records in one call
	RT_FILE = RT_LEDGER + 1			// u32 open reference
};
enum { REC_NUMBERED = 100, REC_TEXT = 101, REC_TABLE = 100, REC_FILE = 100, REC_LOST_FILE = 101 };

static std::atomic<int> g_slow_ms(0);
static std::atomic<int> g_calls(0);
static std::atomic<int> g_priority(0);		// of the writer's thread, as the last Idle saw it
static std::atomic<int> g_end_priority(0);	// the same of the last TakeEnd
static std::atomic<int> g_hold_fact(0);		// 1: the next numbered fact waits inside the writer and makes it 2, until it is 0

struct SEvidence : ISrmStreamEncoder
{
	uint32_t base[8];
	SEvtState state;
	bool has_state;
	SFrameAnchor frame;

	virtual void TakeStart(CGroupOut&) { g_writer_thread = GetCurrentThreadId(); has_state = false; memset(&state, 0, sizeof(state)); memset(&frame, 0, sizeof(frame)); }
	virtual void Fact(uint16_t type, uint64_t t, const void* p, uint32_t n, CGroupOut& out)
	{
		++g_calls;
		check(((uintptr_t)p & 7) == 0, "a fact is aligned");
		const uint8_t* const b = (const uint8_t*)p;
		if (type == RT_NUMBERED)
		{
			if (g_slow_ms) Sleep(g_slow_ms);
			if (g_hold_fact) g_hold_fact = 2;
			while (g_hold_fact) Sleep(1);
			uint32_t h[2];
			memcpy(h, p, 8);
			if (out.BlockStart(BT_INPUT)) memset(base, 0, sizeof(base));
			std::vector<uint8_t> body(n + 16);
			CByteWriter w(body.data(), body.size());
			w.U8((uint8_t)h[0]);
			w.Vu(h[1] - base[h[0]]);
			w.Bytes(b + 8, n - 8);
			if (out.Put(BT_INPUT, t, REC_NUMBERED, body.data(), w.Size())) base[h[0]] = h[1];
		}
		else if (type == RT_STATE)
		{
			const bool first = !has_state;
			memcpy(&state, p, sizeof(state));
			has_state = true;
			if (first) Key(t, out);
		}
		else if (type == RT_EVENT) out.Put(BT_EVT, t, b[0], b + 1, n - 1);
		else if (type == RT_FRAME_FACT)
		{
			uint8_t body[64];
			if (out.BlockStart(BT_FRAME)) out.Put(BT_FRAME, t, FRAME_ANCHOR, body, Encode(frame, body, sizeof(body)));
			SFrameRec f = SFrameRec();
			memcpy(&f.flags, p, 4);
			f.qpc = frame.qpc + 5;
			f.frame = frame.frame + 1;
			out.Put(BT_FRAME, t, FRAME_F, body, Encode(f, frame, body, sizeof(body)));
			Advance(frame, f);
		}
		else if (type == RT_TEXT)
		{
			const uint32_t id = out.Dict(b[0], (const char*)b + 1, n - 1);
			uint8_t body[8];
			CByteWriter w(body, sizeof(body));
			w.Vu(id);
			out.Put(BT_INPUT, t, REC_TEXT, body, w.Size());
		}
		else if (type == RT_FILL)
		{
			static const uint8_t zero[200000] = {};
			while (out.Put(BT_CAM, t, 100, zero, sizeof(zero))) {}
			while (out.Put(BT_CAM, t, 100, zero, 1)) {}
		}
		else if (type == RT_DIE) WriterFatal(true);
		else if (type == RT_TOO_LONG)
		{
			check(!out.Put(BT_INPUT, t, 102, p, SIZE_MAX), "a failed Encode is refused");
			check(!out.Put(BT_INPUT, t, 102, p, kSplitRaw + 1), "a record over the limit is refused");
			check(!out.Put(BT_SEAL, t, 1, p, 1), "a SEAL is refused");
			check(!out.Put(BT_DICT, t, DICT_ENTRY, p, 1), "a dictionary entry by hand is refused");
		}
	}
	virtual void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) { check(false, "bytes of a file for the wrong encoder"); }
	virtual void Key(uint64_t t, CGroupOut& out)
	{
		uint8_t body[128];
		if (has_state) out.Put(BT_EVT, t, EVT_STATE, body, Encode(state, body, sizeof(body)));
	}
	virtual void Epoch(uint32_t epoch, CGroupOut& out) { eq(out.Epoch(), epoch, "epoch of the group"); }
	virtual void Idle(uint64_t, CGroupOut&) { g_priority = GetThreadPriority(GetCurrentThread()); }
	virtual void TakeEnd(CGroupOut& out) { g_end_priority = GetThreadPriority(GetCurrentThread()); const uint8_t use[1] = { 1 }; out.Dict(DK_SECTION, "last_words", 10); (void)use; }
};

struct STable : ISrmStreamEncoder
{
	std::map<uint32_t, uint32_t> table;

	void Write(uint64_t t, uint32_t key, uint32_t value, CGroupOut& out)
	{
		const uint32_t body[2] = { key, value };
		out.Put(BT_WORLD, t, REC_TABLE, body, sizeof(body));
	}
	virtual void TakeStart(CGroupOut&) { table.clear(); }
	virtual void Fact(uint16_t type, uint64_t t, const void* p, uint32_t, CGroupOut& out)
	{
		uint32_t v[2];
		memcpy(v, p, 8);
		if (type == RT_MANY)
		{
			for (uint32_t i = 0; i < v[0]; ++i) Write(t, 1000000 + i, i, out);
			for (uint32_t i = 0; i < v[0]; ++i) table[1000000 + i] = i;
			return;
		}
		if (table.count(v[0]) && table[v[0]] == v[1]) return;
		table[v[0]] = v[1];
		Write(t, v[0], v[1], out);
	}
	virtual void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) {}
	virtual void Key(uint64_t t, CGroupOut& out) { for (const auto& e : table) Write(t, e.first, e.second, out); }
	virtual void Epoch(uint32_t, CGroupOut&) { table.clear(); }
	virtual void Idle(uint64_t, CGroupOut&) {}
	virtual void TakeEnd(CGroupOut&) {}
};

struct SLedger : ISrmStreamEncoder
{
	std::map<uint32_t, CSha256> open;

	virtual void TakeStart(CGroupOut&) { open.clear(); }
	virtual void Fact(uint16_t, uint64_t, const void* p, uint32_t, CGroupOut&) { uint32_t ref; memcpy(&ref, p, 4); open[ref] = CSha256(); }
	virtual void Blob(uint32_t ref, const void* bytes, uint32_t n, bool last, CGroupOut& out)
	{
		if (!open.count(ref)) return;		// opened before the take
		open[ref].Update(bytes, n);
		if (!last) return;
		uint8_t body[36];
		memcpy(body, &ref, 4);
		memcpy(body + 4, open[ref].Final().b, 32);
		out.Put(BT_LEDGER, out.Now(), REC_FILE, body, sizeof(body));
		open.erase(ref);
	}
	virtual void Key(uint64_t, CGroupOut&) {}
	virtual void Epoch(uint32_t, CGroupOut&) {}
	virtual void Idle(uint64_t, CGroupOut&) {}
	virtual void TakeEnd(CGroupOut& out) { for (auto& e : open) out.Put(BT_LEDGER, out.Now(), REC_LOST_FILE, &e.first, 4); open.clear(); }
};

// The real encoder of the sealed stream, for a key of the test. Only the tests that say so register it.
static CAgreementKey g_holder;
static CSealedEncoder* g_sealed = nullptr;
// Making a bundle takes time, and how much depends on what is in it.
static std::atomic<int> g_beat_us(0);
static struct SSlowBeat : ISealedBeat
{
	virtual void Beat(ESealedAsk why, uint64_t, CSealedEncoder&) { if (why == SA_BEAT) g_time += g_beat_us * 10; }
} g_slow_beat;

// Its work at an end or a snapshot takes longer than the time it asked for.
static uint64_t real_now() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return (uint64_t)t.QuadPart; }
static uint64_t real_frequency() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (uint64_t)f.QuadPart; }
struct SLate : ISrmStreamEncoder
{
	uint64_t due = 0;		// when the time it asked for ends

	void Work(CGroupOut& out) { out.HoldSeal(100); due = real_now() + real_frequency() / 10; Sleep(150); }
	virtual void TakeStart(CGroupOut&) {}
	virtual void Fact(uint16_t, uint64_t, const void*, uint32_t, CGroupOut&) {}
	virtual void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) {}
	virtual void Key(uint64_t, CGroupOut&) {}
	virtual void Epoch(uint32_t, CGroupOut&) {}
	virtual void Idle(uint64_t, CGroupOut&) {}
	virtual void Snapshot(CGroupOut& out) { Work(out); }
	virtual void TakeEnd(CGroupOut& out) { Work(out); }
};

static SEvidence g_evidence;
static STable g_table;
static SLedger g_ledger;

// ---------------------------------------------------------------------------------------------
// Reading a file
// ---------------------------------------------------------------------------------------------

struct SMemory : ISrmByteSource
{
	std::vector<uint8_t> b;
	virtual bool ReadAt(uint64_t offset, void* p, size_t n)
	{
		if (offset > b.size() || n > b.size() - offset) return false;
		if (n) memcpy(p, b.data() + offset, n);
		return true;
	}
	virtual uint64_t Size() const { return b.size(); }
};

struct SRec { uint8_t block, type; uint32_t epoch; int group, at; uint64_t t; std::vector<uint8_t> body; };	// at: number of the block
struct SGroupInfo { std::vector<SBlockHeader> blocks; SSealPayload seal; };
struct STakeFile
{
	bool good, closed;
	SMemory file;
	SPrologue prologue;
	std::vector<uint8_t> head;
	std::vector<SGroupInfo> groups;
	std::vector<SRec> recs;
	SEndPayload end;
	SSha256 final_chain;
	std::vector<uint8_t> index;
	uint64_t seal_end;		// offset behind the last seal
};

static std::vector<uint8_t> slurp(const std::wstring& path)
{
	std::vector<uint8_t> b;
	const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, 7, nullptr, OPEN_EXISTING, 0, nullptr);
	if (h == INVALID_HANDLE_VALUE) return b;
	LARGE_INTEGER size;
	GetFileSizeEx(h, &size);
	b.resize((size_t)size.QuadPart);
	DWORD got = 0;
	if (!b.empty() && !ReadFile(h, b.data(), (DWORD)b.size(), &got, nullptr)) b.clear();
	CloseHandle(h);
	return b;
}

static int rank_of(uint8_t type)
{
	static const uint8_t order[] = { BT_DICT, BT_LEDGER, BT_EVT, BT_INPUT, BT_FRAME, BT_ACTOR, BT_CAM, BT_WORLD, BT_ENV, BT_FX, BT_UI2D, BT_SND, BT_SEALED };
	for (int i = 0; i < 13; ++i) if (order[i] == type) return i;
	return -1;
}

static std::string key_text(const SPublicKey& k) { return std::string((const char*)k.xy, 64); }

// Reads a take and checks every rule of the format that does not depend on the records.
// torn: the file was cut by a kill, its last write may be incomplete.
static STakeFile read_take(const std::wstring& path, const std::string& what, bool torn = false)
{
	STakeFile f = STakeFile();
	f.file.b = slurp(path);
	CBlockScanner scan;
	auto bad = [&](const std::string& why) { check(false, what + ": " + why); f.good = false; };
	f.good = true;
	if (!scan.Open(f.file, f.prologue)) { bad("no demo (" + std::to_string(f.file.b.size()) + " bytes)"); return f; }
	CInflater z;
	CIndexBuilder index;
	SPublicKey key = SPublicKey();
	uint32_t seq = 0, epoch = 0, dict = 0, dropped = 0, after_seal = 0;
	uint64_t sealed = 0, raw_bytes = 0, index_offset = 0;
	SSha256 chain = SSha256(), index_hash = SSha256();
	SGroupInfo group;
	bool ended = false;
	for (SBlockRef b;;)
	{
		const EScan e = scan.Next(b);
		if (e == SCAN_END_OF_FILE) break;
		if (e != SCAN_BLOCK && torn && scan.Next(b) != SCAN_END_OF_FILE) bad("damage in the middle");
		if (e != SCAN_BLOCK) { if (!torn) bad("damage at " + std::to_string(b.offset) + " of " + std::to_string(f.file.b.size()) + " bytes"); break; }
		if (ended) { bad("a block behind END"); break; }
		const SBlockHeader& h = b.h;
		const std::string where = " (block " + std::to_string(h.seq) + ")";
		if (!b.chained || h.seq != seq) bad("sequence numbers" + where);
		if (h.version != 1) bad("version" + where);
		std::vector<uint8_t> p(h.raw + 1);
		if (!scan.Payload(b, z, p.data(), h.raw)) bad("payload" + where);
		p.resize(h.raw);
		if (h.type == BT_HEAD)
		{
			if (seq) bad("HEAD is not the first block");
			f.head = p;
			CHeadReader tags;
			const uint8_t* v;
			size_t n;
			SHeadClock clock;
			if (!tags.Open(p.data(), p.size()) || !tags.Find(HT_KEY0, v, n) || n != 64) bad("no key 0");
			else memcpy(key.xy, v, 64);
			if (tags.Find(HT_CLOCK, v, n) && Decode(v, n, clock)) index.Frequency(clock.qpc_frequency);
		}
		else if (h.type == BT_SEAL)
		{
			SSealPayload& s = group.seal;
			if (!Decode(p.data(), p.size(), s)) bad("SEAL" + where);
			if (h.codec || h.flags || h.records || s.seq != h.seq || s.epoch != h.epoch || s.t_us != h.t_us) bad("header of SEAL" + where);
			if (s.index != f.groups.size() || s.blocks != h.seq - after_seal) bad("numbers of SEAL" + where);
			if (memcmp(s.chain.b, chain.b, 32)) bad("chain in SEAL" + where);
			if (!VerifySignature(key, SealDigest(f.prologue.take_id, p.data()), s.sig) || !IsLowS(s.sig)) bad("signature of SEAL" + where);
			if (key_text(key) == key_text(s.next_key)) bad("the same key twice" + where);
			if (h.epoch != epoch && (h.epoch != epoch + 1 || !group.blocks.empty())) bad("epoch" + where);
			epoch = h.epoch;
			if (s.t_us < sealed) bad("a seal runs backwards" + where);
			uint32_t gap = 0;
			for (const SRec& r : f.recs)
			{
				SEvtGap g;
				if (r.group == (int)f.groups.size() && r.block == BT_EVT && r.type == EVT_GAP && Decode(r.body.data(), r.body.size(), g)) gap += g.dropped;
			}
			if (gap != s.dropped || ((s.flags & SEF_DROPPED) != 0) != (gap != 0)) bad("dropped records in SEAL" + where);
			dropped += s.dropped;
			key = s.next_key;
			after_seal = h.seq + 1;
			sealed = s.t_us;
			f.groups.push_back(group);
			group = SGroupInfo();
			f.seal_end = b.offset + kBlockHeaderSize + h.stored;
		}
		else if (h.type == BT_INDEX)
		{
			if (!group.blocks.empty()) bad("INDEX without a seal before it");
			index_offset = b.offset;
			f.index = p;
			std::vector<uint8_t> own(index.Bound());
			own.resize(index.Finish(own.data(), own.size()));
			if (own != p) bad("the rebuilt INDEX differs");
			std::vector<uint8_t> stored(h.stored);
			scan.Stored(b, stored.data(), stored.size());
			index_hash = Sha256(stored.data(), stored.size());
			if (h.flags || h.records) bad("header of INDEX");
		}
		else if (h.type == BT_END)
		{
			const SEndPayload& s = f.end;
			if (!Decode(p.data(), p.size(), f.end)) bad("END");
			if (h.codec || h.flags || h.records || s.seq != h.seq || s.epoch != h.epoch || s.t_us != h.t_us) bad("header of END");
			if (memcmp(s.chain.b, chain.b, 32) || memcmp(s.index_hash.b, index_hash.b, 32) || !index_offset) bad("hashes of END");
			if (!VerifySignature(key, EndDigest(f.prologue.take_id, p.data()), s.sig) || !IsLowS(s.sig)) bad("signature of END");
			if (s.seals != f.groups.size() || s.dropped != dropped || s.t_us < sealed) bad("numbers of END");
			if (s.raw_bytes != raw_bytes - f.index.size()) bad("raw bytes of END");
			uint64_t offset = 0;
			if (f.file.b.size() != b.offset + kBlockHeaderSize + h.stored + kTrailerSize ||
				!DecodeTrailer(f.file.b.data() + f.file.b.size() - kTrailerSize, offset) || offset != index_offset) bad("TRAILER");
			ended = f.closed = true;
		}
		else
		{
			const int rank = rank_of(h.type);
			if (rank < 0) bad("type" + where);
			if (h.type == BT_SEALED && h.codec) bad("a sealed block is deflated" + where);
			if (group.blocks.empty()) { if (h.epoch != epoch && h.epoch != epoch + 1) bad("epoch" + where); }
			else
			{
				const SBlockHeader& last = group.blocks.back();
				if (h.epoch != last.epoch) bad("two epochs in a group" + where);
				if (rank < rank_of(last.type) || (rank == rank_of(last.type)) != ((h.flags & BF_CONT) != 0)) bad("order or CONT" + where);
			}
			if (group.blocks.empty() && (h.flags & BF_CONT)) bad("CONT at the start of a group" + where);
			epoch = h.epoch;
			if (h.t_us < sealed) bad("a block from before the last seal" + where);
			index.Block(h.type, h.flags, h.seq, h.epoch, h.t_us, b.offset);
			CRecordReader r;
			r.Begin(p.data(), p.size(), h.t_us);
			SRec rec;
			const uint8_t* body;
			size_t n;
			uint32_t count = 0;
			bool gap = false;
			while (r.Next(rec.t, rec.type, body, n))
			{
				index.Record(h.type, rec.t, rec.type, body, n, true);
				rec.block = h.type;
				rec.epoch = h.epoch;
				rec.group = (int)f.groups.size();
				rec.at = (int)h.seq;
				rec.body.assign(body, body + n);
				f.recs.push_back(rec);
				gap = gap || (h.type == BT_EVT && rec.type == EVT_GAP);
				++count;
				SDictEntry d;
				if (h.type == BT_DICT && rec.type == DICT_ENTRY && (!Decode(body, n, d) || d.id != ++dict)) bad("dictionary ids" + where);
			}
			if (r.Bad() || count != h.records || !count) bad("records" + where);
			if (gap != ((h.flags & BF_GAP) != 0)) bad("flag GAP" + where);
			if (h.raw > 2 * kSplitRaw + 64) bad("block too long" + where);
			group.blocks.push_back(h);
		}
		if (h.type == BT_SEAL || h.type == BT_END) index.Block(h.type, h.flags, h.seq, h.epoch, h.t_us, b.offset);
		raw_bytes += h.raw;
		chain = b.chain_after;
		++seq;
	}
	if (!group.blocks.empty() && !torn) bad("blocks behind the last seal");
	if (!ended && f.closed) bad("no END");
	f.final_chain = chain;
	// Flags and times of the groups.
	uint32_t before = 0xFFFFFFFF;
	uint64_t start = 0, key_at = 0;
	for (size_t i = 0; i < f.groups.size(); ++i)
	{
		const SGroupInfo& g = f.groups[i];
		const bool first = g.seal.epoch != before, is_key = (g.seal.flags & SEF_KEY_GROUP) != 0;
		for (const SBlockHeader& h : g.blocks)
		{
			if (((h.flags & BF_EPOCH_FIRST) != 0) != first) bad("flag of the first group of an epoch");
			if (((h.flags & BF_KEY) != 0) != (is_key && h.type == BT_WORLD && !(h.flags & BF_CONT))) bad("flag KEY in group " + std::to_string(i));
			if (h.t_us > g.seal.t_us) bad("a block from after its seal");
		}
		if (first && !is_key) bad("an epoch without a key group");
		if (is_key) key_at = start;
		if (start - key_at > 4000000 + 250000) bad("no key group for " + std::to_string(start - key_at) + " us");
		before = g.seal.epoch;
		start = g.seal.t_us;
	}
	// And what the tools will say about it.
	SStructure s;
	const uint32_t state = CheckStructure(f.file, s, nullptr, nullptr);
	if (state != (uint32_t)(f.closed ? ST_CLOSED : ST_NOT_CLOSED)) bad("CheckStructure says " + std::to_string(state) + ", block " + std::to_string(s.altered_seq));
	if (s.seals != f.groups.size() || s.sealed_end != f.seal_end) bad("CheckStructure counts other seals");
	return f;
}

// Opens the sealed stream and checks its rules (srm_sealed_test has the details). The types of the items, 'N' and 'E' for
// the END of a snapshot and of the take; "?" and a reason when it does not open.
static std::string sealed_items(const STakeFile& f, STakeKeys* keys_out = nullptr)
{
	std::string out;
	STakeKeys keys = STakeKeys();
	SSha256 state = SSha256();
	std::vector<uint8_t> plain;
	SSealedTwin t = SSealedTwin();
	uint32_t next = 0;
	bool open = false;
	CInflater z;
	for (const SRec& r : f.recs)
	{
		if (r.block != BT_SEALED) continue;
		if (!open)
		{
			SSealedOpen o;
			SPublicKey e;
			if (r.type != SEALED_OPEN || r.group || !Decode(r.body.data(), r.body.size(), o) || o.status) return "?OPEN";
			memcpy(e.xy, o.ephemeral, 64);
			if (!OpenTakeKeys(g_holder, f.prologue.take_id, e, keys)) return "?keys";
			if (keys_out) *keys_out = keys;
			state = SealStateFirst(f.prologue.take_id, Sha256(f.head.data(), f.head.size()));
			open = true;
		}
		else if (r.type == SEALED_TWIN)
		{
			if (!plain.empty() || !Decode(r.body.data(), r.body.size(), t) || t.bundle != next++) return "?TWIN";
		}
		else
		{
			SSealedPart p;
			if (r.type != SEALED_PART || !Decode(r.body.data(), r.body.size(), p) || p.bundle != t.bundle || p.piece * (size_t)kSealedPiece != plain.size()) return "?PART";
			uint8_t k[32], nonce[12], aad[kSealedAadSize];
			BundleKey(keys, t.bundle, t.a, k);
			SealedNonce(p.piece, nonce);
			SealedAad(f.prologue.take_id, p.bundle, p.piece, p.flags, aad);
			plain.resize(plain.size() + p.n);
			if (!AeadOpen(k, nonce, aad, sizeof(aad), p.bytes, p.n, &plain[plain.size() - p.n], p.tag)) return "?tag";
			if (!(p.flags & SPF_LAST)) continue;
			STwin twin;
			SSha256 named;
			memcpy(twin.a, t.a, 32);
			memcpy(twin.b, t.b, 32);
			state = SealStateNext(state, t.bundle, Sha256(plain.data(), plain.size()));
			if (!OpenTwin(keys, t.bundle, twin, named) || memcmp(named.b, state.b, 32)) return "?state";
			uint32_t raw;
			memcpy(&raw, plain.data(), 4);
			if (raw > kSealedMaxItems) return "?raw";
			std::vector<uint8_t> items(raw + 1);
			if (!z.DecompressPadded(&plain[4], plain.size() - 4, items.data(), raw)) return "?inflate";
			CSealedItems walk(items.data(), raw);
			SSealedItem v;
			while (walk.Next(v)) out += v.type == SI_END ? (v.bytes[0] == SEK_SNAPSHOT ? 'N' : 'E') : (char)('a' + v.type);
			if (walk.Bad()) return "?items";
			out += '|';
			plain.clear();
		}
	}
	return plain.empty() ? out : "?cut";
}

struct SNumbered { uint32_t source, number; uint64_t t; size_t size; };

// Decodes the numbered records with their bases.
static std::vector<SNumbered> numbered(const STakeFile& f)
{
	std::vector<SNumbered> out;
	uint32_t base[8];
	int block = -1;
	for (const SRec& r : f.recs)
	{
		if (r.block != BT_INPUT || r.type != REC_NUMBERED) continue;
		if (r.at != block) memset(base, 0, sizeof(base));
		block = r.at;
		CByteReader b(r.body.data(), r.body.size());
		const uint8_t source = b.U8();
		base[source & 7] += (uint32_t)b.Vu();
		out.push_back(SNumbered{ source, base[source & 7], r.t, b.Left() });
	}
	return out;
}

// Every key group alone gives the same table as everything before it, and so does the rest of the take.
static void check_table(const STakeFile& f, const std::string& what)
{
	std::map<uint32_t, uint32_t> all, fresh;
	int group = -1;
	uint32_t epoch = 0;
	int keys = 0;
	for (const SRec& r : f.recs)
	{
		if (r.block != BT_WORLD) continue;
		if (r.epoch != epoch) { all.clear(); fresh.clear(); epoch = r.epoch; }
		if (r.group != group)
		{
			group = r.group;
			if (f.groups[group].seal.flags & SEF_KEY_GROUP) { fresh.clear(); ++keys; }
		}
		uint32_t v[2];
		memcpy(v, r.body.data(), 8);
		all[v[0]] = fresh[v[0]] = v[1];
		// The whole table has been read when the next group begins; at the end of each group both are equal.
		const bool last = &r == &f.recs.back() || (&r + 1)->group != group || (&r + 1)->block != BT_WORLD;
		if (last) check(all == fresh, what + ": table after group " + std::to_string(group));
	}
	check(keys > 0, what + ": key groups with a table");
}

static bool find_evt(const STakeFile& f, uint8_t type, int* count = nullptr, const SRec** out = nullptr)
{
	int n = 0;
	for (const SRec& r : f.recs) if (r.block == BT_EVT && r.type == type) { ++n; if (out) *out = &r; }
	if (count) *count = n;
	return n != 0;
}

// ---------------------------------------------------------------------------------------------
// Driving the writer
// ---------------------------------------------------------------------------------------------

static std::wstring g_folder;		// the demos folder of the running test
static uint32_t g_ordinal = 0;

static void wipe(const std::wstring& folder)
{
	WIN32_FIND_DATAW d;
	const HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &d);
	if (h == INVALID_HANDLE_VALUE) return;
	do
	{
		const std::wstring name = d.cFileName;
		if (name == L"." || name == L"..") continue;
		if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) wipe(folder + L"\\" + name);
		else DeleteFileW((folder + L"\\" + name).c_str());
	}
	while (FindNextFileW(h, &d));
	FindClose(h);
	RemoveDirectoryW(folder.c_str());
}

static std::vector<std::wstring> files(const std::wstring& folder)
{
	std::vector<std::wstring> out;
	WIN32_FIND_DATAW d;
	const HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &d);
	if (h == INVALID_HANDLE_VALUE) return out;
	do if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(folder + L"\\" + d.cFileName);
	while (FindNextFileW(h, &d));
	FindClose(h);
	return out;
}
static std::vector<std::wstring> held() { return files(g_folder + L"\\_unsaved"); }
static std::vector<std::wstring> saved() { return files(g_folder); }
static bool ends_with(const std::wstring& s, const std::wstring& e) { return s.size() >= e.size() && s.substr(s.size() - e.size()) == e; }

static std::wstring temp_root()
{
	wchar_t t[MAX_PATH];
	GetTempPathW(MAX_PATH, t);
	return std::wstring(t) + L"srm_writer_test_" + std::to_wstring(GetCurrentProcessId());
}

struct SOpen
{
	STakeOpen open;
	uint8_t head[4096];
	SOpen(uint64_t qpc, uint64_t frequency)
	{
		memset(&open, 0, sizeof(open));
		RandomBytes(open.prologue.take_id, 16);
		memset(open.prologue.process_id, 7, 16);
		open.prologue.ordinal = g_ordinal++;
		CHeadWriter w;
		w.Begin(head, sizeof(head));
		const char text[] = "schema=1\nbuilt=2026-12-14\n";
		w.Text(HT_SCHEMA, text, sizeof(text) - 1);
		const uint8_t prev[48] = {};
		w.Bin(HT_PREV, prev, sizeof(prev));
		SHeadClock c = SHeadClock();
		c.qpc = qpc;
		c.qpc_frequency = frequency;
		c.utc_filetime = 134100000000000000ull;		// 12 December 2025, 08:00
		c.bias_min = -60;
		uint8_t body[128];
		w.Bin(HT_CLOCK, body, Encode(c, body, sizeof(body)));
		w.Bin(HT_PRIVACY, "\1\0\0\0", 4);
		open.head = head;
		open.head_bytes = (uint32_t)w.Size();
		check(w.Ok(), "the head of the test");
	}
};

static STakeDecision decision(uint32_t actions, uint8_t reason = 0, uint64_t rta_s = 0, bool finished = false)
{
	STakeDecision d = STakeDecision();
	d.actions = actions;
	d.end_reason = reason;
	d.run.has_run = rta_s != 0;
	d.run.finished = finished;
	d.run.rta_us = rta_s * 1000000;
	return d;
}

static void push_numbered(uint32_t source, uint32_t number, uint32_t extra = 0)
{
	const uint32_t h[2] = { source, number };
	static const std::vector<uint8_t> zero(1 << 20);
	RingPush(RT_NUMBERED, RingStamp(), h, sizeof(h), zero.data(), extra);
}
static void push_table(uint32_t key, uint32_t value) { const uint32_t v[2] = { key, value }; RingPush(RT_TABLE, RingStamp(), v, sizeof(v)); }
static void push_text(uint8_t kind, const std::string& s) { RingPush(RT_TEXT, RingStamp(), &kind, 1, s.data(), (uint32_t)s.size()); }
static void push_frame(uint32_t flags) { RingPush(RT_FRAME_FACT, RingStamp(), &flags, 4); }
static void push_state(uint8_t flags = 0, uint64_t features = 0)
{
	SEvtState s = SEvtState();
	s.flags = flags;
	s.features = features;
	s.tf.split_index = -1;
	RingPush(RT_STATE, RingStamp(), &s, sizeof(s));
}
template <class T> static void push_event(uint8_t type, const T& v)
{
	uint8_t body[128];
	RingPush(RT_EVENT, RingStamp(), &type, 1, body, (uint32_t)Encode(v, body, sizeof(body)));
}

static void sync() { check(WriterTestSync(20000), "the writer answers"); }
static void step(uint64_t us) { g_time += us * 10; sync(); }

static std::vector<SWriterEvent> events()
{
	std::vector<SWriterEvent> out;
	SWriterEvent e;
	while (WriterPoll(e)) out.push_back(e);
	return out;
}
static std::string kinds(const std::vector<SWriterEvent>& v)
{
	std::string s;
	for (const SWriterEvent& e : v) s += std::to_string(e.kind);
	return s;
}
static void expect_events(const std::string& want, const std::string& what)
{
	const std::string got = kinds(events());
	check(got == want, what + ": events " + got + ", expected " + want);
}

static const SWriterLimits kLimits = { 3, 1ull << 40, 1000, 1ull << 40, 10 };

static void begin(const wchar_t* name, const SWriterTest& t = kFake, bool keep_files = false)
{
	g_folder = temp_root() + L"\\" + name;
	if (!keep_files) wipe(g_folder);
	g_time = kStart;
	g_slept = 0;
	g_write_mode = 0;
	g_room = 1ull << 50;
	WriterTest(t);
	WriterSetLimits(kLimits);
	check(WriterStart(g_folder.c_str()), "the writer starts");
	events();
}

static void start_take(uint32_t more = 0)
{
	const SOpen o(g_time, kFrequency);
	WriterDecision(decision(TA_START | more), &o.open, nullptr);
	push_state();
}
static void end_take(uint8_t reason = TER_STOP, uint64_t rta_s = 0) { WriterDecision(decision(TA_END, reason, rta_s), nullptr, nullptr); }

static SWriterStatus status() { SWriterStatus s; WriterStatus(s); return s; }

// ---------------------------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------------------------

static void test_ring()
{
	check(!RingPush(RT_NUMBERED, 1, "x", 1) && !BlobPush(1, "x", 1, true), "nothing is open");
	check(RingOpen(nullptr), "the ring opens");
	SRingBatch b;
	SRingRecord r;
	const uint8_t* p;
	RingSwap(b);
	check(!RingNext(b, r, p), "empty");

	// Two parts, odd lengths, order, alignment.
	uint32_t dropped = 0;
	for (int round = 0; round < 50; ++round)
	{
		std::vector<std::string> want;
		for (int i = 0; i < 100; ++i)
		{
			const std::string a(i % 13, (char)('a' + i % 26)), c(i % 7, 'z');
			check(RingPush((uint16_t)(0x100 + i), 1000 + i, a.data(), (uint32_t)a.size(), c.data(), (uint32_t)c.size()), "room");
			want.push_back(a + c);
		}
		RingSwap(b);
		for (int i = 0; i < 100; ++i)
		{
			const bool good = RingNext(b, r, p) && r.type == 0x100 + i && r.qpc == 1000u + i && r.thread == (uint16_t)GetCurrentThreadId() &&
				std::string((const char*)p, r.len) == want[i] && ((uintptr_t)p & 7) == 0;
			if (!good) { check(false, "record " + std::to_string(i)); break; }
		}
		check(!RingNext(b, r, p), "no more records");
	}

	// Full: the losses are counted at their place, small records go on, control records have room of their own.
	const std::vector<uint8_t> big(1 << 20);
	int fitted = 0;
	while (RingPush(RT_NUMBERED, 5, big.data(), (uint32_t)big.size())) ++fitted;
	++dropped;
	check(fitted == 7, "megabytes in a buffer of 8: " + std::to_string(fitted));
	for (int i = 0; i < 4; ++i, ++dropped) check(!RingPush(RT_NUMBERED, 6 + i, big.data(), (uint32_t)big.size()), "still full");
	check(RingPush(RT_NUMBERED, 20, "small", 5), "a small one fits");
	while (RingPush(RT_NUMBERED, 21, big.data(), 1000)) {}
	++dropped;
	int control = 0;
	while (RingPush(RT_CONTROL + 1, 22, big.data(), 17000)) ++control;
	++dropped;
	check(control >= 14, "control records when the ring is full: " + std::to_string(control));
	while (RingPush(RT_CONTROL + 1, 23, "", 0)) {}
	++dropped;
	check(!RingPush(RT_CONTROL + 1, 24, big.data(), 0xFFFFFFFF, big.data(), 0xFFFFFFFF), "lengths whose sum overflows");
	++dropped;
	eq(RingDropped(), dropped, "dropped records");
	RingSwap(b);
	uint32_t seen = 0, markers = 0;
	std::vector<uint32_t> at;
	uint64_t first_qpc = 0;
	while (RingNext(b, r, p))
	{
		if (r.type != RT_DROPPED) continue;
		uint32_t n;
		memcpy(&n, p, 4);
		if (!markers++) { eq(n, 5, "the first gap"); first_qpc = r.qpc; }
		seen += n;
	}
	eq(first_qpc, 5, "the gap stands at the time of its first record");
	eq(seen, dropped, "every loss is in the batch");
	RingSwap(b);
	check(!RingNext(b, r, p), "empty again");

	// Filled to the last record: the marker of a loss still has its place behind it.
	while (RingPush(RT_CONTROL + 1, 25, "", 0)) {}
	++dropped;
	RingSwap(b);
	check(b.n <= kRingBuffer && b.n + 48 > kRingBuffer, "records and marker stay inside of the buffer: " + std::to_string(b.n));
	uint32_t last_type = 0;
	while (RingNext(b, r, p)) last_type = r.type;
	eq(last_type, RT_DROPPED, "the marker comes last");
	eq(RingDropped(), dropped, "and counts once");

	// Blob path: pieces, wrap, refusal, limit.
	uint32_t ref, n;
	bool last;
	uint32_t wrote = 0, read = 0, refused = 0;
	std::vector<uint8_t> piece(kBlobPiece);
	uint32_t seed = 1;
	auto next = [&](uint32_t m) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % m; };
	std::vector<uint32_t> sizes;
	for (int i = 0; i < 3000; ++i)
	{
		const uint32_t size = next(4) ? next(kBlobPiece + 1) : next(20);
		memset(piece.data(), (int)(wrote & 0xFF), size);
		if (BlobPush(wrote, piece.data(), size, (wrote & 1) != 0)) { sizes.push_back(size); ++wrote; }
		else ++refused;
		for (uint32_t k = next(100) < 70 ? 1 : 0; k && BlobFront(BlobHead(), ref, p, n, last); --k)
		{
			const bool good = ref == read && n == sizes[read] && last == ((read & 1) != 0) && (!n || (p[0] == (read & 0xFF) && p[n - 1] == (read & 0xFF)));
			if (!good) check(false, "piece " + std::to_string(read));
			++read;
			BlobPop();
		}
	}
	check(refused > 10 && read > 500, "the path was full and wrapped");
	eq(BlobRefused(), refused, "refused pieces");
	const uint64_t mark = BlobHead();
	while (BlobFront(mark, ref, p, n, last)) { check(ref == read, "order"); ++read; BlobPop(); }
	eq(read, wrote, "all pieces");
	const bool two = BlobPush(1, "abc", 3, false) && BlobPush(2, "", 0, true);
	check(two && !BlobFront(mark, ref, p, n, last), "nothing before the limit");
	check(BlobFront(mark + 1, ref, p, n, last) && ref == 1 && n == 3, "the piece at the limit");
	BlobPop();
	check(!BlobFront(mark + 1, ref, p, n, last), "the next one lies behind it");
	check(BlobFront(BlobHead(), ref, p, n, last) && ref == 2 && !n && last, "an empty last piece");
	check(!BlobPush(3, piece.data(), kBlobPiece + 1, true), "a piece over the limit");
	check(RingUsable(10), "no lock is held");
	RingClose();
	check(!RingPush(RT_NUMBERED, 1, "x", 1) && !BlobPush(1, "x", 1, true), "closed");
}

static void test_group()
{
	CGroupOut out;
	SPrivacyNames names = SPrivacyNames();
	strcpy_s(names.user, "marek");
	check(out.TakeStart(names, 1000, 3000000000ull), "TakeStart");
	eq(out.TimeUs(999), 0, "a time before the start");
	eq(out.TimeUs(1000 + 3000000000ull * 36000 + 1500000000ull), 36000500000ull, "10 hours at 3 GHz");
	check(out.BlockStart(BT_CAM), "a new block");
	out.Now(100);
	check(out.Put(BT_CAM, 50, 1, "a", 1) && out.Put(BT_CAM, 40, 2, "b", 1) && out.Put(BT_CAM, 500, 3, "", 0), "Put");
	check(!out.BlockStart(BT_CAM) && out.BlockStart(BT_WORLD), "per stream");
	eq(out.Dict(DK_SECTION, "wpn_ak74", 8), 1, "first id");
	eq(out.Dict(DK_VISUAL, "wpn_ak74", 8), 2, "another kind is another entry");
	eq(out.Dict(DK_SECTION, "wpn_ak74", 8), 1, "the old id");
	eq(out.Dict(DK_TEXT, "marek was here", 14), 3, "a text");
	eq(out.Dict(DK_TEXT, "", 0), 4, "an empty text");
	eq(out.Dict(DK_SECTION, "", 0), 0, "an empty name");
	eq(out.Dict(DK_VISUAL, "..\\x", 4), 0, "a bad name");
	eq(out.TakeRefused(), 2, "refused strings");
	eq(out.TakeRefused(), 0, "the count starts again");
	const char* s;
	uint32_t n;
	check(out.Text(3, s, n) && std::string(s, n) == "%user% was here", "the treated text");
	check(!out.Text(0, s, n) && !out.Text(5, s, n), "ids that do not exist");
	const size_t bound = out.Bound();
	SGroupBlock b;
	size_t size = 0;
	check(out.Block(b) && b.type == BT_DICT && b.records == 4 && !b.cont && b.t_us == 100, "DICT first");
	size += b.size;
	check(out.Block(b) && b.type == BT_CAM && b.records == 3 && b.t_us == 50, "then CAM");
	size += b.size;
	check(b.size == 11 && !memcmp(b.payload, "\0\1\1a\0\2\1b\x32\3\0", 11), "a time that runs back is raised, one from the future lowered");
	check(!out.Block(b), "no more blocks");
	check(size + 2 * kBlockHeaderSize <= bound, "Bound");
	out.Open(7);
	eq(out.Epoch(), 7, "epoch");
	check(out.BlockStart(BT_CAM) && !out.Block(b), "a new group is empty");
	eq(out.Dict(DK_SECTION, "wpn_ak74", 8), 1, "the dictionary goes on");
	out.Open(7);
	check(out.Put(BT_CAM, 20, 1, "a", 1) && out.Block(b) && b.t_us == 100, "no record from before the group");

	// Splitting: BlockStart says before every record whether it opens a block.
	out.Open(7);
	const std::vector<uint8_t> body(1000);
	std::vector<int> starts;
	for (int i = 0; i < 700; ++i)
	{
		if (out.BlockStart(BT_UI2D)) starts.push_back(i);
		out.Put(BT_UI2D, 100, 1, body.data(), body.size());
	}
	int first = 0;
	size_t blocks = 0;
	for (; out.Block(b); ++blocks)
	{
		check(blocks < starts.size() && starts[blocks] == first && b.cont == (blocks != 0), "block " + std::to_string(blocks) + " starts where it was said");
		check(b.size >= kSplitRaw || first + (int)b.records == 700, "closed at 256 KiB");
		first += b.records;
	}
	eq(blocks, 3, "blocks");
	out.Open(7);
	const std::vector<uint8_t> huge(kSplitRaw);
	check(out.Put(BT_UI2D, 1, 1, huge.data(), huge.size()) && out.BlockStart(BT_UI2D), "the largest record fills a block");
	check(!out.Put(BT_UI2D, 1, 1, huge.data(), huge.size() + 1), "one byte more");
	eq(out.TakeLost(), 1, "is counted");
	int puts = 0;
	while (out.Put(BT_UI2D, 1, 1, huge.data(), huge.size())) ++puts;
	check(puts > 90 && puts < 130 && out.Bytes() <= 32u << 20, "the group stops at 32 MiB: " + std::to_string(puts));
	eq(out.TakeLost(), 1, "and counts");
	uint32_t ids = 0;
	for (int i = 0; i < 20000 && out.Dict(DK_NAME, ("n" + std::to_string(i)).c_str(), 1 + std::to_string(i).size()); ++i) ++ids;
	check(ids < 20000 && out.TakeRefused() == 1, "no room for an entry either");
	out.Closing();
	check(out.Put(BT_EVT, 1, EVT_GAP, "\1", 1), "but for the writer itself when it closes the group");
	for (blocks = 0; out.Block(b); ++blocks) {}
	eq(blocks, (uint64_t)puts + (ids ? 3 : 2), "all of them come out");
	out.Open(7);
	eq(out.Dict(DK_NAME, "new", 3), 5 + ids, "a refused entry leaves no hole");

	// A full dictionary: 262 144 entries.
	out.TakeStart(names, 0, 1);
	uint32_t wrong = 0;
	for (uint32_t i = 1; i <= kMaxDictId + 10; ++i)
	{
		const std::string t = "n" + std::to_string(i);
		const uint32_t id = out.Dict(DK_NAME, t.data(), t.size());
		if (id != (i <= kMaxDictId ? i : 0)) ++wrong;
		if (i % 10000 == 0) out.Open(0);
	}
	for (uint32_t i = 1; i <= kMaxDictId; i += 97)
	{
		const std::string t = "n" + std::to_string(i);
		if (out.Dict(DK_NAME, t.data(), t.size()) != i) ++wrong;
	}
	eq(wrong, 0, "ids of a full dictionary");
	eq(out.TakeRefused(), 10, "entries over the limit");
	out.TakeStart(names, 0, 1);
	eq(out.Dict(DK_NAME, "n5", 2), 1, "a new take starts a new dictionary");
}

// The address table of this program: calloc of the code under test goes to another function. Gives the old one.
typedef void*(__cdecl* FnCalloc)(size_t, size_t);
static FnCalloc swap_calloc(FnCalloc to)
{
	uint8_t* const base = (uint8_t*)GetModuleHandleW(nullptr);
	const IMAGE_NT_HEADERS* const nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
	const DWORD at = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
	for (const IMAGE_IMPORT_DESCRIPTOR* d = (const IMAGE_IMPORT_DESCRIPTOR*)(base + at); d->Name; ++d)
	{
		const IMAGE_THUNK_DATA* name = (const IMAGE_THUNK_DATA*)(base + d->OriginalFirstThunk);
		IMAGE_THUNK_DATA* entry = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
		for (; name->u1.AddressOfData; ++name, ++entry)
		{
			if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) continue;
			if (strcmp((const char*)((const IMAGE_IMPORT_BY_NAME*)(base + name->u1.AddressOfData))->Name, "calloc")) continue;
			DWORD old;
			if (!VirtualProtect(entry, sizeof(*entry), PAGE_READWRITE, &old)) return nullptr;
			const FnCalloc before = (FnCalloc)(uintptr_t)entry->u1.Function;
			entry->u1.Function = (DWORD)(uintptr_t)to;
			VirtualProtect(entry, sizeof(*entry), old, &old);
			return before;
		}
	}
	return nullptr;
}
static void* __cdecl no_calloc(size_t, size_t) { return nullptr; }

// No memory for a larger hash table: entries are refused and counted, and nothing hangs.
static void test_dict_memory()
{
	CGroupOut out;
	check(out.TakeStart(SPrivacyNames(), 0, 1), "TakeStart");
	auto id_of = [&](uint32_t i) { const std::string t = "n" + std::to_string(i); return out.Dict(DK_NAME, t.data(), t.size()); };
	const FnCalloc real = swap_calloc(no_calloc);
	check(real != nullptr, "calloc is replaced (build with /MD)");
	if (!real) return;
	uint32_t ids = 0, wrong = 0;
	for (uint32_t i = 1; i <= 20000; ++i)
	{
		const uint32_t id = id_of(i);
		if (id && id != ++ids) ++wrong;
		if (i % 1000 == 0) out.Open(0);
	}
	for (uint32_t i = 1; i <= ids; ++i) if (id_of(i) != i) ++wrong;
	swap_calloc(real);
	eq(wrong, 0, "ids without memory");
	check(ids > 4096 && ids < 8192, "entries in the small table: " + std::to_string(ids));
	eq(out.TakeRefused(), 20000 - ids, "refused entries");
	eq(id_of(20001), ids + 1, "with memory again the dictionary goes on");
	for (uint32_t i = 1; i <= ids; ++i) if (id_of(i) != i) ++wrong;
	eq(wrong, 0, "ids after the table has grown");
}

static void test_basic()
{
	begin(L"basic");
	SWriterStatus s = status();
	check(!s.take_open && !s.held_take && !s.old_file, "status before the first take");
	push_numbered(0, 999);			// no take: belongs to nobody
	start_take();
	uint32_t n = 0;
	for (int i = 0; i < 105; ++i)
	{
		push_numbered(0, ++n);
		push_table(i % 5, i);
		push_frame(FRF_LEVEL_READY);
		if (i == 33) push_text(DK_SECTION, "wpn_ak74");
		if (i == 34) push_text(DK_TEXT, "hello");
		if (i == 50) { push_text(DK_SECTION, "a:b"); RingPush(RT_TOO_LONG, RingStamp(), "x", 1); }
		step(100000);
	}
	s = status();
	check(s.take_open && !s.held_take && s.t_us == 10500000 && s.seals == 10 && s.dropped == 4, "status of a running take: " + std::to_string(s.t_us) + " us, " +
		std::to_string(s.seals) + " seals, " + std::to_string(s.dropped) + " dropped");
	end_take();
	check(status().held_take, "held from the decision on");
	sync();
	s = status();
	check(!s.take_open && s.held_take && !s.old_file, "status after the end");
	push_numbered(0, 999);
	step(1000000);
	const std::vector<std::wstring> h = held();
	check(h.size() == 1 && ends_with(h[0], L".srdm") && saved().empty(), "one held take");
	if (h.empty()) return;
	const STakeFile f = read_take(h[0], "basic");
	check(f.closed && f.end.reason == TER_STOP && f.end.dropped == 4, "END");
	eq(f.groups.size(), 11, "a group per second");
	for (size_t i = 0; i < f.groups.size(); ++i)
	{
		eq(f.groups[i].seal.t_us, i < 10 ? (i + 1) * 1000000 : 10500000, "time of seal " + std::to_string(i));
		eq((f.groups[i].seal.flags & SEF_KEY_GROUP) ? 1 : 0, i % 4 == 0, "key group " + std::to_string(i));
		eq(f.groups[i].seal.clock[0], kStart + f.groups[i].seal.t_us * 10, "clock tuple");
		check(!(f.groups[i].seal.flags & SEF_LOADING), "no loading phase");
	}
	check(!memcmp(s.chain.b, f.groups.at(9).seal.chain.b, 32), "the chain of the status is the one in the last seal");
	const std::vector<SNumbered> v = numbered(f);
	bool good = v.size() == 105;
	for (size_t i = 0; i < v.size() && good; ++i) good = v[i].number == i + 1 && v[i].t == i * 100000;
	check(good, "every fact with its time: " + std::to_string(v.size()));
	check_table(f, "basic");
	// STATE opens the EVT block of every key group.
	for (size_t i = 0; i < f.groups.size(); i += 4)
	{
		const SRec* first = nullptr;
		for (const SRec& r : f.recs) if (!first && r.group == (int)i && r.block == BT_EVT) first = &r;
		check(first && first->type == EVT_STATE, "STATE in group " + std::to_string(i));
	}
	int notes = 0;
	const SRec* note = nullptr;
	SEvtNote nv;
	check(find_evt(f, EVT_NOTE, &notes, &note) && notes == 1 && Decode(note->body.data(), note->body.size(), nv) && nv.kind == NOTE_DICT_FULL && nv.count == 1,
		"a refused name is noted");
	CHeadReader tags;
	const uint8_t* p;
	size_t size;
	check(tags.Open(f.head.data(), f.head.size()) && !tags.Find(HT_CERTIFICATE, p, size) && !tags.Find(HT_SIGNATURE, p, size), "a developer build has no tags 4 and 15");
	check(tags.Find(HT_PREV, p, size) && size == 48 && !memcmp(p, std::string(48, '\0').data(), 48), "no take before");
	check(tags.Find(HT_PRIVACY, p, size) && tags.Find(HT_SCHEMA, p, size), "the tags of the recorder");

	// Save it.
	WriterDecision(decision(TA_MOVE_HELD), nullptr, "My Demo!");
	sync();
	const std::vector<SWriterEvent> e = events();
	check(kinds(e) == "4" && ends_with(e[0].path, L"\\my_demo.srdm") && saved().size() == 1 && held().empty() && !status().held_take, "saved");
	WriterDecision(decision(TA_MOVE_HELD), nullptr, nullptr);
	WriterDecision(decision(TA_NOTHING_TO_SAVE), nullptr, nullptr);
	sync();
	expect_events("55", "nothing to save");
	WriterStop();
	check(!WriterTestSync(10), "stopped");
	WriterStop();
	check(read_take(saved()[0], "basic, moved").good, "the moved file");
}

// What the seals and the END say besides the records.
static void test_flags()
{
	begin(L"flags");
	start_take();
	SEvtState s = SEvtState();
	s.tf.split_index = -1;
	s.features = 1ull << 3;
	push_event(EVT_STATE, s);
	step(1000000);
	const SEvtFeature feature = { 40, 0, 0 };
	push_event(EVT_FEATURE, feature);
	g_preempted = true;
	step(1000000);
	g_preempted = false;
	s.features = 1ull << 1;			// a bit that is gone later was set all the same
	push_event(EVT_STATE, s);
	step(1000000);
	end_take();
	sync();
	STakeFile f = read_take(held().at(0), "flags");
	eq(f.end.features, 1ull << 1 | 1ull << 3 | 1ull << 40, "every feature of the take is in its END");
	std::string seals;
	for (const SGroupInfo& g : f.groups) seals += g.seal.flags & SEF_PREEMPTED ? 'P' : '.';
	check(seals == ".P..", "a clock sample that took too long is marked: " + seals);
	WriterDecision(decision(TA_DELETE_HELD), nullptr, nullptr);
	start_take();
	step(100000);
	end_take();
	sync();
	eq(read_take(held().at(0), "flags, next").end.features, 0, "the next take begins without them");
	WriterStop();
}

static void test_epochs()
{
	begin(L"epochs");
	start_take();
	uint32_t n = 0;
	auto run = [&](int tenths) { for (int i = 0; i < tenths; ++i) { push_numbered(0, ++n); push_table(n % 3, n); push_frame(FRF_LEVEL_READY); step(100000); } };
	run(13);
	// In the middle of a batch: the records before and behind it go into different groups.
	push_numbered(0, ++n);
	const SEvtKernel kernel = { KERNEL_START, 0, 0 };
	push_event(EVT_KERNEL, kernel);
	push_state(STF_LOADING);
	WriterEpoch();
	push_numbered(0, ++n);
	step(3000000);		// loading: nothing happens for 3 s
	step(3000000);
	push_frame(0);
	step(500000);
	push_frame(FRF_LEVEL_READY);
	push_state(STF_LEVEL_READY);
	step(500000);
	run(5);
	WriterKey();
	run(40);
	WriterEpoch();
	WriterEpoch();
	run(5);
	end_take(TER_QUIT);
	sync();
	const STakeFile f = read_take(held().at(0), "epochs");
	eq(f.end.epoch, 3, "epochs");
	check_table(f, "epochs");
	const std::vector<SNumbered> v = numbered(f);
	eq(v.size(), n, "every record");
	std::string loading, key;
	for (const SGroupInfo& g : f.groups)
	{
		loading += g.seal.flags & SEF_LOADING ? 'L' : '.';
		key += g.seal.flags & SEF_KEY_GROUP ? 'K' : '.';
	}
	check(loading == ".LLLL.......", "loading phases " + loading);
	check(key == "K.K.K.K...KK", "key groups " + key);
	CIndexView view;
	check(view.Open(f.index.data(), f.index.size()), "INDEX");
	std::string segments;
	SIndexSegment s;
	for (uint32_t i = 0; i < view.Segments(); ++i) if (view.Segment(i, s)) segments += "mLvsg"[s.kind];
	check(segments.substr(0, 3) == "mLv", "segments " + segments);

	// A frame from before the load does not end it, although its block stands behind that of the KERNEL record.
	const SOpen o(g_time, kFrequency);
	WriterDecision(decision(TA_START), &o.open, nullptr);
	push_frame(FRF_LEVEL_READY);
	step(100000);
	push_event(EVT_KERNEL, kernel);
	WriterEpoch();
	step(2000000);
	step(2000000);
	push_frame(FRF_LEVEL_READY);
	step(1000000);
	step(1000000);
	end_take();
	sync();
	for (const std::wstring& path : held())
	{
		const STakeFile t = read_take(path, "load");
		if (t.end.reason != TER_STOP) continue;
		loading.clear();
		for (const SGroupInfo& g : t.groups) loading += g.seal.flags & SEF_LOADING ? 'L' : '.';
		check(loading == "LLLL..", "loading phases without a STATE " + loading);
	}
	WriterStop();
}

// Several threads with the real clock, no loss.
static void test_threads()
{
	SWriterTest real = SWriterTest();
	begin(L"threads", real);
	LARGE_INTEGER f, q;
	QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&q);
	const SOpen o((uint64_t)q.QuadPart, (uint64_t)f.QuadPart);
	WriterDecision(decision(TA_START), &o.open, nullptr);
	push_state();
	std::atomic<bool> stop(false);
	std::atomic<uint32_t> files_sent(0), files_refused(0);
	std::vector<std::thread> threads;
	uint32_t last[4] = {};
	for (int k = 0; k < 3; ++k)
		threads.emplace_back([&, k] {
			while (!stop)
			{
				for (int i = 0; i < 40; ++i)
				{
					const uint32_t h[2] = { (uint32_t)k, ++last[k] };
					static const uint8_t zero[256] = {};
					if (!RingPush(RT_NUMBERED, RingStamp(), h, 8, zero, last[k] % 200)) --last[k];
				}
				Sleep(1);
			}
		});
	std::vector<uint8_t> bytes(700000);
	for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = (uint8_t)(i * i >> 7);
	const SSha256 want = Sha256(bytes.data(), bytes.size());
	threads.emplace_back([&] {
		for (uint32_t ref = 1; !stop; ++ref)
		{
			RingPush(RT_FILE, RingStamp(), &ref, 4);
			bool good = true;
			for (uint32_t at = 0; at < bytes.size() && good; at += kBlobPiece)
			{
				const uint32_t n = (uint32_t)(bytes.size() - at < kBlobPiece ? bytes.size() - at : kBlobPiece);
				good = BlobPush(ref, bytes.data() + at, n, at + n == bytes.size());
			}
			if (good) ++files_sent;
			else ++files_refused;
			Sleep(3);
		}
	});
	uint32_t t = 0, lag = 0;
	for (int i = 0; i < 450; ++i)
	{
		push_table(i % 7, ++t);
		push_frame(FRF_LEVEL_READY);
		const SWriterStatus s = status();
		if (s.lag_ms > lag) lag = s.lag_ms;
		if (i == 200) WriterEpoch();
		Sleep(10);
	}
	stop = true;
	for (std::thread& k : threads) k.join();
	end_take(TER_QUIT);
	WriterStop();
	const STakeFile take = read_take(held().at(0), "threads");
	check(take.closed, "closed by WriterStop");
	uint32_t next[4] = {};
	bool order = true;
	for (const SNumbered& v : numbered(take)) { order = order && v.number == next[v.source] + 1 && v.size == v.number % 200; next[v.source] = v.number; }
	check(order, "no record is missing or out of order");
	for (int k = 0; k < 3; ++k) eq(next[k], last[k], "all records of thread " + std::to_string(k));
	eq(take.end.dropped, 0, "nothing dropped");
	check_table(take, "threads");
	uint32_t hashed = 0, lost = 0;
	for (const SRec& r : take.recs)
	{
		if (r.block != BT_LEDGER) continue;
		if (r.type == REC_LOST_FILE) ++lost;
		else { ++hashed; if (memcmp(r.body.data() + 4, want.b, 32)) check(false, "hash of a file"); }
	}
	eq(hashed, files_sent, "every file is hashed");
	eq(lost, files_refused, "every refused file is known");
	uint64_t before = 0, widest = 0;
	for (const SGroupInfo& g : take.groups) { if (g.seal.t_us - before > widest) widest = g.seal.t_us - before; before = g.seal.t_us; }
	printf("  threads: %u records, %u files, %u groups, %zu bytes, longest time between seals %.3f s, lag up to %u ms\n",
		last[0] + last[1] + last[2], hashed, (uint32_t)take.groups.size(), take.file.b.size(), widest / 1e6, lag);
	check(widest < 3000000, "a seal per second");
}

// Waits for the watcher, which looks ten times a second; two seconds for a busy machine.
static bool gets_priority(HANDLE thread, int priority)
{
	for (int i = 0; i < 200; ++i) { if (GetThreadPriority(thread) == priority) return true; Sleep(10); }
	return false;
}

// A busy machine does not let the writer run (D.3): when the ring has waited more than 500 ms the watcher raises the
// writer, and the writer goes back below normal once it has caught up. Nothing here depends on a push.
static void test_priority()
{
	begin(L"priority");
	start_take();
	uint32_t n = 0;
	for (int i = 0; i < 30; ++i) { push_numbered(0, ++n); step(50000); }
	check(g_priority == THREAD_PRIORITY_BELOW_NORMAL, "below normal in the normal case");
	const HANDLE w = OpenThread(THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION, FALSE, g_writer_thread);
	check(w != nullptr, "a handle of the writer");

	// The writer stands inside a fact, as if it got no processor, and nobody pushes.
	auto hold = [&] { g_hold_fact = 1; push_numbered(0, ++n); while (g_hold_fact != 2) Sleep(1); };
	hold();
	g_time += 450000 * 10;
	Sleep(400);
	check(GetThreadPriority(w) == THREAD_PRIORITY_BELOW_NORMAL, "450 ms are no reason");
	g_time += 100000 * 10;
	check(gets_priority(w, THREAD_PRIORITY_NORMAL), "raised after more than 500 ms, without a push");
	// The writer puts its old priority back behind a lock (WriterCalm), and that can undo a raise.
	SetThreadPriority(w, THREAD_PRIORITY_BELOW_NORMAL);
	check(gets_priority(w, THREAD_PRIORITY_NORMAL), "and again when the raise was undone");
	g_time += 500000 * 10;
	check(gets_priority(w, THREAD_PRIORITY_HIGHEST), "above normal after more than a second");
	g_hold_fact = 0;
	sync();
	check(GetThreadPriority(w) == THREAD_PRIORITY_BELOW_NORMAL, "below normal again when the ring is empty");
	// The raise can land when the writer has just caught up.
	SetThreadPriority(w, THREAD_PRIORITY_HIGHEST);
	sync();
	sync();
	check(GetThreadPriority(w) == THREAD_PRIORITY_BELOW_NORMAL, "a raise that comes too late does not stay");

	// A thread that fails runs two cycles, one late and one in time: its own priority is not the writer's business.
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
	g_time += 600000 * 10;
	push_numbered(0, ++n);
	WriterFatal(false);
	check(GetThreadPriority(GetCurrentThread()) == THREAD_PRIORITY_LOWEST, "a failing thread is not raised");
	WriterFatal(false);
	check(GetThreadPriority(GetCurrentThread()) == THREAD_PRIORITY_LOWEST, "a failing thread is not set to below normal");
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
	end_take();
	sync();
	const std::vector<std::wstring> ended = held();
	check(ended.size() == 1, "one take");
	if (ended.empty()) { CloseHandle(w); WriterStop(); return; }
	const STakeFile f = read_take(ended[0], "priority");
	check(f.closed && numbered(f).size() == n, "the take is whole");

	// WriterStop: the game waits. The ring is not late here, and a lock of the writer undoes the first raise.
	start_take();
	sync();
	hold();
	std::thread stopper(WriterStop);
	check(gets_priority(w, THREAD_PRIORITY_NORMAL), "WriterStop raises the writer");
	SetThreadPriority(w, THREAD_PRIORITY_BELOW_NORMAL);
	check(gets_priority(w, THREAD_PRIORITY_NORMAL), "and the watcher does it again");
	g_end_priority = THREAD_PRIORITY_LOWEST;
	g_hold_fact = 0;
	stopper.join();
	check(g_end_priority == THREAD_PRIORITY_NORMAL, "the last cycle keeps it");
	CloseHandle(w);
}

// Another program takes every processor of the writer from before its start until after its end (playtest of S1-fix:
// 12 endless loops, seals 10.7 s apart). Here the process has processor 0 and one more, and two endless loops sit on that.
// For five seconds in the middle nobody pushes, like the main thread in a long frame.
static void test_starved()
{
	DWORD_PTR all, system, other = 0;
	GetProcessAffinityMask(GetCurrentProcess(), &all, &system);
	for (DWORD_PTR bit = 2; bit; bit <<= 1) { if (all & bit) other = bit; }
	if (!(all & 1) || !other) { printf("  starved: not run, it needs processor 0 and another one\n"); return; }
	SetProcessAffinityMask(GetCurrentProcess(), 1 | other);
	const DWORD_PTR old = SetThreadAffinityMask(GetCurrentThread(), 1);
	std::atomic<bool> stop(false);
	std::vector<std::thread> loops;
	for (int i = 0; i < 2; ++i)
		loops.emplace_back([&] { SetThreadAffinityMask(GetCurrentThread(), other); while (!stop) {} });
	Sleep(200);
	const DWORD t0 = GetTickCount();
	begin(L"starved", SWriterTest());
	const DWORD t1 = GetTickCount();
	LARGE_INTEGER f, q;
	QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&q);
	const SOpen o((uint64_t)q.QuadPart, (uint64_t)f.QuadPart);
	WriterDecision(decision(TA_START), &o.open, nullptr);
	push_state();
	uint32_t n = 0;
	for (DWORD t = 0; t < 11000; t = GetTickCount() - t1)
	{
		if (t < 3000 || t >= 8000) push_numbered(0, ++n, 2000);
		Sleep(10);
	}
	end_take(TER_QUIT);
	const DWORD t2 = GetTickCount();
	WriterStop();
	const DWORD t3 = GetTickCount();
	stop = true;
	for (std::thread& t : loops) t.join();
	SetThreadAffinityMask(GetCurrentThread(), old);
	SetProcessAffinityMask(GetCurrentProcess(), all);
	WriterStop();		// in case the first one gave up
	const std::vector<std::wstring> ended = held();
	check(ended.size() == 1, "starved: one take");
	if (ended.empty()) { printf("  starved: start %u ms, no take, stop %u ms\n", t1 - t0, t3 - t2); return; }
	const STakeFile take = read_take(ended[0], "starved");
	uint64_t before = 0, widest = 0;
	for (const SGroupInfo& g : take.groups) { if (g.seal.t_us - before > widest) widest = g.seal.t_us - before; before = g.seal.t_us; }
	printf("  starved: start %u ms, longest time between seals %.3f s, stop %u ms\n", t1 - t0, widest / 1e6, t3 - t2);
	check(widest < 3000000, "a seal every 3 seconds (X16) on a machine without a free processor");
	check(t1 - t0 < 2000, "the game does not wait for seconds when the writer starts");
	check(t3 - t2 < 2000, "nor when it stops");
	check(take.closed && numbered(take).size() == n && take.end.dropped == 0, "the take is whole");
}

// The producers are faster than the writer.
static void test_overflow()
{
	begin(L"overflow");
	start_take();
	for (int i = 0; i < 30; ++i) { push_numbered(0, i + 1); step(50000); }
	sync();
	g_slow_ms = 20;
	uint32_t n = 30, good = 30, bad = 0;
	const std::vector<uint8_t> zero(100000);
	for (int round = 0; round < 3; ++round)
	{
		for (int i = 0; i < 200; ++i)
		{
			const uint32_t h[2] = { 0, ++n };
			if (RingPush(RT_NUMBERED, RingStamp(), h, 8, zero.data(), (uint32_t)zero.size())) ++good;
			else ++bad;
			g_time += 1000 * 10;
		}
		Sleep(100);
	}
	check(bad > 100, "the ring was full: " + std::to_string(bad));
	const uint32_t dropped = RingDropped();
	end_take(TER_STOP);		// has to arrive although the ring is full
	g_slow_ms = 0;
	sync();
	eq(dropped, bad, "RingDropped");
	const STakeFile f = read_take(held().at(0), "overflow");
	check(f.closed, "the END arrived");
	const std::vector<SNumbered> v = numbered(f);
	eq(v.size(), good, "what went in came out");
	eq(f.end.dropped, bad, "what was lost is counted");
	eq(v.size() + f.end.dropped, n, "records in all");
	bool flagged = false;
	for (const SGroupInfo& g : f.groups) for (const SBlockHeader& h : g.blocks) flagged = flagged || (h.flags & BF_GAP);
	check(flagged && find_evt(f, EVT_GAP), "the gap shows");
	CIndexView view;
	SIndexSummary sum;
	check(view.Open(f.index.data(), f.index.size()) && view.Summary(sum) && sum.dropped == bad, "dropped records in the summary");
	// The time of a fact is not moved by the lag of the writer.
	uint64_t wrong = 0;
	for (const SNumbered& r : v) if (r.number > 30 && r.t != 1500000 + (uint64_t)(r.number - 31) * 1000) ++wrong;
	eq(wrong, 0, "times of late facts");
	WriterStop();
}

// Much more than a group should hold: blocks are split, groups closed early, one call writes more than a block.
static void test_flood()
{
	begin(L"flood");
	start_take();
	uint32_t n = 0;
	for (int i = 0; i < 1500; ++i)
	{
		push_numbered(i % 3, ++n, 20000 + i % 777);
		if (i % 300 == 299) sync();
	}
	const uint32_t many[2] = { 200000, 0 };
	RingPush(RT_MANY, RingStamp(), many, 8);
	step(10000);
	RingPush(RT_FILL, RingStamp(), "", 0);		// the GAP of a group that is full to the brim
	step(5000000);
	end_take();
	sync();
	const STakeFile f = read_take(held().at(0), "flood");
	const std::vector<SNumbered> v = numbered(f);
	bool good = v.size() == n;
	for (size_t i = 0; i < v.size() && good; ++i) good = v[i].number == i + 1 && v[i].source == i % 3 && v[i].size == 20000 + i % 777;
	check(good, "bases across split blocks and groups: " + std::to_string(v.size()));
	eq(f.end.dropped, 2, "nothing lost but the two that were over the limit");
	check_table(f, "flood");
	int cont = 0;
	for (const SGroupInfo& g : f.groups) for (const SBlockHeader& h : g.blocks) cont += (h.flags & BF_CONT) != 0;
	check(cont > 20, "split blocks: " + std::to_string(cont));
	WriterStop();
}

// FlushFileBuffers takes long (playtest of S1-fix beside twelve compilers): the seals go on in memory.
static void test_slow_disk()
{
	begin(L"slow disk");
	start_take();
	uint32_t n = 0;
	auto run = [&](int tenths) { for (int i = 0; i < tenths; ++i) { push_numbered(0, ++n, 3000); step(100000); } };
	run(140);
	g_hold_disk = 1;
	run(20);
	check(g_hold_disk == 2, "the disk is asked after 15 s");
	const uint32_t seals = status().seals;
	const uint64_t size = slurp(held().at(0)).size();
	run(50);
	eq(slurp(held().at(0)).size(), size, "nothing is written meanwhile");
	const STakeFile busy = read_take(held().at(0), "busy disk");
	check(busy.good, "and the file reads");
	check(!busy.groups.empty() && !memcmp(status().chain.b, busy.groups.back().seal.chain.b, 32),
		"the chain of the status is the last seal of the file while the disk is held");
	eq(status().file_bytes, size, "the size of the status is the size on disk while the disk is held");
	// A snapshot beside the held disk waits for it.
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "beside");
	Sleep(200);
	g_hold_disk = 0;
	run(3);
	check(slurp(held().at(0)).size() > size, "written as soon as the disk is done");
	sync();
	events();
	// The seals made meanwhile were in memory only (the status does not name them); now they are in the file.
	check(read_take(held().at(0), "after the busy disk").groups.size() >= seals + 5, "a seal per second while the disk is busy");
	// A crash writes what waits in memory.
	run(80);
	g_hold_disk = 1;
	run(20);
	check(g_hold_disk == 2, "asked every 15 s");
	std::thread fatal([] { WriterFatal(false); });
	Sleep(100);
	g_hold_disk = 0;
	fatal.join();
	eq(numbered(read_take(held().at(0), "busy disk, crash")).size(), n, "the crash path waits for the disk and writes");
	// So does the end of the take.
	run(120);
	g_hold_disk = 1;
	run(40);
	check(g_hold_disk == 2, "asked again");
	end_take();
	Sleep(100);
	g_hold_disk = 0;
	sync();
	const STakeFile f = read_take(held().at(0), "slow disk");
	check(f.closed && numbered(f).size() == n, "the take is whole");
	expect_events("", "a busy disk is no write error");
	eq(g_writes_beside_sync, 0, "no write beside a running sync");
	eq(g_syncs_on_closed, 0, "no sync on a closed file");
	WriterStop();
}

static void test_disk()
{
	// The disk refuses for a while: nothing is lost.
	for (int mode = 1; mode <= 2; ++mode)
	{
		begin(L"disk");
		start_take();
		uint32_t n = 0;
		auto run = [&](int tenths) { for (int i = 0; i < tenths; ++i) { push_numbered(0, ++n, 3000); push_table(n % 3, n); step(100000); } };
		run(15);
		const uint64_t size = slurp(held().at(0)).size();
		g_write_mode = mode;
		run(32);
		eq(slurp(held().at(0)).size(), size, "the file ends behind its last good seal");
		check(read_take(held().at(0), "disk full").good, "and reads");
		expect_events("2", "one report per take");
		check(status().last_error == ERROR_DISK_FULL && status().take_open, "the take is still there");
		WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "no");
		sync();
		expect_events("7", "no snapshot while the disk refuses");
		g_write_mode = 0;
		run(10);
		end_take(TER_WRITE_ERROR);
		sync();
		const STakeFile f = read_take(held().at(0), "disk full, then good");
		check(f.closed && f.end.reason == TER_WRITE_ERROR, "END with reason 6");
		eq(numbered(f).size(), n, "nothing lost");
		check_table(f, "disk");
		WriterStop();

		// It never takes anything again.
		begin(L"disk2");
		start_take();
		n = 0;
		run(15);
		g_write_mode = mode;
		run(10);
		end_take(TER_WRITE_ERROR);
		sync();
		const std::vector<std::wstring> h = held();
		check(h.size() == 1 && ends_with(h[0], L".srdm.part") && status().held_take, "the file keeps the name of an open one");
		const STakeFile g = read_take(h.at(0), "disk full for good");
		check(!g.closed && g.groups.size() == 1 && numbered(g).size() == 10, "it ends behind its last good seal");
		// The next take names it, but cannot name its end.
		g_write_mode = 0;
		events();
		start_take();
		step(100000);
		end_take();
		sync();
		expect_events("", "the next take is good");
		for (const std::wstring& path : held())
		{
			if (!ends_with(path, L".srdm")) continue;
			const STakeFile t = read_take(path, "the take after it");
			CHeadReader tags;
			const uint8_t* p;
			size_t size2;
			SHeadPrev prev;
			check(tags.Open(t.head.data(), t.head.size()) && tags.Find(HT_PREV, p, size2) && Decode(p, size2, prev) &&
				!memcmp(prev.take_id, g.prologue.take_id, 16) && !memcmp(prev.chain.b, std::string(32, '\0').data(), 32), "link to a take without an end");
		}
		WriterStop();
	}

	// Mode 2 saves the take that has ended, and only with its END (D.6).
	for (int mode = 1; mode <= 2; ++mode)
	{
		// The last write fails: the file has no END.
		begin(L"disk4");
		start_take();
		for (int i = 0; i < 15; ++i) { push_numbered(0, i + 1); step(100000); }
		g_write_mode = mode;
		WriterDecision(decision(TA_END | TA_SAVE_ENDED, TER_TIMER, 60, true), nullptr, "cut");
		sync();
		expect_events("27", "a take without END is not saved");
		check(saved().empty() && held().size() == 1 && ends_with(held()[0], L".srdm.part") && status().held_take, "it stays held");
		g_write_mode = 0;
		WriterDecision(decision(TA_MOVE_HELD), nullptr, "by_hand");
		sync();
		expect_events("4", "the player can still save it");
		WriterStop();

		// The disk takes nothing of the take: the one before it is not the one to save.
		begin(L"disk5");
		start_take();
		step(100000);
		WriterDecision(decision(TA_END, TER_TIMER, 3), nullptr, nullptr);
		sync();
		g_write_mode = mode;
		start_take();
		step(100000);
		WriterDecision(decision(TA_END | TA_SAVE_ENDED, TER_TIMER, 60, true), nullptr, "other");
		sync();
		expect_events("27", "a take that never reached the disk is not saved");
		check(saved().empty() && held().size() == 1 && ends_with(held()[0], L".srdm") && status().held_take, "and the older one stays held");
		WriterStop();
	}

	// A half write that cannot be cut off at once, because another program has the file mapped.
	begin(L"mapped");
	start_take();
	for (int i = 0; i < 15; ++i) { push_numbered(0, i + 1, 3000); step(100000); }
	{
		const HANDLE h = CreateFileW(held().at(0).c_str(), GENERIC_READ, 7, nullptr, OPEN_EXISTING, 0, nullptr);
		const HANDLE map = CreateFileMappingW(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
		const void* const view = MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
		check(view != nullptr, "the file is mapped");
		g_write_mode = 2;
		for (int i = 15; i < 25; ++i) { push_numbered(0, i + 1, 3000); step(100000); }
		check(!read_take(held().at(0), "half a write", true).closed, "half a write is like a crash");
		g_write_mode = 0;
		for (int i = 25; i < 35; ++i) { push_numbered(0, i + 1, 3000); step(100000); }
		UnmapViewOfFile(view);
		CloseHandle(map);
		CloseHandle(h);
	}
	end_take();
	sync();
	{
		const STakeFile f = read_take(held().at(0), "half a write, later cut off");
		check(f.closed && numbered(f).size() == 35, "nothing lost");
	}
	WriterStop();

	// So much waits that the writer gives up; what comes then is counted, and nothing hangs.
	begin(L"disk3");
	start_take();
	for (int i = 0; i < 10; ++i) { push_numbered(0, i + 1); step(100000); }
	g_write_mode = 1;
	std::vector<uint8_t> noise(500000);
	RandomBytes(noise.data(), noise.size());
	for (uint32_t i = 0; i < 120; ++i)
	{
		const uint32_t h[2] = { 1, i + 1 };
		RingPush(RT_NUMBERED, RingStamp(), h, 8, noise.data(), 250000);
		step(100000);
	}
	for (uint32_t i = 0; i < 60; ++i) { const uint32_t h[2] = { 1, 121 + i }; RingPush(RT_NUMBERED, RingStamp(), h, 8, noise.data(), 250000); step(100000); }
	g_write_mode = 0;
	end_take(TER_WRITE_ERROR);
	sync();
	expect_events("2", "one report");
	check(!read_take(held().at(0), "given up").closed, "the part that is there is good, and there is no END");
	WriterStop();

	// Limits.
	begin(L"limits");
	SWriterLimits l = kLimits;
	l.max_take_bytes = 100000;
	WriterSetLimits(l);
	start_take();
	std::vector<uint8_t> rnd(20000);
	RandomBytes(rnd.data(), rnd.size());
	uint32_t n = 0;
	for (int i = 0; i < 30; ++i)
	{
		const uint32_t h[2] = { 0, ++n };
		RandomBytes(rnd.data(), rnd.size());
		RingPush(RT_NUMBERED, RingStamp(), h, 8, rnd.data(), (uint32_t)rnd.size());
		step(100000);
	}
	expect_events("3", "the size limit is reported once");
	const SOpen next(g_time, kFrequency);
	WriterDecision(decision(TA_END | TA_START, TER_SIZE), &next.open, nullptr);
	push_state();
	push_numbered(0, 1);
	sync();
	g_room = 500;
	step(100000);
	expect_events("", "the disk is looked at every 10 s");		// the first look came with the start of the take
	step(9950000);
	expect_events("1", "the disk is nearly full");
	step(20000000);
	expect_events("", "reported once");
	end_take(TER_DISK);
	sync();
	std::vector<STakeFile> t;
	for (const std::wstring& path : held()) t.push_back(read_take(path, "limits"));
	check(t.size() == 2, "two takes");
	if (t.size() == 2)
	{
		if (t[0].end.reason != TER_SIZE) std::swap(t[0], t[1]);
		check(t[0].end.reason == TER_SIZE && t[1].end.reason == TER_DISK, "reasons");
		check(!memcmp(t[0].end.next_take, t[1].prologue.take_id, 16) && !memcmp(t[1].end.next_take, std::string(16, '\0').data(), 16), "the next take");
		CHeadReader tags;
		const uint8_t* p;
		size_t size;
		SHeadPrev prev;
		check(tags.Open(t[1].head.data(), t[1].head.size()) && tags.Find(HT_PREV, p, size) && Decode(p, size, prev) &&
			!memcmp(prev.take_id, t[0].prologue.take_id, 16) && !memcmp(prev.chain.b, t[0].final_chain.b, 32), "the take before and its last chain head");
	}
	WriterStop();

	// The file cannot be made.
	begin(L"limits");
	SOpen broken(g_time, kFrequency);
	broken.open.head_bytes = 20;
	WriterDecision(decision(TA_START), &broken.open, nullptr);
	sync();
	expect_events("2", "a bad head is no take");
	check(!status().take_open, "nothing is open");
	end_take(TER_WRITE_ERROR);
	sync();
	WriterStop();
	wipe(g_folder);
	{
		const HANDLE h = CreateFileW(g_folder.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
		CloseHandle(h);
		check(WriterStart(g_folder.c_str()), "a file stands where the folder should be");
		events();
		start_take();
		push_numbered(0, 1);
		sync();
		expect_events("2", "no folder, no take");
		check(!status().take_open && status().last_error != 0, "and an error code");
		WriterStop();
		DeleteFileW(g_folder.c_str());
	}
	check(!WriterStart(L""), "no folder name");
}

static void test_snapshot()
{
	begin(L"snapshot");
	start_take();
	uint32_t n = 0;
	auto run = [&](int tenths) { for (int i = 0; i < tenths; ++i) { push_numbered(0, ++n, 500); push_table(n % 3, n); step(100000); } };
	const SEvtLevel level = { 1 };
	push_text(DK_LEVEL, "l01_escape");
	push_event(EVT_LEVEL, level);
	run(23);
	push_numbered(0, ++n);
	uint32_t ref = 1;
	RingPush(RT_FILE, RingStamp(), &ref, 4);
	BlobPush(ref, "abc", 3, true);
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT, 65, true), nullptr, nullptr);
	const uint32_t first = n;
	push_numbered(0, ++n);
	sync();
	run(38);
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "second");
	// The take ends and moves while the copy may still be running.
	WriterDecision(decision(TA_END | TA_SAVE_ENDED, TER_TIMER), nullptr, "whole");
	sync();
	const std::vector<SWriterEvent> e = events();
	check(kinds(e) == "444", "three demos: " + kinds(e));
	std::map<std::wstring, STakeFile> t;
	for (const std::wstring& path : saved()) t[path.substr(path.rfind(L'\\') + 1)] = read_take(path, "snapshot");
	check(t.size() == 3 && held().empty(), "nothing is left over");
	const STakeFile *a = nullptr, *b = nullptr, *c = nullptr;
	for (const auto& f : t)
	{
		if (f.first == L"second.srdm") b = &f.second;
		else if (f.first == L"whole.srdm") c = &f.second;
		else { a = &f.second; check(ends_with(f.first, L"_l01_escape_1-05.srdm"), "the name of the first copy"); }
	}
	if (a && b && c)
	{
		check(a->end.reason == TER_SNAPSHOT && b->end.reason == TER_SNAPSHOT && c->end.reason == TER_TIMER && a->closed && b->closed && c->closed, "all are closed");
		eq(numbered(*a).size(), first, "the first copy ends at its moment");
		eq(numbered(*b).size(), n, "the second one too");
		eq(numbered(*c).size(), n, "and the take has everything");
		bool hashed = false;
		for (const SRec& r : a->recs) hashed = hashed || (r.block == BT_LEDGER && r.type == REC_FILE);
		check(hashed, "a file from before the snapshot is hashed in it");
		check(!memcmp(a->prologue.take_id, c->prologue.take_id, 16), "one take id");
		for (const STakeFile* s : { a, b })
		{
			const size_t k = s->groups.size() - 1;
			check(k < c->groups.size() && !memcmp(s->groups[k].seal.chain.b, c->groups[k].seal.chain.b, 32), "one chain");
			check(s->seal_end <= c->file.b.size() && !memcmp(s->file.b.data(), c->file.b.data(), (size_t)s->seal_end), "a prefix, byte by byte");
		}
		check_table(*c, "snapshot");
	}
	// The second copy waits for the first one, and the take ends and is renamed meanwhile.
	start_take();
	run(5);
	g_hold_copy = true;
	const uint32_t before = n;
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "q1");
	push_numbered(0, ++n);
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "q2");
	push_numbered(0, ++n);
	end_take();
	for (int i = 0; i < 2000 && status().take_open; ++i) Sleep(5);
	check(!status().take_open, "the take has ended");
	// What a process that dies now would leave.
	const auto copies = [] { int n = 0; for (const std::wstring& path : held()) n += ends_with(path, L".copy"); return n; };
	for (int i = 0; i < 2000 && !copies(); ++i) Sleep(5);
	check(copies() == 1 && held().size() == 2, "the copy that is being written has a name that no list of takes knows");
	g_hold_copy = false;
	sync();
	expect_events("44", "both copies are saved");
	for (const std::wstring& path : saved())
	{
		const bool one = ends_with(path, L"\\q1.srdm"), two = ends_with(path, L"\\q2.srdm");
		if (!one && !two) continue;
		const std::vector<SNumbered> v = numbered(read_take(path, "queued copy"));
		check(!v.empty() && v.back().number == before + (two ? 1 : 0), "each ends at its moment");
		DeleteFileW(path.c_str());
	}
	{
		const HANDLE alone = CreateFileW(held().at(0).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		check(alone != INVALID_HANDLE_VALUE, "the copies have closed the file of the take");
		CloseHandle(alone);
	}
	WriterDecision(decision(TA_DELETE_HELD), nullptr, nullptr);
	sync();
	events();
	// Not enough room for the copy.
	start_take();
	run(5);
	g_room = 1500;
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "x");
	sync();
	expect_events("7", "no room for a copy");
	end_take();
	sync();
	check(held().size() == 1 && saved().size() == 3, "only the take itself");
	WriterStop();
}

static void test_held()
{
	begin(L"held");
	SWriterLimits l = kLimits;
	l.keep_unsaved = 2;
	WriterSetLimits(l);
	auto take = [&](uint64_t rta_s, bool finished, uint32_t end_more = 0, const char* name = nullptr) {
		start_take();
		const SOpen o(g_time, kFrequency);
		step(100000);
		WriterDecision(decision(TA_END | end_more, TER_TIMER, rta_s, finished), nullptr, name);
		sync();
		// The order of the files is their time of writing.
		Sleep(15);
	};
	take(0, false);
	take(0, false);
	take(3, false);
	take(0, false);
	eq(held().size(), 3, "two older takes and the current one; the prune runs at a start");
	expect_events("", "no finished run");
	check(!status().old_file, "takes of this process are no old files");
	take(60, true, TA_SAVE_ENDED);
	check(kinds(events()) == "4" && saved().size() == 1 && ends_with(saved()[0], L"_menu_1-00.srdm"), "mode 2 saves the take that ended");
	take(60, true);
	events();
	take(0, false);
	expect_events("6", "a finished run is still unsaved");
	check(status().held_take, "held takes");
	const size_t before = held().size();
	WriterDecision(decision(TA_DELETE_HELD), nullptr, nullptr);
	sync();
	eq(held().size(), before - 1, "the newest is deleted");
	WriterDecision(decision(TA_MOVE_HELD), nullptr, "finished");
	sync();
	check(kinds(events()) == "4" && ends_with(saved()[0], L"finished.srdm"), "the one before it is the current demo then");
	check(read_take(saved()[0], "finished").good, "the saved file");

	// A file that cannot be moved.
	const std::vector<std::wstring> h = held();
	check(!h.empty(), "one is left");
	if (!h.empty())
	{
		std::vector<HANDLE> locks;
		for (const std::wstring& path : h) locks.push_back(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
		WriterDecision(decision(TA_MOVE_HELD), nullptr, "locked");
		WriterDecision(decision(TA_DELETE_HELD), nullptr, nullptr);
		sync();
		expect_events("77", "a locked file");
		check(status().held_take && status().last_error == ERROR_SHARING_VIOLATION, "stays where it is");
		for (const HANDLE lock : locks) CloseHandle(lock);
		for (const std::wstring& path : h) DeleteFileW(path.c_str());
		WriterDecision(decision(TA_MOVE_HELD), nullptr, "gone");
		sync();
		expect_events("5", "files that the player has deleted");
		check(!status().held_take, "no held take");
	}

	// Stop without an end; another run of the recorder finds the file.
	start_take();
	const SEvtLevel level = { 1 };
	push_text(DK_LEVEL, "l08_yantar");
	push_event(EVT_LEVEL, level);
	for (uint32_t i = 0; i < 25; ++i) { push_numbered(0, i + 1); step(100000); }
	WriterStop();
	check(held().size() == 1 && ends_with(held()[0], L".srdm.part"), "a stop without an end keeps the name");
	const STakeFile f = read_take(held().at(0), "stop without an end");
	check(!f.closed && numbered(f).size() == 25, "it ends behind a seal with everything in it");
	begin(L"held", kFake, true);
	check(status().old_file && !status().held_take, "a file of an earlier process");
	check(ends_with(std::wstring(L"\\") + status().old_name, L".srdm.part") && !status().old_closed, "the status names it and says that it is not closed");
	WriterDecision(decision(TA_MOVE_OLD), nullptr, nullptr);
	sync();
	std::vector<SWriterEvent> e = events();
	check(kinds(e) == "4" && ends_with(e[0].path, L"\\srm_2025-12-12_09-00-00_menu_norun.srdm") && !status().old_file, "moved as it is, with the date of its HEAD");
	check(!e.empty() && !e[0].closed && !status().old_name[0], "the answer says that it was not closed");
	if (!e.empty()) check(!wcsstr(e[0].path, L"0000"), "a date");
	// The process died while a running take was copied: the half copy is younger than the take.
	start_take();
	push_event(EVT_LEVEL, level);
	for (uint32_t i = 0; i < 15; ++i) { push_numbered(0, i + 1); step(100000); }
	WriterStop();
	const std::vector<std::wstring> cut = held();
	check(cut.size() == 1, "the take that was cut");
	if (cut.size() == 1)
	{
		const std::wstring left = cut[0].substr(0, cut[0].size() - wcslen(L".srdm.part")) + L".copy";
		check(CopyFileW(cut[0].c_str(), left.c_str(), TRUE) != 0, "a copy");
		const HANDLE half = CreateFileW(left.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		SetFilePointer(half, 1000, nullptr, FILE_BEGIN);
		check(SetEndOfFile(half) != 0, "a half one");
		CloseHandle(half);
		begin(L"held", kFake, true);
		check(status().old_file && (L"\\" + std::wstring(status().old_name)) == cut[0].substr(cut[0].rfind(L'\\')), "the status names the take and not the copy");
		WriterDecision(decision(TA_MOVE_OLD), nullptr, "whole_take");
		sync();
		e = events();
		check(kinds(e) == "4" && ends_with(e[0].path, L"\\whole_take.srdm"), "the first save");
		if (kinds(e) == "4") check(numbered(read_take(e[0].path, "the take beside a half copy")).size() == 15, "gives the take");
		check(!status().old_file && GetFileAttributesW(left.c_str()) != INVALID_FILE_ATTRIBUTES, "the copy is offered at no time");
		start_take();
		sync();
		check(GetFileAttributesW(left.c_str()) == INVALID_FILE_ATTRIBUTES, "the next take removes it");
		end_take();
		WriterDecision(decision(TA_DELETE_HELD), nullptr, nullptr);
		sync();
		events();
	}
	// A closed one gives its level and run.
	start_take();
	push_text(DK_LEVEL, "l08_yantar");
	push_event(EVT_LEVEL, level);
	SEvtTimer timer = SEvtTimer();
	timer.kind = TIMER_FINISH;
	timer.tf.state = TFS_FINISHED;
	timer.tf.rta_ticks = 754 * kFrequency;
	timer.tf.split_index = -1;
	push_event(EVT_TIMER, timer);
	step(100000);
	end_take(TER_QUIT, 754);
	WriterStop();
	begin(L"held", kFake, true);
	check(status().old_file && status().old_closed && !ends_with(status().old_name, L".part"), "a closed file of an earlier process");
	WriterDecision(decision(TA_MOVE_OLD), nullptr, nullptr);
	sync();
	e = events();
	check(kinds(e) == "4" && ends_with(e[0].path, L"_l08_yantar_12-34.srdm"), "level and run from the file");
	check(!e.empty() && e[0].closed, "the answer says that it was closed");
	WriterDecision(decision(TA_DELETE_OLD), nullptr, nullptr);
	sync();
	expect_events("5", "no old file any more");
	WriterStop();
}

static void test_clocks()
{
	uint64_t a[8], b[8];
	bool preempted;
	SampleClocks(a, preempted);
	Sleep(60);
	SampleClocks(b, preempted);
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	const uint64_t us = (b[0] - a[0]) * 1000000 / f.QuadPart;
	auto near_us = [&](uint64_t got, const char* what) { check(got + 40000 > us && got < us + 40000, std::string(what) + ": " + std::to_string(got) + " of " + std::to_string(us) + " us"); };
	check(b[1] > a[1], "rdtsc");
	near_us((b[2] - a[2]) * 1000, "GetTickCount64");
	near_us((b[3] - a[3]) * 1000, "timeGetTime");
	near_us((b[4] - a[4]) / 10, "system time");
	near_us((b[5] - a[5]) / 10, "unbiased interrupt time");
	near_us((b[6] - a[6]) / 10, "interrupt time of the shared page");
	near_us((b[7] - a[7]) / 10, "system time of the shared page");
	check(b[7] + 100000000 > b[4] && b[7] < b[4] + 100000000, "both system times agree");

	begin(L"clocks");
	start_take();
	for (int i = 0; i < 15; ++i) { push_numbered(0, i + 1); step(100000); }
	g_slept += 60 * kFrequency;		// the PC sleeps for a minute
	step(60000000);
	for (int i = 0; i < 15; ++i) { push_numbered(0, i + 16); step(100000); }
	end_take();
	sync();
	const STakeFile t = read_take(held().at(0), "sleep");
	const SRec* r = nullptr;
	int count = 0;
	SEvtSleepGap gap;
	check(find_evt(t, EVT_SLEEPGAP, &count, &r) && count == 1 && Decode(r->body.data(), r->body.size(), gap) && gap.us == 60000000 && r->t == 61500000, "the sleep is written");
	eq(numbered(t).size(), 30, "records around the sleep");
	WriterStop();
}

static SPrivateKey g_release_bytes;
static int g_release_asked;
static void release_bytes(SPrivateKey& out) { out = g_release_bytes; ++g_release_asked; }

static void test_release()
{
	CSigningKey key;
	check(key.Generate() && key.Export(g_release_bytes), "a release key");
	const std::string certificate = "release_key=00\nbuild_id=test\n";
	WriterSetRelease(release_bytes, certificate.data(), (uint32_t)certificate.size());
	check(!g_release_asked, "the key is not asked for before a take");
	begin(L"release");
	start_take();
	step(100000);
	end_take();
	sync();
	const STakeFile f = read_take(held().at(0), "release");
	CHeadReader tags;
	const uint8_t* p;
	size_t n;
	check(tags.Open(f.head.data(), f.head.size()) && tags.Find(HT_CERTIFICATE, p, n) && std::string((const char*)p, n) == certificate, "certificate");
	SSignature sig;
	check(tags.Find(HT_SIGNATURE, p, n) && n == 64 && p + 64 == f.head.data() + f.head.size(), "the signature is the last tag");
	memcpy(sig.rs, f.head.data() + f.head.size() - 64, 64);
	uint8_t prologue[kPrologueSize];
	EncodePrologue(f.prologue, prologue);
	check(VerifySignature(key.Public(), TakeDigest(prologue, f.head.data(), f.head.size()), sig) && IsLowS(sig), "signature of the HEAD");
	WriterStop();
	eq(g_release_asked, 1, "the key is asked for once in a take");
	WriterSetRelease(nullptr, nullptr, 0);
}

static void test_blob_refusal()
{
	begin(L"blobs");
	BlobPush(7, "before the take", 15, true);
	start_take();
	sync();
	uint32_t ref = 1;
	RingPush(RT_FILE, RingStamp(), &ref, 4);
	g_slow_ms = 300;			// the writer is busy, the path fills
	push_numbered(0, 1);
	Sleep(80);
	const std::vector<uint8_t> zero(kBlobPiece);
	uint32_t sent = 0;
	while (BlobPush(ref, zero.data(), kBlobPiece, false)) ++sent;
	g_slow_ms = 0;
	check(sent >= 60, "pieces in the path: " + std::to_string(sent));
	step(100000);
	step(1000000);
	step(1000000);		// the groups behind it say nothing more
	// The path works again, and what was sent before the END is in the take.
	ref = 2;
	RingPush(RT_FILE, RingStamp(), &ref, 4);
	BlobPush(ref, "abc", 3, true);
	const SOpen next(g_time, kFrequency);
	WriterDecision(decision(TA_END | TA_START, TER_TIMER), &next.open, nullptr);
	ref = 3;
	RingPush(RT_FILE, RingStamp(), &ref, 4);
	BlobPush(ref, "", 0, true);
	step(100000);
	end_take();
	sync();
	std::string seen;
	int notes = 0;
	for (const std::wstring& path : held())
	{
		const STakeFile f = read_take(path, "blobs");
		seen += f.end.reason == TER_TIMER ? "|" : "/";
		for (const SRec& r : f.recs)
		{
			if (r.block == BT_LEDGER) seen += (char)('0' + r.body[0] + (r.type == REC_LOST_FILE ? 5 : 0));
			SEvtNote v;
			if (r.block == BT_EVT && r.type == EVT_NOTE && Decode(r.body.data(), r.body.size(), v) && v.kind == NOTE_BLOB_FULL) notes += v.count;
		}
	}
	check(seen == "|26/3" || seen == "/3|26", "files of both takes: " + seen);		// 6: file 1 was never finished
	eq(notes, 1, "the refusal is noted");
	WriterStop();
}

// The thread that fails drains the ring itself.
static void test_fatal()
{
	WriterFatal(true);		// nothing runs
	begin(L"fatal");
	start_take();
	uint32_t n = 0;
	for (int i = 0; i < 12; ++i) { push_numbered(0, ++n); step(100000); }
	for (int round = 0; round < 20; ++round)
	{
		for (int i = 0; i < 50; ++i) push_numbered(0, ++n);
		WriterFatal(false);
		const STakeFile f = read_take(held().at(0), "fatal");
		eq(numbered(f).size(), n, "everything is in the file when WriterFatal returns");
	}
	end_take();
	sync();
	eq(numbered(read_take(held().at(0), "after fatal")).size(), n, "the take went on");
	WriterStop();
	WriterFatal(true);

	// The handler that ends the process: after its seal nobody holds a key that could go on with the take (review,
	// FatalCycle). The take ends behind that seal, without END.
	begin(L"fatal_end");
	start_take();
	n = 0;
	for (int i = 0; i < 12; ++i) { push_numbered(0, ++n); step(100000); }
	WriterFatal(true);
	for (int i = 0; i < 5; ++i) { push_numbered(0, n + 1 + i); step(300000); }
	end_take();
	sync();
	const STakeFile f = read_take(held().at(0), "fatal end");
	check(!f.closed && numbered(f).size() == n, "nothing after the fatal seal, and no END");
	WriterStop();
}

// A take that the size limit never ends (an idle main menu) rolls over before its INDEX could pass the 4 MiB of a
// stored block (review F9): after 48 hours, or 200 000 groups.
static void test_rollover()
{
	begin(L"rollover");
	start_take();
	step(100000);
	expect_events("", "a young take");
	step(48ull * 3600 * 1000000 - 200000);
	expect_events("", "47:59:59.9");
	step(200000);
	expect_events("3", "48 hours: the size limit is reported");
	step(1000000);
	expect_events("", "once");
	end_take(TER_SIZE);
	sync();
	check(read_take(held().at(0), "rollover").closed, "and the take gets its END");
	WriterStop();

	// The writer writes only the END reasons it knows.
	begin(L"reason");
	start_take();
	step(1100000);
	end_take(10);
	sync();
	const std::vector<std::wstring> h = held();
	check(h.size() == 1 && !read_take(h.at(0), "reason 10").closed, "an unknown END reason is not written");
	WriterStop();
}

static uint64_t largest_group(const STakeFile& f)
{
	uint64_t largest = 0;
	for (const SGroupInfo& g : f.groups)
	{
		uint64_t n = kBlockHeaderSize + kSealSize;
		for (const SBlockHeader& h : g.blocks) n += kBlockHeaderSize + h.stored;
		if (n > largest) largest = n;
	}
	return largest;
}

static bool in_encoder(const uint8_t key[32])
{
	const uint8_t* const p = (const uint8_t*)g_sealed;
	for (size_t i = 0; i + 8 <= sizeof(*g_sealed); ++i) if (!memcmp(p + i, key, 8)) return true;
	return false;
}

static void test_sealed()
{
	std::vector<uint8_t> noise(1 << 20);
	RandomBytes(noise.data(), noise.size());
	WriterRegister(RT_SEALED, g_sealed);
	begin(L"sealed");
	start_take();
	uint32_t n = 0;
	auto run = [&](int tenths) { for (int i = 0; i < tenths; ++i) { push_numbered(0, ++n, 500); push_table(n % 3, n); step(100000); } };
	SealedPush(SI_CONFIG, 1, RingStamp(), noise.data(), 300000);
	run(70);
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "one");
	run(50);
	SealedPush(SI_CONSOLE, 1, RingStamp(), noise.data(), 100);
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "two");
	run(40);
	STakeKeys keys;
	sealed_items(read_take(held().at(0), "sealed, running"), &keys);
	check(in_encoder(keys.seal), "the keys of the running take");
	end_take();
	sync();
	check(!in_encoder(keys.seal) && !in_encoder(keys.twin) && !in_encoder(keys.mark), "are gone when it has ended");
	const STakeFile whole = read_take(held().at(0), "sealed");
	const std::string items = sealed_items(whole);
	// Beat 1 and what it left of the text, eleven bundles and an END; beat 2, the other snapshot; beat 3, the end.
	auto empty = [](int n) { return std::string(n, '|'); };
	const std::string one = "i|i|" + empty(10) + "N|", two = one + "|d|" + empty(9) + "N|";
	check(items == two + "|" + empty(9) + "E|", "the bundles of the take: " + items);
	std::string copies;
	for (const std::wstring& path : saved())
	{
		const STakeFile c = read_take(path, "sealed, copy");
		copies += sealed_items(c) + " ";
		check(c.closed && !memcmp(c.file.b.data(), whole.file.b.data(), (size_t)c.seal_end), "a copy is a prefix");
	}
	check(copies == one + " " + two + " ", "and of its copies: " + copies);

	// The process dies while it writes: cut anywhere in a group that holds a bundle, the file is a take without its end.
	uint64_t at = kPrologueSize;
	int cuts = 0;
	{
		CBlockScanner scan;
		SPrologue p;
		STakeFile f = whole;
		scan.Open(f.file, p);
		for (SBlockRef b; scan.Next(b) == SCAN_BLOCK && cuts < 40;)
		{
			if (b.h.type != BT_SEALED || b.h.stored < 200) continue;
			for (uint64_t part : { (uint64_t)20, (uint64_t)kBlockHeaderSize, (uint64_t)kBlockHeaderSize + 90, (uint64_t)kBlockHeaderSize + b.h.stored / 2, (uint64_t)kBlockHeaderSize + b.h.stored })
			{
				const std::wstring path = g_folder + L"\\cut.srdm";
				at = b.offset + part;
				FILE* out = nullptr;
				if (_wfopen_s(&out, path.c_str(), L"wb") || !out) { check(false, "cut file"); break; }
				fwrite(whole.file.b.data(), 1, (size_t)at, out);
				fclose(out);
				const STakeFile c = read_take(path, "cut at " + std::to_string(at), true);
				check(c.good && !c.closed && c.seal_end < at, "cut in the middle of a bundle");
				DeleteFileW(path.c_str());
				++cuts;
			}
		}
	}
	check(cuts >= 30, "cuts: " + std::to_string(cuts));
	WriterDecision(decision(TA_DELETE_HELD), nullptr, nullptr);
	sync();
	events();

	// Much waits at the end, and the group is full of other records: no group passes 4 MiB.
	start_take();
	run(3);
	for (int i = 0; i < 7; ++i) { check(SealedPush(SI_TABLE, 1, RingStamp(), noise.data(), noise.size()), "room in the ring"); sync(); }
	for (int i = 0; i < 19; ++i) { const uint32_t h[2] = { 1, (uint32_t)i + 1 }; RingPush(RT_NUMBERED, RingStamp(), h, 8, noise.data() + i * 1000, 200000); }
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "large");
	for (int i = 0; i < 19; ++i) { const uint32_t h[2] = { 1, (uint32_t)i + 20 }; RingPush(RT_NUMBERED, RingStamp(), h, 8, noise.data() + i * 1000, 200000); }
	end_take();
	sync();
	const STakeFile large = read_take(held().at(0), "sealed, large");
	const std::string big = sealed_items(large);
	check(big.find('N') != std::string::npos && big.substr(big.size() - 2) == "E|", "everything opens: " + big);
	const uint64_t largest = largest_group(large);
	check(largest < 4u << 20 && largest > 3u << 20, "the largest group: " + std::to_string(largest));
	eq(large.end.dropped, 0, "nothing is lost");

	// The end of the process: the encoder keeps no key.
	start_take();
	run(60);
	WriterFatal(true);
	{
		const STakeFile f = read_take(held().back(), "sealed, fatal");
		const std::string left = sealed_items(f, &keys);
		check(!f.closed && left == "|", "a bundle and no END: " + left);
	}
	check(!in_encoder(keys.seal) && !in_encoder(keys.twin) && !in_encoder(keys.mark), "no key behind the fatal seal");
	end_take();
	sync();
	events();

	// The writer thread itself fails, inside an encoder.
	start_take();
	run(12);
	sealed_items(read_take(held().back(), "sealed, before the writer fails"), &keys);
	check(in_encoder(keys.seal), "the keys of the running take");
	RingPush(RT_DIE, RingStamp(), &n, sizeof(n));
	sync();
	check(!in_encoder(keys.seal) && !in_encoder(keys.twin) && !in_encoder(keys.mark), "no key when the writer thread has failed");
	run(12);
	{
		const STakeFile f = read_take(held().back(), "sealed, the writer failed");
		check(!f.closed && f.groups.size() == 1, "and the take gets nothing more");
	}
	end_take();
	sync();
	events();
	// The writer hangs inside its cycle: another thread takes the keys away under it.
	start_take();
	run(12);
	sealed_items(read_take(held().back(), "sealed, before the writer hangs"), &keys);
	check(in_encoder(keys.seal), "the keys of the running take");
	g_hold_fact = 1;
	push_numbered(0, ++n);
	while (g_hold_fact != 2) Sleep(1);
	WriterFatal(true);
	check(!in_encoder(keys.seal) && !in_encoder(keys.twin) && !in_encoder(keys.mark), "no key when the writer hangs");
	g_hold_fact = 0;
	run(60);
	end_take();
	sync();
	check(sealed_items(read_take(held().back(), "sealed, the writer hung")) == "", "nothing is sealed without a key");
	events();
	// A take that cannot start.
	SOpen o(g_time, kFrequency);
	o.open.head_bytes = 5;
	WriterDecision(decision(TA_START), &o.open, nullptr);
	sync();
	expect_events("2", "a bad head");
	check(!g_sealed->Item(SI_PURE, 1, 0, "x", 1) && !g_sealed->Waiting(), "no stream without a take");
	WriterStop();
	// A stop without an end: the END of the stream is there, that of the file is not.
	begin(L"sealed_stop");
	start_take();
	run(12);
	WriterStop();
	const STakeFile f = read_take(held().at(0), "sealed, stopped");
	const std::string left = sealed_items(f, &keys);
	check(!f.closed && left == empty(12) + "E|" && !in_encoder(keys.seal), "stopped: " + left);

	// The seals are for everybody, and each has the time of its cycle and the clock behind its work. How long a bundle took
	// must not be seen there.
	begin(L"sealed_time");
	start_take();
	g_beat_us = 88000;
	for (int i = 0; i < 17; ++i) { push_numbered(0, ++n); step(1000000); }
	g_beat_us = 0;
	{
		const STakeFile t = read_take(held().at(0), "sealed, time");
		std::set<uint64_t> apart;
		for (const SGroupInfo& g : t.groups) apart.insert(g.seal.clock[0] / 10 - g.seal.t_us);
		check(t.groups.size() >= 16 && apart.size() == 1, "clock and time of the seals lie equally far apart: " + std::to_string(apart.size()) + " distances");
		const std::string beats = sealed_items(t);
		check(beats == "|||", "the beats: " + beats);
	}
	end_take();
	sync();
	events();
	// Groups that close because they are full, before their second is over: the beat comes all the same.
	start_take();
	for (int i = 0; i < 13; ++i)
	{
		for (int half = 0; half < 2; ++half)
		{
			for (int k = 0; k < 11; ++k) { const uint32_t h[2] = { 1, (uint32_t)k + 1 }; RingPush(RT_NUMBERED, RingStamp(), h, 8, noise.data() + k * 1000, 200000); }
			sync();
		}
		g_time += 9000000;
	}
	sync();
	end_take();
	sync();
	const std::string flood = sealed_items(read_take(held().back(), "sealed, flood"));
	check(flood == "||" + empty(10) + "E|", "the beats of a flood: " + flood);
	WriterStop();
	WriterRegister(RT_SEALED, nullptr);
}

// The clock of the seal behind a flush: it does not tell how much there was to write, the quit has its END in the 3 s that
// the game waits, and a process that fails does not wait.
static void test_flush_time()
{
	std::vector<uint8_t> noise(1 << 20), text(1 << 20);
	RandomBytes(noise.data(), noise.size());
	static const char* const words[] = { "sound_", "actor.", "max_weight", " = ", "0.25", "\n", "[", "]:", "wpn_ak74", "true" };
	for (size_t at = 0, i = 0; at < text.size(); ++i)
	{
		const char* const w = words[(i * 7919 + noise[i % noise.size()]) % 10];
		for (size_t k = 0; w[k] && at < text.size(); ++k) text[at++] = (uint8_t)w[k];
	}
	WriterRegister(RT_SEALED, g_sealed);
	std::vector<uint8_t> hex(1 << 20);		// deflates badly and slowly
	for (size_t i = 0; i < hex.size(); ++i) hex[i] = (uint8_t)"0123456789abcdef"[noise[i] & 15];
	const std::vector<uint8_t>* const waits[] = { nullptr, &noise, &text, &hex };
	DWORD took[4];
	std::string outside[4];
	for (int kind = 0; kind < 4; ++kind)
	{
		begin(L"flush_time");
		start_take();
		step(1200000);
		for (int i = 0; kind && i < 7; ++i) { check(SealedPush(SI_MOUNT, 1, RingStamp(), waits[kind]->data(), waits[kind]->size()), "room in the ring"); sync(); }
		step(100000);
		end_take(TER_QUIT);
		const DWORD start = GetTickCount();
		check(WriterStop(), "the writer ends in time");
		took[kind] = GetTickCount() - start;
		const STakeFile f = read_take(held().at(0), "flush time");
		const std::string items = sealed_items(f);
		check(f.closed && items[0] != '?' && items.substr(items.size() - 2) == "E|", "closed, with its END: " + items);
		for (const SRec& r : f.recs) if (r.block == BT_SEALED) outside[kind] += std::to_string(r.group) + ":" + std::to_string(r.t) + ":" + std::to_string(r.body.size()) + " ";
	}
	printf("  quit with nothing, noise, text, hex digits waiting: %u, %u, %u, %u ms\n", (unsigned)took[0], (unsigned)took[1], (unsigned)took[2], (unsigned)took[3]);
	for (DWORD ms : took) check(ms >= 1280 && ms < 2500, "13 bundles hold the seal back for 1.3 s: " + std::to_string(ms));
	check(outside[0] == outside[1] && outside[0] == outside[2] && outside[0] == outside[3], "the same from outside");

	// Several flushes in front of the quit: each holds its own seal back, and the quit waits for all of them.
	for (int kind = 0; kind < 3; ++kind)
	{
		begin(L"flush_queue");
		start_take();
		step(12000000);
		const char* const what[] = { "2 saves, then quit", "5 saves, then quit", "2 resets, then quit" };
		const int count = kind == 1 ? 5 : 2;
		std::vector<SOpen*> next;
		for (int i = 0; i < count; ++i)
		{
			if (kind < 2) { WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "snap"); continue; }
			next.push_back(new SOpen(g_time, kFrequency));
			WriterDecision(decision(TA_END | TA_START, TER_TIMER, 5), &next.back()->open, nullptr);
			g_time += 3000000;
		}
		WriterDecision(decision(TA_END, TER_QUIT), nullptr, nullptr);
		const DWORD start = GetTickCount();
		const bool good = WriterStop();
		const DWORD ms = GetTickCount() - start;
		printf("  %s: %u ms\n", what[kind], (unsigned)ms);
		check(good, std::string(what[kind]) + ": the writer ends in time");
		if (!good) { Sleep(8000); WriterStop(); }
		else
		{
			check(held().size() == (kind < 2 ? 1u : 3u), std::string(what[kind]) + ": the takes");
			for (const std::wstring& p : held()) check(read_take(p, what[kind]).closed, std::string(what[kind]) + ": closed");
			check(saved().size() == (kind < 2 ? (size_t)count : 0u), std::string(what[kind]) + ": the copies");
		}
		for (SOpen* o : next) delete o;
	}

	// Work that passes its time: the seal comes no sooner than a whole step of 500 ms behind the end of that time.
	static uint64_t sealed_at = 0;		// the real time of the last clock tuple
	SWriterTest timed = kFake;
	timed.clocks = [](uint64_t c[8], bool& preempted) { sealed_at = real_now(); fake_clocks(c, preempted); };
	SLate late;
	WriterRegister(RT_SEALED, &late);
	begin(L"flush_late", timed);
	start_take();
	for (int kind = 0; kind < 2; ++kind)
	{
		step(1200000);
		if (kind) end_take(); else WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "late");
		sync();
		const int64_t behind = ((int64_t)sealed_at - (int64_t)late.due) * 1000 / (int64_t)real_frequency();
		printf("  the seal behind late work: %d ms behind its time\n", (int)behind);
		check(behind >= 499, std::string(kind ? "an end" : "a snapshot") + " that is late: " + std::to_string(behind) + " ms");
	}
	WriterStop();
	WriterRegister(RT_SEALED, g_sealed);

	begin(L"flush_fatal");
	start_take();
	step(1200000);
	WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "one");
	Sleep(300);				// the writer has made its bundles and waits
	const DWORD start = GetTickCount();
	WriterFatal(true);
	const DWORD ms = GetTickCount() - start;
	check(ms < 500, "a failing process does not wait: " + std::to_string(ms));
	const std::string left = sealed_items(read_take(held().at(0), "flush, fatal"));
	check(left.size() > 2 && left.substr(left.size() - 2) == "N|", "the snapshot is in the file: " + left);
	end_take();
	WriterStop();
	WriterRegister(RT_SEALED, nullptr);
}

// Starts, ends, saves, floods and stops in any order; every file has to be good and no record may be lost silently.
static void test_random()
{
	uint32_t seed = 4711;
	static uint8_t noise[300000];
	RandomBytes(noise, sizeof(noise));
	WriterRegister(RT_SEALED, g_sealed);
	int streams = 0;
	auto next = [&](uint32_t n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; };
	for (int round = 0; round < 12; ++round)
	{
		begin(L"random", kFakeNoHold);
		std::atomic<bool> stop(false);
		std::thread other([&] { for (uint32_t i = 0; !stop; ++i) { push_numbered(5, i); push_table(i % 50, i); if (i % 64 == 0) Sleep(1); } });
		bool open = false;
		for (int i = 0; i < 120; ++i)
		{
			const SOpen o(g_time, kFrequency);
			switch (next(14))
			{
			case 0: WriterDecision(decision(TA_START), &o.open, nullptr); open = true; break;
			case 1: end_take(); open = false; break;
			case 2: if (open) WriterDecision(decision(TA_END | TA_START, TER_TIMER, next(100)), &o.open, nullptr); break;
			case 3: if (open) WriterDecision(decision(TA_END | TA_SAVE_ENDED | TA_START, TER_TIMER, next(100)), &o.open, nullptr); break;
			case 4: if (open) WriterDecision(decision(TA_SNAPSHOT, TER_SNAPSHOT), nullptr, "snap"); break;
			case 5: WriterDecision(decision(TA_MOVE_HELD), nullptr, nullptr); break;
			case 6: WriterDecision(decision(TA_DELETE_HELD), nullptr, nullptr); break;
			case 7: WriterEpoch(); break;
			case 9: g_write_mode = next(3); break;
			case 10: g_write_mode = 0; break;
			case 8: WriterKey(); SealedPush((uint16_t)(next(2) ? SI_CONSOLE : SI_CONFIG), 1, RingStamp(), noise, next(sizeof(noise))); break;
			case 11: for (uint32_t k = next(300); k; --k) push_numbered(1, k, next(60000)); break;
			case 12: WriterFatal(false); break;
			case 13: BlobPush(next(5), &seed, 4, true); break;
			}
			g_time += next(700000) * 10;
			if (next(4) == 0) sync();
		}
		stop = true;
		other.join();
		g_write_mode = 0;
		if (round & 1) end_take(TER_QUIT);
		WriterStop();
		for (const std::vector<std::wstring>& list : { held(), saved() })
		{
			for (const std::wstring& path : list)
			{
				const STakeFile f = read_take(path, "random", true);
				if (f.groups.empty()) continue;
				const std::string items = sealed_items(f);
				check(items.empty() || items[0] != '?', "random, the sealed stream: " + items);
				streams += items.size() > 2;
			}
		}
	}
	WriterRegister(RT_SEALED, nullptr);
	check(streams > 10, "sealed streams: " + std::to_string(streams));
}

// ---------------------------------------------------------------------------------------------
// A second process that is killed
// ---------------------------------------------------------------------------------------------

static void child(const wchar_t* folder)
{
	WriterSetLimits(kLimits);
	if (!WriterStart(folder)) ExitProcess(3);
	LARGE_INTEGER f, q;
	QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&q);
	const SOpen o((uint64_t)q.QuadPart, (uint64_t)f.QuadPart);
	WriterDecision(decision(TA_START), &o.open, nullptr);
	push_state();
	std::vector<uint8_t> noise(4000);
	RandomBytes(noise.data(), noise.size());
	std::thread second([&] { for (uint32_t i = 1;; ++i) { const uint32_t h[2] = { 1, i }; RingPush(RT_NUMBERED, RingStamp(), h, 8, noise.data(), i % 400); if (i % 8 == 0) Sleep(1); } });
	for (uint32_t i = 1;; ++i)
	{
		push_numbered(0, i);
		push_table(i % 9, i);
		push_frame(FRF_LEVEL_READY);
		Sleep(1);
	}
}

// The thread dies inside RingPush and leaves the lock of the ring behind.
static bool push_from_nowhere()
{
	__try { RingPush(RT_NUMBERED, RingStamp(), (const void*)16, 8); }
	__except (EXCEPTION_EXECUTE_HANDLER) { return true; }
	return false;
}

static void child_fatal(const wchar_t* folder)
{
	WriterTest(kFake);
	WriterSetLimits(kLimits);
	if (!WriterStart(folder)) ExitProcess(3);
	start_take();
	push_numbered(0, 1);
	step(1100000);
	push_numbered(0, 2);
	g_folder = folder;
	STakeKeys keys = STakeKeys();
	sealed_items(read_take(held().at(0), "before the push"), &keys);
	if (!in_encoder(keys.seal)) ExitProcess(6);
	if (!push_from_nowhere()) ExitProcess(4);
	WriterFatal(true);
	if (in_encoder(keys.seal) || in_encoder(keys.twin) || in_encoder(keys.mark)) ExitProcess(7);
	ExitProcess(5);			// no WriterStop, and no thread may keep the process alive
}

static void test_fatal_in_push()
{
	g_folder = temp_root() + L"\\fatal_push";
	wipe(g_folder);
	wchar_t exe[MAX_PATH];
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	std::wstring line = L"\"" + std::wstring(exe) + L"\" child_fatal \"" + g_folder + L"\"";
	STARTUPINFOW si = { sizeof(si) };
	PROCESS_INFORMATION pi;
	if (!CreateProcessW(nullptr, &line[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { check(false, "the second process"); return; }
	check(WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0, "WriterFatal does not hang when a lock is lost");
	DWORD code = 0;
	GetExitCodeProcess(pi.hProcess, &code);
	eq(code, 5, "exit code");
	TerminateProcess(pi.hProcess, 9);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	const STakeFile f = read_take(held().at(0), "died in a push");
	check(!f.closed && f.groups.size() == 1 && numbered(f).size() == 1, "what was sealed is there");
}

static void test_kill()
{
	const std::wstring folder = temp_root() + L"\\kill";
	wipe(folder);
	wchar_t exe[MAX_PATH];
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	int seals = 0;
	for (int round = 0; round < 5; ++round)
	{
		std::wstring line = L"\"" + std::wstring(exe) + L"\" child \"" + folder + L"\"";
		STARTUPINFOW si = { sizeof(si) };
		PROCESS_INFORMATION pi;
		if (!CreateProcessW(nullptr, &line[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { check(false, "the second process"); return; }
		const DWORD ms = round == 4 ? 5150 : 2300 + round * 237;		// the last one behind a beat of the sealed stream
		Sleep(ms);
		g_folder = folder;
		std::vector<std::wstring> h = held();
		TerminateProcess(pi.hProcess, 9);
		WaitForSingleObject(pi.hProcess, 10000);
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
		check(h.size() == (size_t)round + 1, "a running file: " + std::to_string(h.size()));
	}
	for (const std::wstring& path : held())
	{
		check(ends_with(path, L".srdm.part"), "a killed take keeps its name");
		const STakeFile f = read_take(path, "killed", true);
		check(!f.closed && f.groups.size() >= 1, "seals up to the kill");
		bool open = false;
		for (const SRec& r : f.recs) open = open || (r.block == BT_SEALED && r.type == SEALED_OPEN);
		check(open, "the sealed stream has begun");
		seals += (int)f.groups.size();
		uint32_t before[8] = {};
		bool order = true;
		for (const SNumbered& v : numbered(f)) { order = order && v.number == before[v.source] + 1; before[v.source] = v.number; }
		check(order && before[0] && before[1], "no record is missing before the end");
		check_table(f, "killed");
	}
	printf("  kill: 5 takes with %d seals\n", seals);
	// The next process sees them as old files and saves the newest.
	begin(L"kill", kFake, true);
	check(status().old_file, "old files");
	WriterDecision(decision(TA_MOVE_OLD), nullptr, "rescued");
	sync();
	expect_events("4", "saved");
	check(saved().size() == 1 && read_take(saved()[0], "rescued", true).good, "the rescued file");
	WriterStop();
}

static void bench()
{
	WriterTest(SWriterTest());
	g_folder = temp_root() + L"\\bench";
	PROCESS_MEMORY_COUNTERS_EX before = {}, after = {};
	GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&before, sizeof(before));
	LARGE_INTEGER f, a, b;
	QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&a);
	check(WriterStart(g_folder.c_str()), "start");
	QueryPerformanceCounter(&b);
	printf("WriterStart: %.1f ms\n", (b.QuadPart - a.QuadPart) * 1e3 / f.QuadPart);
	const SOpen o((uint64_t)a.QuadPart, (uint64_t)f.QuadPart);
	WriterDecision(decision(TA_START), &o.open, nullptr);
	for (int i = 0; i < 120; ++i)
	{
		for (int k = 0; k < 10; ++k) push_numbered(0, i * 10 + k, 400);
		Sleep(10);
	}
	GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&after, sizeof(after));
	printf("memory while recording 400 KB/s: %.1f MiB\n", (after.PrivateUsage - before.PrivateUsage) / 1048576.0);
	for (uint32_t size : { 16u, 64u, 1024u, 65536u })
	{
		const std::vector<uint8_t> bytes(size);
		const int count = size > 10000 ? 60 : 20000;
		double worst = 0, sum = 0;
		for (int i = 0; i < count; ++i)
		{
			QueryPerformanceCounter(&a);
			RingPush(RT_NUMBERED, RingStamp(), bytes.data(), size);
			QueryPerformanceCounter(&b);
			const double us = (b.QuadPart - a.QuadPart) * 1e6 / f.QuadPart;
			sum += us;
			if (us > worst) worst = us;
		}
		printf("push of %5u bytes: %.3f us, worst %.1f us\n", size, sum / count, worst);
		Sleep(200);
	}
	WriterStop();
	wipe(temp_root());
}

// With the name of a test as argument only this one runs.
#define RUN(test) if (argc < 2 || !wcscmp(argv[1], L#test)) { printf("%s\n", #test); test(); }

int wmain(int argc, wchar_t** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	setvbuf(stdout, nullptr, _IONBF, 0);
	if (argc > 1 && !wcscmp(argv[1], L"bench")) { WriterRegister(RT_EVIDENCE, &g_evidence); bench(); return 0; }
	WriterRegister(RT_EVIDENCE, &g_evidence);
	WriterRegister(RT_WORLD, &g_table);
	WriterRegister(RT_LEDGER, &g_ledger);
	check(g_holder.Generate(), "a key");
	g_sealed = new CSealedEncoder(&g_holder.Public());
	g_sealed->AddBeat(&g_slow_beat);
	WriterRegister(RT_SEALED, argc > 2 ? g_sealed : nullptr);		// the processes that are killed have it
	if (argc > 2 && !wcscmp(argv[1], L"child")) child(argv[2]);
	if (argc > 2 && !wcscmp(argv[1], L"child_fatal")) child_fatal(argv[2]);
	RUN(test_ring);
	RUN(test_group);
	RUN(test_dict_memory);
	RUN(test_basic);
	RUN(test_flags);
	RUN(test_epochs);
	RUN(test_threads);
	RUN(test_priority);
	RUN(test_starved);
	RUN(test_overflow);
	RUN(test_flood);
	RUN(test_slow_disk);
	RUN(test_disk);
	RUN(test_snapshot);
	RUN(test_held);
	RUN(test_clocks);
	RUN(test_release);
	RUN(test_blob_refusal);
	RUN(test_fatal);
	RUN(test_rollover);
	RUN(test_sealed);
	RUN(test_flush_time);
	RUN(test_random);
#ifndef __SANITIZE_ADDRESS__		// it takes a frame that an SEH exception has left for a live one
	RUN(test_fatal_in_push);
#endif
	RUN(test_kill);
	wipe(temp_root());
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
