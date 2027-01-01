#include "stdafx.h"
#include "TasEdBlast.h"
#include "TasEdPhysics.h"
#include "TasEdWorld.h"
#include "../Level.h"
#include "../Actor.h"
#include "../ActorEffector.h"
#include "../ActorCondition.h"
#include "../Explosive.h"
#include "../entity_alive.h"
#include "../PhysicsShell.h"
#include "../PhysicsShellHolder.h"
#include "../PHWorld.h"
#include "../CharacterPhysicsSupport.h"
#include "../PHMovementControl.h"
#include "../PHShell.h"
#include "../PHCharacter.h"
#include "../Inventory.h"
#include "../inventory_item.h"
#include "../Hit.h"
#include "../actor_defs.h"
#include "../TasFrozenWindows.h"
#include "../TasEventLog.h"
#include "../../SkeletonCustom.h"
#include "../../TASEditorHost.h"
#include "../../TASLockstepMath.h"
#include "core/TasEdBlastBand.h"
#include "core/TasEdZoneBand.h"
#pragma warning(disable: 4995)
#include "core/TasEdPath.h"

extern CPHWorld*	ph_world;
extern BOOL			g_tas_grenade_stable;	// console_commands.cpp (design 2026-12-09-tas-grenade-stable, S1), read where it is used
int		TasEdSessionRunTick		();		// TasEdSession.cpp: the run's cursor (-1 without a session)

// The blast of a predicted grenade (design 2026-12-08-tas-grenade-prediction, N7 to N11, N14). See TasEdBlast.h.

namespace
{
	const char* const	c_log_prefix			= "[tas_editor]";
	// The private stream of the effect's ::Random draws (N8): seeded from the physics world's scheduled steps and the ghost's
	// serial, so that a re-run and a restore draw the same, and saved and put back around the draws.
	const uint32_t		c_tas_seed_stream_blast	= 0x424C5354u;	// 'BLST'
	// Three entries a frame, as CExplosive::ExplodeWaveProcess (BLASTED_OBJ_PROCESSED_PER_FRAME).
	const u32			c_wave_per_frame		= 3;
	// A pending hit lands one frame after the wave sent it (the server's delayed queue); one older than this never landed
	// (never expected) and is dropped by the capture's check with a log line.
	const u32			c_hit_stale_ticks		= 8;

	// An entry of a blasted list (N8, N9): the actor; a living character (counted, can shadow rays); an object whose push is
	// noticed when the wave reaches it (a joined physics object, an explosive); any other object (counted; a loose shell's id
	// went into the blasted set); another ghost in flight (counted, nadeobj raised at the explosion).
	enum EEntry { eEntryActor = 0, eEntryCharacter, eEntryNotice, eEntryCounted, eEntryGhost };
	struct SEntry { u32 kind; u16 id; u32 ghost; char name[48]; };
	// The blast of one exploded ghost: the resolved explosion (position and box size after the box), its list, in the
	// query's order with the processed entries popped from the back, and the actor's place in it.
	struct SBlast
	{
		u32					serial;
		char				section[32];
		u16					item_id;
		bool				fuse_edge;
		Fvector				pos;
		Fvector				size;
		u32					n;				// the list's size at the explosion
		xr_vector<SEntry>	list;
		bool				tainted;		// a living character is in the list
		bool				member_edge;	// the actor's membership is undecided (m)
		u32					others;			// the list's other entries when the actor is a member
	};
	xr_vector<SBlast>		s_blasts;
	// A hit the wave sent to the actor, until it lands in CActor::Hit (N8).
	struct SPendingHit
	{
		u32		serial;
		char	section[32];
		u16		item_id;
		float	effect, lo, hi;
		u32		slot, others;
		bool	q, m, t, b, s, f, z;
		u32		tick;
		// tas_grenade_stable 1 (design 2026-12-09-tas-grenade-stable, S9): the exact hit of CExplosive::TasStableBlastAt;
		// lo = hi = effect, b, s and z false, t the letter of round 2 ruling 2 (a living character in the blast).
		bool	stable;
	};
	xr_vector<SPendingHit>	s_pending;
	// The landing CActor::Hit runs (TasEdBlastHitBegin .. End): within one call, never across a tick.
	// hdir: pvCompress of the received hit's dir (design 2026-12-09-tas-grenade-stable, round 2 ruling 6).
	struct SLanding { bool frozen; bool live; SPendingHit rec; float health, stamina, power, impulse; bool ground; u16 hdir; };
	SLanding				s_landing;
	// The blasted set (N9).
	xr_vector<u16>			s_blasted;
	// The actor's effExplodeHit effectors a frozen explosion made (N11): only these are removed by a reset or a restore, so a
	// live explosion's shake survives an advance's freeze and a live run's start. edge: its ghost's fuse was uncertain.
	struct SShake { CEffectorCam* cam; CEffectorPP* pp; bool edge; char section[32]; };
	SShake					s_shake;
	// A blast hit landed on the actor in this frozen world (TasEdBlastLaunched).
	bool					s_launched = false;
	// The bodies the explosion box may move that the frozen world neither simulates nor joins (TasEdBlastHoldBodies): their
	// state before the box. shell: a foreign shell (its savestate bytes); character: a living character's physics character
	// (its position, velocity and activity); the holder's XFORM for both.
	struct SHeld
	{
		u16						id;
		char					name[48];
		CPhysicsShellHolder*	holder;
		CPHShell*				shell;
		CPHCharacter*			character;
		xr_vector<u8>			bytes;
		Fvector					pos, vel;
		bool					active;
		Fmatrix					xform;
	};
	xr_vector<SHeld>		s_held;
	struct SBlastInit { SBlastInit() { ZeroMemory(&s_landing, sizeof(s_landing)); ZeroMemory(&s_shake, sizeof(s_shake)); } } s_blast_init;

	CGameObject* object_by_id(u16 id)
	{
		return g_pGameLevel ? smart_cast<CGameObject*>(Level().Objects.net_Find(id)) : 0;
	}

