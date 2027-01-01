#include "stdafx.h"
#include "TasEdContactDump.h"
#include "TasEdWorld.h"
#include "../../TASLockstep.h"
#include "../Physics.h"
#include "../ExtendedGeom.h"
#include "../PHObject.h"
#include "../PHIsland.h"
#include "../Actor.h"
#include "../CharacterPhysicsSupport.h"
#include "../PHMovementControl.h"
#include "../PHCharacter.h"
#include "../PHSimpleCharacter.h"
#include "../GameMtlLib.h"
#include "../PhysicsShellHolder.h"
#include "../MathUtils.h"
#include "../dCylinder/dCylinder.h"

// tri-colliderknoopc/dTriList.cpp; its header includes "ode_include.h" relative to xrGame's folder.
extern int dTriListClass;
#include <float.h>
#include <xmmintrin.h>

BOOL g_tas_contact_dump = FALSE;

namespace
{
	const char* const	c_log_prefix	= "[tas_editor]";
	const u32			c_lines			= 24000;	// ring length: a whole Bar program (2002 ticks) needs about 11000 lines
	const u32			c_line_size		= 384;
	const u32			c_tri_table		= 1024;		// contacts of one CollideIntoGroup call mapped to their triangle
	const u32			c_flag_slots	= 8192;		// mesh collider flags kept for the stale test

	BOOL		s_on			= FALSE;
	u64			s_from			= 0;
	u64			s_to			= u64(-1);
	BOOL		s_was_running	= FALSE;

	// The ring (9.2 MB) is allocated when the dump is first switched on, not part of the module's image.
	char		(*s_ring)[c_line_size]	= 0;
	u32			s_next			= 0;		// next line to write
	u32			s_written		= 0;		// lines written in this program, dropped ones included

	// The step being recorded.
	bool		s_rec			= false;	// the step's tick is inside the window
	u64			s_tick			= 0;
	u64			s_step			= 0;
	unsigned long	s_seed		= 0;
	bool		s_sched			= false;
	Fvector		s_v_before, s_v_solved;
	int			s_isl_nb		= 0, s_isl_nj = 0;
	BOOL		s_actor_enabled	= FALSE;
	bool		s_in_step		= false;	// between StepBegin and StepEnd: an effector outside is "out"
	// Just before the solve: the actor body's force accumulator and effector, the character's control state.
	Fvector		s_force;
	bool		s_effector		= false;
	bool		s_ctl_control	= false, s_ctl_lose = false, s_ctl_impulse = false;
	float		s_ctl_friction	= 0.f;
	Fvector		s_ctl_accel;

	// The contacts of the current CollideIntoGroup call that the mesh collider wrote, with their triangle.
	const dContactGeom*	s_tri_ptr[c_tri_table];
	int			s_tri_id[c_tri_table];
	u32			s_tri_count		= 0;
	// The contacts of that call as dCollide returned them, before the callbacks changed them.
	dContactGeom	s_raw[c_tri_table];
	u32			s_raw_count		= 0;

	// The mesh collision of an actor geom in progress.
	bool		s_tri_actor		= false;
	u8			s_flags_before[c_flag_slots];
	u32			s_flags_count	= 0;

	u32 bits(float f)
	{
		u32 b;
		CopyMemory(&b, &f, sizeof(b));
		return b;
	}

	void line(LPCSTR format, ...)
	{
		if (!s_ring)
			return;
		va_list		args;
		va_start	(args, format);
		char* out	= s_ring[s_next];
		_vsnprintf_s(out, c_line_size, _TRUNCATE, format, args);
		va_end		(args);
		s_next		= (s_next + 1) % c_lines;
		++s_written;
	}

	CPHCharacter* actor_character()
	{
		if (!g_actor || !g_actor->character_physics_support())
			return 0;
		CPHMovementControl* movement = g_actor->character_physics_support()->movement();
		return movement ? movement->PHCharacter() : 0;
	}

	// The character's protected movement state, read through member pointers formed in the scope of a
	// derived class. No instance of it exists; nothing is written.
	struct SCharacterPeek : public CPHSimpleCharacter
	{
		static bool		control		(CPHSimpleCharacter* c)	{ return c->*(&SCharacterPeek::is_control); }
		static bool		lose		(CPHSimpleCharacter* c)	{ return c->*(&SCharacterPeek::b_lose_control); }
		static bool		impulse		(CPHSimpleCharacter* c)	{ return c->*(&SCharacterPeek::b_external_impulse); }
		static float	friction	(CPHSimpleCharacter* c)	{ return float(c->*(&SCharacterPeek::m_friction_factor)); }
		static Fvector	accel		(CPHSimpleCharacter* c)	{ return c->*(&SCharacterPeek::m_acceleration); }
	};

