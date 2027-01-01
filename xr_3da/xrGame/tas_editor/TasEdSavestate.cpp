#include "stdafx.h"
#include "../Actor.h"
#include "../Level.h"
#include "../HUDManager.h"
#include "../CharacterPhysicsSupport.h"
#include "../PHMovementControl.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the rest of the file: templates of those headers are instantiated at its end,
// and the game headers above re-enable it, so they come first.
#pragma warning(disable: 4995)
#include "TasEdSavestate.h"
#include "TasEdStateIO.h"
#include "TasEdPhysics.h"
#include "../../TASEditorHost.h"
#include "../../srm_demo/SRMDemoFacts.h"
#include "../../TASReplayerEditor.h"
#include "../../Strafebot.h"
#include "../../TASLevelChange.h"

// The actor savestate: the order of the chunks, the clocks, the replayer's execution state, the
// strafebot, ::Random, the console values scripts change, the view, and the entry points (spec 7.5,
// amendments K1 to K6, K9, F13).
//
// Order of a blob: header, clock, physics world, scheduler, world latch, physics objects, replayer, strafebot (with the
// console values scripts change), random, character, body, movement, actor, actor cosmetic, conditions,
// wounds, inventory, material, actor view (cosmetic), net, view (cosmetic), trailer. The clock and the physics step counter come first: they are the reference
// clocks of the normalized view (K2).
//
// A restore writes every field in that order; the physics object's active flag is set through the
// engine's own Enable and Disable before the character's fields are overwritten. Then the fix-ups of
// K5 run: the character's spatial entry is moved, then the actor object's; the bones of the actor and
// of its items are recalculated on their next use. The fall effectors are captured with the camera
// manager (TasEdSavestateActor.cpp) and are no longer removed here.

extern BOOL		g_tas_strafebot;				// console_commands.cpp
extern int		g_tas_strafebot_side;
extern float	g_tas_strafebot_kick_margin;
extern float	g_tas_strafebot_band_margin;
extern BOOL		g_tas_strafebot_nofrontback;
extern BOOL		g_tas_ignore_item_collision;	// console_commands.cpp
extern BOOL		g_tas_ghost_bullets;			// console_commands.cpp

namespace tased {

void StateVisitPhysics		(CStateIO& io);								// TasEdSavestatePhysics.cpp
void StateMovePhysicsSpatial();
void StateVisitActor		(CStateIO& io);								// TasEdSavestateActor.cpp
void StateFixupActor		();
void TasEdReleaseProgramPause();								// TasEdSession.cpp
bool StateWorldCanCapture	(string128& out_why);						// TasEdSavestateWorld.cpp
bool StateWorldQueuesEmpty	(string128& out_why);
void StateVisitWorld		(CStateIO& io, bool& first_update_pending, u32 next_tick_ms);
void StateVisitNet			(CStateIO& io, u32 next_tick_ms);
void StateFinishPhysObjects	();
void StatePhysPoolClear		();												// TasEdSavestatePhysObjects.cpp											// TasEdSavestatePhysObjects.cpp

namespace {
	const u32	c_magic		= 0x31535354;	// "TSS1"
	string128	s_fault		= "";
	string128	s_fault_late	= "";		// a delayed fault: armed by the next restore, applied s_fault_delay frozen ticks later
	u32			s_fault_delay	= 0;
	u32			s_fault_left	= 0;
	bool		s_fault_armed	= false;
	bool		s_restored		= false;		// a restore succeeded since the last StateNewLoad (StateRestoredSinceLoad)
	u32			s_load		= 0;			// StateNewLoad: the boots of the session

	// The load a blob belongs to: the session's boot count and the physics world (made anew by every
	// level load). A blob of another load holds pointers into objects that no longer exist.
	u32 load_token()
	{
		return				s_load * 2654435761u ^ u32(size_t(ph_world));
	}

