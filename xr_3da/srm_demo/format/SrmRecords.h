#pragma once

// Record registry of the .srdm format, evidence part (design
// E.5, E.6a, E.8): DICT ENTRY, FRAME, ACTOR, INPUT, EVT, LEDGER, and the payloads of HEAD, SEAL and END.
// CAM, WORLD, ENV, FX, UI2D, SND and DICT FONT are in SrmRecordsWorld.h.
//
// This is the single definition of the record bytes: recorder, reader, verifier and tests use these functions.
// Rules that hold for every record:
//
// - Encode gives the body length, or 0 when the body does not fit into cap or when a value is outside its range.
//   So a writer cannot produce a record that a reader refuses. (The body of EVT DEATH is empty: 0 is right there.)
// - Decode gives false when the body is shorter than its row, a value is outside its range or a float is not
//   finite; 'out' is all zero then. Bytes behind the last known field are ignored, because later versions of a
//   record type append fields (E.11). Unknown flag bits are kept.
// - A dictionary id is a uint32_t. 0 is refused where the row does not say "0: none". Whether the id exists and
//   has the right kind is the caller's check. So is everything that needs the record before: rising ids, the
//   size of the dictionary and the character set of names (E.12).
// - Pointers in a decoded record point into the body that was given to Decode.
// - A 'u32' that holds float bits (fTimeDelta, the measured value) is evidence and is not checked for finite.
//
// Base-coded records (FRAME F, ACTOR A, INPUT DEVICE) take the base explicitly. The caller zeroes it at every
// block start and moves it on after every record (Advance; for ACTOR A the record itself is the next base). When
// one of them is refused, the base is lost: the rest of the block has to be skipped.
//
// Pure: standard library types only, no allocation, nothing throws.

#include "SrmCodec.h"
#include "../crypto/SrmCrypto.h"

