#include "stdafx.h"
#include "../Actor.h"
#include "../CharacterPhysicsSupport.h"
#include "../PHMovementControl.h"
#include "../PHSimpleCharacter.h"
#include "../PHActorCharacter.h"
#include "../ExtendedGeom.h"
#include "../ClimableObject.h"
#include "../Level.h"
#include "TasEdStateIO.h"
#include "../TasFrozenWindows.h"

// The physics chunks of the actor savestate (spec 7.5 rows "ODE body", "CPHSimpleCharacter,
// CPHActorCharacter, CPHCharacter", "Collision cache of the actor's geoms", "CPHMovementControl";
// amendments K1, K3, K5, K8). Every data member of every class below is either captured or skipped
// with its reason. Nothing is written through SetPosition, SetVelocity or SetAcceleration: they have
// side effects and a dead band.

namespace tased {

namespace {
	// The static mesh's triangles: the stuck-in-triangle pointers are stored as indices into them.
	s32 tri_index(CDB::TRI* tri)
	{
		if (!tri || !g_pGameLevel)
			return -1;
		return s32(tri - Level().ObjectSpace.GetStaticTris());
	}

	CDB::TRI* tri_pointer(s32 index)
	{
		if (index < 0 || !g_pGameLevel)
			return 0;
		return Level().ObjectSpace.GetStaticTris() + index;
	}

	void tri_field(CStateIO& io, LPCSTR name, CDB::TRI*& tri)
	{
		s32 index		= io.Capturing() ? tri_index(tri) : -1;
		io.Pod			(name, index);
		if (io.Restoring())
			tri			= tri_pointer(index);
	}

	// A placeable geom inside a transform: its offset; a sphere: the radius; a cylinder: radius and length.
	void geom_offset(CStateIO& io, LPCSTR name, dGeomID geom)
	{
		Fvector offset;
		if (io.Capturing())
			offset.set	(cast_fv(dGeomGetPosition(geom)));
		io.Pod			(name, offset);
		if (io.Restoring())
			dGeomSetPosition(geom, offset.x, offset.y, offset.z);
	}

	void sphere_radius(CStateIO& io, LPCSTR name, dGeomID geom)
	{
		dReal radius	= io.Capturing() ? dGeomSphereGetRadius(geom) : 0.f;
		io.Pod			(name, radius);
		if (io.Restoring())
			dGeomSphereSetRadius(geom, radius);
	}

	void cylinder_params(CStateIO& io, LPCSTR name, dGeomID geom)
	{
		dReal params[2] = { 0.f, 0.f };
		if (io.Capturing())
			dGeomCylinderGetParams(geom, &params[0], &params[1]);
		io.Pod			(name, params);
		if (io.Restoring())
			dGeomCylinderSetParams(geom, params[0], params[1]);
	}