	float section_float(LPCSTR section, LPCSTR line)
	{
		return section && section[0] && pSettings->section_exist(section) && pSettings->line_exist(section, line) ? pSettings->r_float(section, line) : 0.f;
	}

	int section_int(LPCSTR section, LPCSTR line)
	{
		return section && section[0] && pSettings->section_exist(section) && pSettings->line_exist(section, line) ? pSettings->r_s32(section, line) : 0;
	}

	bool joined(u16 id)
	{
		const xr_vector<STasEdJoined>& set	= TasEdPhysJoined();
		for (u32 i = 0; i < (u32)set.size(); ++i)
			if (set[i].id == id)
				return true;
		return false;
	}

	// The stance of the stand-in (N8): crouching, else standing; a climb uses the standing set (letter s).
	bool actor_crouch(bool& climb)
	{
		const u32 state			= g_actor->get_mstate();
		climb					= (state & mcClimb) != 0;
		return !climb && (state & mcCrouch) != 0;
	}

	// The hands' state of the stand-in (fixer round 2): no active item (the arms hang behind; standing takes its own centre).
	bool actor_empty_hands()
	{
		return g_actor && !g_actor->inventory().ActiveItem();
	}

	void stand_in_centre(const tased::SBlastStandIn& s, Fvector& out)
	{
		Fvector					local;
		local.set				(s.centre[0], s.centre[1], s.centre[2]);
		g_actor->XFORM().transform_tiny	(out, local);
	}

	CPHMovementControl* actor_movement()
	{
		CCharacterPhysicsSupport* support	= g_actor ? g_actor->character_physics_support() : 0;
		return support ? support->movement() : 0;
	}

	bool actor_character(Fvector& pos, Fvector& vel)
	{
		CPHMovementControl* movement	= actor_movement();
		if (!movement || !movement->CharacterExist())
			return false;
		movement->GetCharacterPosition	(pos);
		movement->GetCharacterVelocity	(vel);
		return true;
	}

	bool actor_ground_or_wall()
	{
		CPHMovementControl* movement	= actor_movement();
		return movement && (movement->Environment() == CPHMovementControl::peOnGround || movement->Environment() == CPHMovementControl::peAtWall);
	}

	// The shake a frozen explosion made is alive while the actor's effExplodeHit camera effector is still the one it added
	// (the manager holds one effector of a type and deletes it when its animation ends).
	bool shake_alive()
	{
		if (!g_actor || !g_pGameLevel || !s_shake.cam)
			return false;
		return g_actor->Cameras().GetCamEffector((ECamEffectorType)effExplodeHit) == s_shake.cam;
	}

	void shake_remove()
	{
		if (g_actor && g_pGameLevel && (s_shake.cam || s_shake.pp))
		{
			CCameraManager& cameras	= g_actor->Cameras();
			if (s_shake.cam && cameras.GetCamEffector((ECamEffectorType)effExplodeHit) == s_shake.cam)
			{
				cameras.RemoveCamEffector	((ECamEffectorType)effExplodeHit);
				Msg					("%s grenade shake removed (made in a frozen tick, %s)", c_log_prefix, s_shake.section);
			}
			if (s_shake.pp && cameras.GetPPEffector((EEffectorPPType)effExplodeHit) == s_shake.pp)
				cameras.RemovePPEffector	((EEffectorPPType)effExplodeHit);
		}
		ZeroMemory				(&s_shake, sizeof(s_shake));
	}

	void blasted_add(u16 id, LPCSTR name)
	{
		if (std::find(s_blasted.begin(), s_blasted.end(), id) != s_blasted.end())
			return;
		if (s_blasted.size() >= c_tas_blasted_max)
		{
			// Review round 3 (e): the set is full; the push of this object is noticed now.
			Msg					("%s grenade blasted set full (%u ids): the push on %s is noticed at once", c_log_prefix, c_tas_blasted_max, name);
			TasEdWorldNotPredicted	("nadepush", name);
			return;
		}
		s_blasted.push_back		(id);
	}

	// The name of the bit 25 kind nadehit (N12): "<section>[ q<slot>/<others>][ m][ z]", at most 55 characters.
	void nadehit_name(LPSTR out, u32 size, LPCSTR section, bool q, u32 slot, u32 others, bool m, bool z)
	{
		string64				q_text;
		q_text[0]				= 0;
		if (q)
			sprintf_s			(q_text, sizeof(q_text), " q%u/%u", slot, others);
		string64				name;
		_snprintf_s				(name, sizeof(name), _TRUNCATE, "%s%s%s%s", section, q_text, m ? " m" : "", z ? " z" : "");
		name[55]				= 0;
		strncpy_s				(out, size, name, _TRUNCATE);
	}