	static_assert(sizeof(CRandom) == 4, "CRandom changed: update the random chunk of the tas state");

	struct SVisit {
		bool		at_start_point;
		bool		first_update_pending;
		u32			tick;
		const u8*	exec;			// check: the replayer's execution state in the blob
		u32			exec_size;
	};

	const u32	c_step_clock_size	= 8;	// the copy of the replayer's step clock before its state (exec_fields)

	// The replayer's execution state: plain bytes, and the stamps of the clocks inside it as stamp fields
	// (the replayer lists where they lie in the stored bytes, TASEdExecStateStamps), so that the
	// normalized view sees them relative to their clocks (K2). source: the stored bytes (blob a), or in
	// capture the state just written.
	// The replayer's stamps do not fit the visit (more than the list holds, or a stamp of a size its clock
	// does not have): the rest of its state is plain bytes, hashed as stored; logged once per game start.
	void exec_fallback(u32 count, u32 index, const STASEdStateStamp* stamp)
	{
		static bool			logged = false;
		if (logged)
			return;
		logged				= true;
		if (stamp)
			Msg				("[tas_editor] state: the replayer's stamp %u of %u (%s, clock %u, size %u, offset %u) does not fit; the rest of its state is plain bytes",
							 index, count, stamp->name, (u32)stamp->clock, stamp->size, stamp->offset);
		else
			Msg				("[tas_editor] state: the replayer has %u stamps, more than the list holds; its state is plain bytes", count);
		FlushLog			();
	}

	void exec_fields(CStateIO& io, xr_vector<u8>& exec, const u8* source)
	{
		const u32 size		= (u32)exec.size();
		STASEdStateStamp	stamps[32];
		u32 count			= source ? TASEdExecStateStamps(source, size, stamps, 32) : 0;
		if (count > 32)
		{
			exec_fallback	(count, 0, 0);
			count			= 0;	// a layout this list does not hold: the state as plain bytes
		}
		// The replayer's step clock is the reference of its step stamps; it lies at the end of the state,
		// so a copy of it comes first (read in every mode, written by nothing: the state holds it).
		u64 step_clock		= 0;
		for (u32 i = 0; i < count; ++i)
			if (stamps[i].clock == TASED_STAMP_STEP_CLOCK && stamps[i].size == 8 && stamps[i].offset + 8 <= size)
				CopyMemory	(&step_clock, source + stamps[i].offset, 8);
		io.RefReplayerStep	("exec_state.step_clock", step_clock);
		u32 at				= 0;
		for (u32 i = 0; i < count; ++i)
		{
			const STASEdStateStamp& s	= stamps[i];
			// The size each clock's field is read with: 4 bytes for the ms clock, 4 or 8 for a boot count
			// (copied as it is), 8 for the others.
			const bool sized	= s.clock == TASED_STAMP_MS ? s.size == 4 : (s.clock == TASED_STAMP_BOOT ? (s.size == 4 || s.size == 8) : s.size == 8);
			const bool fits	= s.offset >= at && s.offset + s.size <= size && sized;
			if (!fits)
			{
				exec_fallback	(count, i, &s);
				break;
			}
			if (s.offset > at)
				io.Bytes	("exec_state", &exec[at], s.offset - at, at);
			u8* p			= &exec[s.offset];
			if (s.clock == TASED_STAMP_MS)
			{
				if (s.has_none)	io.TimeMs(s.name, *(u32*)p, u32(s.none));
				else			io.TimeMs(s.name, *(u32*)p);
			}
			else if (s.clock == TASED_STAMP_STEP)
			{
				if (s.has_none)	io.ReplayerStep(s.name, *(u64*)p, s.none);
				else			io.ReplayerStep(s.name, *(u64*)p);
			}
			else if (s.clock == TASED_STAMP_STEP_CLOCK || s.clock == TASED_STAMP_BOOT)
				io.Unhashed		(s.name, p, s.size);	// the reference itself; the boot's loading counts
			else if (s.clock == TASED_STAMP_TICK)
			{
				if (s.has_none)	io.Tick(s.name, *(u64*)p, s.none);
				else			io.Tick(s.name, *(u64*)p);
			}
			else
				io.Bytes	("exec_state", p, s.size, s.offset);
			at				= s.offset + s.size;
		}
		if (at < size)
			io.Bytes		("exec_state", &exec[at], size - at, at);
	}

