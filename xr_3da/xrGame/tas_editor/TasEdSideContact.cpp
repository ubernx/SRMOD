#include "stdafx.h"
#include "TasEdSideContact.h"
#include "TasEdWorld.h"
#include "../../TASLockstep.h"
#include "../Physics.h"
#include "../ExtendedGeom.h"
#include "../PHObject.h"
#include "../PhysicsShellHolder.h"
#include "../PHCharacter.h"
#include "../PHSimpleCharacter.h"
#include "../PHWorld.h"
#include "../GameMtlLib.h"

extern CPHWorld* ph_world;

// tri-colliderknoopc/dTriList.cpp; its header includes "ode_include.h" relative to xrGame's folder.
extern int dTriListClass;

int g_tas_ph_step_depth = 0;
// The default is the engine as it is. The rule is an option: in 252 loads of the Bar script since the mesh
// flag fix no load differed and no neighbour ever made a side contact, so it cured nothing observed, and
// it is incomplete (b_side_contact's other readers and b_on_object still follow a neighbour). The
// scenario side_contact switches it on itself and proves what it does.
int g_tas_sidecontact = 0;
s64 g_tas_sidecontact_poison_from	= -1;
s64 g_tas_sidecontact_poison_to		= -1;

namespace
{
	const char* const c_log_prefix = "[tas_editor]";

	u32		s_side_lines		= 0;		// lines of each kind written since the local actor spawned
	u32		s_friction_lines	= 0;
	float	s_surface			= 0.f;		// the step's surface value, cleared with the character's state
	bool	s_friction_differed	= false;	// the last checked step's factor differed from the surface value
	bool	s_poisoning			= false;	// the proof switch's contact is being handed over
	bool	s_hat_side			= false;	// (b): the local actor's hat reported a side contact in this step

	// The character's contact state that a contact writes and its next step reads, reached through member
	// pointers formed in the scope of a derived class. No instance of it exists.
	struct SContactState : public CPHSimpleCharacter
	{
		struct SState
		{
			bool					is_contact, side, any, ground_valid, wall_valid, on_object, foot_check, restrictor_touch, hat_side;
			u32						count;
			dReal					friction;
			dVector3				ground_n, ground_p, wall_n, wall_p;
			SCollisionDamageInfo	damage;
			u16						last_material;
		};
		static void save(CPHSimpleCharacter* c, SState& s)
		{
			s.is_contact		= c->*(&SContactState::is_contact);
			s.side				= c->*(&SContactState::b_side_contact);
			s.any				= c->*(&SContactState::b_any_contacts);
			s.ground_valid		= c->*(&SContactState::b_valide_ground_contact);
			s.wall_valid		= c->*(&SContactState::b_valide_wall_contact);
			s.on_object			= c->*(&SContactState::b_on_object);
			s.foot_check		= c->*(&SContactState::b_foot_mtl_check);
			s.restrictor_touch	= c->*(&SContactState::b_collision_restrictor_touch);
			s.count				= c->*(&SContactState::m_contact_count);
			s.friction			= c->*(&SContactState::m_friction_factor);
			CopyMemory			(s.ground_n, c->*(&SContactState::m_ground_contact_normal), sizeof(dVector3));
			CopyMemory			(s.ground_p, c->*(&SContactState::m_ground_contact_position), sizeof(dVector3));
			CopyMemory			(s.wall_n, c->*(&SContactState::m_wall_contact_normal), sizeof(dVector3));
			CopyMemory			(s.wall_p, c->*(&SContactState::m_wall_contact_position), sizeof(dVector3));
			s.damage			= c->*(&SContactState::m_collision_damage_info);
			u16* last			= c->*(&SContactState::p_lastMaterialIDX);
			s.last_material		= last ? *last : u16(-1);
			s.hat_side			= s_hat_side;
		}
		static void restore(CPHSimpleCharacter* c, const SState& s)
		{
			c->*(&SContactState::is_contact)					= s.is_contact;
			c->*(&SContactState::b_side_contact)				= s.side;
			c->*(&SContactState::b_any_contacts)				= s.any;
			c->*(&SContactState::b_valide_ground_contact)		= s.ground_valid;
			c->*(&SContactState::b_valide_wall_contact)			= s.wall_valid;
			c->*(&SContactState::b_on_object)					= s.on_object;
			c->*(&SContactState::b_foot_mtl_check)				= s.foot_check;
			c->*(&SContactState::b_collision_restrictor_touch)	= s.restrictor_touch;
			c->*(&SContactState::m_contact_count)				= s.count;
			c->*(&SContactState::m_friction_factor)				= s.friction;
			CopyMemory			(c->*(&SContactState::m_ground_contact_normal), s.ground_n, sizeof(dVector3));
			CopyMemory			(c->*(&SContactState::m_ground_contact_position), s.ground_p, sizeof(dVector3));
			CopyMemory			(c->*(&SContactState::m_wall_contact_normal), s.wall_n, sizeof(dVector3));
			CopyMemory			(c->*(&SContactState::m_wall_contact_position), s.wall_p, sizeof(dVector3));
			c->*(&SContactState::m_collision_damage_info)		= s.damage;
			u16* last			= c->*(&SContactState::p_lastMaterialIDX);
			if (last)
				*last			= s.last_material;
			s_hat_side			= s.hat_side;
		}
	};
	SContactState::SState	s_saved;
	bool					s_saved_valid	= false;
	u64		s_poison_step_tick	= u64(-1);	// the tick whose step contact was handed over

