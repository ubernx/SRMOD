// The effect capture of the srm demo recorder inside xrGame.dll (SRMDemoFx.h; spec D.2 rows 25 to 27, D.4, D.5): the
// hooks of particles, wallmarks and bullets. The rules live in the pure table CFxCapture (SRMDemoFxFacts.h); this file
// gives it the engine: the clock, the settings, the push, the static effects of the level, and what an effect or a
// bullet tells about itself. It only reads members, never creates an engine object and never draws from ::Random.

#include "stdafx.h"

#include "../../ParticlesObject.h"
#include "../../Level.h"
#include "../../Level_Bullet_Manager.h"
#include "../../../xr_area.h"
#include "../../../IGame_Persistent.h"
#include "../../../ParticleCustom.h"
#include "../../../XR_IOConsole.h"
#include "../../../srm_demo/SRMDemoFx.h"
#include "../../../srm_demo/SRMDemoHookScope.h"

#include <new>

namespace srmd {

namespace cap_fx {		// helpers of this file (C.1: one unit, a namespace per file)

// The hooks run on the main and the secondary thread; the table and its pushes are one critical section. It stands in
// the DLL's own data and is made at DllMain (SRMDemoFxInit): xrCriticalSection allocates in its constructor, so at
// namespace scope it would take memory of the engine in every game, also without a take (R5, gate L.3).
CRITICAL_SECTION s_lock;
// The table (0.26 MiB) is made at the first call under the lock: the hooks and the world tick run only behind
// g_srm_demo_on, so nothing of it exists before the first take (gate L.3).
CFxCapture* s_table = 0;

CFxCapture* Table()
{
	if (!s_table) {
		void* p = malloc(sizeof(CFxCapture));
		if (p)
			s_table = new (p) CFxCapture();
	}
	return s_table;
}

struct SLock
{
	SLock() { EnterCriticalSection(&s_lock); }
	~SLock() { LeaveCriticalSection(&s_lock); }
};

struct CHost : public IFxCaptureHost
{
	virtual bool Push(uint16_t type, uint64_t qpc, const void* a, uint32_t na, const void* b, uint32_t nb)
	{
		return SRMDemoPush(type, qpc, a, na, b, nb) != FALSE;
	}
	// The static effects of the level (Level_load.cpp), made like any other and listed in the same frame.
	virtual bool IsStatic(const void* effect)
	{
		if (!g_pGameLevel)
			return false;
		const CLevel::POVec& list = Level().m_StaticParticles;
		for (u32 i = 0; i < list.size(); ++i)
			if (list[i] == effect)
				return true;
		return false;
	}
};
CHost s_host;

// The rate of the world ticks, read once per frame: the console keeps it in the exe.
u32 s_settings_frame = u32(-1);
int s_hz = 30;

SFxNow Now()
{
	if (Device.dwFrame != s_settings_frame && Console) {
		s_settings_frame = Device.dwFrame;
		int low = 0, high = 0;
		Console->GetInteger("srm_demos_world_hz", s_hz, low, high);
	}
	const u32 hz = s_hz < 10 ? 10 : s_hz > 60 ? 60 : (u32)s_hz;
	SFxNow now;
	now.qpc = SRMDemoStamp();
	now.frequency = CPU::qpc_freq;
	now.frame = Device.dwFrame;
	now.tick = (u32)((u64)Device.dwTimeGlobal * hz / 1000);	// the world tick of D.4
	now.record = g_srm_rec_world != FALSE;
	return now;
}

void Rows(const Fmatrix& m, float* out)
{
	out[0] = m.i.x; out[1] = m.i.y; out[2] = m.i.z;
	out[3] = m.j.x; out[4] = m.j.y; out[5] = m.j.z;
	out[6] = m.k.x; out[7] = m.k.y; out[8] = m.k.z;
	out[9] = m.c.x; out[10] = m.c.y; out[11] = m.c.z;
}

// An effect the table does not know was made while the hooks were off: what the engine tells about it now.
void Adopt(CFxCapture& t, CParticlesObject* fx, const void* visual)
{
	const shared_str name = fx->Name();
	const char* s = name.c_str();
	// Its place from the renderer: an idle effect of an anomaly never gets another UpdateParent.
	float rows[12];
	const float* parent = 0;
	bool xform = false;
	if (IParticleCustom* custom = smart_cast<IParticleCustom*>(fx->renderable.visual)) {
		Fmatrix m;
		xform = custom->SRMParticleParent(m) != FALSE;
		Rows(m, rows);
		parent = rows;
	}
	t.Adopt(fx, visual, s, s ? xr_strlen(s) : 0, fx->IsAutoRemove(), fx->IsPlaying(), parent, xform);
}

// The effects that live already when a take or an epoch starts, among them those made while the hooks were off (the
// first take of a process started inside a level: the idle effect of an anomaly is played once and never touched
// again). Every particle object of the engine's list that the table does not know is adopted; the level's static
// effects are told apart when they are published.
void AdoptLiving(CFxCapture& t)
{
	if (!g_pGamePersistent)
		return;
	xr_set<CPS_Instance*>& list = g_pGamePersistent->ps_active;
	for (xr_set<CPS_Instance*>::iterator it = list.begin(); it != list.end(); ++it) {
		CParticlesObject* fx = smart_cast<CParticlesObject*>(*it);
		if (!fx || !fx->renderable.visual)
			continue;
		const void* visual = fx->renderable.visual;
		if (!t.Known(fx, visual))
			Adopt(t, fx, visual);
	}
}

// The texture of a wallmark shader: the first named texture of its first pass ("effects\wallmark" has one; a name
// that starts with '$' is a render target).
LPCSTR WallmarkTexture(const ref_shader& shader)
{
	Shader* sh = shader._get();
	if (!sh)
		return 0;
	for (u32 e = 0; e < 6; ++e) {
		ShaderElement* el = sh->E[e]._get();
		if (!el || el->passes.empty())
			continue;
		STextureList* list = el->passes[0]->T._get();
		if (!list)
			continue;
		for (u32 i = 0; i < list->size(); ++i) {
			CTexture* t = (*list)[i].second._get();
			LPCSTR n = t ? t->cName.c_str() : 0;
			if (n && n[0] && n[0] != '$')
				return n;
		}
	}
	return 0;
}

}	// namespace cap_fx

void SRMDemoFxInit()
{
	InitializeCriticalSection(&cap_fx::s_lock);
}

namespace cap {

// The memory of the table.
u32 FxBytes()
{
	return cap_fx::s_table ? (u32)sizeof(CFxCapture) : 0;
}

// SrmCapWorld.h: at every world tick, after the object walk.
void FxWorldTick(bool first)
{
	cap_fx::SLock guard;
	CFxCapture* t = cap_fx::Table();
	if (!t)
		return;
	t->WorldTick(cap_fx::Now(), cap_fx::s_host, first);
	// After WorldTick: an adopted effect takes the time of this call and is published in the next frame.
	if (first)
		cap_fx::AdoptLiving(*t);
}

}	// namespace cap

}	// namespace srmd