	void Visit(CStateIO& io, SVisit& v)
	{
		io.BeginChunk		("header", false);
		u32 magic			= c_magic;
		io.CountLive		("magic", magic, c_magic);
		u32 actor_id		= g_actor->ID();
		io.CountLive		("actor_id", actor_id, u32(g_actor->ID()));
		u32 load			= load_token();
		io.Unhashed			("load", &load, sizeof(load));	// checked by header_fits; another in every load, not hashed

		// The clocks: the tick counter, the logical time, the precache counter and the deltas of the last
		// tick. Restored first: every stamp of the logical clock inside the state stays valid because the
		// clock is rewound with it (spec 7.5).
		io.BeginChunk		("clock", false);
		STASEdClock clock;
		u32 delta_ms		= 0;
		float delta_s		= 0.f;
		ZeroMemory			(&clock, sizeof(clock));
		if (io.Capturing())
		{
			TASEditorClockSave	(clock);
			delta_ms		= Device.dwTimeDelta;
			delta_s			= Device.fTimeDelta;
			if (v.at_start_point)
			{
				// Inside the autostart decision point the tick has already advanced the clock: the state is
				// stored as before that tick (the actor has not moved yet in it).
				clock.tick		-= 1;
				clock.time_ms	-= delta_ms;
			}
		}
		io.RefTick			("tick", clock.tick);
		io.RefTime			("time_ms", clock.time_ms);
		io.Pod				("precache_frames", clock.precache_frames);
		io.Pod				("dwTimeDelta", delta_ms);
		io.Pod				("fTimeDelta", delta_s);
		if (io.Restoring())
		{
			// A restore that ends a counting precache (checkpoints hold none) skips the engine's end block:
			// its light and the loading shaders go here (TASEditorEndPrecacheVisuals).
			const bool ends_precache	= Device.dwPrecacheFrame > 0 && clock.precache_frames == 0;
			TASEditorClockLoad	(clock);
			if (ends_precache)
				TASEditorEndPrecacheVisuals	();
			Device.dwTimeDelta	= delta_ms;
			Device.fTimeDelta	= delta_s;
		}
		v.tick				= u32(clock.tick);

		StateVisitWorld		(io, v.first_update_pending, clock.time_ms + delta_ms);

		// The replayer's execution state (K9): serialized field by field by the replayer itself, frame
		// stamps relative, no copies of clocks, no program.
		io.BeginChunk		("replayer", false);
		xr_vector<u8>		exec;
		u32 exec_size		= io.Capturing() ? TASEdExecStateSave(0, 0) : 0;
		io.CountMax			("size", exec_size, u32(-1));
		exec.resize			(exec_size);
		if (io.Capturing() && exec_size)
			TASEdExecStateSave(&exec.front(), exec_size);
		// In the blob the state follows the copy of the replayer's step clock (exec_fields).
		const u8* stored	= exec_size && !io.Capturing() && io.Remaining() >= exec_size + c_step_clock_size ? io.Peek() + c_step_clock_size : 0;
		if (io.Checking() && stored)
		{
			// The replayer's acceptance is the last check of a restore (StateRestore).
			v.exec			= stored;
			v.exec_size		= exec_size;
		}
		if (exec_size)
			exec_fields		(io, exec, io.Capturing() ? &exec.front() : stored);
		if (io.Restoring() && exec_size && !TASEdExecStateLoad(&exec.front(), exec_size))
			io.Fail			("exec_state");

		// The strafebot controller and the console values scripts change and the simulation reads (K3).
		// tas_ignore_item_collision rides here too: the replayer records it with the strafebot values at a
		// program's start (spec A7), so a restore must put back its value at that tick, or the next start
		// records a value a stopped run left behind. TAS, tas_ghost_bullets (design 2026-12-10-tas-ghost-bullets, D6):
		// the same for tas_ghost_bullets, also in the A7 record.
		io.BeginChunk		("strafebot", false);
		xr_vector<u8>		bot;
		const u32 bot_live	= StrafebotStateSave(0, 0);
		u32 bot_size		= io.Capturing() ? bot_live : 0;
		io.CountLive		("size", bot_size, bot_live);
		if (io.Mode() != eModeCapture && bot_size > io.Remaining())
			io.Fail			("controller");
		bot.resize			(io.Broken() ? 0 : bot_size);
		if (io.Capturing() && bot_size)
			StrafebotStateSave(&bot.front(), bot_size);
		if (bot.size())
			io.Bytes		("controller", &bot.front(), bot_size);
		if (io.Restoring() && bot.size() && !StrafebotStateLoad(&bot.front(), bot_size))
			io.Fail			("controller");
		io.Pod				("tas_strafebot", g_tas_strafebot);
		io.Pod				("tas_strafebot_side", g_tas_strafebot_side);
		io.Pod				("tas_strafebot_kick_margin", g_tas_strafebot_kick_margin);
		io.Pod				("tas_strafebot_band_margin", g_tas_strafebot_band_margin);
		io.Pod				("tas_strafebot_nofrontback", g_tas_strafebot_nofrontback);
		io.Pod				("tas_ignore_item_collision", g_tas_ignore_item_collision);
		io.Pod				("tas_ghost_bullets", g_tas_ghost_bullets);

		// ::Random (one 32-bit word, no getter): copied as an object.
		io.BeginChunk		("random", false);
		CRandom random		= ::Random;
		io.Unhashed			("::Random", (void*)&random, sizeof(random));
		if (io.Restoring())
			CopyMemory		((void*)&::Random, (const void*)&random, sizeof(random));

		StateVisitPhysics	(io);
		StateVisitActor		(io);
		StateVisitNet		(io, clock.time_ms + delta_ms);

		// The view (K3, K5, K6): the ten device camera values and the HUD ray result. Restored, never
		// compared or hashed: the engine's own update produces them again on the next tick.
		io.BeginChunk		("view", true);
		io.Pod				("vCameraPosition", Device.vCameraPosition);
		io.Pod				("vCameraDirection", Device.vCameraDirection);
		io.Pod				("vCameraTop", Device.vCameraTop);
		io.Pod				("vCameraRight", Device.vCameraRight);
		io.Pod				("mView", Device.mView);
		io.Pod				("mProject", Device.mProject);
		io.Pod				("mFullTransform", Device.mFullTransform);
		io.Pod				("mInvFullTransform", Device.mInvFullTransform);
		io.Pod				("fFOV", Device.fFOV);
		io.Pod				("fASPECT", Device.fASPECT);
		collide::rq_result& ray	= HUD().GetCurrentRayQuery();
		io.Ptr				("hud_ray.O", ray.O);
		io.Pod				("hud_ray.range", ray.range);
		io.Pod				("hud_ray.element", ray.element);
		// The smooth-camera tracker of tas_strafebot_smoothcam: render-only, so it rides in this chunk and not
		// in the hashed strafebot block, and a checkpoint compares equal with the variable on or off.
		u8 smoothcam[64];
		ZeroMemory			(smoothcam, sizeof(smoothcam));
		const u32 smoothcam_size	= StrafebotSmoothCamStateSave(0, 0);
		R_ASSERT			(smoothcam_size <= sizeof(smoothcam));
		if (io.Capturing())
			StrafebotSmoothCamStateSave(smoothcam, sizeof(smoothcam));
		io.Bytes			("strafebot_smoothcam", smoothcam, smoothcam_size);
		if (io.Restoring() && !io.Broken())
			StrafebotSmoothCamStateLoad(smoothcam, smoothcam_size);

		io.BeginChunk		("trailer", false);
		u32 end				= c_magic;
		io.CountLive		("end", end, c_magic);
	}

