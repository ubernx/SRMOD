#pragma once

// The game capture of the srm demo recorder inside xrGame.dll (design
// C.7.8, D.3, D.4, D.5): the object called by the recorder at the sample point (hook 4) and at hook 3. It only reads
// members of the game and copies them into the recorder's buffer as the facts of SRMDemoWorldFacts.h. It never calls
// CalculateBones, renderable_Render, UpdateCL, InterpolateGlobalTransform or anything that draws from ::Random, never
// creates an engine object and leaves no member of the game changed, also not a mutable cache behind a const getter
// (CWeapon::GetAmmoCurrent is one: the ammunition is counted here, review w1-laned-r1 A2). One call writes and is put
// back: g_WeaponBones of a stalker sets the strapped flag of his weapon (Held, review w2-p19b-lanec-r1 A1).
//
// Shared by the files of cap/ (SrmCapWorld.cpp, SrmCapWorldEnv.cpp, SrmCapWorldHud.cpp, SrmCapActor.cpp, and
// SrmCapFx.cpp for FxWorldTick), which are compiled in the one unit srm_demo/SrmGameUnit.cpp. Include after stdafx.h.
// Main thread only.

#include "../../../srm_demo/SRMDemoGame.h"
#include "../../../srm_demo/SRMDemoWorldFacts.h"
#include "../../../srm_demo/format/SrmRecordsWorld.h"
#include "../../../SkeletonAnimated.h"

class CHudItem;
class CEnvironment;

namespace srmd {

// The capture object. P19b registers it at DllMain: SRMDemoSetGameCapture(SRMDemoGameCapture()), and takes it away
// with NULL before the DLL unloads.
ISrmGameCapture* SRMDemoGameCapture();
// SrmCapParams.cpp: the values that the game computes with, registered the same way with SRMDemoSetParamSource.
ISrmParamSource* SRMDemoParamSource();

// SrmCapFx.cpp: the lock of the effect hooks. At DllMain, before the capture is registered; allocates nothing of the engine.
void SRMDemoFxInit();

namespace cap {

// Read access to private members of the engine without a change of its headers: an explicit instantiation may name a
// private member, and the friend function it defines hands the member pointer out. (Hook 31 later gives the engine's
// own friend struct SSrmSkelAccess; until then this keeps the capture independent of that line.)
template <class Tag, typename Tag::type M> struct SRob { friend typename Tag::type Rob(Tag) { return M; } };

#define SRMD_CAP_ROB(tag, cls, T, member) \
	struct tag { typedef T cls::* type; friend type Rob(tag); }; \
	template struct SRob<tag, &cls::member>;

typedef svector<CBlend, MAX_BLENDED_POOL> TBlendPool;
typedef BlendSVec TBlendCycles[MAX_PARTS];
SRMD_CAP_ROB(RUpdateTime, CKinematicsAnimated, u32, Update_LastTime)
SRMD_CAP_ROB(RBlendPool, CKinematicsAnimated, TBlendPool, blend_pool)
SRMD_CAP_ROB(RBlendCycles, CKinematicsAnimated, TBlendCycles, blend_cycles)
SRMD_CAP_ROB(RBlendFx, CKinematicsAnimated, BlendSVec, blend_fx)

// The live blends of a model, as the engine holds them. Returns the count (at most kWfMaxBlends).
u32 CopyBlends(CKinematicsAnimated* K, SWfBlend* out);

// Rows i, j, k, c of a matrix.
inline void Rows12(const Fmatrix& m, float* out)
{
	out[0] = m.i.x; out[1] = m.i.y; out[2] = m.i.z;
	out[3] = m.j.x; out[4] = m.j.y; out[5] = m.j.z;
	out[6] = m.k.x; out[7] = m.k.y; out[8] = m.k.z;
	out[9] = m.c.x; out[10] = m.c.y; out[11] = m.c.z;
}

// Copies a name of at most 'cap' bytes; the length that was copied. A longer name gives 0 and, with room, an empty
// text in 'out': no part of it is sent (where a name is needed the dictionary refuses the empty one and counts it;
// elsewhere 0 is none).
u8 CopyName(const char* s, char* out, u32 cap);

// SrmCapWorldEnv.cpp: at the world tick, after the object walk.
void SampleLights(ISrmSampleOut& out);
u32 LightBytes();
void SampleWeather(ISrmSampleOut& out, u32 time_global, bool first);

// SrmCapWorld.cpp: a world tick passed since the last HUD sample (the HUD blends follow the world ticks, E.6a).
extern bool g_world_tick_for_hud;

// SrmCapFx.cpp: the effect table at the world tick, under its lock (SRMDemoFxFacts.h, CFxCapture::WorldTick). first:
// the first tick of a take or an epoch (flag bit 0 of SampleWorld).
void FxWorldTick(bool first);
u32 FxBytes();

}	// namespace cap

class CSrmGameCapture : public ISrmGameCapture
{
public:
	virtual void SampleWorld(ISrmSampleOut& out, u32 flags);	// SrmCapWorld.cpp
	virtual void SampleActor(SSrmActorSample& out, BOOL slow);	// SrmCapActor.cpp
	virtual void SampleHud(ISrmSampleOut& out);					// SrmCapWorldHud.cpp
	virtual u32 PhysSteps();									// SrmCapActor.cpp
	virtual u32 TableBytes();									// SrmCapWorld.cpp
};

}	// namespace srmd