	// The actor's entry of a wave with tas_grenade_stable 1 (design 2026-12-09-tas-grenade-stable, S9): the centre and the
	// effect from CExplosive::TasStableBlastAt, the live game's own function (the frozen world computes nothing of its own);
	// no sample calls, no private seed, the band one point, no 'mixed' case. The game's own hit as before.
	void wave_actor_stable(SBlast& b, u32 slot, CExplosive* explosive)
	{
		Fvector					centre;
		centre.set				(0.f, 0.f, 0.f);
		float effect			= 0.f;
		CExplosive::STasStableInfo	info;
		ZeroMemory				(&info, sizeof(info));
		if (!explosive->TasStableBlastAt(g_actor, b.pos, b.size, centre, effect, info))
		{
			Msg					("%s grenade blast tick=%d serial=%u: the actor is no CActor, no hit", c_log_prefix, TasEdSessionRunTick(), b.serial);
			return;
		}
		float power = 0.f, impulse = 0.f;
		Fvector					dir;
		dir.set					(0.f, 0.f, 0.f);
		const bool sent			= explosive->TasBlastHit(g_actor, b.pos, centre, effect, power, impulse, dir);
		const bool q			= b.others >= 3;
		const bool m			= b.member_edge;
		if (sent)
		{
			SPendingHit			r;
			ZeroMemory			(&r, sizeof(r));
			r.serial			= b.serial;
			strncpy_s			(r.section, sizeof(r.section), b.section, _TRUNCATE);
			r.item_id			= b.item_id;
			r.effect			= effect;
			r.lo				= effect;
			r.hi				= effect;
			r.slot				= slot;
			r.others			= b.others;
			r.q					= q;
			r.m					= m;
			r.t					= b.tainted;
			r.f					= b.fuse_edge;
			r.stable			= true;
			r.tick				= TasEdPhysTick();
			s_pending.push_back	(r);
		}
		const float l[3]		= { info.local.x, info.local.y, info.local.z };
		const tased::EBlastBox cls	= tased::BlastBoxClass(tased::BlastStandIn(info.crouch, info.empty), l);
		if (g_tas_event_log)
		{
			PIItem active		= g_actor->inventory().ActiveItem();
			TasEventNadeBlastActor	(slot, b.n, effect, info.box.min, info.box.max, centre, info.local, info.inside, info.crouch,
								 active ? *active->object().cNameSect() : "-", power, impulse, dir, g_actor->Position(), -1.f, true, 0, info.in_hash);
		}
		Msg						("%s grenade blast tick=%d serial=%u actor slot=%u others=%u effect=%.4f lo=%.4f hi=%.4f inside=%s crouch=%d empty=%d tainted=%d queue=%d member=%s calls=0 above=0 sent=%d power=%.4f impulse=%.4f raw=%.6f stable=1",
								 c_log_prefix, TasEdSessionRunTick(), b.serial, slot, b.others, effect, effect, effect,
								 cls == tased::eBlastInside ? "in" : cls == tased::eBlastOutside ? "out" : "edge", info.crouch ? 1 : 0, info.empty ? 1 : 0,
								 b.tainted ? 1 : 0, q ? 1 : 0, m ? "edge" : "in", sent ? 1 : 0, power, impulse, info.raw);
	}

	// The actor's entry of a wave (N8): the effect with the stand-in box, the game's own hit, the pending record.
	void wave_actor(SBlast& b, u32 slot)
	{
		if (!g_actor)
			return;
		CGameObject* item		= object_by_id(b.item_id);
		CExplosive* explosive	= item ? item->cast_explosive() : 0;
		if (!explosive)
		{
			Msg					("%s grenade blast tick=%d serial=%u: the lending item %u is gone, no hit", c_log_prefix, TasEdSessionRunTick(), b.serial, (u32)b.item_id);
			return;
		}
		// The live scope of CExplosive::TasStableBlast (S2): the living actor that is the level's current entity (the initiator
		// test has no frozen twin: the lending item has none). A dead actor takes the vanilla prediction, as live.
		if (g_tas_grenade_stable && g_actor->g_Alive() && static_cast<CObject*>(g_actor) == Level().CurrentEntity())
		{
			wave_actor_stable	(b, slot, explosive);
			return;
		}
		bool climb				= false;
		const bool crouch		= actor_crouch(climb);
		const bool empty		= actor_empty_hands();
		const tased::SBlastStandIn& s	= tased::BlastStandIn(crouch, empty);
		Fvector					centre;
		stand_in_centre			(s, centre);
		Fmatrix					inv;
		inv.invert				(g_actor->XFORM());
		Fvector					local;
		inv.transform_tiny		(local, b.pos);
		const float l[3]		= { local.x, local.y, local.z };
		const tased::EBlastBox cls	= tased::BlastBoxClass(s, l);
		const bool mean_holds	= tased::BlastMeanBoxHolds(s, l);
		// Outside the outer box the game's function with the mean box, between the boxes with the inner box; inside, the
		// effect is 1 in every live run and nothing is drawn.
		Fbox					box;
		if (cls == tased::eBlastOutside)
			box.set				(s.mean_min[0], s.mean_min[1], s.mean_min[2], s.mean_max[0], s.mean_max[1], s.mean_max[2]);
		else
			box.set				(s.in_min[0], s.in_min[1], s.in_min[2], s.in_max[0], s.in_max[1], s.in_max[2]);
		float					samples[tased::kBlastSamples];
		u32						n = 0;
		if (cls != tased::eBlastInside)
		{
			CRandom				saved;
			CopyMemory			((void*)&saved, (const void*)&::Random, sizeof(saved));
			const u64 steps		= ph_world ? ph_world->TASScheduledSteps() : 0;
			::Random.seed		(s32(tas_tick_seed(steps, c_tas_seed_stream_blast ^ (b.serial * 0x9E3779B1u))));
			for (n = 0; n < tased::kBlastSamples; ++n)
				samples[n]		= explosive->TasBlastEffect(g_actor, b.pos, b.size, box);
			CopyMemory			((void*)&::Random, (const void*)&saved, sizeof(saved));
		}
		const tased::SBlastEffect band	= tased::BlastEffectBand(cls, mean_holds, samples, n);
		// Review round 3 (c): whether the hit exists is decided by the raw calls against vanilla's send threshold.
		const float blast		= explosive->TasBlastPower();
		const float blast_impulse	= explosive->TasBlastImpulse();
		u32 above				= 0;
		for (u32 i = 0; i < n; ++i)
			if (blast_impulse * samples[i] > .001f || blast * samples[i] > 0.001)
				++above;
		const bool mixed		= n && above && above < n;
		float power = 0.f, impulse = 0.f;
		Fvector					dir;
		dir.set					(0.f, 0.f, 0.f);
		const bool sent			= explosive->TasBlastHit(g_actor, b.pos, centre, band.effect, power, impulse, dir);
		const bool q			= b.others >= 3;
		const bool m			= b.member_edge;
		if (sent)
		{
			SPendingHit			r;
			ZeroMemory			(&r, sizeof(r));
			r.serial			= b.serial;
			strncpy_s			(r.section, sizeof(r.section), b.section, _TRUNCATE);
			r.item_id			= b.item_id;
			r.effect			= band.effect;
			r.lo				= band.lo;
			r.hi				= band.hi;
			r.slot				= slot;
			r.others			= b.others;
			r.q					= q;
			r.m					= m;
			r.t					= b.tainted;
			r.b					= cls == tased::eBlastEdge;
			r.s					= climb;
			r.f					= b.fuse_edge;
			r.z					= mixed;
			r.tick				= TasEdPhysTick();
			s_pending.push_back	(r);
		}
		else if (mixed)
		{
			// Live may hit (some calls pass the threshold), the prediction does not: no landing to mark it on.
			string64			name;
			nadehit_name		(name, sizeof(name), b.section, q, slot, b.others, m, true);
			TasEdWorldNotPredicted	("nadehit", name);
		}
		if (g_tas_event_log)
		{
			PIItem active		= g_actor->inventory().ActiveItem();
			TasEventNadeBlastActor	(slot, b.n, band.effect, box.min, box.max, centre, local, cls == tased::eBlastInside, crouch,
								 active ? *active->object().cNameSect() : "-", power, impulse, dir, g_actor->Position(), -1.f, false, 0, 0);
		}
		Msg						("%s grenade blast tick=%d serial=%u actor slot=%u others=%u effect=%.4f lo=%.4f hi=%.4f inside=%s crouch=%d empty=%d tainted=%d queue=%d member=%s calls=%u above=%u sent=%d power=%.4f impulse=%.4f stable=0",
								 c_log_prefix, TasEdSessionRunTick(), b.serial, slot, b.others, band.effect, band.lo, band.hi,
								 cls == tased::eBlastInside ? "in" : cls == tased::eBlastOutside ? "out" : "edge", crouch ? 1 : 0, empty ? 1 : 0, b.tainted ? 1 : 0, q ? 1 : 0,
								 m ? "edge" : "in", n, above, sent ? 1 : 0, power, impulse);
	}