	u32 bits(float f)
	{
		u32 b;
		CopyMemory(&b, &f, sizeof(b));
		return b;
	}

	// The other object's name, else its kind.
	LPCSTR other_name(dxGeomUserData* data, dxGeom* geom)
	{
		if (s_poisoning)
			return "poison";
		if (data && data->ph_ref_object)
		{
			LPCSTR name = *data->ph_ref_object->cName();
			if (name && name[0])
				return name;
		}
		if (data && data->ph_object)
		{
			switch (data->ph_object->CastType())
			{
			case CPHObject::tpCharacter:	return "class:character";
			case CPHObject::tpShell:		return "class:shell";
			case CPHObject::tpStaticShell:	return "class:static_shell";
			default:						return "class:object";
			}
		}
		if (geom && dGeomGetClass(retrieveGeom(geom)) == dTriListClass)
			return "class:mesh";
		return "class:geom";
	}

	LPCSTR geom_name(int geom)
	{
		switch (geom)
		{
		case eTasSideCap:			return "cap";
		case eTasSideRestrictor:	return "restrictor";
		default:					return "body";
		}
	}
}

// The local actor's stalker restrictor: the first geom transform of the character's space whose geom
// collides with objects only and is not the cap sphere (PHActorCharacter.cpp creates the stalker
// restrictor first).
static dxGeom* actor_restrictor(CPHObject* actor)
{
	dSpaceID space = static_cast<CPHCharacter*>(actor)->dSpace();
	if (!space)
		return 0;
	const int n = dSpaceGetNumGeoms(space);
	for (int i = 0; i < n; ++i)
	{
		dGeomID g = dSpaceGetGeom(space, i);
		if (dGeomGetClass(g) != dGeomTransformClass)
			continue;
		dGeomID inner = dGeomTransformGetGeom(g);
		dxGeomUserData* data = inner ? dGeomGetUserData(inner) : 0;
		if (data && !data->b_static_colide && dGeomGetClass(inner) != dSphereClass && data->ph_object == actor)
			return g;
	}
	return 0;
}