	void material_fields(SGameMtl* m, int& slow, int& pass, float& flotation)
	{
		slow		= (m && m->Flags.test(u32(SGameMtl::flSlowDown))) ? 1 : 0;
		pass		= (m && m->Flags.test(SGameMtl::flPassable)) ? 1 : 0;
		flotation	= m ? m->fFlotationFactor : 0.f;
	}

	bool actor_velocity(Fvector& v)
	{
		CPHCharacter* character = actor_character();
		if (!character || !character->get_body())
		{
			v.set(0.f, 0.f, 0.f);
			return false;
		}
		v.set(cast_fv(dBodyGetLinearVel(character->get_body())));
		return true;
	}

	bool is_actor(dxGeomUserData* data)
	{
		CPHObject* actor = TasEdWorldActorObject();
		return data && actor && data->ph_object == actor;
	}

	LPCSTR geom_class(dxGeom* g)
	{
		static string16 number;
		if (!g)										return "-";
		const int c = dGeomGetClass(g);
		if (c == dGeomTransformClass)
		{
			dxGeom* inner = dGeomTransformGetGeom(g);
			if (inner)	g = inner;
		}
		const int k = dGeomGetClass(g);
		if (k == dTriListClass)						return "mesh";
		if (k == dSphereClass)						return "sphere";
		if (k == dBoxClass)							return "box";
		if (k == dCylinderClassUser)				return "cyl";
		if (k == dRayClass)							return "ray";
		sprintf_s(number, sizeof(number), "%d", k);
		return number;
	}

	LPCSTR owner_name(dxGeomUserData* data)
	{
		if (!data)									return "-";
		if (data->ph_ref_object)					return *data->ph_ref_object->cName();
		return "-";
	}

	int tri_of(const dContactGeom* g)
	{
		for (u32 i = s_tri_count; i > 0; --i)
			if (s_tri_ptr[i - 1] == g)
				return s_tri_id[i - 1];
		return -1;
	}

	void write_ring()
	{
		const u32 kept	= !s_ring ? 0 : s_written < c_lines ? s_written : c_lines;
		Msg("%s cd begin lines=%u kept=%u window=%I64u..%I64u", c_log_prefix, s_written, kept, s_from, s_to);
		const u32 first	= s_written < c_lines ? 0 : s_next;
		for (u32 i = 0; i < kept; ++i)
			Msg("%s cd %s", c_log_prefix, s_ring[(first + i) % c_lines]);
		Msg("%s cd end", c_log_prefix);
		FlushLog();
		s_next = s_written = 0;
	}
}

void TasEdContactDumpSet(BOOL on, u64 from_tick, u64 to_tick)
{
	if (on && !s_ring)
		s_ring	= (char (*)[c_line_size])xr_malloc(c_lines * c_line_size);
	s_on		= on;
	s_from		= from_tick;
	s_to		= to_tick;
	if (!on)
		g_tas_contact_dump = FALSE;
}

BOOL TasEdContactDumpOn()
{
	return s_on;
}

void TasEdContactDumpFrame(BOOL running)
{
	if (s_was_running && !running && (s_on || s_written))
		write_ring();
	if (!s_was_running && running)
		s_next = s_written = 0;
	s_was_running		= running;
	g_tas_contact_dump	= (s_on && running) ? TRUE : FALSE;
	s_rec				= false;
}

void TasEdContactDumpStepBegin(u64 scheduled_steps, unsigned long seed, bool scheduled)
{
	s_tick		= g_tas_tick;
	s_rec		= s_tick >= s_from && s_tick <= s_to;
	s_step		= scheduled_steps;
	s_seed		= seed;
	s_sched		= scheduled;
	s_v_before.set(0.f, 0.f, 0.f);
	s_v_solved.set(0.f, 0.f, 0.f);
	s_isl_nb	= s_isl_nj = 0;
	s_in_step	= true;
	s_force.set	(0.f, 0.f, 0.f);
	s_effector	= false;
	s_ctl_control = s_ctl_lose = s_ctl_impulse = false;
	s_ctl_friction = 0.f;
	s_ctl_accel.set(0.f, 0.f, 0.f);
}

