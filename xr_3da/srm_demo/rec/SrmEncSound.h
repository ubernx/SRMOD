#pragma once

// The sound stream of the recorder (design C.7.9, D.3, D.5, E.6,
// E.6a SND, E.12): the facts that the sound sink pushes into the ring once per sound update, the builder that makes
// them on the sound thread, and the encoder that turns them into SND records on the writer thread.
//
// The walk of xrSound gives its own voice ids (never 0, never used twice in a process). The encoder maps them to the
// voice ids of the file, which rise from 1 per take, keeps the table of live voices (at most kMaxVoices; a further
// voice is not recorded and is counted, EVT NOTE 2), and repeats the table in every key group: GLOBALS, then a START
// with flag VOF_CARRIED and the present offset for every live voice, and a STOPPING behind the START of a voice that
// is fading out. Values outside the limits of E.12 are replaced (NOTE 1) so that Encode never refuses a record.
//
// The builder only copies values (no float arithmetic, no allocation). Everything else happens on the writer thread.
//
// Pure: standard library types only, nothing throws, no allocation.

#include "SrmWriter.h"
#include "SrmPuppetMap.h"
#include "../format/SrmRecordsWorld.h"

namespace srmd {

enum
{
	kMaxVoices = 512,			// live voices of a take (D.5, E.12)
	kSndBuffer = 256 << 10,		// the sink's buffer for one sound update (D.3)
	kSndNameMax = 260,			// bytes of a sound name in a fact; the dictionary refuses what is longer than a name
	kSndFactMin = 1024			// the smallest buffer a builder takes: one item with the longest name fits
};

// ---------------------------------------------------------------------------------------------
// Ring facts of the range RT_SOUND
// ---------------------------------------------------------------------------------------------

// SSndFactHead, then 'count' items. An item is SSndItem and, for SI_START, name_len bytes of the name; the next item
// starts at the next multiple of 4 behind it.
enum ESoundFact { SF_EVENTS = RT_SOUND + 1 };

enum ESndItemKind : uint8_t { SI_START = 1, SI_UPDATE = 2, SI_REWIND = 3, SI_STOPPING = 4, SI_STOP = 5, SI_GLOBALS = 6 };

struct SSndFactHead
{
	uint32_t serial;			// of the sink that made the fact; a change means that the walk starts every voice again
	uint32_t timer_ms;			// the sound core's timer of the update
	uint32_t count;				// items
	uint32_t bytes;				// of the items behind this head
};

struct SSndItem
{
	uint8_t kind;				// ESndItemKind
	uint8_t flags;				// SI_START: EVoiceFlag bits 0 to 4
	uint16_t name_len;			// SI_START: bytes of the name behind the item
	uint32_t id;				// the walk's voice id
	uint32_t object;			// SI_START: address of the object that plays it, 0: none
	uint32_t value;				// START offset ms, UPDATE mask, REWIND offset ms, STOP cut, GLOBALS paused
	// START: x, y, z, volume, frequency, min distance, max distance, occlusion.
	// UPDATE: x, y, z, volume, frequency, -, -, occlusion. GLOBALS: effects, factor, music, master.
	float f[8];
};

// Collects the calls of one sound update into one fact and pushes it at End (or earlier when the buffer is full).
// One thread: the one that runs the sound update.
class CSndFactBuilder
{
public:
	// False: the fact was not taken (no room in the ring, no take, the take start is not in yet).
	typedef bool (*FPush)(void* context, const void* p, uint32_t n);

	CSndFactBuilder();
	// Before the first Begin. capacity at least kSndFactMin; a builder without a buffer does nothing.
	void Attach(uint8_t* buffer, uint32_t capacity, FPush push, void* context);

