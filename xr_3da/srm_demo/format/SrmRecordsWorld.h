#pragma once

// Record registry of the .srdm format, picture and sound part (design
// E.6, E.6a, E.9, E.12): DICT FONT, CAM, WORLD, ENV, FX, UI2D, SND, and the slot table of the 2D list.
//
// The rules for Encode and Decode are those of SrmRecords.h. In addition:
//
// - Rotations are held as packed numbers: QuatPack(q, 20) for Q62, 15 for Q47, 10 for Q32. Bits that the format
//   leaves zero are checked.
// - Fixed-point values are held in the unit of the file, which the field's name or comment gives. The caller rounds.
//   Only the 2D list takes floats and rounds itself.
// - Positions and all elements of a matrix are within 100 km. A matrix is 4 rows of x, y, z (i, j, k, c).
// - Required puppet, light, effect, voice and bullet ids are at least 1, bones are below 64.
// - Left to the caller, because it needs other records or the viewer's model: the number of live objects, the depth
//   of parents, kinds of dictionary ids, motions, bones and parts of the model, and whether a TICK has as many
//   clocks as the state it belongs to.
//
// CAM C and WORLD X take their base explicitly: the record before in the same block (X: of the same puppet, see
// PeekId), all zero at the block's start. When one of them is refused, the base is lost: skip the rest of the block.
//
// Pure: standard library types only, nothing throws. Only C2DListState allocates.

#include "SrmBlend.h"
#include "SrmRecords.h"

