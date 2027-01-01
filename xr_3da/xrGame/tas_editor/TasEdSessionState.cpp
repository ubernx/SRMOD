#include "stdafx.h"
#include "../Actor.h"
#include "../Inventory.h"
#include "../Weapon.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the rest of the file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdSession.h"
#include "TasEdSavestate.h"
#include "TasEdWorld.h"
#include "core/TasEdCheckpointPolicy.h"
#include "../TasFrozenWindows.h"
#include "../../TASLockstepMath.h"
#include <map>

// The round trip of the actor savestate (spec 7.5, 17.3; Task 11): "tas_editor_selftest state".
//
// 1. Record: a reset by reload that records the path anew, with a capture at the start point (inside
//    the autostart decision point, tick 0) and at every tick boundary after it.
// 2. Segments: for each restore tick (0 and every 25th tick of the path), from the last to the first:
//    restore its capture, run to the next restore tick (from the last one to the end of the path, which
//    is less than 25 ticks away) with every sample compared with the recorded one, and at the end compare
//    the state with the capture recorded at that tick. Right after every restore the state is captured
//    and compared with the restored capture (what the setters and fix-ups leave). Tick 0, when it has a
//    capture, comes first: a restore from the end of the path back to the start; and the last restore
//    tick comes once more at the end: a restore forward, from the segment of the first restore tick.
//    One line per segment:
//      [tas_editor] selftest state tick=<t> PASS
//      [tas_editor] selftest state tick=<t> FAIL at tick <n> field <chunk.field>
//      [tas_editor] selftest state tick=<t> SKIPPED (nothing after it)     (the last sample: not counted)
//    (a sample that differs names "sample.<field>"), and at the end
//      [tas_editor] selftest state done pass=<n> fail=<n>
//
// Ticks have the meanings of the session (TasEdSession.h): a capture "at tick T" is the state in which
// ticks 0 to T-1 have run, and sample T is the first one the run after its restore records.

namespace tased {

namespace {
	const char* const	c_log_prefix		= "[tas_editor]";
	const u32			c_restore_every		= 25;	// the checkpoint interval of spec 7.5
	const char* const	c_first_file		= "tas_tests\\tas_test_state_first.bin";	// in $app_data_root$
	const char* const	c_lift_file			= "tas_tests\\tas_test_state_lift.bin";		// in $app_data_root$

	// The first capture of an earlier game start (scenario state_roundtrip removes the file before its
	// first start): its session tick, then its bytes.
	bool read_first_capture(u32& out_tick, SStateBlob& out)
	{
		string_path			path;
		FS.update_path		(path, "$app_data_root$", c_first_file);
		FILE* f				= fopen(path, "rb");
		if (!f)
			return			false;
		u32 tick			= 0;
		bool ok				= fread(&tick, sizeof(tick), 1, f) == 1;
		u8					buffer[4096];
		size_t				got;
		out.bytes.clear		();
		while (ok && (got = fread(buffer, 1, sizeof(buffer), f)) > 0)
			out.bytes.insert(out.bytes.end(), buffer, buffer + got);
		fclose				(f);
		out_tick			= tick;
		return				ok && !out.bytes.empty();
	}

	void write_first_capture(u32 tick, const SStateBlob& blob)
	{
		string_path			path;
		FS.update_path		(path, "$app_data_root$", c_first_file);
		FILE* f				= fopen(path, "wb");
		if (!f)
			return;
		fwrite				(&tick, sizeof(tick), 1, f);
		fwrite				(&blob.bytes.front(), 1, blob.bytes.size(), f);
		fclose				(f);
	}

	// The captures from the lift's tick on of an earlier game start with the lift aid (fix round 3 of
	// Task 11): per capture its session tick, its size and its bytes.
	bool read_lift_captures(std::map<u32, SStateBlob>& out)
	{
		string_path			path;
		FS.update_path		(path, "$app_data_root$", c_lift_file);
		FILE* f				= fopen(path, "rb");
		if (!f)
			return			false;
		out.clear			();
		u32 head[2];
		bool ok				= true;
		while (ok && fread(head, sizeof(head), 1, f) == 1)
		{
			SStateBlob&		blob = out[head[0]];
			blob.bytes.resize	(head[1]);
			ok				= head[1] && fread(&blob.bytes.front(), 1, head[1], f) == head[1];
		}
		fclose				(f);
		return				ok && !out.empty();
	}

