#pragma once

// The evidence streams of the recorder (design D.4, D.5, E.6, E.6a,
// E.9, F.2): the facts that the hooks of the engine push into the ring, and the encoder that turns them into the
// records FRAME, ACTOR, CAM C and PP, INPUT and EVT on the writer thread.
//
// The hooks only copy values into these plain structs (no float arithmetic, no allocation). Everything that needs
// arithmetic or a string treatment is done here, on the writer thread: the quaternion of the camera, near and far
// from the projection, the replacement of values that are not finite (NOTE 1), the masking of secret commands, the
// rate of FRAME records without a level, the state mirror that every key group repeats as EVT STATE.
//
// Pure: standard library types only, nothing throws. Memory comes from malloc once per process.

#include "SrmWriter.h"
#include "SrmPuppetMap.h"
#include "../format/SrmRecordsWorld.h"

namespace srmd {

// ---------------------------------------------------------------------------------------------
// Ring facts of the range RT_EVIDENCE
// ---------------------------------------------------------------------------------------------

// A fact with strings has a uint16_t length per string as its last fixed member; the bytes follow the struct
// without terminators, in the order of the lengths.
enum EEvidenceFact
{
	EF_FRAME_BASE = RT_EVIDENCE + 1,	// SFactFrame: the running values at the start of the take, the base of the first F
	EF_FRAME,				// SFactFrame
	EF_LOADSTEP,			// SFactU32: load stage
	EF_ACTOR,				// SFactActor
	EF_ACTOR_SLOW,			// SFactActorSlow + section
	EF_CAM,					// SFactCam
	EF_PP,					// SFactPp
	EF_DEVICE,				// SFactDevice + count x SFactInputItem
	EF_DELIVERED,			// SFactDelivered
	EF_LEVEL_INPUT,			// SFactLevelInput
	EF_LOOK,				// SFactLook
	EF_STATE,				// SFactState + level, save, load title
	EF_CVARSNAP,			// SFactCvarSnap + count x { uint16_t name length, uint16_t status length, bytes }
	EF_CVAR,				// SFactStrings2: name, status
	EF_CMD,					// SFactCmd + name, args
	EF_KERNEL,				// SFactKernel + a, b
	EF_LOADTITLE,			// SFactStrings1
	EF_QUICKLOAD,			// SFactStrings1
	EF_MENU,				// SFactU32: on
	EF_PAUSE,				// SFactPause + reason
	EF_FOCUS,				// SFactU32: active
	EF_VIDMODE,				// SFactVidMode
	EF_SEQUENCE,			// SFactSequence + name
	EF_TIMER,				// SFactTimerEvent
	EF_TIMER_MIRROR,		// SFactTimer: the timer as it is now, for the next STATE only; writes no record
	EF_SAVE_LOAD,			// SFactStrings1
	EF_TELEPORT,			// SFactFloat3
	EF_TIMEFACTOR,			// SFactFloat
	EF_HIT,					// SFactHit
	EF_DEATH,				// no payload
	EF_ITEM,				// SFactItem + section
	EF_SHOT,				// SFactStrings1: section
	EF_USE,					// SFactStrings1: section
	EF_RANDOM,				// SFactU32: the word of ::Random
	EF_FEATURE,				// SFactFeature + detail
	EF_LEVEL				// SFactStrings1: level name, at the first frame with a ready level of an epoch
};

struct SFactU32 { uint32_t value; };
struct SFactFloat { float value; };
struct SFactFloat3 { float value[3]; };
struct SFactStrings1 { uint16_t len[1]; };
struct SFactStrings2 { uint16_t len[2]; };

// The values of the engine at hook 3 (D.2 row 3). Floats as bit patterns.
struct SFactFrame
{
	uint64_t qpc;
	uint32_t flags;				// EFrameFlag
	uint32_t time_global, ftime_delta, measured, time_delta, frame, steps;
};

// Words 0 to 7 are float bits, word 10 the flags of E.6a ACTOR A (bit 0 present).
struct SFactActor { uint32_t word[kActorWords]; };

struct SFactActorSlow
{
	float health, power, radiation, psy, bleeding, satiety, armour, weight;
	uint32_t slot, ammo_magazine, ammo_total, fire_mode, zoom, items, money, dialog;
	uint16_t len[1];			// active item section, 0: none
};

// The device camera at hook 5. Rows of the projection matrix: proj[4 * row + column]. The turn of a tool's view that this
// render draws, the turn of that view whether drawn or not, and the shift of the first person model in metres in the space
// of the turned camera (SRMDemoNoteViewTurn, E.6a CAM TURN); all 0 without one.
struct SFactCam
{
	uint32_t flags;				// ECamFlag: precache
	float position[3], direction[3], top[3], right[3];
	float fov, aspect;
	float proj[16];
	float turn_drawn, turn_view, turn_hud[3];
};

struct SFactPp { float value[16]; };

// DIDEVICEOBJECTDATA as read, before any injection.
struct SFactInputItem { uint32_t offset, data, time_ms, sequence; };
struct SFactDevice
{
	uint32_t device;			// 0 keyboard, 1 mouse
	int32_t hresult;
	uint32_t count;
	uint32_t masked;			// the level is not the top input receiver: key codes are stored as 255 (F.9)
};

struct SFactDelivered { uint32_t kind, masked; int32_t key, dx, dy; };
struct SFactLevelInput { uint32_t kind; int32_t dik, action, dx, dy; };
struct SFactLook { int32_t dx, dy; float scale_x, scale_y, yaw0, pitch0, yaw1, pitch1; };

// SSrmTimerFacts in plain types.
struct SFactTimer
{
	uint32_t state, start_reason;
	uint64_t rta_ticks, igt_ticks, map_ticks, zero_qpc;
	int32_t split_index;
	uint32_t split_count, stutter_ms;
	char split_name[48];		// with a terminator
};

struct SFactTimerEvent { uint32_t kind; uint32_t pad; SFactTimer tf; };

struct SFactState
{
	uint32_t flags;				// EStateFlag
	uint32_t load_stage;
	float time_factor;
	uint32_t pad;
	uint64_t features;
	SFactTimer tf;
	uint16_t len[3];			// level, save loaded last, load title
};

struct SFactCvarSnap { uint32_t reason, count; };
struct SFactCmd { uint32_t enabled, depth, origin; uint16_t len[2]; };
struct SFactKernel { uint32_t kind; uint16_t len[2]; };
struct SFactPause { uint32_t on, timer, sound; uint16_t len[1]; };
struct SFactVidMode { uint32_t width, height, fullscreen, renderer; float gamma, brightness, contrast; };
struct SFactSequence { uint32_t start; uint16_t len[1]; };
struct SFactHit { float power; uint32_t hit_type, attacker; };	// attacker: address of the object (32-bit process), 0: none
struct SFactItem { uint32_t op; uint16_t len[1]; };
struct SFactFeature { uint32_t bit, flags; uint16_t len[1]; };

// INPUT DEVICE result byte from the HRESULT of GetDeviceData: 0 ok, 1 buffer overflow, 2 device lost, 3 other.
uint8_t DeviceResult(int32_t hresult);

// The orientation of a camera as the engine's Fquaternion::set(M) gives it for the matrix with the rows right, top
// and direction; Fmatrix::rotation(q) turns it back. x, y, z, w; the basis is taken as it is (no orthonormalisation).
void CameraQuat(const float right[3], const float top[3], const float direction[3], float xyzw[4]);
// Near and far of a perspective projection of the D3D kind (_33 = f / (f - n), _43 = -n f / (f - n)).
void ProjectionNearFar(const float proj[16], float& near_out, float& far_out);

// ---------------------------------------------------------------------------------------------
// Small helpers of the hooks: integers only
// ---------------------------------------------------------------------------------------------

// At most one pass per period on the average (a late frame lets the next one through sooner, never two in one
// period after the first). A period of 0 lets everything through.
class CRateGate
{
public:
	CRateGate() : m_next(0) {}
	void Reset() { m_next = 0; }
	bool Pass(uint64_t now, uint64_t period)
	{
		if (now < m_next)
			return false;
		m_next = now - m_next >= period ? now + period : m_next + period;
		return true;
	}
private:
	uint64_t m_next;
};

// FNV-1a over the status text of a console command.
uint32_t StatusHash(const char* s, size_t n);

// The last status hash per console command, keyed by the address of the command object. Fixed size, chosen at Init.
class CStatusTable
{
public:
	CStatusTable() : m_keys(nullptr), m_values(nullptr), m_size(0), m_count(0) {}
	~CStatusTable();
	CStatusTable(const CStatusTable&) = delete;
	CStatusTable& operator=(const CStatusTable&) = delete;
	bool Init(uint32_t size_power_of_two);	// false: no memory
	void Clear();
	// True when the command is new or its hash differs; the table then holds the new hash. A full table answers
	// true every time, which costs a record per scan and loses nothing.
	bool Changed(uint64_t key, uint32_t hash);
private:
	uint64_t* m_keys;			// 0: free
	uint32_t* m_values;
	uint32_t m_size, m_count;
};

// Adds "key=value\n" to a text tag of the HEAD (E.5): the value is cut to 255 bytes and every byte below 32 becomes a
// blank, so CHeadWriter never refuses the tag for a value. False: no room; nothing is added.
bool HeadLine(char* buf, size_t cap, size_t& used, const char* key, const char* value);

// ---------------------------------------------------------------------------------------------
// The encoder
// ---------------------------------------------------------------------------------------------

class CEvidenceEncoder : public ISrmStreamEncoder
{
public:
	CEvidenceEncoder();
	~CEvidenceEncoder();
	CEvidenceEncoder(const CEvidenceEncoder&) = delete;
	CEvidenceEncoder& operator=(const CEvidenceEncoder&) = delete;

