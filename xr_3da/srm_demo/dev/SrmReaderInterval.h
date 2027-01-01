#pragma once

// The decoded key interval of a .srdm demo and the state of the scene at one instant
// (design C.7.10 SSrmInterval, E.6, E.6a, G.4 to G.7).
//
// A key interval runs from a key group to the next key group (4 s). It is decoded once into sample arrays: puppets
// with their moves, blend states, physics bones and events, lights, effects with the LIVE list of the key group,
// bullets of the last 4 s, wallmarks of the last 300 s, voices, the HUD track, the post-process track, weather and
// bolts of the last 10 s. Every interpolated track also holds the first sample of the next key group of the same epoch, so that the
// last 4 s interpolate across the boundary. Two intervals stay cached (CIntervalCache), so play, reverse play and
// scrubbing inside them decode nothing.
//
// The functions at the end give the scene at demo time t (and engine time e = g(t) for blends); they are functions
// of the interval and the time alone, so the scene is the same in any order of times (srm_show_test).
//
// The structs carry the names of C.7.10 in the global namespace, because ISrmDemoReader::Interval returns them. They
// use float x, y, z for a vector and x, y, z, w for a quaternion: the memory layout of Fvector and Fquaternion, which a
// pure header cannot name.
//
// A demo is hostile input: every record is checked (E.12), every array counts against one memory budget, a stream
// that loses a block waits for the next key group. Pure: standard library only, nothing throws. One object belongs to
// one thread at a time.
//
// What the readers of an interval must know (E.12 as built):
// - Ids. A record that would create a known id (SPAWN, LIGHT, CREATE, LIVE, START, BULLET) is refused. "An id that
//   does not rise" is not tested: a reader that starts at a key group sees the live tables in the recorder's order.
// - Parents. A parent id lies below the own id (the format) and the chain from a puppet to its root has at most two
//   links: SPAWN and ATTACH count the live chain above the new parent and the levels of live children below the
//   puppet. A parent that despawns leaves its children's ATTACH events as they are: such a child still names it, and
//   P23c does not show a puppet whose parent is not live at t (it has no matrix to follow).
// - A key group repeats places, looks, bones, blends, lights, the post-process. These samples keep the time of the record
//   that they repeat, so they may lie before t0 (the begin of the reach of at least a second, when that record is older).
//   The sample after the interval is the first one that is no repetition. So both sides of a key group go the same way.
// - A voice's puppet is not tested against the puppets: P32 treats a puppet that is not live as none.
// - Blend clocks (E.6a). U of a blend record is the dwTimeGlobal of the last F record at or before the record, minus
//   its age. A puppet whose next blend record lies beyond the next key group extrapolates up to the end of the
//   interval, and the next interval interpolates towards that later record: at the key group such a puppet may step
//   back (by at most the clock it ran in the gap; needs a gap of blend records above 1 s).
// - A stream that loses a block ends its tracks at that time; for FX that includes bullets in flight, whose end is
//   then their flight position at that time (no impact).

#include "../format/SrmRecordsWorld.h"

// ---------------------------------------------------------------------------------------------
// Puppets (C.7.10)
// ---------------------------------------------------------------------------------------------

struct SSrmXSample { uint64_t t_us; float pos[3]; float rot[4]; uint32_t cut; };	// metres; cut: no interpolation into it
// The reader's state at one BLENDS or TICK record: blends[first .. first + count). u_us is the engine time of the
// state: the dwTimeGlobal of the last F record at or before the record, minus its age. full: 1 when the record was
// BLENDS, 0 for a TICK.
struct SSrmBlendState { int64_t u_us; uint32_t first, count, full; uint64_t t_us; };
struct SSrmBoneSample { uint64_t t_us; uint32_t first, count; };	// bones[first .. first + count)
struct SSrmBone { uint8_t bone; float rot[4]; float pos[3]; };		// model space, metres

enum ESrmPuppetEvent { SPE_MASK = 1, SPE_POSE = 2, SPE_SPINS = 3, SPE_ATTACH = 4, SPE_VISUAL = 5 };
// index: into mask, pose, spin_list, attach or visual, by kind.
struct SSrmPuppetEvent { uint64_t t_us; uint32_t kind; uint32_t index; };
struct SSrmPose { uint32_t flags, root_bone; };						// EPoseFlag
struct SSrmSpin { uint32_t bone, side; float rot[4]; };
struct SSrmSpinList { uint32_t first, count; };						// spins[first .. first + count); 0 ends all spins