	void wave_entry(SBlast& b, const SEntry& e, u32 slot)
	{
		switch (e.kind)
		{
		case eEntryActor:
			wave_actor			(b, slot);
			break;
		case eEntryNotice:
			// A joined physics object or an explosive: its push (or its going off) is not simulated (N9).
			Msg					("%s grenade wave tick=%d serial=%u obj=%s slot=%u: not moved by the prediction", c_log_prefix, TasEdSessionRunTick(), b.serial, e.name, slot);
			TasEdWorldNotPredicted	("nadeobj", e.name);
			break;
		default:
			break;
		}
	}

	// ExplodeWaveProcess: the entries whose object is destroyed leave the list first (the actor and the ghosts are no
	// objects of the list's kind there; a ghost removed later than live's object is a limit of the ghosts).
	bool entry_gone(const SEntry& e)
	{
		if (e.kind == eEntryActor || e.kind == eEntryGhost)
			return false;
		CGameObject* object		= object_by_id(e.id);
		return !object || object->getDestroy();
	}
}

void TasEdBlastExplode(STasEdGhost& g)
{
	if (!g_tas_world_frozen || !TasFrozenGrenadesActive() || !g_pGameLevel)
		return;
	CGameObject* item			= object_by_id(g.item_id);
	CExplosive* explosive		= item ? item->cast_explosive() : 0;
	if (!explosive)
	{
		Msg						("%s grenade explode tick=%d serial=%u: the lending item %u is gone: the explosion is not predicted", c_log_prefix,
								 TasEdSessionRunTick(), g.serial, (u32)g.item_id);
		TasEdWorldNotPredicted	("nadeskip", g.section);
		return;
	}
	// The vanilla steps (N7): the list, the box (with the actor's character read before and after it), the camera effector.
	Fvector apos0, avel0, apos1, avel1;
	apos0.set(0.f, 0.f, 0.f); avel0.set(0.f, 0.f, 0.f); apos1.set(0.f, 0.f, 0.f); avel1.set(0.f, 0.f, 0.f);
	const bool character		= actor_character(apos0, avel0);
	BLASTED_OBJECTS_V			objects;
	CExplosive::STasBlastBegin	begin;
	explosive->TasBlastBegin	(g.explode_pos, objects, begin);
	if (begin.effector && g_actor)
	{
		CCameraManager& cameras	= g_actor->Cameras();
		s_shake.cam				= cameras.GetCamEffector((ECamEffectorType)effExplodeHit);
		s_shake.pp				= cameras.GetPPEffector((EEffectorPPType)effExplodeHit);
		s_shake.edge			= g.fuse_edge;
		strncpy_s				(s_shake.section, sizeof(s_shake.section), g.section, _TRUNCATE);
	}
	const bool box_moved		= character && actor_character(apos1, avel1)
								  && (memcmp(&apos0, &apos1, sizeof(apos0)) || memcmp(&avel0, &avel1, sizeof(avel0)));

	SBlast						b;
	b.serial					= g.serial;
	strncpy_s					(b.section, sizeof(b.section), g.section, _TRUNCATE);
	b.item_id					= g.item_id;
	b.fuse_edge					= g.fuse_edge;
	b.pos						= begin.pos_after;
	b.size						= begin.size;
	b.tainted					= false;
	b.member_edge				= false;
	b.others					= 0;
	const float blast_r			= explosive->TasBlastRadius();
	// The classes of N9, in the query's order; the actor's own entry (its tree sphere is stale) is decided below.
	int actor_index				= -1;
	u32 chars = 0, others = 0;
	for (u32 i = 0; i < (u32)objects.size(); ++i)
	{
		CPhysicsShellHolder* holder	= objects[i];
		if (g_actor && holder == static_cast<CPhysicsShellHolder*>(g_actor))
		{
			actor_index			= (int)b.list.size();
			continue;
		}
		SEntry					e;
		e.id					= holder->ID();
		e.ghost					= 0;
		strncpy_s				(e.name, sizeof(e.name), *holder->cName(), _TRUNCATE);
		CEntityAlive* alive		= smart_cast<CEntityAlive*>(holder);
		if (alive && alive->g_Alive())
		{
			e.kind				= eEntryCharacter;
			++chars;
			b.tainted			= true;
		}
		else if (joined(e.id) || holder->cast_explosive())
		{
			e.kind				= eEntryNotice;
			++others;
		}
		else
		{
			e.kind				= eEntryCounted;
			++others;
			CPhysicsShell* shell	= holder->PPhysicsShell();
			if (shell && shell->isActive() && !TasFrozenIsParkedDrop(holder))
				blasted_add		(e.id, e.name);
		}
		b.list.push_back		(e);
	}
	// Other ghosts live would find (N9): a shell, not exploded (live's exploded grenade is disabled and no query returns it),
	// not this one, its tree sphere's box meeting the query's box. One queue entry each (at the front: processed last), and
	// their pushes are not simulated.
	const xr_vector<STasEdGhost>& ghosts	= TasEdPhysGhosts();
	const float q_pos[3]		= { begin.pos_before.x, begin.pos_before.y, begin.pos_before.z };
	u32 ghost_entries			= 0;
	for (u32 i = 0; i < (u32)ghosts.size(); ++i)
	{
		const STasEdGhost& o	= ghosts[i];
		if (o.serial == g.serial || !o.shell || o.exploded || !o.model)
			continue;
		const float c[3]		= { o.sp_centre.x, o.sp_centre.y, o.sp_centre.z };
		if (!tased::BlastCubeHolds(c, q_pos, blast_r, o.model->vis.sphere.R))
			continue;
		SEntry					e;
		e.kind					= eEntryGhost;
		e.id					= u16(-1);
		e.ghost					= o.serial;
		_snprintf_s				(e.name, sizeof(e.name), _TRUNCATE, "ghost_%u", o.serial);
		b.list.insert			(b.list.begin(), e);
		++ghost_entries;
		++others;
		Msg						("%s grenade blast tick=%d serial=%u: the ghost %u (%s) is in the blast: its push is not simulated", c_log_prefix,
								 TasEdSessionRunTick(), g.serial, o.serial, o.section);
		TasEdWorldNotPredicted	("nadeobj", o.section);
	}
	// The actor (N8): the game's cube test with the stand-in sphere; undecided across the band's radii widened by the reach
	// margin, a member with the flag m. Its place: the real query's when it returned the actor, else the front (processed
	// last) or the back by kBlastActorLast.
	bool member					= false;
	bool crouch = false, climb = false;
	Fvector centre;				centre.set(0.f, 0.f, 0.f);
	if (g_actor)
	{
		crouch					= actor_crouch(climb);
		stand_in_centre			(tased::BlastStandIn(crouch, actor_empty_hands()), centre);
		const float c[3]		= { centre.x, centre.y, centre.z };
		const float radius		= TasEdWorldZoneActorRadius();
		const float r_lo		= radius - (tased::kZoneBodyRadiusMid - tased::kZoneBodyRadiusLo) - tased::kBlastReachMargin;
		const float r_hi		= radius + (tased::kZoneBodyRadiusHi - tased::kZoneBodyRadiusMid) + tased::kBlastReachMargin;
		const bool in_lo		= tased::BlastCubeHolds(c, q_pos, blast_r, r_lo);
		const bool in_hi		= tased::BlastCubeHolds(c, q_pos, blast_r, r_hi);
		member					= in_hi;
		b.member_edge			= in_lo != in_hi;
		if (member)
		{
			SEntry				e;
			e.kind				= eEntryActor;
			e.id				= g_actor->ID();
			e.ghost				= 0;
			strcpy_s			(e.name, sizeof(e.name), "actor");
			b.others			= (u32)b.list.size();
			u32 index			= 0;
			if (actor_index >= 0)
				index			= (u32)actor_index + ghost_entries;
			else if (!tased::kBlastActorLast)
				index			= (u32)b.list.size();
			if (index > (u32)b.list.size())
				index			= (u32)b.list.size();
			b.list.insert		(b.list.begin() + index, e);
		}
	}
	b.n							= (u32)b.list.size();
	u32 actor_slot				= 0;
	for (u32 i = 0; i < b.n; ++i)
		if (b.list[i].kind == eEntryActor)
			actor_slot			= b.n - 1 - i;
	// The fragments (N10): a mark only, by the actor's distance to the explosion.
	string16					frag;
	strcpy_s					(frag, sizeof(frag), "-");
	const int frags				= section_int(g.section, "frags");
	if (g_actor && frags > 0)
	{
		const float d			= centre.distance_to(begin.pos_after);
		const float step_s		= (pSettings->section_exist("bullet_manager") && pSettings->line_exist("bullet_manager", "time_step")
								   ? pSettings->r_float("bullet_manager", "time_step") : 33.f) / 1000.f;
		const tased::EFragClass fc	= tased::FragClass(d, section_float(g.section, "frags_r"), section_float(g.section, "fragment_speed"), step_s);
		if (fc == tased::eFragDirect)
			sprintf_s			(frag, sizeof(frag), "%u", tased::FragHitPermille(d, (unsigned)frags));
		else if (fc == tased::eFragBounce)
			strcpy_s			(frag, sizeof(frag), "r");
		else if (fc == tased::eFragBounce2)
			strcpy_s			(frag, sizeof(frag), "rr");
		// tas_grenade_stable 1 (design 2026-12-09-tas-grenade-stable, S8, S9): the actor's own fragments cannot hit it.
		if (g_tas_grenade_stable && fc != tased::eFragNone)
			strcpy_s			(frag, sizeof(frag), "s");
	}
	// The boom mark (bit 30) with the fuse window.
	u32 before = 0, after = 0;
	if (g.fuse_edge && g.fuse_first)
	{
		before					= g.explode_tick > g.fuse_first ? g.explode_tick - g.fuse_first : 0;
		after					= g.fuse_last > g.explode_tick ? g.fuse_last - g.explode_tick : 0;
	}
	TasEdWorldBlastBoom			(g.section, chars, others, frag, before, after);
	// Review round 3 (a): the box's side steps moved the actor's character on this tick (its contact woke it): the blast's
	// mark starts here, so that the blast tolerance does too. Fixer round 2: the bit comes without a name, so the explosion's
	// boom name keeps the tick (its sentence: the tick, the fuse window, the counts, the fragment class) and bit 31 rides
	// after it ("also: grenade hit"); the judge and the tolerance read the bit only. With tas_grenade_stable 1 (design
	// 2026-12-09-tas-grenade-stable, S9, ruling 2 of the first review) the bit is not raised: the line stays.
	if (box_moved)
	{
		Msg						("%s grenade box tick=%d serial=%u: the explosion box moved the actor's character (pos %.4f %.4f %.4f -> %.4f %.4f %.4f, vel %.4f %.4f %.4f -> %.4f %.4f %.4f)",
								 c_log_prefix, TasEdSessionRunTick(), g.serial, apos0.x, apos0.y, apos0.z, apos1.x, apos1.y, apos1.z, avel0.x, avel0.y, avel0.z,
								 avel1.x, avel1.y, avel1.z);
		if (!g_tas_grenade_stable)
			TasEdWorldNotice	((u32)eNoticeBlastHit, 0);
	}
	string512					list;
	list[0]						= 0;
	for (u32 i = 0; i < (u32)b.list.size() && i < 8; ++i)
	{
		string64				one;
		sprintf_s				(one, sizeof(one), "%s%s", i ? "," : "", b.list[i].name);
		if (xr_strlen(list) + xr_strlen(one) + 1 >= sizeof(list))
			break;
		strcat_s				(list, sizeof(list), one);
	}
	if (g_tas_event_log)
		TasEventNadeExplode		(begin.pos_before, begin.pos_after, begin.size.x, b.n, list);
	Msg							("%s grenade explode tick=%d serial=%u pos=%.4f %.4f %.4f -> %.4f %.4f %.4f size=%.4f chars=%u objects=%u frag=%s n=%u actor=%s slot=%u shake=%d box_moved=%d list=%s",
								 c_log_prefix, TasEdSessionRunTick(), g.serial, begin.pos_before.x, begin.pos_before.y, begin.pos_before.z, begin.pos_after.x,
								 begin.pos_after.y, begin.pos_after.z, begin.size.x, chars, others, frag, b.n, !member ? "out" : b.member_edge ? "edge" : "in",
								 actor_slot,
								 begin.effector ? 1 : 0, box_moved ? 1 : 0, list[0] ? list : "-");
	if (!b.list.empty())
		s_blasts.push_back		(b);
}

