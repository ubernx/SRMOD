#include "stdafx.h"
#include "TasEdPhysics.h"
#include "TasEdWorld.h"
#include "../Level.h"
#include "../Actor.h"
#include "../ai_space.h"
#include "../script_space.h"
#include "../script_engine.h"
#include "../clsid_game.h"
#include "../script_binder.h"
#include "../PhysicsShell.h"
#include "../PhysicsShellHolder.h"
#include "../PHShell.h"
#include "../PHShellSplitter.h"
#include "../PhysicObject.h"
#include "../HangingLamp.h"
#include "../inventory_item.h"
#include "../BreakableObject.h"
#include "../Explosive.h"
#include "../Artifact.h"
#include "../entity_alive.h"
#include "../Car.h"
#include "../helicopter.h"
#include "../CustomZone.h"
#include "../Missile.h"
#include "../InventoryOwner.h"
#include "../CharacterPhysicsSupport.h"
#include "../PHMovementControl.h"
#include "../PHWorld.h"
#include "../PHObject.h"
#include "../PHStaticGeomShell.h"
#include "../PHJoint.h"
#include "../ExtendedGeom.h"
#include "../../SkeletonCustom.h"
#include "../../TASEditorHost.h"
#include "../../TASLockstep.h"
#include "../../TASLockstepMath.h"
#include "TasEdStateIO.h"
#include "core/TasEdPhysRule.h"
#include "core/TasEdBlastBand.h"
#include "../TasFrozenWindows.h"
#include "../Grenade.h"
#include "../Inventory.h"
#include "../TasEventLog.h"
#include "../HUDManager.h"
#include "../actor_defs.h"
#include "TasEdBlast.h"

extern CPHWorld*	ph_world;
int		TasEdSessionRunTick		();		// TasEdSession.cpp: the run's cursor (-1 without a session)

namespace tased {
	void StateCaptureShell	(CPHShell& shell, xr_vector<u8>& out);			// TasEdSavestatePhysObjects.cpp
}

// The frozen world's physics (design 2026-11-27-tas-physics-prediction, 4): the simulated set, the classification of
// what a simulated object collides with, the freeze-time collide order, the ghost projectiles, the throw spin, the door
// rule and the tick's end. The shell capture and restore (TasEdPhysCaptureShell/TasEdPhysRestoreShell) are the savestate's
// shell visitor (TasEdSavestatePhysObjects.cpp, design 5).

namespace
{
	const char* const	c_log_prefix	= "[tas_editor]";

	xr_vector<STasEdJoined>	s_joined;
	xr_vector<STasEdGhost>	s_ghosts;
	xr_vector<STasEdDoor>	s_doors;
	u32						s_tick			= 0;
	// The ghost serials, counted from 1 since the world was frozen (design 2026-11-27-tas-physics-prediction, 4.3).
	u32						s_serial		= 0;
	// The virtual fakes of the grenade prediction (design 2026-12-08-tas-grenade-prediction, N5): one per grenade whose pin
	// pull ended in the frozen world or whose real fake a live part left in the hand (adopted), until its throw takes it.
	xr_vector<STasEdNadeFake>	s_nade_fakes;
	// The actor's held grenade items (design 2026-12-11-tas-cnpp-pipe-climb, A3): read at the freeze, their clock read at the
	// first frozen scheduler phase (with the adoption of the real fakes), then modelled tick by tick.
	xr_vector<STasEdNadeItem>	s_nade_items;
	// The held items' flags as the true run's scheduler pass reads them (act, proc, hud): latched each frozen frame before
	// ProcessGameEvents (TasEdPhysNadeItemsLatch), so that phase S prints them as live's shedule_Update does on a frame whose
	// events move an item into or out of the slot after the pass. Print only; valid for s_nade_latch_tick; not in checkpoints.
	struct SNadeItemLatch		{ u16 id; bool act; bool proc; bool hud; };
	xr_vector<SNadeItemLatch>	s_nade_latch;
	u32						s_nade_latch_tick	= u32(-1);
	// The freeze's real fakes are adopted at the first frozen scheduler phase (N5); captured with the fakes, so that a restore
	// of the freeze's own checkpoint adopts again.
	bool					s_adopt_pending	= false;
	// The tick whose once-per-tick scheduler-phase work (adoption, the fakes' registration, the fuse windows) has run;
	// u32(-1) for none (a restore and a reset clear it, so that a re-run of the tick runs it again).
	u32						s_phase_tick	= u32(-1);
	// A grenade ghost that has not exploded is ended (and nadeskip raised) this long after its destroy time (never expected).
	const u32				c_nade_overdue_ms	= 2000;
	// The actor's speed above which an adopted real fake's place and phase count as moved by the live part's pace (N5, review
	// round 3). Fixer round 2: a character standing still reads up to 0.0010 m/s (the vertical contact jitter; G3b's standing
	// hold adopted at speed=0.0010), so the bound lies well above that and well below a walk.
	const float				c_nade_adopt_speed	= 0.05f;
	// The grenade ghosts whose shell rested (was disabled) when their explosion disabled it: their explosion sample keeps the
	// Asleep flag as the switch-0 flight's does (fixer round 2). Filled by nade_explode, read and emptied by the tick's end
	// (the explosion and its sample share the tick: no checkpoint lies between them).
	xr_vector<u32>			s_nade_rested;

	// The ticks from a frozen throw to its ghost's activation (design 4.3). The trace of the live activation, from the
	// throw to the shell's first step:
	//   tick T, CLevel::OnFrame -> IGame_Level::OnFrame (IGame_Level.cpp:147, Objects.Update) -> the item's
	//     CHudItem::UpdateCL (HudItem.cpp:248, m_pHUD->Update) -> CWeaponHUD::Update (WeaponHUD.cpp:159-170, the
	//     animation's end) -> CMissile::OnAnimationEnd (Missile.cpp:326-328) -> CMissile::Throw: u_EventSend of
	//     GE_OWNERSHIP_REJECT (Missile.cpp:555-560);
	//   still tick T: CGameObject::u_EventSend (GameObject.cpp:673-676) -> CLevel::Send (Level_network.cpp:234-245,
	//     the server is in this process) -> xrServer::OnMessage (xrServer.cpp:335-339) -> Process_event ->
	//     Process_event_reject (xrServer_process_event.cpp:115-118, xrServer_process_event_reject.cpp:42-47) ->
	//     SendBroadcast -> xrServer::SendTo_LL (xrServer.cpp:504-509) -> CLevel::OnMessage -> IPureClient::OnMessage
	//     (NET_Client.cpp:744-749): the packet waits in the client's queue;
	//   tick T + 1, CLevel::OnFrame: ClientReceive (Level.cpp:654, Level_network_messages.cpp:49-51) puts it in the
	//     game-event queue, ProcessGameEvents (Level.cpp:656, 587-589; the queue's time test is compiled out,
	//     NET_Queue.h:101-117) -> cl_Process_Event -> CMissile::OnEvent (Missile.cpp:576-590) -> H_SetParent(0)
	//     (xr_object.cpp:321) -> CMissile::OnH_B_Independent (Missile.cpp:176) -> CInventoryItemObject::
	//     OnH_B_Independent (inventory_item_object.cpp:79) -> CPhysicItem::OnH_B_Independent (physic_item.cpp:65) ->
	//     CBolt/CMissile::activate_physic_shell (Bolt.cpp:95-99, Missile.cpp:674-728): the shell is activated there,
	//     before the tick's objects update and its physics (CPHWorld::OnFrame runs after CLevel in Device.seqFrame,
	//     PHWorld.cpp:104, IGame_Level.cpp:115).
	// The offset is one tick, in the phase right after ProcessGameEvents. The live object's track then holds the
	// release point on the throw's sample and the two after it (the sample is taken at the frame's top, device.cpp:727,
	// before the object's UpdateCL; the first UpdateCL after the first step interpolates at m_frame_time 0, the
	// position before that step), which is the delay of 2 ticks measured for the point model (design 2026-11-27-tas-fire-zoom-prediction, 5.2).
	const u32				c_ghost_activate_ticks	= 1;

	// The baseline of the joinable shell the current collision meets (design 4.1): taken before CollideIntoGroup,
	// moved into the joined entry when it joins, dropped when nothing was written. NearCallback is not re-entered, so
	// one slot holds it.
	CPHObject*				s_pending_obj	= 0;
	xr_vector<u8>			s_pending_bytes;
	// The baselines taken right before an engine path other than a contact woke a sleeping joinable shell
	// (TasEdPhysBeforeWake, the activation shape's depth callback, PHMovementDynamicActivate.cpp): the join at the next
	// step's start (TasEdPhysJoinActivated) takes its baseline from here, so it holds the shell asleep and without the
	// force the callback added (Task 2 fix round 1). Emptied at the tick's end and by a restore.
	struct SPreWake { CPHObject* obj; xr_vector<u8> bytes; xr_vector<Fmatrix> xforms; };
	xr_vector<SPreWake>		s_prewake;
	bool					s_pending_prewake	= false;	// the pending baseline came from s_prewake
	xr_vector<Fmatrix>		s_pending_xforms;

	// The freeze-time collide order (design 4.2): each physics object's index in a walk of the spatial tree in q_box's
	// visit order, taken at the freeze; objects not indexed then (a ghost, an object registered later) come after every
	// indexed one, the ghosts by serial, the others in the order the sort first met them.
	xr_map<ISpatial*, u32>	s_keys;
	xr_map<ISpatial*, u32>	s_seen;
	u32						s_seen_count	= 0;
	struct SSortKey { u32 tier; u32 key; ISpatial* s; };
	xr_vector<SSortKey>		s_sort;
	bool sort_key_less(const SSortKey& a, const SSortKey& b) { return a.tier != b.tier ? a.tier < b.tier : a.key < b.key; }

	// The active scheme of every object with a script binder and a physics shell, read at the freeze (design 4.5 step
	// 2), for the scripted rule of design 4.1.
	struct SScheme { u16 id; char scheme[32]; };
	xr_vector<SScheme>		s_schemes;
	// The live-part projectiles that left the set at their destroy time: they never join again (design 4.1).
	xr_vector<u16>			s_never;
	// The actor's grenades a live part threw that had not exploded at the freeze, awake or asleep (design
	// 2026-12-08-tas-grenade-prediction, N12 nadeskip): live each explodes at its destroy time, the frozen world has no
	// flight for it. Only an awake one joins (step 3), so a resting one is listed here; read at the freeze, per freeze.
	struct SLiveNade { u16 id; u32 destroy_time; };
	xr_vector<SLiveNade>	s_live_nades;
	// The awake objects the step-start scan found not joinable (TasEdPhysJoinActivated), so that it tests each once per
	// freeze; nothing is destroyed in a frozen world, so the pointers stay valid until the next freeze (a predicted drop
	// destroys no object either, design 2026-12-05-tas-drop-prediction D6, and its parked shell is never listed here;
	// a shell taken in a frozen tick leaves the list, TasEdPhysForget).
	xr_vector<CPHObject*>	s_awake_foreign;
	// The objects whose foreign contact was logged in this freeze (TasEdPhysLogForeign).
	xr_vector<u16>			s_foreign_logged;
	// The ghost a teardown deactivates without a touch step (design 4.3): it collides with nothing meanwhile.
	CPHObject*				s_teardown		= 0;
	// The ghosts that had a contact in the last tick, for the log line of a contact's first tick only (test evidence;
	// no state of the prediction).
	xr_vector<u32>			s_contact_prev;
	// How the next TasEdPhysJoin joins (tased::EJoinPath, design 2026-12-01-tas-corpse-ragdoll-prediction, 6) and, for a
	// contact join, the joining side whose notice flags it takes; set by each caller around its call.
	int						s_join_path		= tased::eJoinActivated;
	CPHObject*				s_join_by		= 0;
	// The foreign contacts of not-eligible joined objects logged in this freeze ("by=settling", design 4.3), keyed by the
	// foreign object's id and the joined object's id, apart from s_foreign_logged so that a later actor line for the
	// same foreign object is not hidden.
	xr_vector<std::pair<u16, u16> >	s_settling_logged;
	// The per-tick cost of the joined dead ragdolls (design 2026-12-01-tas-corpse-ragdoll-prediction, 11; R3), logging
	// only (no state of the prediction): the frozen ticks' physics step time, summed apart for the ticks that began with
	// at least one joined ragdoll awake and for the others, the awake ragdolls summed over the first kind, and the glue's
	// own time (the ramp update and the bone refresh). Counted since the freeze; printed by the dump and at the reset.
	struct SRagdollCost { u32 awake_ticks; u32 awake_ragdolls; double awake_us; u32 quiet_ticks; double quiet_us; double glue_us; };
	SRagdollCost			s_cost;
	LARGE_INTEGER			s_cost_step_begin;
	u32						s_cost_step_awake	= 0;	// the joined ragdolls awake when the tick's steps began

	double cost_us_since(const LARGE_INTEGER& from)
	{
		LARGE_INTEGER now, freq;
		QueryPerformanceCounter		(&now);
		QueryPerformanceFrequency	(&freq);
		return double(now.QuadPart - from.QuadPart) * 1000000.0 / double(freq.QuadPart);
	}

	void cost_log(const char* when)
	{
		if (!s_cost.awake_ticks && !s_cost.quiet_ticks)
			return;
		const double awake		= s_cost.awake_ticks ? s_cost.awake_us / s_cost.awake_ticks : 0.0;
		const double quiet		= s_cost.quiet_ticks ? s_cost.quiet_us / s_cost.quiet_ticks : 0.0;
		const double per		= s_cost.awake_ragdolls && s_cost.awake_ticks ? (awake - quiet) * s_cost.awake_ticks / s_cost.awake_ragdolls : 0.0;
		const u32 ticks			= s_cost.awake_ticks + s_cost.quiet_ticks;
		Msg						("[tas_editor] phys cost when=%s awake_ticks=%u awake_ragdoll_ticks=%u step_us_awake=%.1f quiet_ticks=%u step_us_quiet=%.1f per_ragdoll_tick_us=%.1f glue_us_per_tick=%.2f",
								 when, s_cost.awake_ticks, s_cost.awake_ragdolls, awake, s_cost.quiet_ticks, quiet, per, ticks ? s_cost.glue_us / ticks : 0.0);
	}

	CPHObject* shell_ph(CPhysicsShell* shell)
	{
		CPHShell* ph					= shell ? dynamic_cast<CPHShell*>(shell) : 0;
		return ph;
	}

	CPhysicsShellHolder* shell_ref(CPHShell* shell)
	{
		CPhysicsElement* root			= shell && shell->get_ElementsNumber() ? shell->get_ElementByStoreOrder(0) : 0;
		return root ? root->PhysicsRefObject() : 0;
	}

	// The element transforms of a shell in store order, from the bodies (design 4.1's moved test reads them).
	void element_xforms(CPhysicsShell& shell, xr_vector<Fmatrix>& out)
	{
		out.clear						();
		if (!shell.isActive())
			return;
		const u16 count					= shell.get_ElementsNumber();
		for (u16 i = 0; i < count; ++i)
		{
			Fmatrix						m;
			shell.get_ElementByStoreOrder(i)->GetGlobalTransformDynamic(&m);
			out.push_back				(m);
		}
	}

	// FuseTicks of core/TasEdProjectile.inl (the .inl defines functions the session's unit already has): the ticks from
	// the throw's sample to its fuse end, ceil(fuse_ms / tick_ms), the quotient lowered by a thousandth first.
	u32 fuse_ticks(u32 fuse_ms, float tick_ms)
	{
		if (tick_ms <= 0.f)
			return 0;
		const float q					= (float)fuse_ms / tick_ms - 1e-3f;
		return q <= 0.f ? 0u : (u32)ceilf(q);
	}

	bool id_listed(const xr_vector<u16>& list, u16 id)
	{
		return std::find(list.begin(), list.end(), id) != list.end();
	}

	// A projectile a live part threw: a real missile with no parent whose destroy time the reject set (design 4.1).
	bool live_projectile(CPhysicsShellHolder* ref, u32* destroy_time)
	{
		CMissile* missile				= ref ? smart_cast<CMissile*>(ref) : 0;
		if (!missile || missile->H_Parent() || missile->destroy_time() == 0xffffffff)
			return false;
		if (destroy_time)
			*destroy_time				= missile->destroy_time();
		return true;
	}

	STasEdGhost* ghost_of(CPHObject* obj)
	{
		if (!obj)
			return 0;
		for (u32 g = 0; g < (u32)s_ghosts.size(); ++g)
			if (s_ghosts[g].shell && shell_ph(s_ghosts[g].shell) == obj)
				return &s_ghosts[g];
		return 0;
	}

	CGameObject* object_by_id(u16 id)
	{
		return g_pGameLevel ? smart_cast<CGameObject*>(Level().Objects.net_Find(id)) : 0;
	}

	// The ghost's contact flag of the tick (design 4.3, 6.1): an object contact callback of its own on the ghost's
	// shell, after CMissile::ExitContactCallback, which has already let the thrower's contacts pass through.
	void ghost_contact_callback(bool& do_colide, bool bo1, dContact& c, SGameMtl* /*material_1*/, SGameMtl* /*material_2*/)
	{
		if (!do_colide)
			return;
		dxGeomUserData* self			= bo1 ? retrieveGeomUserData(c.geom.g1) : retrieveGeomUserData(c.geom.g2);
		STasEdGhost* ghost				= self ? ghost_of(self->ph_object) : 0;
		if (ghost)
			ghost->contact_tick			= true;
	}

	// The class test of a dead body's ragdoll (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.1), without the
	// splitter part: the shell's reference object is a dead CEntityAlive that is not the actor, its character physics
	// support made the ragdoll (isDead: ActivateShell ran; a simplified-visual corpse stays esAlive and fails), the
	// entity's shell is this shell (the support's m_pPhysicsShell is a reference to it), in single player (multiplayer
	// ragdolls ignore dynamics). out: the support, NULL when the test fails.
	bool tas_dead_ragdoll(CPHShell* shell, CCharacterPhysicsSupport** out)
	{
		if (out)
			*out						= 0;
		CPhysicsShellHolder* ref		= shell_ref(shell);
		CEntityAlive* entity			= ref ? smart_cast<CEntityAlive*>(ref) : 0;
		if (!entity || entity->g_Alive() || smart_cast<CActor*>(ref) || !g_pGameLevel || !IsGameTypeSingle())
			return false;
		CCharacterPhysicsSupport* support	= entity->character_physics_support();
		if (!support || !support->isDead() || entity->PPhysicsShell() != static_cast<CPhysicsShell*>(shell))
			return false;
		if (out)
			*out						= support;
		return true;
	}

	// The class test of a joinable shell (design 2026-11-27-tas-physics-prediction, 4.1): its reference object is a
	// CPhysicObject (doors, gates, boxes, barrels without an explosive part), a CHangingLamp, an inventory item lying
	// in the world (no H_Parent) or a dead body's ragdoll (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.1), and
	// none of: a breakable object, an explosive, an artefact, any other entity (living ones), a car, a helicopter, a
	// custom zone, a shell whose splitter holder is not empty. A destroyable physics object (CDestroyablePhysicsObject,
	// P_DSTRBL) joins (ruling R4, amended 4.1); cars and helicopters, the other CPHDestroyable classes, stay out by their
	// class. A static geometry shell or a character is never a CPHShell, so it never passes.
	bool tas_phys_joinable(CPHObject* obj)
	{
		CPHShell* shell					= obj ? dynamic_cast<CPHShell*>(obj) : 0;
		if (!shell)
			return false;
		CPhysicsElement* root			= shell->get_ElementsNumber() ? shell->get_ElementByStoreOrder(0) : 0;
		CPhysicsShellHolder* ref		= root ? root->PhysicsRefObject() : 0;
		if (!ref)
			return false;
		if (ref->CLS_ID == CLSID_OBJECT_BREAKABLE || smart_cast<CBreakableObject*>(ref))
			return false;
		const bool ragdoll				= tas_dead_ragdoll(shell, 0);
		if (dynamic_cast<CExplosive*>(ref) || smart_cast<CArtefact*>(ref) || (smart_cast<CEntityAlive*>(ref) && !ragdoll)
			|| smart_cast<CCar*>(ref) || smart_cast<CHelicopter*>(ref) || smart_cast<CCustomZone*>(ref))
			return false;
		CPHShellSplitterHolder* splitter	= shell->SplitterHolder();
		if (splitter && !splitter->isEmpty())
			return false;
		if (ragdoll || smart_cast<CPhysicObject*>(ref) || smart_cast<CHangingLamp*>(ref))
			return true;
		return dynamic_cast<CInventoryItem*>(ref) && !ref->H_Parent();
	}