struct SSrmPuppetTrack
{
	uint32_t id, cls, visual, section, flags;	// visual: at t0; later ones are VISUAL events
	uint64_t t0_us, t1_us;						// life inside the interval: t0 <= t < t1; t1 UINT64_MAX: lives on
	uint32_t x_first, x_count, blend_first, blend_count, bone_first, bone_count, event_first, event_count;
};

// ---------------------------------------------------------------------------------------------
// Lights, effects, bullets, wallmarks (ENV, FX)
// ---------------------------------------------------------------------------------------------

struct SSrmLightSample
{
	uint64_t t_us;
	uint32_t flags;				// ELightFlag; LIF_CUT: no interpolation into it
	float pos[3], rot[4];
	float range;				// m
	float cone;					// rad
	float colour[3];
	uint32_t texture;			// dict, 0: none
};
struct SSrmLightTrack { uint32_t id; uint64_t t0_us, t1_us; uint32_t s_first, s_count; };

// Kinds: FX_PLAY, FX_STOP (arg 1: deferred), FX_PARENT (arg: index into parent), FX_DESTROY.
struct SSrmEffectEvent { uint64_t t_us; uint32_t kind, arg; };
struct SSrmParent { float matrix[12]; float velocity[3]; uint32_t flags; };		// flags: EEffectParentFlag
struct SSrmEffectTrack
{
	uint32_t id, effect, flags;	// effect: dict particle effect; flags: EEffectFlag at t0 (CREATE: auto remove only)
	uint64_t t0_us, t1_us;		// CREATE or LIVE of the key group; DESTROY, else UINT64_MAX
	int64_t play_us;			// LIVE of the key group: its time minus the time since its PLAY; else INT64_MIN
	uint32_t ev_first, ev_count;
};

struct SSrmBullet
{
	uint32_t id, flags, colour;
	uint64_t t0_us, t1_us;		// BULLET, BULLETEND (or the loss of its stream); t1 UINT64_MAX: no end within reach
	float pos[3], dir[3], speed;
	float end[3];
};
struct SSrmWallmark { uint64_t t_us; uint32_t texture, triangle; float point[3]; float size; };

// ---------------------------------------------------------------------------------------------
// Voices, HUD, post-process, weather (SND, CAM, ENV)
// ---------------------------------------------------------------------------------------------

// The state of a voice after one of its records. kind: SND_START, SND_UPDATE, SND_REWIND, SND_STOPPING, SND_STOP.
// offset_ms and offset_t_us: the offset of the last START or REWIND and when it was given.
struct SSrmVoiceEvent
{
	uint64_t t_us;
	uint32_t kind;
	uint32_t offset_ms;
	uint64_t offset_t_us;
	float pos[3];
	float volume, frequency;
	uint32_t occlusion;			// x 1/255
	uint32_t stopping, cut;
};
struct SSrmVoiceTrack
{
	uint32_t id, sound, flags, puppet;	// flags: EVoiceFlag of its START; puppet 0: none
	float min_distance, max_distance;	// m
	uint64_t t0_us, t1_us;				// START (or the key group's carried START); STOP, else UINT64_MAX
	uint32_t ev_first, ev_count;
};
struct SSrmSndGlobals { uint64_t t_us; float effects, factor, music, master; uint32_t paused; };

struct SSrmHudSet { uint64_t t_us; uint32_t flags, section, visual; uint64_t bone_mask; float hud_fov; uint32_t x_first, blend_first; };	// offsets within HUD sample tracks
struct SSrmPpSample { uint64_t t_us; float value[16]; };
struct SSrmWeather { uint64_t t_us; uint32_t cycle, effect; float effect_time, game_time, time_factor, wind, rain; };
struct SSrmBolt { uint64_t t_us; uint32_t model; float matrix[12]; float life; };

// ---------------------------------------------------------------------------------------------
// The interval
// ---------------------------------------------------------------------------------------------

struct SSrmInterval
{
	uint64_t t0_us, t1_us;		// [t0, t1): the key group's time and the next key group's (UINT64_MAX: none)
	uint32_t epoch;