void TasEdBlastWave(bool before_actor)
{
	if (before_actor != tased::kBlastWaveBeforeActor)
		return;
	if (!g_tas_world_frozen || s_blasts.empty() || Device.Paused() || !(Device.fTimeDelta > EPS_S))
		return;
	for (u32 i = 0; i < (u32)s_blasts.size();)
	{
		SBlast& b				= s_blasts[i];
		for (u32 k = 0; k < (u32)b.list.size();)
		{
			if (entry_gone(b.list[k]))
				b.list.erase	(b.list.begin() + k);
			else
				++k;
		}
		for (u32 k = 0; k < c_wave_per_frame && !b.list.empty(); ++k)
		{
			const SEntry e		= b.list.back();
			b.list.pop_back		();
			// The index from the back the entry had at the explosion (live's "nade blast" slot: n - the entries left with it).
			const u32 slot		= b.n > (u32)b.list.size() ? b.n - (u32)b.list.size() - 1 : 0;
			wave_entry			(b, e, slot);
		}
		if (b.list.empty())
			s_blasts.erase		(s_blasts.begin() + i);
		else
			++i;
	}
}

u32 TasEdBlastWaveLeft(u32 serial)
{
	for (u32 i = 0; i < (u32)s_blasts.size(); ++i)
		if (s_blasts[i].serial == serial)
			return (u32)s_blasts[i].list.size();
	return 0;
}

