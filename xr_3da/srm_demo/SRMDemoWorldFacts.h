#pragma once

// The ring facts of the world capture (design C.7.8, D.4, D.5): what
// the game capture of xrGame.dll writes through ISrmSampleOut at the sample point (hook 4), and what the WORLD, ENV and
// HUD encoder of the exe (rec/SrmEncWorld) reads on the writer thread.
//
// The capture only copies members: floats as they are, names as bytes. Every conversion (quaternions, millimetres,
// limits, dictionary ids, puppet ids) happens on the writer thread.
//
// Pure: standard library types only, so that the encoder, its standalone test and xrGame.dll share one layout.

#include <stddef.h>
#include <stdint.h>

#include "rec/SrmRing.h"

namespace srmd {

enum EWorldFact : uint16_t
{
	WF_TICK = RT_WORLD + 1,		// one world tick: the object walk
	WF_LIGHTS = RT_WORLD + 2,	// the light poll of a world tick
	WF_WEATHER = RT_WORLD + 3,	// at most 10 per second
	WF_HUD = RT_WORLD + 4		// the HUD model, at most 144 per second
};

enum
{
	kWfAlign = 8,				// every item of a fact starts at a multiple of 8 behind the fact's start
	kWfNameMax = 128,			// bytes of a visual or section name in a fact (longer: length 0, which the dictionary
								// refuses and counts; a cut name would be taken as another name)
	kWfTextureMax = 64,			// bytes of a light texture or a weather name
	kWfMaxBlends = 64,			// of one object (the engine's pool)
	kWfMaxSpins = 8,
	kWfMaxBones = 64,
	kWfMaxLights = 256			// of one poll (E.12; measured: 120 in the Bar)
};

// ---------------------------------------------------------------------------------------------
// WF_TICK: SWfTickHead, then 'count' items
// ---------------------------------------------------------------------------------------------

enum EWfTickFlag : uint32_t
{
	WTF_FIRST = 1,				// the first tick of an epoch or of a take: every object comes with its SPAWN item
	WTF_PARTIAL = 2				// the buffer was full: objects that are not listed may still live
};

struct SWfTickHead
{
	uint32_t time_global;		// Device.dwTimeGlobal at the sample
	uint32_t flags;				// EWfTickFlag
	uint32_t count;				// items
	uint32_t bytes;				// of the items behind this head
};

// Every object that has a puppet is listed in every tick that is not partial, at least by WFI_LIVE; an object that is
// not listed is gone. The items of one object follow each other: SPAWN (if any) first, then the rest. A parent comes
// before its children.
enum EWfItemKind : uint16_t
{
	WFI_LIVE = 1,				// the object still exists, nothing to say
	WFI_SPAWN = 2,				// SWfSpawn: what the object is; new, changed, or repeated by the capture's refresh
	WFI_MOVE = 3,				// SWfMove: the world matrix
	WFI_SKEL = 4,				// SWfSkel: bone mask, root bone, pose flags
	WFI_BLENDS = 5,				// SWfBlends + count x SWfBlend
	WFI_SPINS = 6,				// SWfSpins + count x SWfSpin: the whole list
	WFI_BONES = 7				// SWfBones + count x SWfBone
};

struct SWfItem
{
	uint16_t kind;				// EWfItemKind
	uint16_t bytes;				// of the whole item, a multiple of kWfAlign
	uint32_t key;				// the capture's key of the object: never 0, never used twice in a process
};

enum EWfAttach : uint8_t { WFA_NONE = 0, WFA_BONE = 1, WFA_HANDS = 2 };		// the values of EAttachMode

struct SWfSpawn
{
	SWfItem h;
	uint8_t cls;				// EPuppetClass
	uint8_t flags;				// EPuppetFlag
	uint8_t attach;				// EWfAttach
	uint8_t visual_len;			// bytes of the visual name behind the item, at most kWfNameMax
	uint8_t bones[3];			// WFA_BONE: the bone; WFA_HANDS: right hand, left hand, second finger of the right hand
	uint8_t section_len;		// bytes of the section name behind the visual name
	uint32_t parent_key;		// 0: none
	uint32_t object;			// address of the object (ISrmPuppetMap: facts of other threads name it so); only compared.
								// The game is a 32-bit process: nothing is cut off
	float offset[12];			// rows i, j, k, c of the attachment's offset matrix (attach not WFA_NONE)
};								// then the visual name, the section name, padding

struct SWfMove
{
	SWfItem h;
	float m[12];				// rows i, j, k, c of the object's world matrix
};

enum EWfSkelFlag : uint8_t { WSF_ANIMATED = 1, WSF_PHYSICS = 2 };		// the values of EPoseFlag

struct SWfSkel
{
	SWfItem h;
	uint64_t mask;				// LL_GetBonesVisible
	uint16_t root;				// LL_GetBoneRoot
	uint8_t flags;				// EWfSkelFlag
	uint8_t pad[5];
};

// One live CBlend of blend_cycles[] or blend_fx, as the engine holds it.
struct SWfBlend
{
	uint8_t slot;				// its place in blend_pool
	uint8_t kind;				// EBlendKind: 0 cycle, 1 fx
	uint8_t state;				// CBlend::ECurvature
	uint8_t flags;				// EBlendFlag: playing, stop at end
	uint16_t motion;			// MotionID::val
	uint16_t bone_or_part;
	float amount, power, accrue, falloff, time_current, time_total, speed;
};								// 36 bytes

struct SWfBlends
{
	SWfItem h;
	uint32_t update_time;		// Update_LastTime of the model
	uint32_t count;				// at most kWfMaxBlends
};

struct SWfSpin
{
	uint8_t bone;
	uint8_t side;				// 0: the turn is applied from the left (mulA_43), 1: from the right (mulB_43)
	uint8_t pad[2];
	float m[9];					// rows i, j, k of the turn
};								// 40 bytes

struct SWfSpins
{
	SWfItem h;
	uint32_t count;				// at most kWfMaxSpins; 0 ends all spins
	uint32_t pad;
};

struct SWfBone
{
	uint8_t bone;
	uint8_t pad[3];
	float m[12];				// rows i, j, k, c in model space: inverse(shell) x element
};								// 52 bytes

struct SWfBones
{
	SWfItem h;
	uint32_t count;				// at most kWfMaxBones
	uint32_t pad;
};

// ---------------------------------------------------------------------------------------------
// WF_LIGHTS: SWfLightsHead, then 'count' x SWfLight. The complete list of the poll: a light that is not listed is gone.
// ---------------------------------------------------------------------------------------------

struct SWfLightsHead { uint32_t count; uint32_t over; };		// over: lights found above kWfMaxLights (NOTE 3)

enum EWfLightFlag : uint8_t { WLF_ON = 1, WLF_SHADOW = 2 };

struct SWfLight
{
	uint32_t key;				// the capture's key of the light, never 0
	uint8_t type;				// the file's type: 0 point, 1 spot, 2 directional
	uint8_t flags;				// EWfLightFlag
	uint8_t texture_len;		// at most kWfTextureMax; 0: none
	uint8_t pad;
	float position[3], direction[3], right[3];
	float range, cone;			// metres, radians
	float colour[3];
	char texture[kWfTextureMax];
};

// ---------------------------------------------------------------------------------------------
// WF_WEATHER
// ---------------------------------------------------------------------------------------------

struct SWfWeather
{
	float effect_time, game_time, time_factor, wind, rain;
	uint8_t cycle_len, effect_len;	// at most kWfTextureMax; effect 0: no weather effect plays
	uint8_t pad[2];
	char cycle[kWfTextureMax];
	char effect[kWfTextureMax];
};

// ---------------------------------------------------------------------------------------------
// WF_HUD: SWfHud, then 'count' x SWfBlend
// ---------------------------------------------------------------------------------------------

enum EWfHudFlag : uint32_t
{
	WHF_EXISTS = 1,				// the actor holds an item with a HUD model in HUD mode
	WHF_DRAWN = 2,				// it is drawn
	WHF_TICK = 4				// a world tick passed since the HUD sample before: the blends are valid
};

struct SWfHud
{
	uint32_t flags;				// EWfHudFlag
	uint32_t time_global;		// Device.dwTimeGlobal at the sample
	uint64_t mask;				// visible bones of the HUD model
	float hud_fov;				// psHUD_FOV
	float rel[12];				// rows i, j, k, c of the HUD matrix in the space of the device camera of the sample
	uint32_t update_time;		// Update_LastTime of the HUD model
	uint32_t count;				// blends behind the item (WHF_TICK only), at most kWfMaxBlends
	uint8_t section_len, visual_len;
	uint8_t pad[6];
	char section[kWfNameMax];
	char visual[kWfNameMax];
};

inline uint32_t WfPadded(uint32_t n) { return (n + kWfAlign - 1) & ~(uint32_t)(kWfAlign - 1); }

}	// namespace srmd