namespace srmd {

enum
{
	kMaxStrBytes = 260,			// one 'str'
	kMaxDictId = 262144,		// entries of one dictionary
	kMaxInputItems = 64,		// items of one INPUT DEVICE record
	kMaxPosition = 100000		// metres from the origin, each axis
};

// Record numbers inside their block type.
enum EDictRecord : uint8_t { DICT_ENTRY = 1 };
enum EFrameRecord : uint8_t { FRAME_ANCHOR = 1, FRAME_F = 2, FRAME_LOADSTEP = 3 };
enum EActorRecord : uint8_t { ACTOR_A = 1, ACTOR_SLOW = 2 };
enum EInputRecord : uint8_t { INPUT_DEVICE = 1, INPUT_DELIVERED = 2, INPUT_LEVEL = 3, INPUT_LOOK = 4 };
enum EEvtRecord : uint8_t
{
	EVT_CMD = 1, EVT_CVAR = 2, EVT_CVARSNAP = 3, EVT_KERNEL = 4, EVT_LOADTITLE = 5, EVT_QUICKLOAD = 6, EVT_MENU = 7,
	EVT_PAUSE = 8, EVT_FOCUS = 9, EVT_VIDMODE = 10, EVT_SEQUENCE = 11, EVT_TIMER = 12, EVT_SAVE_WRITTEN = 13,
	EVT_SAVE_LOAD = 14, EVT_TELEPORT = 15, EVT_TIMEFACTOR = 16, EVT_HIT = 17, EVT_DEATH = 18, EVT_ITEM = 19,
	EVT_SHOT = 20, EVT_USE = 21, EVT_RANDOM = 22, EVT_FEATURE = 23, EVT_GAP = 24, EVT_NOTE = 25, EVT_STATE = 26,
	EVT_SLEEPGAP = 27, EVT_LEVEL = 28
};
enum ELedgerRecord : uint8_t
{
	LEDGER_OPEN = 1, LEDGER_HASH = 2, LEDGER_ARCHIVE = 3, LEDGER_MODULE = 4, LEDGER_CONFIG = 5, LEDGER_REPEAT = 6
};

// The usual pair of functions for one struct.
#define SRMD_RECORD(T) \
	size_t Encode(const T& v, uint8_t* out, size_t cap); \
	bool Decode(const uint8_t* in, size_t n, T& out);

// ---------------------------------------------------------------------------------------------
// DICT (02)
// ---------------------------------------------------------------------------------------------

enum EDictKind : uint8_t
{
	DK_VISUAL = 1, DK_SECTION = 2, DK_TEXTURE = 3, DK_FONT = 4, DK_SOUND = 5, DK_PARTICLE = 6, DK_LEVEL = 7,
	DK_NAME = 8, DK_COMMAND = 9, DK_MODULE = 10, DK_FILE = 11, DK_TEXT = 12, DK_SAVE = 13
};

struct SDictEntry
{
	uint32_t id;				// 1 to kMaxDictId; the reader checks that it is the id before + 1
	// EDictKind. 1 to 255: a reader keeps an entry of a later kind, so that the ids behind it still rise without a
	// hole; it resolves to nothing (DictNameOk). The writer passes only EDictKind values (TreatByKind refuses others).
	uint8_t kind;
	const char* s;				// no terminator
	uint32_t n;					// at most kMaxStrBytes
};

SRMD_RECORD(SDictEntry)

// ---------------------------------------------------------------------------------------------
// FRAME (10)
// ---------------------------------------------------------------------------------------------

enum EFrameFlag : uint32_t
{
	FRF_PAUSED = 1 << 0,
	FRF_ACTIVE = 1 << 1,			// the window is active
	FRF_PRECACHE = 1 << 2,
	FRF_MENU = 1 << 3,
	FRF_LEVEL_READY = 1 << 4,
	FRF_RENDERED = 1 << 5,			// the frame before was rendered
	FRF_TIMERS_DRIVEN = 1 << 6,
	FRF_WORLD_TICK = 1 << 7,		// the frame before had a world tick
	FRF_CONSTANT_FPS = 1 << 8,
	FRF_DRIVEN_BRANCH = 1 << 9		// the branch for a clock that a tool drives
};

// The running values before the first F of a block: first record of every FRAME block, and the base of F.
struct SFrameAnchor
{
	uint64_t qpc;
	uint32_t time_global;		// dwTimeGlobal
	uint32_t frame;				// dwFrame
	uint32_t ftime_delta;		// bits of fTimeDelta
	uint32_t steps;				// physics steps in total
};

// Absolute values here, differences in the file. The differences are taken modulo 2^32 (QPC: 2^64), because
// dwTimeGlobal and the step counter may start again in the middle of a block.
struct SFrameRec
{
	uint64_t qpc;
	uint32_t flags;				// EFrameFlag
	uint32_t time_global;
	uint32_t ftime_delta;		// bits
	uint32_t measured;			// bits of the value that the engine fed into its filter
	uint32_t time_delta;		// dwTimeDelta
	uint32_t frame;
	uint32_t steps;				// physics steps in total, as in the anchor
};

struct SFrameLoadStep { uint8_t stage; };

SRMD_RECORD(SFrameAnchor)
size_t Encode(const SFrameRec& v, const SFrameAnchor& base, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, const SFrameAnchor& base, SFrameRec& out);
SRMD_RECORD(SFrameLoadStep)

// The base for the next F. A reader starts with the ANCHOR of the block, a writer writes the base it holds as the
// ANCHOR of the next block.
void Advance(SFrameAnchor& base, const SFrameRec& v);

// ---------------------------------------------------------------------------------------------
// ACTOR (17)
// ---------------------------------------------------------------------------------------------

enum EActorWord
{
	AW_POSITION = 0,			// x, y, z
	AW_VELOCITY = 3,			// x, y, z
	AW_YAW = 6,					// of the active camera object, not of the device camera
	AW_PITCH = 7,
	AW_REAL_STATE = 8,
	AW_WISHFUL_STATE = 9,
	AW_FLAGS = 10,				// EActorFlag
	kActorWords = 11
};

enum EActorFlag : uint32_t { ACF_PRESENT = 1, ACF_ALIVE = 2, ACF_IN_HOLDER = 4, ACF_FIRST_PERSON = 8 };

// The words 0 to 7 are float bits (FloatBits). The base is the A before in the same block.
struct SActorRec { uint32_t word[kActorWords]; };

struct SActorSlow
{
	float health, power, radiation, psy, bleeding, satiety, armour;
	uint8_t slot;
	uint16_t ammo_magazine;
	uint16_t ammo_total;
	uint8_t fire_mode;
	uint8_t zoom;
	uint16_t items;
	uint32_t money;
	float weight;
	uint32_t active_item;		// dict section, 0: none
	uint8_t dialog;				// open dialog kind
};

size_t Encode(const SActorRec& v, const SActorRec& base, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, const SActorRec& base, SActorRec& out);
SRMD_RECORD(SActorSlow)

// ---------------------------------------------------------------------------------------------
// INPUT (20)
// ---------------------------------------------------------------------------------------------

enum { kMaskedKey = 255 };		// offset, key and dik of a masked key (F.9)

struct SInputItem
{
	uint32_t offset;
	int32_t data;
	uint32_t time_ms;			// absolute here, differences modulo 2^32 in the file
	uint32_t sequence;
};

// Time stamp and sequence number of the last item of each device in this block.
struct SInputBase { uint32_t time_ms[2], sequence[2]; };

struct SInputDevice				// for Encode
{
	uint8_t device;				// 0 keyboard, 1 mouse
	uint8_t result;				// 0 ok, 1 buffer overflow, 2 device lost, 3 other error
	uint32_t count;				// at most kMaxInputItems
	const SInputItem* items;
};

struct SInputDeviceView			// from Decode
{
	uint8_t device;
	uint8_t result;
	uint32_t count;
	SInputBase first, last;		// the base before and after this record
	const uint8_t* items;
	uint32_t item_bytes;
	// Where the item after the last one asked for starts, so that a loop over all items is linear.
	mutable uint32_t at, at_byte, at_time, at_sequence;
};

struct SInputDelivered
{
	uint8_t kind;				// 0 key press, 1 key release, 2 key hold, 3 mouse press, 4 mouse release, 5 mouse hold, 6 mouse move, 7 wheel
	uint32_t key;
	int32_t dx, dy;
};

struct SInputLevel
{
	uint8_t kind;				// 0 press, 1 release, 2 hold, 3 mouse move, 4 wheel
	uint32_t dik;
	uint32_t action;
	int32_t dx, dy;
};

struct SInputLook { int32_t dx, dy; float scale_x, scale_y, yaw0, pitch0, yaw1, pitch1; };

size_t Encode(const SInputDevice& v, const SInputBase& base, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, const SInputBase& base, SInputDeviceView& out);
bool Item(const SInputDeviceView& v, uint32_t i, SInputItem& out);
void Advance(SInputBase& base, const SInputDevice& v);
void Advance(SInputBase& base, const SInputDeviceView& v);
SRMD_RECORD(SInputDelivered)
SRMD_RECORD(SInputLevel)
SRMD_RECORD(SInputLook)

// ---------------------------------------------------------------------------------------------
// EVT (21)
// ---------------------------------------------------------------------------------------------

enum ETimerState : uint8_t { TFS_ARMED = 1, TFS_RUNNING = 2, TFS_FINISHED = 4, TFS_SUSPENDED = 8 };

// The field group TF.
struct STimerFacts
{
	uint8_t state;				// ETimerState
	uint8_t start_reason;
	uint64_t rta_ticks, igt_ticks, map_ticks;
	uint64_t zero_qpc;
	int32_t split_index;		// -1: none
	uint32_t split_count;
	uint32_t stutter_ms;
	uint32_t split_name;		// dict text, 0: none
};

struct SEvtCmd
{
	uint32_t name;				// dict command
	uint32_t args;				// dict text, 0: none
	bool enabled;
	uint8_t depth;
	uint8_t origin;				// 0 typed, 1 bind, 2 configuration file, 3 script, 4 engine
};

struct SEvtCvar { uint32_t name, status; };		// dict command, dict text

struct SCvarItem { uint32_t name, status; };
struct SEvtCvarSnap				// for Encode
{
	uint8_t reason;				// 0 take start, 1 epoch start, 2 take end or snapshot
	uint32_t count;
	const SCvarItem* items;
};
struct SEvtCvarSnapView			// from Decode
{
	uint8_t reason;
	uint32_t count;
	const uint8_t* items;
	uint32_t item_bytes;
	mutable uint32_t at, at_byte;	// see SInputDeviceView
};

enum EKernelKind : uint8_t { KERNEL_QUIT = 0, KERNEL_START = 1, KERNEL_DISCONNECT = 2 };
struct SEvtKernel { uint8_t kind; uint32_t a, b; };		// EKernelKind; dict text, 0: none
struct SEvtLoadTitle { uint32_t text; };
struct SEvtQuickLoad { uint32_t save; };
struct SEvtMenu { bool on; };
struct SEvtPause { bool on, timer, sound; uint32_t reason; };	// dict text, 0: none
struct SEvtFocus { bool active; };
struct SEvtVidMode { uint16_t width, height; bool fullscreen; uint8_t renderer; float gamma, brightness, contrast; };
struct SEvtSequence { bool start; uint32_t name; };

enum ETimerKind : uint8_t
{
	TIMER_RESET = 0, TIMER_START = 1, TIMER_SPLIT = 2, TIMER_SKIP = 3, TIMER_UNDO = 4, TIMER_FINISH = 5,
	TIMER_IGT_SETBACK = 6, TIMER_CONFIG_RELOAD = 7
};
struct SEvtTimer { uint8_t kind; STimerFacts tf; };		// ETimerKind

struct SEvtSaveWritten { uint32_t save, raw, stored, open_ref; };	// open_ref: ledger open reference, 0: none
struct SEvtSaveLoad { uint32_t save, open_ref; };		// open_ref: ledger open reference of the opened file, 0: none
struct SEvtTeleport { float position[3]; };
struct SEvtTimeFactor { float factor; };
struct SEvtHit { float power; uint8_t hit_type; uint32_t attacker; };	// puppet, 0: none or unknown
struct SEvtDeath {};
struct SEvtItem { uint8_t op; uint32_t section; };		// 0 take, 1 drop
struct SEvtShot { uint32_t section; };
struct SEvtUse { uint32_t section; };
struct SEvtRandom { uint32_t word; };
struct SEvtFeature { uint8_t bit, flags; uint32_t detail; };	// bit 0 to 63; flags bit 0: set before this take; dict text, 0: none
struct SEvtGap { uint32_t dropped; };

enum ENoteKind : uint8_t
{
	NOTE_NOT_FINITE = 1, NOTE_VOICE_LIMIT = 2, NOTE_PUPPET_LIMIT = 3, NOTE_BLOB_FULL = 4, NOTE_LIST_CUT = 5,
	NOTE_DICT_FULL = 6			// or a name that no name of its kind may be: left out, or written as another one (PlainName)
};
struct SEvtNote { uint8_t kind; uint32_t count; };		// ENoteKind

enum EStateFlag : uint8_t
{
	STF_PAUSED = 1, STF_MENU = 2, STF_ACTIVE = 4, STF_LOADING = 8, STF_LEVEL_READY = 16, STF_SEQUENCE = 32
};
struct SEvtState
{
	uint8_t flags;				// EStateFlag
	STimerFacts tf;
	float time_factor;
	uint64_t features;
	uint32_t level, save;		// dict level; dict save name that was loaded last; 0: none
	uint8_t load_stage;
	uint32_t load_title;		// dict text, 0: none
};

struct SEvtSleepGap { uint64_t us; };
struct SEvtLevel { uint32_t level; };

SRMD_RECORD(SEvtCmd)
SRMD_RECORD(SEvtCvar)
size_t Encode(const SEvtCvarSnap& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SEvtCvarSnapView& out);
bool Item(const SEvtCvarSnapView& v, uint32_t i, SCvarItem& out);
SRMD_RECORD(SEvtKernel)
SRMD_RECORD(SEvtLoadTitle)
SRMD_RECORD(SEvtQuickLoad)
SRMD_RECORD(SEvtMenu)
SRMD_RECORD(SEvtPause)
SRMD_RECORD(SEvtFocus)
SRMD_RECORD(SEvtVidMode)
SRMD_RECORD(SEvtSequence)
SRMD_RECORD(SEvtTimer)
SRMD_RECORD(SEvtSaveWritten)
SRMD_RECORD(SEvtSaveLoad)
SRMD_RECORD(SEvtTeleport)
SRMD_RECORD(SEvtTimeFactor)
SRMD_RECORD(SEvtHit)
SRMD_RECORD(SEvtDeath)
SRMD_RECORD(SEvtItem)
SRMD_RECORD(SEvtShot)
SRMD_RECORD(SEvtUse)
SRMD_RECORD(SEvtRandom)
SRMD_RECORD(SEvtFeature)
SRMD_RECORD(SEvtGap)
SRMD_RECORD(SEvtNote)
SRMD_RECORD(SEvtState)
SRMD_RECORD(SEvtSleepGap)
SRMD_RECORD(SEvtLevel)

// ---------------------------------------------------------------------------------------------
// LEDGER (22)
// ---------------------------------------------------------------------------------------------

enum EFileClass : uint8_t
{
	FC_OTHER = 0, FC_CONFIG = 1, FC_XML = 2, FC_SCRIPT = 3, FC_SPAWN = 4, FC_CFORM = 5, FC_GEOMETRY = 6, FC_MODEL = 7,
	FC_SHADER = 8, FC_TEXTURE = 9, FC_SOUND = 10, FC_SAVE = 11, FC_CONSOLE = 12
};
enum EOpenFlag : uint8_t { OPF_START_SCAN = 1, OPF_HIDES_ARCHIVE = 2, OPF_STREAM = 4, OPF_WRITTEN = 8 };

struct SLedgerOpen
{
	uint32_t ref;				// open reference, from 1
	uint32_t file;				// dict file
	uint8_t cls;				// EFileClass
	uint8_t flags;				// EOpenFlag
	uint32_t archive;			// archive index + 1, 0: loose file
	uint32_t offset, size, stored, mtime;
};

enum EHashStatus : uint8_t { HASH_EXACT = 0, HASH_REREAD = 1, HASH_CHANGED = 2, HASH_UNREADABLE = 3, HASH_CACHED = 4,
	HASH_HELD = 5,				// read again, as HASH_REREAD, but another program held the file before
	HASH_STILL_HELD = 6 };		// another program held it, and the take ended

struct SLedgerHash
{
	uint32_t ref;
	uint8_t status;				// EHashStatus
	SSha256 hash;				// not with HASH_UNREADABLE and HASH_STILL_HELD
	uint32_t held_ms;			// with the last two alone: from the first time that the recorder could not open or read the file
};
struct SLedgerArchive { uint32_t index; uint32_t name; uint64_t size; SSha256 table_hash; };	// name: dict file
struct SLedgerModule
{
	uint32_t name;				// dict module
	uint8_t where;				// 0 game folder, 1 system, 2 other
	uint32_t size;
	uint32_t link_time;
	uint16_t version[4];
	bool has_hash;
	SSha256 hash;
	bool renamed;				// the name of the file holds other characters or is longer (PlainName, SrmSanitise.h); in the byte of 'where', 16
};
struct SLedgerConfig { uint8_t which; SSha256 hash; };		// 0 pSettings
// The file of OPEN record 'ref' was opened 'count' more times since that OPEN or its last REPEAT, with the same size
// and time and, where the bytes were copied, the same hash.
struct SLedgerRepeat { uint32_t ref, count; };

SRMD_RECORD(SLedgerOpen)
SRMD_RECORD(SLedgerHash)
SRMD_RECORD(SLedgerArchive)
SRMD_RECORD(SLedgerModule)
SRMD_RECORD(SLedgerConfig)
SRMD_RECORD(SLedgerRepeat)

// ---------------------------------------------------------------------------------------------
// HEAD (01), E.5
// ---------------------------------------------------------------------------------------------

enum EHeadTag : uint16_t
{
	HT_SCHEMA = 1, HT_BUILD = 2, HT_KEY0 = 3, HT_CERTIFICATE = 4, HT_PREV = 5, HT_CLOCK = 6, HT_CHALLENGE = 7,
	HT_START = 9, HT_MACHINE = 10, HT_VIDEO = 11, HT_SETTINGS = 12, HT_TIMER = 13, HT_PRIVACY = 14, HT_SIGNATURE = 15
};

// The binary tags. 3 and 15 are plain byte strings of 64 bytes, 14 is one u32.
struct SHeadPrev { uint8_t take_id[16]; SSha256 chain; };	// tag 5, 48 bytes; all zero: no take before
struct SHeadClock				// tag 6, 96 bytes
{
	uint64_t qpc, qpc_frequency;	// the frequency is not 0
	uint64_t clock[8];			// clock tuple, see SSealPayload
	uint64_t utc_filetime;
	int32_t bias_min;			// time zone
};
struct SHeadChallenge			// tag 7, 100 bytes
{
	uint8_t type;				// 0 none, 1 moderator text
	SSha256 text_hash;
	char text[64];				// zero-padded; a text of 64 bytes has no terminator
};
struct SHeadTimer { STimerFacts tf; bool take_has_run; };	// tag 13; split_name is 0

SRMD_RECORD(SHeadPrev)
SRMD_RECORD(SHeadClock)
SRMD_RECORD(SHeadChallenge)
SRMD_RECORD(SHeadTimer)

// Tag-length-value list of at most 16 KiB. Text checks its lines: key=value\n, keys [a-z0-9_] (in the certificate,
// tag 4, any character but '='), each key once, values of at most 255 bytes without NUL and line ends, a
// certificate of at most 4096 bytes. After a bad line, a tag used twice or an overflow Ok() is false.
class CHeadWriter
{
public:
	CHeadWriter() { Begin(nullptr, 0); }