void TasEdBlastJoined(u16 id, LPCSTR name)
{
	xr_vector<u16>::iterator it	= std::find(s_blasted.begin(), s_blasted.end(), id);
	if (it == s_blasted.end())
		return;
	s_blasted.erase				(it);
	Msg							("%s grenade push tick=%d id=%u name=%s: the run touches an object a grenade's blast moved live", c_log_prefix,
								 TasEdSessionRunTick(), (u32)id, name ? name : "-");
	TasEdWorldNotPredicted		("nadepush", name);
}

xr_vector<u16>& TasEdBlastBlasted()
{
	return s_blasted;
}

bool& TasEdBlastLaunched()
{
	return s_launched;
}

void TasEdBlastHoldBodies(CPhysicsShellHolder* const* list, u32 count)
{
	s_held.clear				();
	if (!g_tas_world_frozen || !TasFrozenGrenadesActive() || !list)
		return;
	for (u32 i = 0; i < count; ++i)
	{
		CPhysicsShellHolder* holder	= list[i];
		if (!holder || (g_actor && holder == static_cast<CPhysicsShellHolder*>(g_actor)))
			continue;
		CPHCharacter* character	= 0;
		CPHShell* shell			= 0;
		CEntityAlive* alive		= smart_cast<CEntityAlive*>(holder);
		CCharacterPhysicsSupport* support	= alive && alive->g_Alive() ? alive->character_physics_support() : 0;
		CPHMovementControl* movement	= support ? support->movement() : 0;
		if (movement && movement->CharacterExist())
			character			= movement->PHCharacter();
		if (!character)
			shell				= dynamic_cast<CPHShell*>(holder->PPhysicsShell());
		CPHObject* obj			= character ? static_cast<CPHObject*>(character) : static_cast<CPHObject*>(shell);
		if (!obj || (shell && !shell->isActive()))
			continue;
		// Only a body neither simulated nor joined: a joinable shell keeps its pre-wake baseline (TasEdPhysBeforeWake) and joins.
		const int cls			= TasEdPhysClassify(obj);
		if (cls != eTasPhysForeignShell && cls != eTasPhysForeignCharacter)
			continue;
		s_held.push_back		(SHeld());
		SHeld& h				= s_held.back();
		h.id					= holder->ID();
		strncpy_s				(h.name, sizeof(h.name), *holder->cName(), _TRUNCATE);
		h.holder				= holder;
		h.shell					= shell;
		h.character				= character;
		h.active				= obj->is_active();
		h.xform					= holder->XFORM();
		h.pos.set				(0.f, 0.f, 0.f);
		h.vel.set				(0.f, 0.f, 0.f);
		if (shell)
			TasEdPhysCaptureShell	(*shell, h.bytes);
		else
		{
			character->GetPosition	(h.pos);
			character->GetVelocity	(h.vel);
		}
	}
}

