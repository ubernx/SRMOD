#include "stdafx.h"
#include "TasEdWorld.h"
#include "../TasFrozenWindows.h"
#include "../TasExoLoot.h"
#include "../../TASEditorHost.h"
#include "../../srm_demo/SRMDemoFacts.h"
#include "../Actor.h"
#include "../../TASLevelChange.h"
#include "../CharacterPhysicsSupport.h"
#include "../PHMovementControl.h"
#include "../PHCharacter.h"
#include "../CustomZone.h"
#include "../level_changer.h"
#include "../script_zone.h"
#include "../space_restrictor.h"
#include "../ai_space.h"
#include "../alife_simulator.h"
#include "../alife_object_registry.h"
#include "../xrServer_Objects_ALife.h"
#include "../Level.h"
#include "../Inventory.h"
#include "../Weapon.h"
#include "../InventoryOwner.h"
#include "../PhysicsShellHolder.h"
#include "../Grenade.h"
#include "../ActorCondition.h"
#include "../EntityCondition.h"
#include "../actor_defs.h"
#include "../../TASReplayer.h"
#include "../TasEventLog.h"
#include "core/TasEdZoneBand.h"
#include "../PHShell.h"
#include "TasEdStateIO.h"
#include "TasEdPhysics.h"
#include "TasEdBlast.h"
#include "core/TasEdBlastBand.h"
#include "../Explosive.h"
#include "../../TASLockstepMath.h"
#pragma warning(disable: 4995)
#include "core/TasEdPath.h"

void TasLootMirrorClose(const char* by);    // UIGameSP.cpp
bool TasLootMirrorOpen();                   // UIGameSP.cpp

namespace
{
	// The radius of the sphere around the centre of the actor's physics box that the script zone notices
	// test against the shapes. Fixed, so that the notices are a function of the actor's position alone.
	// An anomaly is noticed with the game's own membership gate instead (TasEdWorldTestShapes), and a level
	// changer with the sphere below.
	const float			c_actor_sphere_radius	= 1.0f;
	// A level changer. The game tests it in CLevelChanger::feel_touch_contact with CCF_Shape::Contact:
	// the actor's visual sphere (CActor::Center, CActor::Radius), which the skeleton's update makes the
	// sphere of the animated body's bone boxes, plus the weapon in hand. The frozen world computes no
	// bones (that update draws from ::Random), so its visual sphere is stale (radius 0.517 at the
	// feet) and cannot be used. The frozen test therefore uses a sphere about the physics box's centre
	// that contains every sphere the game's test can have for the actor: radius >= the largest
	// distance from the physics box's centre to the visual centre plus the largest visual radius. The
	// visual's bounds over its animations cannot be read without the bones, so the body's part is
	// 1.5 m, the value the review of Task 17 rules for that case. Measured with the bolt in hand (which
	// adds nothing) at the live trigger on the Bar (the "changer contact" line of
	// TasEdWorldLogChangerContact, scenario live_changer): offset plus radius 0.14 + 1.17 = 1.31 m
	// (Task 17), and in fix round 1 of Task 17 1.22 to 1.29 m walking forwards, 1.15 to 1.19 m
	// backwards and 1.17 to 1.23 m sideways. The probe of the levelchange gate (scenario
	// levelchange_probe) adds crouched, jumping, sprinting, strafe jumping and binoculars gaits up to 1.413 m (sprint
	// forward): 1.5 m holds each with 0.087 m to spare. The game tests only on the changer's scheduled update and this test runs
	// on every tick, so the notice comes on the
	// tick of the live trigger or some ticks before it (24 to 31 for a Yes, about 45 for the 1.5 m reach on the Bar), never after.
	const float			c_changer_sphere_radius	= 1.5f;
	// The body's part of the stand-in sphere that replaces the actor's visual sphere in the changer's
	// contact test in a TAS run (spec 5.3). The stand-in must stay inside the game's body sphere, so
	// that a TAS touch is never earlier than the game's: the body's part of the stand-in radius is at
	// most the actor radius (CActor::Radius) minus the weapon term minus the offset between the visual centre and the
	// physics box's centre. The samples are one per live run, at the trigger tick, over ten gaits on
	// the Bar (scenario levelchange_probe: forward, sprint forward, strafe jump, back, side, crouched back,
	// forward and side, jumping back, binoculars forward; the contact tick of the jumping approaches was
	// grounded): the smallest is 0.867 m (crouched forward) in the last probe and 0.717 m (crouched side) in an
	// earlier one. The method: the smallest trigger-tick sample minus the run-to-run spread observed,
	// rounded down. The crouched side gait read 0.717 m in one run and 0.909 m in another, a spread of
	// 0.19 m, so 0.50 m keeps the stand-in inside the body sphere with margin.
	// The cost is that a touch during a levelchange(0) wait comes a little later, never earlier.
	const float			c_tas_changer_body_radius	= 0.50f;
	// The sphere that ends a sticky No (the changer's shapes no longer contact it). It is wider than the
	// geometric notice's sphere above (1.5 m), so that the sticky No outlasts the biggest body sphere seen
	// (1.413 m, sprint forward) with a margin; the notice keeps 1.5 m.
	const float			c_tas_sticky_superset_radius	= 1.6f;

	// The term CActor::Radius adds for the item in hand: a CWeapon's own Radius() (0 for anything else).
	float weapon_term(CActor* A)
	{
		CWeapon* W				= A ? smart_cast<CWeapon*>(A->inventory().ActiveItem()) : 0;
		return (W && W->Visual()) ? W->Radius() : 0.f;
	}

	// The radius of the frozen changer test: the body's part plus the term CActor::Radius adds for the
	// item in hand (Actor.cpp: a CWeapon, the knife included, adds its own Radius(), the visual sphere
	// of its world model; a missile such as the bolt or a grenade adds nothing).
	float changer_sphere_radius()
	{
		return c_changer_sphere_radius + weapon_term(g_actor);
	}

	// The term of changer_sphere_radius for the item in hand alone (0 without a weapon).
	float weapon_radius()
	{
		return weapon_term(g_actor);
	}

	// The reach of the actor's block that resizes a nearby character (CPHMovementControl::UpdateObjectBox
	// returns at once when the two physics characters are more than 2 m apart in the plane).
	const float			c_near_character_plane	= 2.0f;
	// The vertical reach of the near character notice. The resize block has none of its own; the game
	// runs it only for characters in the actor's touch list, whose test meets the actor's and the
	// character's visual spheres, of about 1 m each, so 2 m between the physics positions stands for it.
	const float			c_near_character_height	= 2.0f;

	STasEdTickWorld		s_tick;
	Fvector				s_frozen_at;
	bool				s_frozen_at_valid		= false;

	void clear_tick()
	{
		s_tick.notices				= 0;
		s_tick.contact				= 0;
		s_tick.lua_suppressed		= 0;
		s_tick.events_dropped		= 0;
		// The names whole, not only their first byte: the latch a checkpoint captures holds every byte (D3).
		ZeroMemory					(s_tick.object_name, sizeof(s_tick.object_name));
		ZeroMemory					(s_tick.moved_name, sizeof(s_tick.moved_name));
		s_tick.ph_skipped			= 0;
		for (u32 g = 0; g < eTasLuaGateCount; ++g)
			s_tick.lua_gate[g]		= 0;
		// The throw records are zeroed, not only counted out, so that the latch a checkpoint captures is a
		// function of what the tick did.
		s_tick.throw_count			= 0;
		ZeroMemory					(s_tick.throws, sizeof(s_tick.throws));
		s_tick.stop_reason[0]		= 0;
		// The ghost samples likewise (design 2026-11-27-tas-physics-prediction, 6.1).
		s_tick.ghost_count			= 0;
		ZeroMemory					(s_tick.ghosts, sizeof(s_tick.ghosts));
	}

	struct STickInit { STickInit() { clear_tick(); } } s_tick_init;

	// The grenades the frozen world has used since it was frozen (TasEdWorldGrenadeUsed), per section.
	STasEdUsedGrenades	s_used_grenades;
	struct SUsedInit { SUsedInit() { ZeroMemory(&s_used_grenades, sizeof(s_used_grenades)); } } s_used_init;

	// The client's server clock (CLevel::timeServer_Async) at the session's path origin, the takeover of the
	// boot the world stands in (TasEdWorldSetSeedOrigin): the frozen world's shot and zoom seeds are taken
	// from the clock counted from it. And their streams, distinct from those of TASLockstepMath.h, so that
	// they do not run in step with ::Random seeded on the same tick.
	u32					s_seed_origin			= 0;
	const uint32_t		c_tas_seed_stream_shot	= 0x53484F54u;	// 'SHOT': CActor::SetShotRndSeed
	const uint32_t		c_tas_seed_stream_zoom	= 0x5A4F4F4Du;	// 'ZOOM': CActor::SetZoomRndSeed

	CPHMovementControl* actor_movement()
	{
		if (!g_actor || !g_actor->character_physics_support())
			return 0;
		return g_actor->character_physics_support()->movement();
	}