// One unit holds every file of cap/ (C.1): no using directive leaks into the files behind this one.
namespace srm_cap_fx = srmd::cap_fx;

void SRMDemoFxParticle(u32 op, CParticlesObject* fx, const Fmatrix* m, const Fvector* velocity, BOOL flag)
{
	SRMD_GAME_HOOK(25);
	if (!fx)
		return;
	const void* visual = fx->renderable.visual;
	srm_cap_fx::SLock guard;
	srmd::CFxCapture* const t = srm_cap_fx::Table();
	if (!t)
		return;
	t->Begin(srm_cap_fx::Now(), srm_cap_fx::s_host);
	if (op == SRMD_FXP_DESTROY) {
		t->Destroy(fx);
		return;
	}
	if (op == SRMD_FXP_CREATE) {
		const shared_str name = fx->Name();
		const char* s = name.c_str();
		t->Create(fx, visual, s, s ? xr_strlen(s) : 0, flag != FALSE);
		return;
	}
	if (!t->Known(fx, visual))
		srm_cap_fx::Adopt(*t, fx, visual);
	float rows[12];
	switch (op) {
	case SRMD_FXP_PLAY:
		t->Play(fx, visual);
		break;
	case SRMD_FXP_PLAY_AT:
		if (m) {
			srm_cap_fx::Rows(*m, rows);
			t->Parent(fx, visual, rows, 0, flag != FALSE);
		}
		t->Play(fx, visual);
		break;
	case SRMD_FXP_STOP:
		t->Stop(fx, visual, flag != FALSE);
		break;
	case SRMD_FXP_PARENT:
		if (m) {
			srm_cap_fx::Rows(*m, rows);
			const float v[3] = { velocity ? velocity->x : 0.f, velocity ? velocity->y : 0.f, velocity ? velocity->z : 0.f };
			t->Parent(fx, visual, rows, v, flag != FALSE);
		}
		break;
	default:
		break;
	}
}

void SRMDemoFxWallmark(const ref_shader& shader, const Fvector& point, float size, CDB::TRI* tri)
{
	SRMD_GAME_HOOK(26);
	if (!g_pGameLevel || !tri)
		return;
	CObjectSpace& space = g_pGameLevel->ObjectSpace;
	CDB::TRI* first = space.GetStaticTris();
	const int count = space.GetStaticModel()->get_tris_count();
	if (!first || tri < first || tri >= first + count)
		return;			// not a triangle of level.cform: the player could not find it
	LPCSTR texture = srm_cap_fx::WallmarkTexture(shader);
	if (!texture)
		return;
	const float p[3] = { point.x, point.y, point.z };
	srm_cap_fx::SLock guard;
	srmd::CFxCapture* const t = srm_cap_fx::Table();
	if (!t)
		return;
	t->Begin(srm_cap_fx::Now(), srm_cap_fx::s_host);
	t->Wallmark(texture, xr_strlen(texture), p, size, (u32)(tri - first));
}

void SRMDemoFxBullet(u32 op, const SBullet& bullet, u32 index, u32 count)
{
	SRMD_GAME_HOOK(27);
	const float p[3] = { bullet.pos.x, bullet.pos.y, bullet.pos.z };
	srm_cap_fx::SLock guard;
	srmd::CFxCapture* const t = srm_cap_fx::Table();
	if (!t)
		return;
	t->Begin(srm_cap_fx::Now(), srm_cap_fx::s_host);
	if (op == SRMD_FXB_ADD) {
		const float d[3] = { bullet.dir.x, bullet.dir.y, bullet.dir.z };
		t->BulletAdd(index, count, p, d, bullet.speed, bullet.flags.allow_tracer != 0, bullet.m_u8ColorID);
	} else if (op == SRMD_FXB_REMOVE)
		t->BulletRemove(index, count, p);
}
