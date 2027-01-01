#pragma once

// The writer thread of the recorder (design C.7.5, D.3, D.6, D.7, E):
// takes the facts out of the ring, lets the stream encoders make records of them, and writes groups, seals and the
// files of the takes. It knows nothing of the engine and nothing of what the facts mean.
//
// Nothing throws. Plain structs only, so the header may be included beside the engine's headers.

#include "SrmRing.h"
#include "SrmSanitise.h"
#include "SrmTakeMachine.h"
#include "../format/SrmContainer.h"
#include "../format/SrmRecords.h"

namespace srmd {

// ---------------------------------------------------------------------------------------------
// One group of blocks
// ---------------------------------------------------------------------------------------------

struct SGroupBlock
{
	uint8_t type;
	bool cont;				// continues the block of this stream before it
	bool gap;				// holds an EVT GAP
	uint64_t t_us;			// of the first record
	uint32_t records;
	const uint8_t* payload;	// valid until the next call of Block
	size_t size;
};

// Microseconds between two stamps of the performance counter, 0 when qpc lies before start.
uint64_t TakeTimeUs(uint64_t qpc, uint64_t start, uint64_t frequency);

// Collects the records of the open group and the dictionary of the take. The encoders see it only as an argument.
class CGroupOut
{
public:
	// --- For the encoders, on the writer thread, valid inside one call.

	// Appends a record to the open block of that stream. A block that has reached 256 KiB is closed after the record
	// that filled it, so what BlockStart said before the call holds for this record.
	// False: over a limit, the record is lost and counted as dropped (EVT GAP). An encoder whose own Encode failed
	// reports the loss with n = SIZE_MAX.
	// DICT ENTRY is made by Dict alone.
	bool Put(uint8_t block_type, uint64_t t_us, uint8_t rec_type, const void* body, size_t n);
	// The string is treated by its kind (F.9). The id of the old or of a new entry; 0: refused and counted (NOTE 6).
	// An empty text is an entry like any other: for "none" write 0 without asking.
	// A name of a section, a level, a sequence or a module that no name of its kind may be (DictNameOk) gets another one (PlainName) and is counted too.
	// everybodys, of a file: its name says nothing about the player, so the account and the PC are not looked for in it. The folders in front of the
	// game folder are left out as ever.
	uint32_t Dict(uint8_t kind, const char* s, size_t n, bool everybodys = false);
	size_t TreatKnownPath(const char* s, size_t n, char* out, size_t cap) const { return srmd::TreatKnownPath(m_names, s, n, out, cap); }
	// The rules of F.9 for a text of the 2D picture. The length of the result, at most cap.
	size_t TreatDrawn(bool console, const char* s, size_t n, char* out, size_t cap) const { return srmd::TreatDrawn(m_names, console, s, n, out, cap); }
	// The same for one line of a console configuration (user.ltx).
	size_t TreatConsoleLine(const char* s, size_t n, char* out, size_t cap) const { return srmd::TreatConsoleLine(m_names, s, n, out, cap); }
	// 0 for a moment before the start of the take.
	uint64_t TimeUs(uint64_t qpc) const;
	uint64_t QpcStart() const { return m_start; }
	uint64_t QpcFrequency() const { return m_frequency; }
	const uint8_t* TakeId() const { return m_take_id; }		// 16 bytes
	const SSha256& HeadHash() const { return m_head_hash; }
	uint32_t Epoch() const { return m_epoch; }
	// True until the first Put into a new block: reset the bases. Ask before every record that has a base.
	bool BlockStart(uint8_t block_type) const;
	// dwTimeGlobal (ms) of the last FRAME fact of the take, which the evidence encoder tells as it writes its F: a
	// reader takes the dwTimeGlobal of the last F as the time of a blend record (E.6a), so a record written later
	// than its sample (a key group) gives its age against this. False before the first frame of the take.
	void FrameTimeGlobal(uint32_t ms) { m_frame_time_global = ms; m_have_frame_time = true; }
	bool TimeGlobal(uint32_t& ms) const { ms = m_frame_time_global; return m_have_frame_time; }
	// Inside Snapshot and TakeEnd: the seal behind this call is not made before so much real time has passed, at most
	// kMaxHoldMs, unless the process is failing. For work whose duration must not show in the clock of a seal.
	enum { kMaxHoldMs = 1500 };
	void HoldSeal(uint32_t ms);
	uint64_t HoldLeftUs() const;	// of that time, 0: it has passed, or no HoldSeal was called
	bool HoldOver() const { return !HoldLeftUs(); }

	// --- For the writer, and for the tests of the encoders: TakeStart, then Open, Now and the calls of the encoder,
	// then Block until it is false, then Open again.

	CGroupOut();
	~CGroupOut();
	CGroupOut(const CGroupOut&) = delete;
	CGroupOut& operator=(const CGroupOut&) = delete;