namespace srmd {

enum
{
	kMaxBones = 64,				// per puppet
	kMaxBlends = 64,			// per puppet, with slots below 64
	kMaxPartBlends = 16,		// cycles of one part, and fx
	kMaxFxPower = 1000,			// amount and power of an fx: PlayFX multiplies the power of the motion (at most 100) by a
								// factor of the caller, a hit reaction has 1 to 4. A cycle never passes 1.
	kMaxParts = 4,
	kMaxSpins = 8,
	kMaxGlyphs = 256,
	kMax2DCommands = 1024,
	kMax2DVertices = 65536,		// of one list
	kMax2DRuns = 256,
	kMax2DGroups = 32,
	kMax2DTriangleVertices = 3072,	// of one command
	kMax2DLineVertices = 2048,
	kMax2DCoordinate = 32767	// pixels
};

// Record numbers inside their block type. DICT FONT follows DICT_ENTRY.
enum EDictRecordWorld : uint8_t { DICT_FONT = 2 };
enum ECamRecord : uint8_t { CAM_C = 1, CAM_PP = 2, CAM_HUDSET = 3, CAM_HUDX = 4, CAM_HUDB = 5, CAM_HUDT = 6, CAM_TURN = 7 };
enum EWorldRecord : uint8_t
{
	WORLD_SPAWN = 1, WORLD_DESPAWN = 2, WORLD_X = 3, WORLD_POSE = 4, WORLD_BLENDS = 5, WORLD_SPINS = 6, WORLD_BONES = 7,
	WORLD_MASK = 8, WORLD_VISUAL = 9, WORLD_TICK = 10, WORLD_ATTACH = 11
};
enum EEnvRecord : uint8_t { ENV_LIGHT = 1, ENV_LIGHTGONE = 2, ENV_WEATHER = 3, ENV_BOLT = 4 };
enum EFxRecord : uint8_t
{
	FX_CREATE = 1, FX_PLAY = 2, FX_STOP = 3, FX_PARENT = 4, FX_DESTROY = 5, FX_WALLMARK = 6, FX_BULLET = 7,
	FX_BULLETEND = 8, FX_LIVE = 9
};
enum EUi2dRecord : uint8_t { UI2D_LIST = 1, UI2D_SET = 2, UI2D_VIDEO = 3 };
enum ESndRecord : uint8_t
{
	SND_START = 1, SND_UPDATE = 2, SND_REWIND = 3, SND_STOPPING = 4, SND_STOP = 5, SND_GLOBALS = 6
};

// The usual pair of functions for one struct.
#define SRMD_RECORD(T) \
	size_t Encode(const T& v, uint8_t* out, size_t cap); \
	bool Decode(const uint8_t* in, size_t n, T& out);

// The id at the front of a body (every WORLD record, and the ENV, FX and SND records that begin with an id). A reader
// needs it to find the base of an X before it can decode it. 0: the body does not begin with an id.
uint32_t PeekId(const uint8_t* in, size_t n);

// ---------------------------------------------------------------------------------------------
// DICT FONT
// ---------------------------------------------------------------------------------------------

struct SFontGlyph { uint16_t u0, v0, w; };		// texels; w is also the advance

struct SDictFont				// for Encode
{
	uint32_t font, texture;		// dict font, dict texture
	uint16_t texture_width, texture_height;
	float line_height;			// texels
	float interval_x, interval_y;
	uint16_t count;				// at most kMaxGlyphs; item i is character code i
	const SFontGlyph* items;
};
struct SDictFontView			// from Decode
{
	uint32_t font, texture;
	uint16_t texture_width, texture_height;
	float line_height;
	float interval_x, interval_y;
	uint16_t count;
	const uint8_t* items;
};

size_t Encode(const SDictFont& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SDictFontView& out);
bool Item(const SDictFontView& v, uint32_t i, SFontGlyph& out);

// ---------------------------------------------------------------------------------------------
// Blend lists: WORLD BLENDS and TICK, CAM HUDB and HUDT
// ---------------------------------------------------------------------------------------------

enum EBlendListFlag : uint8_t
{
	BLL_RECORDER_CLOCK = 1,		// the recorder advanced the blends itself
	BLL_CLOCKS = 2				// TICK only: clocks follow
};

struct SBlendList				// for Encode
{
	int32_t age_ms;				// dwTimeGlobal at the sample minus Update_LastTime
	uint8_t flags;				// EBlendListFlag
	uint8_t count;				// at most kMaxBlends, no slot twice
	const SBlendState* items;
};
struct SBlendListView			// from Decode
{
	int32_t age_ms;
	uint8_t flags;
	uint8_t count;
	const uint8_t* items;
};
bool Item(const SBlendListView& v, uint32_t i, SBlendState& out);

struct SBlendClock { float time_current, amount; };
struct SBlendTick				// for Encode
{
	int32_t age_ms;
	uint8_t flags;				// EBlendListFlag
	uint8_t count;				// 0 without BLL_CLOCKS
	const SBlendClock* items;	// in the order of the blends of the state
};
struct SBlendTickView			// from Decode
{
	int32_t age_ms;
	uint8_t flags;
	uint8_t count;
	const uint8_t* items;
};
bool Item(const SBlendTickView& v, uint32_t i, SBlendClock& out);

// ---------------------------------------------------------------------------------------------
// CAM (11)
// ---------------------------------------------------------------------------------------------

enum ECamWord { CW_POSITION = 0, CW_FOV = 3, CW_ASPECT = 4, CW_NEAR = 5, CW_FAR = 6, kCamWords = 7 };
// CAF_CARRIED: the last C written again by a key group (a key group may hold no rendered frame). It is the state after
// a seek, not a sample: a reader that has decoded a C that is not carried ignores it.
enum ECamFlag : uint8_t { CAF_PRECACHE = 1, CAF_CUT = 2, CAF_CARRIED = 4 };

// The limits of the camera scalars (E.12): what the player hands to its projection. Far is also above near.
const float kCamFovMin = 1.f, kCamFovMax = 170.f, kCamAspectMin = 0.1f, kCamAspectMax = 10.f, kCamNearMin = 0.001f,
	kCamNearMax = 10.f, kCamFarMax = 100000.f;

struct SCamRec
{
	uint8_t flags;				// ECamFlag
	uint32_t word[kCamWords];	// ECamWord, float bits (FloatBits); fov, aspect, near and far within the kCam limits
	uint64_t rotation;			// Q62, always written in full
};

struct SCamPp { float value[16]; };		// pp_affected

enum EHudFlag : uint8_t { HUF_EXISTS = 1, HUF_DRAWN = 2 };
struct SCamHudSet
{
	uint8_t flags;				// EHudFlag
	uint32_t section;			// dict section, 0: none
	uint32_t visual;			// dict visual, 0: none
	uint64_t bone_mask;			// visible bones
	float hud_fov;				// 0.05 to 2
};
enum EHudXFlag : uint8_t { HXF_CARRIED = 1 };		// as CAF_CARRIED
struct SCamHudX { int16_t position[3]; uint64_t rotation; uint8_t flags; };	// 0.1 mm, camera space; Q62; EHudXFlag

// TURN: a turn of the first person view about the world's up axis that a tool draws over the game's camera and that only
// the render sees (the smooth camera of the TAS strafebot). It follows the C of its frame at the same time and belongs to
// it; a C without one has no turn. Angles in radians as Fmatrix::rotateY takes them, within kCamTurnMax: drawn is the
// turn that the C holds already, view the turn of the tool's view at this frame whether it was drawn or not. hud: what
// the first person model moves by, in 0.1 mm in the space of the turned camera, when the view is drawn (its sway follows
// the drawn view, not the game's camera).
const float kCamTurnMax = 3.1416f;
struct SCamTurn { float drawn, view; int16_t hud[3]; };

typedef SBlendList SCamHudBlends;			// HUDB
typedef SBlendListView SCamHudBlendsView;
typedef SBlendTick SCamHudTick;				// HUDT
typedef SBlendTickView SCamHudTickView;

size_t Encode(const SCamRec& v, const SCamRec& base, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, const SCamRec& base, SCamRec& out);
SRMD_RECORD(SCamPp)
SRMD_RECORD(SCamHudSet)
SRMD_RECORD(SCamHudX)
SRMD_RECORD(SCamTurn)
size_t Encode(const SBlendList& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SBlendListView& out);
size_t Encode(const SBlendTick& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SBlendTickView& out);

// ---------------------------------------------------------------------------------------------
// WORLD (12)
// ---------------------------------------------------------------------------------------------

enum EPuppetClass : uint8_t
{
	PC_OTHER = 0, PC_ACTOR = 1, PC_STALKER = 2, PC_MONSTER = 3, PC_ITEM = 4, PC_WEAPON = 5, PC_PHYSICS = 6,
	PC_VEHICLE = 7, PC_CROW = 8
};
enum EPuppetFlag : uint8_t { PUF_CASTS_SHADOW = 1, PUF_RECEIVES_SHADOW = 2, PUF_ACTOR = 4 };
enum EAttachMode : uint8_t { ATT_NONE = 0, ATT_BONE = 1, ATT_HANDS = 2 };

struct SAttachment
{
	uint32_t parent;			// puppet, below the own id; 0: none
	uint8_t mode;				// EAttachMode
	uint8_t bones[3];			// ATT_BONE: the first one; ATT_HANDS: right hand, left hand, second finger of the right hand
	float offset[12];			// in the file only when mode is not ATT_NONE
};

struct SWorldSpawn
{
	uint32_t puppet;
	uint8_t cls;				// EPuppetClass
	uint32_t visual, section;	// dict
	uint8_t flags;				// EPuppetFlag
	SAttachment attachment;
};
struct SWorldDespawn { uint32_t puppet; };

enum EMoveFlag : uint8_t { MVF_CUT = 1 };		// no interpolation from the sample before
struct SWorldX
{
	uint32_t puppet;
	uint8_t flags;				// EMoveFlag
	int32_t position[3];		// mm, absolute here, differences in the file
	uint64_t rotation;			// Q47
};

enum EPoseFlag : uint8_t { POF_ANIMATED = 1, POF_PHYSICS = 2 };
struct SWorldPose { uint32_t puppet; uint8_t flags; uint8_t root_bone; };	// EPoseFlag

struct SWorldBlends { uint32_t puppet; SBlendList blends; };	// for Encode
struct SWorldBlendsView { uint32_t puppet; SBlendListView blends; };	// from Decode, Item(v.blends, i, ...)

struct SSpin { uint8_t bone; uint8_t side; uint64_t turn; };	// 0: applied from the left, 1: from the right; Q47
struct SWorldSpins { uint32_t puppet; uint8_t count; const SSpin* items; };	// the whole list; 0 ends all spins
struct SWorldSpinsView { uint32_t puppet; uint8_t count; const uint8_t* items; };

struct SBonePose { uint8_t bone; uint32_t rotation; int16_t position[3]; };	// Q32; 0.5 mm, model space
struct SWorldBones { uint32_t puppet; uint8_t count; const SBonePose* items; };
struct SWorldBonesView { uint32_t puppet; uint8_t count; const uint8_t* items; };

struct SWorldMask { uint32_t puppet; uint64_t bones; };		// visible bones
struct SWorldVisual { uint32_t puppet; uint32_t visual; };
struct SWorldTick { uint32_t puppet; SBlendTick tick; };	// for Encode
struct SWorldTickView { uint32_t puppet; SBlendTickView tick; };	// from Decode, Item(v.tick, i, ...)
struct SWorldAttach { uint32_t puppet; SAttachment attachment; };

SRMD_RECORD(SWorldSpawn)
SRMD_RECORD(SWorldDespawn)
size_t Encode(const SWorldX& v, const SWorldX& base, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, const SWorldX& base, SWorldX& out);
SRMD_RECORD(SWorldPose)
size_t Encode(const SWorldBlends& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SWorldBlendsView& out);
size_t Encode(const SWorldSpins& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SWorldSpinsView& out);
bool Item(const SWorldSpinsView& v, uint32_t i, SSpin& out);
size_t Encode(const SWorldBones& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SWorldBonesView& out);
bool Item(const SWorldBonesView& v, uint32_t i, SBonePose& out);
SRMD_RECORD(SWorldMask)
SRMD_RECORD(SWorldVisual)
size_t Encode(const SWorldTick& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SWorldTickView& out);
SRMD_RECORD(SWorldAttach)

// ---------------------------------------------------------------------------------------------
// ENV (14)
// ---------------------------------------------------------------------------------------------

enum ELightFlag : uint8_t
{
	LIF_TYPE = 3,				// mask: 0 point, 1 spot, 2 directional
	LIF_ON = 4,
	LIF_SHADOW = 8,
	LIF_CUT = 16
};
struct SEnvLight
{
	uint32_t light;
	uint8_t flags;				// ELightFlag
	float position[3];
	uint64_t rotation;			// Q47, from direction and right (the torch turns with the view: Q32 was too coarse)
	uint16_t range_cm;
	uint16_t cone;				// rad x 10000
	float colour[3];
	uint32_t texture;			// dict texture, 0: none
};
struct SEnvLightGone { uint32_t light; };
struct SEnvWeather
{
	uint32_t cycle;				// dict name
	uint32_t effect;			// dict name, 0: none
	float effect_time, game_time, time_factor, wind, rain;	// game_time 0 to 86 400 s, time_factor 0 to 100 000
};
struct SEnvBolt { uint8_t model; float matrix[12]; float life; };

SRMD_RECORD(SEnvLight)
SRMD_RECORD(SEnvLightGone)
SRMD_RECORD(SEnvWeather)
SRMD_RECORD(SEnvBolt)

// ---------------------------------------------------------------------------------------------
// FX (13)
// ---------------------------------------------------------------------------------------------

// CREATE has the first one only. EFF_PARENT_XFORM: LIVE only, EPF_XFORM for its matrix.
enum EEffectFlag : uint8_t { EFF_AUTO_REMOVE = 1, EFF_PLAYING = 2, EFF_STOPPING = 4, EFF_PARENT_XFORM = 8 };
// EPF_XFORM: the matrix came from SetXFORM: the effect is simulated in its space and the player calls SetXFORM, without
// the velocity; else UpdateParent. Other bits are refused.
enum EEffectParentFlag : uint8_t { EPF_XFORM = 1 };

struct SFxCreate { uint32_t fx; uint32_t effect; uint8_t flags; };	// dict particle effect
struct SFxPlay { uint32_t fx; };
struct SFxStop { uint32_t fx; bool deferred; };
struct SFxParent { uint32_t fx; uint8_t flags; float matrix[12]; float velocity[3]; };		// flags: EEffectParentFlag
struct SFxDestroy { uint32_t fx; };
struct SFxWallmark { uint32_t texture; float point[3]; float size; uint32_t triangle; };	// size 0 to 16 m
struct SFxBullet { uint32_t bullet; float position[3], direction[3]; float speed; uint8_t flags; uint8_t colour; };	// flags bit 0 tracer
struct SFxBulletEnd { uint32_t bullet; float position[3]; };
struct SFxLive
{
	uint32_t fx;
	uint32_t effect;			// dict particle effect
	uint8_t flags;				// EEffectFlag
	uint64_t since_play_us;
	float matrix[12];
	float velocity[3];
};

SRMD_RECORD(SFxCreate)
SRMD_RECORD(SFxPlay)
SRMD_RECORD(SFxStop)
SRMD_RECORD(SFxParent)
SRMD_RECORD(SFxDestroy)
SRMD_RECORD(SFxWallmark)
SRMD_RECORD(SFxBullet)
SRMD_RECORD(SFxBulletEnd)
SRMD_RECORD(SFxLive)

// ---------------------------------------------------------------------------------------------
// SND (16)
// ---------------------------------------------------------------------------------------------

enum EVoiceFlag : uint8_t
{
	VOF_LOOP = 1, VOF_2D = 2, VOF_MUSIC = 4, VOF_DELAYED = 8, VOF_ACTOR = 16,
	VOF_CARRIED = 128			// listed by a key group, not a new start
};
struct SSndStart
{
	uint32_t voice;
	uint32_t sound;				// dict sound
	uint8_t flags;				// EVoiceFlag
	uint32_t offset_ms;
	float position[3];
	// volume 0 to 16, frequency 0.01 to 100, distances 0.01 to 10 000 m: the mixer multiplies and divides by them
	float volume, frequency, min_distance, max_distance;
	uint8_t occlusion;			// x 1/255
	uint32_t puppet;			// 0: none
};

enum EVoiceField : uint8_t { VUF_POSITION = 1, VUF_VOLUME = 2, VUF_FREQUENCY = 4, VUF_OCCLUSION = 8 };
struct SSndUpdate
{
	uint32_t voice;
	uint8_t mask;				// EVoiceField; the other fields are not written and read as 0
	float position[3];
	float volume, frequency;
	uint8_t occlusion;
};
struct SSndRewind { uint32_t voice; uint32_t offset_ms; };
struct SSndStopping { uint32_t voice; };
struct SSndStop { uint32_t voice; bool cut; };
struct SSndGlobals { float effects, factor, music, master; bool paused; };	// volumes 0 to 16

SRMD_RECORD(SSndStart)
SRMD_RECORD(SSndUpdate)
SRMD_RECORD(SSndRewind)
SRMD_RECORD(SSndStopping)
SRMD_RECORD(SSndStop)
SRMD_RECORD(SSndGlobals)

// ---------------------------------------------------------------------------------------------
// UI2D (15): the 2D list in memory
// ---------------------------------------------------------------------------------------------

enum E2DPrim : uint8_t { PRIM_QUAD = 1, PRIM_ROTATED = 2, PRIM_TEXT = 3, PRIM_TRIANGLES = 4, PRIM_LINES = 5 };
enum E2DFlag : uint8_t
{
	F2D_SCISSOR = 1,			// Encode takes it from has_scissor
	F2D_VERTEX_COLOURS = 2,		// triangles and lines only
	F2D_MASKED = 4				// text of an edit control
};
enum E2DBlender : uint8_t
{
	B2D_DEFAULT = 0, B2D_CURSOR = 1, B2D_MOVIE = 2, B2D_FONT = 3, B2D_WIRE = 4, B2D_FOG_OF_WAR = 5, B2D_OTHER = 255
};

struct S2DVertex { float x, y, u, v; uint32_t colour; };		// pixels of the recorded back buffer

// Vertices by prim: quad 2 (left top, right bottom), rotated quad 4, text 1 (the pen position), triangles 3 each,
// lines 2 each. A vertex colour counts only for triangles and lines with F2D_VERTEX_COLOURS; a decoded command has the
// colour of the command in all its vertices otherwise. font, align and text belong to a text only.
struct S2DCmd
{
	uint8_t prim;				// E2DPrim
	uint8_t group;				// E.6, below kMax2DGroups
	uint8_t blender;			// E2DBlender
	uint8_t align;
	uint8_t flags;				// E2DFlag
	uint8_t has_scissor;
	uint32_t texture;			// dict texture, 0: none
	uint32_t font;				// dict font
	uint32_t colour;			// ARGB
	uint32_t first_vertex, vertex_count;
	int32_t scissor[4];			// left, top, right, bottom in pixels
	float text_height, text_scale;
	char text[128];				// with terminator
};

// Commands in draw order.
struct S2DList
{
	uint16_t width, height;		// of the back buffer at recording
	uint8_t kind;				// 0 frame, 1 LoadDraw, 2 load screen pump
	uint32_t count;
	const S2DCmd* cmd;
	const S2DVertex* vtx;
	uint32_t vertex_total;
};

// ---------------------------------------------------------------------------------------------
// UI2D records
// ---------------------------------------------------------------------------------------------

struct SUi2dRun { uint8_t group; uint32_t count; };
enum EUi2dListFlag : uint8_t { ULF_RUNS = 1 };		// the run table follows

struct SUi2dList				// for Encode
{
	uint16_t width, height;
	uint8_t kind;
	uint8_t flags;				// EUi2dListFlag
	uint32_t run_count;			// at most kMax2DRuns, 0 without ULF_RUNS; the counts sum up to at most kMax2DCommands
	const SUi2dRun* runs;
	uint32_t set_count;			// SET records that belong to this list; at most the sum of the counts
};
struct SUi2dListView			// from Decode
{
	uint16_t width, height;
	uint8_t kind;
	uint8_t flags;
	uint32_t run_count;
	const uint8_t* runs;
	uint32_t run_bytes;
	uint32_t set_count;
	mutable uint32_t at, at_byte;	// see SInputDeviceView
};

// Coordinates are rounded to 1/16 pixel and 1/4096 of a texture and limited to their range; one that is not finite is
// refused.
struct SUi2dSet					// for Encode
{
	uint32_t slot;				// inside the group
	S2DCmd cmd;					// first_vertex is not used
	const S2DVertex* vertices;	// cmd.vertex_count
};
struct SUi2dSetView				// from Decode; Item gives the vertices
{
	uint32_t slot;
	S2DCmd cmd;					// first_vertex is 0
	const uint8_t* items;
	uint32_t item_bytes;
	uint32_t body_bytes;		// without the bytes behind the last known field
	mutable uint32_t at, at_byte;
};
struct SUi2dVideo { uint32_t texture; uint32_t time_ms; };

size_t Encode(const SUi2dList& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SUi2dListView& out);
bool Item(const SUi2dListView& v, uint32_t i, SUi2dRun& out);
size_t Encode(const SUi2dSet& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SUi2dSetView& out);
bool Item(const SUi2dSetView& v, uint32_t i, S2DVertex& out);
SRMD_RECORD(SUi2dVideo)

#undef SRMD_RECORD

// ---------------------------------------------------------------------------------------------
// The slot table of the UI2D stream
// ---------------------------------------------------------------------------------------------

// Holds the last complete list as the bodies of its SET records, by group and slot. One object either encodes or
// reads. Encoder and reader have the same list after every list, down to the bit, because the encoder holds what it
// wrote and not what it was given.
class C2DListState
{
public:
	C2DListState();
	~C2DListState();