	const SSrmPuppetTrack* puppet; uint32_t puppets;		// in rising id order
	const SSrmXSample* x; uint32_t xs;
	const SSrmBlendState* blend_state; uint32_t blend_states;
	const srmd::SBlendState* blends; uint32_t blend_count;
	const SSrmBoneSample* bone_sample; uint32_t bone_samples;
	const SSrmBone* bones; uint32_t bone_count;
	const SSrmPuppetEvent* event; uint32_t events;
	const uint64_t* mask; uint32_t masks;
	const SSrmPose* pose; uint32_t poses;
	const SSrmSpinList* spin_list; uint32_t spin_lists;
	const SSrmSpin* spins; uint32_t spin_count;
	const srmd::SAttachment* attach; uint32_t attaches;
	const uint32_t* visual; uint32_t visuals;
	const uint64_t* tick_us; uint32_t ticks;				// stamps of the WORLD records: the world ticks, rising, with the
														// last one before the interval and the first one after it

	const SSrmLightTrack* light; uint32_t lights;			// in rising id order
	const SSrmLightSample* light_sample; uint32_t light_samples;

	const SSrmEffectTrack* effect; uint32_t effects;		// in rising id order
	const SSrmEffectEvent* effect_event; uint32_t effect_events;
	const SSrmParent* parent; uint32_t parents;
	const SSrmBullet* bullet; uint32_t bullets;				// by their BULLET time
	const SSrmWallmark* wallmark; uint32_t wallmarks;		// by time, from t0 - 300 s on

	const SSrmVoiceTrack* voice; uint32_t voices;			// in rising id order
	const SSrmVoiceEvent* voice_event; uint32_t voice_events;
	const SSrmSndGlobals* globals; uint32_t globals_count;

	const SSrmHudSet* hud_set; uint32_t hud_sets;
	const SSrmXSample* hud_x; uint32_t hud_xs;				// camera space, metres
	uint32_t hud_blend_first, hud_blend_count;				// into blend_state
	const SSrmPpSample* pp; uint32_t pps;
	const SSrmWeather* weather; uint32_t weathers;
	const SSrmBolt* bolt; uint32_t bolts;					// by time, from t0 - 10 s on

	uint32_t refused;			// records, blocks and items of the interval and the next key group that were ignored
								// (E.12); the history before t0 is not counted, it was counted in its own interval
	uint32_t truncated;			// 1: the memory budget ended the decoding; what came before is valid
};

namespace srmd {

enum
{
	// One decoded interval. Decode holds at most this after it returns; while it puts the arrays into their final
	// order it holds up to twice this for a moment. Two cached intervals: at most 96 MiB held, 144 MiB while one of
	// them is decoded, inside the reader's 256 MiB.
	kIntervalMemory = 48u << 20,
	kLivePuppets = 4096,			// E.12
	kLiveLights = 256,
	kLiveEffects = 1024,
	kLiveVoices = 512,
	kLiveBullets = 1024,
	kWallmarksShown = 200			// G.6: the newest marks of the last 300 s
};
const uint64_t kWallmarkReachUs = 300000000ull;		// G.6
const uint64_t kBulletReachUs = 4000000ull;
const uint64_t kBoltReachUs = 10000000ull;			// BOLT: life at most 10 s, read back 10 s before the key group
const float kMaxBoltLife = 10.f;

// Results of Decode and CIntervalCache::At.
enum { IV_OK = 0, IV_NONE = 1, IV_LIMIT = 2 };

// What the decoder needs of a demo: the reader core gives the group table of its time line and inflated blocks.
struct SIvGroup
{
	uint64_t t_us;
	uint32_t epoch;
	uint32_t blocks;			// stream blocks of the group, without its SEAL
	uint16_t flags;				// EIndexGroupFlag (IGF_KEY)
	uint16_t streams;			// EIndexStream bits; IGS_FX tells where to look for wallmarks and bullets
};
struct SIvBlock { uint8_t type, version, flags; uint64_t t_us; };

class CPaceMap;

class IIntervalSource
{
public:
	virtual uint32_t Groups() = 0;
	virtual bool Group(uint32_t g, SIvGroup& out) = 0;			// group times rise
	// The header of block i of group g without its payload (the core has it in its block table). False: not known;
	// every state stream then waits for the next key group.
	virtual bool BlockHead(uint32_t g, uint32_t i, SIvBlock& head) = 0;
	// The inflated payload of that block, valid until the next call. The decoder asks only for blocks it reads: FX
	// (and ENV for bolts) before the key group, CAM, WORLD, ENV, FX, SND in the interval, CAM, WORLD, ENV in the next
	// key group. False: unreadable or damaged; the block's stream waits for the next key group.
	virtual bool BlockPayload(uint32_t g, uint32_t i, const uint8_t*& payload, uint32_t& n) = 0;
	virtual uint64_t CutUs() = 0;								// later records are not used (E.11); UINT64_MAX: none
	// dwTimeGlobal in ms of the last FRAME F record at or before t; with none before, of the first after; 0 without
	// frames. Asked once per time of a BLENDS, TICK, HUDB or HUDT record.
	virtual int64_t FrameGlobalMs(uint64_t t_us) = 0;
	virtual uint32_t DictKind(uint32_t id) = 0;					// EDictKind, 0: unknown id
	// W of the demo (SrmPaceMap.h). Null: the identity. Everything above is file time; Decode maps every demo time of the
	// finished interval through W at its end (engine times such as u_us stay).
	virtual const CPaceMap* PaceMap() { return nullptr; }

protected:
	~IIntervalSource() {}
};

// One decoded interval.
class CReaderInterval
{
public:
	explicit CReaderInterval(uint32_t budget = kIntervalMemory);
	~CReaderInterval();

