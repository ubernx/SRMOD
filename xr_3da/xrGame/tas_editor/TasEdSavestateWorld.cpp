#include "stdafx.h"
#include "../Actor.h"
#include "../Level.h"
#include "../PHWorld.h"
#include "../game_base.h"
#include "../game_cl_base.h"
#include "../game_sv_base.h"
#include "../game_sv_event_queue.h"
#include "../game_sv_single.h"
#include "../xrServer.h"
#include "../ai_space.h"
#include "../alife_simulator.h"
#include "../alife_time_manager.h"
#include "../level_changer.h"
#include "../CustomZone.h"
#include "../MosquitoBald.h"
#include "../../TASLevelChange.h"
#include "../NET_Queue.h"
#include "../../xrSheduler.h"
#include "TasEdStateIO.h"
#include "TasEdWorld.h"
#include "TasEdBlast.h"
#include "../TasFrozenWindows.h"

bool TasLootMirrorOpen();                   // UIGameSP.cpp

// The world-level chunks of the actor savestate (spec 7.5 row "Clocks and counters", amendments K2, K3,
// K4, K8): the physics world's counters, the actor's scheduler stamp, the frozen world's latch between
// two samples (with its throws) and its count of used grenades, and the client side of the network:
// the game-time anchors, the clock offsets, the send phase and the queue of received packets, and the
// server's game-time anchor (the ALife time manager). What the savestate leaves out of the world, and why
// it cannot matter, is in the report of Task 11.

extern xr_vector<CLevelChanger*>	g_lchangers;	// level_changer.cpp: the level changers in registration order

namespace tased {

void StateVisitPhysObjects(CStateIO& io);	// TasEdSavestatePhysObjects.cpp

namespace {
	// The client's queue and clocks are protected members of IPureClient; they are reached through a
	// class derived from it, the usual way of naming a protected member of a base.
	struct SClientAccess : public IPureClient {
		static INetQueue&	Queue			(IPureClient& c)	{ return static_cast<SClientAccess&>(c).net_Queue; }
		static u32&			LastUpdate		(IPureClient& c)	{ return static_cast<SClientAccess&>(c).net_Time_LastUpdate; }
		static s32&			Delta			(IPureClient& c)	{ return static_cast<SClientAccess&>(c).net_TimeDelta; }
		static s32&			DeltaCalculated	(IPureClient& c)	{ return static_cast<SClientAccess&>(c).net_TimeDelta_Calculated; }
		static s32&			DeltaUser		(IPureClient& c)	{ return static_cast<SClientAccess&>(c).net_TimeDelta_User; }
	private:
		SClientAccess();
	};
	struct SServerGameAccess : public game_sv_GameState {
		static GameEventQueue* Events(game_sv_GameState& g)	{ return static_cast<SServerGameAccess&>(g).m_event_queue; }
	private:
		SServerGameAccess();
	};

	IPureClient& client()
	{
		return Level();
	}

	// A text of a fixed array up to its end, the bytes after it zero: the bytes after the end are what the
	// array held before, so they are neither compared nor hashed.
	template <size_t N> void bounded_text(char (&out)[N], const char* text)
	{
		char copy[N];
		ZeroMemory		(copy, N);
		for (size_t i = 0; text && i + 1 < N && text[i]; ++i)
			copy[i]		= text[i];
		CopyMemory		(out, copy, N);
	}

	// The server's update to the local client (xrServer::Update) begins with the type, the player's id
	// and the player's state (game_PlayerState::net_Export: the name, 27 bytes, then the server's clock
	// minus the death time, 0 in single player: a stamp of the clock at sending), then the game times
	// and the entities. The offset of that stamp in the packet's bytes, 0 when the packet is no such
	// update. Only multiplayer code reads the death time the client takes from it.
	u32 update_death_time_offset(const u8* data, u32 size)
	{
		u16 type		= 0xffff;
		if (!data || size < 6)
			return		0;
		CopyMemory		(&type, data, 2);
		if (type != M_UPDATE)
			return		0;
		for (u32 i = 6; i < size; ++i)
			if (!data[i])
				return	i + 1 + 27 + 4 <= size ? i + 1 + 27 : 0;
		return			0;
	}

	const u32 c_update_game_times	= 24;	// the game times after the player's state in the server's update: u64, float, u64, float

	// An event packet (M_EVENT) with its stamp: the type, then the time of sending (4 bytes).
	bool is_event(const u8* data, u32 size)
	{
		u16 type		= 0xffff;
		if (!data || size < 6)
			return		false;
		CopyMemory		(&type, data, 2);
		return			type == M_EVENT;
	}

	// One received packet: its bytes, read position and receive stamp.
	struct SPacketCopy {
		xr_vector<u8>	data;
		u32				r_pos;
		u32				time_receive;
	};

	// The queue is read by taking every packet out and putting a copy back in the same order: the
	// queue has no other public way to be read.
	void take_queue(xr_vector<SPacketCopy>& out)
	{
		INetQueue& queue	= SClientAccess::Queue(client());
		out.clear			();
		xr_vector<NET_Packet*> copies;
		for (NET_Packet* p = queue.Retreive(); p; p = queue.Retreive())
		{
			SPacketCopy		c;
			c.data.assign	(p->B.data, p->B.data + p->B.count);
			c.r_pos			= p->r_pos;
			c.time_receive	= p->timeReceive;
			out.push_back	(c);
			queue.Release	();
		}
	}