	bool header_fits(const SStateBlob& blob, string128& out_error)
	{
		if (blob.bytes.size() < 12)
		{
			strcpy_s		(out_error, sizeof(out_error), "the state is empty");
			return false;
		}
		u32 magic, actor_id, load;
		CopyMemory			(&magic, &blob.bytes.front(), 4);
		CopyMemory			(&actor_id, &blob.bytes.front() + 4, 4);
		CopyMemory			(&load, &blob.bytes.front() + 8, 4);
		if (magic != c_magic)
		{
			strcpy_s		(out_error, sizeof(out_error), "the state has another layout");
			return false;
		}
		if (!g_actor || actor_id != u32(g_actor->ID()))
		{
			strcpy_s		(out_error, sizeof(out_error), "the state belongs to another actor");
			return false;
		}
		if (load != load_token())
		{
			strcpy_s		(out_error, sizeof(out_error), "the state belongs to another load");
			return false;
		}
		return true;
	}
}

bool StateCanCapture(string128& out_why)
{
	out_why[0]				= 0;
	if (!g_pGameLevel || !g_actor)
	{
		strcpy_s			(out_why, sizeof(out_why), "there is no actor");
		return false;
	}
	if (!g_actor->g_Alive())
	{
		strcpy_s			(out_why, sizeof(out_why), "the actor is dead");
		return false;
	}
	if (!g_actor->character_physics_support() || !g_actor->character_physics_support()->movement()->PHCharacter())
	{
		strcpy_s			(out_why, sizeof(out_why), "the actor has no physics character");
		return false;
	}
	return StateWorldCanCapture(out_why);
}

void StateCapture(SStateBlob& out, bool at_start_point)
{
	out.bytes.clear			();
	out.bytes.reserve		(16 * 1024);
	CStateIO io				(eModeCapture, &out.bytes, 0, 0, 0, 0);
	SVisit v				= { at_start_point, false, 0, 0, 0 };
	Visit					(io, v);
	out.tick				= v.tick;
	out.first_update_pending	= v.first_update_pending;
}

// A restore is two passes over the same description (Visit). The first only checks: every count,
// presence flag and size against the live structures, every chunk boundary, the world's event queues the
// state does not hold (empty, as a capture needs them: what they held would be delivered into the restored
// world; minor 18 of the whole-branch review), and at its end the replayer's acceptance of the execution
// state. A refused restore names the field ("chunk.field") and has touched nothing of the actor, the
// physics, the clocks or the queues. The replayer's acceptance test is its load (TASEdExecStateLoad): when
// it accepts, the replayer holds the stored state from then on, so it is the last check, and nothing after
// it refuses (minor 15).
bool StateRestore(const SStateBlob& in, string128& out_error)
{
	out_error[0]			= 0;
	if (!header_fits(in, out_error))
		return false;
	{
		CStateIO check		(eModeCheck, 0, &in.bytes.front(), (u32)in.bytes.size(), 0, 0);
		SVisit v			= { false, false, 0, 0, 0 };
		Visit				(check, v);
		if (check.Broken() || check.Remaining())
		{
			strcpy_s		(out_error, sizeof(out_error), check.Broken() ? check.Difference() : "trailer.size");
			return false;
		}
		string128			why;
		if (!StateWorldQueuesEmpty(why))
		{
			sprintf_s		(out_error, sizeof(out_error), "world.queues (%s)", why);
			return false;
		}
		if (v.exec_size && !TASEdExecStateLoad(v.exec, v.exec_size))
		{
			strcpy_s		(out_error, sizeof(out_error), "replayer.exec_state");
			return false;
		}
	}
	// A latched answer to the change-level box, an open mirror and the script's pause belong to the world being
	// left (design 2026-11-25-tas-pulses-keep-prediction, 4): every restore, whoever asks for it, drops them once
	// its checks have passed.
	SRMDemoNoteFeature		(SRMD_FEATURE_SAVESTATE, 0);	// a demo says that a savestate was loaded (srm demos, R7)
	TASLevelChangeAbort		();
	TasEdReleaseProgramPause();
	// The frozen world's ghost projectiles go first, without a touch step, before any state is written (design
	// 2026-11-27-tas-physics-prediction, 4.3 and 5); the chunk physics_objects makes the captured ones again.
	TasEdPhysTeardownGhosts	();
	// TAS, tas_ghost_bullets (design 2026-12-10-tas-ghost-bullets, D6): the switch rides in the chunk "strafebot", so a
	// value typed in the console during a session is put back by the next restore; one line tells when it changes.
	const BOOL ghost_before	= g_tas_ghost_bullets;
	CStateIO io				(eModeRestore, 0, &in.bytes.front(), (u32)in.bytes.size(), 0, 0);
	io.SetFault				(s_fault);
	SVisit v				= { false, false, 0, 0, 0 };
	Visit					(io, v);
	if (io.FaultDone())
		s_fault[0]			= 0;
	if (io.Broken() || io.Remaining())
	{
		// Cannot happen after a clean check (both passes read the same description). The replayer and the
		// fields before the break were written: the world descends from this restore (R1), not from the save.
		sprintf_s			(out_error, sizeof(out_error), "%s (after the check)", io.Broken() ? io.Difference() : "trailer.size");
		s_restored			= true;
		return false;
	}
	// The simulated physics objects' order, spatial entries, dirty flags and drawn transforms (design
	// 2026-11-27-tas-physics-prediction, 5 and 4.6), now that the character has its activity.
	StateFinishPhysObjects	();
	// K5: the character's own spatial entry first, then the object's; bones, effectors.
	StateMovePhysicsSpatial	();
	g_actor->spatial_move	();
	StateFixupActor			();
	s_restored				= true;
	if (!ghost_before != !g_tas_ghost_bullets)
		Msg					("[tas_editor] restore: tas_ghost_bullets %s -> %s (the value of the restored tick)", ghost_before ? "on" : "off",
							 g_tas_ghost_bullets ? "on" : "off");
	// A delayed fault of the test switch counts its ticks from this restore.
	if (s_fault_late[0])
	{
		s_fault_armed		= true;
		s_fault_left		= s_fault_delay;
	}
	return true;
}

bool StateEqual(const SStateBlob& a, const SStateBlob& b, string128& out_field)
{
	out_field[0]			= 0;
	if (a.bytes.empty() || b.bytes.empty())
	{
		strcpy_s			(out_field, sizeof(out_field), "header.empty");
		return false;
	}
	CStateIO io				(eModeCompare, 0, &a.bytes.front(), (u32)a.bytes.size(), &b.bytes.front(), (u32)b.bytes.size());
	SVisit v				= { false, false, 0, 0, 0 };
	Visit					(io, v);
	if (io.Done() || io.Broken())
	{
		strcpy_s			(out_field, sizeof(out_field), io.Difference()[0] ? io.Difference() : "header.size");
		return false;
	}
	return true;
}

u32 StateNormalizedHash(const SStateBlob& blob)
{
	if (blob.bytes.empty())
		return 0;
	CStateIO io				(eModeHash, 0, &blob.bytes.front(), (u32)blob.bytes.size(), 0, 0);
	SVisit v				= { false, false, 0, 0, 0 };
	Visit					(io, v);
	return io.Hash			();
}

bool StateNormalizedDiff(const SStateBlob& a, const SStateBlob& b, string128& out_field, string1024* out_all,
						 const char* const* listed, u32 listed_count, string1024* out_listed, const u32* listed_groups)
{
	out_field[0]			= 0;
	if (out_all)
		(*out_all)[0]		= 0;
	if (out_listed)
		(*out_listed)[0]	= 0;
	if (a.bytes.empty() || b.bytes.empty())
	{
		strcpy_s			(out_field, sizeof(out_field), "header.empty");
		return false;
	}
	CStateIO io				(eModeNormCompare, 0, &a.bytes.front(), (u32)a.bytes.size(), &b.bytes.front(), (u32)b.bytes.size());
	io.SetListed			(listed, listed ? listed_count : 0, listed_groups);
	SVisit v				= { false, false, 0, 0, 0 };
	Visit					(io, v);
	io.EndListed			();
	if (out_all)
		strcpy_s			(*out_all, sizeof(*out_all), io.AllDifferences());
	if (out_listed)
		strcpy_s			(*out_listed, sizeof(*out_listed), io.ListedDifferences());
	if (io.Differences() || io.Broken())
	{
		strcpy_s			(out_field, sizeof(out_field), io.Difference()[0] ? io.Difference() : "header.size");
		return false;
	}
	return true;
}

void StateNewLoad()
{
	StatePhysPoolClear		();		// the baselines the checkpoints of the load before referenced (their blobs are refused now)
	++s_load;
	s_restored				= false;
	// A delayed fault that counts from a restore of the load before is gone with that load.
	if (s_fault_armed)
	{
		s_fault_armed		= false;
		s_fault_late[0]		= 0;
	}
}

void StateFaultInject(LPCSTR field, u32 delay_ticks)
{
	s_fault[0]				= 0;
	s_fault_late[0]			= 0;
	s_fault_armed			= false;
	s_fault_delay			= delay_ticks;
	strcpy_s				(delay_ticks ? s_fault_late : s_fault, sizeof(s_fault), field ? field : "");
}

bool StateRestoredSinceLoad()
{
	return s_restored;
}

bool StateFaultTick()
{
	if (!s_fault_armed)
		return false;
	if (s_fault_left)
		--s_fault_left;
	return s_fault_left == 0;
}

bool StateFaultApply()
{
	string128				why;
	if (!s_fault_armed || s_fault_left || !StateCanCapture(why))
		return false;
	SStateBlob				now;
	StateCapture			(now, false);
	strcpy_s				(s_fault, sizeof(s_fault), s_fault_late);
	s_fault_late[0]			= 0;
	s_fault_armed			= false;
	string128				error;
	const bool ok			= StateRestore(now, error);
	Msg						("[tas_editor] selftest fault applied %s%s%s", s_fault[0] ? "(not found) " : "", ok ? "" : "restore refused: ", ok ? "" : error);
	FlushLog				();
	s_fault[0]				= 0;
	return ok;
}

bool StateFieldOffset(const SStateBlob& blob, LPCSTR field, u32& out_offset, u32& out_size)
{
	out_offset				= 0;
	out_size				= 0;
	if (blob.bytes.empty())
		return false;
	CStateIO io				(eModeDescribe, 0, &blob.bytes.front(), (u32)blob.bytes.size(), 0, 0);
	io.SetFind				(field);
	SVisit v				= { false, false, 0, 0, 0 };
	Visit					(io, v);
	return io.Found			(out_offset, out_size);
}

void StateDescribe(const SStateBlob& blob)
{
	if (blob.bytes.empty())
		return;
	CStateIO io				(eModeDescribe, 0, &blob.bytes.front(), (u32)blob.bytes.size(), 0, 0);
	SVisit v				= { false, false, 0, 0, 0 };
	Visit					(io, v);
	Msg						("[tas_editor] state bytes=%u tick=%u", (u32)blob.bytes.size(), blob.tick);
	FlushLog				();
}

}