	STasEdJoined* joined_of(CPHObject* obj)
	{
		if (!obj)
			return 0;
		for (u32 j = 0; j < (u32)s_joined.size(); ++j)
			if (s_joined[j].ph == obj)
				return &s_joined[j];
		return 0;
	}

	// Whether a shell joins when a simulated object meets it (design 2026-11-27-tas-physics-prediction, 4.1): the
	// joinable class test, or a projectile a live part threw (the class test leaves a grenade out as an explosive; the
	// design simulates it until its destroy time all the same, its explosion is not simulated), and never a projectile
	// that left the set. Never a parked drop (design 2026-12-05-tas-drop-prediction, D3: an item the prediction dropped
	// is never joined, baselined or tracked; this one test covers TasEdPhysJoinActivated, TasEdPhysBeforeWake,
	// TasEdPhysClassify and TasEdPhysFreezeBegin's steps 3 and 4).
	bool can_join(CPHObject* obj)
	{
		CPHShell* shell					= obj ? dynamic_cast<CPHShell*>(obj) : 0;
		CPhysicsShellHolder* ref		= shell_ref(shell);
		if (!ref || id_listed(s_never, ref->ID()) || TasFrozenIsParkedDrop(ref))
			return false;
		return tas_phys_joinable(obj) || live_projectile(ref, 0);
	}

	// A scheme the frozen world does not reproduce (design 4.1): anything but none, ph_idle and ph_door.
	bool scheme_scripted(u16 id)
	{
		for (u32 i = 0; i < (u32)s_schemes.size(); ++i)
		{
			if (s_schemes[i].id != id)
				continue;
			const char* scheme			= s_schemes[i].scheme;
			return scheme[0] && xr_strcmp(scheme, "ph_idle") && xr_strcmp(scheme, "ph_door");
		}
		return false;
	}

	// The Lua door reader (design 4.5), compiled once per Lua state and kept in the registry under this key (a new
	// state, after a load, has no such key and compiles it anew). It returns, for an object id: whether the object
	// has a script binder, the binder's initialized and loaded, db.storage[id].active_scheme ("" for none), and for
	// ph_door whether its storage holds an action, that action's block and low_limits (the action instance is a key
	// of db.storage[id].ph_door.actions, xr_logic.script subscribe_action_for_events) and the scheme's no_force.
	const char* const	c_door_reader_key	= "tased_door_reader";
	const char* const	c_door_reader		=
		"return function(id)\n"
		"  local o = level.object_by_id(id)\n"
		"  local b = o and o:binded_object()\n"
		"  local st = db.storage[id]\n"
		"  local scheme = st and st.active_scheme\n"
		"  local has, block, low, nf = false, false, 0, false\n"
		"  if scheme == 'ph_door' and st.ph_door then\n"
		"    nf = st.ph_door.no_force == true\n"
		"    if st.ph_door.actions then\n"
		"      for a in pairs(st.ph_door.actions) do\n"
		"        has = true\n"
		"        block = a.block == true\n"
		"        low = tonumber(a.low_limits) or 0\n"
		"        break\n"
		"      end\n"
		"    end\n"
		"  end\n"
		"  return b ~= nil, b ~= nil and b.initialized == true, b ~= nil and b.loaded == true, scheme and tostring(scheme) or '', has, block, low, nf\n"
		"end\n";
	bool				s_lua_error_logged	= false;

	void lua_error_once(lua_State* L, const char* where)
	{
		if (s_lua_error_logged)
			return;
		s_lua_error_logged				= true;
		const char* text				= lua_isstring(L, -1) ? lua_tostring(L, -1) : "(no message)";
		Msg								("%s phys error: the Lua door reader failed (%s): %s", c_log_prefix, where, text ? text : "(no message)");
	}

	const char* joint_type_name(CPhysicsJoint* joint)
	{
		switch (joint->eType)
		{
		case CPhysicsJoint::ball:			return "ball";
		case CPhysicsJoint::hinge:			return "hinge";
		case CPhysicsJoint::hinge2:			return "hinge2";
		case CPhysicsJoint::full_control:	return "full_control";
		case CPhysicsJoint::slider:			return "slider";
		default:							return "welding";
		}
	}

	// ODE's own motor values of a joint's axis 0 (ruling R6 of the orchestrator, design 2026-11-27-tas-physics-prediction,
	// appendix): dParamFMax and dParamVel as the ODE joint holds them, which need not be the values CPHJoint stores
	// (CPHJoint::CreateSlider applies no stored motor, PHJoint.cpp:203-260; CreateHinge does, PHJoint.cpp:118-121).
	// FALSE when the joint has no ODE joint (inactive) or no motor axis (a ball).
	bool joint_ode_motor(CPhysicsJoint* joint, float& force, float& vel)
	{
		CPHJoint* ph_joint				= dynamic_cast<CPHJoint*>(joint);
		if (!ph_joint || !joint->bActive)
			return false;
		dJointID main					= ph_joint->GetDJoint();
		dJointID motor					= ph_joint->GetDJoint1();
		switch (joint->eType)
		{
		case CPhysicsJoint::hinge:
			if (!main)		return false;
			force						= dJointGetHingeParam(main, dParamFMax);
			vel							= dJointGetHingeParam(main, dParamVel);
			return true;
		case CPhysicsJoint::hinge2:
			if (!main)		return false;
			force						= dJointGetHinge2Param(main, dParamFMax);
			vel							= dJointGetHinge2Param(main, dParamVel);
			return true;
		case CPhysicsJoint::slider:
			if (!main)		return false;
			force						= dJointGetSliderParam(main, dParamFMax);
			vel							= dJointGetSliderParam(main, dParamVel);
			return true;
		case CPhysicsJoint::full_control:
			if (!motor)		return false;
			force						= dJointGetAMotorParam(motor, dParamFMax);
			vel							= dJointGetAMotorParam(motor, dParamVel);
			return true;
		default:
			return false;
		}
	}

	u32 float_bits(float f)
	{
		u32 bits;
		CopyMemory						(&bits, &f, sizeof(bits));
		return bits;
	}

	// One bone of a ragdoll's visual for the dump: its mTransform as the hexadecimal bits of the 12 floats (a re-run
	// compares them bit for bit, design 2026-12-01-tas-corpse-ragdoll-prediction, 10.2 step 3).
	void dump_bone(CGameObject* object, CKinematics* kinematics, u16 bone)
	{
		if (!kinematics || bone >= kinematics->LL_BoneCount())
			return;
		const Fmatrix& m				= kinematics->LL_GetTransform(bone);
		Msg								("%s phys bones id=%u bone=%s xform=%08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X", c_log_prefix, (u32)object->ID(),
										 kinematics->LL_BoneName_dbg(bone), float_bits(m.i.x), float_bits(m.i.y), float_bits(m.i.z), float_bits(m.j.x), float_bits(m.j.y),
										 float_bits(m.j.z), float_bits(m.k.x), float_bits(m.k.y), float_bits(m.k.z), float_bits(m.c.x), float_bits(m.c.y), float_bits(m.c.z));
	}

	// A dead ragdoll's ramp and processing state (design 2026-12-01-tas-corpse-ragdoll-prediction, 8): resist by the
	// ramp's formula from the remaining time; skin_mu "-" until the first update wrote it; processing the object's
	// processing_enabled(); shell_hold the shell's m_active_count; extra_hold 1 when the shell is asleep with its count 0
	// and processing on (something else holds the object's processing); the glue's flags "-" when it is not joined. Then
	// the root bone and two limb bones (phys bones lines).
	void dump_ragdoll(CGameObject* object, CPHShell* shell, CCharacterPhysicsSupport& support, CKinematics* kinematics)
	{
		STasEdRagdollRamp				ramp;
		tased::SStateAccess::RampRead	(support, ramp);
		bool wounded					= false;
		const float resist				= tased::SStateAccess::RagdollResist(support, wounded);
		const int hold					= tased::SStateAccess::ShellActiveCount(*shell);
		const bool processing			= object->processing_enabled();
		const bool pred_set				= ramp.pred_time != 0.f;
		const bool extra_hold			= !static_cast<CPHObject*>(shell)->is_active() && hold == 0 && processing;
		string32						skin_mu;
		if (pred_set)
			sprintf_s					(skin_mu, sizeof(skin_mu), "%.4f", ramp.skin_friction);
		else
			strcpy_s					(skin_mu, sizeof(skin_mu), "-");
		const STasEdJoined* j			= joined_of(shell);
		Msg								("%s phys ragdoll id=%u resist=%.4f skin_mu=%s skel_remain=%.4f skin_remain=%.4f skin_remain_wound=%.4f wounded=%d pred_set=%d pred_ms=%u processing=%d "
										 "shell_hold=%d extra_hold=%d proc=%s influenced=%s legacy=%s touched=%s", c_log_prefix, (u32)object->ID(), resist, skin_mu, ramp.skel_remain,
										 ramp.skin_remain, ramp.skin_remain_wound, wounded ? 1 : 0, pred_set ? 1 : 0, ramp.pred_ms, processing ? 1 : 0, hold, extra_hold ? 1 : 0,
										 j ? (j->proc ? "1" : "0") : "-", j ? (j->influenced ? "1" : "0") : "-", j ? (j->legacy ? "1" : "0") : "-",
										 j ? (j->touched_settling ? "1" : "0") : "-");
		// The whole shell state as the savestate captures it (its fnv hash: the fields the dump lines do not print, the
		// velocities among them), the pick box, and the fnv hashes of every bone's transform and of the bones without a
		// physics callback (no shape, or a rigid joint: they take the animated local transform, PHShell.cpp:1100-1110).
		xr_vector<u8>					state;
		tased::StateCaptureShell		(*shell, state);
		u32 state_hash					= 2166136261u;
		for (u32 k = 0; k < (u32)state.size(); ++k)
			state_hash					= (state_hash ^ state[k]) * 16777619u;
		u32 bones_hash					= 2166136261u;
		u32 anim_hash					= 2166136261u;
		u32 anim_count					= 0;
		if (kinematics)
		{
			for (u16 b = 0; b < kinematics->LL_BoneCount(); ++b)
			{
				const Fmatrix& m		= kinematics->LL_GetTransform(b);
				const u8* bytes			= (const u8*)&m;
				const bool anim			= !kinematics->LL_GetBoneInstance(b).Callback;
				for (u32 k = 0; k < sizeof(Fmatrix); ++k)
				{
					bones_hash			= (bones_hash ^ bytes[k]) * 16777619u;
					if (anim)
						anim_hash		= (anim_hash ^ bytes[k]) * 16777619u;
				}
				if (anim)
					++anim_count;
			}
		}
		STasEdPickBox					pick;
		TasEdPhysPickRead				(object->ID(), pick);
		Msg								("%s phys ragdoll_state id=%u state=%08X bones=%08X anim_bones=%08X anim_count=%u pick_sphere=%.4f %.4f %.4f %.4f", c_log_prefix, (u32)object->ID(),
										 state_hash, bones_hash, anim_hash, anim_count, pick.bv_sphere.P.x, pick.bv_sphere.P.y, pick.bv_sphere.P.z, pick.bv_sphere.R);
		if (!kinematics)
			return;
		dump_bone						(object, kinematics, kinematics->LL_GetBoneRoot());
		dump_bone						(object, kinematics, kinematics->LL_BoneID("bip01_l_hand"));
		dump_bone						(object, kinematics, kinematics->LL_BoneID("bip01_r_foot"));
		// Two bones without an element of their own (a finger: no shape; the neck), for the check of design 11.
		dump_bone						(object, kinematics, kinematics->LL_BoneID("bip01_l_finger1"));
		dump_bone						(object, kinematics, kinematics->LL_BoneID("bip01_neck"));
	}

	void dump_object(CGameObject* object, CPhysicsShell* shell)
	{
		CPHShell* ph_shell				= dynamic_cast<CPHShell*>(shell);
		CPHObject* ph					= ph_shell;
		string64						clsid;
		CLSID2TEXT						(object->CLS_ID, clsid);
		const Fvector& p				= object->Position();
		// cbits: the shell's collide class bits (0x20 cbNCClassCharacter, set when a single-player ragdoll falls asleep;
		// 0x100 cbClassRagDoll; design 2026-12-01-tas-corpse-ragdoll-prediction, 8), appended at the line's end.
		Msg								("%s phys id=%u name=%s class=%s active=%d sim=%d joinable=%d pos=%.4f %.4f %.4f cbits=0x%x", c_log_prefix, (u32)object->ID(), *object->cName(), clsid,
										 ph && ph->is_active() ? 1 : 0, TasEdPhysSimulates(ph) ? 1 : 0, tas_phys_joinable(ph) ? 1 : 0, p.x, p.y, p.z,
										 ph ? (u32)ph->collide_class_bits().get() : 0u);
		CKinematics* kinematics			= smart_cast<CKinematics*>(object->Visual());
		const u16 joints				= shell->get_JointsNumber();
		for (u16 j = 0; j < joints; ++j)
		{
			CPhysicsJoint* joint		= shell->get_JointByStoreOrder(j);
			if (!joint)
				continue;
			const u16 bone				= joint->BoneID();
			LPCSTR bone_name			= kinematics && bone < kinematics->LL_BoneCount() ? kinematics->LL_BoneName_dbg(bone) : "?";
			const u16 axes				= joint->GetAxesNumber();
			// The CPHJoint axis 0 values. A ball has no axis of its own (its limits index axis -1), and an inactive
			// joint has no ODE joint to read an angle from.
			string64 angle, lo, hi, force, vel;
			strcpy_s(angle, sizeof(angle), "-"); strcpy_s(lo, sizeof(lo), "-"); strcpy_s(hi, sizeof(hi), "-"); strcpy_s(force, sizeof(force), "-"); strcpy_s(vel, sizeof(vel), "-");
			if (joint->bActive && joint->eType != CPhysicsJoint::ball)
				sprintf_s				(angle, sizeof(angle), "%.4f", joint->GetAxisAngle(0));
			if (axes > 0 && joint->eType != CPhysicsJoint::ball)
			{
				float l = 0.f, h = 0.f, f = 0.f, v = 0.f;
				joint->GetLimits		(l, h, 0);
				joint->GetMaxForceAndVelocity(f, v, 0);
				sprintf_s(lo, sizeof(lo), "%.4f", l); sprintf_s(hi, sizeof(hi), "%.4f", h); sprintf_s(force, sizeof(force), "%.4f", f); sprintf_s(vel, sizeof(vel), "%.4f", v);
			}
			string64 ode_force, ode_vel;
			strcpy_s(ode_force, sizeof(ode_force), "-"); strcpy_s(ode_vel, sizeof(ode_vel), "-");
			float of = 0.f, ov = 0.f;
			if (joint_ode_motor(joint, of, ov))
			{
				sprintf_s(ode_force, sizeof(ode_force), "%.4f", of); sprintf_s(ode_vel, sizeof(ode_vel), "%.4f", ov);
			}
			Msg							("%s phys joint id=%u bone=%s type=%s axes=%u angle=%s lo=%s hi=%s force=%s vel=%s ode_force=%s ode_vel=%s", c_log_prefix, (u32)object->ID(),
										 bone_name ? bone_name : "?", joint_type_name(joint), (u32)axes, angle, lo, hi, force, vel, ode_force, ode_vel);
		}
		CCharacterPhysicsSupport* support	= 0;
		if (ph_shell && tas_dead_ragdoll(ph_shell, &support))
			dump_ragdoll				(object, ph_shell, *support, kinematics);
		if (!static_cast<CScriptBinder*>(object)->object())
			return;
		STasEdDoorLua					lua;
		if (!TasEdPhysReadDoorLua(object, lua))
		{
			Msg							("%s phys lua id=%u error", c_log_prefix, (u32)object->ID());
			return;
		}
		string64						low;
		if (lua.has_action)
			sprintf_s					(low, sizeof(low), "%.4f", lua.low_limits);
		else
			strcpy_s(low, sizeof(low), "-");
		const bool door					= 0 == xr_strcmp(lua.scheme, "ph_door");
		Msg								("%s phys lua id=%u initialized=%d loaded=%d scheme=%s block=%s low=%s no_force=%s", c_log_prefix, (u32)object->ID(),
										 lua.initialized ? 1 : 0, lua.loaded ? 1 : 0, lua.scheme[0] ? lua.scheme : "-",
										 lua.has_action ? (lua.block ? "1" : "0") : "-", low, door ? (lua.no_force ? "1" : "0") : "-");
	}
}

// A shell destroyed in a frozen tick (CPhysicsShellHolder::deactivate_physics_shell; plan 2026-12-03-tas-loot-live-vs-true A2:
// the frozen loot takes items whose drop made a shell) leaves every list of the glue that keeps CPHObject pointers. The
// item shells of the loot live inside one tick's events and never join; this keeps a pointer from dangling if one did.
// A predicted drop's parked shell (design 2026-12-05-tas-drop-prediction, D3) is in none of the lists; its take ends the
// park in the same call site (TasFrozenDropUnpark).
void TasEdPhysForget(CPHObject* obj)
{
	if (!obj)
		return;
	for (u32 j = 0; j < (u32)s_joined.size();)
	{
		if (s_joined[j].ph == obj)
			s_joined.erase			(s_joined.begin() + j);
		else
			++j;
	}
	s_awake_foreign.erase			(std::remove(s_awake_foreign.begin(), s_awake_foreign.end(), obj), s_awake_foreign.end());
	for (u32 i = 0; i < (u32)s_prewake.size();)
	{
		if (s_prewake[i].obj == obj)
			s_prewake.erase			(s_prewake.begin() + i);
		else
			++i;
	}
	if (s_pending_obj == obj)
	{
		s_pending_obj				= 0;
		s_pending_bytes.clear		();
		s_pending_xforms.clear		();
	}
	ISpatial* s						= obj;
	s_keys.erase					(s);
	s_seen.erase					(s);
}

bool TasEdPhysSimulates(CPHObject* obj)
{
	// The simulated set (design 2026-11-27-tas-physics-prediction, 4.1): the actor's character while the world is frozen,
	// a ghost shell or a joined shell. A short linear search; no member is added to CPHObject (its size is asserted by the
	// savestate).
	if (!obj)
		return false;
	if (g_tas_world_frozen && obj == TasEdWorldActorObject())
		return true;
	for (u32 j = 0; j < (u32)s_joined.size(); ++j)
		if (s_joined[j].ph == obj)
			return true;
	return ghost_of(obj) != 0;
}

int TasEdPhysClassify(CPHObject* obj)
{
	// What a simulated object meets (design 4.2): simulated, a character, a static shell, a joinable shell, or any other
	// shell. The order of the tests is NearCallback's of before (character, static, shell).
	if (TasEdPhysSimulates(obj))
		return eTasPhysSimulated;
	if (obj->CastType() == CPHObject::tpCharacter)
		return eTasPhysForeignCharacter;
	if (dynamic_cast<CPHStaticGeomShell*>(obj))
		return eTasPhysStatic;
	if (can_join(obj))
		return eTasPhysJoinable;
	return eTasPhysForeignShell;
}