void TasEdBlastReleaseBodies()
{
	for (u32 i = 0; i < (u32)s_held.size(); ++i)
	{
		SHeld& h				= s_held[i];
		bool moved				= false;
		if (h.shell)
		{
			xr_vector<u8>		after;
			TasEdPhysCaptureShell	(*h.shell, after);
			moved				= after != h.bytes;
			if (moved)
			{
				TasEdPhysRestoreShell	(*h.shell, h.bytes);
				static_cast<CPHObject*>(h.shell)->spatial_move	();
			}
		}
		else if (h.character)
		{
			Fvector				pos, vel;
			h.character->GetPosition	(pos);
			h.character->GetVelocity	(vel);
			moved				= memcmp(&pos, &h.pos, sizeof(pos)) || memcmp(&vel, &h.vel, sizeof(vel)) || h.character->is_active() != h.active;
			if (moved)
			{
				h.character->SetPosition	(h.pos);
				h.character->SetVelocity	(h.vel);
				if (!h.active && h.character->is_active())
					h.character->Disable	();
			}
		}
		const bool xform_moved	= memcmp(&h.holder->XFORM(), &h.xform, sizeof(h.xform)) != 0;
		if (xform_moved)
			h.holder->XFORM()	= h.xform;
		if (moved || xform_moved)
		{
			Msg					("%s grenade box tick=%d obj=%s id=%u (%s): the explosion box moved it; put back (its push is not predicted)", c_log_prefix,
								 TasEdSessionRunTick(), h.name, (u32)h.id, h.shell ? "shell" : "character");
			TasEdWorldNotPredicted	("nadeobj", h.name);
		}
	}
	s_held.clear				();
}

bool TasEdBlastShakeUncertain(LPCSTR& section)
{
	if (!g_tas_world_frozen || !TasFrozenGrenadesActive() || !g_actor || !g_pGameLevel)
		return false;
	if (TasEdPhysFuseUncertainNear(g_actor->Position(), tased::kNadeShakeReach, section))
		return true;
	if (s_shake.edge && shake_alive())
	{
		section					= s_shake.section;
		return true;
	}
	return false;
}

bool TasEdBlastBusy(LPSTR why, u32 size)
{
	const u32 now				= TasEdPhysTick();
	for (u32 i = 0; i < (u32)s_pending.size();)
	{
		if (now > s_pending[i].tick + c_hit_stale_ticks)
		{
			Msg					("%s grenade hit dropped: the blast hit of %s (serial %u) sent at frozen tick %u never landed", c_log_prefix, s_pending[i].section,
								 s_pending[i].serial, s_pending[i].tick);
			s_pending.erase		(s_pending.begin() + i);
		}
		else
			++i;
	}
	for (u32 i = 0; i < (u32)s_blasts.size(); ++i)
		if (!s_blasts[i].list.empty())
		{
			sprintf_s			(why, size, "a grenade's blast is in progress (%s, %u entries left)", s_blasts[i].section, (u32)s_blasts[i].list.size());
			return true;
		}
	if (!s_pending.empty())
	{
		sprintf_s				(why, size, "a grenade's blast is in progress (its hit on the actor is under way)");
		return true;
	}
	if (shake_alive())
	{
		sprintf_s				(why, size, "a grenade's camera shake is playing");
		return true;
	}
	// Fixer round 2 (G7): a grenade ghost, from its throw to its removal. A restore makes its shell anew, and a ghost that
	// rolls on the ground then steps to another velocity in the last bits on the restore's first tick (measured: the position
	// and every captured field equal, lvel.x 0xBEB79B99 against 0xBEB79B8D); a resting or exploded one restored showed another
	// AABB on the next tick. Each mismatch reloaded the save and turned the checkpoints off for the session. Until a restored
	// grenade ghost is exact, no checkpoint is taken while one exists: a seek into that time reloads the save, as the mismatch
	// did, and the session keeps its checkpoints. Bolt ghosts are not concerned (frozen_physics E3 passes).
	const xr_vector<STasEdGhost>& ghosts	= TasEdPhysGhosts();
	for (u32 i = 0; i < (u32)ghosts.size(); ++i)
		if (ghosts[i].kind == eTasEdThrowGrenade && ghosts[i].destroy_ms)
		{
			sprintf_s			(why, size, "a grenade is in the world (%s): its ghost is not restored exactly yet", ghosts[i].section);
			return true;
		}
	return false;
}

void TasEdBlastRestoreCleanup()
{
	s_blasts.clear				();
	s_pending.clear				();
	ZeroMemory					(&s_landing, sizeof(s_landing));
	shake_remove				();
}

void TasEdBlastReset()
{
	TasEdBlastRestoreCleanup	();
	s_blasted.clear				();
	s_launched					= false;
}

bool TasEdBlastHitBegin(CActor* actor, const SHit* hit)
{
	ZeroMemory					(&s_landing, sizeof(s_landing));
	if (!actor || actor != g_actor || !hit || hit->hit_type != ALife::eHitTypeExplosion || hit->who != static_cast<CObject*>(actor))
		return false;
	if (g_tas_world_frozen)
	{
		if (!TasFrozenGrenadesActive())
			return false;
		for (u32 i = 0; i < (u32)s_pending.size(); ++i)
			if (s_pending[i].item_id == hit->weaponID)
			{
				s_landing.rec	= s_pending[i];
				s_landing.frozen	= true;
				s_pending.erase	(s_pending.begin() + i);
				break;
			}
		if (!s_landing.frozen)
			return false;
	}
	else
	{
		// Live: only the evidence line of the actor's own explosive (N15), a pure read.
		CGameObject* weapon		= object_by_id(hit->weaponID);
		if (!g_tas_event_log || !weapon || !weapon->cast_explosive())
			return false;
		s_landing.live			= true;
	}
	s_landing.health			= actor->conditions().GetHealth();
	s_landing.stamina			= actor->conditions().GetPower();
	s_landing.power				= hit->power;
	s_landing.impulse			= hit->impulse;
	s_landing.ground			= actor_ground_or_wall();
	s_landing.hdir				= pvCompress(hit->dir);
	return true;
}