void TasEdSideContactPoison(bool in_step)
{
	if (g_tas_sidecontact_poison_from < 0 || !TASLockstepActive())
		return;
	if (s64(g_tas_tick) < g_tas_sidecontact_poison_from || s64(g_tas_tick) > g_tas_sidecontact_poison_to)
		return;
	if (in_step)
	{
		if (s_poison_step_tick == g_tas_tick)
			return;
		s_poison_step_tick = g_tas_tick;
	}
	CPHObject* actor = TasEdWorldActorObject();
	dGeomID restrictor = actor ? actor_restrictor(actor) : 0;
	if (!restrictor || !ph_world)
		return;
	// As CollideIntoGroup (Physics.cpp) prepares a contact between two objects; the other side is the level
	// mesh geom, which has no body and no user data, as a stand-in for the absent object.
	dContact c;
	ZeroMemory(&c, sizeof(c));
	dVectorSet(c.geom.pos, dGeomGetPosition(restrictor));
	c.geom.normal[1]	= 1.f;
	c.geom.depth		= 0.01f;
	c.geom.g1			= restrictor;
	c.geom.g2			= ph_world->GetMeshGeom();
	dxGeomUserData* data	= retrieveGeomUserData(restrictor);
	const u16 material		= data->material;
	SGameMtl* mtl			= GMLib.GetMaterialByIdx(material);
	c.surface.mode		= dContactApprox1 | dContactSoftERP | dContactSoftCFM;
	c.surface.mu		= mtl->fPHFriction * mtl->fPHFriction;
	c.surface.soft_erp	= 1.f;
	c.surface.soft_cfm	= 1.f;
	bool do_collide		= true;
	s_poisoning			= true;
	if (data->object_callbacks)
		data->object_callbacks->Call(do_collide, true, c, mtl, mtl);
	if (data->ph_object)
		data->ph_object->InitContact(&c, do_collide, material, material);
	s_poisoning			= false;
}

bool TasEdSideContactActor(const CPHObject* ch)
{
	return ch && TASLockstepActive() && ch == TasEdWorldActorObject();
}

bool TasEdSideContactInStep()
{
	if (g_tas_ph_step_depth <= 0)
		return false;
	CPHObject* actor = TasEdWorldActorObject();
	return actor && !actor->IsFreezed();
}

bool TasEdSideContactGuard(const CPHObject* ch)
{
	return g_tas_sidecontact && TasEdSideContactActor(ch) && !TasEdSideContactInStep();
}

bool TasEdSideContactOwnOnly(const CPHObject* ch)
{
	return g_tas_sidecontact && TasEdSideContactActor(ch) && TasEdSideContactInStep();
}

void TasEdSideContactSave(CPHSimpleCharacter* ch)
{
	VERIFY(!s_saved_valid);
	SContactState::save(ch, s_saved);
	s_saved_valid = true;
}

void TasEdSideContactRestore(CPHSimpleCharacter* ch)
{
	VERIFY(s_saved_valid);
	SContactState::restore(ch, s_saved);
	s_saved_valid = false;
}

void TasEdSideContactHat()
{
	s_hat_side = true;
}

bool TasEdSideContactHatSide()
{
	return s_hat_side;
}

void TasEdSideContactLine(int geom, bool in_step, dxGeomUserData* other_data, dxGeom* other_geom)
{
	if (s_side_lines >= c_tas_side_lines)
		return;
	++s_side_lines;
	Msg("%s side contact tick=%I64u in_step=%d geom=%s by=%s", c_log_prefix, g_tas_tick, in_step ? 1 : 0, geom_name(geom), other_name(other_data, other_geom));
}

void TasEdSideContactSurface(float mu)
{
	if (s_surface < mu)
		s_surface = mu;
}

void TasEdSideContactCheckFriction(float factor)
{
	const bool differs = bits(factor) != bits(s_surface);
	if (differs && !s_friction_differed && s_friction_lines < c_tas_side_lines)
	{
		++s_friction_lines;
		Msg("%s friction tick=%I64u factor=%08X", c_log_prefix, g_tas_tick, bits(factor));
	}
	s_friction_differed = differs;
}

void TasEdSideContactStepCleared()
{
	s_surface	= 0.f;
	s_hat_side	= false;
}

void TasEdSideContactActorSpawned()
{
	s_side_lines		= 0;
	s_friction_lines	= 0;
	// The character's constructor sets its friction factor to 1, and the first step after the spawn
	// starts from it.
	s_surface			= 1.f;
	s_friction_differed	= false;
	s_poison_step_tick	= u64(-1);
	s_hat_side			= false;
}