void TasEdPhysTakeBaseline(CPHObject* obj)
{
	// The baseline is the state before anything of the step writes the shell (design 4.1): taken before the near
	// callback and CollideIntoGroup that meet it, once per meeting (a second simulated object meeting it in the same tick
	// finds it joined, or dropped with nothing written).
	if (!obj || obj == s_pending_obj || TasEdPhysSimulates(obj))
		return;
	CPHShell* shell					= dynamic_cast<CPHShell*>(obj);
	if (!shell)
		return;
	s_pending_obj					= obj;
	s_pending_prewake				= false;
	for (u32 i = 0; i < (u32)s_prewake.size(); ++i)
		if (s_prewake[i].obj == obj)
		{
			s_pending_bytes.swap	(s_prewake[i].bytes);
			s_pending_xforms.swap	(s_prewake[i].xforms);
			s_prewake.erase			(s_prewake.begin() + i);
			s_pending_prewake		= true;
			return;
		}
	TasEdPhysCaptureShell			(*shell, s_pending_bytes);
	element_xforms					(*shell, s_pending_xforms);
}

void TasEdPhysBeforeWake(CPhysicsShellHolder* ref)
{
	// The activation shape's depth callback (PHMovementDynamicActivate.cpp) adds a force to a shell and enables it, an
	// engine path other than a contact of the step: a sleeping joinable shell keeps the state from before that as its
	// baseline (design 4.1: the baseline is taken before anything writes the shell). Once per shell until it joins.
	if (!g_tas_world_frozen || !ref)
		return;
	CPHShell* shell					= dynamic_cast<CPHShell*>(ref->PPhysicsShell());
	CPHObject* obj					= shell;
	if (!obj || obj->is_active() || TasEdPhysSimulates(obj) || !shell->isActive() || !can_join(obj))
		return;
	for (u32 i = 0; i < (u32)s_prewake.size(); ++i)
		if (s_prewake[i].obj == obj)
			return;
	s_prewake.push_back				(SPreWake());
	s_prewake.back().obj			= obj;
	TasEdPhysCaptureShell			(*shell, s_prewake.back().bytes);
	element_xforms					(*shell, s_prewake.back().xforms);
}

void TasEdPhysDropBaseline(CPHObject* obj)
{
	if (obj && obj == s_pending_obj)
	{
		s_pending_obj				= 0;
		s_pending_bytes.clear		();
		s_pending_xforms.clear		();
	}
}

void TasEdPhysJoin(CPHObject* obj)
{
	// Into the set with its baseline (design 4.1). No spatial query here: the caller may be iterating ph_world->r_spatial
	// (CPHObject::CollideDynamics).
	if (!obj)
		return;
	if (TasEdPhysSimulates(obj))
	{
		TasEdPhysDropBaseline		(obj);
		return;
	}
	CPHShell* shell					= dynamic_cast<CPHShell*>(obj);
	CPhysicsShellHolder* ref		= shell_ref(shell);
	if (!shell || !ref)
	{
		TasEdPhysDropBaseline		(obj);
		return;
	}
	if (s_pending_obj != obj)
		TasEdPhysTakeBaseline		(obj);
	// The joining side's notice flags for a contact join (design 2026-12-01-tas-corpse-ragdoll-prediction, 6), read before
	// the push may move s_joined.
	bool joiner_influenced			= false;
	bool joiner_legacy				= false;
	if (s_join_path == tased::eJoinContact && s_join_by)
	{
		const STasEdJoined* joiner	= joined_of(s_join_by);
		joiner_influenced			= joiner ? joiner->influenced : true;	// the actor's character or a ghost
		joiner_legacy				= joiner ? joiner->legacy : false;
	}
	s_joined.push_back				(STasEdJoined());
	STasEdJoined& j					= s_joined.back();
	j.id							= ref->ID();
	j.ph							= obj;
	j.shell							= shell;
	j.moved							= false;
	// A dead body's ragdoll keeps its binder and whatever scheme its storage held, but no scheme drives a ragdoll's shell
	// (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.1).
	j.ragdoll						= tas_dead_ragdoll(shell, 0);
	j.scripted						= !j.ragdoll && scheme_scripted(j.id);
	j.destroy_time					= 0;
	j.live_projectile				= live_projectile(ref, &j.destroy_time);
	j.woken							= false;
	j.join_tick						= s_tick;
	j.baseline.swap					(s_pending_bytes);
	j.base_xforms.swap				(s_pending_xforms);
	s_pending_obj					= 0;
	s_pending_bytes.clear			();
	s_pending_xforms.clear			();
	const tased::SJoinFlags flags	= tased::JoinFlags(s_join_path, joiner_influenced, joiner_legacy, j.ragdoll, j.live_projectile);
	j.influenced					= flags.influenced;
	j.legacy						= flags.legacy;
	j.touched_settling				= false;
	j.touch_xforms.clear			();
	// The processing gate (design 4.2): live runs the corpse's UpdateCL in the next tick while its shell is awake; an
	// asleep corpse joined at the freeze still has its last update pending.
	j.proc							= j.ragdoll && (s_join_path == tased::eJoinFreezeAsleep || obj->is_active());
	ZeroMemory						(&j.base_ramp, sizeof(j.base_ramp));
	ZeroMemory						(&j.base_pick, sizeof(j.base_pick));
	if (j.ragdoll)
	{
		TasEdPhysRampRead			(j.id, j.base_ramp);
		TasEdPhysPickRead			(j.id, j.base_pick);
	}
	// A joined object whose active scheme the frozen world does not run reacts live in ways the prediction lacks: the
	// unvouching bit 0 names it at the join (design 4.1), when it is notice-eligible; else it is held back until the
	// object becomes influenced (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.1, 6).
	if (j.scripted && (j.influenced || j.legacy))
		TasEdWorldNotice			(eNoticeShellContact, *ref->cName());
	// An object a predicted grenade's blast found loose and unjoined (design 2026-12-08-tas-grenade-prediction, N9): live the
	// blast moved it, so the run's touch is not predicted (nadepush).
	TasEdBlastJoined				(j.id, *ref->cName());
	Msg								("%s phys join id=%u name=%s tick=%u active=%d scripted=%d live_projectile=%d ragdoll=%d influenced=%d legacy=%d proc=%d", c_log_prefix,
									 (u32)j.id, *ref->cName(), s_tick, obj->is_active() ? 1 : 0, j.scripted ? 1 : 0, j.live_projectile ? 1 : 0, j.ragdoll ? 1 : 0,
									 j.influenced ? 1 : 0, j.legacy ? 1 : 0, j.proc ? 1 : 0);
}

void TasEdPhysJoinByContact(CPHObject* by, CPHObject* obj, bool was_active)
{
	// NearCallback's joinable branch (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.3): the join takes the joiner's
	// notice flags, then the contact goes through the notice rule.
	s_join_path						= tased::eJoinContact;
	s_join_by						= by;
	TasEdPhysJoin					(obj);
	s_join_path						= tased::eJoinActivated;
	s_join_by						= 0;
	TasEdPhysContact				(by, obj, was_active);
}

namespace
{
	const char* side_name(CPHObject* obj)
	{
		return obj == TasEdWorldActorObject() ? "actor" : (ghost_of(obj) ? "ghost" : "joined");
	}

	// Whether a simulated side passes influence (design 6): the actor's character and a ghost always, a joined entry when
	// it is influenced.
	bool side_influenced(CPHObject* obj)
	{
		if (!obj)
			return false;
		if (obj == TasEdWorldActorObject() || ghost_of(obj))
			return true;
		const STasEdJoined* j		= joined_of(obj);
		return j && j->influenced;
	}

	// The notice rule for one joined side of a contact (core/TasEdPhysRule.h PhysTouchRule).
	void touch_entry(STasEdJoined& j, bool awake_before, bool other_influenced, CPHObject* other)
	{
		const tased::STouchResult r	= tased::PhysTouchRule(j.ragdoll, j.influenced, j.legacy, awake_before, j.scripted, other_influenced);
		if (!r.become_influenced)
			return;
		j.influenced				= true;
		if (r.take_touch_xforms)
			element_xforms			(*j.shell, j.touch_xforms);
		CGameObject* object			= object_by_id(j.id);
		const char* name			= object ? *object->cName() : "-";
		if (r.raise_scripted)
			TasEdWorldNotice		(eNoticeShellContact, name);
		if (r.raise_settling)
		{
			j.touched_settling		= true;
			TasEdWorldNotice		(eNoticeSettlingContact, name);
		}
		Msg							("%s phys influenced id=%u name=%s tick=%u by=%s settling=%d", c_log_prefix, (u32)j.id, name, s_tick, side_name(other),
									 r.raise_settling ? 1 : 0);
	}
}

void TasEdPhysContact(CPHObject* a, CPHObject* b, bool was_active_b)
{
	// A contact between two simulated objects (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.3, 6), symmetric: both
	// sides are judged by the influence the other had before the contact; the first side is colliding, so it was awake.
	if (!g_tas_world_frozen)
		return;
	STasEdJoined* ja				= joined_of(a);
	STasEdJoined* jb				= joined_of(b);
	if (!ja && !jb)
		return;
	const bool ia					= side_influenced(a);
	const bool ib					= side_influenced(b);
	if (jb)
		touch_entry					(*jb, was_active_b, ia, a);
	if (ja)
		touch_entry					(*ja, true, ib, b);
}

bool TasEdPhysNoticeEligible(CPHObject* obj)
{
	if (!obj || obj == TasEdWorldActorObject() || ghost_of(obj))
		return true;
	const STasEdJoined* j			= joined_of(obj);
	return !j || j->influenced || j->legacy;
}

void TasEdPhysForeignContact(u32 notice, CPhysicsShellHolder* other, CPHObject* by)
{
	// A foreign contact (design 4.2; 2026-12-01-tas-corpse-ragdoll-prediction, 4.3): today's sample notice and log line
	// when the simulated side is notice-eligible; else no notice and a "by=settling" line, once per (foreign, joined) pair.
	const u32 raised				= tased::ForeignNotice(TasEdPhysNoticeEligible(by), notice);
	if (raised)
	{
		TasEdWorldNotice			(raised, other ? *other->cName() : 0);
		TasEdPhysLogForeign			(raised, other, by);
		return;
	}
	const STasEdJoined* j			= joined_of(by);
	const std::pair<u16, u16> key	(other ? other->ID() : u16(-1), j ? j->id : u16(-1));
	if (std::find(s_settling_logged.begin(), s_settling_logged.end(), key) != s_settling_logged.end())
		return;
	s_settling_logged.push_back		(key);
	Msg								("%s phys foreign contact notices=%x id=%u name=%s by=settling tick=%u holder=%u", c_log_prefix, notice, (u32)key.first,
									 other ? *other->cName() : "-", s_tick, (u32)key.second);
}

void TasEdPhysJoinActivated(CPHObject* obj)
{
	// A shell that became active in a frozen tick by an engine path other than a contact (design 4.1: the real fake
	// missile of a live throw whose reject the first frozen tick handles; a shell an activation shape's depth callback
	// enabled, PHMovementDynamicActivate.cpp:78-91) joins at the next step's start, before anything of that step writes
	// it. Every joinable shell awake at the freeze has joined there, so a joinable shell awake here and not simulated
	// was woken since.
	if (!g_tas_world_frozen || !obj || TasEdPhysSimulates(obj))
		return;
	if (std::find(s_awake_foreign.begin(), s_awake_foreign.end(), obj) != s_awake_foreign.end())
		return;
	if (!can_join(obj))
	{
		// A parked drop (D3) is not foreign either: it is not tracked at all (it may be taken, its shell destroyed).
		CPhysicsShellHolder* ref	= shell_ref(dynamic_cast<CPHShell*>(obj));
		if (!ref || !TasFrozenIsParkedDrop(ref))
			s_awake_foreign.push_back	(obj);
		return;
	}
	TasEdPhysTakeBaseline			(obj);
	const bool before_wake			= s_pending_prewake;
	TasEdPhysJoin					(obj);
	// Without a baseline from before its wake (no TasEdPhysBeforeWake: the fake missile of a live throw, activated by the
	// reject event's handler where its shell is made), the baseline holds it awake: an unjoin puts it back to sleep.
	if (!before_wake && !s_joined.empty() && s_joined.back().ph == obj)
		s_joined.back().woken		= true;
	Msg								("%s phys join activated id=%u tick=%u before_wake=%d", c_log_prefix, s_joined.empty() ? 65535u : (u32)s_joined.back().id, s_tick, before_wake ? 1 : 0);
}

bool TasEdPhysTearingDown(CPHObject* obj)
{
	return obj && obj == s_teardown;
}

void TasEdPhysLogForeign(u32 notice, CPhysicsShellHolder* other, CPHObject* by)
{
	// The foreign contact of design 4.2 (W1's notices for what is not simulated), logged once per object and freeze so
	// that a test can tell which object raised it (the sample names only its first notice).
	const u16 id					= other ? other->ID() : u16(-1);
	if (id_listed(s_foreign_logged, id))
		return;
	s_foreign_logged.push_back		(id);
	const char* who					= by == TasEdWorldActorObject() ? "actor" : (ghost_of(by) ? "ghost" : "joined");
	Msg								("%s phys foreign contact notices=%x id=%u name=%s by=%s tick=%u", c_log_prefix, notice, (u32)id, other ? *other->cName() : "-", who, s_tick);
}

void TasEdPhysSortCollide(xr_vector<ISpatial*>& results)
{
	// The collide order of a frozen tick (design 4.2): spatial_move appends a moved object at its node's end
	// (ISpatial.cpp:88-133), so with joined shells moving the order of q_box's results would depend on the history of
	// moves, which a checkpoint restore cannot reproduce. Sorted by the freeze-time key, the results of a run where only
	// the actor moves are in the tree's order as before. Not in the engine's own side steps (the world frozen by the
	// engine), which step and order as before.
	if (!g_tas_world_frozen || !ph_world || ph_world->IsFreezed() || results.size() < 2)
		return;
	s_sort.clear					();
	for (u32 i = 0; i < (u32)results.size(); ++i)
	{
		SSortKey					k;
		k.s							= results[i];
		xr_map<ISpatial*, u32>::const_iterator found = s_keys.find(k.s);
		if (found != s_keys.end())
		{
			k.tier					= 0;
			k.key					= found->second;
		}
		else
		{
			STasEdGhost* ghost		= ghost_of(static_cast<CPHObject*>(k.s));
			if (ghost)
			{
				k.tier				= 1;
				k.key				= ghost->serial;
			}
			else
			{
				xr_map<ISpatial*, u32>::iterator seen = s_seen.find(k.s);
				if (seen == s_seen.end())
					seen			= s_seen.insert(std::make_pair(k.s, s_seen_count++)).first;
				k.tier				= 2;
				k.key				= seen->second;
			}
		}
		s_sort.push_back			(k);
	}
	std::stable_sort				(s_sort.begin(), s_sort.end(), sort_key_less);
	for (u32 i = 0; i < (u32)results.size(); ++i)
		results[i]					= s_sort[i].s;
}

bool TasEdPhysCheckRecentlyDisabled(CPHObject* obj)
{
	// The recently-disabled pass (PHWorld.cpp) writes m_check_count and the list membership, which no checkpoint holds
	// for an object outside the set (design 4.2): in a frozen tick it runs for simulated objects only. The others never
	// collide in a frozen tick, so nothing observable changes for them.
	return TasEdPhysSimulates(obj);
}

u32 TasEdPhysGhostThrow(CMissile& missile, const Fmatrix& matrix, const Fvector& dir, float force, u32 kind, u32 fuse_ms, u32 sched_due,
						const STasEdNadeClock* nade)
{
	// A frozen throw of the actor gets a ghost (design 4.3), pending until its activation. Its end is counted from the
	// throw's sample in the clock's tick as the record's (index + ceil(fuse_ms / tick_ms)); a grenade with the virtual fake's
	// clock (design 2026-12-08-tas-grenade-prediction, N5) ends by its explosion instead.
	if (!g_tas_world_frozen || !g_actor || missile.H_Root() != g_actor || (kind != eTasEdThrowGrenade && kind != eTasEdThrowBolt))
		return 0;
	if (kind != eTasEdThrowGrenade)
		nade						= 0;
	if (s_ghosts.size() >= c_tas_ghosts_max)
	{
		Msg							("%s phys ghost dropped: more than %u ghosts fly at once (section %s): the flight shows its start only", c_log_prefix, c_tas_ghosts_max,
									 *missile.cNameSect());
		FlushLog					();
		if (nade)
			TasEdWorldNotPredicted	("nadeskip", *missile.cNameSect());
		return 0;
	}
	s_ghosts.push_back				(STasEdGhost());
	STasEdGhost& g					= s_ghosts.back();
	g.serial						= ++s_serial;
	g.kind							= kind;
	strncpy_s						(g.section, sizeof(g.section), *missile.cNameSect(), _TRUNCATE);
	g.visual						= missile.cNameVisual();
	g.matrix						= matrix;
	g.dir							= dir;
	g.force							= force;
	// CBolt::activate_physic_shell's linear air resistance after CMissile's (0, 0) (Bolt.cpp:95-99).
	g.air_k							= kind == eTasEdThrowBolt ? .0001f : 0.f;
	g.throw_tick					= s_tick;
	g.activate_tick					= s_tick + c_ghost_activate_ticks;
	// The throw's sample is the one after this tick (the latch of tick s_tick); its end sample is fuse_ticks later,
	// the latch of tick s_tick + fuse_ticks.
	g.end_tick						= s_tick + fuse_ticks(fuse_ms, (float)TASLockstepTickMs());
	if (g.end_tick <= g.activate_tick)
		g.end_tick					= g.activate_tick + 1;
	g.shell							= 0;
	g.model							= 0;
	g.contact_tick					= false;
	g.pos							= matrix.c;
	g.xform							= matrix;
	g.xform_prev					= matrix;
	g.ps_pos.set					(flt_max, flt_max, flt_max);
	g.sp_centre						= matrix.c;
	g.sched_due						= sched_due;
	g.item_id						= 0;
	g.destroy_ms					= 0;
	g.hand_pos						= matrix.c;
	g.hand_margin					= 0.f;
	g.fuse_edge						= false;
	g.fuse_first					= 0;
	g.fuse_last						= 0;
	g.fuse_fired					= false;
	g.fuse_notice					= false;
	g.exploded						= false;
	g.explode_tick					= 0;
	g.explode_pos.set				(0.f, 0.f, 0.f);
	g.explode_left					= 0.f;
	g.remove_left					= 0;
	g.d_last						= 0.f;
	g.d_tick						= 0.f;
	g.alt							= nade && nade->alt;
	g.alt_pos						= nade ? nade->alt_pos : matrix.c;
	if (nade)
	{
		// The virtual fake's clock (N5): its due time and its place in the hand, used until the shell is activated; no end
		// tick from the fuse length (the explosion ends the flight, TasEdPhysTickEnd). Without a clock the cadence starts at
		// the activation and the fuse is uncertain from the start.
		g.end_tick					= u32(-1);
		g.item_id					= nade->item_id;
		g.destroy_ms				= nade->destroy_ms;
		g.hand_pos					= nade->hand_pos;
		g.hand_margin				= nade->hand_margin;
		g.sched_due					= nade->clock ? (nade->due ? nade->due : 1) : 0;
		g.fuse_edge					= nade->uncertain || !nade->clock;
		g.d_last					= Device.vCameraPosition.distance_to(g.hand_pos);
		g.d_tick					= g.d_last;
		Msg							("%s phys ghost throw serial=%u kind=grenade tick=%u activate=%u item=%u destroy=%u due=%u clock=%d edge=%d force=%.4f", c_log_prefix, g.serial,
									 g.throw_tick, g.activate_tick, (u32)g.item_id, g.destroy_ms, g.sched_due, nade->clock ? 1 : 0, g.fuse_edge ? 1 : 0, force);
		return g.serial;
	}
	Msg								("%s phys ghost throw serial=%u kind=%s tick=%u activate=%u end=%u force=%.4f", c_log_prefix, g.serial, kind == eTasEdThrowGrenade ? "grenade" : "bolt",
									 g.throw_tick, g.activate_tick, g.end_tick, force);
	return g.serial;
}

