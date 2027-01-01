#pragma once

// The game side of the srm demo recorder (design C.7.8, D.5): xrGame
// registers a capture object, the recorder calls it at the sample point (hook 4) and at hook 3. Engine header: include
// it after the engine's stdafx.h.

struct SSrmActorSample {
	u32 present;                               // 0: no actor
	Fvector position, velocity; float cam_yaw, cam_pitch;   // angles of the active camera object
	u32 state_real, state_wishful, flags;      // flags: bit 1 alive, 2 in a holder, 3 first-person camera
	float health, power, radiation, psy, bleeding, satiety, armour;   // slow part, filled when asked for
	u32 slot, ammo_magazine, ammo_total, fire_mode, zoom, item_count, money; float weight;
	char active_section[64]; u32 dialog_kind;
};
struct ISrmSampleOut {                         // implemented by the recorder; the game capture calls it and never allocates
	virtual void* Reserve(u16 ring_type, u32 bytes) = 0;      // NULL: no room
	virtual void  Commit (u32 bytes_used) = 0;
protected: ~ISrmSampleOut() {}
};
struct ISrmGameCapture {
	virtual void SampleWorld(ISrmSampleOut& out, u32 flags) = 0;   // bit 0: first tick of an epoch. Fact layout: P18
	virtual void SampleActor(SSrmActorSample& out, BOOL slow) = 0;
	virtual void SampleHud  (ISrmSampleOut& out) = 0;
	virtual u32  PhysSteps  () = 0;                                // CPHWorld::m_steps_num; 0 without a world
	virtual u32  TableBytes () = 0;                                // memory of the capture's own tables (gate L.3)
protected: ~ISrmGameCapture() {}
};
// Main thread. NULL takes it away (before xrGame unloads).
ENGINE_API void SRMDemoSetGameCapture(ISrmGameCapture* capture_or_null);
// srm_demos_record_world as the newest take found it when it began (HEAD tag 12); FALSE before the first one.
ENGINE_API extern BOOL g_srm_rec_world;
ENGINE_API u64  SRMDemoStamp();                                    // RingStamp for game-side producers
// Any thread. FALSE: no take records, the start of the take is not in the ring yet, or no room (counted).
ENGINE_API BOOL SRMDemoPush (u16 ring_type, u64 qpc, const void* a, u32 na, const void* b = 0, u32 nb = 0);

// Values the running game computes with (speeds of the actor, costs of his moves, the physics step), read by the recorder
// on the main thread in every frame of a take. Reads of memory only. 'name' is a static string, and the list keeps its
// order and its length as long as the process lives; a value that does not exist now (no actor) is 0. A name "a.b" belongs to
// the value "a" in front of it, which is 1 while the values below it exist and 0 else. At most 256 values, names of at most 63
// characters.
struct SSrmParam { LPCSTR name; float value; };
struct ISrmParamSource {
	virtual u32  Values (SSrmParam* out, u32 cap) = 0;             // the number of values
	virtual void Texts  (char outfit[64], char belt[256]) = 0;     // sections; the belt in its order, with blanks between
	virtual BOOL MasterGold() = 0;                                 // whether xrGame was built with MASTER_GOLD (its StdAfx.h)
protected: ~ISrmParamSource() {}
};
// Main thread. NULL takes it away (before xrGame unloads).
ENGINE_API void SRMDemoSetParamSource(ISrmParamSource* source_or_null);