	void write_lift_captures(const std::map<u32, SStateBlob>& captures, u32 from)
	{
		string_path			path;
		FS.update_path		(path, "$app_data_root$", c_lift_file);
		FILE* f				= fopen(path, "wb");
		if (!f)
			return;
		for (std::map<u32, SStateBlob>::const_iterator it = captures.lower_bound(from); it != captures.end(); ++it)
		{
			const u32 head[2]	= { it->first, (u32)it->second.bytes.size() };
			if (!head[1])
				continue;
			fwrite			(head, sizeof(head), 1, f);
			fwrite			(&it->second.bytes.front(), 1, head[1], f);
		}
		fclose				(f);
	}
}

struct SStateSelftest {
	enum EPhase { eRecord = 0, eSegments };
	EPhase					phase;
	std::map<u32, SStateBlob>	captures;			// tick -> state, recorded in the first phase
	std::map<u32, u32>		epochs;				// tick -> the frozen world's epoch at the capture (plan 2026-12-03-tas-loot-live-vs-true A3a)
	u32						capture_refused;		// boundaries at which StateCanCapture said no
	std::vector<u32>		order;					// restore ticks, from the last to the first
	u32						next;
	bool					running;				// a segment runs
	u32						start, end;
	bool					failed, compared;
	u32						pass, fail;
	float					capture_ms;				// real time of all captures of the first phase
	u32						capture_count;
	u32						bytes_max;
	u32						zoomed;					// boundaries of the recording at which the active weapon was zoomed
	string128				start_refused;			// why the start point was not captured, "" when it was
	SStateBlob				before_reset;			// a capture of the load the self-test began in (the load token's test)
	bool					before_valid;
	SStateSelftest() : phase(eRecord), capture_refused(0), next(0), running(false), start(0), end(0), failed(false), compared(false),
		pass(0), fail(0), capture_ms(0.f), capture_count(0), bytes_max(0), zoomed(0), before_valid(false) { start_refused[0] = 0; }
};

// The normalized view of the first capture across game starts (K2; fix round 2 of Task 11): the first
// start stores its first capture in a file, every later start compares its capture of the same tick
// with it (StateNormalizedHash and StateNormalizedDiff). One line:
//   [tas_editor] selftest state across starts tick=<t> hash=<h> previous=stored
//   [tas_editor] selftest state across starts tick=<t> hash=<h> previous=<h> diff=<none|chunk.field> all=<fields>
//   [tas_editor] selftest state across starts tick=<t> no capture at that tick
static void state_across_starts(SStateSelftest& st)
{
	if (st.captures.empty())
		return;
	SStateBlob					previous;
	u32							tick = 0;
	if (!read_first_capture(tick, previous))
	{
		const SStateBlob&		first = st.captures.begin()->second;
		write_first_capture		(st.captures.begin()->first, first);
		Msg						("%s selftest state across starts tick=%u hash=%08X previous=stored", c_log_prefix, st.captures.begin()->first, StateNormalizedHash(first));
		FlushLog				();
		return;
	}
	std::map<u32, SStateBlob>::iterator same = st.captures.find(tick);
	if (same == st.captures.end())
	{
		Msg						("%s selftest state across starts tick=%u no capture at that tick", c_log_prefix, tick);
		FlushLog				();
		return;
	}
	string128					field;
	string1024					all;
	const bool equal			= StateNormalizedDiff(previous, same->second, field, &all);
	Msg							("%s selftest state across starts tick=%u hash=%08X previous=%08X diff=%s all=%s", c_log_prefix, tick,
								 StateNormalizedHash(same->second), StateNormalizedHash(previous), equal ? "none" : field, all[0] ? all : "-");
	FlushLog					();
}

// With the lift aid (fix round 3 of Task 11): the captures from the lift's tick on across game starts,
// the fall and its hit included. The first start with the lift stores them, every later one compares
// each of its captures of a stored tick with the stored one (StateNormalizedDiff). One line:
//   [tas_editor] selftest state across starts after the lift from=<t> captures=<n> previous=stored
//   [tas_editor] selftest state across starts after the lift from=<t> compared=<n> differ=<n> diff=<none|tick <t> chunk.field> all=<fields>
// (diff: the first difference with its values; all: every field that differs at any compared tick, by
// name, as many as fit).
static void state_across_starts_lift(SStateSelftest& st, u32 lift_tick)
{
	if (lift_tick == u32(-1) || st.captures.empty())
		return;
	std::map<u32, SStateBlob>	previous;
	if (!read_lift_captures(previous))
	{
		write_lift_captures		(st.captures, lift_tick);
		u32 count				= 0;
		for (std::map<u32, SStateBlob>::const_iterator it = st.captures.lower_bound(lift_tick); it != st.captures.end(); ++it)
			++count;
		Msg						("%s selftest state across starts after the lift from=%u captures=%u previous=stored", c_log_prefix, lift_tick, count);
		FlushLog				();
		return;
	}
	u32 compared = 0, differ = 0;
	string128					diff;
	std::string					names;		// " name name ... "
	strcpy_s					(diff, sizeof(diff), "none");
	for (std::map<u32, SStateBlob>::const_iterator it = previous.begin(); it != previous.end(); ++it)
	{
		std::map<u32, SStateBlob>::iterator same = st.captures.find(it->first);
		if (same == st.captures.end())
		{
			if (!differ++)
				sprintf_s		(diff, sizeof(diff), "tick %u no capture", it->first);
			continue;
		}
		++compared;
		string128				field;
		string1024				all;
		if (StateNormalizedDiff(it->second, same->second, field, &all))
			continue;
		if (!differ++)
			_snprintf_s			(diff, sizeof(diff), _TRUNCATE, "tick %u %s", it->first, field);
		// Every field by its name (the values and the offset cut off), once.
		for (char* item = strtok(all, " "); item; item = strtok(0, " "))
		{
			std::string			name = item;
			const size_t cut	= name.find_first_of("=@");
			if (cut != std::string::npos)
				name.erase		(cut);
			if (names.find(" " + name + " ") == std::string::npos && names.size() < 900)
				names			+= (names.empty() ? " " : "") + name + " ";
		}
	}
	Msg							("%s selftest state across starts after the lift from=%u compared=%u differ=%u diff=%s all=%s", c_log_prefix, lift_tick,
								 compared, differ, diff, names.empty() ? "-" : names.substr(1, names.size() - 2).c_str());
	FlushLog					();
}

// The load token: the capture taken before the recording's reset belongs to the load before it, and its
// restore must be refused before anything is written. One line:
//   [tas_editor] selftest state load token PASS restore refused: the state belongs to another load
//   [tas_editor] selftest state load token FAIL <what happened>
//   [tas_editor] selftest state load token SKIPPED (no capture before the reset)
static void state_load_token(SStateSelftest& st)
{
	if (!st.before_valid)
	{
		Msg						("%s selftest state load token SKIPPED (no capture before the reset)", c_log_prefix);
		FlushLog				();
		return;
	}
	string128					error;
	const bool restored			= StateRestore(st.before_reset, error);
	if (!restored && !xr_strcmp(error, "the state belongs to another load"))
		Msg						("%s selftest state load token PASS restore refused: %s", c_log_prefix, error);
	else
		Msg						("%s selftest state load token FAIL %s%s", c_log_prefix, restored ? "restore accepted" : "restore refused: ", restored ? "" : error);
	FlushLog					();
	st.before_reset.bytes.clear	();
	st.before_valid				= false;
}

void CSession::RequestStateSelftest(bool corrupt)
{
	m_req_selftest		= corrupt ? 2 : 1;
}

void CSession::SetLift(u32 tick, float metres)
{
	m_lift_tick			= metres > 0.f ? tick : u32(-1);
	m_lift_metres		= metres;
}

namespace {
	u32		s_zoom_from		= u32(-1);	// the zoom aid (SetZoomAid): u32(-1) when none
	u32		s_zoom_to		= u32(-1);