void TasEdPhysThrowSpin(Fvector& a_vel)
{
	// The throw's spin in lockstep (design 4.4): the three vanilla ::Random draws are still made and dropped, so that
	// every later draw of the tick is unchanged; the spin itself comes from a private generator seeded by the physics
	// world's scheduled steps, which agree in the live world and the frozen one at the same phase of the same tick.
	// The formulas and ranges are CMissile::activate_physic_shell's (Missile.cpp:694-699), drawn in the same order.
	::Random.randF					(0.f, 2.f * M_PI);
	::Random.randF					(0.f, M_PI);
	::Random.randF					(2.f * M_PI, 3.f * M_PI);
	const u64 steps					= ph_world ? ph_world->TASScheduledSteps() : 0;
	CRandom spin					(s32(tas_tick_seed(steps, c_tas_seed_stream_throw_spin)));
	float fi, teta, r;
	fi								= spin.randF(0.f, 2.f * M_PI);
	teta							= spin.randF(0.f, M_PI);
	r								= spin.randF(2.f * M_PI, 3.f * M_PI);
	const float rxy					= r * _sin(teta);
	a_vel.set						(rxy * _cos(fi), rxy * _sin(fi), r * _cos(teta));
}

namespace
{
	// A grenade ghost thrown with TasFrozenGrenadesActive() (design 2026-12-08-tas-grenade-prediction, N5): only such a throw
	// sets the destroy time (Device.dwTimeGlobal + fuse, never 0).
	bool ghost_nade(const STasEdGhost& g)
	{
		return g.kind == eTasEdThrowGrenade && g.destroy_ms != 0;
	}

	// The live activation of the fake missile, for a ghost (design 4.3; Missile.cpp:686-727, Bolt.cpp:95-99), in the
	// same order: the spin (and its ::Random draws), the thrower's velocity, the shell, Activate, the traced geoms, the
	// thrower's pass-through callback, the air resistance, the dynamic scales, then the bones outside the physics step
	// (CPHElement's activating bone callback VERIFYs !Processing, PHElement.cpp:807, and is what puts the element at the
	// shell's transform times the bone, sets m_object_in_root and clears the activating flag, PHElement.cpp:803-829).
	// The shell of a ghost made and activated as live's (design 4.3), from Activate on: FALSE when it has no shell.
	bool ghost_build(STasEdGhost& g, const Fvector& l_vel, const Fvector& a_vel)
	{
		CPhysicsShell* shell		= TasEdPhysCreateGhostShell(g);
		if (!shell)
			return false;
		shell->Activate				(g.matrix, l_vel, a_vel);
		shell->SetAllGeomTraced		();
		shell->add_ObjectContactCallback	(CMissile::ExitContactCallback);
		shell->set_CallbackData		(smart_cast<CPhysicsShellHolder*>(g_actor));
		shell->add_ObjectContactCallback	(ghost_contact_callback);
		shell->SetAirResistance		(0.f, 0.f);
		shell->set_DynamicScales	(1.f, 1.f);
		g.model->CalculateBones_Invalidate	();
		g.model->CalculateBones		();
		if (g.kind == eTasEdThrowBolt)
			shell->SetAirResistance	(g.air_k);
		return true;
	}

	void ghost_activate(STasEdGhost& g)
	{
		Fvector						l_vel;
		l_vel.set					(g.dir);
		l_vel.normalize_safe		();
		l_vel.mul					(g.force);
		Fvector						a_vel;
		CInventoryOwner* owner		= smart_cast<CInventoryOwner*>(g_actor);
		if (owner && owner->use_throw_randomness())
		{
			if (TASLockstepActive())
				TasEdPhysThrowSpin	(a_vel);
			else
			{
				float fi, teta, r;
				fi					= ::Random.randF(0.f, 2.f * M_PI);
				teta				= ::Random.randF(0.f, M_PI);
				r					= ::Random.randF(2.f * M_PI, 3.f * M_PI);
				const float rxy		= r * _sin(teta);
				a_vel.set			(rxy * _cos(fi), rxy * _sin(fi), r * _cos(teta));
			}
		}
		else
			a_vel.set				(0.f, 0.f, 0.f);
		if (g_actor && g_actor->character_physics_support() && g_actor->character_physics_support()->movement())
		{
			Fvector					parent_vel;
			g_actor->character_physics_support()->movement()->GetCharacterVelocity(parent_vel);
			l_vel.add				(parent_vel);
		}
		if (!ghost_build(g, l_vel, a_vel))
		{
			Msg						("%s phys error: the ghost %u (%s, visual %s) has no shell: its flight ends at its start", c_log_prefix, g.serial, g.section, g.visual.size() ? *g.visual : "-");
			FlushLog				();
			g.end_tick				= s_tick;
			// A grenade without a predicted flight (design 2026-12-08-tas-grenade-prediction, N12).
			if (ghost_nade(g))
				TasEdWorldNotPredicted	("nadeskip", g.section);
			return;
		}
		Msg							("%s phys ghost activate serial=%u tick=%u steps=%I64u pos=%.4f %.4f %.4f vel=%.4f %.4f %.4f spin=%.4f %.4f %.4f", c_log_prefix, g.serial, s_tick,
									 ph_world ? ph_world->TASScheduledSteps() : 0ull, g.matrix.c.x, g.matrix.c.y, g.matrix.c.z, l_vel.x, l_vel.y, l_vel.z, a_vel.x, a_vel.y, a_vel.z);
	}

	// The end of a ghost (design 4.3): with touch, CPHShell::Deactivate as live deletes the object (its Freeze, StepTouch,
	// UnFreeze wake and merge the neighbours as live's do); without, a teardown of the glue's own: the same Deactivate
	// with the ghost colliding with nothing (TasEdPhysTearingDown stops NearCallback and CollideStatic for it), so that
	// no neighbour is touched and no contact is made, and the object leaves the world and the spatial tree.
	void ghost_end(STasEdGhost& g, bool touch)
	{
		if (g.shell)
		{
			if (ph_world && !ph_world->Processing() && !ph_world->IsFreezed())
			{
				s_teardown			= touch ? 0 : shell_ph(g.shell);
				g.shell->Deactivate	();
				s_teardown			= 0;
				xr_delete			(g.shell);
			}
			else
			{
				// Never expected: a shell cannot be deactivated during the processing or in a frozen physics world.
				Msg					("%s phys error: the ghost %u cannot be deactivated now: its shell is left", c_log_prefix, g.serial);
				FlushLog			();
				g.shell				= 0;
			}
		}
		if (g.model)
		{
			IRender_Visual* visual	= g.model;
			::Render->model_Delete	(visual);
			g.model					= 0;
		}
	}

	// CObject::spatial_update(eps, eps) of the live bolt at g.xform (design 2026-12-07-tas-electra-bolt, B2): its UpdateCL
	// calls it with 0.25, its scheduled update with 0.05. A new PositionStack record moves the sphere in the spatial tree;
	// without one, a Center further than eps from the tree's centre moves it. The radius is the visual's, constant, so its own
	// test never fires.
	void ghost_spatial_update(STasEdGhost& g, float eps)
	{
		if (!g.ps_pos.similar(g.xform.c, eps))
		{
			g.ps_pos				= g.xform.c;
			if (g.model)
				g.xform.transform_tiny	(g.sp_centre, g.model->vis.sphere.P);
		}
		else if (g.model)
		{
			Fvector					C;
			g.xform.transform_tiny	(C, g.model->vis.sphere.P);
			if (!C.similar(g.sp_centre, eps))
				g.sp_centre			= C;
		}
	}

	// The interval to the bolt's next scheduled update, tas_shedule_interval's for a CMissile (ISheduled's t_min 20 and
	// t_max 1000: 30 to 1000 ms; CObject::shedule_Scale: the camera's distance to Position() over 200).
	u32 ghost_shedule_interval(const Fvector& pos)
	{
		const u32 dwMin				= 30;
		const u32 dwMax				= (1000 + 1000) / 2;
		const float scale			= Device.vCameraPosition.distance_to(pos) / 200.f;
		u32 dwUpdate				= dwMin + iFloor(float(dwMax - dwMin) * scale);
		clamp						(dwUpdate, dwMin, dwMax);
		return						dwUpdate;
	}

	// ------------------------------------------------------------------------------------------------ grenades (N5, N6)
	// The grenade prediction (design 2026-12-08-tas-grenade-prediction): the virtual fakes' clock, a grenade ghost's
	// scheduled updates, its fuse window, its fuse, its explosion and the countdown to its removal. Every path below acts only
	// on a virtual fake (made with TasFrozenGrenadesActive()) or a grenade ghost thrown with it (ghost_nade).

	u32 nade_tick_ms()
	{
		const u32 ms				= TASLockstepTickMs();
		return ms ? ms : 10u;
	}

	// The actor's speed, m/s (the velocity the throw adds to a projectile).
	float nade_actor_speed()
	{
		Fvector						v;
		v.set						(0.f, 0.f, 0.f);
		if (g_actor && g_actor->character_physics_support() && g_actor->character_physics_support()->movement())
			g_actor->character_physics_support()->movement()->GetCharacterVelocity(v);
		return v.magnitude			();
	}

	// The stand-in of the fake's place at the take (N5): the actor's XFORM (at the event phase still the one the last render
	// saw) applied to kNadeHandOffset.
	void nade_hand_place(Fvector& out)
	{
		Fvector						local;
		local.set					(tased::kNadeHandOffset[0], tased::kNadeHandOffset[1], tased::kNadeHandOffset[2]);
		if (g_actor)
			g_actor->XFORM().transform_tiny	(out, local);
		else
			out.set					(local);
	}

	STasEdNadeFake* nade_fake_of(u16 item_id)
	{
		for (u32 i = 0; i < (u32)s_nade_fakes.size(); ++i)
			if (s_nade_fakes[i].item_id == item_id)
				return &s_nade_fakes[i];
		return 0;
	}

	// ------------------------------------------------------------------------------------------------ the held grenade items
	// (design 2026-12-11-tas-cnpp-pipe-climb, A3, A4, A6, A10): the frozen world's model of the actor's grenade item, its own
	// scheduled update (phase S), its UpdateCL (phase U), the settle key (K) and the HUD draw (R), which decide where its fake
	// is taken. Nothing of the real item is written; its real scheduler entry stays skipped by the frozen pass.

	STasEdNadeItem* nade_item_of(u16 id)
	{
		for (u32 i = 0; i < (u32)s_nade_items.size(); ++i)
			if (s_nade_items[i].id == id)
				return &s_nade_items[i];
		return 0;
	}

	// The real item while it is the actor's child grenade, else 0.
	CGrenade* nade_item_object(u16 id)
	{
		CGameObject* object			= g_actor ? object_by_id(id) : 0;
		CGrenade* grenade			= object ? smart_cast<CGrenade*>(object) : 0;
		return grenade && grenade->H_Parent() == static_cast<CObject*>(g_actor) ? grenade : 0;
	}

	bool nade_item_active(CGrenade* grenade)
	{
		PIItem active				= g_actor ? g_actor->inventory().ActiveItem() : 0;
		return grenade && active && smart_cast<CGrenade*>(active) == grenade;
	}

	tased::SNadePlace nade_item_exact(const Fvector& p, u32 tick)
	{
		tased::SNadePlace place;
		place.p[0]					= p.x;
		place.p[1]					= p.y;
		place.p[2]					= p.z;
		place.tick					= tick;
		place.hand					= false;
		place.steady				= false;
		place.yaw					= 0.f;
		place.aim[0]				= 0.f;
		place.aim[1]				= 0.f;
		return place;
	}

	float nade_item_wrap(float a)
	{
		while (a > PI)
			a						-= PI_MUL_2;
		while (a < -PI)
			a						+= PI_MUL_2;
		return a;
	}

	// The heading of the actor's XFORM (atan2 of its forward vector's x and z, negated: the actor's model yaw).
	float nade_item_heading()
	{
		const Fmatrix& x			= g_actor->XFORM();
		return -atan2f(x.k.x, x.k.z);
	}

	// The 'grenade item test' lines of one test (A10), with tas_event_log: one per world before the test.
	void nade_item_test_lines(const STasEdNadeItem& e, char phase, float eps, const tased::SNadeTestWorld* per, u32 worlds, u32 cand)
	{
		if (!g_tas_event_log)
			return;
		static const char* const axes[3] = { "x", "y", "z" };
		for (u32 i = 0; i < worlds; ++i)
		{
			const tased::SNadeTestWorld& w	= per[i];
			string32 ds, us;
			if (w.axis < 0)
			{
				strcpy_s			(ds, sizeof(ds), "-");
				strcpy_s			(us, sizeof(us), "-");
			}
			else
			{
				sprintf_s			(ds, sizeof(ds), "%.4f", w.d);
				sprintf_s			(us, sizeof(us), "%.4f", w.u);
			}
			Msg						("%s grenade item test tick=%d item=%u phase=%c eps=%.2f world=%u/%u axis=%s d=%s sway=%s res=%d cand=%u", c_log_prefix,
									 TasEdSessionRunTick(), (u32)e.id, phase, eps, i + 1, worlds, w.axis < 0 ? "-" : axes[w.axis], ds, us, w.res, cand);
		}
	}

	float nade_section_float(LPCSTR section, LPCSTR line)
	{
		return section && section[0] && pSettings->section_exist(section) && pSettings->line_exist(section, line) ? pSettings->r_float(section, line) : 0.f;
	}

	// The run tick of a frozen tick counted in s_tick (the log lines name run ticks).
	int nade_run_tick(u32 tick)
	{
		return TasEdSessionRunTick() - (int)s_tick + (int)tick;
	}

	// Whether a scheduled update at the camera distance d with the place's margin can fall on another tick live (N5): a
	// cadence step within the margin, or an explosion's camera shake whose start is uncertain can play (N11).
	// Fixer round 2: so can an update after a blast hit has landed on the actor (TasEdBlastLaunched): the actor's path, and
	// with it the camera, is approximate from the launch on.
	bool nade_cadence_uncertain(float d, float margin)
	{
		LPCSTR shake				= 0;
		const bool edge				= tased::NadeCadenceEdge(d, margin, nade_tick_ms());
		const bool shaking			= TasEdBlastShakeUncertain(shake);
		return edge || shaking || TasEdBlastLaunched();
	}

	// One scheduled update of a virtual fake in the hand (N5): the place is fixed while the fake is a child; the next due
	// time from the camera distance (tas_shedule_interval, computed before the update as the engine's scheduler does).
	void nade_fake_update(STasEdNadeFake& f, u32 now)
	{
		const float d				= Device.vCameraPosition.distance_to(f.hand_pos);
		if (nade_cadence_uncertain(d, f.margin))
			f.uncertain				= true;
		// The take's second candidate (design 2026-12-11-tas-cnpp-pipe-climb, A7): the cadence at the actor's origin of the take.
		if (f.alt)
		{
			const float d_alt		= Device.vCameraPosition.distance_to(f.alt_pos);
			const u32 tm			= nade_tick_ms();
			if (tased::NadeCadenceTicks(d_alt, tm) != tased::NadeCadenceTicks(d, tm) || tased::NadeCadenceEdge(d_alt, tased::kNadeFlightMargin, tm))
				f.uncertain			= true;
		}
		const u32 next				= now + tased::NadeIntervalMs(d);
		if (g_tas_event_log)
			TasEventNadeSched		(now, next, d, true);
		f.due						= next;
	}

	// One scheduled update of a grenade ghost (N5): before its activation at the virtual fake's place with its margin,
	// after it at the transform of its last UpdateCL with kNadeFlightMargin; the cadence is never restarted. An update of an
	// active ghost tests the fuse as CMissile::shedule_Update does and latches the explosion place there: live's Position()
	// in the scheduler pass, the transform of the previous UpdateCL (not this tick's, which TasEdPhysGhostActivatePending's
	// last loop computes later).
	void nade_ghost_update(STasEdGhost& g, u32 now)
	{
		const bool active			= g.shell && g.shell->isActive();
		const Fvector& p			= active ? g.xform.c : g.hand_pos;
		const float d				= Device.vCameraPosition.distance_to(p);
		if (nade_cadence_uncertain(d, active ? tased::kNadeFlightMargin : g.hand_margin))
			g.fuse_edge				= true;
		// The take's second candidate (design 2026-12-11-tas-cnpp-pipe-climb, A7), until the activation.
		if (!active && g.alt)
		{
			const float d_alt		= Device.vCameraPosition.distance_to(g.alt_pos);
			const u32 tm			= nade_tick_ms();
			if (tased::NadeCadenceTicks(d_alt, tm) != tased::NadeCadenceTicks(d, tm) || tased::NadeCadenceEdge(d_alt, tased::kNadeFlightMargin, tm))
				g.fuse_edge			= true;
		}
		const u32 next				= now + tased::NadeIntervalMs(d);
		if (g_tas_event_log)
			TasEventNadeSched		(now, next, d, !active);
		g.sched_due					= next;
		g.d_last					= d;
		if (!active)
			return;
		ghost_spatial_update		(g, 0.05f);
		if (!g.exploded && !g.fuse_fired && g.destroy_ms <= Level().timeServer())
		{
			g.fuse_fired			= true;
			g.explode_pos			= g.xform.c;
		}
	}

	// The adoption of the real fakes a live part left in the hand (N5, review round 3): the real due time; the fuse is
	// uncertain when the actor moves (the live part's pace moved the place and the phase), else the margin is kNadeHandMargin.
	// Fixer round 2: the place is the real one when it lies within kNadeHandMargin of the stand-in place, else the stand-in
	// place (an advance renders no frame of the wind-up, so the real fake sits where the item spawned or was last drawn; the
	// true run renders every tick and its fake is in the hand). Fixer round 3: the adopted due time is the real scheduler
	// item's, whose phase is the true run's only when the live part ran the same cadence as the hand place gives; so the fuse
	// is also uncertain when the cadence at the real place differs from the one at the stand-in place (a real fake left far
	// away, G3b far variant). Standing at the save's start with a near real place it stays certain (G3b standing: 36 ms and
	// 32 ms are both 4 ticks). Remaining limit: an actor that moved between the take and the freeze and now stands near the
	// stale place reads the same cadence and is not flagged.
	void nade_adopt()
	{
		s_adopt_pending				= false;
		if (!TasFrozenGrenadesActive() || !g_actor)
			return;
		const u32 now				= Device.dwTimeGlobal;
		const TIItemContainer& all	= g_actor->inventory().m_all;
		for (TIItemContainer::const_iterator it = all.begin(); it != all.end(); ++it)
		{
			CGrenade* grenade		= smart_cast<CGrenade*>(*it);
			CMissile* fake			= grenade ? grenade->TasFakeMissile() : 0;
			if (!fake || nade_fake_of(grenade->ID()))
				continue;
			if (s_nade_fakes.size() >= c_tas_nade_fakes_max)
			{
				Msg					("%s grenade fake dropped: more than %u virtual fakes (item %u)", c_log_prefix, c_tas_nade_fakes_max, (u32)grenade->ID());
				continue;
			}
			u32 due = 0, last = 0;
			if (!Engine.Sheduler.TASGetItemTimes(fake, due, last))
				due					= now;
			Fvector					stand_in;
			nade_hand_place			(stand_in);
			const float speed		= nade_actor_speed();
			const float off			= fake->Position().distance_to(stand_in);
			const u32 tm			= nade_tick_ms();
			const unsigned c_real	= tased::NadeCadenceTicks(Device.vCameraPosition.distance_to(fake->Position()), tm);
			const unsigned c_hand	= tased::NadeCadenceTicks(Device.vCameraPosition.distance_to(stand_in), tm);
			STasEdNadeFake			f;
			f.item_id				= grenade->ID();
			f.spawn_tick			= s_tick;
			f.placed				= true;
			f.hand_pos				= off > tased::kNadeHandMargin ? stand_in : fake->Position();
			f.margin				= tased::kNadeHandMargin;
			f.due					= due ? due : 1;
			f.uncertain				= speed > c_nade_adopt_speed || c_real != c_hand;
			f.alt					= false;
			f.alt_pos.set			(0.f, 0.f, 0.f);
			s_nade_fakes.push_back	(f);
			Msg						("%s grenade fake adopted tick=%d item=%u pos=%.4f %.4f %.4f due=%u stand_in_off=%.4f place=%s speed=%.4f cadence=%u/%u uncertain=%d", c_log_prefix,
									 TasEdSessionRunTick(), (u32)f.item_id, f.hand_pos.x, f.hand_pos.y, f.hand_pos.z, f.due, off,
									 off > tased::kNadeHandMargin ? "stand_in" : "real", speed, c_real, c_hand, f.uncertain ? 1 : 0);
		}
	}