	// An empty dictionary. False: no memory.
	// take_id and head_hash (SHA-256 of the payload of the HEAD) are for the encoders; null: all zero.
	bool TakeStart(const SPrivacyNames& names, uint64_t qpc_start, uint64_t qpc_frequency, const uint8_t* take_id = nullptr,
		const SSha256* head_hash = nullptr);
	// Drops the records of the group before.
	void Open(uint32_t epoch);
	// The place in time that the writer has reached. It never goes back. No record gets a time before the start of
	// the group or after this.
	void Now(uint64_t t_us);
	uint64_t Now() const { return m_now; }
	// A little room for the records of the writer itself, so that a full group can still say that it lost some.
	void Closing() { m_closing = true; }
	// The blocks of the group in the order of the file (E.2).
	bool Block(SGroupBlock& out);
	// Room that all blocks with their headers need at most, stored without deflate.
	size_t Bound() const { return m_framed + m_blocks * kBlockHeaderSize; }
	size_t Bytes() const { return m_bytes; }	// memory of the group
	// The work is done. When it took longer than the time of HoldSeal, that time ends a whole number of kHoldStepMs later:
	// the clock tells no more than this number.
	enum { kHoldStepMs = 500 };
	void HoldStep();
	void HoldDone() { m_hold = 0; }
	// Counts since the last call.
	uint32_t TakeLost();
	uint32_t TakeRefused();
	bool Text(uint32_t dict_id, const char*& s, uint32_t& n) const;

private:
	enum { kStreams = 13 };
	struct SRec;
	struct SChunk;
	struct SEntry { uint32_t offset; uint16_t length; uint8_t kind; };
	struct SStream { SRec *first, *last; size_t size; bool fresh, any; };

	static int StreamOf(uint8_t block_type);
	bool Append(int stream, uint64_t t_us, uint8_t rec_type, const void* body, size_t n);
	void* Room(size_t n);
	bool GrowTable();
	void FreeChunks(int keep);

	SPrivacyNames m_names;
	uint64_t m_start, m_frequency;
	uint8_t m_take_id[16];
	SSha256 m_head_hash;
	uint64_t m_now, m_open_t;
	uint32_t m_epoch;
	uint32_t m_frame_time_global;
	bool m_have_frame_time;

	SStream m_stream[kStreams];
	SChunk *m_chunks, *m_chunk;
	size_t m_bytes, m_framed, m_blocks;
	bool m_closing;
	uint32_t m_lost, m_refused;
	uint64_t m_hold;			// QueryPerformanceCounter, 0: none
	uint8_t* m_scratch;			// payload of the block that Block gave last
	int m_next_stream;
	SRec* m_next;

	SEntry* m_entries;			// id 1 is entry 0
	uint32_t m_entry_count, m_entry_room;
	char* m_text;
	uint32_t m_text_size, m_text_room;
	uint32_t* m_table;			// ids by hash, 0: free
	uint32_t m_table_size;
};

// ---------------------------------------------------------------------------------------------
// Encoders
// ---------------------------------------------------------------------------------------------

// Writer thread only; owns the mirrors of its streams. The order of the calls:
// - A take: TakeStart and Key(0) with empty mirrors, then the facts. An encoder that has no state yet writes nothing in
//   this Key; the main thread pushes the complete state as the first facts of the take, and the encoder that makes
//   the EVT stream writes STATE when it comes (it has to be the first record of the block).
// - A new epoch: the group is closed, then Epoch and Key.
// - Snapshot comes before the group in front of a snapshot is closed; what it puts is in the copy and in the file.
// - TakeEnd comes before the last group is closed; what it puts is in the file.
// - Wipe comes at the end of every take, behind TakeEnd, and also when a take cannot start or go on, and behind the fatal
//   seal: no key of the take may stay in memory. Facts may still come after it.
// - WipeNow is what is left of it when the process dies and the writer cannot be asked: its own thread has failed, or it
//   does not come out of its cycle. Any thread, also while the encoder is at work: only the bytes of the keys are wiped, no
//   lock is taken and no memory given back, and nothing that was made with a wiped key may reach the group. What the
//   function that was interrupted has on its stack stays there.
// The encoders are called in the rising order of their ring types.
struct ISrmStreamEncoder
{
	virtual void TakeStart(CGroupOut& out) = 0;
	virtual void Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out) = 0;	// p is a multiple of 8
	virtual void Blob(uint32_t open_ref, const void* bytes, uint32_t n, bool last, CGroupOut& out) = 0;		// RT_LEDGER only
	virtual void Key(uint64_t t_us, CGroupOut& out) = 0;		// the complete state of its streams, from its mirrors
	virtual void Epoch(uint32_t epoch, CGroupOut& out) = 0;		// forget what is valid inside one epoch only
	virtual void Idle(uint64_t t_us, CGroupOut& out) = 0;		// once per writer cycle: background work
	// Once, in the first cycle behind a written seal, whatever closed the group: work that must not delay a due seal (the
	// module check), or whose duration must not show in one (the sealed stream).
	virtual void AfterSeal(uint64_t, CGroupOut&) {}
	virtual void Snapshot(CGroupOut&) {}
	virtual void TakeEnd(CGroupOut& out) = 0;
	virtual void Wipe() {}
	virtual void WipeNow() {}
protected:
	~ISrmStreamEncoder() {}
};