	void Begin(uint8_t* buf, size_t cap);
	void Text(uint16_t tag, const char* key_value_lines, size_t n);
	void Bin(uint16_t tag, const void* p, size_t n);
	size_t Size() const { return m_size; }
	bool Ok() const { return m_ok; }

private:
	uint8_t* m_buf;
	size_t m_cap;
	size_t m_size;
	bool m_ok;
};

class CHeadReader
{
public:
	CHeadReader() : m_p(nullptr), m_n(0) {}

	// False: longer than 16 KiB, a length that leaves the payload, or a tag that stands there twice.
	bool Open(const uint8_t* payload, size_t n);
	bool Find(uint16_t tag, const uint8_t*& p, size_t& n) const;
	// The value with a terminator. False, and an empty text in out: no such tag or key, a malformed line in the
	// tag, the key twice, or a value that does not fit into cap.
	bool Value(uint16_t tag, const char* key, char* out, size_t cap) const;

private:
	const uint8_t* m_p;
	size_t m_n;
};

// What the release key signs: SHA256("srdm1/take" | prologue | head with the 64 bytes of tag 15 zeroed). The
// writer puts 64 zero bytes as the last tag, asks for the digest and copies the signature over them.
SSha256 TakeDigest(const uint8_t prologue[64], const uint8_t* head, size_t n);

// ---------------------------------------------------------------------------------------------
// SEAL (30) and END (31), E.8. Decode wants exactly the fixed length.
// ---------------------------------------------------------------------------------------------

enum { kSealSize = 256, kEndSize = 192 };

enum ESealFlag : uint32_t { SEF_DROPPED = 1, SEF_LOADING = 2, SEF_PREEMPTED = 4, SEF_KEY_GROUP = 8 };

struct SSealPayload
{
	uint32_t index;
	uint32_t blocks;			// since the seal before, without this one
	SSha256 chain;				// after the block before this one
	uint64_t t_us;
	// 0 QPC, 1 rdtsc, 2 GetTickCount64, 3 timeGetTime, 4 GetSystemTimePreciseAsFileTime, 5 QueryUnbiasedInterruptTime,
	// 6 interrupt time and 7 system time of the shared kernel page
	uint64_t clock[8];
	uint32_t flags;				// ESealFlag
	uint32_t dropped;
	SPublicKey next_key;
	uint32_t seq;
	uint32_t epoch;
	SSignature sig;
};

struct SEndPayload
{
	// ETakeEndReason, 1 to 9 as written. A reader accepts 1 to 255: END has version 1 for good, and a reason of a
	// later version must not make an honest file "altered" (shown as "other (n)"). The writer checks its own value.
	uint8_t reason;
	uint32_t seq;
	uint64_t t_us;
	uint32_t seals;
	uint32_t dropped;
	uint64_t raw_bytes;
	uint64_t features;
	uint8_t next_take[16];
	SSha256 chain;				// after the INDEX block
	SSha256 index_hash;
	uint32_t epoch;
	SSignature sig;
};

SRMD_RECORD(SSealPayload)
SRMD_RECORD(SEndPayload)
#undef SRMD_RECORD

// What the seal and end signatures are over. The signature bytes of the payload are not read.
SSha256 SealDigest(const uint8_t take_id[16], const uint8_t payload[kSealSize]);	// SHA256("srdm1/seal" | take id | bytes 0 to 191)
SSha256 EndDigest(const uint8_t take_id[16], const uint8_t payload[kEndSize]);		// SHA256("srdm1/end" | take id | bytes 0 to 127)

}	// namespace srmd