	// The sphere-against-shape test of CCF_Shape::Contact, with the actor's fixed sphere.
	bool sphere_touches(CObject* owner, const Fsphere& S)
	{
		CCF_Shape* shape				= smart_cast<CCF_Shape*>(owner->CFORM());
		if (!shape)
			return false;
		const Fmatrix& XF				= owner->XFORM();
		xr_vector<CCF_Shape::shape_def>& shapes = shape->Shapes();
		for (u32 el = 0; el < shapes.size(); ++el)
		{
			switch (shapes[el].type)
			{
			case 0:
				{
					Fsphere		Q;
					XF.transform_tiny	(Q.P, shapes[el].data.sphere.P);
					Q.R					= shapes[el].data.sphere.R;
					if (S.intersect(Q))	return true;
				}
				break;
			case 1:
				{
					Fmatrix		Q;
					Q.mul_43			(XF, shapes[el].data.box);
					Fvector A, B[8];
					Fplane	P;
					A.set(-.5f, -.5f, -.5f);	Q.transform_tiny(B[0], A);
					A.set(-.5f, -.5f, +.5f);	Q.transform_tiny(B[1], A);
					A.set(-.5f, +.5f, +.5f);	Q.transform_tiny(B[2], A);
					A.set(-.5f, +.5f, -.5f);	Q.transform_tiny(B[3], A);
					A.set(+.5f, +.5f, +.5f);	Q.transform_tiny(B[4], A);
					A.set(+.5f, +.5f, -.5f);	Q.transform_tiny(B[5], A);
					A.set(+.5f, -.5f, +.5f);	Q.transform_tiny(B[6], A);
					A.set(+.5f, -.5f, -.5f);	Q.transform_tiny(B[7], A);
					P.build(B[0], B[3], B[5]);	if (P.classify(S.P) > S.R) break;
					P.build(B[1], B[2], B[3]);	if (P.classify(S.P) > S.R) break;
					P.build(B[6], B[5], B[4]);	if (P.classify(S.P) > S.R) break;
					P.build(B[4], B[2], B[1]);	if (P.classify(S.P) > S.R) break;
					P.build(B[3], B[2], B[4]);	if (P.classify(S.P) > S.R) break;
					P.build(B[1], B[0], B[6]);	if (P.classify(S.P) > S.R) break;
					return true;
				}
			}
		}
		return false;
	}

	// Whether a restrictor's script logic is dead (design 2026-12-05-tas-editor-hardreload-boot, H5). The restrictor
	// binder (gamedata bind_restrictor.script, the script_binding of the sections that use it) saves xr_logic.save_obj
	// first, and its first string is the logic's ini_filename, "" while the logic was not initialized yet (a save before
	// the binder's first actor_update: the hard reload's save). CGameObject::net_Spawn hands the server entity's
	// client_data to the binder's load when it is not empty; the load sets loaded, and initialize_obj with loaded and no
	// ini_filename configures no scheme at all: the restrictor never runs its logic. The server entity keeps that
	// client_data until the next save, which writes the binder's state again (a dead binder writes "" again, a live one
	// its ini_filename), and a switch online clears it (no load: the logic is read from the custom data, live). So the
	// test is: the restrictor binder, non-empty client_data, and an empty first string (byte 0 is its terminator), the
	// same header tools/sav_probe.py and the editor's save probe read in the file.
	bool restrictor_logic_dead(CObject* object)
	{
		LPCSTR section							= *object->cNameSect();
		if (!section || !pSettings->section_exist(section) || !pSettings->line_exist(section, "script_binding"))
			return false;
		if (xr_strcmp(pSettings->r_string(section, "script_binding"), "bind_restrictor.bind"))
			return false;
		if (!ai().get_alife())
			return false;
		CSE_ALifeDynamicObject* entity			= ai().alife().objects().object(object->ID(), true);
		if (!entity || entity->client_data.empty())
			return false;
		return entity->client_data[0] == 0;
	}

	// The notice a shape object raises when the actor's sphere touches it, or 0 if it raises none.
	// Plain restrictors (AI restrictors, smart terrains) raise none (spec W6). A restrictor whose logic is dead raises
	// none either: TasEdWorldTestShapes asks restrictor_logic_dead once the sphere touches it (the lookups are not cheap).
	u32 shape_notice(CObject* object)
	{
		// A predicted zone runs in the frozen world (design 2026-12-06-tas-electra-prediction, E5): no feet-entry notice.
		if (CCustomZone* zone = smart_cast<CCustomZone*>(object))
			return zone->TasPredicted() ? 0 : eNoticeAnomaly;
		if (smart_cast<CLevelChanger*>(object))		return eNoticeLevelChanger;
		if (smart_cast<CScriptZone*>(object))		return eNoticeScriptZone;
		CSpaceRestrictor* restrictor			= smart_cast<CSpaceRestrictor*>(object);
		if (restrictor)
		{
			CInifile* ini						= restrictor->spawn_ini();
			if (ini && ini->section_exist("logic"))
				return eNoticeScriptZone;
		}
		return 0;
	}

	// Whether the object is a living character whose physics body is within the reach of the actor's
	// resize block (the characters CActor::feel_touch_contact counts: an inventory owner other than the
	// actor with character physics support). A corpse has no physics character any more (its shell was
	// activated and the character destroyed), and UpdateObjectBox returns at once for it, so it raises
	// nothing.
	bool near_character(CObject* object, const Fvector& actor_position)
	{
		if (object == g_actor || object->H_Parent() || !smart_cast<CInventoryOwner*>(object))
			return false;
		CPhysicsShellHolder* holder		= smart_cast<CPhysicsShellHolder*>(object);
		if (!holder || !holder->character_physics_support())
			return false;
		CPHMovementControl* movement	= holder->character_physics_support()->movement();
		if (!movement || !movement->CharacterExist())
			return false;
		Fvector						P;
		movement->GetCharacterPosition	(P);
		Fvector2					plane;
		plane.set					(P.x - actor_position.x, P.z - actor_position.z);
		return plane.magnitude() <= c_near_character_plane && _abs(P.y - actor_position.y) <= c_near_character_height;
	}
}

// --- The electra prediction (design 2026-12-06-tas-electra-prediction) ------------------------------------------------------
int g_tas_editor_predict_zones	= 1;
int TasEdSessionRunTick();		// TasEdSession.cpp: the run's cursor (-1 without a session)

namespace tased {
// The actor's movement gates, as CActorCondition holds them: the thresholds (limping power begin/end, limping health
// begin/end, no-sprint begin/end, no-walk begin/end) and the latched states (limping, no-sprint, no-walk).
void SStateAccess::ZoneGates(CActorCondition& c, float (&params)[8], bool (&latched)[3])
{
	params[0] = c.m_fLimpingPowerBegin;		params[1] = c.m_fLimpingPowerEnd;
	params[2] = c.m_fLimpingHealthBegin;	params[3] = c.m_fLimpingHealthEnd;
	params[4] = c.m_fCantSprintPowerBegin;	params[5] = c.m_fCantSprintPowerEnd;
	params[6] = c.m_fCantWalkPowerBegin;	params[7] = c.m_fCantWalkPowerEnd;
	latched[0] = c.m_bLimping;	latched[1] = c.m_bCantSprint;	latched[2] = c.m_bCantWalk;
}
// The ghost bolt members of a zone removed (design 2026-12-07-tas-electra-bolt, B2), and the zone's state.
void SStateAccess::ZoneDropGhosts(CCustomZone& zone)
{
	for (u32 k = 0; k < (u32)zone.m_ObjectInfoMap.size();)
	{
		if (zone.m_ObjectInfoMap[k].tas_ghost)
			zone.m_ObjectInfoMap.erase	(zone.m_ObjectInfoMap.begin() + k);
		else
			++k;
	}
}
u32 SStateAccess::ZoneStateOf(CCustomZone& zone)
{
	return (u32)zone.m_eZoneState;
}
// The first member of a zone that keeps it active and that live may not have there: a living character other than the actor
// (the frozen world holds it in place, live it moves), or NULL.
CGameObject* SStateAccess::ZoneLivingMember(CCustomZone& zone)
{
	for (u32 i = 0; i < zone.m_ObjectInfoMap.size(); ++i)
	{
		const SZoneObjectInfo& info	= zone.m_ObjectInfoMap[i];
		if (!info.object || info.zone_ignore || TasEdWorldOwnedByActor(info.object))
			continue;
		CEntityAlive* alive		= smart_cast<CEntityAlive*>(info.object);
		if (alive && alive->g_Alive())
			return				info.object;
	}
	return 0;
}
}

namespace
{
	// tas_editor_predict_zones as latched at the last freeze; false while the world is live.
	bool				s_zones_latched			= false;
	// tas_editor_dev zone_radius_offset (a test aid): as set, and as latched at the last freeze (0 while live).
	float				s_zone_offset_set		= 0.f;
	float				s_zone_offset			= 0.f;
	// The band of the strikes' health and stamina (core/TasEdZoneBand.h SZoneCondBand) and the gate notices raised for it.
	STasEdZoneBand		s_zone_band;
	struct SZoneBandInit { SZoneBandInit() { ZeroMemory(&s_zone_band, sizeof(s_zone_band)); } } s_zone_band_init;
	// The strike CActor::Hit is running (TasEdWorldZoneStrikeBegin .. End): within one call, never across a tick.
	struct SZoneStrikeNow { CCustomZone* zone; float health, stamina; bool ground_or_wall, sprint_lost, airborne; };
	SZoneStrikeNow		s_strike;
	// A thrown projectile's ghost is a point; live the projectile joins a zone when its visual sphere touches the shape. A
	// bolt's or a grenade's sphere is within this.
	const float			c_zone_ghost_radius		= 0.25f;
	// The (ghost, zone) pairs whose "zone projectile" line is written: the line only at a ghost's first tick in a zone (the
	// notice stays on every such tick, so a replay from a checkpoint latches the same notices). Log only, emptied at every
	// freeze, not captured; full, it logs every tick again.
	struct SZoneGhostLogged { u32 ghost; u16 zone; };
	SZoneGhostLogged	s_zone_ghost_logged[32];
	u32					s_zone_ghost_logged_n	= 0;
	bool zone_ghost_first(u32 ghost, u16 zone)
	{
		for (u32 i = 0; i < s_zone_ghost_logged_n; ++i)
			if (s_zone_ghost_logged[i].ghost == ghost && s_zone_ghost_logged[i].zone == zone)
				return false;
		if (s_zone_ghost_logged_n < sizeof(s_zone_ghost_logged) / sizeof(s_zone_ghost_logged[0]))
		{
			s_zone_ghost_logged[s_zone_ghost_logged_n].ghost	= ghost;
			s_zone_ghost_logged[s_zone_ghost_logged_n].zone		= zone;
			++s_zone_ghost_logged_n;
		}
		return true;
	}