void TasEdContactDumpBeforeSolve()
{
	if (!s_rec)		return;
	CPHCharacter* character	= actor_character();
	s_actor_enabled			= (character && character->get_body() && dBodyIsEnabled(character->get_body())) ? TRUE : FALSE;
	actor_velocity			(s_v_before);
	CPHObject* actor		= TasEdWorldActorObject();
	if (actor && actor->DActiveIsland())
	{
		s_isl_nb			= actor->DActiveIsland()->nb;
		s_isl_nj			= actor->DActiveIsland()->nj;
	}
	if (character && character->get_body())
	{
		s_force.set			(cast_fv(dBodyGetForce(character->get_body())));
		s_effector			= dBodyGetData(character->get_body()) != 0;
	}
	CPHSimpleCharacter* simple	= dynamic_cast<CPHSimpleCharacter*>(character);
	if (simple)
	{
		s_ctl_control		= SCharacterPeek::control(simple);
		s_ctl_lose			= SCharacterPeek::lose(simple);
		s_ctl_impulse		= SCharacterPeek::impulse(simple);
		s_ctl_friction		= SCharacterPeek::friction(simple);
		s_ctl_accel			= SCharacterPeek::accel(simple);
	}
}

void TasEdContactDumpAfterSolve()
{
	if (!s_rec)		return;
	actor_velocity	(s_v_solved);
}

void TasEdContactDumpStepEnd()
{
	s_in_step		= false;
	if (!s_rec)		return;
	Fvector v, p;
	actor_velocity	(v);
	CPHCharacter* character	= actor_character();
	if (character && character->get_body())
		p.set		(cast_fv(dBodyGetPosition(character->get_body())));
	else
		p.set		(0.f, 0.f, 0.f);
	const u32 fpu	= _controlfp(0, 0);
	const u32 csr	= _mm_getcsr();
	line("step t=%I64u s=%I64u sched=%d seed=%08X fpu=%08X csr=%08X en=%d isl=%d/%d p=%08X %08X %08X v0=%08X %08X %08X v1=%08X %08X %08X v2=%08X %08X %08X f=%08X %08X %08X e=%d ctl=%d%d%d fr=%08X acc=%08X %08X %08X",
		s_tick, s_step, s_sched ? 1 : 0, u32(s_seed), fpu, csr, s_actor_enabled ? 1 : 0, s_isl_nb, s_isl_nj,
		bits(p.x), bits(p.y), bits(p.z),
		bits(s_v_before.x), bits(s_v_before.y), bits(s_v_before.z),
		bits(s_v_solved.x), bits(s_v_solved.y), bits(s_v_solved.z),
		bits(v.x), bits(v.y), bits(v.z),
		bits(s_force.x), bits(s_force.y), bits(s_force.z), s_effector ? 1 : 0,
		s_ctl_control ? 1 : 0, s_ctl_lose ? 1 : 0, s_ctl_impulse ? 1 : 0, bits(s_ctl_friction),
		bits(s_ctl_accel.x), bits(s_ctl_accel.y), bits(s_ctl_accel.z));
}

void TasEdContactDumpCollideBegin()
{
	s_tri_count	= 0;
}

void TasEdContactDumpCollided(const dContact* contacts, int n)
{
	s_raw_count		= 0;
	if (!s_rec)		return;
	s_raw_count		= n < 0 ? 0 : (u32(n) < c_tri_table ? u32(n) : c_tri_table);
	for (u32 i = 0; i < s_raw_count; ++i)
		s_raw[i]	= contacts[i].geom;
}

void TasEdContactDumpContact(int index, const dContact& c, dxGeomUserData* data_1, dxGeomUserData* data_2, bool joint, bool do_collide,
							 SGameMtl* material_1, SGameMtl* material_2)
{
	if (!s_rec)		return;
	const bool a1	= is_actor(data_1);
	const bool a2	= is_actor(data_2);
	if (!a1 && !a2)	return;
	dContactGeom raw;
	if (index >= 0 && u32(index) < s_raw_count)
		raw			= s_raw[index];
	else
		ZeroMemory	(&raw, sizeof(raw));
	dxGeom* actor_geom	= a1 ? c.geom.g1 : c.geom.g2;
	dxGeom* other_geom	= a1 ? c.geom.g2 : c.geom.g1;
	dxGeomUserData* other	= a1 ? data_2 : data_1;
	const char* other_kind	= (other && other->ph_object && other->ph_object->CastType() == CPHObject::tpCharacter) ? "chr" : "-";
	int slow, pass;
	float flotation;
	material_fields	(a1 ? material_2 : material_1, slow, pass, flotation);
	line("c t=%I64u s=%I64u k=%d j=%d dc=%d a=%d ag=%s og=%s ok=%s obj=%s tri=%d raw p=%08X %08X %08X n=%08X %08X %08X d=%08X fin p=%08X %08X %08X n=%08X %08X %08X d=%08X mu=%08X erp=%08X cfm=%08X mode=%X sd=%d pa=%d flo=%08X",
		s_tick, s_step, index, joint ? 1 : 0, do_collide ? 1 : 0, a1 ? 1 : 2,
		geom_class(actor_geom), geom_class(other_geom), other_kind, owner_name(other), tri_of(&c.geom),
		bits(raw.pos[0]), bits(raw.pos[1]), bits(raw.pos[2]), bits(raw.normal[0]), bits(raw.normal[1]), bits(raw.normal[2]), bits(raw.depth),
		bits(c.geom.pos[0]), bits(c.geom.pos[1]), bits(c.geom.pos[2]), bits(c.geom.normal[0]), bits(c.geom.normal[1]), bits(c.geom.normal[2]), bits(c.geom.depth),
		bits(c.surface.mu), bits(c.surface.soft_erp), bits(c.surface.soft_cfm), u32(c.surface.mode),
		slow, pass, bits(flotation));
}