	void Begin(uint32_t serial, uint32_t timer_ms);
	void Start(uint32_t id, const char* name, uint32_t flags, uint32_t offset_ms, const float pos[3], float volume,
	           float frequency, float min_distance, float max_distance, float occlusion, uint32_t object = 0);
	void Update(uint32_t id, uint32_t mask, const float pos[3], float volume, float frequency, float occlusion);
	void Rewind(uint32_t id, uint32_t offset_ms);
	void Stopping(uint32_t id);
	void Stop(uint32_t id, uint32_t cut);
	void Globals(float effects, float factor, float music, float master, uint32_t paused);
	// Pushes what was collected; an update without a call pushes nothing.
	void End();
	// A push was refused since the last call: the encoder has lost events and the walk has to start every voice again.
	bool TakeRefused();

private:
	SSndItem* Item(uint8_t kind, uint32_t id, uint32_t name_len);
	void Flush();

	uint8_t* m_buf;
	uint32_t m_cap, m_used, m_count;
	uint32_t m_serial, m_timer;
	FPush m_push;
	void* m_context;
	bool m_refused;
};

// ---------------------------------------------------------------------------------------------
// The encoder of the SND stream
// ---------------------------------------------------------------------------------------------

class CSoundEncoder : public ISrmStreamEncoder
{
public:
	CSoundEncoder();

	virtual void TakeStart(CGroupOut& out);
	virtual void Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out);
	virtual void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) {}
	virtual void Key(uint64_t t_us, CGroupOut& out);
	virtual void Epoch(uint32_t epoch, CGroupOut& out);
	virtual void Idle(uint64_t t_us, CGroupOut& out);
	virtual void TakeEnd(CGroupOut& out);

	// Where the puppet of a sound's object is asked for. Before the writer starts; without it every puppet is 0.
	void Puppets(const ISrmPuppetMap* map) { m_puppets = map; }

	// For the tests.
	uint32_t Live() const { return m_live; }
	// The file's voice id of a walk id; 0: not live.
	uint32_t FileId(uint32_t walk_id) const;

private:
	struct SVoice
	{
		uint32_t walk, file, sound;
		uint8_t flags, occlusion;
		bool stopping;
		bool frozen;			// paused with the core: the offset stands still
		float position[3];
		float volume, frequency, min_distance, max_distance;
		uint32_t offset_ms;		// at at_us
		uint64_t at_us;
		// Its puppet: the capture's key once it is known. Until then the object's address and the time of the start.
		uint32_t puppet_key, object;
		uint64_t start_us;
	};
	enum { kHash = 2 * kMaxVoices, kNone = 0xFFFF };

	void Item(const SSndItem& it, const char* name, uint64_t t_us, CGroupOut& out);
	void Start(const SSndItem& it, const char* name, uint64_t t_us, CGroupOut& out);
	void Update(const SSndItem& it, uint64_t t_us, CGroupOut& out);
	void Globals(const SSndItem& it, uint64_t t_us, CGroupOut& out);
	void StopAll(uint64_t t_us, CGroupOut& out);
	bool PutStart(const SVoice& v, uint8_t extra_flags, uint32_t offset_ms, uint64_t t_us, CGroupOut& out);
	template <class T> bool Emit(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type, const T& v);
	uint32_t Present(const SVoice& v, uint64_t t_us) const;

	int Find(uint32_t walk) const;			// index into m_voice; -1: none
	void Insert(uint32_t walk, uint16_t index);
	void Remove(int index);
	uint32_t Slot(uint32_t walk) const;		// of the hash table, where walk is or would be

	SVoice m_voice[kMaxVoices];
	uint32_t m_live;
	uint16_t m_hash[kHash];					// index into m_voice, kNone: free
	uint32_t m_next_file;
	uint32_t m_serial;
	bool m_serial_known;
	bool m_have_globals;
	SSndGlobals m_globals;
	uint32_t m_replaced, m_over_limit;		// for NOTE 1 and NOTE 2
	const ISrmPuppetMap* m_puppets;
};

// The record byte of an occlusion (x 1/255), as the walk of xrSound computes it for its threshold.
uint8_t SndOcclusionToByte(float occlusion);

}	// namespace srmd