	tased::SZoneCondBand zone_band()
	{
		tased::SZoneCondBand b	= { s_zone_band.health_lo, s_zone_band.health_hi, s_zone_band.stamina_lo, s_zone_band.stamina_hi };
		return b;
	}

	void zone_band_add(const tased::SZoneStrike& s, float health_per_power, float stamina_per_power)
	{
		tased::SZoneCondBand b	= zone_band();
		tased::ZoneBandAdd		(b, s, health_per_power, stamina_per_power);
		s_zone_band.health_lo	= b.health_lo;
		s_zone_band.health_hi	= b.health_hi;
		s_zone_band.stamina_lo	= b.stamina_lo;
		s_zone_band.stamina_hi	= b.stamina_hi;
	}

	// CActor::HitSignal zeroes the velocity when the actor is on the ground or at a wall.
	bool actor_ground_or_wall()
	{
		CPHMovementControl* movement	= actor_movement();
		return movement && (movement->Environment() == CPHMovementControl::peOnGround || movement->Environment() == CPHMovementControl::peAtWall);
	}

	// CActor::Hit clears the sprint toggle while the actor sprints; only a held +autosprint takes it back within the tick.
	bool actor_sprint_lost()
	{
		return g_actor && (g_actor->get_mstate() & mcSprint) && !TASReplayerAutosprintOn();
	}

	tased::SZoneStrike zone_strike(const CCustomZone::STasFrozen& t)
	{
		tased::SZoneStrike s	= { t.p_lo, t.p_mid, t.p_hi };
		return s;
	}

	// A predicted zone's per-tick checks, in the frozen block of CLevel::OnFrame after the objects' updates.
	void zone_tick(CCustomZone* zone)
	{
		CCustomZone::STasFrozen& t	= zone->m_tas;
		// A strike at the cut-off that the prediction did not deliver (A6): its hit would land in the tick after its Affect,
		// where HitSignal reads the environment. pending 1: the Affect's own tick; 2: the next tick, decided now.
		if (t.pending == 1)
			t.pending			= 2;
		else if (t.pending == 2)
		{
			t.pending			= 0;
			const tased::SZoneStrike s	= zone_strike(t);
			const bool ground	= actor_ground_or_wall();
			const bool sprint	= actor_sprint_lost();
			zone_band_add		(s, tased::kZoneHealthPerPowerMax, tased::kZoneStaminaPerPowerMax);
			const bool cut		= tased::ZoneEdgeUnvouches(tased::eZoneEdgeMayStrike, ground, sprint);
			Msg					("[tas_editor] zone strike tick=%d zone=%s power=%.6f band=%.6f..%.6f feet=%.3f delivered=0 edge=maystrike ground_or_wall=%d sprint_lost=%d tainted=%u%s",
								 TasEdSessionRunTick(), *zone->cName(), t.p_mid, t.p_lo, t.p_hi, t.feet, ground ? 1 : 0, sprint ? 1 : 0, t.tainted, cut ? " unvouching" : "");
			string128			name;
			_snprintf_s			(name, sizeof(name), _TRUNCATE, "%s|nostrike", *zone->cName());
			TasEdWorldNotice	(eNoticeZoneStrike, name);
			if (cut)
				TasEdWorldNotPredicted	("zonecut", *zone->cName());
		}
		// The projectiles the prediction throws are tested where their samples are made (zone_ghost_check, from
		// TasEdWorldLatchGhost in the physics step): at this point of the frame the tick's samples do not exist yet.
	}

	// A projectile the prediction throws is a ghost without a game object (design 2026-11-27-tas-physics-prediction, 4.3):
	// no zone finds it. Live, the projectile wakes the zone (A9). Called for each ghost sample as TasEdPhysTickEnd makes it
	// (the physics step runs after CLevel::OnFrame's TestShapes, and the next sample takes the latch before the next
	// TestShapes), so the notice lands in the latch of the tick whose step moved the projectile there. An ended ghost's
	// last sample counts too: live the projectile lies there and keeps the zone awake.
	void zone_ghost_check(const STasEdGhostSample& sample)
	{
		if (!s_zones_latched || !g_pGameLevel || !(sample.flags & (eTasGhostActive | eTasGhostEnded)))
			return;
		// A bolt is a member of the predicted zones (design 2026-12-07-tas-electra-bolt, B2, B4: CCustomZone::TasGhostTouch):
		// no notice. Grenades and other ghosts keep it. The ghost of the sample is still in the list (its end erases it after).
		const xr_vector<STasEdGhost>& ghosts	= TasEdPhysGhosts();
		for (u32 g = 0; g < (u32)ghosts.size(); ++g)
			if (ghosts[g].serial == sample.ghost && ghosts[g].kind == eTasEdThrowBolt)
				return;
		Fsphere					S;
		S.P.set					(sample.pos[0], sample.pos[1], sample.pos[2]);
		S.R						= c_zone_ghost_radius;
		const u32 count			= Level().Objects.o_count();
		for (u32 i = 0; i < count; ++i)
		{
			CCustomZone* zone	= smart_cast<CCustomZone*>(Level().Objects.o_get_by_iterator(i));
			if (!zone || !zone->TasPredicted() || !sphere_touches(zone, S))
				continue;
			if (zone_ghost_first(sample.ghost, zone->ID()))
				Msg				("[tas_editor] zone projectile tick=%d zone=%s ghost=%u pos=%.3f %.3f %.3f flags=%x", TasEdSessionRunTick(),
								 *zone->cName(), sample.ghost, sample.pos[0], sample.pos[1], sample.pos[2], sample.flags);
			TasEdWorldNotPredicted	("zonebolt", *zone->cName());
			return;
		}
	}

	// The band of the strikes against the actor's movement gates, once per frozen tick (A6): a gate whose next decision differs
	// within the band raises its notice, once per freeze.
	void zone_gates_tick()
	{
		// The band also carries the blasts of predicted grenades (design 2026-12-08-tas-grenade-prediction, N8): the gates
		// run with the grenade latch alone too (tas_editor_predict_zones 0). zones_freeze empties the band at every freeze
		// either way, and the chunk zones captures it whatever the switches.
		if ((!s_zones_latched && !TasFrozenGrenadesActive()) || !g_actor)
			return;
		const tased::SZoneCondBand band	= zone_band();
		if (tased::ZoneBandEmpty(band))
			return;
		CActorCondition& c		= g_actor->conditions();
		float					params[8];
		bool					latched[3];
		tased::SStateAccess::ZoneGates(c, params, latched);
		const tased::SZoneGateParams g	= { params[0], params[1], params[2], params[3], params[4], params[5], params[6], params[7] };
		const tased::SZoneGates s		= { latched[0], latched[1], latched[2] };
		const unsigned differ	= tased::ZoneGatesDiffer(g, s, c.GetHealth(), c.GetPower(), band) & ~s_zone_band.gates_raised;
		for (unsigned bit = 1; bit <= tased::eZoneGateWalk; bit <<= 1)
		{
			if (!(differ & bit))
				continue;
			s_zone_band.gates_raised	|= bit;
			Msg					("[tas_editor] zone gate tick=%d gate=%s health=%.6f band=%+.6f..%+.6f stamina=%.6f band=%+.6f..%+.6f",
								 TasEdSessionRunTick(), tased::ZoneGateName(bit), c.GetHealth(), band.health_lo, band.health_hi, c.GetPower(),
								 band.stamina_lo, band.stamina_hi);
			TasEdWorldNotPredicted	("zonegate", tased::ZoneGateName(bit));
		}
	}

	// The ghost's body as the zones see it (STasEdGhostBody): the live bolt's visual sphere is its model's after the
	// activation's CalculateBones (the box of its bones' boxes, CKinematics::CalculateBones), which the ghost's own model
	// instance has from the same CalculateBones at its activation (and at a checkpoint's recreation).
	bool ghost_body(const STasEdGhost& g, STasEdGhostBody& out)
	{
		if (g.kind != eTasEdThrowBolt || !g.shell || !g.model)
			return false;
		out.serial				= g.serial;
		out.pos					= g.xform.c;
		g.xform.transform_tiny	(out.centre, g.model->vis.sphere.P);
		out.radius				= g.model->vis.sphere.R;
		// CParticlesPlayer::LoadParticles: the visual's [particle_bones], or the root bone alone.
		CInifile* ini			= g.model->LL_UserData();
		out.particle_bones		= (ini && ini->section_exist("particle_bones")) ? ini->line_count("particle_bones") : 1;
		if (!out.particle_bones)
			out.particle_bones	= 1;
		out.pos_prev			= g.xform_prev.c;
		out.tree_centre			= g.sp_centre;
		return					true;
	}

	LPCSTR zone_state_name(u32 state)
	{
		switch (state)
		{
		case CCustomZone::eZoneStateIdle:		return "idle";
		case CCustomZone::eZoneStateAwaking:	return "awaking";
		case CCustomZone::eZoneStateBlowout:	return "blowout";
		case CCustomZone::eZoneStateAccumulate:	return "accumulate";
		case CCustomZone::eZoneStateDisabled:	return "disabled";
		}
		return "?";
	}