void TasEdContactDumpEffector(dxBody* body, const dContact& c, SGameMtl* material, bool merged)
{
	if (g_tas_tick < s_from || g_tas_tick > s_to)	return;
	CPHCharacter* character	= actor_character();
	if (!character || !body || character->get_body() != body)	return;
	dxGeom* actor_geom		= (dGeomGetBody(c.geom.g1) == body) ? c.geom.g1 : c.geom.g2;
	dxGeom* other_geom		= (actor_geom == c.geom.g1) ? c.geom.g2 : c.geom.g1;
	int slow, pass;
	float flotation;
	material_fields			(material, slow, pass, flotation);
	// The step kind: a scheduled step, a side step, or a collision outside CPHWorld::Step.
	const char* kind		= s_in_step ? (s_sched ? "sched" : "side") : "out";
	line("eff t=%I64u s=%I64u kind=%s %s ag=%s og=%s obj=%s tri=%d sd=%d pa=%d flo=%08X p=%08X %08X %08X n=%08X %08X %08X d=%08X",
		g_tas_tick, s_in_step ? s_step : u64(0), kind, merged ? "merge" : "new",
		geom_class(actor_geom), geom_class(other_geom), owner_name(retrieveGeomUserData(other_geom)), tri_of(&c.geom),
		slow, pass, bits(flotation),
		bits(c.geom.pos[0]), bits(c.geom.pos[1]), bits(c.geom.pos[2]),
		bits(c.geom.normal[0]), bits(c.geom.normal[1]), bits(c.geom.normal[2]), bits(c.geom.depth));
}

void TasEdContactDumpTriBegin(dxGeom* primitive, u32 vector_size_before, u32 cache_size, bool requeried, const u8* flags)
{
	s_tri_actor		= false;
	if (!s_rec)		return;
	if (!is_actor(dGeomGetUserData(primitive)))	return;
	s_tri_actor		= true;
	// FNV-1a over the flags of the cache's slots, and the number of slots already set before the collision.
	u32 hash		= 2166136261u;
	u32 set			= 0;
	for (u32 i = 0; i < cache_size; ++i)
	{
		hash		= (hash ^ flags[i]) * 16777619u;
		if (flags[i])	++set;
	}
	s_flags_count	= cache_size < c_flag_slots ? cache_size : c_flag_slots;
	if (s_flags_count)
		CopyMemory	(s_flags_before, flags, s_flags_count);
	line("tri t=%I64u s=%I64u ag=%s vec=%u n=%u q=%d stale=%u h=%08X",
		s_tick, s_step, geom_class(primitive), vector_size_before, cache_size, requeried ? 1 : 0, set, hash);
}

void TasEdContactDumpTriContacts(dContactGeom* contact, int skip, int first, int end, int tri)
{
	if (!s_rec)		return;
	for (int k = first; k < end && s_tri_count < c_tri_table; ++k)
	{
		s_tri_ptr[s_tri_count]	= (const dContactGeom*)(((u8*)contact) + k * skip);
		s_tri_id[s_tri_count]	= tri;
		++s_tri_count;
	}
}

void TasEdContactDumpSuppressed(int tri, int slot, u8 mask, bool would_touch)
{
	if (!s_rec || !s_tri_actor)	return;
	const u8 before	= (slot >= 0 && u32(slot) < s_flags_count) ? s_flags_before[slot] : 0;
	line("sup t=%I64u s=%I64u tri=%d slot=%d mask=%02X before=%02X stale=%d touch=%d",
		s_tick, s_step, tri, slot, u32(mask), u32(before), (before & mask) ? 1 : 0, would_touch ? 1 : 0);
}

void TasEdContactDumpTriEnd()
{
	s_tri_actor		= false;
}