	void put_queue(const xr_vector<SPacketCopy>& in)
	{
		INetQueue& queue	= SClientAccess::Queue(client());
		for (u32 i = 0; i < in.size(); ++i)
		{
			NET_Packet* p	= queue.Create();
			p->B.count		= (u32)in[i].data.size();
			if (p->B.count)
				CopyMemory	(p->B.data, &in[i].data.front(), p->B.count);
			p->r_pos		= in[i].r_pos;
			p->timeReceive	= in[i].time_receive;
		}
	}
}

// --- game_GameState (game_base.h): the client's game-time anchors ------------------------------------
static_assert(sizeof(game_GameState) == 80, "game_GameState changed: update its tas state function");
void SStateAccess::GameTime(CStateIO& io, game_GameState& g)
{
	io.Skip			("type, phase, round, start_time");	// the game type and its multiplayer phase and round: constant in single player
	// The two processor-time anchors are stamps of the client's server time, which follows the logical clock
	// (timeServer_Async: the device timer plus the clock offsets, captured below as plain values).
	io.Time64		("m_qwStartProcessorTime", g.m_qwStartProcessorTime);
	io.Pod			("m_qwStartGameTime", g.m_qwStartGameTime);
	io.Pod			("m_fTimeFactor", g.m_fTimeFactor);
	io.Time64		("m_qwEStartProcessorTime", g.m_qwEStartProcessorTime);
	io.Pod			("m_qwEStartGameTime", g.m_qwEStartGameTime);
	io.Pod			("m_fETimeFactor", g.m_fETimeFactor);
}

// --- CALifeTimeManager (alife_time_manager.h): the server's game-time anchor ------------------------
// game_sv_Single takes the game time and its factor from the ALife time manager. timeaccel and timedeccel
// move it in a frozen run, so a checkpoint from before the pulse must put it back. m_start_time is a stamp of Device.dwTimeGlobal, restored raw: within one load the
// logical clock is restored exactly, so absolute stamps stay valid. The fields are Unhashed (compared
// within one load and restored, not hashed) because E1 compares start captures of two boot kinds and
// the anchor's stamp differs between them (the same-level load spends clock, see c_boot_clocks in
// TasEdSelftest.cpp). The two skipped members are constants of the ALife section and the save.
static_assert(sizeof(CALifeTimeManager) == 40, "CALifeTimeManager changed: update its tas state function");
void SStateAccess::AlifeTime(CStateIO& io, CALifeTimeManager& t)
{
	io.Unhashed		("m_game_time", &t.m_game_time, sizeof(t.m_game_time));
	io.Unhashed		("m_time_factor", &t.m_time_factor, sizeof(t.m_time_factor));
	io.Unhashed		("m_start_time", &t.m_start_time, sizeof(t.m_start_time));
	io.Skip			("m_normal_time_factor, m_start_game_time");
}

// --- CLevelChanger (level_changer.h): the check state of the level changers ---------------------------
// A prediction of a changer touch (the replay gate levelchange(n)) must see the same changers, with the same
// due times, touch lists and entrance times after a seek as in a true run. The changers are the list
// g_lchangers in registration order (one load: the frozen world spawns and destroys none). The scheduler
// stamps differ between the boot kinds (the restamp of a load runs on another clock), so they are Unhashed,
// like the entrance time, which is a stamp of Device.fTimeGlobal for the box's invitation hint. The touch list
// stores ids like the actor's (TasEdSavestateActor.cpp): the pointers are valid within one load.
// m_game_vertex_id, m_level_vertex_id, m_position, m_angles and m_bSilentMode are the changer's configuration
// from its spawn, the rest of CGameObject and CObject is the base the frozen world leaves alone, and the touch
// deny list and the query scratch of Feel::Touch are skipped as for the actor.
static_assert(sizeof(CLevelChanger) == 444, "CLevelChanger changed: update its tas state function");
void SStateAccess::LevelChangers(CStateIO& io)
{
	u32 count			= g_lchangers.size();
	io.CountLive		("level_changers.count", count, g_lchangers.size());
	for (u32 i = 0; i < count && i < g_lchangers.size(); ++i)
	{
		CLevelChanger& c	= *g_lchangers[i];
		u32 id				= c.ID();
		io.CountLive		("level_changers.id", id, c.ID());
		u32 times[3]		= { 0, 0, 0 };	// whether the scheduler holds the changer, its due time, its last execution
		if (io.Capturing())
		{
			u32 due = 0, last = 0;
			if (Engine.Sheduler.TASGetItemTimes(&c, due, last))
			{
				times[0]	= 1;
				times[1]	= due;
				times[2]	= last;
			}
		}
		io.Unhashed			("level_changers.queued", &times[0], sizeof(times[0]));
		io.Unhashed			("level_changers.sheduler_due", &times[1], sizeof(times[1]));
		io.Unhashed			("level_changers.sheduler_last", &times[2], sizeof(times[2]));
		if (io.Restoring() && times[0])
			Engine.Sheduler.TASSetItemTimes(&c, times[1], times[2]);
		xr_vector<CObject*>& touch	= c.feel_touch;
		u32 touched			= (u32)touch.size();
		io.CountMax			("level_changers.Feel::Touch.feel_touch", touched, u32(-1));
		if (io.Restoring())
			touch.resize	(touched);
		for (u32 k = 0; k < touched; ++k)
		{
			CObject* p		= io.Capturing() ? touch[k] : 0;
			io.Ptr			("level_changers.Feel::Touch.feel_touch", p);
			if (io.Restoring())
				touch[k]	= p;
			u16 touched_id	= io.Capturing() ? (p ? p->ID() : u16(-1)) : u16(-1);
			io.Pod			("level_changers.Feel::Touch.feel_touch.id", touched_id);
		}
		io.Skip				("Feel::Touch.feel_touch_disable, q_nearest");
		io.Unhashed			("level_changers.m_entrance_time", &c.m_entrance_time, sizeof(c.m_entrance_time));
		io.Unhashed			("level_changers.m_entrance_ms", &c.m_entrance_ms, sizeof(c.m_entrance_ms));
		io.Skip				("m_game_vertex_id, m_level_vertex_id, m_position, m_angles, m_bSilentMode");
	}
}

// --- CCustomZone, CMosquitoBald (CustomZone.h, MosquitoBald.h): the predicted zones -----------------------------------------
// The electra prediction (design 2026-12-06-tas-electra-prediction, E7): every predicted zone (CCustomZone::TasPredicted, in
// the order of their ids) with what decides its strikes: the state machine (state, its time and the previous one, the
// delta time, the active flag, the affect frame, the blowout's last update), the members (by id, with their time in the
// zone, flags and counts), the touch list and the local actor (by id), fast mode and the crow due mark (the object list's
// rule), the scheduler item's times (hashed relative to the clock: the phase decides the strikes), the wind state and the
// frozen record (the last strike band, a cut-off strike waiting for its landing tick, the taint). Then the band of the
// strikes' health and stamina with its raised gates. A zone still in the scheduler's registration queue (checkpoint 0 is
// captured before the first update after the load, which registers it) is stored with the stamps that registration gives
// it, the clock of the next tick (next_tick_ms), as the actor's pending first update is.
// Not captured, each with its reason: the zone effector (a postprocess; the savestate keeps no postprocess effector, and
// a restored m_pp_effector would orphan the camera manager's own), the lights, particles and sounds, the members' particle
// lists and m_fDistanceToCurEntity (cosmetic, made again by the next update), the configuration (Load, net_Spawn) and the
// move tracking m_vPrevPos, m_dwLastTimeMoved (a zone does not move). Pending zone events need no field: on a tick boundary a
// GE_ZONE_STATE_CHANGE or a GE_HIT on its way sits in the client's packet queue (chunk net), and the server's and the
// client's game event queues are empty (StateWorldQueuesEmpty). A restore moves a zone whose fast mode changes between the
// object list's active and sleeping lists (o_switch_2_fast, o_switch_2_slow), at their ends: within a tick the zones then
// draw their ::Random values in another order than live (a known limit of the design, A13).
// The ghost bolt members (design 2026-12-07-tas-electra-bolt, B5) are members without an object: stored with id 0xffff and
// their ghost's serial (the ghost serials are restored with the ghosts, chunk phys), in their place among the members; the
// frozen record's woken serials (the wake marks made) follow the taint.
static_assert(sizeof(CCustomZone) == 896, "CCustomZone changed: update its tas state function");
static_assert(sizeof(CMosquitoBald) == 900, "CMosquitoBald changed: update its tas state function");
static_assert(sizeof(SZoneObjectInfo) == 36, "SZoneObjectInfo changed: update its tas state function");
namespace {
	bool zone_id_less(const CCustomZone* a, const CCustomZone* b)
	{
		return a->ID() < b->ID();
	}
}
void SStateAccess::Zones(CStateIO& io, u32 next_tick_ms)
{
	xr_vector<CCustomZone*>	zones;
	const u32 objects		= Level().Objects.o_count();
	for (u32 i = 0; i < objects; ++i)
	{
		CCustomZone* zone	= smart_cast<CCustomZone*>(Level().Objects.o_get_by_iterator(i));
		if (zone && !zone->getDestroy() && zone->TasPredicted())
			zones.push_back	(zone);
	}
	std::sort				(zones.begin(), zones.end(), zone_id_less);
	u32 count				= (u32)zones.size();
	io.CountLive			("zones.count", count, (u32)zones.size());
	for (u32 i = 0; i < count && i < zones.size(); ++i)
	{
		CCustomZone& z		= *zones[i];
		u32 id				= z.ID();
		io.CountLive		("zones.id", id, z.ID());
		io.Pod				("zones.m_eZoneState", z.m_eZoneState);
		io.Pod				("zones.m_iStateTime", z.m_iStateTime);
		io.Pod				("zones.m_iPreviousStateTime", z.m_iPreviousStateTime);
		io.Pod				("zones.m_dwDeltaTime", z.m_dwDeltaTime);
		io.Pod				("zones.m_bZoneActive", z.m_bZoneActive);
		io.Frame			("zones.m_dwAffectFrameNum", z.m_dwAffectFrameNum);
		CMosquitoBald* bald	= smart_cast<CMosquitoBald*>(&z);
		bool last			= bald ? bald->m_bLastBlowoutUpdate : false;
		io.Pod				("zones.m_bLastBlowoutUpdate", last);
		if (io.Restoring() && bald)
			bald->m_bLastBlowoutUpdate	= last;
		// Fast mode moves the zone between the object list's lists, and its switch makes the zone due; the due mark follows.
		u32 fast			= z.o_fastmode ? 1 : 0;
		u32 due				= z.TASCrowDue() ? 1 : 0;
		io.Pod				("zones.o_fastmode", fast);
		io.Pod				("zones.tas_crow_due", due);
		if (io.Restoring())
		{
			if (fast)		z.o_switch_2_fast();
			else			z.o_switch_2_slow();
			z.TASCrowSetDue	(due != 0);
		}
		u32 sched_due		= next_tick_ms;
		u32 sched_last		= next_tick_ms;
		if (io.Capturing())
		{
			u32 d = 0, l = 0;
			if (Engine.Sheduler.TASGetItemTimes(&z, d, l))
			{
				sched_due	= d;
				sched_last	= l;
			}
		}
		io.TimeMs			("zones.sheduler_due", sched_due);
		io.TimeMs			("zones.sheduler_last", sched_last);
		// TASSetItemTimes registers every queued item first, at the restore's clock. A zone still queued whose stored stamps
		// are the ones its registration gives is left to that registration, so the other queued items (the level changers
		// of checkpoint 0) are registered on the next tick as without the restore.
		if (io.Restoring())
		{
			u32 d = 0, l = 0;
			if (Engine.Sheduler.TASGetItemTimes(&z, d, l) || sched_due != next_tick_ms || sched_last != next_tick_ms)
				Engine.Sheduler.TASSetItemTimes(&z, sched_due, sched_last);
		}
		// The members, by id (the pointers are the load's). A restore keeps a member's particle list (cosmetic) and stops the
		// idle particles of a member that leaves (exit_Zone, as feel_touch_delete does); it calls neither feel_touch_new nor
		// feel_touch_delete (their particles and m_pLocalActor).
		u32 members			= (u32)z.m_ObjectInfoMap.size();
		io.CountMax			("zones.members", members, 1024);
		CCustomZone::OBJECT_INFO_VEC	restored;
		for (u32 k = 0; k < members; ++k)
		{
			SZoneObjectInfo	info;
			if (io.Capturing())
				info		= z.m_ObjectInfoMap[k];
			u32 oid			= (io.Capturing() && info.object) ? info.object->ID() : u32(0xffff);
			io.Count		("zones.member.id", oid);
			io.Count		("zones.member.tas_ghost", info.tas_ghost);
			io.Pod			("zones.member.small_object", info.small_object);
			io.Pod			("zones.member.nonalive_object", info.nonalive_object);
			io.Pod			("zones.member.zone_ignore", info.zone_ignore);
			io.Pod			("zones.member.time_in_zone", info.time_in_zone);
			io.Pod			("zones.member.hit_num", info.hit_num);
			io.Pod			("zones.member.total_damage", info.total_damage);
			if ((io.Checking() || io.Restoring()) && info.tas_ghost)
			{
				info.object	= NULL;
				restored.push_back	(info);
				continue;
			}
			if (io.Checking() || io.Restoring())
			{
				CGameObject* o	= smart_cast<CGameObject*>(Level().Objects.net_Find(u16(oid)));
				if (!o)
				{
					io.Fail	("zones.member.id");
					continue;
				}
				info.object	= o;
				CCustomZone::OBJECT_INFO_VEC_IT it	= std::find(z.m_ObjectInfoMap.begin(), z.m_ObjectInfoMap.end(), (const CGameObject*)o);
				if (it != z.m_ObjectInfoMap.end())
					info.particles_vector	= it->particles_vector;
				restored.push_back	(info);
			}
		}
		if (io.Restoring())
		{
			for (u32 k = 0; k < z.m_ObjectInfoMap.size(); ++k)
			{
				SZoneObjectInfo& old	= z.m_ObjectInfoMap[k];
				if (old.object && !old.object->getDestroy() && std::find(restored.begin(), restored.end(), (const CGameObject*)old.object) == restored.end())
					z.exit_Zone	(old);
			}
			z.m_ObjectInfoMap	= restored;
		}
		xr_vector<CObject*>& touch	= z.feel_touch;
		u32 touched			= (u32)touch.size();
		io.CountMax			("zones.Feel::Touch.feel_touch", touched, 1024);
		xr_vector<CObject*>	touch_restored;
		for (u32 k = 0; k < touched; ++k)
		{
			u32 tid			= (io.Capturing() && touch[k]) ? touch[k]->ID() : u32(0xffff);
			io.Count		("zones.Feel::Touch.feel_touch.id", tid);
			if (io.Checking() || io.Restoring())
			{
				CObject* o	= Level().Objects.net_Find(u16(tid));
				if (!o)
				{
					io.Fail	("zones.Feel::Touch.feel_touch.id");
					continue;
				}
				touch_restored.push_back	(o);
			}
		}
		if (io.Restoring())
			touch			= touch_restored;
		io.Skip				("Feel::Touch.feel_touch_disable, q_nearest");
		u32 local			= z.m_pLocalActor ? z.m_pLocalActor->ID() : u32(0xffff);
		io.Count			("zones.m_pLocalActor", local);
		if (io.Restoring())
			z.m_pLocalActor	= (g_actor && local == g_actor->ID()) ? g_actor : NULL;
		io.Pod				("zones.m_bBlowoutWindActive", z.m_bBlowoutWindActive);
		io.Pod				("zones.m_fStoreWindPower", z.m_fStoreWindPower);
		io.Pod				("zones.tas.tainted", z.m_tas.tainted);
		io.Pod				("zones.tas.pending", z.m_tas.pending);
		io.Pod				("zones.tas.feet", z.m_tas.feet);
		io.Pod				("zones.tas.p_lo", z.m_tas.p_lo);
		io.Pod				("zones.tas.p_mid", z.m_tas.p_mid);
		io.Pod				("zones.tas.p_hi", z.m_tas.p_hi);
		io.Pod				("zones.tas.woken", z.m_tas.woken);
		io.Skip				("m_effector, lights, particles, sounds, m_fDistanceToCurEntity, configuration, m_vPrevPos, m_dwLastTimeMoved");
	}
	STasEdZoneBand			band;
	ZeroMemory				(&band, sizeof(band));
	if (io.Capturing())
		TasEdWorldGetZoneBand(band);
	io.Pod					("zones.band.health_lo", band.health_lo);
	io.Pod					("zones.band.health_hi", band.health_hi);
	io.Pod					("zones.band.stamina_lo", band.stamina_lo);
	io.Pod					("zones.band.stamina_hi", band.stamina_hi);
	io.Pod					("zones.band.gates_raised", band.gates_raised);
	if (io.Restoring())
		TasEdWorldSetZoneBand(band);
}

bool StateWorldQueuesEmpty(string128& out_why);

bool StateWorldCanCapture(string128& out_why)
{
	// A latched level change answer waits for the frame top and is not stored: a capture now would lose it.
	if (TASLevelChangePending())
	{
		strcpy_s		(out_why, sizeof(out_why), "a level change answer is pending");
		return false;
	}
	// A paused world is not a state a restore may land in: the script's pause is lifted by every restore and reload
	// (ReleaseProgramPause), and the checkpoint would be taken mid-span (design 2026-11-25-tas-pulses-keep-prediction,
	// 4). The pause of an inactive window is not refused: a script pause can only stand at a capture point with the
	// window active.
	if (Device.Paused() && Device.b_is_Active)
	{
		strcpy_s		(out_why, sizeof(out_why), "the game is paused");
		return false;
	}
	// The loot window mirror is in no checkpoint: a restore closes it (design 2026-12-01-tas-corpse-use-prediction, 8).
	if (TasLootMirrorOpen() || (TasFrozenWindowOpen() && TasFrozenWindowKind() == 1))
	{
		strcpy_s		(out_why, sizeof(out_why), "the loot window is open");
		return false;
	}
	// The real inventory window of a frozen tick (tas_editor_predict_loot) is in no checkpoint either.
	if (TasFrozenWindowOpen())
	{
		strcpy_s		(out_why, sizeof(out_why), "the inventory window is open");
		return false;
	}
	// A predicted drop between its request and the actor's reject (tas_editor_predict_drops; design
	// 2026-12-05-tas-drop-prediction, D5): Fdrop and the item's parent are in no checkpoint. The epoch makes such a world
	// one no checkpoint holds; this keeps one from being captured there. A request that can no longer complete is
	// released first (TasFrozenDropInFlight, with a log line).
	if (TasFrozenDropInFlight(out_why, sizeof(out_why)))
		return false;
	// The drop key plays the actor's drop torso motion (tas_editor_predict_drops runs it in a frozen tick, D2), even when
	// nothing drops. Its flag is cleared only at the blend's end, and the blend is in no checkpoint: a capture waits for it.
	if (TasFrozenDropsActive() && g_actor && SStateAccess::ActorTorsoPlayed(*g_actor))
	{
		strcpy_s		(out_why, sizeof(out_why), "the actor's drop animation is playing");
		return false;
	}
	// A predicted grenade's blast (design 2026-12-08-tas-grenade-prediction, N11, N14): its wave, a hit under way to the actor
	// and a camera shake a frozen tick made are in no checkpoint.
	if (TasEdBlastBusy(out_why, sizeof(out_why)))
		return false;
	// The precache counts rendered frames, not ticks (the early start runs inside it): a state taken
	// there is not reproducible by ticks.
	if (Device.dwPrecacheFrame)
	{
		strcpy_s		(out_why, sizeof(out_why), "the precache is running");
		return false;
	}
	// The client's queue may hold this tick's server update and events; anything else (spawns and
	// destroys while the level synchronises) would be delivered twice by a restore.
	{
		xr_vector<SPacketCopy>	packets;
		take_queue		(packets);
		put_queue		(packets);
		for (u32 i = 0; i < packets.size(); ++i)
		{
			u16 type	= 0xffff;
			if (packets[i].data.size() >= 2)
				CopyMemory(&type, &packets[i].data.front(), 2);
			if (type != M_UPDATE && type != M_EVENT)
			{
				sprintf_s	(out_why, sizeof(out_why), "the client holds a packet of type %u", type);
				return false;
			}
		}
	}
	return StateWorldQueuesEmpty(out_why);
}

// The two event queues of the world that no state holds (K17): a capture needs them empty, and so does a
// restore, which would let what they hold be delivered into the restored world (StateRestore). Both are
// empty on a tick boundary in the frame order as it is (the network processor runs after the level).
bool StateWorldQueuesEmpty(string128& out_why)
{
	if (Level().Server && Level().Server->game)
	{
		GameEventQueue* events	= SServerGameAccess::Events(*Level().Server->game);
		if (events && events->Retreive())
		{
			strcpy_s		(out_why, sizeof(out_why), "the server holds delayed events");
			return false;
		}
	}
	if (Level().game_events && !Level().game_events->queue.empty())
	{
		strcpy_s			(out_why, sizeof(out_why), "the client holds game events");
		return false;
	}
	return true;
}

// The physics world, the scheduler stamp, the frozen world's latch and its used grenades. The scheduler stamp of a
// pending first update (the actor's real-time item is registered by the next scheduler update with
// the clock of that tick, so its first update sees no time pass) is restored as the clock of the next
// tick: next_tick_ms.
static_assert(sizeof(CPHWorld) == 192, "CPHWorld changed: update its tas state function");
void StateVisitWorld(CStateIO& io, bool& first_update_pending, u32 next_tick_ms)
{
	io.BeginChunk		("physics_world", false);
	CPHWorld& w			= *ph_world;
	// The lockstep step (PHWorld.cpp, OnFrame and FrameStep in lockstep) reads none of these: the
	// real-time stepping's start time and delays, the freeze and processing flags (a capture and a restore
	// are never inside a step or a freeze), the world's existence, the static mesh, the motion ray, the
	// commander's calls (gated in the frozen world) and the scratch of spatial queries. The object lists:
	// the frozen world moves only its simulated set (the actor's character, the ghosts and the joined
	// shells, design 2026-11-27-tas-physics-prediction, 4.1) in and out of them, and the chunk
	// physics_objects restores their membership through the engine's calls and their order in m_objects;
	// the order of the other objects is no state of a frozen step (they are skipped). The update lists
	// are left alone by a frozen world.
	io.Skip				("m_start_time, m_delay, m_previous_delay, m_reduce_delay, m_update_delay_count, b_world_freezed, b_processing, b_exist");
	io.Skip				("Mesh, m_objects, m_freezed_objects, m_recently_disabled_objects, m_update_objects, m_freezed_update_objects, m_motion_ray, m_commander, r_spatial");
	io.RefStep			("m_steps_num", w.m_steps_num);
	io.Step				("m_seed_base", w.m_seed_base);	// read as m_steps_num - m_seed_base
	// Lockstep's own count of the steps it scheduled: a clock of its own (read as steps - base and by
	// the wound factor), the reference of its stamps.
	io.RefSched			("m_tas_scheduled_steps", w.m_tas_scheduled_steps);
	io.SchedStep		("m_tas_scheduled_base", w.m_tas_scheduled_base, u64(-1));
	io.Pod				("b_tas_scheduled_step", w.b_tas_scheduled_step);
	io.Pod				("b_tas_skip_frame", w.b_tas_skip_frame);
	io.Pod				("m_frame_sum", w.m_frame_sum);
	io.Pod				("m_previous_frame_time", w.m_previous_frame_time);
	io.Pod				("b_frame_mark", w.b_frame_mark);
	io.Pod				("m_frame_time", w.m_frame_time);
	io.Skip				("m_update_time");	// declared, never written or read
	io.Pod				("disable_count", w.disable_count);
	io.Pod				("m_gravity", w.m_gravity);

	io.BeginChunk		("scheduler", false);
	u32 stamp			= 0;
	u32 registered		= 0;
	if (io.Capturing())
		registered		= Engine.Sheduler.TASGetRealTimeStamp(g_actor, stamp) ? 1 : 0;
	io.CountMax			("registered", registered, 1);
	first_update_pending = !registered;
	if (registered)
	{
		io.TimeMs		("actor.dwTimeOfLastExecute", stamp);
		if (io.Restoring())
			Engine.Sheduler.TASSetRealTimeStamp(g_actor, stamp);
	}
	else if (io.Restoring())
		Engine.Sheduler.TASSetRealTimeStamp(g_actor, next_tick_ms);

	io.BeginChunk		("world_latch", false);
	STasEdTickWorld		tick;
	Fvector				frozen_at;
	bool				frozen_at_valid = false;
	ZeroMemory			(&tick, sizeof(tick));
	frozen_at.set		(0, 0, 0);
	if (io.Capturing())
		TasEdWorldGetLatch(tick, frozen_at, frozen_at_valid);
	io.Pod				("notices", tick.notices);
	io.Pod				("contact", tick.contact);
	io.Pod				("lua_suppressed", tick.lua_suppressed);
	io.Pod				("events_dropped", tick.events_dropped);
	io.Pod				("object_name", tick.object_name);
	io.Pod				("ph_skipped", tick.ph_skipped);
	io.Pod				("lua_gate", tick.lua_gate);
	io.Pod				("frozen_at", frozen_at);
	io.Pod				("frozen_at_valid", frozen_at_valid);
	// The throws of the tick and a request to end the run (design 2026-11-27-tas-fire-zoom-prediction,
	// 3.5): latched like a notice and taken with the sample, so a checkpoint captured between a throw's
	// tick and its sample restores the pending record. Field by field, each text up to its end: the
	// record's padding and the bytes after a text's end are not the throw's (the latch zeroes them, a
	// copy need not).
	if (io.Capturing())
	{
		for (u32 i = 0; i < c_tas_throws_per_tick; ++i)
		{
			STasEdThrow	t	= tick.throws[i];
			ZeroMemory	(&tick.throws[i], sizeof(tick.throws[i]));
			if (i < tick.throw_count)
			{
				tick.throws[i]	= t;
				bounded_text	(tick.throws[i].section, t.section);
			}
		}
		bounded_text	(tick.stop_reason, tick.stop_reason);
	}
	io.CountMax			("throw_count", tick.throw_count, c_tas_throws_per_tick);
	for (u32 i = 0; i < tick.throw_count; ++i)
	{
		STasEdThrow& t	= tick.throws[i];
		io.Pod			("throw.kind", t.kind);
		io.Pod			("throw.section", t.section);
		io.Pod			("throw.pos", t.pos);
		io.Pod			("throw.dir", t.dir);
		io.Pod			("throw.force", t.force);
		io.Pod			("throw.vel", t.vel);
		io.Pod			("throw.gravity", t.gravity);
		io.Pod			("throw.air_k", t.air_k);
		io.Pod			("throw.mass", t.mass);
		io.Pod			("throw.radius", t.radius);
		io.Pod			("throw.bounce", t.bounce);
		io.Pod			("throw.bounce_vel", t.bounce_vel);
		io.Pod			("throw.friction", t.friction);
		io.Pod			("throw.bounceable", t.bounceable);
		io.Pod			("throw.fuse_ms", t.fuse_ms);
		io.Pod			("throw.blast_r", t.blast_r);
		io.Pod			("throw.frags_r", t.frags_r);
		io.Pod			("throw.live", t.live);
		// The thrown object's id: u16(-1) in a frozen world, which throws nothing; a live record's object
		// is one of the boot (compared within one load, not hashed).
		io.Unhashed		("throw.object_id", &t.object_id, sizeof(t.object_id));
		// The serial of the ghost that flies it (design 2026-11-27-tas-physics-prediction, 4.3; ruling R8), counted
		// from 1 per freeze: the chunk physics_objects restores the counter.
		io.Pod			("throw.ghost", t.ghost);
	}
	io.Pod				("stop_reason", tick.stop_reason);
	// The ghost samples latched since the last sample (design 2026-11-27-tas-physics-prediction, 6.1; ruling R8).
	io.CountMax			("ghost_count", tick.ghost_count, c_tas_ghosts_max);
	for (u32 i = 0; i < tick.ghost_count; ++i)
	{
		STasEdGhostSample& g	= tick.ghosts[i];
		io.Pod			("ghost.ghost", g.ghost);
		io.Pod			("ghost.pos", g.pos);
		io.Pod			("ghost.flags", g.flags);
	}
	// The moved object's name of bit 23 (design 2026-11-27-tas-physics-prediction, 6.3), zeroed whole by the latch.
	io.Pod				("moved_name", tick.moved_name);
	if (io.Restoring())
		TasEdWorldSetLatch(tick, frozen_at, frozen_at_valid);

	// The grenades the frozen world has used since it was frozen, per section (TasEdWorldGrenadeUsed): the
	// throw of the last one of a section ends the run, so a restore puts the counts back.
	STasEdUsedGrenades	used;
	ZeroMemory			(&used, sizeof(used));
	const u32 sections	= sizeof(used.e) / sizeof(used.e[0]);
	if (io.Capturing())
	{
		STasEdUsedGrenades	live;
		TasEdWorldGetUsedGrenades(live);
		used.count		= live.count < sections ? live.count : sections;
		for (u32 i = 0; i < used.count; ++i)
		{
			bounded_text(used.e[i].section, live.e[i].section);
			used.e[i].used	= live.e[i].used;
		}
		bounded_text	(used.emptied, live.emptied);
	}
	io.CountMax			("used_grenades", used.count, sections);
	for (u32 i = 0; i < used.count; ++i)
	{
		io.Pod			("used_grenades.section", used.e[i].section);
		io.Pod			("used_grenades.used", used.e[i].used);
	}
	// The section whose spent last grenade its own hide has used up (TasEdWorldGrenadeEmptied): from then on
	// live's grenade slot is empty and a press of its key has no effect, so a restore puts the mark back.
	io.Pod				("used_grenades.emptied", used.emptied);
	if (io.Restoring())
		TasEdWorldSetUsedGrenades(used);

	// The blasted set of the grenade prediction (design 2026-12-08-tas-grenade-prediction, N9, N14): the loose shells a blast
	// found that the run had not joined; one that joins later raises nadepush, so a restore puts the set back (the clean-up
	// after a restore, TasEdBlastRestoreCleanup, leaves it alone). Empty with tas_editor_predict_grenades 0.
	xr_vector<u16>&		blasted	= TasEdBlastBlasted();
	u32 blasted_count	= io.Capturing() ? (u32)blasted.size() : 0;
	io.CountMax			("blasted", blasted_count, c_tas_blasted_max);
	xr_vector<u16>		blasted_ids;
	if (io.Capturing())
		blasted_ids		= blasted;
	else
		blasted_ids.resize	(blasted_count, u16(-1));
	for (u32 i = 0; i < blasted_count; ++i)
		io.Pod			("blasted.id", blasted_ids[i]);
	if (io.Restoring() && !io.Broken())
		blasted			= blasted_ids;
	// Whether a blast hit has landed on the actor in this frozen world (fixer round 2): a later grenade's fuse is uncertain.
	u32 launched		= io.Capturing() && TasEdBlastLaunched() ? 1 : 0;
	io.CountMax			("blast_launched", launched, 1);
	if (io.Restoring() && !io.Broken())
		TasEdBlastLaunched()	= launched != 0;

	// The frozen world's simulated physics objects and the glue around them (design 2026-11-27-tas-physics-prediction, 5).
	StateVisitPhysObjects(io);
}

// The client side of the network: game-time anchors, clock offsets, the send phase and the packets
// received but not processed yet (the server's update of this tick, a hit on its way).
void StateVisitNet(CStateIO& io, u32 next_tick_ms)
{
	io.BeginChunk		("net", false);
	SStateAccess::GameTime(io, *Level().game);
	IPureClient& c		= client();
	io.Pod				("net_TimeDelta", SClientAccess::Delta(c));
	io.Pod				("net_TimeDelta_Calculated", SClientAccess::DeltaCalculated(c));
	io.Pod				("net_TimeDelta_User", SClientAccess::DeltaUser(c));
	io.TimeMs			("net_Time_LastUpdate", SClientAccess::LastUpdate(c));

	xr_vector<SPacketCopy>	packets;
	if (io.Capturing())
	{
		take_queue		(packets);
		put_queue		(packets);
	}
	u32 count			= (u32)packets.size();
	io.CountMax			("packets", count, u32(-1));
	if (!io.Capturing())
		packets.resize	(count);
	for (u32 i = 0; i < count; ++i)
	{
		SPacketCopy& p	= packets[i];
		u32 size		= (u32)p.data.size();
		io.CountMax		("packet.size", size, NET_PacketSizeLimit);	// a packet's buffer
		if (!io.Capturing())
			p.data.resize(size);
		if (size)
		{
			// The death-time stamp of the server's update: compared within one load and restored, not
			// hashed (the server's clock at sending, from before the start point in a start capture).
			const u8* stored	= io.Capturing() ? &p.data.front() : (io.Remaining() >= size ? io.Peek() : 0);
			const u32 at		= update_death_time_offset(stored, size);
			if (at)
			{
				io.Bytes		("packet.data", &p.data.front(), at);
				io.Unhashed		("packet.update_death_time", &p.data[at], 4);
				// Then the game times (game_sv_GameState::net_Export_GameTime): the server's game time and its
				// factor, the environment's game time and its factor, each a field of its own name (hashed as
				// the bytes they are, in the same order: the hash is that of one field).
				u32 next		= at + 4;
				if (next + c_update_game_times <= size)
				{
					io.Bytes	("packet.update_game_time", &p.data[next], 8);
					io.Bytes	("packet.update_game_time_factor", &p.data[next + 8], 4);
					io.Bytes	("packet.update_environment_time", &p.data[next + 12], 8);
					io.Bytes	("packet.update_environment_time_factor", &p.data[next + 20], 4);
					next		+= c_update_game_times;
				}
				if (next < size)
					io.Bytes	("packet.data", &p.data[next], size - next, next);
			}
			else if (is_event(stored, size))
			{
				// An event (a hit on its way): its type, then the client's server time at sending
				// (CGameObject::u_EventGen: Level().timeServer(), the logical clock plus the clock offsets
				// captured above as plain values), a stamp of the logical clock; then the event's own bytes.
				io.Bytes		("packet.data", &p.data.front(), 2);
				u32 sent		= 0;
				CopyMemory		(&sent, &p.data[2], 4);
				io.TimeMs		("packet.event_time", sent);
				if (io.Restoring())
					CopyMemory	(&p.data[2], &sent, 4);
				if (size > 6)
					io.Bytes	("packet.data", &p.data[6], size - 6, 6);
			}
			else
				io.Bytes		("packet.data", &p.data.front(), size);
		}
		io.Pod			("packet.r_pos", p.r_pos);
		io.TimeMs		("packet.timeReceive", p.time_receive);
	}
	if (io.Restoring())
	{
		// The packets received after the stored tick are dropped; the stored ones are put back.
		xr_vector<SPacketCopy>	dropped;
		take_queue		(dropped);
		put_queue		(packets);
	}

	io.BeginChunk		("alife_time", false);
	const u32 alife_live = ai().get_alife() && ai().get_alife()->initialized() ? 1 : 0;
	u32 alife			= alife_live;
	io.CountLive		("alife", alife, alife_live);
	if (alife)
	{
		// ai().get_alife() is const; the server's game owns the simulator and gives it back writable.
		game_sv_Single* single = smart_cast<game_sv_Single*>(Level().Server->game);
		VERIFY			(single);
		if (single)
			SStateAccess::AlifeTime(io, single->alife().time_manager());
	}

	io.BeginChunk		("level_changers", false);
	SStateAccess::LevelChangers(io);

	io.BeginChunk		("zones", false);
	SStateAccess::Zones	(io, next_tick_ms);
}

}