	// At every change of the world's frozen state: the switch latched (false while live), the band emptied, and the frozen
	// records of the zones emptied (a new frozen world has delivered no strike).
	void zones_freeze(bool frozen)
	{
		s_zones_latched			= frozen && g_tas_editor_predict_zones != 0;
		s_zone_offset			= s_zones_latched ? s_zone_offset_set : 0.f;
		ZeroMemory				(&s_zone_band, sizeof(s_zone_band));
		ZeroMemory				(&s_strike, sizeof(s_strike));
		s_zone_ghost_logged_n	= 0;
		if (!g_pGameLevel)
			return;
		const u32 count			= Level().Objects.o_count();
		for (u32 i = 0; i < count; ++i)
		{
			CCustomZone* zone	= smart_cast<CCustomZone*>(Level().Objects.o_get_by_iterator(i));
			if (!zone)
				continue;
			ZeroMemory			(&zone->m_tas, sizeof(zone->m_tas));
			// The ghost bolt members (design 2026-12-07-tas-electra-bolt, B2) belong to the frozen world that made them: a
			// live world never holds one, and a new frozen world starts its ghost serials anew.
			tased::SStateAccess::ZoneDropGhosts	(*zone);
		}
		if (frozen && s_zone_offset != 0.f)
			Msg					("[tas_editor] zones predicted=%d (tas_editor_predict_zones) radius_offset=%.4f (test aid)", s_zones_latched ? 1 : 0, s_zone_offset);
		else if (frozen)
			Msg					("[tas_editor] zones predicted=%d (tas_editor_predict_zones)", s_zones_latched ? 1 : 0);
	}
}

bool TasEdWorldZonesLatched()
{
	return s_zones_latched;
}

void TasEdWorldSetZoneRadiusOffset(float metres)
{
	s_zone_offset_set			= metres < -0.5f ? -0.5f : metres > 0.5f ? 0.5f : metres;
}

float TasEdWorldZoneRadiusOffset()
{
	return s_zone_offset_set;
}

void TasEdWorldGetZoneBand(STasEdZoneBand& out)
{
	out							= s_zone_band;
}

void TasEdWorldSetZoneBand(const STasEdZoneBand& in)
{
	s_zone_band					= in;
}

void TasEdWorldBlastBoom(LPCSTR section, u32 chars, u32 objects, LPCSTR frag, u32 before, u32 after)
{
	const std::string object	= tased::BlastBoomObject(section, chars, objects, frag, before, after);
	TasEdWorldNotice			(eNoticeBlast, object.c_str());
}

void TasEdWorldBlastBandAdd(float p_lo, float p_mid, float p_hi, float health_per_power, float stamina_per_power)
{
	tased::SZoneCondBand b		= zone_band();
	const tased::SZoneCondBand was	= b;
	tased::BlastBandAdd			(b, p_lo, p_mid, p_hi, health_per_power, stamina_per_power);
	s_zone_band.health_lo		= b.health_lo;
	s_zone_band.health_hi		= b.health_hi;
	s_zone_band.stamina_lo		= b.stamina_lo;
	s_zone_band.stamina_hi		= b.stamina_hi;
	Msg							("[tas_editor] zone band blast tick=%d power=%.4f band=%.4f..%.4f health band %+.6f..%+.6f -> %+.6f..%+.6f stamina band %+.6f..%+.6f -> %+.6f..%+.6f",
								 TasEdSessionRunTick(), p_mid, p_lo, p_hi, was.health_lo, was.health_hi, b.health_lo, b.health_hi, was.stamina_lo, was.stamina_hi,
								 b.stamina_lo, b.stamina_hi);
}

void TasEdWorldZoneBandEat(float health, float health_delta, float health_max, float stamina, float stamina_delta, float stamina_max)
{
	// Only a band of predicted strikes moves; with none (or tas_editor_predict_zones 0) it is empty and stays so.
	tased::SZoneCondBand b		= zone_band();
	if (tased::ZoneBandEmpty(b))
		return;
	const tased::SZoneCondBand was	= b;
	tased::ZoneBandShift		(b, health, health_delta, health_max, stamina, stamina_delta, stamina_max);
	s_zone_band.health_lo		= b.health_lo;
	s_zone_band.health_hi		= b.health_hi;
	s_zone_band.stamina_lo		= b.stamina_lo;
	s_zone_band.stamina_hi		= b.stamina_hi;
	Msg							("[tas_editor] zone band eat tick=%d health band %+.6f..%+.6f -> %+.6f..%+.6f stamina band %+.6f..%+.6f -> %+.6f..%+.6f",
								 TasEdSessionRunTick(), was.health_lo, was.health_hi, b.health_lo, b.health_hi, was.stamina_lo, was.stamina_hi,
								 b.stamina_lo, b.stamina_hi);
}

float TasEdWorldZoneAffect(CCustomZone* zone, CGameObject* member, const Fvector& centre, float dist)
{
	if (!g_actor || member != static_cast<CGameObject*>(g_actor))
		return dist;
	// The actor: the stand-in radius (core/TasEdZoneBand.h) in place of the animated one, and the powers at the band's radii,
	// by the zone's own formula (CCustomZone::Power).
	const float feet			= g_actor->Position().distance_to(centre);
	const float weapon_item		= weapon_term(g_actor);
	// s_zone_offset: 0 but for the test aid tas_editor_dev zone_radius_offset.
	const float weapon			= weapon_item + s_zone_offset;
	const float radii[3]		= { tased::kZoneBodyRadiusLo + weapon, tased::ZoneStandInRadius(weapon), tased::kZoneBodyRadiusHi + weapon };
	float						p[3];
	for (u32 k = 0; k < 3; ++k)
	{
		const float d			= feet - radii[k];
		p[k]					= zone->Power(d > 0.f ? d : 0.f);
	}
	CCustomZone::STasFrozen& t	= zone->m_tas;
	t.feet						= feet;
	t.p_lo						= p[0];
	t.p_mid						= p[1];
	t.p_hi						= p[2];
	// No hit goes out for a strike at the cut-off that the prediction does not deliver: it is decided where it would land.
	if (tased::ZoneEdge(zone_strike(t)) == tased::eZoneEdgeMayStrike)
		t.pending				= 1;
	if (g_tas_event_log)
	{
		string256				b;
		sprintf_s				(b, sizeof(b), "zone affect zone=%s d=%.4f R=%.4f vis=%.4f weapon=%.4f p=%.6f band=%.6f..%.6f stand_in=1", *zone->cName(), feet,
								 radii[1], g_actor->Radius() - weapon_item, weapon_item, p[1], p[0], p[2]);
		TasEventLine			(b);
	}
	return feet - radii[1];
}

float TasEdWorldZoneActorRadius()
{
	const float weapon			= (g_actor ? weapon_term(g_actor) : 0.f) + s_zone_offset;
	return tased::ZoneStandInRadius(weapon);
}

void TasEdWorldZoneAffectLog(CCustomZone* zone, CGameObject* member, const Fvector& centre)
{
	if (!g_actor || member != static_cast<CGameObject*>(g_actor))
		return;
	// The live actor radius and its parts (A5): the body's part (the animated visual's bound radius) and the weapon term.
	const float feet			= g_actor->Position().distance_to(centre);
	const float radius			= g_actor->Radius();
	const float weapon			= weapon_term(g_actor);
	const float d				= feet - radius;
	string256					b;
	sprintf_s					(b, sizeof(b), "zone affect zone=%s d=%.4f R=%.4f vis=%.4f weapon=%.4f p=%.6f item=%s", *zone->cName(), feet, radius,
								 radius - weapon, weapon, zone->Power(d > 0.f ? d : 0.f),
								 g_actor->inventory().ActiveItem() ? *g_actor->inventory().ActiveItem()->object().cNameSect() : "-");
	TasEventLine				(b);
}

void TasEdWorldZoneVictim(CCustomZone* zone, CGameObject* victim, float power)
{
	if (!victim || TasEdWorldOwnedByActor(victim))
		return;
	// A shock hit still pushes a physics shell (CPhysicsShellHolder::Hit): a victim the frozen world simulates as live then
	// differs from live (unvouching). Another victim keeps its health and pose here and live loses some; the zone's phase may
	// differ from live from now on (tainted: its later strikes on the actor unvouch).
	CPhysicsShellHolder* holder	= smart_cast<CPhysicsShellHolder*>(victim);
	CPHShell* shell				= holder && holder->PPhysicsShell() ? dynamic_cast<CPHShell*>(holder->PPhysicsShell()) : 0;
	const bool joined			= shell && TasEdPhysSimulates(shell);
	string128					text;
	_snprintf_s					(text, sizeof(text), _TRUNCATE, "%s:%s", *zone->cName(), *victim->cName());
	Msg							("[tas_editor] zone victim tick=%d zone=%s object=%s power=%.6f joined=%d", TasEdSessionRunTick(), *zone->cName(),
								 *victim->cName(), power, joined ? 1 : 0);
	if (joined)
		TasEdWorldNotPredicted	("zonehit", text);
	else
	{
		zone->m_tas.tainted		= 1;
		TasEdWorldNotice		(eNoticeZoneStrike, text);
	}
}

u32 TasEdWorldGhostBolts(STasEdGhostBody* out, u32 max)
{
	if (!g_tas_world_frozen)
		return 0;
	const xr_vector<STasEdGhost>& ghosts	= TasEdPhysGhosts();
	u32 n						= 0;
	for (u32 g = 0; g < (u32)ghosts.size() && n < max; ++g)
		if (ghost_body(ghosts[g], out[n]))
			++n;
	return n;
}

bool TasEdWorldGhostBolt(u32 serial, STasEdGhostBody& out)
{
	if (!g_tas_world_frozen || !serial)
		return false;
	const xr_vector<STasEdGhost>& ghosts	= TasEdPhysGhosts();
	for (u32 g = 0; g < (u32)ghosts.size(); ++g)
		if (ghosts[g].serial == serial)
			return ghost_body(ghosts[g], out);
	return false;
}