	// The held grenade items at the first frozen scheduler phase (design 2026-12-11-tas-cnpp-pipe-climb, A3): the clock of each
	// (the scheduler entry's due time; in a session no restamp runs, but the item may have been queued for registration at
	// the freeze, which this tick's scheduler update has done), and the 'grenade item clock' line. Without the grenade
	// prediction the table is emptied.
	void nade_items_adopt(u32 now)
	{
		if (!TasFrozenGrenadesActive() || !g_actor)
		{
			s_nade_items.clear		();
			return;
		}
		for (u32 i = 0; i < (u32)s_nade_items.size(); ++i)
		{
			STasEdNadeItem& e		= s_nade_items[i];
			CGrenade* grenade		= nade_item_object(e.id);
			u32 due = 0, last = 0;
			const bool found		= grenade && Engine.Sheduler.TASGetItemTimes(grenade, due, last) && due != 0;
			e.due					= found ? due : 0;
			if (!found)
				e.certain			= false;
			const tased::SNadeItemWorld& w	= e.model.w[0];
			string64 ds, dn, ps, rs;
			if (found)
			{
				sprintf_s			(ds, sizeof(ds), "%u", e.due);
				sprintf_s			(dn, sizeof(dn), "%d", (int)(e.due - now));
			}
			else
			{
				strcpy_s			(ds, sizeof(ds), "-");
				strcpy_s			(dn, sizeof(dn), "-");
			}
			if (w.pos_known)
				sprintf_s			(ps, sizeof(ps), "%.4f %.4f %.4f", w.pos.p[0], w.pos.p[1], w.pos.p[2]);
			else
				strcpy_s			(ps, sizeof(ps), "-");
			if (w.rec.kind == tased::eNadeRecAt)
				sprintf_s			(rs, sizeof(rs), "%.4f %.4f %.4f", w.rec.at.p[0], w.rec.at.p[1], w.rec.at.p[2]);
			else
				strcpy_s			(rs, sizeof(rs), "-");
			Msg						("%s grenade item clock tick=%d item=%u due=%s certain=%d act=%d proc=%d hud=%d pos=%s rec=%s found=%d due-now=%s", c_log_prefix,
									 TasEdSessionRunTick(), (u32)e.id, ds, e.certain ? 1 : 0, nade_item_active(grenade) ? 1 : 0, grenade && grenade->processing_enabled() ? 1 : 0,
									 grenade && grenade->GetHUDmode() ? 1 : 0, ps, rs, found ? 1 : 0, dn);
		}
	}

	// Phase S (A4): the held items' own scheduled updates that fall due in this pass, after the actor's (once per tick, before
	// the take loop). The interval from the place before the update (the first world with a known place; none: the stand-in of
	// now), as the scheduler computes it; the clock loses 'certain' (for good) when a world's place is unknown, when the worlds
	// disagree on the cadence ticks, for an exact place with a cadence step within kNadeFlightMargin, for a hand place drawn on
	// the tick before whose cadence is not the same at 0, at its d and at kNadeItemHandCam, for an older hand place (the draws
	// stopped; always), and while the fakes' own cadence is uncertain for a reason other than the place: a blast hit landed on
	// the actor (TasEdBlastLaunched) or an explosion's camera shake may play (TasEdBlastShakeUncertain), the two other terms of
	// nade_cadence_uncertain (revision 4 review ruling 2). Never by a test's answer. Then the engine's test with 0.05 at the
	// actor's origin of this frame (its scheduled update ran before the items').
	void nade_items_sched(u32 now)
	{
		if (!TasFrozenGrenadesActive() || !g_actor)
			return;
		const u32 tm				= nade_tick_ms();
		const Fvector& cam			= Device.vCameraPosition;
		for (u32 i = 0; i < (u32)s_nade_items.size(); ++i)
		{
			STasEdNadeItem& e		= s_nade_items[i];
			if (e.retired || !e.due || !(e.due < now))
				continue;
			CGrenade* grenade		= nade_item_object(e.id);
			if (!grenade)
				continue;
			tased::SNadeItemModel& m	= e.model;
			u32 first				= m.count;
			for (u32 k = 0; k < m.count && first == m.count; ++k)
				if (m.w[k].pos_known)
					first			= k;
			Fvector p0;
			if (first < m.count)
				p0.set				(m.w[first].pos.p[0], m.w[first].pos.p[1], m.w[first].pos.p[2]);
			else
				nade_hand_place		(p0);
			const float d0			= cam.distance_to(p0);
			const u32 interval		= tased::NadeIntervalMs(d0);
			const unsigned c0		= tased::NadeCadenceTicks(d0, tm);
			for (u32 k = 0; k < m.count; ++k)
			{
				const tased::SNadeItemWorld& w	= m.w[k];
				if (!w.pos_known)
				{
					e.certain		= false;
					continue;
				}
				const float d		= cam.distance_to(Fvector().set(w.pos.p[0], w.pos.p[1], w.pos.p[2]));
				const unsigned c	= tased::NadeCadenceTicks(d, tm);
				if (c != c0)
					e.certain		= false;
				if (!w.pos.hand)
				{
					if (tased::NadeCadenceEdge(d, tased::kNadeFlightMargin, tm))
						e.certain	= false;
				}
				else if (w.pos.tick + 1 == s_tick)
				{
					if (tased::NadeCadenceTicks(0.f, tm) != c || tased::NadeCadenceTicks(tased::kNadeItemHandCam, tm) != c)
						e.certain	= false;
				}
				else
					e.certain		= false;
			}
			LPCSTR shake			= 0;
			if (TasEdBlastLaunched() || TasEdBlastShakeUncertain(shake))
				e.certain			= false;
			const tased::SNadeItemWorld before	= m.w[0];
			const u32 worlds		= m.count;
			const Fvector& origin	= g_actor->Position();
			const float o[3]		= { origin.x, origin.y, origin.z };
			tased::SNadeTestWorld per[tased::kNadeItemWorldsMax];
			const int res			= tased::NadeItemTest(m, tased::kNadeItemEpsSched, o, s_tick, per);
			e.due					= now + interval;
			e.ran_tick				= s_tick;
			e.ran_res				= res;
			if (g_tas_event_log)
			{
				Fvector b, a, r;
				if (before.pos_known)
					b.set			(before.pos.p[0], before.pos.p[1], before.pos.p[2]);
				if (m.w[0].pos_known)
					a.set			(m.w[0].pos.p[0], m.w[0].pos.p[1], m.w[0].pos.p[2]);
				if (before.rec.kind == tased::eNadeRecAt)
					r.set			(before.rec.at.p[0], before.rec.at.p[1], before.rec.at.p[2]);
				string64 tail;
				sprintf_s			(tail, sizeof(tail), " sure=%d cand=%u clock=%d", res != 2 ? 1 : 0, m.count, e.certain ? 1 : 0);
				// The flags as the pass read them: this frame's latch when it holds the item (the phase ran after
				// ProcessGameEvents), else the item now (the phase ran in the scheduler pass, before the events).
				bool act			= nade_item_active(grenade);
				bool proc			= grenade->processing_enabled() != 0;
				bool hud			= grenade->GetHUDmode() != 0;
				if (s_nade_latch_tick == s_tick)
					for (u32 l = 0; l < (u32)s_nade_latch.size(); ++l)
						if (s_nade_latch[l].id == e.id)
						{
							act			= s_nade_latch[l].act;
							proc		= s_nade_latch[l].proc;
							hud			= s_nade_latch[l].hud;
							break;
						}
				TasEventNadeItem	(e.id, now, now + interval, d0, act, proc, hud,
									 e.hand_tick != u32(-1) ? (int)(s_tick - e.hand_tick) : -1, res, before.pos_known ? &b : 0, m.w[0].pos_known ? &a : 0,
									 before.rec.kind == tased::eNadeRecAt ? &r : 0, tail);
			}
			nade_item_test_lines	(e, 'S', tased::kNadeItemEpsSched, per, worlds, m.count);
		}
	}

	// The tick's end (A4): U, the item's UpdateCL test with 0.25 (only while the real item's processing is on: an item in the
	// ruck gets no UpdateCL); K, the settle key; R, the HUD draw: wanted when the real item is the active item with its HUD
	// mode set (the frozen world keeps that flag as live: the actor's scheduled update and the item's UpdateCL run), drawn
	// when Render_Last's own conditions hold (not the editor's ViewHudHidden), else the clock is no longer certain. An entry
	// whose item is gone or no longer the actor's child is dropped; a retired one is left alone.
	void nade_items_tick_end()
	{
		if (!TasFrozenGrenadesActive() || !g_actor)
			return;
		for (u32 i = 0; i < (u32)s_nade_items.size();)
		{
			STasEdNadeItem& e		= s_nade_items[i];
			CGrenade* grenade		= nade_item_object(e.id);
			if (!grenade)
			{
				Msg					("%s grenade item gone tick=%d item=%u", c_log_prefix, TasEdSessionRunTick(), (u32)e.id);
				s_nade_items.erase	(s_nade_items.begin() + i);
				continue;
			}
			++i;
			if (e.retired)
				continue;
			// U
			if (grenade->processing_enabled())
			{
				const Fvector& origin	= g_actor->Position();
				const float o[3]	= { origin.x, origin.y, origin.z };
				const u32 worlds	= e.model.count;
				tased::SNadeTestWorld per[tased::kNadeItemWorldsMax];
				tased::NadeItemTest	(e.model, tased::kNadeItemEpsUpdate, o, s_tick, per);
				nade_item_test_lines	(e, 'U', tased::kNadeItemEpsUpdate, per, worlds, e.model.count);
			}
			// K
			const u32 mstate		= g_actor->get_mstate();
			const u32 state			= grenade->GetState();
			const float heading		= nade_item_heading();
			const float aim0		= nade_item_wrap(g_actor->Orientation().yaw - heading);
			const float aim1		= g_actor->Orientation().pitch;
			const bool changed		= !e.key_valid || mstate != e.key_mstate || state != e.key_state || _abs(nade_item_wrap(heading - e.key_heading)) > tased::kNadeItemTurn
				|| _abs(nade_item_wrap(aim0 - e.key_aim[0])) > tased::kNadeItemTurn || _abs(aim1 - e.key_aim[1]) > tased::kNadeItemTurn;
			if (changed)
			{
				e.settle_tick		= s_tick;
				if (g_tas_event_log)
					Msg				("%s grenade item key tick=%d item=%u mstate=%x state=%u heading=%.5f yaw=%.5f pitch=%.5f", c_log_prefix, TasEdSessionRunTick(),
									 (u32)e.id, mstate, state, heading, g_actor->Orientation().yaw, aim1);
			}
			e.key_valid				= true;
			e.key_mstate			= mstate;
			e.key_state				= state;
			e.key_heading			= heading;
			e.key_aim[0]			= aim0;
			e.key_aim[1]			= aim1;
			// R
			if (!nade_item_active(grenade))
				continue;
			// A third-person camera or another view entity: the game draws the item in the hand with the body's own render
			// (CActor::renderable_Render), which the model does not draw; GetHUDmode() is false there, so test it after this.
			if (!g_actor->HUDview() || Level().CurrentViewEntity() != static_cast<CObject*>(g_actor))
			{
				e.certain			= false;
				continue;
			}
			if (!grenade->GetHUDmode())
				continue;
			const bool render		= psHUD_Flags.is(HUD_WEAPON | HUD_WEAPON_RT) && HUD().GetUI() && Level().CurrentViewEntity() == static_cast<CObject*>(g_actor)
				&& g_actor->HUDview();
			if (!render)
			{
				e.certain			= false;
				continue;
			}
			Fvector hand;
			nade_hand_place			(hand);
			tased::SNadePlace place	= nade_item_exact(hand, s_tick);
			place.hand				= true;
			place.steady			= s_tick - e.settle_tick >= tased::kNadeItemSettleTicks && state == MS_THREATEN && (mstate & ~(u32)(mcFwd | mcSprint)) == 0;
			place.yaw				= heading;
			place.aim[0]			= aim0;
			place.aim[1]			= aim1;
			tased::NadeItemDraw		(e.model, place);
			e.hand_tick				= s_tick;
		}
	}

	// The once-per-tick work of the scheduler phase (N5): the adoption after a freeze, the virtual fakes' registration (the
	// scheduler stamps a registered item with its clock, so its first update runs in the next pass), and the fuse window of
	// every active grenade ghost that has not exploded: its first tick E0 is the first on which the destroy time is reached
	// (no live update can explode earlier), its last NadeFuseWindowLast from the distances of the last update and of E0 and
	// how fast the camera distance changed over the last tick.
	void nade_phase(u32 now)
	{
		if (s_phase_tick == s_tick)
			return;
		s_phase_tick				= s_tick;
		if (s_adopt_pending)
		{
			nade_adopt				();
			nade_items_adopt		(now);
		}
		// The held grenade items' scheduled updates (design 2026-12-11-tas-cnpp-pipe-climb, A4, phase S).
		nade_items_sched			(now);
		for (u32 i = 0; i < (u32)s_nade_fakes.size(); ++i)
		{
			STasEdNadeFake& f		= s_nade_fakes[i];
			if (!f.due && s_tick >= f.spawn_tick + tased::kNadeRegisterTicks)
				f.due				= now ? now : 1;
		}
		const u32 server			= Level().timeServer();
		const u32 tick_ms			= nade_tick_ms();
		for (u32 i = 0; i < (u32)s_ghosts.size(); ++i)
		{
			STasEdGhost& g			= s_ghosts[i];
			if (!ghost_nade(g) || g.exploded)
				continue;
			const bool active		= g.shell && g.shell->isActive();
			const float d_now		= Device.vCameraPosition.distance_to(active ? g.xform.c : g.hand_pos);
			if (active && !g.fuse_first && g.destroy_ms <= server)
			{
				const float rate	= _abs(d_now - g.d_tick) / ((float)tick_ms / 1000.f);
				g.fuse_first		= s_tick;
				g.fuse_last			= tased::NadeFuseWindowLast(s_tick, g.d_last, d_now, rate, tick_ms);
				Msg					("%s grenade window tick=%d serial=%u window=%d..%d d_last=%.4f d_now=%.4f rate=%.4f edge=%d", c_log_prefix, nade_run_tick(s_tick),
									 g.serial, nade_run_tick(g.fuse_first), nade_run_tick(g.fuse_last), g.d_last, d_now, rate, g.fuse_edge ? 1 : 0);
			}
			g.d_tick				= d_now;
		}
	}

	// The explosion of a fired grenade ghost (N5, N6, N7), in TasEdPhysGhostActivatePending after the scheduled updates and
	// the activations, before the transform refresh: the evidence lines, the ghost hidden as live's HideExplosive hides the
	// object (its shell disabled, its collision off around the blast and on after it), the blast (T4), the countdown armed.
	void nade_explode(STasEdGhost& g)
	{
		if (g_tas_event_log)
			TasEventNadeFuse		(nade_run_tick(g.throw_tick), g.destroy_ms, Level().timeServer());
		Msg							("%s grenade fuse tick=%d serial=%u throw=%d edge=%d window=%d..%d pos=%.4f %.4f %.4f", c_log_prefix, nade_run_tick(s_tick), g.serial,
									 nade_run_tick(g.throw_tick), g.fuse_edge ? 1 : 0, g.fuse_first ? nade_run_tick(g.fuse_first) : -1, g.fuse_first ? nade_run_tick(g.fuse_last) : -1,
									 g.explode_pos.x, g.explode_pos.y, g.explode_pos.z);
		g.exploded					= true;
		g.explode_tick				= s_tick;
		g.explode_left				= nade_section_float(g.section, "explode_duration");
		g.remove_left				= u32(-1);
		if (g.shell)
		{
			if (!g.shell->isEnabled())
				s_nade_rested.push_back	(g.serial);
			g.shell->Disable		();
			g.shell->DisableCollision	();
		}
		TasEdBlastExplode			(g);
		if (g.shell)
			g.shell->EnableCollision	();
	}

	// The unvouching notice of an uncertain fuse (N5): on the first tick of the window on which the actor is inside the
	// blast's reach (the game's cube test with the band's upper radius and the reach margin), at that tick's positions (the
	// explosion place once exploded). Once per ghost.
	void nade_fuse_notice(STasEdGhost& g)
	{
		if (!g_actor || !ghost_nade(g) || !g.fuse_edge || g.fuse_notice || !g.fuse_first || s_tick < g.fuse_first || s_tick > g.fuse_last)
			return;
		const bool crouch			= (g_actor->get_mstate() & mcCrouch) != 0;
		const tased::SBlastStandIn& stand_in	= tased::BlastStandIn(crouch, !g_actor->inventory().ActiveItem());
		Fvector						local, centre;
		local.set					(stand_in.centre[0], stand_in.centre[1], stand_in.centre[2]);
		g_actor->XFORM().transform_tiny	(centre, local);
		const Fvector& p			= g.exploded ? g.explode_pos : g.xform.c;
		const float c[3]			= { centre.x, centre.y, centre.z };
		const float q[3]			= { p.x, p.y, p.z };
		const float radius			= TasEdWorldZoneActorRadius() + (tased::kZoneBodyRadiusHi - tased::kZoneBodyRadiusMid) + tased::kBlastReachMargin;
		if (!tased::BlastCubeHolds(c, q, nade_section_float(g.section, "blast_r"), radius))
			return;
		g.fuse_notice				= true;
		Msg							("%s grenade fuse notice tick=%d serial=%u window=%d..%d exploded=%d", c_log_prefix, nade_run_tick(s_tick), g.serial,
									 nade_run_tick(g.fuse_first), nade_run_tick(g.fuse_last), g.exploded ? 1 : 0);
		TasEdWorldNotPredicted		("nadefuse", g.section);
	}

	// The countdown of an exploded grenade ghost (N6), as CExplosive::UpdateCL counts from the explosion's frame on: the
	// duration less Device.fTimeDelta each frame; exploded (flExploded) on the first frame it is below 0 with the wave empty;
	// then kNadeRemoveTicks frames until live destroys the object. Only in a frame in which live's objects update. TRUE on
	// the frame the ghost is removed.
	bool nade_countdown(STasEdGhost& g)
	{
		if (Device.Paused() || !(Device.fTimeDelta > EPS_S))
			return false;
		if (g.remove_left == u32(-1))
		{
			if (g.explode_left < 0.f && !TasEdBlastWaveLeft(g.serial))
			{
				g.remove_left		= tased::kNadeRemoveTicks;
				return !g.remove_left;
			}
			g.explode_left			-= Device.fTimeDelta;
			return false;
		}
		if (g.remove_left)
			--g.remove_left;
		return !g.remove_left;
	}
}