	CWeapon* active_weapon()
	{
		PIItem item			= g_actor ? g_actor->inventory().ActiveItem() : 0;
		return				item ? smart_cast<CWeapon*>(item) : 0;
	}
}

void CSession::SetZoomAid(u32 from, u32 to)
{
	s_zoom_from			= from < to ? from : u32(-1);
	s_zoom_to			= from < to ? to : u32(-1);
}

// ApplyPerturb, after the sample of every tick: the lift of the test aid, in every run at the same tick
// (a damaging fall the frozen world repeats).
void CSession::ApplyLift(u32 index)
{
	// The zoom aid (fix round 2 of Task 11): the engine's own zoom of the active weapon, as the zoom key
	// would do it, without a zoom item in the script. The frozen world runs the zoom key itself too (design
	// 2026-11-27-tas-fire-zoom-prediction); the aid stays for the round trip that zooms a script without one.
	if (g_actor && (index == s_zoom_from || index == s_zoom_to))
	{
		CWeapon* weapon		= active_weapon();
		if (weapon && index == s_zoom_from && !weapon->IsZoomed())
			weapon->OnZoomIn	();
		else if (weapon && index == s_zoom_to && weapon->IsZoomed())
			weapon->OnZoomOut	();
		Msg					("%s zoom tick=%u %s zoomed=%d", c_log_prefix, index, weapon ? "weapon" : "no weapon", weapon && weapon->IsZoomed() ? 1 : 0);
		FlushLog			();
	}
	if (index != m_lift_tick || !g_actor || m_lift_metres <= 0.f)
		return;
	// As the test driver's @move_up: the engine's MoveActor, the view direction kept.
	Fvector				position	= g_actor->Position();
	position.y			+= m_lift_metres;
	const SRotation&	orientation	= g_actor->Orientation();
	Fvector				direction;
	direction.set		(-orientation.pitch, orientation.yaw, 0.f);
	g_actor->MoveActor	(position, direction);
	Msg					("%s lifted tick=%u by %.1f", c_log_prefix, index, m_lift_metres);
	FlushLog			();
}

// The global ::Random. Inside the ticks and between them it is drawn by code whose number of draws
// follows the rendered frames and the model's animation (rain, ambient sounds, steps, particles, bone
// visibility), which neither a time-sliced session nor a savestate holds constant. In a frozen world
// (only there: live runs and play outside the editor are untouched) the session therefore seeds the
// generator before every tick, and on every frame of PlanFrame, from the tick the world stands at, so
// that the generator's own word is the same in every run of a tick and after a restore (spec 7.5
// "Random"). The round trip without the reseed (Task 11, fix round 1) found no field but that word
// which differs without it, a damaging fall included (the actor's wound size has its own factor in
// lockstep, EntityCondition.cpp).
// The seed is tas_tick_seed (TASLockstepMath.h), the one function the game outside the editor seeds ::Random with
// on every tick after a load (TASLoadClock.h); the tick base differs: here the tick the session stands at (m_cursor,
// counted from the start point), outside the tick counted from the load's start. For a script that does not fire,
// the prediction does not depend on the word: the frozen world simulates the actor only, and the path of an actor
// that does not fire draws nothing from ::Random in lockstep (its wounds have their own factor). A frozen run fires
// and zooms (design 2026-11-27-tas-fire-zoom-prediction): the weapon's shot (its dispersion, the misfire roll) and the
// actor's effectors (WeaponFire.cpp, ActorEffector.cpp) draw from ::Random, seeded here per tick, and the actor's shot
// and zoom seeds come from TasEdWorldFrozenSeed, the logical clock counted from the takeover of the boot (its origin is
// set there, TasEdWorldSetSeedOrigin, not here: a press dispatched after a restore in the same frame must not read a
// tick of the run left behind); so a re-run of a tick and a restore draw the same. The session never seeds the C runtime's rand(), which feeds only the direction of the bullet
// a frozen world does not add (CBulletManager::AddBullet). The live game seeds ::Random and rand() from the tick
// counted from the load and the shot seed from its clock: the recoil's random part and a misfire can differ between
// the prediction and a live run (the design's known limits, 10). A slot switch (a pulse the frozen run now dispatches) is not
// covered either: the HUD's random_anim draws ::Random to pick a draw or holster motion when an item has several
// (WeaponHUD.cpp:196-199), so the two worlds can switch an item a tick apart (design
// 2026-11-25-tas-pulses-keep-prediction, 3, known limit). The seed keeps the word equal between runs of a tick and
// after a restore, and the savestate does not hash it (TasEdSavestate.cpp, chunk "random").
void CSession::SimRandomSeed()
{
	if (!TasEdWorldFrozen())
		return;
	::Random.seed		(s32(tas_tick_seed(m_cursor, c_tas_seed_stream_random)));
}

// "tas_editor_selftest state_corrupt" (fix round 1 of Task 11): a capture of the state the session
// stands in, then restores of three damaged copies of it. Each copy also has the lowest bit of an
// early simulation field flipped ("body.lvel"), so that a restore that wrote anything before it
// refused would show in the state afterwards. Each restore must be refused with the damaged field
// named, and the state afterwards must equal the capture. One line per copy:
//   [tas_editor] selftest state_corrupt <copy> PASS restore refused: <chunk.field>
//   [tas_editor] selftest state_corrupt <copy> FAIL <what happened>
// and at the end
//   [tas_editor] selftest state_corrupt done pass=<n> fail=<n>
void CSession::StateCorruptSelftest()
{
	string128					why;
	if (!StateCanCapture(why))
	{
		Msg						("%s selftest state_corrupt done pass=0 fail=1 (no capture: %s)", c_log_prefix, why);
		FlushLog				();
		return;
	}
	SStateBlob					original;
	StateCapture				(original, false);
	struct SCopy { LPCSTR name; LPCSTR field; int kind; };	// kind 0: cut before the field, 1: flip its lowest bit, 2: raise it by one
	const SCopy copies[]		= {
		{ "truncated",	"net.packets",				0 },
		{ "presence",	"actor.cameras.present",	1 },
		{ "count",		"inventory.m_slots.count",	2 },
	};
	u32 marker_offset = 0, marker_size = 0;
	const bool marker			= StateFieldOffset(original, "body.lvel", marker_offset, marker_size);
	u32 pass = 0, fail = 0;
	for (u32 i = 0; i < sizeof(copies) / sizeof(copies[0]); ++i)
	{
		const SCopy& c			= copies[i];
		u32 offset = 0, size = 0;
		if (!marker || !StateFieldOffset(original, c.field, offset, size) || offset <= marker_offset)
		{
			++fail;
			Msg					("%s selftest state_corrupt %s FAIL the field %s is not in the capture after body.lvel", c_log_prefix, c.name, c.field);
			FlushLog			();
			continue;
		}
		SStateBlob				copy = original;
		copy.bytes[marker_offset]	^= 1;
		if (c.kind == 0)
			copy.bytes.resize	(offset);
		else if (c.kind == 1)
			copy.bytes[offset]	^= 1;
		else
		{
			u32 value;
			CopyMemory			(&value, &copy.bytes[offset], sizeof(value));
			++value;
			CopyMemory			(&copy.bytes[offset], &value, sizeof(value));
		}
		string128				error;
		const bool restored		= StateRestore(copy, error);
		SStateBlob				after;
		StateCapture			(after, false);
		string128				field;
		const bool unchanged	= StateEqual(original, after, field);
		if (!restored && !xr_strcmp(error, c.field) && unchanged)
		{
			++pass;
			Msg					("%s selftest state_corrupt %s PASS restore refused: %s", c_log_prefix, c.name, error);
		}
		else
		{
			++fail;
			Msg					("%s selftest state_corrupt %s FAIL %s%s%s; %s%s", c_log_prefix, c.name, restored ? "restore accepted" : "restore refused: ",
								 restored ? "" : error, restored ? "" : (xr_strcmp(error, c.field) ? " (wanted the field)" : ""),
								 unchanged ? "the state is unchanged" : "the state changed at ", unchanged ? "" : field);
			if (!unchanged)
				StateRestore	(original, error);	// the session goes on from the state it stood in
		}
		FlushLog				();
	}
	Msg							("%s selftest state_corrupt done pass=%u fail=%u", c_log_prefix, pass, fail);
	FlushLog					();
}

// The end or the start of a session (CkSessionReset): a state self-test of the session before and its
// request belong to that session.
void CSession::SelftestDrop()
{
	m_req_selftest				= 0;
	SetZoomAid					(u32(-1), u32(-1));	// the zoom aid belongs to one session, as the lift aid does
	if (m_selftest)
	{
		delete					m_selftest;
		m_selftest				= 0;
	}
}

// PlanFrame, after the time requests: starts the self-test, and between the runs of its second phase
// restores the next capture.
void CSession::SelftestPlan()
{
	if (m_req_selftest)
	{
		if (m_state == eStateIdle || m_state == eStateClosing)
		{
			m_req_selftest		= 0;
			return;
		}
		if (m_state != eStateEdit)
			return;
		const u32 kind			= m_req_selftest;
		m_req_selftest			= 0;
		if (kind == 2 && !m_selftest)
		{
			StateCorruptSelftest();
			return;
		}
		if (m_selftest || !m_path.Size())
		{
			Msg					("%s error: selftest state needs a session standing in Edit with a path", c_log_prefix);
			FlushLog			();
			return;
		}
		m_selftest				= new SStateSelftest();
		Msg						("%s selftest state begin", c_log_prefix);
		FlushLog				();
		// The load token (M7 of the re-review of fix round 2): a capture of this load, which the reset below
		// replaces by another; its restore must be refused (state_load_token).
		string128				why;
		if (StateCanCapture(why))
		{
			StateCapture		(m_selftest->before_reset, false);
			m_selftest->before_valid	= true;
		}
		// The path is recorded anew by the same text, with the captures (SelftestStartPoint, SelftestAfterTick).
		StartReset				(u32(-1), true);
		return;
	}
	if (!m_selftest)
		return;
	SStateSelftest& st			= *m_selftest;
	if (m_state == eStateIdle || m_state == eStateClosing)
	{
		delete					m_selftest;
		m_selftest				= 0;
		return;
	}
	if (m_state != eStateEdit)
		return;

	if (st.phase == SStateSelftest::eRecord)
	{
		// The recording run reached its horizon.
		const u32 count			= (u32)m_path.Size();
		for (u32 t = 0; t < count; t += c_restore_every)
			if (st.captures.find(t) != st.captures.end())
				st.order.insert	(st.order.begin(), t);
		// The long jumps (fix round 2 of Task 11): tick 0, when it has a capture, first, from the end of the
		// path; the last restore tick with a segment once more at the end, forward from the segment of the
		// first restore tick.
		if (st.order.size() >= 2 && st.order.back() == 0)
		{
			st.order.pop_back	();
			st.order.insert		(st.order.begin(), 0u);
		}
		const size_t latest		= st.order.size() >= 2 && st.order.front() == 0 ? 1 : 0;
		for (size_t i = latest; st.order.size() >= 2 && i < st.order.size(); ++i)
			if (st.order[i] + 1 < count)	// a segment runs after it (not the last sample)
			{
				const u32 forward	= st.order[i];
				st.order.push_back	(forward);
				break;
			}
		Msg						("%s selftest state recorded ticks=%u captures=%u refused=%u restore_points=%u bytes_max=%u capture_us=%.1f zoomed=%u",
								 c_log_prefix, count, st.capture_count, st.capture_refused, (u32)st.order.size(), st.bytes_max,
								 st.capture_count ? st.capture_ms * 1000.f / float(st.capture_count) : 0.f, st.zoomed);
		FlushLog				();
		st.phase				= SStateSelftest::eSegments;
		state_across_starts	(st);
		state_across_starts_lift	(st, m_lift_tick);
		state_load_token	(st);
		// Tick 0 without a capture is a reload-only target (the session reloads to reach it).
		if (st.captures.find(0) == st.captures.end())
		{
			Msg					("%s selftest state tick=0 SKIPPED reload-only (%s)", c_log_prefix, st.start_refused[0] ? st.start_refused : "no capture");
			FlushLog			();
		}
	}

	if (st.running)
	{
		// The segment's run has ended: by its target (compared in SelftestAfterTick), by a sample that
		// differed (SelftestSampleDiffers), or by a horizon before its end.
		st.running				= false;
		if (!st.failed && !st.compared)
		{
			++st.fail;
			Msg					("%s selftest state tick=%u FAIL at tick %u field run.ended_before_its_end", c_log_prefix, st.start, m_cursor);
			FlushLog			();
		}
	}

	if (st.next >= st.order.size())
	{
		Msg						("%s selftest state done pass=%u fail=%u", c_log_prefix, st.pass, st.fail);
		FlushLog				();
		delete					m_selftest;
		m_selftest				= 0;
		Changed					();
		return;
	}

	const u32 t					= st.order[st.next++];
	const u32 last				= (u32)m_path.Size() - 1;
	const u32 end				= t + c_restore_every < last ? t + c_restore_every : last;
	if (end <= t)
	{
		// The last sample of the path: nothing to run after it, nothing proven.
		Msg						("%s selftest state tick=%u SKIPPED (nothing after it)", c_log_prefix, t);
		FlushLog				();
		return;
	}
	// The epoch rule (plan 2026-12-03-tas-loot-live-vs-true A3a): a capture holds no ownership state, so a capture of another
	// epoch than the world's is not restored (this round trip does not reboot): the segment is not run, not counted.
	{
		std::vector<unsigned>	epochs(1, st.epochs[t]);
		const SEpochDecision	rule = EpochRestoreDecision(epochs, 0, TasFrozenEpoch(), false);
		if (rule.kind != eEpochDirect)
		{
			Msg					("%s selftest state tick=%u SKIPPED (epoch rule: world epoch %u, capture epoch %u)", c_log_prefix, t,
								 TasFrozenEpoch(), st.epochs[t]);
			FlushLog			();
			return;
		}
	}
	string128					error;
	if (!StateRestore(st.captures[t], error))
	{
		++st.fail;
		Msg						("%s selftest state tick=%u FAIL at tick %u field restore (%s)", c_log_prefix, t, t, error);
		FlushLog				();
		return;
	}
	// The session stands at tick t of the recorded path, the program in the state of that tick (set before
	// the compare below, so that a mismatch leaves a session that matches the restored world).
	m_cursor					= t;
	m_tick_valid				= false;
	m_wait_since				= t;
	m_wait_ip					= u32(-1);
	m_wait_kind					= -1;
	m_rest_ticks				= 0;
	m_rerun						= false;
	m_after_difference			= false;
	m_return_to					= u32(-1);
	m_extend					= false;
	m_program_running			= m_finish_index < 0 || (u32)m_finish_index > t;
	// The start point: the program starts on the first tick of the run (RunTo); at any other tick it runs on
	// from its execution state (an arming left by a restore of tick 0 whose compare failed is dropped).
	m_armed						= t == 0;
	if (t != 0)
		TASEdSwapProgram		(m_program);	// the execution state holds no program
	{
		// What the restore leaves must be the restored state (the setters' side effects, the fix-ups).
		SStateBlob				after;
		StateCapture			(after, false);
		string128				field;
		if (!StateEqual(st.captures[t], after, field))
		{
			++st.fail;
			Msg					("%s selftest state tick=%u FAIL at tick %u field %s", c_log_prefix, t, t, field);
			FlushLog			();
			return;
		}
	}
	st.running					= true;
	st.start					= t;
	st.end						= end;
	st.failed					= false;
	st.compared					= false;
	RunTo						(end, eStateSimulating);
}

// TakeOver: the start point of the recording run (the decision point of the autostart, tick 0).
void CSession::SelftestStartPoint()
{
	if (!m_selftest || m_selftest->phase != SStateSelftest::eRecord)
		return;
	string128					why;
	if (!StateCanCapture(why))
	{
		++m_selftest->capture_refused;
		strcpy_s				(m_selftest->start_refused, sizeof(m_selftest->start_refused), why);
		Msg						("%s selftest state no capture at the start point: %s", c_log_prefix, why);
		FlushLog				();
		return;
	}
	CTimer						timer;
	timer.Start					();
	SStateBlob& blob			= m_selftest->captures[0];
	StateCapture				(blob, true);
	m_selftest->epochs[0]		= TasFrozenEpoch();
	m_selftest->capture_ms		+= timer.GetElapsed_sec() * 1000.f;
	++m_selftest->capture_count;
	if (blob.bytes.size() > m_selftest->bytes_max)
		m_selftest->bytes_max	= (u32)blob.bytes.size();
	Msg							("%s selftest state start point tick=%u bytes=%u first_update_pending=%d hash=%08X", c_log_prefix,
								 blob.tick, (u32)blob.bytes.size(), blob.first_update_pending ? 1 : 0, StateNormalizedHash(blob));
	FlushLog					();
}

// AfterTick, on every tick boundary of a run: the captures of the recording run, the comparison at the
// end of a segment.
void CSession::SelftestAfterTick()
{
	if (!m_selftest)
		return;
	SStateSelftest& st			= *m_selftest;
	string128					why;
	if (st.phase == SStateSelftest::eRecord)
	{
		if (m_state != eStateSimulating)
			return;
		CWeapon* weapon			= active_weapon();
		if (weapon && weapon->IsZoomed())
			++st.zoomed;
		if (!StateCanCapture(why))
		{
			++st.capture_refused;
			return;
		}
		CTimer					timer;
		timer.Start				();
		SStateBlob& blob		= st.captures[m_cursor];
		StateCapture			(blob, false);
		st.epochs[m_cursor]		= TasFrozenEpoch();
		st.capture_ms			+= timer.GetElapsed_sec() * 1000.f;
		++st.capture_count;
		if (blob.bytes.size() > st.bytes_max)
			st.bytes_max		= (u32)blob.bytes.size();
		return;
	}
	if (!st.running || st.failed || st.compared)
		return;
	if (m_cursor != st.end)
	{
		// Every boundary inside the segment is compared too: the first tick whose state differs names
		// the field, and the segment ends there.
		std::map<u32, SStateBlob>::iterator at = st.captures.find(m_cursor);
		if (at == st.captures.end() || m_cursor <= st.start)
			return;
		SStateBlob				now;
		StateCapture			(now, false);
		string128				field;
		if (StateEqual(at->second, now, field))
			return;
		st.failed				= true;
		++st.fail;
		Msg						("%s selftest state tick=%u FAIL at tick %u field %s", c_log_prefix, st.start, m_cursor, field);
		FlushLog				();
		m_compare				= false;
		m_target				= u32(-1);
		m_state					= eStateEdit;
		m_playhead				= m_cursor;
		Changed					();
		return;
	}
	st.compared					= true;
	std::map<u32, SStateBlob>::iterator it = st.captures.find(st.end);
	if (it == st.captures.end())
	{
		++st.pass;
		Msg						("%s selftest state tick=%u PASS (samples to tick %u; no capture there)", c_log_prefix, st.start, st.end);
		FlushLog				();
		return;
	}
	SStateBlob					now;
	StateCapture				(now, false);
	string128					field;
	if (StateEqual(it->second, now, field))
	{
		++st.pass;
		Msg						("%s selftest state tick=%u PASS", c_log_prefix, st.start);
	}
	else
	{
		++st.fail;
		Msg						("%s selftest state tick=%u FAIL at tick %u field %s", c_log_prefix, st.start, st.end, field);
	}
	FlushLog					();
}

// PushSample: a sample of a segment differs from the recorded one. The segment ends there; the
// recorded path is kept.
bool CSession::SelftestSampleDiffers(LPCSTR field)
{
	if (!m_selftest || m_selftest->phase != SStateSelftest::eSegments || !m_selftest->running)
		return false;
	SStateSelftest& st			= *m_selftest;
	st.failed					= true;
	++st.fail;
	Msg							("%s selftest state tick=%u FAIL at tick %u field sample.%s", c_log_prefix, st.start, m_cursor, field);
	FlushLog					();
	m_compare					= false;
	m_target					= u32(-1);
	m_state						= eStateEdit;
	m_playhead					= m_cursor;
	Changed						();
	return true;
}

}