void TasEdWorldZoneGhostEnter(CCustomZone* zone, u32 ghost, bool small_object, bool ignore, float radius, float lag)
{
	if (g_tas_event_log)
		TasEdWorldZoneMemberLog	(zone, 0, ghost, "enter", small_object, ignore, radius, lag);
	// The wake mark (B4): once per ghost and zone, at its first membership that keeps the zone active.
	if (ignore)
		return;
	CCustomZone::STasFrozen& t	= zone->m_tas;
	const u32 slots				= sizeof(t.woken) / sizeof(t.woken[0]);
	u32 free_slot				= slots;
	for (u32 i = 0; i < slots; ++i)
	{
		if (t.woken[i] == ghost)
			return;
		if (!t.woken[i] && free_slot == slots)
			free_slot			= i;
	}
	if (free_slot < slots)
		t.woken[free_slot]		= ghost;
	Msg							("[tas_editor] zone bolt wake tick=%d zone=%s ghost=%u r=%.4f state=%s", TasEdSessionRunTick(), *zone->cName(), ghost,
								 radius, zone_state_name(tased::SStateAccess::ZoneStateOf(*zone)));
	string128					name;
	_snprintf_s					(name, sizeof(name), _TRUNCATE, "%s:@wake", *zone->cName());
	TasEdWorldNotice			(eNoticeZoneStrike, name);
}

void TasEdWorldZoneGhostLeave(CCustomZone* zone, u32 ghost, bool small_object, bool ignore)
{
	if (g_tas_event_log)
		TasEdWorldZoneMemberLog	(zone, 0, ghost, "leave", small_object, ignore, 0.f);
}

void TasEdWorldZoneGhostStrike(CCustomZone* zone, u32 ghost, float dist, float power)
{
	// B3: the strike on the thrown bolt; its hit (GE_HIT, the push of 0.03 x power x mass) is not delivered.
	Msg							("[tas_editor] zone bolt strike tick=%d zone=%s ghost=%u d=%.4f power=%.6f", TasEdSessionRunTick(), *zone->cName(), ghost,
								 dist, power);
	string128					name;
	_snprintf_s					(name, sizeof(name), _TRUNCATE, "%s:@bolt", *zone->cName());
	TasEdWorldNotice			(eNoticeZoneStrike, name);
}

void TasEdWorldZoneMemberLog(CCustomZone* zone, CObject* object, u32 ghost, LPCSTR what, bool small_object, bool ignore, float radius, float lag)
{
	if (!g_tas_event_log || !zone)
		return;
	string64					who;
	if (object)
		_snprintf_s				(who, sizeof(who), _TRUNCATE, "%s", (g_actor && object == static_cast<CObject*>(g_actor)) ? "actor" : *object->cName());
	else
		_snprintf_s				(who, sizeof(who), _TRUNCATE, "ghost_%u", ghost);
	string256					b;
	if (radius > 0.f)
		sprintf_s				(b, sizeof(b), "zone member zone=%s obj=%s %s small=%d ignore=%d r=%.4f", *zone->cName(), who, what, small_object ? 1 : 0,
								 ignore ? 1 : 0, radius);
	else
		sprintf_s				(b, sizeof(b), "zone member zone=%s obj=%s %s small=%d ignore=%d", *zone->cName(), who, what, small_object ? 1 : 0, ignore ? 1 : 0);
	if (lag >= 0.f)
	{
		const size_t n			= xr_strlen(b);
		sprintf_s				(b + n, sizeof(b) - n, " lag=%.4f", lag);
	}
	TasEventLine				(b);
}

void TasEdWorldZoneStateLog(CCustomZone* zone, u32 state)
{
	if (!g_tas_event_log || !zone)
		return;
	string256					b;
	sprintf_s					(b, sizeof(b), "zone state zone=%s state=%s", *zone->cName(), zone_state_name(state));
	TasEventLine				(b);
}

void TasEdWorldZoneMembers(CCustomZone* zone)
{
	if (zone->m_tas.tainted)
		return;
	CGameObject* member			= tased::SStateAccess::ZoneLivingMember(*zone);
	if (!member)
		return;
	zone->m_tas.tainted			= 1;
	Msg							("[tas_editor] zone tainted tick=%d zone=%s member=%s: a living character keeps it active (frozen here, it moves live)",
								 TasEdSessionRunTick(), *zone->cName(), *member->cName());
}

bool TasEdWorldZoneStrikeBegin(CActor* actor, const SHit* hit)
{
	if (!s_zones_latched || !actor || actor != g_actor || !hit || !hit->who)
		return false;
	CCustomZone* zone			= smart_cast<CCustomZone*>(hit->who);
	if (!zone || !zone->TasPredicted())
		return false;
	s_strike.zone				= zone;
	s_strike.health				= actor->conditions().GetHealth();
	s_strike.stamina			= actor->conditions().GetPower();
	s_strike.ground_or_wall		= actor_ground_or_wall();
	s_strike.sprint_lost		= actor_sprint_lost();
	s_strike.airborne			= actor->get_physics_airborne();
	return true;
}

void TasEdWorldZoneStrikeEnd(CActor* actor)
{
	CCustomZone* zone			= s_strike.zone;
	s_strike.zone				= 0;
	if (!zone || !actor)
		return;
	// CEntityAlive::CalcCondition applies the hit's cost at once (UpdateCondition).
	const float dh				= actor->conditions().GetHealth() - s_strike.health;
	const float ds				= actor->conditions().GetPower() - s_strike.stamina;
	const CCustomZone::STasFrozen& t	= zone->m_tas;
	const tased::SZoneStrike s	= zone_strike(t);
	const tased::EZoneEdge edge	= tased::ZoneEdge(s);
	const bool mid				= tased::ZoneStrikes(t.p_mid);
	zone_band_add				(s, mid ? dh / t.p_mid : tased::kZoneHealthPerPowerMax, mid ? ds / t.p_mid : tased::kZoneStaminaPerPowerMax);
	const bool cut				= tased::ZoneEdgeUnvouches(edge, s_strike.ground_or_wall, s_strike.sprint_lost);
	Msg							("[tas_editor] zone strike tick=%d zone=%s power=%.6f band=%.6f..%.6f feet=%.3f delivered=1 health=%+.6f stamina=%+.6f edge=%s ground_or_wall=%d airborne=%d sprint_lost=%d tainted=%u%s",
								 TasEdSessionRunTick(), *zone->cName(), t.p_mid, t.p_lo, t.p_hi, t.feet, dh, ds, edge == tased::eZoneEdgeMayMiss ? "maymiss" : "none",
								 s_strike.ground_or_wall ? 1 : 0, s_strike.airborne ? 1 : 0, s_strike.sprint_lost ? 1 : 0, t.tainted, (cut || t.tainted) ? " unvouching" : "");
	// The strike mark (a point notice), then what decides the path: the cut-off on the ground (or with the sprint lost), and
	// a zone whose phase live may not share.
	string128					name;
	_snprintf_s					(name, sizeof(name), _TRUNCATE, edge == tased::eZoneEdgeMayMiss ? "%s|edge" : "%s", *zone->cName());
	TasEdWorldNotice			(eNoticeZoneStrike, name);
	if (cut)
		TasEdWorldNotPredicted	("zonecut", *zone->cName());
	if (t.tainted)
		TasEdWorldNotPredicted	("zonetaint", *zone->cName());
}

void TasEdWorldGetLatch(STasEdTickWorld& tick, Fvector& frozen_at, bool& frozen_at_valid)
{
	tick						= s_tick;
	frozen_at					= s_frozen_at;
	frozen_at_valid				= s_frozen_at_valid;
}

void TasEdWorldSetLatch(const STasEdTickWorld& tick, const Fvector& frozen_at, bool frozen_at_valid)
{
	s_tick						= tick;
	s_frozen_at					= frozen_at;
	s_frozen_at_valid			= frozen_at_valid;
}

void TasEdWorldSetFrozen(bool frozen)
{
	// The loot window mirror stands only in a frozen world (design 2026-12-01-tas-corpse-use-prediction, 1).
	if (!frozen && g_tas_world_frozen && TasLootMirrorOpen())
	{
		Msg						("[tas_editor] loot window mirror closed: the world turned live");
		TasLootMirrorClose		("live");
	}
	g_tas_world_frozen			= frozen ? TRUE : FALSE;
	if (frozen)	SRMDemoNoteFeature	(SRMD_FEATURE_PREDICTION, 0);	// a demo says that the frozen world ran (srm demos, R7)
	// The electra prediction's switch takes effect at a freeze (design 2026-12-06-tas-electra-prediction, A3): the zones'
	// scheduler stamps advance only while they run, so a change in the middle of a frozen world would make every zone due
	// at once. The band of the strikes and the zones' frozen records start empty with the world.
	zones_freeze				(frozen);
	// A grenade blast's waves, pending hits, frozen-made camera shake and blasted set belong to the frozen world that made
	// them (design 2026-12-08-tas-grenade-prediction, N14): emptied in both directions.
	TasEdBlastReset				();
	// The real loot and inventory windows of a frozen world (tas_editor_predict_loot): a fresh frozen UI and the frozen
	// cursor at a freeze, the live windows' state and cursor back at an unfreeze, the exo set (TasFrozenWindows.cpp).
	TasFrozenWindowsWorld		(frozen);
	s_frozen_at_valid			= false;
	if (!frozen || !g_actor)
		return;
	s_frozen_at					= g_actor->Position();
	s_frozen_at_valid			= true;
	CPHMovementControl* movement	= actor_movement();
	if (movement && movement->PHCapture())
		TasEdWorldNotice		(eNoticeCapture, 0);
}

bool TasEdWorldFrozen()
{
	return !!g_tas_world_frozen;
}

void TasEdWorldTakeTick(STasEdTickWorld& out)
{
	out							= s_tick;
	clear_tick					();
}

CPHObject* TasEdWorldActorObject()
{
	CPHMovementControl* movement	= actor_movement();
	return movement ? movement->PHCharacter() : 0;
}