void TasEdPhysNadeItemsLatch()
{
	// Frozen, in CLevel::OnFrame before ProcessGameEvents (after the frame's scheduler pass): the held items' act, proc and
	// hud flags as live's shedule_Update of this frame read them (design 2026-12-11-tas-cnpp-pipe-climb, section 10, fixer
	// round 2). Phase S runs later in a frame without a predicted zone; it prints these flags.
	s_nade_latch.clear				();
	s_nade_latch_tick				= u32(-1);
	if (!g_tas_world_frozen || !TasFrozenGrenadesActive() || !g_actor)
		return;
	for (u32 i = 0; i < (u32)s_nade_items.size(); ++i)
	{
		CGrenade* grenade			= nade_item_object(s_nade_items[i].id);
		if (!grenade)
			continue;
		SNadeItemLatch l;
		l.id						= s_nade_items[i].id;
		l.act						= nade_item_active(grenade);
		l.proc						= grenade->processing_enabled() != 0;
		l.hud						= grenade->GetHUDmode() != 0;
		s_nade_latch.push_back		(l);
	}
	s_nade_latch_tick				= s_tick;
}

void TasEdPhysGhostSchedule(u32 before)
{
	// The scheduler pass of a frozen tick runs before the frame's UpdateCL, so a bolt's scheduled update reads the transform
	// of its last UpdateCL (g.xform). Live the pass runs every item due before its clock, earliest first; a predicted zone
	// asks for the bolts due no later than itself (a tie runs the bolt first: live's heap orders equal times arbitrarily).
	// The virtual fakes and the grenade ghosts (design 2026-12-08-tas-grenade-prediction, N5) take part in the same order; a
	// grenade ghost's updates run from the throw on (before its activation at the fake's place) until its fuse fires.
	if (!g_tas_world_frozen)
		return;
	const u32 now					= Device.dwTimeGlobal;
	nade_phase						(now);
	for (;;)
	{
		STasEdGhost* next			= 0;
		STasEdNadeFake* fake		= 0;
		u32 best					= 0;
		for (u32 i = 0; i < (u32)s_ghosts.size(); ++i)
		{
			STasEdGhost& g			= s_ghosts[i];
			if (ghost_nade(g) ? (g.fuse_fired || g.exploded) : (!g.shell || !g.shell->isActive()))
				continue;
			if (!g.sched_due || g.sched_due >= now || g.sched_due > before)
				continue;
			if ((!next && !fake) || g.sched_due < best)
			{
				next				= &g;
				best				= g.sched_due;
			}
		}
		for (u32 i = 0; i < (u32)s_nade_fakes.size(); ++i)
		{
			STasEdNadeFake& f		= s_nade_fakes[i];
			if (!f.placed || !f.due || f.due >= now || f.due > before)
				continue;
			if ((!next && !fake) || f.due < best)
			{
				next				= 0;
				fake				= &f;
				best				= f.due;
			}
		}
		if (fake)
			nade_fake_update		(*fake, now);
		else if (next && ghost_nade(*next))
			nade_ghost_update		(*next, now);
		else if (next)
		{
			ghost_spatial_update	(*next, 0.05f);
			next->sched_due			= now + ghost_shedule_interval(next->xform.c);
		}
		else
			return;
	}
}

void TasEdPhysGhostActivatePending()
{
	// At the phase of the live reject handling, right after ProcessGameEvents in CLevel::OnFrame (design 4.3; the trace
	// is at c_ghost_activate_ticks). Then, for every active ghost, the point the live object's Position() takes in its
	// UpdateCL of this tick (CPhysicItem::UpdateCL, physic_item.cpp:106-108: InterpolateGlobalTransform, once per tick and
	// before the tick's physics), which the tick's sample latches: the predicted track and a live track compare like
	// with like.
	if (!g_tas_world_frozen)
		return;
	// The bolts' scheduled updates of this tick's pass that no predicted zone has run before itself.
	TasEdPhysGhostSchedule			(u32(-1));
	// The virtual fakes' take (design 2026-12-08-tas-grenade-prediction, N5): live the object spawned by the request of tick
	// spawn_tick is taken by the item kNadeTakeTicks later in ProcessGameEvents, at the item's Position(), which the actor's
	// XFORM of the last render places (the stand-in: kNadeHandOffset); its margin from the actor's speed there.
	// The held item's model (design 2026-12-11-tas-cnpp-pipe-climb, A6) says where the item is: origin (its own update ran on
	// this tick and moved it to the actor's origin in every world, with a certain clock): the actor's Position() of now, the
	// margin kNadeFlightMargin, exact; hand: the stand-in as before; hand_alt (anything else, also no entry): the stand-in as
	// before, with the actor's origin as a second candidate (A7).
	for (u32 i = 0; i < (u32)s_nade_fakes.size(); ++i)
	{
		STasEdNadeFake& f			= s_nade_fakes[i];
		if (f.placed || s_tick < f.spawn_tick + tased::kNadeTakeTicks)
			continue;
		const float speed			= nade_actor_speed();
		const STasEdNadeItem* e		= nade_item_of(f.item_id);
		if (e && e->retired)
			e						= 0;
		tased::SNadeItemModel none;
		none.count					= 0;
		tased::ENadeTakePlace place	= tased::NadeItemTake(e ? e->model : none, e && e->certain, s_tick);
		// An exact place of this tick is the origin only when the item's own update ran on this tick and moved it in every
		// world (the freeze's exact place of tick 0 is the real Position(), not an origin).
		if (place == tased::eNadeTakeOrigin && !(e && e->ran_tick == s_tick && e->ran_res == 1))
			place					= tased::eNadeTakeHandAlt;
		if (place == tased::eNadeTakeOrigin)
		{
			f.hand_pos				= g_actor->Position();
			f.margin				= tased::kNadeFlightMargin;
		}
		else
		{
			nade_hand_place			(f.hand_pos);
			f.margin				= tased::NadeHandMargin(speed, nade_tick_ms());
		}
		f.alt						= place == tased::eNadeTakeHandAlt && g_actor;
		if (f.alt)
			f.alt_pos				= g_actor->Position();
		f.placed					= true;
		CGameObject* item			= object_by_id(f.item_id);
		if (g_tas_event_log)
			TasEventNadeTake		(f.item_id, item ? *item->cNameSect() : "-", f.hand_pos);
		const bool sched			= e && e->ran_tick == s_tick;
		Msg							("%s grenade fake take tick=%d item=%u pos=%.4f %.4f %.4f speed=%.4f margin=%.4f place=%s item_sched=%d moved=%d cand=%u clock=%d", c_log_prefix,
									 TasEdSessionRunTick(), (u32)f.item_id, f.hand_pos.x, f.hand_pos.y, f.hand_pos.z, speed, f.margin,
									 place == tased::eNadeTakeOrigin ? "origin" : place == tased::eNadeTakeHand ? "hand" : "hand_alt", sched ? 1 : 0, sched ? e->ran_res : 0,
									 e ? e->model.count : 0, e && e->certain ? 1 : 0);
	}
	for (u32 i = 0; i < (u32)s_ghosts.size(); ++i)
	{
		STasEdGhost& g				= s_ghosts[i];
		if (!g.shell && s_tick >= g.activate_tick && g.end_tick > s_tick)
		{
			ghost_activate			(g);
			// Live the reject's H_SetParent(NULL) registers the object in the spatial tree (CObject::spatial_register:
			// its Center at XFORM, which activate_physic_shell has set to the throw matrix). Its PositionStack was last
			// written in the hand at a place the frozen world does not know: left far, so that the first UpdateCL records
			// (design 2026-12-07-tas-electra-bolt, B2; manual 11.11).
			if (g.shell && g.model)
				g.matrix.transform_tiny	(g.sp_centre, g.model->vis.sphere.P);
			const u32 now			= Device.dwTimeGlobal;
			if (ghost_nade(g))
			{
				// A grenade keeps the virtual fake's cadence from the hand (design 2026-12-08-tas-grenade-prediction, N5);
				// without a clock (never expected) the cadence starts here and the fuse is uncertain.
				if (g.shell && !g.sched_due)
				{
					g.sched_due		= now;
					g.fuse_edge		= true;
				}
				continue;
			}
			// The bolt's scheduled updates (B2): the fake missile's item keeps its cadence from the hand. A fake left from a
			// live part gave its due time at the throw; while it is still ahead of this tick, live has not run the item since
			// the freeze and that due time is exact. Otherwise the phase is not known (a fake the frozen world did not spawn,
			// or one whose in-hand updates the frozen pass skipped, as it skips every item that does not opt in): the
			// cadence starts here, so the first scheduled update runs in the next tick's pass, at most one interval off live's.
			if (g.sched_due < now)
				g.sched_due			= now;
		}
	}
	// The explosions of this frame (design 2026-12-08-tas-grenade-prediction, N5): live the fuse's update sends
	// GE_GRENADE_EXPLODE from the scheduler pass, which lands in this frame's ProcessGameEvents behind the rejects of the
	// frame before, so a ghost activated in this frame is already in the world when the blast's list is built.
	for (u32 i = 0; i < (u32)s_ghosts.size(); ++i)
		if (ghost_nade(s_ghosts[i]) && s_ghosts[i].fuse_fired && !s_ghosts[i].exploded)
			nade_explode			(s_ghosts[i]);
	// The waves (N7), from the explosion's frame on: here when live's wave runs before the actor's own UpdateCL
	// (kBlastWaveBeforeActor), else after every UpdateCL (TasEdPhysRagdollUpdate).
	TasEdBlastWave					(true);
	for (u32 i = 0; i < (u32)s_ghosts.size(); ++i)
		nade_fuse_notice			(s_ghosts[i]);
	for (u32 i = 0; i < (u32)s_ghosts.size(); ++i)
	{
		STasEdGhost& g				= s_ghosts[i];
		// An exploded grenade is hidden (live's HideExplosive: its shell disabled, the object no longer moves): its transform
		// stays the one of its last flight frame, which its explosion sample latches (the live track's last point).
		if (!g.shell || !g.shell->isActive() || g.exploded)
			continue;
		Fmatrix						m;
		g.shell->InterpolateGlobalTransform	(&m);
		g.xform_prev				= g.xform;
		g.pos						= m.c;
		g.xform						= m;
		// The rest of that UpdateCL: CObject::UpdateCL's spatial_update(0.25, 0.25) (xr_object.cpp), which moves the
		// object's sphere in the spatial tree; the zones' feel_touch_update finds the bolt only where that sphere is
		// (design 2026-12-07-tas-electra-bolt, B2). The scheduled updates (0.05) keep it closer: TasEdPhysGhostSchedule.
		ghost_spatial_update		(g, 0.05f * 5.f);
	}
}

void TasEdPhysFakeSpawn(CMissile& item)
{
	// The frozen end of a grenade's MS_THREATEN (CMissile::spawn_fake_missile; design 2026-12-08-tas-grenade-prediction, N5):
	// live spawns the fake missile there, only when the item has none (a second call for the same item records nothing).
	if (!g_tas_world_frozen || !TasFrozenGrenadesActive() || !g_actor || item.H_Root() != g_actor || !smart_cast<CGrenade*>(&item))
		return;
	if (nade_fake_of(item.ID()))
		return;
	if (s_nade_fakes.size() >= c_tas_nade_fakes_max)
	{
		Msg							("%s grenade fake dropped: more than %u virtual fakes (item %u)", c_log_prefix, c_tas_nade_fakes_max, (u32)item.ID());
		return;
	}
	STasEdNadeFake					f;
	f.item_id						= item.ID();
	f.spawn_tick					= s_tick;
	f.placed						= false;
	f.hand_pos.set					(0.f, 0.f, 0.f);
	f.margin						= 0.f;
	f.due							= 0;
	f.uncertain						= false;
	f.alt							= false;
	f.alt_pos.set					(0.f, 0.f, 0.f);
	s_nade_fakes.push_back			(f);
	Msg								("%s grenade fake spawn tick=%d item=%u %s", c_log_prefix, TasEdSessionRunTick(), (u32)f.item_id, *item.cNameSect());
}

bool TasEdPhysFakeTake(u16 item_id, STasEdNadeClock& out)
{
	// The frozen throw takes the item's virtual fake (design 2026-12-08-tas-grenade-prediction, N5). Without one (never
	// expected), or before its take, the place is the stand-in of now and the fuse is uncertain; without its registration
	// there is no clock (the cadence then starts at the activation).
	ZeroMemory						(&out, sizeof(out));
	out.item_id						= item_id;
	STasEdNadeFake* f				= nade_fake_of(item_id);
	if (!f || !f->placed)
	{
		nade_hand_place				(out.hand_pos);
		out.hand_margin				= tased::NadeHandMargin(nade_actor_speed(), nade_tick_ms());
	}
	else
	{
		out.hand_pos				= f->hand_pos;
		out.hand_margin				= f->margin;
	}
	if (!f)
	{
		out.uncertain				= true;
		Msg							("%s grenade fake missing tick=%d item=%u: the fuse is uncertain", c_log_prefix, TasEdSessionRunTick(), (u32)item_id);
		return false;
	}
	out.clock						= f->placed && f->due != 0;
	out.due							= f->due;
	out.uncertain					= f->uncertain || !f->placed;
	out.alt							= f->alt;
	out.alt_pos						= f->alt_pos;
	// The held item's model ends with its throw (design 2026-12-11-tas-cnpp-pipe-climb, A3).
	if (STasEdNadeItem* e = nade_item_of(item_id))
		e->retired					= true;
	Msg								("%s grenade fake taken tick=%d item=%u due=%u clock=%d uncertain=%d", c_log_prefix, TasEdSessionRunTick(), (u32)item_id, out.due,
									 out.clock ? 1 : 0, out.uncertain ? 1 : 0);
	s_nade_fakes.erase				(s_nade_fakes.begin() + (f - &s_nade_fakes.front()));
	return true;
}

bool TasEdPhysFuseUncertainNear(const Fvector& p, float reach, LPCSTR& section)
{
	// A grenade ghost with an uncertain fuse whose window is open on this tick, within reach of p (design
	// 2026-12-08-tas-grenade-prediction, N5, N11).
	if (!g_tas_world_frozen)
		return false;
	for (u32 i = 0; i < (u32)s_ghosts.size(); ++i)
	{
		const STasEdGhost& g		= s_ghosts[i];
		if (!ghost_nade(g) || !g.fuse_edge || !g.fuse_first || s_tick < g.fuse_first || s_tick > g.fuse_last)
			continue;
		const Fvector& q			= g.exploded ? g.explode_pos : g.xform.c;
		if (q.distance_to(p) <= reach)
		{
			section					= g.section;
			return true;
		}
	}
	return false;
}