	// Decodes the interval that starts at key group 'key'. IV_NONE: no such key group; IV_LIMIT: the budget ended the
	// decoding (View is valid and has 'truncated' set). 'before': the interval of the same source decoded last, or
	// null; when it is the complete key interval just before this one, its wallmarks stand for the FX history before
	// the bullet reach, so forward play does not read 300 s again at every key group. The result is the same.
	uint32_t Decode(IIntervalSource& src, uint32_t key, const CReaderInterval* before = nullptr);
	void Clear();

	bool Valid() const { return m_valid; }
	uint32_t Key() const { return m_key; }
	const SSrmInterval& View() const { return m_view; }
	// [t0, t1) in file time; View() holds paced times when the source has a W.
	uint64_t FileT0() const { return m_file_t0; }
	uint64_t FileT1() const { return m_file_t1; }
	uint64_t Memory() const;					// bytes held by the arrays

private:
	CReaderInterval(const CReaderInterval&);
	CReaderInterval& operator=(const CReaderInterval&);
	struct SImpl;

	SImpl* m_impl;
	SSrmInterval m_view;
	uint64_t m_file_t0, m_file_t1;
	uint32_t m_budget;
	uint32_t m_key;
	uint32_t m_next;			// the next key group, or the group count
	uint32_t m_result;
	bool m_valid;
};

// The two intervals of G.4.
class CIntervalCache
{
public:
	explicit CIntervalCache(uint32_t budget = kIntervalMemory);

	// Forgets both intervals: call it whenever the source's group table changes (Index, Check, Close).
	void Reset();
	// The interval that holds t: from the last key group at or before t to the next key group. IV_NONE: no key group
	// at or before t. *out is set for IV_OK and IV_LIMIT and valid until the next call. t is file time; the times in
	// *out are paced when the source has a W.
	uint32_t At(IIntervalSource& src, uint64_t t_us, const SSrmInterval** out);
	uint32_t Decodes() const { return m_decodes; }		// how often an interval was decoded

private:
	CReaderInterval& Slot(uint32_t s) { return s ? m_iv1 : m_iv0; }