	void TakeStart(CGroupOut& out) override;
	void Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out) override;
	void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) override {}
	void Key(uint64_t t_us, CGroupOut& out) override;
	void Epoch(uint32_t epoch, CGroupOut& out) override;
	void Idle(uint64_t t_us, CGroupOut& out) override;
	void TakeEnd(CGroupOut& out) override;

	// Where the puppet of an attacker is asked for (EVT HIT). Before the writer starts; without it he is 0.
	void Puppets(ISrmPuppetMap* map) { m_puppets = map; }

	// For the tests: the state that the next STATE record would carry.
	bool StateValid() const { return m_state_valid; }
	uint32_t StateFlags() const { return m_state.flags; }
	uint64_t StateFeatures() const { return m_state.features; }

	enum { kFrameGapUs = 16667 };		// F records without a ready level: at most 60 per second (D.4)

private:
	struct SMirror
	{
		uint32_t flags, load_stage;
		float time_factor;
		uint64_t features;
		SFactTimer tf;
		char level[kMaxStrBytes + 1], save[kMaxStrBytes + 1], title[kMaxStrBytes + 1];
	};

	template <class T> bool Emit(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type, const T& v);
	void Lost(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type);
	uint32_t DictOrNone(CGroupOut& out, uint8_t kind, const char* s, size_t n);
	void Frame(const SFactFrame& f, uint64_t t_us, CGroupOut& out);
	void PutFrame(const SFrameRec& r, uint64_t t_us, CGroupOut& out);
	void Actor(const SFactActor& f, uint64_t t_us, CGroupOut& out);
	void Slow(uint64_t t_us, CGroupOut& out);
	void Cam(const SFactCam& f, uint64_t t_us, CGroupOut& out);
	bool PutCam(const SCamRec& v, uint64_t t_us, CGroupOut& out);
	void PutTurn(uint64_t t_us, CGroupOut& out);
	void CamDefaults();
	void Pp(uint64_t t_us, CGroupOut& out);
	void Device(const SFactDevice& f, const SFactInputItem* items, uint64_t t_us, CGroupOut& out);
	void State(uint64_t t_us, CGroupOut& out);
	void CvarSnap(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void Timer(STimerFacts& tf, const SFactTimer& f, CGroupOut& out);
	float Finite(float v, float& last);

	ISrmPuppetMap* m_puppets;
	uint8_t* m_buf;				// one encoded body
	SCvarItem* m_items;			// of one CVARSNAP

	// FRAME
	SFrameAnchor m_frame_base;
	bool m_have_base;
	SFrameRec m_pending;		// an F without a ready level that a later F stands for
	uint64_t m_pending_t;
	bool m_have_pending;
	uint64_t m_last_f_t;
	bool m_any_f;
	uint32_t m_load_stage;

	// ACTOR
	SActorRec m_actor_base, m_actor_last;
	bool m_actor_valid;
	SActorSlow m_slow;
	char m_slow_section[kMaxStrBytes + 1];
	float m_slow_last[8];
	bool m_slow_valid, m_slow_due;

	// CAM
	SCamRec m_cam_base;
	SCamRec m_cam_rec;			// the last C, written again (carried) in every key group
	SCamTurn m_cam_turn;		// its TURN, which goes with it; all 0: none
	uint32_t m_cam_last[kCamWords];
	bool m_cam_valid, m_cut;
	SCamPp m_pp, m_pp_last;
	bool m_pp_valid;

	// INPUT
	SInputBase m_input_base;

	// EVT
	SMirror m_state;
	bool m_state_valid;
	float m_hit_last;
	float m_misc_last[16];
	uint32_t m_replaced;		// values replaced since the last NOTE
};

}	// namespace srmd