bool TasEdWorldOwnedByActor(CObject* object)
{
	return g_actor && object && (object == g_actor || object->H_Root() == g_actor);
}

// A bit 30 name (core/TasEdPath.h BlastThrowObject, BlastBoomObject, BlastStableObject): "<section>|throw", "<section>|boom|..."
// or, with tas_grenade_stable 1, "<section>|stable|<e>|<h>|<letters>" (the exact hit, design 2026-12-09-tas-grenade-stable,
// S9). Only a throw or an explosion name gives way to a bit 31 hit; the exact hit raises no bit 31.
static bool blast_mark_name(const char* name)
{
	const char* bar				= name ? strchr(name, '|') : 0;
	return bar && (!xr_strcmp(bar, "|throw") || !strncmp(bar, "|boom|", 6));
}

void TasEdWorldNotice(u32 notices, LPCSTR object_name)
{
	// A bit 29 mark of another object than the actor ("<zone>:<object>", the bolt's "<zone>:@wake" and "<zone>:@bolt") cannot
	// name a tick that a not-predicted operation (bit 25) already names: the tick has one name, and bit 29 under the
	// operation's name reads as a strike on the actor (ZoneStrikeHitsActor, CSession::CompareLive). It stays a log line.
	if ((notices & eNoticeZoneStrike) && object_name && strchr(object_name, ':') && (s_tick.notices & eNoticeNotPredicted))
	{
		notices					&= ~(u32)eNoticeZoneStrike;
		if (!notices)
			return;
	}
	s_tick.notices				|= notices;
	if (object_name && object_name[0] && !s_tick.object_name[0])
		strncpy_s				(s_tick.object_name, sizeof(s_tick.object_name), object_name, _TRUNCATE);
	// The moved notice keeps its own name (design 2026-11-27-tas-physics-prediction, 6.3): bit 23's reason names the
	// moved object, also when another named notice came first in the tick.
	// Bit 24 (a dead body touched while it settles, design 2026-12-01-tas-corpse-ragdoll-prediction, 6) names its object the same way,
	// and so does bit 29 (a predicted zone's strike, design 2026-12-06-tas-electra-prediction, E5).
	// A scripted zone's name rides there as "zone|<name>" (design 2026-12-05-tas-editor-hardreload-boot, H5: the reason
	// names the zone) when the tick has no other name for it yet, and gives way to every other name of the tick (the
	// reason then reads without the zone's name).
	const bool zone_named		= !strncmp(s_tick.moved_name, "zone|", 5);
	// Bit 29's strike on the actor ("<zone>", "<zone>|edge", "<zone>|nostrike") takes the name from a strike on another
	// object ("<zone>:<object>", logged as "zone victim"): the live judge reads the tick's strike on the actor from the name
	// (ZoneStrikeHitsActor, CSession::CompareLive).
	const bool victim_named		= (s_tick.notices & eNoticeZoneStrike) && strchr(s_tick.moved_name, ':') && !strchr(s_tick.moved_name, '|');
	const bool actor_strike		= (notices & eNoticeZoneStrike) && object_name && !strchr(object_name, ':');
	// Bits 30 and 31 (a predicted grenade's marks, design 2026-12-08-tas-grenade-prediction, N12) name the tick's object as bit
	// 29 does; a blast hit on the actor (bit 31) takes the name from a throw or explosion mark (bit 30) of the same tick.
	const bool blast_hit		= (notices & eNoticeBlastHit) != 0;
	const bool blast_named		= blast_hit && (s_tick.notices & eNoticeBlast) && blast_mark_name(s_tick.moved_name);
	if ((notices & (eNoticeObjectMoved | eNoticeSettlingContact | eNoticeZoneStrike | eNoticeBlast | eNoticeBlastHit)) && object_name && object_name[0]
		&& (!s_tick.moved_name[0] || zone_named || (victim_named && actor_strike) || blast_named))
		strncpy_s				(s_tick.moved_name, sizeof(s_tick.moved_name), object_name, _TRUNCATE);
	else if ((notices & eNoticeScriptZone) && object_name && object_name[0] && !s_tick.moved_name[0])
		_snprintf_s				(s_tick.moved_name, sizeof(s_tick.moved_name), _TRUNCATE, "zone|%s", object_name);
}

int TasEdSessionRunTick();		// TasEdSession.cpp: the run's cursor (-1 without a session)

void TasEdWorldNotPredicted(LPCSTR kind, LPCSTR name)
{
	string128					text;
	_snprintf_s					(text, sizeof(text), _TRUNCATE, "%s|%s", kind ? kind : "?", name && name[0] ? name : "?");
	// The first bit 25 of the tick names it; a moved or settling name of the same tick (point notices) gives way (its
	// bit is still listed by its short name).
	// The info transfer of a corpse gives way too: it is raised at every loot open, so an operation of the same tick
	// (the death drop of that corpse at the same open) names the tick instead; the info line is still logged.
	const bool info_named		= !strncmp(s_tick.moved_name, "info|", 5);
	const bool info_now			= kind && !xr_strcmp(kind, "info");
	const bool taken			= (s_tick.notices & eNoticeNotPredicted) != 0 && !(info_named && !info_now);
	// The tick's bit 29 came only from marks of other objects than the actor when its name is one of theirs ("<zone>:..."
	// without '|'; a strike on the actor takes the name from them): it goes, so that bit 29 under this operation's name is
	// never read as a strike on the actor. Its log lines stay.
	if (!taken && (s_tick.notices & eNoticeZoneStrike) && strchr(s_tick.moved_name, ':') && !strchr(s_tick.moved_name, '|'))
		s_tick.notices			&= ~(u32)eNoticeZoneStrike;
	s_tick.notices				|= eNoticeNotPredicted;
	if (!s_tick.object_name[0] || (!taken && !strncmp(s_tick.object_name, "info|", 5)))
		strncpy_s				(s_tick.object_name, sizeof(s_tick.object_name), text, _TRUNCATE);
	if (!taken)
		strncpy_s				(s_tick.moved_name, sizeof(s_tick.moved_name), text, _TRUNCATE);
	// One line per operation (the notice marks merge a bit that comes again within kNoticeMarkGapTicks): the tick is the
	// session's run cursor, the sample that takes this latch.
	Msg							("[tas_editor] not predicted tick=%d: %s", TasEdSessionRunTick(), text);
}

void TasEdWorldUiLeftover()
{
	s_tick.notices				|= eNoticeUiLeftover;
	Msg							("[tas_editor] real time ui tick=%d: %s", TasEdSessionRunTick(), tased::UiLeftoverText().c_str());
}

void TasEdWorldUiDoubleClick(unsigned gap)
{
	const unsigned bit			= tased::UiDoubleClickNotice(gap);
	if (!bit)
		return;
	s_tick.notices				|= bit == tased::kNoticeUiDoubleClick ? (u32)eNoticeUiDoubleClick : (u32)eNoticeUiDoubleClickRealTime;
	// The tick's notice object says the gap; an operation that is not predicted (bit 25) keeps the name it gave the tick, a
	// moved or settling name (point notices) gives way.
	if (!(s_tick.notices & eNoticeNotPredicted))
		_snprintf_s				(s_tick.moved_name, sizeof(s_tick.moved_name), _TRUNCATE, "dbclick|%u", gap);
	const int tick				= TasEdSessionRunTick();
	Msg							("[tas_editor] real time ui tick=%d: %s", tick, tased::UiDoubleClickText(tick < 0 ? 0u : (unsigned)tick, gap).c_str());
}

void TasEdWorldFire(u16 weapon_id, LPCSTR section)
{
	if (!TasFrozenWindowsActive() || !TasExoRandomConditionWeapon(weapon_id, section))
		return;
	TasEdWorldNotPredicted		("fire", section);
}

void TasEdWorldCountLua(u32 gate)
{
	++s_tick.lua_suppressed;
	if (gate < eTasLuaGateCount)
		++s_tick.lua_gate[gate];
}

void TasEdWorldCountPhSkipped()
{
	++s_tick.ph_skipped;
}

void TasEdWorldCountEvent()
{
	++s_tick.events_dropped;
	s_tick.notices				|= eNoticeForeignEvent;
}

void TasEdWorldLatchContact(u32 contact)
{
	s_tick.contact				|= contact;
}

// The centre of the actor's physics box in world space; false without a physics character. Shared
// with CLevelChanger::feel_touch_contact (declared there), so both name the same point.
bool TasActorPhysicsCentre(CActor* A, Fvector& out)
{
	if (!A || !A->character_physics_support())
		return false;
	CPHMovementControl* movement	= A->character_physics_support()->movement();
	if (!movement)
		return false;
	movement->Box().getcenter	(out);
	out.add						(A->Position());
	return true;
}

// The radius of the superset sphere (spec 5.2) about the physics box's centre: it contains every
// possible body sphere, from physics state alone, so it is the same in every world.
float TasChangerSupersetRadius()
{
	return changer_sphere_radius();
}

// The radius of the sphere that ends a sticky No: c_tas_sticky_superset_radius plus the weapon term.
float TasChangerStickyRadius()
{
	return c_tas_sticky_superset_radius + weapon_term(g_actor);
}

// The radius of the stand-in sphere of a TAS run's changer contact test: the body's part plus the
// term CActor::Radius adds for the item in hand (the same weapon term as the frozen test's).
float TasChangerStandInRadius(CActor* A)
{
	return c_tas_changer_body_radius + weapon_term(A);
}