void TasEdPhysFreezeBegin(bool prediction_start)
{
	// Live to frozen (design 4.1, 4.2, 4.5), while the world is still live: the glue is emptied, the freeze-time collide
	// keys are taken, the binders whose logic has not started get their first update, the door table and the schemes
	// are read, and the awake joinable shells join.
	TasEdPhysReset					();
	// The real fakes a live part left in the hand are adopted at the first frozen scheduler phase (design
	// 2026-12-08-tas-grenade-prediction, N5), when the grenade latch is known.
	s_adopt_pending					= true;
	// The actor's held grenade items (design 2026-12-11-tas-cnpp-pipe-climb, A3), read now so that the freeze's own checkpoint
	// holds them: one world, the real Position() and the real last record (exact) or none. The clock is certain only at a
	// prediction start and for an item that is not the active item (the boot frames may not have drawn the HUD as the true
	// run does). The active item's grenade first; a full table leaves the rest out with a 'dropped' line.
	if (g_actor)
	{
		PIItem active				= g_actor->inventory().ActiveItem();
		CGrenade* active_nade		= active ? smart_cast<CGrenade*>(active) : 0;
		xr_vector<CGrenade*>		list;
		if (active_nade && active_nade->H_Parent() == static_cast<CObject*>(g_actor))
			list.push_back			(active_nade);
		const TIItemContainer& all	= g_actor->inventory().m_all;
		for (TIItemContainer::const_iterator it = all.begin(); it != all.end(); ++it)
		{
			CGrenade* grenade		= smart_cast<CGrenade*>(*it);
			if (grenade && grenade != active_nade && grenade->H_Parent() == static_cast<CObject*>(g_actor))
				list.push_back		(grenade);
		}
		for (u32 i = 0; i < (u32)list.size(); ++i)
		{
			CGrenade* grenade		= list[i];
			if (s_nade_items.size() >= c_tas_nade_items_max)
			{
				Msg					("%s grenade item clock tick=%d item=%u dropped", c_log_prefix, TasEdSessionRunTick(), (u32)grenade->ID());
				continue;
			}
			STasEdNadeItem			e;
			ZeroMemory				(&e, sizeof(e));
			e.id					= grenade->ID();
			e.due					= 0;
			e.certain				= prediction_start && grenade != active_nade;
			e.model.count			= 1;
			tased::SNadeItemWorld& w	= e.model.w[0];
			w.pos_known				= true;
			w.pos					= nade_item_exact(grenade->Position(), s_tick);
			w.rec.slack				= 0.f;
			if (grenade->ps_Size())
			{
				w.rec.kind			= tased::eNadeRecAt;
				w.rec.at			= nade_item_exact(grenade->ps_Element(grenade->ps_Size() - 1).vPosition, s_tick);
			}
			else
			{
				w.rec.kind			= tased::eNadeRecNone;
				w.rec.at			= nade_item_exact(Fvector().set(0.f, 0.f, 0.f), s_tick);
			}
			e.hand_tick				= u32(-1);
			e.ran_tick				= u32(-1);
			e.ran_res				= 0;
			e.key_valid				= false;
			e.settle_tick			= s_tick;
			e.retired				= false;
			s_nade_items.push_back	(e);
		}
	}
	if (!g_pGameLevel || !ph_world || !g_SpatialSpacePhysic)
		return;
	CTimer							timer;
	timer.Start						();

	// The keys: a walk of the whole physics space in q_box's visit order (node items, then the children by octant); any
	// later q_box's results are a subsequence of it for the objects that have not moved (design 4.2).
	{
		xr_vector<ISpatial*>		all;
		const float size			= _max(g_SpatialSpacePhysic->m_bounds * 4.f, 100000.f);
		g_SpatialSpacePhysic->q_box	(all, 0, STYPE_PHYSIC, g_SpatialSpacePhysic->m_center, Fvector().set(size, size, size));
		for (u32 i = 0; i < (u32)all.size(); ++i)
			s_keys.insert			(std::make_pair(all[i], i));
	}

	// The ids first: a binder's update may spawn or destroy objects.
	xr_vector<u16>					ids;
	const u32 objects				= Level().Objects.o_count();
	for (u32 i = 0; i < objects; ++i)
	{
		CGameObject* object			= smart_cast<CGameObject*>(Level().Objects.o_get_by_iterator(i));
		CPhysicsShellHolder* holder	= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
		if (holder && holder->PPhysicsShell() && !object->getDestroy())
			ids.push_back			(object->ID());
		// The actor's live-thrown grenades (nadeskip, TasEdPhysTickEnd); the latch is read there, not yet known here.
		CGrenade* grenade			= object ? smart_cast<CGrenade*>(object) : 0;
		if (grenade && g_actor && !grenade->H_Parent() && grenade->destroy_time() != 0xffffffff && !grenade->TasExploding()
			&& !object->getDestroy() && grenade->Initiator() == g_actor->ID())
		{
			SLiveNade				nade = { object->ID(), grenade->destroy_time() };
			s_live_nades.push_back	(nade);
		}
	}

	// Step 1 (design 4.5): every online CPhysicObject with a script binder whose Lua binder has not run its first update
	// gets it now, through CScriptBinder::shedule_Update (dt 0; that path catches what the engine catches and drops a
	// failing binder, script_binder.cpp:216-222), as the live world would at the object's first scheduled update after
	// a load. g_tas_world_frozen is not yet set, so the binder's gate (script_binder.cpp:209-214) lets it through.
	u32 binders						= 0;
	for (u32 i = 0; i < (u32)ids.size(); ++i)
	{
		CGameObject* object			= object_by_id(ids[i]);
		if (!object || !smart_cast<CPhysicObject*>(object) || !static_cast<CScriptBinder*>(object)->object())
			continue;
		STasEdDoorLua				lua;
		if (!TasEdPhysReadDoorLua(object, lua) || !lua.binder || lua.initialized)
			continue;
		Msg							("%s phys binder update id=%u name=%s", c_log_prefix, (u32)object->ID(), *object->cName());
		object->CScriptBinder::shedule_Update	(0);
		++binders;
	}

	// Step 2: the door table (ph_door objects, the joint of bone "door" as the script finds it) and the active scheme of
	// every other object with a binder.
	for (u32 i = 0; i < (u32)ids.size(); ++i)
	{
		CGameObject* object			= object_by_id(ids[i]);
		CPhysicsShellHolder* holder	= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
		if (!holder || !holder->PPhysicsShell() || !static_cast<CScriptBinder*>(object)->object())
			continue;
		STasEdDoorLua				lua;
		if (!TasEdPhysReadDoorLua(object, lua) || !lua.binder)
			continue;
		SScheme						scheme;
		scheme.id					= object->ID();
		strncpy_s					(scheme.scheme, sizeof(scheme.scheme), lua.scheme, _TRUNCATE);
		s_schemes.push_back			(scheme);
		if (xr_strcmp(lua.scheme, "ph_door") || !lua.has_action)
			continue;
		STasEdDoor					door;
		door.id						= object->ID();
		door.joint					= holder->PPhysicsShell()->get_Joint("door");
		door.low_limits				= lua.low_limits;
		door.block					= lua.block;
		door.no_force				= lua.no_force;
		s_doors.push_back			(door);
	}

	// Step 3 (design 4.1): a joinable shell awake at the freeze moves live, so it moves frozen (this carries a projectile
	// a live part threw across the advance's freeze too, and a dead body's ragdoll still settling, design
	// 2026-12-01-tas-corpse-ragdoll-prediction, 4.1).
	s_join_path						= tased::eJoinFreeze;
	for (u32 i = 0; i < (u32)ids.size(); ++i)
	{
		CGameObject* object			= object_by_id(ids[i]);
		CPhysicsShellHolder* holder	= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
		CPHObject* ph				= holder ? shell_ph(holder->PPhysicsShell()) : 0;
		if (!ph || !ph->is_active() || !can_join(ph))
			continue;
		TasEdPhysTakeBaseline		(ph);
		TasEdPhysJoin				(ph);
	}
	// Step 4 (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.2): a dead body's ragdoll that is asleep but whose object
	// still has its processing on has its last UpdateCL pending live (the one after the sleep, which stamps the clock,
	// sets cbClassRagDoll, writes the skin friction and then ends the processing). It joins asleep with proc=1, so the
	// first frozen tick runs that update at live's phase and clock. Nothing is written here.
	u32 pending						= 0;
	s_join_path						= tased::eJoinFreezeAsleep;
	for (u32 i = 0; i < (u32)ids.size(); ++i)
	{
		CGameObject* object			= object_by_id(ids[i]);
		CPhysicsShellHolder* holder	= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
		CPHShell* shell				= holder ? dynamic_cast<CPHShell*>(holder->PPhysicsShell()) : 0;
		CPHObject* ph				= shell;
		if (!ph || ph->is_active() || !shell->isActive() || TasEdPhysSimulates(ph) || !object->processing_enabled() || !tas_dead_ragdoll(shell, 0)
			|| !can_join(ph))
			continue;
		TasEdPhysTakeBaseline		(ph);
		TasEdPhysJoin				(ph);
		++pending;
	}
	s_join_path						= tased::eJoinActivated;
	u32 ragdolls					= 0;
	for (u32 i = 0; i < (u32)s_joined.size(); ++i)
		if (s_joined[i].ragdoll)
			++ragdolls;
	// The joined ragdolls' bones from their shells (design 7).
	TasEdPhysRagdollBonesAll		();
	Msg								("%s phys freeze keys=%u binders=%u schemes=%u doors=%u joined=%u ms=%u ragdolls=%u pending=%u", c_log_prefix, (u32)s_keys.size(), binders,
									 (u32)s_schemes.size(), (u32)s_doors.size(), (u32)s_joined.size(), timer.GetElapsed_ms(), ragdolls, pending);
	FlushLog						();
}

void TasEdPhysDoorTick()
{
	// ph_door's fastcall, reproduced at the point of CLevel::OnFrame where the live world updates ph_commander_scripts
	// (design 4.5): a blocked door whose joint angle, GetAxisAngle(90) as the script's is_closed asks it (ruling R5: a
	// slider answers only axes 0 and 1 and returns infinity for 90, PHJoint.cpp:853-857, so a sliding door never locks),
	// is at or below low_limits gets close_action's motor and is no longer blocked. The motor call wakes the shell
	// (PHJoint.cpp:624): the door joins, its baseline taken before the call writes it.
	if (!g_tas_world_frozen)
		return;
	for (u32 i = 0; i < (u32)s_doors.size(); ++i)
	{
		STasEdDoor& d				= s_doors[i];
		if (!d.block || !d.joint || !d.joint->bActive)
			continue;
		const float angle			= d.joint->GetAxisAngle(90);
		if (!(angle <= d.low_limits))
			continue;
		CGameObject* object			= object_by_id(d.id);
		CPhysicsShellHolder* holder	= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
		CPHObject* ph				= holder ? shell_ph(holder->PPhysicsShell()) : 0;
		if (ph)
			TasEdPhysTakeBaseline	(ph);
		d.joint->SetForceAndVelocity	(d.no_force ? 0.f : 10000.f, d.no_force ? 0.f : 1.f, 0);
		d.block						= false;
		if (ph)
		{
			s_join_path				= tased::eJoinDoor;
			TasEdPhysJoin			(ph);
			s_join_path				= tased::eJoinActivated;
		}
		Msg							("%s phys door lock id=%u tick=%u angle=%.4f force=%.0f", c_log_prefix, (u32)d.id, s_tick, angle, d.no_force ? 0.f : 10000.f);
	}
}

namespace
{
	// The moved test of design 4.1: any element of the object more than 1 cm or 0.5 degrees from its baseline transform
	// (the root alone would miss a gate whose frame is fixed and whose door slides).
	// The largest element displacement of each joined object seen in this freeze, logged at every new millimetre
	// (test evidence for the moved threshold, ruling R9: the gate check logs the gate's maximum; no state of the
	// prediction).
	struct SDispLog { u16 id; float logged; float max; };
	xr_vector<SDispLog>		s_disp_log;

	// The moved test's reference (design 2026-12-01-tas-corpse-ragdoll-prediction, 6): the transforms at the first touch by
	// an influenced side when the entry was not notice-eligible before, else the baseline's.
	const xr_vector<Fmatrix>& moved_reference(const STasEdJoined& j)
	{
		return j.touch_xforms.empty() ? j.base_xforms : j.touch_xforms;
	}

	void log_displacement(const STasEdJoined& j, const xr_vector<Fmatrix>& now)
	{
		float d						= 0.f;
		const xr_vector<Fmatrix>& ref	= moved_reference(j);
		const u32 count				= (u32)_min(now.size(), ref.size());
		for (u32 e = 0; e < count; ++e)
			d						= _max(d, ref[e].c.distance_to(now[e].c));
		SDispLog* entry				= 0;
		for (u32 i = 0; i < (u32)s_disp_log.size(); ++i)
			if (s_disp_log[i].id == j.id)
				entry				= &s_disp_log[i];
		if (!entry)
		{
			SDispLog				fresh = { j.id, 0.f, 0.f };
			s_disp_log.push_back	(fresh);
			entry					= &s_disp_log.back();
		}
		if (d > entry->max)
			entry->max				= d;
		if (d >= entry->logged + 0.001f)
		{
			entry->logged			= d;
			Msg						("%s phys disp id=%u tick=%u disp=%.5f max=%.5f", c_log_prefix, (u32)j.id, s_tick, d, entry->max);
		}
	}

	bool joined_moved(STasEdJoined& j)
	{
		xr_vector<Fmatrix>			now;
		element_xforms				(*j.shell, now);
		log_displacement			(j, now);
		if (j.moved)
			return false;
		const float cos_limit		= _cos(deg2rad(0.5f));
		const xr_vector<Fmatrix>& ref	= moved_reference(j);
		const u32 count				= (u32)_min(now.size(), ref.size());
		for (u32 e = 0; e < count; ++e)
		{
			const Fmatrix& a		= ref[e];
			const Fmatrix& b		= now[e];
			if (a.c.distance_to(b.c) > 0.01f)
				return true;
			// The angle of the rotation between the two: cos = (trace(Ra^T Rb) - 1) / 2.
			const float trace		= a.i.dotproduct(b.i) + a.j.dotproduct(b.j) + a.k.dotproduct(b.k);
			if ((trace - 1.f) * .5f < cos_limit)
				return true;
		}
		return false;
	}
}

void TasEdPhysTickEnd()
{
	// After the tick's physics (design 4.3, 4.1, 4.6): the ghosts' samples into the latch and their ends, the live-part
	// projectiles leaving the set at their destroy time, the moved notices, the visuals of the joined shells.
	if (!g_tas_world_frozen)
		return;
	if (s_cost_step_begin.QuadPart)
	{
		const double us				= cost_us_since(s_cost_step_begin);
		s_cost_step_begin.QuadPart	= 0;
		if (s_cost_step_awake)
		{
			++s_cost.awake_ticks;
			s_cost.awake_ragdolls	+= s_cost_step_awake;
			s_cost.awake_us			+= us;
		}
		else
		{
			++s_cost.quiet_ticks;
			s_cost.quiet_us			+= us;
		}
	}
	for (u32 i = 0; i < (u32)s_ghosts.size();)
	{
		STasEdGhost& g				= s_ghosts[i];
		const bool nade				= ghost_nade(g);
		// An exploded grenade ghost (design 2026-12-08-tas-grenade-prediction, N6): its flight ended on its explosion's
		// sample; it is not sampled again, keeps its place among the ghosts and is removed when live destroys the object.
		if (nade && g.exploded && g.explode_tick != s_tick)
		{
			if (!nade_countdown(g))
			{
				++i;
				continue;
			}
			if (g_tas_event_log)
				TasEventNadeGone	();
			Msg						("%s phys ghost end serial=%u tick=%u (removed %u ticks after its explosion)", c_log_prefix, g.serial, s_tick, s_tick - g.explode_tick);
			ghost_end				(g, true);
			s_ghosts.erase			(s_ghosts.begin() + i);
			continue;
		}
		STasEdGhostSample			sample;
		sample.ghost				= g.serial;
		sample.pos[0]				= g.pos.x;
		sample.pos[1]				= g.pos.y;
		sample.pos[2]				= g.pos.z;
		sample.flags				= 0;
		if (g.shell)
		{
			sample.flags			|= eTasGhostActive;
			if (g.contact_tick)
				sample.flags		|= eTasGhostContact;
			if (!g.shell->isEnabled())
				sample.flags		|= eTasGhostAsleep;
		}
		const bool was_contact		= std::find(s_contact_prev.begin(), s_contact_prev.end(), g.serial) != s_contact_prev.end();
		if (g.contact_tick && !was_contact)
		{
			Msg						("%s phys ghost contact serial=%u tick=%u pos=%.4f %.4f %.4f", c_log_prefix, g.serial, s_tick, g.pos.x, g.pos.y, g.pos.z);
			s_contact_prev.push_back	(g.serial);
		}
		else if (!g.contact_tick && was_contact)
			s_contact_prev.erase	(std::find(s_contact_prev.begin(), s_contact_prev.end(), g.serial));
		g.contact_tick				= false;
		bool ended					= s_tick >= g.end_tick;
		bool keep					= false;
		if (nade && g.exploded)
		{
			// The explosion's sample (N4, N5): Ended, with the fuse flag when the fuse is uncertain. Its shell was disabled
			// by the explosion: no Asleep flag, unless it rested already before (fixer round 2: as the switch-0 flight).
			ended					= true;
			keep					= true;
			if (std::find(s_nade_rested.begin(), s_nade_rested.end(), g.serial) == s_nade_rested.end())
				sample.flags		&= ~eTasGhostAsleep;
			if (g.fuse_edge)
				sample.flags		|= eTasGhostFuseEdge;
		}
		else if (nade && !ended && Level().timeServer() >= g.destroy_ms + c_nade_overdue_ms)
		{
			// Never expected: no scheduled update found the destroy time reached.
			ended					= true;
			Msg						("%s phys error: the grenade ghost %u has not exploded %u ms after its destroy time: its flight ends", c_log_prefix, g.serial, c_nade_overdue_ms);
			TasEdWorldNotPredicted	("nadeskip", g.section);
		}
		if (ended)
			sample.flags			|= eTasGhostEnded;
		TasEdWorldLatchGhost		(sample);
		if (!ended)
		{
			++i;
			continue;
		}
		if (keep)
		{
			// The countdown starts in the explosion's frame (live's first CExplosive::UpdateCL with the flag).
			const bool gone			= nade_countdown(g);
			Msg						("%s phys ghost explode serial=%u tick=%u pos=%.4f %.4f %.4f flags=%x", c_log_prefix, g.serial, s_tick, g.pos.x, g.pos.y, g.pos.z, sample.flags);
			if (!gone)
			{
				++i;
				continue;
			}
			if (g_tas_event_log)
				TasEventNadeGone	();
		}
		Msg							("%s phys ghost end serial=%u tick=%u pos=%.4f %.4f %.4f flags=%x", c_log_prefix, g.serial, s_tick, g.pos.x, g.pos.y, g.pos.z, sample.flags);
		ghost_end					(g, true);
		s_ghosts.erase				(s_ghosts.begin() + i);
	}
	s_nade_rested.clear				();

	// The actor's grenades a live part threw that the run has not joined (design 2026-12-08-tas-grenade-prediction, N12):
	// one resting at the freeze never joins (step 3 takes awake shells only), yet live it explodes at its destroy time.
	// The notice is raised on the first tick whose server time reaches it; the id goes to s_never (captured with the
	// checkpoints, so a restore to before that tick raises it again on the re-run) and never joins after it, as live
	// destroys the object. A joined one is left to the joined branch below (the same test, the same tick).
	if (TasFrozenGrenadesActive())
	{
		const u32 server			= Level().timeServer();
		for (u32 i = 0; i < (u32)s_live_nades.size(); ++i)
		{
			const SLiveNade& n		= s_live_nades[i];
			if (server < n.destroy_time || id_listed(s_never, n.id))
				continue;
			bool joined				= false;
			for (u32 k = 0; k < (u32)s_joined.size() && !joined; ++k)
				joined				= s_joined[k].id == n.id;
			if (joined)
				continue;
			CGameObject* object		= object_by_id(n.id);
			CGrenade* grenade		= object ? smart_cast<CGrenade*>(object) : 0;
			if (!grenade || grenade->H_Parent() || grenade->destroy_time() != n.destroy_time || grenade->TasExploding())
				continue;
			Msg						("%s phys live grenade id=%u name=%s tick=%u reaches its destroy time unjoined: nadeskip", c_log_prefix, (u32)n.id,
									 *object->cName(), s_tick);
			TasEdWorldNotPredicted	("nadeskip", *object->cNameSect());
			s_never.push_back		(n.id);
		}
	}

	for (u32 i = 0; i < (u32)s_joined.size();)
	{
		STasEdJoined& j				= s_joined[i];
		CGameObject* object			= object_by_id(j.id);
		CPhysicsShellHolder* holder	= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
		// Nothing is destroyed in a frozen tick (a predicted drop neither: D6 refuses the drops that destroy their item);
		// an entry whose object or shell is gone (never expected) leaves the set rather than leaving a dangling pointer in it.
		if (!holder || holder->PPhysicsShell() != j.shell)
		{
			Msg						("%s phys error: the joined object %u is gone: it leaves the set", c_log_prefix, (u32)j.id);
			s_joined.erase			(s_joined.begin() + i);
			continue;
		}
		if (j.live_projectile && Level().timeServer() >= j.destroy_time)
		{
			// The live world destroys it here (CMissile::shedule_Update, Missile.cpp:209-219); the frozen world runs no
			// shedule_Update for it, so it leaves the set and never joins again (design 4.1).
			Msg						("%s phys leave id=%u name=%s tick=%u (its destroy time)", c_log_prefix, (u32)j.id, *object->cName(), s_tick);
			// A grenade a live part threw explodes here live; the frozen world has no flight for it (design
			// 2026-12-08-tas-grenade-prediction, N12).
			if (TasFrozenGrenadesActive() && smart_cast<CGrenade*>(object))
				TasEdWorldNotPredicted	("nadeskip", *object->cNameSect());
			s_never.push_back		(j.id);
			s_joined.erase			(s_joined.begin() + i);
			continue;
		}
		// A ragdoll whose shell is awake has its processing on (a wake turns it on at once): its UpdateCL runs in the next
		// tick (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.2).
		if (j.ragdoll && j.ph->is_active())
			j.proc					= true;
		// Bit 23 and the displacement log only for a notice-eligible entry that raised no bit 24 (design 6).
		if (tased::MovedEligible(j.influenced, j.legacy, j.touched_settling) && joined_moved(j))
		{
			j.moved					= true;
			// A projectile a live part threw raises no moved notice (ruling R17): its flight is drawn as a throw, and a
			// mark on the player's own projectile says nothing.
			if (!j.live_projectile)
				TasEdWorldNotice	(eNoticeObjectMoved, *object->cName());
			Msg						("%s phys moved id=%u name=%s tick=%u", c_log_prefix, (u32)j.id, *object->cName(), s_tick);
		}
		++i;
	}
	TasEdPhysVisualUpdate			();
	// The joined ragdolls' bones from their shells, right after their transforms (design
	// 2026-12-01-tas-corpse-ragdoll-prediction, 7).
	TasEdPhysRagdollBonesAll		();
	s_prewake.clear					();
	// The held grenade items' UpdateCL test, settle key and HUD draw (design 2026-12-11-tas-cnpp-pipe-climb, A4: U, K, R).
	nade_items_tick_end				();
	++s_tick;
}