void TasEdBlastHitEnd(CActor* actor)
{
	const SLanding l			= s_landing;
	ZeroMemory					(&s_landing, sizeof(s_landing));
	if (!actor || (!l.frozen && !l.live))
		return;
	// CEntityAlive::CalcCondition applies the hit's cost at once.
	const float h1				= actor->conditions().GetHealth();
	const float s1				= actor->conditions().GetPower();
	if (g_tas_event_log)
		TasEventNadeHit			(l.power, l.impulse, l.ground, l.health, h1, l.stamina, s1, l.hdir);
	if (!l.frozen)
		return;
	const SPendingHit& r		= l.rec;
	if (r.stable)
	{
		// tas_grenade_stable 1 (design 2026-12-09-tas-grenade-stable, S9): the hit is exact. Bit 30 with the stable object in
		// place of the bit 31 mark; no spread into the band of the movement gates; TasEdBlastLaunched only when the hit's tick
		// is uncertain (q, m), which still unvouches as before.
		string16				letters;
		letters[0]				= 0;
		if (r.f) strcat_s(letters, sizeof(letters), "f");
		if (r.t) strcat_s(letters, sizeof(letters), "t");
		if (!letters[0]) strcpy_s(letters, sizeof(letters), "-");
		string16 te, th;
		sprintf_s				(te, sizeof(te), "%.2f", r.effect);
		sprintf_s				(th, sizeof(th), "%.3f", h1);
		const std::string object	= tased::BlastStableObject(r.section, te, th, letters);
		string64				name;
		strncpy_s				(name, sizeof(name), object.c_str(), _TRUNCATE);
		TasEdWorldNotice		((u32)eNoticeBlast, name);
		const bool unvouching	= r.q || r.m;
		if (unvouching)
		{
			s_launched			= true;
			string64			hit_name;
			nadehit_name		(hit_name, sizeof(hit_name), r.section, r.q, r.slot, r.others, r.m, false);
			TasEdWorldNotPredicted	("nadehit", hit_name);
		}
		Msg						("%s grenade hit tick=%d serial=%u health=%.6f band=%.6f..%.6f stamina=%.6f band=%.6f..%.6f power=%.4f impulse=%.4f ground=%d letters=%s unvouching=%d stable=1",
								 c_log_prefix, TasEdSessionRunTick(), r.serial, h1, h1, h1, s1, s1, s1, l.power, l.impulse, l.ground ? 1 : 0, letters,
								 unvouching ? 1 : 0);
		return;
	}
	const float dh				= h1 - l.health;
	const float ds				= s1 - l.stamina;
	const float e				= r.effect > 0.f ? r.effect : 1.f;
	// The health and stamina live can have after the hit: the measured cost scaled by the band's edges (the cost is linear in
	// the power).
	const float h_lo			= l.health + dh * (r.hi / e);
	const float h_hi			= l.health + dh * (r.lo / e);
	const float s_lo			= l.stamina + ds * (r.hi / e);
	const float s_hi			= l.stamina + ds * (r.lo / e);
	string16					letters;
	letters[0]					= 0;
	if (r.t) strcat_s(letters, sizeof(letters), "t");
	if (r.b) strcat_s(letters, sizeof(letters), "b");
	if (r.s) strcat_s(letters, sizeof(letters), "s");
	if (r.f) strcat_s(letters, sizeof(letters), "f");
	if (!letters[0]) strcpy_s(letters, sizeof(letters), "-");
	string16 te, tlo, thi, th, thlo, thhi;
	sprintf_s					(te, sizeof(te), "%.2f", r.effect);
	sprintf_s					(tlo, sizeof(tlo), "%.2f", r.lo);
	sprintf_s					(thi, sizeof(thi), "%.2f", r.hi);
	sprintf_s					(th, sizeof(th), "%.3f", h1);
	sprintf_s					(thlo, sizeof(thlo), "%.3f", h_lo);
	sprintf_s					(thhi, sizeof(thhi), "%.3f", h_hi);
	const std::string object	= tased::BlastHitObject(r.section, te, tlo, thi, th, thlo, thhi, letters);
	string64					name;
	strncpy_s					(name, sizeof(name), object.c_str(), _TRUNCATE);
	// The mark (user ruling Q2: the path stays vouched), then the spread into the band of the movement gates. From here on
	// the actor's path is approximate: a later grenade's fuse is uncertain (TasEdBlastLaunched).
	TasEdWorldNotice			((u32)eNoticeBlastHit, name);
	s_launched					= true;
	if (l.power > 0.f)
		TasEdWorldBlastBandAdd	(l.power * (r.lo / e), l.power, l.power * (r.hi / e), dh / l.power, ds / l.power);
	// A hit whose tick (the queue place, the reach's edge) or existence (z) is uncertain still unvouches.
	const bool unvouching		= r.q || r.m || r.z;
	if (unvouching)
	{
		string64				hit_name;
		nadehit_name			(hit_name, sizeof(hit_name), r.section, r.q, r.slot, r.others, r.m, r.z);
		TasEdWorldNotPredicted	("nadehit", hit_name);
	}
	Msg							("%s grenade hit tick=%d serial=%u health=%.6f band=%.6f..%.6f stamina=%.6f band=%.6f..%.6f power=%.4f impulse=%.4f ground=%d letters=%s unvouching=%d stable=0",
								 c_log_prefix, TasEdSessionRunTick(), r.serial, h1, h_lo, h_hi, s1, s_lo, s_hi, l.power, l.impulse, l.ground ? 1 : 0, letters,
								 unvouching ? 1 : 0);
}