void TasEdWorldTestShapes()
{
	CPHMovementControl* movement	= actor_movement();
	if (!movement || !g_pGameLevel)
		return;
	Fsphere						S;
	TasActorPhysicsCentre		(g_actor, S.P);
	S.R							= c_actor_sphere_radius;
	const float changer_radius	= changer_sphere_radius();

	// The near character notice. CActor::UpdateCL skips the resize block in the frozen world but
	// does not raise this notice: it runs over the actor's touch list, which follows the actor's
	// visual sphere, and a render changes that sphere (the bones), so the tick of the notice would
	// depend on how many frames were drawn. It is decided here from the physics positions alone, so
	// that a re-run raises it on the same tick.
	const bool actor_character	= movement->CharacterExist();
	Fvector						actor_position;
	actor_position.set			(0.f, 0.f, 0.f);
	if (actor_character)
		movement->GetCharacterPosition	(actor_position);
	// Raised after the loop, so that the name of a shape the actor touches on the same tick wins (the
	// first named notice of a tick names the object).
	CObject* near_object		= 0;

	const u32 count				= Level().Objects.o_count();
	for (u32 i = 0; i < count; ++i)
	{
		CObject* object			= Level().Objects.o_get_by_iterator(i);
		if (!object || object->getDestroy())
			continue;
		if (!near_object && actor_character && near_character(object, actor_position))
			near_object			= object;
		// A predicted zone's per-tick checks (design 2026-12-06-tas-electra-prediction, A6, A9).
		if (CCustomZone* zone = smart_cast<CCustomZone*>(object))
			if (zone->TasPredicted())
				zone_tick		(zone);
		const u32 notice		= shape_notice(object);
		if (!notice)
			continue;
		Fsphere					T = S;
		if (notice == eNoticeLevelChanger)
			T.R					= changer_radius;
		if (notice == eNoticeAnomaly)
		{
			// The game adds the actor to a zone only when the actor's feet point is inside the zone's shapes
			// (CActor::feel_touch_on_contact, which the zones' feel_touch_contact call after CCF_Shape::Contact
			// with the visual sphere). That test is called here as it is: it is a necessary condition of the
			// live membership and a function of the actor's position alone, and it runs on every tick while the
			// game tests only on the zone's scheduled update, so the notice never comes after the live entry.
			// The visual sphere's part is left out: the frozen world computes no bones (see the changer below).
			// Every object of the level is a candidate here, so no zone that could hold the feet is missed.
			if (!g_actor->feel_touch_on_contact(object))
				continue;
		}
		else if (!sphere_touches(object, T))
			continue;
		if (notice == eNoticeScriptZone && restrictor_logic_dead(object))
			continue;
		if (notice == eNoticeLevelChanger)
		{
			// While a changer must be touched exactly (levelchange(0) waits, or a refused changer is still
			// sticky) the game's own contact test decides and this approximation raises nothing at all.
			if (TASLevelChangeExactContact())
				continue;
			// The approximate contact answers no gate: a waiting levelchange(1) gate stays waiting (inputs held,
			// the prediction runs on untrusted), because the sphere touches some ticks before the game's shape
			// does and resolving the gate here would stop the script too early. It is a default touch: the
			// changer notice with the approximate approved mark.
			TasEdWorldNotice	(eNoticeLevelChangeApproved, 0);
		}
		TasEdWorldNotice		(notice, *object->cName());
	}
	if (near_object)
		TasEdWorldNotice		(eNoticeNearCharacter, *near_object->cName());

	// A capture started on a frozen tick (one held when the world was frozen is noticed there).
	if (movement->PHCapture())
		TasEdWorldNotice		(eNoticeCapture, 0);

	if (s_frozen_at_valid && ai().get_alife() && g_actor->Position().distance_to(s_frozen_at) > ai().alife().online_distance())
		TasEdWorldNotice		(eNoticeBeyondOnline, 0);

	// The band of the strikes' health and stamina against the actor's movement gates (design 2026-12-06-tas-electra-prediction, A6).
	zone_gates_tick				();
}

void TasEdWorldLogChangerContact()
{
	CPHMovementControl* movement	= actor_movement();
	if (!movement || !g_actor || !g_actor->Visual())
		return;
	Fvector						physics, visual;
	TasActorPhysicsCentre		(g_actor, physics);
	g_actor->Center				(visual);
	const float offset			= physics.distance_to(visual);
	const float radius			= g_actor->Radius();
	PIItem item					= g_actor->inventory().ActiveItem();
	Msg							("[tas_editor] changer contact: actor sphere offset=%.3f radius=%.3f reach=%.3f item=%s weapon=%.3f frozen_radius=%.3f stand_in=%.3f airborne=%d", offset, radius,
								offset + radius, item ? *item->object().cNameSect() : "-", weapon_radius(), changer_sphere_radius(), TasChangerStandInRadius(g_actor), g_actor->get_physics_airborne() ? 1 : 0);
	FlushLog					();
}

void TasEdWorldShot()
{
	TasEdWorldNotice			(eNoticeShot, 0);
}

void TasEdWorldWeaponNotRun(u32 what)
{
	if (what == eTasEdNotRunReload)
		TasEdWorldNotice		(eNoticeReload, 0);
	else if (what == eTasEdNotRunLauncher)
		TasEdWorldNotice		(eNoticeLauncher, 0);
}

void TasEdWorldThrow(const STasEdThrow& t)
{
	// Outside an editor session nobody takes the latch's throws: nothing is recorded, so that the live
	// game outside the editor (and vanilla) is left as it is.
	if (!g_tas_editor_session)
		return;
	if (s_tick.throw_count < c_tas_throws_per_tick)
		s_tick.throws[s_tick.throw_count++]	= t;
	else
	{
		Msg						("[tas_editor] throw dropped: more than %u throws in one tick (section %s)", c_tas_throws_per_tick, t.section);
		FlushLog				();
	}
	// The notice says that the sample's tick threw, also when the record itself was dropped.
	if (!g_tas_world_frozen)
		return;
	// With tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N4, N12) a grenade's flight and explosion
	// are predicted: the throw is the point mark of bit 30 "<section>|throw" in place of bit 21.
	if (t.kind == eTasEdThrowGrenade && TasFrozenGrenadesActive())
		TasEdWorldNotice		(eNoticeBlast, tased::BlastThrowObject(t.section).c_str());
	else
		TasEdWorldNotice		(t.kind == eTasEdThrowGrenade ? eNoticeGrenade : eNoticeBolt, 0);
	// A throw reads the camera, which an explosion's shake with an uncertain start can bend (N11).
	LPCSTR shake				= 0;
	if (TasFrozenGrenadesActive() && TasEdBlastShakeUncertain(shake))
	{
		Msg						("[tas_editor] grenade shake tick=%d: the throw of %s reads a camera an uncertain blast's shake can bend (%s)", TasEdSessionRunTick(),
								 t.section, shake ? shake : "-");
		TasEdWorldNotPredicted	("nadefuse", shake);
	}
}

namespace
{
	// The grenades of a section the actor carries. The ones the frozen world has thrown are among them,
	// because the frozen world neither destroys a thrown grenade nor moves it out of the inventory.
	u32 grenades_carried(const shared_str& section)
	{
		u32 carried					= 0;
		TIItemContainer& all		= g_actor->inventory().m_all;
		for (TIItemContainer::iterator it = all.begin(); it != all.end(); ++it)
			if (*it && !xr_strcmp((*it)->object().cNameSect(), section))
				++carried;
		return carried;
	}

	// The grenades of a section the frozen world has thrown since it was frozen (0 for a section it has
	// not counted).
	u32 grenades_used(const shared_str& section)
	{
		for (u32 e = 0; e < s_used_grenades.count; ++e)
			if (!xr_strcmp(s_used_grenades.e[e].section, *section))
				return s_used_grenades.e[e].used;
		return 0;
	}

	// A grenade of the section that the frozen world has not used up yet: live, the same object would
	// have been destroyed for each one thrown, so these are the ones live still carries.
	bool grenades_remain(const shared_str& section)
	{
		return grenades_carried(section) > grenades_used(section);
	}

	// Live, the throw's end puts the next grenade in the slot (CGrenade::PutNextToSlot): first another one
	// of the same section from the ruck (CInventory::Same), else any item of the ruck made for the same
	// slot that is a grenade (CInventory::SameSlot). This is the second search: a grenade of another
	// section in the ruck that the frozen world has not used up. A non-grenade item made for the grenade
	// slot, which live's SameSlot could return first and then not slot, is not modelled: the game's
	// grenade slot holds only grenades.
	bool other_grenade_slottable(CInventoryItem& thrown)
	{
		TIItemContainer& ruck		= g_actor->inventory().m_ruck;
		for (TIItemContainer::iterator it = ruck.begin(); it != ruck.end(); ++it)
		{
			if (!*it || *it == &thrown || (*it)->GetSlot() != thrown.GetSlot())
				continue;
			if (!smart_cast<CGrenade*>(*it) || !xr_strcmp((*it)->object().cNameSect(), thrown.object().cNameSect()))
				continue;
			if (grenades_remain((*it)->object().cNameSect()))
				return true;
		}
		return false;
	}
}

u32 TasEdWorldGrenadesThrown(CObject* grenade)
{
	if (!g_tas_world_frozen || !grenade)
		return 0;
	return grenades_used(grenade->cNameSect());
}

bool TasEdWorldGrenadeSpent(CObject* grenade)
{
	if (!g_tas_world_frozen || !grenade || !g_actor)
		return false;
	CInventoryItem* item		= smart_cast<CInventoryItem*>(grenade);
	if (!item)
		return false;
	return !grenades_remain(grenade->cNameSect()) && !other_grenade_slottable(*item);
}

