#pragma once

// The hook entries of the effect and actor event capture (design D.2
// rows 25 to 28 and 39, D.5). The hook lines (P19b) test g_srm_demo_on and call one of these. The functions of rows 25
// to 28 live in xrGame.dll (cap/SrmCapFx.cpp, cap/SrmCapEvents.cpp); the one of row 39 is inline here, because
// thunderbolt.cpp belongs to the exe. Engine header: include it after the engine's stdafx.h.

#include "SRMDemo.h"
#include "SRMDemoGame.h"
#include "SRMDemoFxFacts.h"
#include "../Shader.h"

class CParticlesObject;
class CObject;
class CInventory;
struct SBullet;
namespace CDB { class TRI; }

// ---------------------------------------------------------------------------------------------
// xrGame.dll, cap/SrmCapFx.cpp: rows 25 to 27. Main or secondary thread.
// ---------------------------------------------------------------------------------------------

enum ESrmFxParticleOp
{
	SRMD_FXP_CREATE = 0,		// constructor, after Init. flag: auto-remove
	SRMD_FXP_PLAY = 1,			// Play, after V->Play
	SRMD_FXP_PLAY_AT = 2,		// play_at_pos, after V->Play. m, flag: the matrix and bXFORM it gave UpdateParent
	SRMD_FXP_STOP = 3,			// Stop, after V->Stop. flag: deferred
	SRMD_FXP_PARENT = 4,		// UpdateParent (m, velocity) and SetXFORM (m, flag TRUE), after V->UpdateParent
	SRMD_FXP_DESTROY = 5		// destructor
};
void SRMDemoFxParticle(u32 op, CParticlesObject* fx, const Fmatrix* m = 0, const Fvector* velocity = 0, BOOL flag = FALSE);

// Beside every ::Render->add_StaticWallmark of the game, with the same arguments but the vertices. The triangle has to
// be one of Level().ObjectSpace.GetStaticTris(); other marks are not recorded.
void SRMDemoFxWallmark(const ref_shader& shader, const Fvector& point, float size, CDB::TRI* tri);

// CBulletManager. Add: after m_Bullets.push_back and Init, index = m_Bullets.size() - 1, count = m_Bullets.size().
// Remove: in CommitEvents before the bullet is moved, index = E.tgt_material, count = m_Bullets.size(), bullet = E.bullet.
enum ESrmFxBulletOp { SRMD_FXB_ADD = 0, SRMD_FXB_REMOVE = 1 };
void SRMDemoFxBullet(u32 op, const SBullet& bullet, u32 index, u32 count);

// ---------------------------------------------------------------------------------------------
// xrGame.dll, cap/SrmCapEvents.cpp: row 28. Main thread. Each tells only about the actor and hands the event to
// SRMDemoOnActorEvent; an event of anyone else is ignored.
// ---------------------------------------------------------------------------------------------

void SRMDemoActorHit  (CObject* victim, float power, CObject* who);		// CActor::Hit, with the power it applies
void SRMDemoActorDeath(CObject* victim);								// CActor::Die
void SRMDemoActorItem (CInventory* inventory, CObject* item, BOOL drop);	// CInventory::Take, CInventory::Drop
void SRMDemoActorShot (CObject* weapon);								// the OnShot of a weapon
void SRMDemoActorUse  (CInventory* inventory, CObject* item);			// CInventory::Eat

// ---------------------------------------------------------------------------------------------
// The exe, thunderbolt.cpp: row 39. Main thread.
// ---------------------------------------------------------------------------------------------

// In CEffect_Thunderbolt::Bolt after current_xform is set: model = the place of 'current' in the palette of
// collection[id] (the weather names the collection), xform = current_xform, life_time = life_time.
inline void SRMDemoFxBolt(u32 model, const Fmatrix& xform, float life_time)
{
	if (!g_srm_rec_world)		// it covers ENV and FX (D.4)
		return;
	srmd::SFxfBolt f;
	f.model = model;
	const float m[12] = { xform.i.x, xform.i.y, xform.i.z, xform.j.x, xform.j.y, xform.j.z, xform.k.x, xform.k.y,
		xform.k.z, xform.c.x, xform.c.y, xform.c.z };
	memcpy(f.matrix, m, sizeof(f.matrix));
	f.life = life_time;
	SRMDemoPush(srmd::FXF_BOLT, SRMDemoStamp(), &f, sizeof(f));
}