// Before the first take. One encoder per range of 256 types (RT_EVIDENCE, ...); null takes it away.
void WriterRegister(uint16_t first_ring_type, ISrmStreamEncoder* encoder);

// ---------------------------------------------------------------------------------------------
// Control, from the main thread
// ---------------------------------------------------------------------------------------------

// Copied by the call. 'head' holds the tags 1, 2 and 5 to 14. The writer adds tag 3 (key 0) and, for a release build,
// tags 4 and 15. It also fills in tag 5, because only the writer knows how the take before ended, and it takes the
// start and the frequency of the clock from tag 6.
struct STakeOpen { SPrologue prologue; const uint8_t* head; uint32_t head_bytes; };

struct SWriterLimits
{
	int keep_unsaved;
	uint64_t unsaved_max_bytes, min_free_bytes, max_take_bytes;
	uint32_t autosave_min_s;
};

// Allocates the ring and the blob path, creates the thread and waits until it has looked into the folder (at most
// 5 s, normally a few milliseconds), so that WriterStatus is right afterwards. False: no memory, no thread, or the
// writer before has not ended.
bool WriterStart(const wchar_t* demos_folder);
// Drains the ring, closes the group and waits at most 3 s, and 2 s more for every end and snapshot that the writer has not
// carried out yet: each may hold its seal back (CGroupOut::HoldSeal). A take that had no TA_END stays without an END.
bool WriterStop();		// false: the writer did not end in time and goes on by itself
void WriterSetLimits(const SWriterLimits& l);
// For the string treatment, before WriterStart.
void WriterSetNames(const SPrivacyNames& names);
// Release build only, before WriterStart: the key that signs the HEAD, and the text of the certificate. The text is copied.
// key: gives the key on the writer's thread, for the one signature of a take; the writer keeps no copy. NULL, or n = 0: no
// release build.
void WriterSetRelease(void (*key)(SPrivateKey& out), const char* certificate, uint32_t n);

// Queues one control record. The writer carries the decision out with CTakeFiles on its own thread, in the order END,
// SAVE_ENDED, prune, START (and SNAPSHOT, MOVE_*, DELETE_*). 'next' goes with TA_START, 'name' with a save.
void WriterDecision(const STakeDecision& d, const STakeOpen* next_or_null, const char* name_or_null);
// Epoch + 1; the next group is a key group.
void WriterEpoch();
// The next group is a key group (video mode change).
void WriterKey();
// Drains and flushes from the calling thread; no END. At most about 1 s; gives up when the writer does not answer.
// 'terminating': the process ends afterwards (the engine's fatal handler). The take then gets nothing more, and the
// next key of the ratchet is destroyed behind the fatal seal.
void WriterFatal(bool terminating);

struct SWriterStatus
{
	bool take_open;
	bool held_take;			// true from WriterDecision with TA_END on
	bool old_file;			// a take of an earlier process is in _unsaved: old_name is the newest, old_closed: it has its END
	bool old_closed;
	wchar_t old_name[260];
	uint64_t t_us, file_bytes;
	uint32_t dropped;		// in this take
	uint32_t lag_ms;		// since the writer last emptied the ring
	uint32_t seals, last_error;
	SSha256 chain;			// as in the last seal
	uint8_t take_id[16];
};
void WriterStatus(SWriterStatus& out);		// any thread

enum EWriterEvent
{
	WE_DISK_LOW = 1, WE_WRITE_ERROR = 2, WE_SIZE_LIMIT = 3,	// once per take; the main thread answers with a decision
	WE_SAVED = 4,			// path
	WE_NOTHING_TO_SAVE = 5,
	WE_UNSAVED_RUNS = 6,	// finished runs are still unsaved
	// A demo was not copied, moved or deleted, or a take that was to be saved at its end has no END (path: its name).
	// Recording is not affected.
	WE_SAVE_FAILED = 7
};
struct SWriterEvent { int kind; wchar_t path[260]; bool closed; };	// closed: WE_SAVED only, the file has its END
bool WriterPoll(SWriterEvent& out);			// main thread, once per frame

// The clock tuple of E.8, also for HEAD tag 6. preempted: the sample took more than 200 us.
void SampleClocks(uint64_t clock[8], bool& preempted);

// ---------------------------------------------------------------------------------------------
// Standalone tests only
// ---------------------------------------------------------------------------------------------

// Each may be null. Set them before WriterStart.
struct SWriterTest
{
	uint64_t (*now)();							// instead of QueryPerformanceCounter
	void (*clocks)(uint64_t clock[8], bool& preempted);	// instead of SampleClocks
	bool (*write)(void* file, const void* p, uint32_t n);	// instead of WriteFile; false counts as "disk full"
	bool (*free_space)(uint64_t& bytes);
	void (*sync_disk)(void* file);				// instead of the FlushFileBuffers every 15 s
	bool no_hold;								// no seal waits (CGroupOut::HoldSeal)
};
void WriterTest(const SWriterTest& t);
// Waits until the writer has finished a cycle that began after this call, and the copy thread its work.
bool WriterTestSync(uint32_t timeout_ms);

}	// namespace srmd