void TasEdPhysRagdollUpdate()
{
	// The physics part of a joined dead ragdoll's UpdateCL (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.2), at the
	// phase of live's Objects.Update (CLevel::OnFrame after inherited::OnFrame, before the tick's physics). Not in a frame
	// whose objects live would not update (CObjectList::Update's test: paused, or no time step), so that a paused frame
	// does not use up the last update. After the update the gate follows the shell: live's InterpolateGlobalTransform in
	// that UpdateCL ends the processing of a shell that has fallen asleep.
	// A predicted grenade's wave (design 2026-12-08-tas-grenade-prediction, N7) when live's runs after the actor's UpdateCL.
	TasEdBlastWave					(false);
	if (!g_tas_world_frozen || Device.Paused() || !(Device.fTimeDelta > EPS_S))
		return;
	LARGE_INTEGER glue_begin;
	QueryPerformanceCounter			(&glue_begin);
	for (u32 i = 0; i < (u32)s_joined.size(); ++i)
	{
		STasEdJoined& j				= s_joined[i];
		// tas_editor_predict_loot (plan 2026-12-03-tas-loot-live-vs-true A2): a shell woken in this frame before the objects'
		// update (the frozen loot's drop activations in the events) is processed in this tick, as live's UpdateCL runs in the
		// frame of the wake; TasEdPhysTickEnd turns on the shells the tick's steps woke, for the next tick, as live.
		if (j.ragdoll && !j.proc && j.ph && j.ph->is_active() && TasFrozenWindowsActive())
			j.proc					= true;
		if (!j.ragdoll || !j.proc)
			continue;
		// The support of the entry's own shell only (TasEdPhysRagdollSupport tests that the entity's shell is a dead ragdoll;
		// TasEdPhysTickEnd drops an entry whose object no longer holds its shell).
		CCharacterPhysicsSupport* support	= TasEdPhysRagdollSupport(j.id);
		CGameObject* object			= object_by_id(j.id);
		CPhysicsShellHolder* holder	= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
		if (support && holder && holder->PPhysicsShell() == j.shell)
			support->tas_frozen_update_cl	();
		j.proc						= j.ph->is_active();
	}
	s_cost.glue_us					+= cost_us_since(glue_begin);
}

void TasEdPhysStepsBegin()
{
	// The cost count of the tick's steps (logging only): the joined ragdolls awake as the steps begin.
	if (!g_tas_world_frozen)
		return;
	s_cost_step_awake				= 0;
	for (u32 i = 0; i < (u32)s_joined.size(); ++i)
		if (s_joined[i].ragdoll && s_joined[i].ph && s_joined[i].ph->is_active())
			++s_cost_step_awake;
	QueryPerformanceCounter			(&s_cost_step_begin);
}

CCharacterPhysicsSupport* TasEdPhysRagdollSupport(u16 id)
{
	CGameObject* object				= object_by_id(id);
	CPhysicsShellHolder* holder		= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
	CPHShell* shell					= holder ? dynamic_cast<CPHShell*>(holder->PPhysicsShell()) : 0;
	CCharacterPhysicsSupport* support	= 0;
	return shell && tas_dead_ragdoll(shell, &support) ? support : 0;
}

bool TasEdPhysIsDeadRagdoll(CPHShell* shell)
{
	return shell && tas_dead_ragdoll(shell, 0);
}

void TasEdPhysRagdollBones(u16 id)
{
	// The bone refresh (design 2026-12-01-tas-corpse-ragdoll-prediction, 7): the bones from the element transforms through
	// the physics bone callbacks and the visual box, at fixed points of the tick, so that they and the box counter are a
	// function of the shell and nothing else (the renderer's refreshes depend on the render cadence). Invalidate first
	// (a refresh at the clock of the previous one would return early with the old pose), the box update's ::Random draw
	// discarded, the box counter pinned to 0 (a render at another clock counts it to 1, far below psSkeletonUpdate).
	CGameObject* object				= object_by_id(id);
	CKinematics* kinematics			= object ? smart_cast<CKinematics*>(object->Visual()) : 0;
	if (!kinematics)
		return;
	CRandom saved;
	CopyMemory						((void*)&saved, (const void*)&::Random, sizeof(saved));
	kinematics->CalculateBones_Invalidate	();
	kinematics->CalculateBones		(TRUE);
	CopyMemory						((void*)&::Random, (const void*)&saved, sizeof(saved));
	tased::SStateAccess::PinVisibox	(*kinematics);
	// The collide form's pick box derived from the refreshed visual box (review round 1): live, CCF_Skeleton::BuildTopLevel
	// averages it with the visual's box once per rendered frame of any ray pick (the HUD's, the rain's), so its history
	// depends on the render cadence. Here it is set at each refresh from the visual alone: the visual box grown by
	// BuildTopLevel's 0.05 and the visual sphere. The sphere is a fixed point of the averaging, so a later pick in the
	// same tick leaves the sphere, which _RayQuery tests, as it is. The box is not: one pick moves it to the visual box
	// grown by 0.075 and repeated picks converge to the visual box grown by 0.1 (x' = (x+v)/2 + 0.05); _RayQuery does
	// not read the box.
	STasEdPickBox pick;
	pick.bv_box.set					(kinematics->vis.box);
	pick.bv_box.grow				(0.05f);
	pick.bv_sphere					= kinematics->vis.sphere;
	TasEdPhysPickWrite				(id, pick);
}

void TasEdPhysRagdollBonesAll()
{
	LARGE_INTEGER glue_begin;
	QueryPerformanceCounter			(&glue_begin);
	for (u32 i = 0; i < (u32)s_joined.size(); ++i)
	{
		const STasEdJoined& j		= s_joined[i];
		if (j.ragdoll && j.shell && j.shell->isActive())
			TasEdPhysRagdollBones	(j.id);
	}
	if (g_tas_world_frozen)
		s_cost.glue_us				+= cost_us_since(glue_begin);
}

bool TasEdPhysRampRead(u16 id, STasEdRagdollRamp& out)
{
	ZeroMemory						(&out, sizeof(out));
	CCharacterPhysicsSupport* support	= TasEdPhysRagdollSupport(id);
	if (!support)
		return false;
	tased::SStateAccess::RampRead	(*support, out);
	return true;
}

void TasEdPhysRampWrite(u16 id, const STasEdRagdollRamp& in)
{
	CCharacterPhysicsSupport* support	= TasEdPhysRagdollSupport(id);
	if (support)
		tased::SStateAccess::RampWrite	(*support, in);
}

bool TasEdPhysPickRead(u16 id, STasEdPickBox& out)
{
	ZeroMemory						(&out, sizeof(out));
	CGameObject* object				= object_by_id(id);
	ICollisionForm* form			= object ? object->CFORM() : 0;
	if (!form)
		return false;
	tased::SStateAccess::PickBoxRead	(*form, out);
	return true;
}

void TasEdPhysPickWrite(u16 id, const STasEdPickBox& in)
{
	CGameObject* object				= object_by_id(id);
	ICollisionForm* form			= object ? object->CFORM() : 0;
	if (form)
		tased::SStateAccess::PickBoxWrite	(*form, in);
}

void TasEdPhysTeardownGhosts()
{
	for (u32 i = 0; i < (u32)s_ghosts.size(); ++i)
		ghost_end					(s_ghosts[i], false);
	s_ghosts.clear					();
	// The virtual fakes go with the ghosts (design 2026-12-08-tas-grenade-prediction, N14): a restore puts the captured
	// ones back, with the pending adoption; the tick's scheduler-phase work runs again in a re-run.
	s_nade_fakes.clear				();
	s_nade_rested.clear				();
	s_phase_tick					= u32(-1);
	s_nade_latch.clear				();
	s_nade_latch_tick				= u32(-1);
}

void TasEdPhysReset()
{
	TasEdPhysTeardownGhosts			();
	s_adopt_pending					= false;
	s_nade_items.clear				();		// design 2026-12-11-tas-cnpp-pipe-climb, A9
	TasEdBlastReset					();
	s_joined.clear					();
	s_doors.clear					();
	s_schemes.clear					();
	s_keys.clear					();
	s_seen.clear					();
	s_seen_count					= 0;
	s_never.clear					();
	s_live_nades.clear				();
	s_awake_foreign.clear			();
	s_foreign_logged.clear			();
	s_settling_logged.clear			();
	s_join_path						= tased::eJoinActivated;
	s_join_by						= 0;
	cost_log						("reset");
	ZeroMemory						(&s_cost, sizeof(s_cost));
	s_cost_step_begin.QuadPart		= 0;
	s_contact_prev.clear			();
	s_disp_log.clear				();
	s_pending_obj					= 0;
	s_pending_bytes.clear			();
	s_pending_xforms.clear			();
	s_prewake.clear					();
	s_tick							= 0;
	s_serial						= 0;
}

void TasEdPhysVisualUpdate()
{
	// Render only (design 4.6): the frozen world runs no UpdateCL of a joined object, so its transform is copied from the
	// shell as CPhysicObject::PHObjectPositionUpdate does (PhysicObject.cpp:117-132; a box-type object's Update and
	// mXFORM give the same transform), and the visual's bones follow from the elements when it is drawn. The shell's
	// activity and the object's processing counter change only through the engine's own calls.
	for (u32 i = 0; i < (u32)s_joined.size(); ++i)
	{
		STasEdJoined& j				= s_joined[i];
		CGameObject* object			= object_by_id(j.id);
		CPhysicsShellHolder* holder	= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
		if (!holder || holder->PPhysicsShell() != j.shell || !j.shell->isActive())
			continue;
		// tas_editor_predict_loot (plan 2026-12-03-tas-loot-live-vs-true A2): a dead ragdoll's transform is live's rule's,
		// written by the UpdateCL glue (CCharacterPhysicsSupport::tas_frozen_update_cl) and held by the checkpoints, not a
		// render copy: a dropped item reads it.
		if (j.ragdoll && TasFrozenWindowsActive())
			continue;
		j.shell->InterpolateGlobalTransform	(&object->XFORM());
	}
}

bool TasEdPhysReadDoorLua(CGameObject* object, STasEdDoorLua& out)
{
	ZeroMemory							(&out, sizeof(out));
	if (!object || !g_pGameLevel)
		return false;
	lua_State* L						= ai().script_engine().lua();
	if (!L)
		return false;
	const int top						= lua_gettop(L);
	lua_getfield						(L, LUA_REGISTRYINDEX, c_door_reader_key);
	if (!lua_isfunction(L, -1))
	{
		lua_pop							(L, 1);
		if (0 != luaL_loadbuffer(L, c_door_reader, xr_strlen(c_door_reader), "@tased_door_reader") || 0 != lua_pcall(L, 0, 1, 0) || !lua_isfunction(L, -1))
		{
			lua_error_once				(L, "compile");
			lua_settop					(L, top);
			return false;
		}
		lua_pushvalue					(L, -1);
		lua_setfield					(L, LUA_REGISTRYINDEX, c_door_reader_key);
	}
	lua_pushnumber						(L, (lua_Number)object->ID());
	if (0 != lua_pcall(L, 1, 8, 0))
	{
		lua_error_once					(L, "call");
		lua_settop						(L, top);
		return false;
	}
	out.binder							= !!lua_toboolean(L, top + 1);
	out.initialized						= !!lua_toboolean(L, top + 2);
	out.loaded							= !!lua_toboolean(L, top + 3);
	const char* scheme					= lua_isstring(L, top + 4) ? lua_tostring(L, top + 4) : "";
	strncpy_s							(out.scheme, sizeof(out.scheme), scheme ? scheme : "", _TRUNCATE);
	out.has_action						= !!lua_toboolean(L, top + 5);
	out.block							= !!lua_toboolean(L, top + 6);
	out.low_limits						= (float)lua_tonumber(L, top + 7);
	out.no_force						= !!lua_toboolean(L, top + 8);
	lua_settop							(L, top);
	return true;
}

void TasEdPhysDump(float radius)
{
	if (!g_pGameLevel)
	{
		Msg								("%s phys error: no level", c_log_prefix);
		Msg								("%s phys count=0", c_log_prefix);
		FlushLog						();
		return;
	}
	const bool have_actor				= !!g_actor;
	const Fvector centre				= have_actor ? g_actor->Position() : Fvector().set(0.f, 0.f, 0.f);
	const float radius_sq				= radius * radius;
	u32 count							= 0;
	const u32 objects					= Level().Objects.o_count();
	for (u32 i = 0; i < objects; ++i)
	{
		CGameObject* object				= smart_cast<CGameObject*>(Level().Objects.o_get_by_iterator(i));
		CPhysicsShellHolder* holder		= object ? smart_cast<CPhysicsShellHolder*>(object) : 0;
		CPhysicsShell* shell			= holder ? holder->PPhysicsShell() : 0;
		if (!shell)
			continue;
		CPHObject* ph					= dynamic_cast<CPHShell*>(shell);
		const bool near_actor			= have_actor && object->Position().distance_to_sqr(centre) <= radius_sq;
		if (!near_actor && !TasEdPhysSimulates(ph))
			continue;
		dump_object						(object, shell);
		++count;
	}
	// The ghost projectiles (ruling R1 of the orchestrator): one line per entry of TasEdPhysGhosts().
	for (u32 g = 0; g < (u32)s_ghosts.size(); ++g)
	{
		const STasEdGhost& ghost		= s_ghosts[g];
		CPHShell* ph_shell				= dynamic_cast<CPHShell*>(ghost.shell);
		const Fvector& p				= ghost.shell ? ghost.shell->mXFORM.c : ghost.matrix.c;
		Msg								("%s phys ghost serial=%u kind=%s active=%d pos=%.4f %.4f %.4f", c_log_prefix, ghost.serial, ghost.kind == eTasEdThrowGrenade ? "grenade" : "bolt",
										 ph_shell && ph_shell->is_active() ? 1 : 0, p.x, p.y, p.z);
	}
	// The actor's position, the centre of the dump: after a frozen run it is the run's last sample (the gate check of
	// frozen_physics.py reads it).
	if (have_actor)
		Msg								("%s phys actor pos=%.4f %.4f %.4f", c_log_prefix, centre.x, centre.y, centre.z);
	cost_log							("dump");
	Msg									("%s phys count=%u", c_log_prefix, count);
	FlushLog							();
}

xr_vector<STasEdJoined>& TasEdPhysJoined()					{ return s_joined; }
xr_vector<STasEdGhost>& TasEdPhysGhosts()					{ return s_ghosts; }
xr_vector<STasEdDoor>& TasEdPhysDoors()						{ return s_doors; }
u32& TasEdPhysTick()										{ return s_tick; }
u32& TasEdPhysSerial()										{ return s_serial; }
xr_vector<STasEdNadeFake>& TasEdPhysNadeFakes()				{ return s_nade_fakes; }
bool& TasEdPhysAdoptPending()								{ return s_adopt_pending; }
xr_vector<STasEdNadeItem>& TasEdPhysNadeItems()				{ return s_nade_items; }

xr_vector<u16>& TasEdPhysNever()							{ return s_never; }
xr_map<ISpatial*, u32>& TasEdPhysSeen()						{ return s_seen; }
u32& TasEdPhysSeenCount()									{ return s_seen_count; }
xr_vector<u32>& TasEdPhysContactPrev()						{ return s_contact_prev; }
void TasEdPhysClearDispLog()								{ s_disp_log.clear(); s_prewake.clear(); }

bool TasEdPhysGhostRecreate(STasEdGhost& g)
{
	// A checkpoint restore of an active ghost (design 2026-11-27-tas-physics-prediction, 5): the shell made and activated
	// as at its activation (the spin's ::Random draws are not made again: the random chunk restores ::Random anyway, and a
	// restore draws nothing), at rest; the restore then writes the captured state over it.
	g.shell							= 0;
	g.model							= 0;
	Fvector							zero;
	zero.set						(0.f, 0.f, 0.f);
	return ghost_build				(g, zero, zero);
}

namespace tased {
	void StateCaptureShell	(CPHShell& shell, xr_vector<u8>& out);			// TasEdSavestatePhysObjects.cpp
	bool StateRestoreShell	(CPHShell& shell, const xr_vector<u8>& in);
}

void TasEdPhysCaptureShell(CPhysicsShell& shell, xr_vector<u8>& out)
{
	// The shell state of design 5 as savestate bytes (a join's baseline).
	CPHShell* ph					= dynamic_cast<CPHShell*>(&shell);
	out.clear						();
	if (ph)
		tased::StateCaptureShell	(*ph, out);
}

void TasEdPhysRestoreShell(CPhysicsShell& shell, const xr_vector<u8>& in)
{
	// A baseline back into its shell (design 5): checked first against the live shell, nothing written when it does not
	// fit (logged).
	CPHShell* ph					= dynamic_cast<CPHShell*>(&shell);
	if (ph && !in.empty() && !tased::StateRestoreShell(*ph, in))
	{
		Msg							("%s phys error: a baseline does not fit its shell: the shell is left as it is", c_log_prefix);
		FlushLog					();
	}
}

CPhysicsShell* TasEdPhysCreateGhostShell(STasEdGhost& g)
{
	// The ghost's own model instance of the thrown item's visual, in bind pose as the fake missile's (design
	// 2026-11-27-tas-physics-prediction, 4.3): never the visual of the item in hand, whose kinematics Activate would
	// give physics bone callbacks (PHShellActivate.cpp:96-99) and the element's Deactivate reset (PHElement.cpp:219-224).
	// The shell is built as CPHShellSimpleCreator::CreatePhysicsShell builds the fake's (PHShellCreator.cpp:8-27):
	// P_create_Shell, build_FromKinematics (the bones' shapes, masses and materials), the transform, the air resistance.
	// Its reference object stays NULL (design 4.3): no game object stands behind a ghost. Not activated here.
	// The reads of ph_ref_object (or PhysicsRefObject) on the paths a ghost's contacts and its own update take, and why
	// a NULL one is safe there:
	// - PHMovementDynamicActivate.cpp:82/88 (TTestDepthCallback) and PHSimpleCharacterInline.h:118 (UpdateDynamicDamage):
	//   dereferenced unchecked before; the three null checks of design 4.3 now guard them.
	// - Physics.cpp, CollideIntoGroup's foreign notice: `other ? other->ph_ref_object : 0`, then `holder ? ... : 0`.
	// - Physics.cpp, tas_geom_is_actor: compares with the simulated character's reference object only when obj1 is a
	//   character (s_tas_actor_ref is 0 for a shell).
	// - physics_game.cpp:131 (ContactShotMark's sound player): `if(data->ph_ref_object&&...)`, and not reached frozen.
	// - Missile.cpp:793 (ExitContactCallback): compares the callback data with the other geom's reference object.
	// - PHActorCharacter.cpp:292-293 (InitContact): smart_cast of NULL is NULL, the actor test then fails.
	// - PHCollisionDamageReceiver.cpp:54-55 (a destroyable's collision callback, the gate's): o_damager is tested before
	//   use (`o_damager ? o_damager->ID() : -1`), and the character branch needs a character's geom.
	// - PHCapture.cpp:284-308 (the actor's capture callback): smart_cast of NULL, then compared, never dereferenced.
	// - BreakableObject.cpp:256-271, BastArtifact.cpp:44-51, CustomRocket.cpp:189-217, ClimableObject.cpp:350,
	//   Helicopter2.cpp:256: callbacks of objects that are not joinable (foreign: their callbacks are skipped in a frozen
	//   tick) or that test for NULL; ClimableObject reads the ladder's own geom.
	// - PHShell.cpp:116 and 1179 (vis_update_activate, InterpolateGlobalTransform): `if(ref_object&&...)`.
	// - PHElement.cpp:419 and the VERIFY_BOUNDARIES/VERIFY2 reads (PHElement.cpp:807): debug builds only (Release
	//   compiles them out); PHElement.cpp:419 is inside the bad-velocity debug dump.
	if (!g.visual.size())
		return 0;
	IRender_Visual* visual			= ::Render->model_Create(*g.visual);
	CKinematics* model				= visual ? smart_cast<CKinematics*>(visual) : 0;
	if (!model)
	{
		if (visual)
			::Render->model_Delete	(visual);
		return 0;
	}
	CPhysicsShell* shell			= P_create_Shell();
	shell->build_FromKinematics		(model, 0);
	if (!shell->get_ElementsNumber())
	{
		xr_delete					(shell);
		::Render->model_Delete		(visual);
		return 0;
	}
	shell->mXFORM.set				(g.matrix);
	shell->SetAirResistance			(0.001f, 0.02f);
	g.model							= model;
	g.shell							= shell;
	return shell;
}