	// Forgets the list. A reader calls it too when a UI2D block was lost: the records that follow mean nothing until
	// the next complete list.
	void Reset();

	// Encoder: writes LIST and the SET records of the slots that differ from the held list (all slots when 'full' or after
	// Reset) to 'out', then holds 'next'. Texture and font fields of 'next' are dictionary ids already. The records
	// have the framing of E.6 with time differences of 0: CRecordReader::Begin(out, written, t) gives them back.
	// False: they do not fit, 'next' is over a limit or has a value that Encode refuses, or there is no memory. Nothing
	// is written then and the held list stays. When a record is lost on its way to the file, call Reset.
	bool Diff(const S2DList& next, bool full, uint8_t* out, size_t cap, size_t& written, uint32_t& records);

	// Reader: applies one UI2D record; true when a list became complete. Other record types are passed over. After a
	// list that was dropped, only a list that sets all its slots is taken.
	bool Apply(uint8_t rec_type, const uint8_t* body, size_t n);

	// The last complete list; valid until the next call of another function.
	const S2DList& List() const { return m_held->list; }

	// Records and lists that Apply ignored since Reset.
	uint32_t Refused() const { return m_refused; }

private:
	struct SSlot { uint32_t at, size; };		// a body in 'bytes'; size 0: not set
	struct STable
	{
		uint32_t run_count;
		SUi2dRun runs[kMax2DRuns];
		uint32_t start[kMax2DGroups + 1];		// first slot of every group; the last one is the number of commands
		SSlot slot[kMax2DCommands];
		uint8_t* bytes;
		uint32_t bytes_size, bytes_cap;
		S2DCmd* cmd;
		uint32_t cmd_cap;
		S2DVertex* vtx;
		uint32_t vtx_cap;
		S2DList list;
	};

	C2DListState(const C2DListState&);			// not copied
	C2DListState& operator=(const C2DListState&);

	static void Clear(STable& t);
	static void Starts(STable& t);
	static uint32_t Total(const STable& t) { return t.start[kMax2DGroups]; }
	bool Complete(bool use_held);
	bool ApplyList(const uint8_t* body, size_t n);
	bool ApplySet(const uint8_t* body, size_t n);
	bool Drop();

	STable m_table[2];
	STable* m_held;
	STable* m_next;
	bool m_lost;				// the held list is not the one before the next LIST
	bool m_pending;				// between a LIST and the last of its SET records
	bool m_use_held;			// slots without a SET keep their command
	uint32_t m_to_come;			// SET records
	uint32_t m_vertices;		// of the SET records so far
	uint32_t m_refused;
};

}	// namespace srmd