	// The collider state of one geom (dxGeomUserData), when the geom has one.
	void geom_user_data(CStateIO& io, LPCSTR name, dGeomID geom)
	{
		dxGeomUserData* data	= geom ? dGeomGetUserData(geom) : 0;
		u32 present		= data ? 1 : 0;
		io.CountLive	(name, present, data ? 1 : 0);	// a collider state the live geom has not, or the reverse: another character
		if (!present || !data)
			return;
		SStateAccess::GeomUserData(io, *data);
	}
}

// --- dxBody (xrODE/ode/src/objects.h) -------------------------------------------------------------
static_assert(sizeof(dxBody) == 312, "dxBody changed: update its tas state function");
void SStateAccess::Body(CStateIO& io, dxBody& body)
{
	io.Skip			("dObject base");			// world, next, tome, userdata, tag: wiring of the ODE world
	io.Skip			("firstjoint");				// list of attached joints: wiring (contact joints die every step)
	io.Pod			("flags", body.flags);		// dxBodyDisabled, dxBodyNoGravity
	io.Skip			("geom");					// first geom of the body: wiring
	io.Pod			("mass", body.mass);
	io.Pod			("invI", body.invI);
	io.Pod			("invMass", body.invMass);
	// Position and rotation go through the ODE setters: they write the fields exactly and mark the
	// body's geoms moved.
	dVector3 pos;
	dQuaternion q;
	if (io.Capturing())
	{
		CopyMemory	(pos, body.pos, sizeof(pos));
		CopyMemory	(q, body.q, sizeof(q));
	}
	io.Pod			("pos", pos);
	io.Pod			("q", q);
	if (io.Restoring())
	{
		dBodySetPosition	(&body, pos[0], pos[1], pos[2]);
		dBodySetQuaternion	(&body, q);
	}
	if (io.Restoring())
		CopyMemory	(body.q, q, sizeof(q));	// dBodySetQuaternion normalises it: the stored value exactly
	io.Pod			("R", body.R);				// written by dBodySetQuaternion, then exactly as it was
	io.Pod			("lvel", body.lvel);
	io.Pod			("avel", body.avel);
	io.Pod			("facc", body.facc);
	io.Pod			("tacc", body.tacc);
	io.Pod			("finite_rot_axis", body.finite_rot_axis);
}

// --- CPHObject (PHObject.h) ------------------------------------------------------------------------
static_assert(sizeof(CPHObject) == 136, "CPHObject changed: update its tas state function");
void SStateAccess::PHObject(CStateIO& io, CPHObject& object)
{
	io.Skip			("ISpatial base");			// the spatial node: moved after a restore (K5), not stored
	io.Skip			("next, prev");				// the intrusive list links of CPHWorld::m_objects: wiring
	io.Pod			("m_flags", object.m_flags);	// activated (made true by Enable/Disable first), freezed, dirty, interpolation, ray motions
	Island			(io, object.m_island);
	io.Pod			("m_collide_bits", object.m_collide_bits);
	io.Pod			("m_check_count", object.m_check_count);
	io.Pod			("m_collide_class_bits", object.m_collide_class_bits);
	io.Pod			("AABB", object.AABB);
}

// --- CPHIsland (PHIsland.h): an object's island ------------------------------------------------------------------
// The body and joint lists, their tails, the active island and the counts are rebuilt every step (Merge in the collide
// loop, Unmerge in IslandReinit). The flags are not: CPHIslandFlags::merge ORs the other island's static bits into this
// one's static bits, so an island that once merged with one that prefers exact integration (a shell with fixed bones, as
// the Garbage gate's frame, PhysicsShell.cpp) steps with dWorldStep from then on (PHIsland.cpp), and a restore that left
// the bit as the abandoned run set it would integrate differently (design 2026-11-27-tas-physics-prediction, 5: a joined
// shell merges with the actor's character). Written whole: between two steps the variable half equals the static one.
static_assert(sizeof(CPHIsland) == 48, "CPHIsland changed: update its tas state function");
void SStateAccess::Island(CStateIO& io, CPHIsland& island)
{
	io.Skip			("dxWorld base, m_first_body, m_first_joint, m_joints_tail, m_bodies_tail, m_self_active, m_nj, m_nb");	// rebuilt every step
	io.Pod			("m_island.flags", island.m_flags.flags);
}

// --- CBaseDisableData, CPHDisablingBase (PHDisabling.h): the game-side auto-disable of the character --
static_assert(sizeof(CPHDisablingTranslational) == 84, "CPHDisablingTranslational changed: update its tas state function");
void SStateAccess::PHDisabling(CStateIO& io, CPHCharacter& character)
{
	CBaseDisableData& base	= character;
	CPHDisablingBase& dis	= character;
	io.Pod			("m_count", base.m_count);
	io.Pod			("m_frames", base.m_frames);
	io.Pod			("m_stateL1", base.m_stateL1);
	io.Pod			("m_stateL2", base.m_stateL2);
	io.Pod			("m_disabled", base.m_disabled);
	io.Pod			("m_mean_velocity", dis.m_mean_velocity);
	io.Pod			("m_mean_acceleration", dis.m_mean_acceleration);
	io.Pod			("m_params", dis.m_params);
}

// --- CPHCharacter (PHCharacter.h) ------------------------------------------------------------------
static_assert(sizeof(CPHCharacter) == 380, "CPHCharacter changed: update its tas state function");
void SStateAccess::PHCharacter(CStateIO& io, CPHCharacter& character)
{
	PHObject		(io, character);
	io.Skip			("CPHSynchronize base");	// interface only
	PHDisabling		(io, character);
	io.Step			("m_creation_step", character.m_creation_step, u64(-1));	// u64(-1): the constructor's none
	io.Pod			("b_exist", character.b_exist);
	// The interpolation ring (two positions, two rotations), in its logical order.
	for (u16 n = 0; n < CPHInterpolation::PH_INTERPOLATION_POINTS; ++n)
	{
		Fvector		p;
		Fquaternion	r;
		if (io.Capturing())
		{
			character.m_body_interpolation.GetPosition(p, n);
			character.m_body_interpolation.GetRotation(r, n);
		}
		io.Pod		("m_body_interpolation.position", p);
		io.Pod		("m_body_interpolation.rotation", r);
		if (io.Restoring())
		{
			character.m_body_interpolation.SetPosition(p, n);
			character.m_body_interpolation.SetRotation(r, n);
		}
	}
	io.Skip			("m_body");					// the ODE body: its own chunk (Body)
	io.Skip			("m_phys_ref_object");		// the actor: wiring
	io.Pod			("m_mass", character.m_mass);
	io.Skip			("was_enabled_before_freeze");	// declared, never written or read (the elements keep it in their flags)
	io.Skip			("p_lastMaterialIDX");		// points at the material manager's last material (captured there)
	io.Pod			("lastMaterialIDX", character.lastMaterialIDX);
	io.Vec3			("m_safe_velocity", character.m_safe_velocity);
	io.Vec3			("m_safe_position", character.m_safe_position);
	io.Pod			("m_mean_y", character.m_mean_y);
	io.Pod			("m_new_restriction_type", character.m_new_restriction_type);
	io.Pod			("m_restriction_type", character.m_restriction_type);
	io.Pod			("b_actor_movable", character.b_actor_movable);
	io.Pod			("b_in_touch_resrtrictor", character.b_in_touch_resrtrictor);
	io.Pod			("m_current_object_radius", character.m_current_object_radius);
}

// --- CElevatorState (ElevatorState.h): the ladder state machine --------------------------------------
static_assert(sizeof(CElevatorState) == 28, "CElevatorState changed: update its tas state function");
void SStateAccess::ElevatorState(CStateIO& io, CElevatorState& state)
{
	io.Pod			("m_state", state.m_state);
	io.Skip			("m_etable");				// static table of constants
	u32 ladder		= io.Capturing() && state.m_ladder ? u32(state.m_ladder->ID()) + 1 : 0;
	io.Pod			("m_ladder", ladder);		// the ladder object by its id (+1, 0 for none)
	if (io.Restoring())
	{
		CObject* object	= ladder ? Level().Objects.net_Find(u16(ladder - 1)) : 0;
		state.m_ladder	= object ? smart_cast<CClimableObject*>(object) : 0;
	}
	io.Skip			("m_character");			// the character: wiring
	io.Pod			("m_start_position", state.m_start_position);
	io.TimeMs		("m_start_time", state.m_start_time);
}

// --- dxGeomUserData (ExtendedGeom.h): the collider state of one geom -----------------------------------
static_assert(sizeof(dxGeomUserData) == 92, "dxGeomUserData changed: update its tas state function");
void SStateAccess::GeomUserData(CStateIO& io, dxGeomUserData& data)
{
	io.Pod			("last_pos", data.last_pos);
	io.Pod			("pushing_neg", data.pushing_neg);
	io.Pod			("pushing_b_neg", data.pushing_b_neg);
	io.Pod			("b_static_colide", data.b_static_colide);
	tri_field		(io, "neg_tri", data.neg_tri);
	tri_field		(io, "b_neg_tri", data.b_neg_tri);
	io.Skip			("ph_object");				// wiring (nulled and put back around side steps by SwitchOFFInitContact)
	io.Skip			("ph_ref_object");			// wiring
	io.Pod			("material", data.material);
	io.Pod			("tri_material", data.tri_material);	// never written by the game (the live foot material is the material manager's)
	io.Skip			("callback, callback_data, object_callbacks");	// wiring
	io.Pod			("element_position", data.element_position);
	io.Pod			("bone_id", data.bone_id);
	// The cached triangle list in its order: its order is the contact generation order.
	u32 count		= (u32)data.cashed_tries.size();
	io.CountMax		("cashed_tries.count", count, u32(-1));
	if (io.Restoring())
		data.cashed_tries.resize(count);
	for (u32 i = 0; i < count; ++i)
	{
		int tri		= io.Capturing() ? data.cashed_tries[i] : 0;
		io.Pod		("cashed_tries", tri);
		if (io.Restoring())
			data.cashed_tries[i] = tri;
	}
	io.Pod			("last_aabb_size", data.last_aabb_size);
	io.Pod			("last_aabb_pos", data.last_aabb_pos);
}

// --- CPHSimpleCharacter (PHSimpleCharacter.h) ------------------------------------------------------
static_assert(sizeof(CPHSimpleCharacter) == 940, "CPHSimpleCharacter changed: update its tas state function");
void SStateAccess::PHSimpleCharacter(CStateIO& io, CPHSimpleCharacter& c)
{
	PHCharacter		(io, c);
	io.Skip			("ICollisionDamageInfo base");	// interface only
	io.Skip			("RQR");					// scratch of ray queries
	ElevatorState	(io, c.m_elevator_state);
	// The collision damage info. The contact is copied whole from the collider's static buffer; its geom
	// pointers stay valid within one load. With tas_editor_predict_loot (plan 2026-12-03-tas-loot-live-vs-true A2) the frozen
	// world makes and destroys item shells inside a tick (a looted item's drop, then its take): a contact with such an
	// item's geom names an address that is freed, and another one in every re-run. The pointers are then stored and
	// restored as 0 (no reader dereferences them: PHSimpleCharacter.cpp and PHMovementControl.cpp read the normal, the
	// position and m_obj_id).
	CPHSimpleCharacter::SCollisionDamageInfo& d = c.m_collision_damage_info;
	io.Pod			("m_damege_contact.surface", d.m_damege_contact.surface);
	io.Pod			("m_damege_contact.geom.pos", d.m_damege_contact.geom.pos);
	io.Pod			("m_damege_contact.geom.normal", d.m_damege_contact.geom.normal);
	io.Pod			("m_damege_contact.geom.depth", d.m_damege_contact.geom.depth);
	if (TasFrozenWindowsActive())
	{
		dGeomID		g1	= 0;
		dGeomID		g2	= 0;
		io.Ptr		("m_damege_contact.geom.g1", g1);
		io.Ptr		("m_damege_contact.geom.g2", g2);
		if (io.Restoring())
		{
			d.m_damege_contact.geom.g1	= 0;
			d.m_damege_contact.geom.g2	= 0;
		}
	}
	else
	{
		io.Ptr		("m_damege_contact.geom.g1", d.m_damege_contact.geom.g1);
		io.Ptr		("m_damege_contact.geom.g2", d.m_damege_contact.geom.g2);
	}
	io.Pod			("m_damege_contact.fdir1", d.m_damege_contact.fdir1);
	io.Ptr			("m_hit_callback", d.m_hit_callback);
	io.Pod			("m_obj_id", d.m_obj_id);
	io.Pod			("m_dmc_signum", d.m_dmc_signum);
	io.Pod			("m_dmc_type", d.m_dmc_type);
	io.Pod			("m_contact_velocity", d.m_contact_velocity);
	io.Skip			("m_object_contact_callback");	// wiring
	io.Pod			("m_last_move", c.m_last_move);
	io.Skip			("geoms, transforms, m_space");	// ODE handles: the shapes below, the collider state per geom
	// The geometry parameters, which crouching changes (SetBox, amendment K3).
	cylinder_params	(io, "m_geom_shell.params", c.m_geom_shell);
	geom_offset		(io, "m_geom_shell.offset", c.m_geom_shell);
	sphere_radius	(io, "m_wheel.radius", c.m_wheel);
	sphere_radius	(io, "m_hat.radius", c.m_hat);
	geom_offset		(io, "m_hat.offset", c.m_hat);
	sphere_radius	(io, "m_cap.radius", c.m_cap);
	geom_offset		(io, "m_cap.offset", c.m_cap);
	geom_user_data	(io, "m_geom_shell.user_data", c.m_geom_shell);
	geom_user_data	(io, "m_wheel.user_data", c.m_wheel);
	geom_user_data	(io, "m_hat.user_data", c.m_hat);
	geom_user_data	(io, "m_cap.user_data", c.m_cap);
	geom_user_data	(io, "m_hat_transform.user_data", c.m_hat_transform);
	geom_user_data	(io, "m_wheel_transform.user_data", c.m_wheel_transform);
	geom_user_data	(io, "m_shell_transform.user_data", c.m_shell_transform);
	geom_user_data	(io, "m_cap_transform.user_data", c.m_cap_transform);
	io.Pod			("m_radius", c.m_radius);
	io.Pod			("m_cyl_hight", c.m_cyl_hight);
	// The capture joint (a lone actor has one only while it carries an object): with warm starting its
	// lambda carries over from step to step.
	u32 joint		= c.m_capture_joint ? 1 : 0;
	io.CountLive	("m_capture_joint", joint, c.m_capture_joint ? 1 : 0);
	if (joint)
	{
		dReal lambda[6] = { 0, 0, 0, 0, 0, 0 };
		if (io.Capturing())
			CopyMemory	(lambda, c.m_capture_joint->lambda, sizeof(lambda));
		io.Pod		("m_capture_joint.lambda", lambda);
		if (io.Restoring() && c.m_capture_joint)
			CopyMemory	(c.m_capture_joint->lambda, lambda, sizeof(lambda));
	}
	io.Pod			("m_capture_joint_feedback", c.m_capture_joint_feedback);
	io.Vec3			("m_control_force", c.m_control_force);
	io.Pod			("m_acceleration", c.m_acceleration);
	io.Pod			("m_cam_dir", c.m_cam_dir);
	io.Vec3			("m_wall_contact_normal", c.m_wall_contact_normal);
	io.Vec3			("m_ground_contact_normal", c.m_ground_contact_normal);
	io.Vec3			("m_clamb_depart_position", c.m_clamb_depart_position);
	io.Vec3			("m_depart_position", c.m_depart_position);
	io.Vec3			("m_wall_contact_position", c.m_wall_contact_position);
	io.Vec3			("m_ground_contact_position", c.m_ground_contact_position);
	io.Pod			("jump_up_velocity", c.jump_up_velocity);
	io.Pod			("m_collision_damage_factor", c.m_collision_damage_factor);
	io.Pod			("m_max_velocity", c.m_max_velocity);
	io.Pod			("m_air_control_factor", c.m_air_control_factor);
	io.Vec3			("m_jump_depart_position", c.m_jump_depart_position);
	io.Vec3			("m_death_position", c.m_death_position);
	io.Pod			("m_jump_accel", c.m_jump_accel);
	io.Pod			("is_contact", c.is_contact);
	io.Pod			("was_contact", c.was_contact);
	io.Pod			("b_depart", c.b_depart);
	io.Pod			("b_meet", c.b_meet);
	io.Pod			("b_side_contact", c.b_side_contact);
	io.Pod			("b_was_side_contact", c.b_was_side_contact);
	io.Pod			("b_any_contacts", c.b_any_contacts);
	io.Pod			("b_air_contact_state", c.b_air_contact_state);
	io.Pod			("b_valide_ground_contact", c.b_valide_ground_contact);
	io.Pod			("b_valide_wall_contact", c.b_valide_wall_contact);
	io.Pod			("b_on_object", c.b_on_object);
	io.Pod			("b_was_on_object", c.b_was_on_object);
	io.Pod			("b_on_ground", c.b_on_ground);
	io.Pod			("b_lose_ground", c.b_lose_ground);
	io.Pod			("b_collision_restrictor_touch", c.b_collision_restrictor_touch);
	io.Pod			("m_contact_count", c.m_contact_count);
	io.Pod			("is_control", c.is_control);
	io.Pod			("b_meet_control", c.b_meet_control);
	io.Pod			("b_lose_control", c.b_lose_control);
	io.Pod			("was_control", c.was_control);
	io.Pod			("b_stop_control", c.b_stop_control);
	io.Pod			("b_depart_control", c.b_depart_control);
	io.Pod			("b_jump", c.b_jump);
	io.Pod			("b_jumping", c.b_jumping);
	io.Pod			("b_clamb_jump", c.b_clamb_jump);
	io.Pod			("b_external_impulse", c.b_external_impulse);
	io.Step			("m_ext_impuls_stop_step", c.m_ext_impuls_stop_step, u64(-1));	// keyed to ph_world->m_steps_num; u64(-1): none
	io.Pod			("m_tas_ext_left", c.m_tas_ext_left);		// TAS Part B: own steps left of the launch (0 outside it)
	io.Pod			("m_tas_ext_own", c.m_tas_ext_own);
	io.Pod			("m_ext_imulse", c.m_ext_imulse);
	io.Pod			("b_death_pos", c.b_death_pos);
	io.Pod			("b_foot_mtl_check", c.b_foot_mtl_check);
	io.Pod			("m_friction_factor", c.m_friction_factor);
}

// --- CPHActorCharacter (PHActorCharacter.h) --------------------------------------------------------
static_assert(sizeof(CPHActorCharacter) == 956, "CPHActorCharacter changed: update its tas state function");
void SStateAccess::PHActorCharacter(CStateIO& io, CPHActorCharacter& c)
{
	PHSimpleCharacter(io, c);
	// The restrictors: radius and the cylinder that SetRadius changes, and their collider state.
	u32 count		= (u32)c.m_restrictors.size();
	io.CountLive	("m_restrictors.count", count, (u32)c.m_restrictors.size());
	for (u32 i = 0; i < count; ++i)
	{
		SPHCharacterRestrictor* r	= i < c.m_restrictors.size() ? c.m_restrictors[i] : 0;
		float radius				= io.Capturing() && r ? r->m_restrictor_radius : 0.f;
		io.Pod		("m_restrictors.m_restrictor_radius", radius);
		if (io.Restoring() && r)
			r->m_restrictor_radius	= radius;
		u32 geom	= r && r->m_restrictor ? 1 : 0;
		io.CountLive("m_restrictors.m_restrictor", geom, r && r->m_restrictor ? 1 : 0);
		if (geom && r && r->m_restrictor)
		{
			cylinder_params	(io, "m_restrictors.params", r->m_restrictor);
			geom_offset		(io, "m_restrictors.offset", r->m_restrictor);
			geom_user_data	(io, "m_restrictors.user_data", r->m_restrictor);
		}
		io.Skip		("m_character, m_type, m_restrictor_transform");	// wiring and the restrictor's kind (constant)
	}
	io.Skip			("m_speed_goal");			// declared, never used
}

// --- CPHMovementControl (PHMovementControl.h) -----------------------------------------------------
static_assert(sizeof(CPHMovementControl) == 372, "CPHMovementControl changed: update its tas state function");
void SStateAccess::MovementControl(CStateIO& io, CPHMovementControl& m)
{
	io.Skip			("storage");				// scratch of ray queries
	io.Pod			("b_exect_position", m.b_exect_position);
	io.Pod			("in_dead_area_count", m.in_dead_area_count);
	io.Pod			("eCharacterType", m.eCharacterType);
	io.Skip			("m_character");			// its own chunk
	io.Skip			("m_capture");				// a capture is a horizon (the capture notice); not restorable
	io.Pod			("m_fGroundDelayFactor", m.m_fGroundDelayFactor);
	io.Pod			("bIsAffectedByGravity", m.bIsAffectedByGravity);
	io.Skip			("pObject");				// the actor: wiring
	io.Pod			("eOldEnvironment", m.eOldEnvironment);
	io.Pod			("eEnvironment", m.eEnvironment);
	io.Pod			("aabb", m.aabb);
	io.Pod			("boxes", m.boxes);
	for (int i = 0; i < 4; ++i)
		io.TimeMs	("trying_times", m.trying_times[i], u32(-1));	// crouch and stand-up retry stamps of the logical clock; u32(-1): none
	io.Pod			("trying_poses", m.trying_poses);
	io.Pod			("m_dwCurBox", m.m_dwCurBox);
	io.Pod			("fMass", m.fMass);
	io.Pod			("fMinCrashSpeed", m.fMinCrashSpeed);
	io.Pod			("fMaxCrashSpeed", m.fMaxCrashSpeed);
	io.Pod			("fCollisionDamageFactor", m.fCollisionDamageFactor);
	io.Pod			("fAirControlParam", m.fAirControlParam);
	io.Pod			("vVelocity", m.vVelocity);
	io.Pod			("vPosition", m.vPosition);
	io.Pod			("vPathPoint", m.vPathPoint);
	io.Pod			("_vPathDir", m._vPathDir);
	io.Pod			("m_path_size", m.m_path_size);
	io.Pod			("m_start_index", m.m_start_index);
	io.Pod			("m_path_distance", m.m_path_distance);
	io.Pod			("m_material", m.m_material);
	io.Pod			("fLastMotionMag", m.fLastMotionMag);
	io.Pod			("fActualVelocity", m.fActualVelocity);
	io.Pod			("fContactSpeed", m.fContactSpeed);
	io.Pod			("fLastUpdateTime", m.fLastUpdateTime);
	io.Pod			("vExternalImpulse", m.vExternalImpulse);
	io.Pod			("bExernalImpulse", m.bExernalImpulse);
	io.Pod			("bSleep", m.bSleep);
	io.Pod			("gcontact_Was", m.gcontact_Was);
	io.Pod			("gcontact_Power", m.gcontact_Power);
	io.Pod			("gcontact_HealthLost", m.gcontact_HealthLost);
}

// The physics chunks in their order. Whether the character's physics object is active is restored
// first through the engine's own Enable and Disable, then the fields are overwritten.
void StateVisitPhysics(CStateIO& io)
{
	CPHMovementControl* movement	= g_actor->character_physics_support()->movement();
	CPHCharacter* ch				= movement->PHCharacter();
	CPHActorCharacter* actor_ch		= ch ? ch->CastActorCharacter() : 0;

	io.BeginChunk		("character", false);
	u32 exists			= actor_ch && actor_ch->b_exist ? 1 : 0;
	io.CountLive		("exists", exists, actor_ch && actor_ch->b_exist ? 1 : 0);
	if (exists && actor_ch && actor_ch->b_exist)
	{
		u32 active		= actor_ch->is_active() ? 1 : 0;
		io.CountMax		("active", active, 1);
		if (io.Restoring())
		{
			if (active && !actor_ch->is_active())
				actor_ch->Enable	();
			else if (!active && actor_ch->is_active())
				actor_ch->Disable	();
		}
		SStateAccess::PHActorCharacter(io, *actor_ch);
		io.BeginChunk	("body", false);
		SStateAccess::Body(io, *actor_ch->get_body());
	}
	io.BeginChunk		("movement", false);
	SStateAccess::MovementControl(io, *movement);
}

// After a restore (K5): the character's own spatial entry (the query box of the dynamic collision)
// is moved first, then the object's. Also for a resting (disabled) character, as SetPosition does
// (PHSimpleCharacter.cpp): the first step after it wakes queries the objects around that entry before
// the step moves it.
void StateMovePhysicsSpatial()
{
	CPHMovementControl* movement	= g_actor->character_physics_support()->movement();
	CPHCharacter* ch				= movement->PHCharacter();
	if (ch && ch->b_exist)
		ch->spatial_move			();
}

}