bool TasEdWorldGrenadeSlotSpent()
{
	if (!g_tas_world_frozen || !g_actor)
		return false;
	// Live's slot still holds the thrown grenade until its own hide ends (CGrenade::State, MS_HIDDEN, where
	// PutNextToSlot uses it up), however early the active slot left it: the hide's first frame already lets
	// the inventory switch the active slot (CMissile::OnHiddenItem). Within that hide a press of the slot's
	// key still finds the grenade, and re-draws it in both worlds, so the slot counts as spent for the pulse
	// only once that hide has marked it empty (TasEdWorldGrenadeEmptied).
	CInventory& inv				= g_actor->inventory();
	CGrenade* grenade			= smart_cast<CGrenade*>(inv.m_slots[GRENADE_SLOT].m_pIItem);
	if (!grenade || !s_used_grenades.emptied[0] || xr_strcmp(s_used_grenades.emptied, *grenade->cNameSect()))
		return false;
	return TasEdWorldGrenadeSpent(grenade);
}

void TasEdWorldGrenadeEmptied(CObject* grenade)
{
	if (!g_tas_world_frozen || !grenade)
		return;
	strncpy_s					(s_used_grenades.emptied, sizeof(s_used_grenades.emptied), *grenade->cNameSect(), _TRUNCATE);
}

bool TasEdWorldGrenadeUsed(CObject* grenade, bool log_empty_hands)
{
	// Live, the game uses the grenade up itself; only a frozen world counts (design 2026-11-27, 3.3).
	if (!g_tas_world_frozen || !grenade || !g_actor)
		return true;
	LPCSTR section				= *grenade->cNameSect();
	// The grenades of this section the actor carries, the thrown one among them (grenades_carried).
	const u32 carried			= grenades_carried(grenade->cNameSect());
	u32 e						= 0;
	while (e < s_used_grenades.count && xr_strcmp(s_used_grenades.e[e].section, section))
		++e;
	if (e == s_used_grenades.count)
	{
		if (s_used_grenades.count == sizeof(s_used_grenades.e) / sizeof(s_used_grenades.e[0]))
		{
			// No room to count this section: the run cannot know how many remain, so it ends here, as
			// it would at the last one.
			Msg					("[tas_editor] grenade use not counted: more than %u grenade sections (section %s)", s_used_grenades.count, section);
			FlushLog			();
			TasEdWorldStopRun	("too many grenade kinds are thrown: the live game changes the item in hand");
			return false;
		}
		strncpy_s				(s_used_grenades.e[e].section, sizeof(s_used_grenades.e[e].section), section, _TRUNCATE);
		s_used_grenades.e[e].used	= 0;
		++s_used_grenades.count;
	}
	const u32 used				= ++s_used_grenades.e[e].used;
	// Three cases after the throw of a grenade (design 2026-11-27-tas-fire-zoom-prediction, 3.3). (A) The
	// inventory holds more of its section than the frozen world has thrown: the same object stands in for
	// the next one (CGrenade::OnAnimationEnd). (B) It was the last of its section and no other grenade could
	// be slotted (TasEdWorldGrenadeSpent): live empties the hands at the throw's end, and so does the frozen
	// world (CGrenade::State, MS_HIDDEN), so the run goes on. (C) Live would slot a grenade of another
	// section, another object, which the frozen world cannot put in hand, so the run ends there.
	// used can exceed carried only by a throw counted on top of the last one (the counts are unsigned and only
	// compared, never subtracted): none of the section remains then either, case B or C as for the last one.
	if (carried > used)
		return true;
	CInventoryItem* item		= smart_cast<CInventoryItem*>(grenade);
	if (item && !other_grenade_slottable(*item))
	{
		// A throw by a Deactivate while primed keeps the item switched to in hand in both worlds, so the
		// hands are not empty after it and only the throw of the last one is logged.
		if (log_empty_hands)
			Msg					("[tas_editor] the last %s is thrown: the hands are empty after the throw", section);
		else
			Msg					("[tas_editor] the last %s is thrown", section);
		FlushLog				();
		return true;
	}
	string128					reason;
	sprintf_s					(reason, "the last %s is thrown: the live game changes the item in hand", section);
	TasEdWorldStopRun			(reason);
	return false;
}

void TasEdWorldFreezeCountThrown()
{
	// A live world frozen inside a grenade's throw window: the live CGrenade::Throw set m_thrown, and live the
	// grenade is used up at MS_HIDDEN, after the throw's end. Frozen, the end shows the same grenade again
	// (CGrenade::OnAnimationEnd), which the frozen world counts only for its own throws (CGrenade::Throw); so
	// the grenade that was really thrown would come back uncounted and could be thrown once more. It is
	// counted here once, as a frozen throw is (TasEdWorldGrenadeUsed: the last one of its section empties
	// the hands at the throw's end, or requests the item horizon when live would slot another section).
	// m_thrown is private to CGrenade; its one friend is the savestate's visitor, whose capture of a grenade
	// writes m_thrown as its first field (SStateAccess::Grenade), so that is read here.
	if (!g_tas_world_frozen || !g_actor)
		return;
	// With tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N3) a grenade frozen inside a live throw
	// window is used up by its own MS_HIDDEN as live: nothing is counted.
	if (TasFrozenGrenadesActive())
		return;
	TIItemContainer& all		= g_actor->inventory().m_all;
	for (TIItemContainer::iterator it = all.begin(); it != all.end(); ++it)
	{
		CGrenade* grenade		= *it ? smart_cast<CGrenade*>(*it) : 0;
		if (!grenade)
			continue;
		xr_vector<u8>			bytes;
		tased::CStateIO			io(tased::eModeCapture, &bytes, 0, 0, 0, 0);
		tased::SStateAccess::Grenade	(io, *grenade);
		if (bytes.empty() || !bytes[0])
			continue;
		Msg						("[tas_editor] grenade %s frozen in its live throw window: counted as used", *grenade->cNameSect());
		FlushLog				();
		TasEdWorldGrenadeUsed	(grenade);
	}
}

void TasEdWorldStopRun(LPCSTR reason)
{
	// The first request of a tick names the stop, as the first named notice names the object.
	if (reason && reason[0] && !s_tick.stop_reason[0])
		strncpy_s				(s_tick.stop_reason, sizeof(s_tick.stop_reason), reason, _TRUNCATE);
}

void TasEdWorldLatchGhost(const STasEdGhostSample& sample)
{
	// At most one sample per flying ghost per tick, and at most c_tas_ghosts_max ghosts fly (design
	// 2026-11-27-tas-physics-prediction, 4.3): the bound never drops a sample, it only guards the array.
	if (s_tick.ghost_count < c_tas_ghosts_max)
		s_tick.ghosts[s_tick.ghost_count++]	= sample;
	// A projectile inside a predicted zone (design 2026-12-06-tas-electra-prediction, A9).
	zone_ghost_check			(sample);
}

void TasEdWorldSetSeedOrigin()
{
	s_seed_origin				= g_pGameLevel ? Level().timeServer_Async() : 0;
}

s32 TasEdWorldFrozenSeed(u32 stream)
{
	// The shot and zoom seeds of a frozen world are a function of the logical clock counted from the session's
	// path origin (design 2026-11-27, 2 and 3.4), each with a stream of its own. The live game seeds them from the
	// clock itself, whose absolute value differs per boot; counted from the takeover of the boot it is equal at the
	// same point of the path in every run and every boot, so that a re-run after a reset by reload draws the same
	// recoil. A checkpoint restores the clock exactly and the origin stays within the boot, so a re-run from a
	// checkpoint reads the same value at every press and release, the replayer's force-release at a program start
	// included. (The session's tick, which the seed was taken from before, is session state that no checkpoint
	// restores and that was set only at the frame's top and after a tick: a dispatch after a restore in the same
	// frame read the tick of the run left behind.)
	const u32 clock				= g_pGameLevel ? Level().timeServer_Async() : s_seed_origin;
	const uint32_t s			= stream == eTasEdSeedZoom ? c_tas_seed_stream_zoom : c_tas_seed_stream_shot;
	return s32(tas_tick_seed((unsigned long long)(u32)(clock - s_seed_origin), s));
}

bool TasEdWorldObjectPos(u16 id, float out_pos[3])
{
	// A pure read for the live flight track (design 2026-11-27, 5.6): a thrown object is gone once it
	// exploded or its lifetime ended.
	if (!g_pGameLevel)
		return false;
	CObject* object				= Level().Objects.net_Find(id);
	if (!object || object->getDestroy())
		return false;
	if (g_tas_world_frozen)
	{
		// The frozen world runs no shedule_Update, so a thrown missile is never destroyed there (Missile.cpp:209-219):
		// it is gone at its destroy time as live, or once it left the set for good (design
		// 2026-11-27-tas-physics-prediction, 4.1: a live-part projectile's track ends at its destroy time, joined or
		// asleep).
		CMissile* missile		= smart_cast<CMissile*>(object);
		if (missile && !missile->H_Parent() && missile->destroy_time() <= Level().timeServer())
			return false;
		const xr_vector<u16>& never	= TasEdPhysNever();
		if (std::find(never.begin(), never.end(), id) != never.end())
			return false;
	}
	else if (g_tas_editor_predict_grenades)
	{
		// A live throw's track ends on the frame its grenade explodes (design 2026-12-08-tas-grenade-prediction, N4), as the
		// predicted flight ends on its explosion's sample, not when the hidden object is destroyed seconds later. The console
		// variable, not the latch (the world is live); with it 0 the track is as before.
		CMissile* missile		= smart_cast<CMissile*>(object);
		CExplosive* explosive	= missile ? missile->cast_explosive() : 0;
		if (explosive && explosive->TasExploding())
			return false;
	}
	const Fvector& P			= object->Position();
	out_pos[0]					= P.x;
	out_pos[1]					= P.y;
	out_pos[2]					= P.z;
	return true;
}

void TasEdWorldGetUsedGrenades(STasEdUsedGrenades& out)
{
	out							= s_used_grenades;
}

void TasEdWorldSetUsedGrenades(const STasEdUsedGrenades& in)
{
	s_used_grenades				= in;
}

void TasEdWorldResetUsedGrenades()
{
	ZeroMemory					(&s_used_grenades, sizeof(s_used_grenades));
}