	CReaderInterval m_iv0, m_iv1;
	uint32_t m_result[2];
	uint32_t m_last;			// the slot used last
	uint32_t m_decodes;
};

// ---------------------------------------------------------------------------------------------
// The scene at demo time t (G.4). Times outside [t0, t1) hold the nearest samples. Nothing allocates.
// ---------------------------------------------------------------------------------------------

inline bool Live(uint64_t t0, uint64_t t1, uint64_t t) { return t0 <= t && t < t1; }

// Records are written when a world tick finds a value changed. So a puppet's place, spins and physics bones move from the
// last tick before a record on (at the earliest from the record before it), and every tick shows what it found. No tick
// between two records (a hitch, a slowed clock): the way is even. Where no tick left any record for kQuietUs, only the last
// kTurnUs before the record move. Lights and the post-process have other stamps: after a rest of kRestUs they move in the
// last kTurnUs.
const uint64_t kTurnUs = 50000;
const uint64_t kRestUs = 100000;
const uint64_t kQuietUs = 1000000;
// A crow is recorded at every sixth tick only.
const uint64_t kCrowStepUs = 200000;
const uint64_t kCrowRestUs = 400000;
// One far away comes once a second only. When it went kCrowFar (m) or more it flew all the way; a sitting one that takes off
// comes less far in its last 200 ms.
const uint64_t kCrowFarUs = 1100000;
const float kCrowFar = 1.5f;
// A STALKER or MONSTER that goes further than kWalkStep (m) in at most kWalkUs walks all the way: nobody drew him, and the
// game moved him in steps.
const uint64_t kWalkUs = 1000000;
const float kWalkStep = 0.2f;

// Position linear, orientation slerp; the earlier sample holds into a cut and after the last sample, the first one
// before it. False: no sample.
bool MoveAt(const SSrmXSample* s, uint32_t n, uint64_t t_us, float pos[3], float rot[4]);
bool PuppetAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint64_t t_us, float pos[3], float rot[4]);
// Blends by the blend clock rule of E.6a at engine time e: states[first .. first + count) of iv.blend_state. Before
// the first state there are none. Returns the count written to out (at most kMaxBlends).
uint32_t BlendsAt(const SSrmInterval& iv, uint32_t first, uint32_t count, int64_t e_us, SBlendState* out);
// Physics bones: normalised linear between samples, bone by bone; a bone that is not in the next sample holds.
uint32_t BonesAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint64_t t_us, SSrmBone* out);
// The spins at t: those of the last SPINS at or before t. A SPINS is written when a tick finds the turns changed, so a
// bone that the next SPINS holds with the same side turns towards it from the last tick before it on. Returns the count
// (at most kMaxSpins).
uint32_t SpinsAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint64_t t_us, SSrmSpin* out);
// The last event of a kind at or before t; null: none.
const SSrmPuppetEvent* EventAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint32_t kind, uint64_t t_us);
// The visual at t (t0's or the last VISUAL event's).
uint32_t VisualAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint64_t t_us);

// Position, range, colour and cone linear, orientation slerp, flags and texture step. False: no sample at or before t.
bool LightAt(const SSrmInterval& iv, const SSrmLightTrack& l, uint64_t t_us, SSrmLightSample& out);

struct SSrmEffectState
{
	uint32_t flags;				// EEffectFlag at t
	int64_t play_us;			// the last PLAY at or before t; INT64_MIN: not played
	uint32_t parent;			// index into iv.parent of the last PARENT at or before t; UINT32_MAX: none
};
void EffectAt(const SSrmInterval& iv, const SSrmEffectTrack& f, uint64_t t_us, SSrmEffectState& out);

// A bullet in flight at t: false before its BULLET and from its BULLETEND on.
bool BulletAt(const SSrmBullet& b, uint64_t t_us, float pos[3]);
// The wallmarks of (t - 300 s, t], the newest kWallmarksShown; indices oldest first. Returns the count.
uint32_t WallmarksAt(const SSrmInterval& iv, uint64_t t_us, uint32_t* out, uint32_t cap);

// The voice event at or before t; null: none.
const SSrmVoiceEvent* VoiceAt(const SSrmInterval& iv, const SSrmVoiceTrack& v, uint64_t t_us);
const SSrmSndGlobals* GlobalsAt(const SSrmInterval& iv, uint64_t t_us);
const SSrmHudSet* HudSetAt(const SSrmInterval& iv, uint64_t t_us);
// HUD samples of the model that exists at t. False when it has no such sample.
bool HudMoveAt(const SSrmInterval& iv, uint64_t t_us, float pos[3], float rot[4]);
bool HudBlendsAt(const SSrmInterval& iv, uint64_t t_us, int64_t e_us, SBlendState* out, uint32_t& count);
bool PpAt(const SSrmInterval& iv, uint64_t t_us, float out[16]);		// linear; false: no sample
// Springboards have grain without duality. Grenade shock can have both. These edges must agree
// with the reader's decision to use the captured effect for this epoch.
inline bool ActorPpActive(const float v[16]) { return v[2] || v[3] || v[4]; }
bool ActorPpAt(const SSrmInterval& iv, uint64_t t_us, float out[16]);	// linear inside the effect, step at onset and removal
const SSrmWeather* WeatherAt(const SSrmInterval& iv, uint64_t t_us);
// Bolts whose life covers t. Returns the count of indices written.
uint32_t BoltsAt(const SSrmInterval& iv, uint64_t t_us, uint32_t* out, uint32_t cap);

// The scene state hash: everything above for every object live at t, with blends at engine time e.
uint64_t SceneHash(const SSrmInterval& iv, uint64_t t_us, int64_t e_us);

}	// namespace srmd
