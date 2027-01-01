#include "stdafx.h"
#include "../ai_space.h"
#include "../alife_simulator.h"
#include "../saved_game_wrapper.h"
#include "../../TASReplayer.h"
#include "../../TASLockstep.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdSession.h"
#include "TasEdSavestate.h"
#include "TasEdSessionModel.h"
#include "core/TasEdNodeView.h"
#include "core/TasEdElements.h"
#include "TasTestDriver.h"
#include "TasEdInput.h"
#include "TasEdProjects.h"
#include "TasEdJobs.h"
#include "TasEdBrowser.h"
#include "TasEdPhysics.h"
#include "../../xr_ioconsole.h"
#include "../../xr_ioc_cmd.h"

// The editor's console commands (spec 16). Each prints lines starting with "[tas_editor]" and flushes
// the log, because tests read them. Commands that change the session post requests (spec F5).

int g_tas_editor_stall_seconds = 20;     // tas_editor_stall_seconds: a preference, saved in the configuration
// Verify within blast spread (design 2026-12-08-tas-grenade-prediction, N18; TasEdSessionTime.cpp CompareLive): from the first
// predicted sample with a blast hit on the actor (kNoticeBlastHit) on, a live sample agrees when a predicted sample within
// tas_editor_verify_blast_ticks samples lies within these limits of its position and velocity. Preferences, saved in the
// configuration. Rule of the defaults (N18): 2 x the largest live-against-live deviation T5 measured (real pace, every pair of
// live runs of one blast script, the hit's sample to 300 ticks after it, the best of B's samples i-1, i, i+1 by velocity),
// rounded up to 0.05 m and 0.1 m/s; tick slack 1. Measured (T5 retest round 3, 2026-12-09; G5 c1b, G6 c9 and f1j, G13 n9):
// "spread max pos_slack1=0.1370 vel_slack1=3.7313" (c1b's velocity is its landing one tick or more apart). So the position
// limit is 2 x 0.1370 = 0.274 -> 0.30 m and the velocity limit 2 x 3.7313 = 7.4626 -> 7.5 m/s.
float g_tas_editor_verify_blast_pos = 0.30f;    // tas_editor_verify_blast_pos: metres, 0 to 10; 0 turns the tolerance off (the exact compare)
float g_tas_editor_verify_blast_vel = 7.5f;     // tas_editor_verify_blast_vel: m/s, 0 to 50 (the difference vector's length)
int g_tas_editor_verify_blast_ticks = 1;        // tas_editor_verify_blast_ticks: 0 to 5, how many samples earlier or later the matching predicted sample may lie
extern float g_tas_editor_ui_scale;      // tas_editor_ui_scale (TasEdAtlasTexture.cpp)
extern int g_tas_editor_checkpoint_ticks;    // tas_editor_checkpoint_ticks (TasEdCheckpoints.cpp)
extern int g_tas_editor_predict_loot;        // tas_editor_predict_loot (TasFrozenWindows.cpp)
extern int g_tas_editor_predict_drops;       // tas_editor_predict_drops (TasFrozenWindows.cpp)
extern int g_tas_editor_predict_reload;      // tas_editor_predict_reload (TasFrozenWindows.cpp)
extern int g_tas_editor_predict_eat;         // tas_editor_predict_eat (TasFrozenWindows.cpp)
extern int g_tas_editor_predict_grenades;    // tas_editor_predict_grenades (TasFrozenWindows.cpp)
extern int g_tas_editor_predict_zones;       // tas_editor_predict_zones (TasEdWorld.cpp)
void TasEdSelftestE3Range(u32 from, u32 to);   // TasEdSelftest.cpp: "tas_editor_selftest quick|full <from> <to>"
// TasEdRender.h, declared here alone: its front-end headers define names TasEdSession.h defines too.
namespace tased {
bool DemoStart(const char* page, string256& out_error);
void DemoStop();
void RequestScreenshot(const char* name);
// TasEdFrame.cpp, the editor's frame.
void FrameConsolePanels(const char* value);
void FrameConsoleRect(const char* name, int how);     // 0 rect, 1 at, 2 click, 3 click_wait, 4 click_moved
void FrameConsoleCamera(const char* mode, const char* pose);   // the shell's camera mode, a pose for free
void FrameConsoleProject(const char* args);
void FrameDump();                                     // the dump's line of what the front end is shown
}

namespace
{
	using namespace tased;

	const char* const c_log_prefix = "[tas_editor]";
	// tas_editor_verify_pace: the pace of a verification (TasEdSessionModel.cpp, StartVerification).
	xr_token c_verify_pace_tokens[] = { { "real", 0 }, { "fast", 1 }, { 0, 0 } };

	const char* state_name(ESessionState state)
	{
		switch (state)
		{
		case eStateIdle:		return "idle";
		case eStateBooting:		return "booting";
		case eStateFirstRun:	return "firstrun";
		case eStateEdit:		return "edit";
		case eStateSimulating:	return "simulating";
		case eStatePlaying:		return "playing";
		case eStateLiveBoot:	return "liveboot";
		case eStateLive:		return "live";
		case eStateClosing:		return "closing";
		}
		return "?";
	}

	const char* status_name(EPathStatus status)
	{
		switch (status)
		{
		case eStatusNone:			return "NONE";
		case eStatusSimulating:		return "SIMULATING";
		case eStatusPredicted:		return "PREDICTED";
		case eStatusPredictedTo:	return "PREDICTED_TO";
		case eStatusStale:			return "STALE";
		}
		return "?";
	}

	const char* horizon_name(EHorizon horizon)
	{
		switch (horizon)
		{
		case eHorizonNone:	return "none";
		case eHorizonEnd:	return "end";
		case eHorizonStall:	return "stall";
		case eHorizonItem:	return "item";
		case eHorizonDeath:	return "death";
		case eHorizonLimit:	return "limit";
		}
		return "?";
	}

	const char* verify_name(EVerifyStatus verify)
	{
		switch (verify)
		{
		case eVerifyNever:			return "NEVER";
		case eVerifyVerified:		return "VERIFIED";
		case eVerifyVerifiedAlone:	return "VERIFIED_ALONE";
		case eVerifyVerifiedStored:	return "VERIFIED_STORED";
		case eVerifyDiffers:		return "DIFFERS";
		case eVerifyVerifiedLockstepOnly:	return "VERIFIED_LOCKSTEP_ONLY";
		case eVerifyVerifiedStoredLockstepOnly:	return "VERIFIED_STORED_LOCKSTEP_ONLY";
		}
		return "?";
	}

	u32 float_bits(float f)
	{
		u32 bits;
		CopyMemory(&bits, &f, sizeof(bits));
		return bits;
	}

	LPCSTR text_or_dash(LPCSTR text)
	{
		return (text && text[0]) ? text : "-";
	}

	// While a live run is under way a typed transport request (a seek, a step, play, a live run, a
	// verification, a reset) is dropped, as the front end's are (IEditorModel::LiveRunning): the session
	// would keep it and carry it out after the run. Pause ends the run.
	bool live_drops(LPCSTR command)
	{
		if (!SessionActive() || !SessionModel().LiveRunning())
			return false;
		Msg					("%s %s dropped: a live run is under way", c_log_prefix, command);
		return true;
	}

	void dump()
	{
		const CSession& s	= Session();
		const SOpenInfo& i	= s.Info();
		SStatus				st;
		s.GetStatus			(st);
		Msg("%s state=%s script=%s save=%s level=%s early=%d lockstep=%d read_only=%d dirty=%d", c_log_prefix, state_name(s.State()),
			text_or_dash(i.script_key), text_or_dash(i.save_name), text_or_dash(i.level_name), i.early_start ? 1 : 0, i.lockstep,
			SessionModel().Document().read_only ? 1 : 0, SessionModel().Dirty() ? 1 : 0);
		Msg("%s path ticks=%u hash=%08X status=%s horizon=%s horizon_tick=%u reason=%s unvouched_from=%d", c_log_prefix,
			(u32)s.Path().Size(), s.Path().Hash(), status_name(st.status), horizon_name(st.horizon), st.tick, text_or_dash(st.reason),
			st.unvouched_from == u32(-1) ? -1 : int(st.unvouched_from));
		Msg("%s verify=%s verify_tick=%d verify_reason=%s", c_log_prefix, verify_name(st.verify),
			st.verify_tick == u32(-1) ? -1 : int(st.verify_tick), text_or_dash(st.verify_reason));
		Msg("%s verify_pace=%s", c_log_prefix, st.verify == eVerifyNever ? "-" : (st.verify_fast ? "fast" : "real"));
		// N18: whether the verdict held only within blast spread, the largest accepted differences and the limits the
		// verdict was judged with.
		{
			const bool blast	= st.verify != eVerifyNever && st.verify_blast;
			Msg("%s verify_blast=%d pos=%.4f vel=%.4f tick=%d limits=%.2f/%.1f/%d", c_log_prefix, blast ? 1 : 0, blast ? st.verify_blast_pos : 0.f,
				blast ? st.verify_blast_vel : 0.f, blast ? st.verify_blast_tick : -1, st.verify_blast_lim_pos, st.verify_blast_lim_vel,
				st.verify_blast_lim_ticks);
		}
		if (!s.AlsoAutostarts().empty())
			Msg("%s also autostarts: %s", c_log_prefix, s.AlsoAutostarts().c_str());
		{
			SInfoView		info;
			SessionModel().Info(info);
			for (size_t w = 0; w < info.warnings.size(); ++w)
				Msg("%s warning: %s", c_log_prefix, info.warnings[w].c_str());
			for (int k = 0, count = SessionModel().SettingCount(); k < count; ++k)
			{
				SSettingView	setting;
				SessionModel().SettingGet(k, setting);
				const bool ok	= setting.current >= 0 && setting.current < (int)setting.choices.size();
				Msg("%s setting %s=%s", c_log_prefix, setting.id.c_str(), ok ? setting.choices[setting.current].c_str() : "-");
			}
		}
		Msg("%s playhead=%u simulated_to=%u notices=%x first_notice_tick=%d rerun_differs=%d", c_log_prefix, s.Playhead(), s.SimulatedTo(),
			s.NoticesAll(), s.FirstNoticeTick(), s.RerunDiffers() == u32(-1) ? -1 : int(s.RerunDiffers()));
		Msg("%s actor_at_playhead=%d", c_log_prefix, s.ActorAtPlayhead() ? 1 : 0);
		Msg("%s finish_tick=%d", c_log_prefix, s.FinishTick());
		Msg("%s world epoch=%u", c_log_prefix, s.WorldEpochTick());
		Msg("%s prediction=%s", c_log_prefix, s.LivePrediction() ? "live" : "frozen");
		{
			// The provenance bits of the samples (plan 3 Task 9): kSampleFlagLive (bit 1) and kSampleFlagFromRestore
			// (bit 2), each with its count and its first and last tick (-1: none).
			u32 live = 0, restored = 0;
			int live_first = -1, live_last = -1, restored_first = -1, restored_last = -1;
			for (u32 k = 0; k < (u32)s.Path().Size(); ++k)
			{
				const unsigned flags	= s.Path().At(k).flags;
				if (flags & kSampleFlagLive)		{ ++live; if (live_first < 0) live_first = (int)k; live_last = (int)k; }
				if (flags & kSampleFlagFromRestore)	{ ++restored; if (restored_first < 0) restored_first = (int)k; restored_last = (int)k; }
			}
			Msg("%s sample_flags live=%u live_first=%d live_last=%d from_restore=%u from_restore_first=%d from_restore_last=%d", c_log_prefix,
				live, live_first, live_last, restored, restored_first, restored_last);
		}
		Msg("%s progress=%u", c_log_prefix, st.simulated_percent);
		s.LogCheckpoints();
		int mouse_x, mouse_y;
		InputMouse(mouse_x, mouse_y);
		Msg("%s input mouse=%d,%d keys_taken=%d last_action=%s cursor=%d text=%s", c_log_prefix, mouse_x, mouse_y, InputKeysTaken() ? 1 : 0, InputLastAction(),
			InputCursorVisible() ? 1 : 0, InputTypedText());     // empty: "text=" (a typed "-" stays "-")
		FrameDump();
		Msg("%s node 0 token=-1 tick=0 text=start", c_log_prefix);
		for (u32 n = 0; n < s.NodeCount(); ++n)
			Msg("%s node %u token=%d tick=%d text=%s", c_log_prefix, n + 1, s.NodeToken(n), s.TokenTick(s.NodeToken(n)), s.NodeText(n).c_str());
		{
			// The outline's rows as the editor shows them (core/TasEdNodeView.h).
			std::vector<tased::SNodeView>	rows;
			tased::BuildNodeViews	(SessionModel(), rows);
			for (u32 r = 0; r < rows.size(); ++r)
				Msg("%s row %d jump=%d strafed=%d side=%d ambient=%d tick=%d title=%s detail=%s", c_log_prefix, rows[r].node, rows[r].is_jump ? 1 : 0, rows[r].strafed ? 1 : 0,
					rows[r].jump_side, rows[r].strafe_ambient ? 1 : 0, rows[r].tick, rows[r].title.c_str(), rows[r].detail.c_str());
		}
		Msg("%s dump end", c_log_prefix);
		FlushLog();
	}

	class CCC_TasEdOpen : public IConsole_Command
	{
	public:
		CCC_TasEdOpen(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			string256	key, error;
			key[0]		= 0;
			if (args)	sscanf(args, "%255s", key);
			if (!Session().RequestOpen(key, error))
				Msg		("%s error: %s", c_log_prefix, error);
			else
				BrowserLeaveForSession();	// as the browser's own Open: a shown browser and the main menu go first
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<script key>"); }
	};

	// "tas_editor_close [save|discard|stay]" (spec 16): no word closes where the session came from (unsaved
	// edits stay in the recovery copy); "save" saves first and keeps the session open with the error line
	// when the save fails; "discard" closes and removes the session's own recovery copy (never one found
	// at the open); "stay" ends the session in the level; any other word is refused with the usage line.
	class CCC_TasEdClose : public IConsole_Command
	{
	public:
		CCC_TasEdClose(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			string64	word;
			word[0]		= 0;
			if (args)	sscanf(args, "%63s", word);
			const bool stay	= !xr_strcmp(word, "stay"), save = !xr_strcmp(word, "save"), discard = !xr_strcmp(word, "discard");
			if (word[0] && !stay && !save && !discard)
			{
				Msg			("%s error: usage tas_editor_close [save|discard|stay]", c_log_prefix);
				FlushLog	();
				return;
			}
			if (!SessionActive())
				Msg			("%s close: no session", c_log_prefix);
			else
			{
				if (save)
				{
					string256	error;
					error[0]	= 0;
					if (!Session().SaveDocument(error))
					{
						Msg		("%s error: close save: %s; the session stays open", c_log_prefix, error);
						FlushLog();
						return;
					}
				}
				if (discard)
					SessionModelImpl().DiscardOnClose();
				Msg			("%s close%s%s", c_log_prefix, word[0] ? " " : "", word);
			}
			Session().RequestClose(stay);
			FlushLog		();
		}
		virtual void Info(TInfo& I) { strcpy(I, "[save|discard|stay]"); }
	};

	class CCC_TasEdDump : public IConsole_Command
	{
	public:
		CCC_TasEdDump(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR) { dump(); }
	};

	class CCC_TasEdSample : public IConsole_Command
	{
	public:
		CCC_TasEdSample(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			const CPath& path	= Session().Path();
			u32 tick			= 0;
			if (!args || 1 != sscanf(args, "%u", &tick) || tick >= path.Size())
			{
				Msg				("%s error: no sample %s (the path has %u)", c_log_prefix, args ? args : "", (u32)path.Size());
				FlushLog		();
				return;
			}
			const SSample& s	= path.At(tick);
			// The movement states sit between power and contact (design 2026-11-27-tas-fire-zoom-prediction, 5.5), so that
			// the scenarios' patterns of pitch to power and of contact, item and notices keep matching.
			Msg("%s sample %u pos=%08X %08X %08X vel=%08X %08X %08X yaw=%08X pitch=%08X health=%08X power=%08X mstate=%x wishful=%x contact=%x item=%s notices=%x",
				c_log_prefix, tick, float_bits(s.pos[0]), float_bits(s.pos[1]), float_bits(s.pos[2]),
				float_bits(s.vel[0]), float_bits(s.vel[1]), float_bits(s.vel[2]), float_bits(s.yaw), float_bits(s.pitch),
				float_bits(s.health), float_bits(s.power), (u32)s.mstate, (u32)s.mstate_wishful, s.contact, s.item ? PulseKeyword(s.item) : "-", s.notices);
			FlushLog			();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<tick>"); }
	};

	// One throw and its flight as tas_editor_projectiles prints it (design 2026-11-27-tas-fire-zoom-prediction, 5.5;
	// cut= before rest=, design 2026-11-27-tas-physics-prediction, 6.4).
	void log_projectile(u32 i, const SThrow& t, const SFlight& f)
	{
		Msg("%s projectile %u kind=%s section=%s index=%u pos=%08X %08X %08X vel=%08X %08X %08X force=%08X fuse_ms=%u live=%u impact=%d end_index=%u end=%08X %08X %08X cut=%d rest=%d",
			c_log_prefix, i, t.kind == kThrowGrenade ? "grenade" : "bolt", t.section[0] ? t.section : "-", t.index,
			float_bits(t.pos[0]), float_bits(t.pos[1]), float_bits(t.pos[2]), float_bits(t.vel[0]), float_bits(t.vel[1]), float_bits(t.vel[2]),
			float_bits(t.force), t.fuse_ms, t.live ? 1u : 0u, f.first_impact, f.end_index,
			float_bits(f.end_pos.x), float_bits(f.end_pos.y), float_bits(f.end_pos.z), f.cut ? 1 : 0, f.rests ? 1 : 0);
	}

	// "tas_editor_projectiles [live]": the throws of the predicted path with the model's flights (from their simulated
	// tracks), or with "live" those of the last live run that was only compared (Verify), from their live flight tracks.
	class CCC_TasEdProjectiles : public IConsole_Command
	{
	public:
		CCC_TasEdProjectiles(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			const bool live		= args && 0 == strncmp(args, "live", 4);
			u32 count			= 0;
			if (live)
			{
				const std::vector<SLiveThrow>& throws	= Session().LiveThrows();
				for (u32 i = 0; i < (u32)throws.size(); ++i)
				{
					SFlight		f;
					LiveThrowFlight	(throws[i], f);
					log_projectile	(i, throws[i].t, f);
				}
				count			= (u32)throws.size();
			}
			else
			{
				const IEditorModel& model	= SessionModelImpl();
				count			= (u32)model.ThrowCount();
				for (u32 i = 0; i < count; ++i)
				{
					SThrowView	view;
					if (model.ThrowAt(i, view))
						log_projectile	(i, view.t, view.f);
				}
			}
			Msg					("%s projectiles count=%u", c_log_prefix, count);
			FlushLog			();
		}
		virtual void Info(TInfo& I) { strcpy(I, "[live]"); }
	};

	// "tas_editor_projectile_track <i>" (a test aid, design 5.6): the live flight track of throw i of the last live run,
	// one line per live sample from the throw's on, with the predicted point next to it: the flight point of the
	// predicted path's record of the same sample and kind, made from its simulated track (design
	// 2026-11-27-tas-physics-prediction, 6.4); "pred=-" where that flight has no point or there is no such record.
	class CCC_TasEdProjectileTrack : public IConsole_Command
	{
	public:
		CCC_TasEdProjectileTrack(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			const std::vector<SLiveThrow>& throws	= Session().LiveThrows();
			u32 i				= 0;
			if (!args || 1 != sscanf(args, "%u", &i) || i >= throws.size())
			{
				Msg				("%s error: no live throw %s (the last live run has %u)", c_log_prefix, args ? args : "", (u32)throws.size());
				FlushLog		();
				return;
			}
			const SLiveThrow& lt	= throws[i];
			SFlight				f;
			const IEditorModel& model	= SessionModelImpl();
			const size_t count	= model.ThrowCount();
			for (size_t r = 0; r < count; ++r)
			{
				SThrowView		view;
				if (model.ThrowAt(r, view) && view.t.index == lt.t.index && view.t.kind == lt.t.kind)
				{
					f			= view.f;
					break;
				}
			}
			for (u32 k = 0; k < (u32)lt.track.size(); ++k)
			{
				const SVec& p	= lt.track[k];
				if (k < f.points.size())
					Msg			("%s track %u %u pos=%08X %08X %08X pred=%08X %08X %08X", c_log_prefix, i, k, float_bits(p.x), float_bits(p.y), float_bits(p.z),
								 float_bits(f.points[k].x), float_bits(f.points[k].y), float_bits(f.points[k].z));
				else
					Msg			("%s track %u %u pos=%08X %08X %08X pred=-", c_log_prefix, i, k, float_bits(p.x), float_bits(p.y), float_bits(p.z));
			}
			Msg					("%s track end count=%u", c_log_prefix, (u32)lt.track.size());
			FlushLog			();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<i>"); }
	};

	// tas_editor_physics_dump [radius] (design 2026-11-27-tas-physics-prediction, 4.7): the physics objects within radius
	// (default 30 m) of the actor and every simulated one, their joints and the Lua door state. Needs no session.
	class CCC_TasEdPhysicsDump : public IConsole_Command
	{
	public:
		CCC_TasEdPhysicsDump(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			float radius		= 30.f;
			if (args && args[0] && (1 != sscanf(args, "%f", &radius) || !(radius > 0.f)))
			{
				Msg				("%s error: tas_editor_physics_dump takes a radius in metres, not %s", c_log_prefix, args);
				FlushLog		();
				return;
			}
			TasEdPhysDump		(radius);
		}
		virtual void Info(TInfo& I) { strcpy(I, "[radius]"); }
	};

	// The list of the path's notices (plan 3 Task 24): one line per notice mark (the tick where a notice
	// appears, the rule of NoticeMarksAdd that the timeline and the world draw), with its bits, whether it
	// ends the trust in the prediction and its reason in words; one line per warning of the model; then the
	// first unvouched tick and its reason.
	class CCC_TasEdNotices : public IConsole_Command
	{
	public:
		CCC_TasEdNotices(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR)
		{
			const CPath& path	= Session().Path();
			std::vector<SNoticeMark>	marks;
			SNoticeScan			scan;
			NoticeMarksBegin	(scan, marks);
			for (size_t i = 0; i < path.Size(); ++i)
				if (path.At(i).notices)
					NoticeMarksAdd	(scan, (unsigned)i, path.At(i).notices, marks, path.At(i).item,
									 (path.At(i).notices & (kNoticeNotPredicted | kNoticeZoneStrike | kNoticeBlast | kNoticeBlastHit)) ? Session().MovedObjectName((u32)i) : 0);
			for (size_t k = 0; k < marks.size(); ++k)
			{
				Msg				("%s notice tick=%u bits=%x unvouching=%d reason=%s", c_log_prefix, marks[k].tick, marks[k].bits, marks[k].unvouching ? 1 : 0,
								 NoticeReasonItem(marks[k].bits, marks[k].tick, 0, marks[k].item, Session().MovedObjectName(marks[k].tick)).c_str());
				// A change-level verdict also prints its own words (a rejected one says where the warp landed: the mark's own sample).
				const size_t at	= marks[k].tick;
				const std::string verdict = LevelChangeVerdictText(marks[k].bits, marks[k].tick, path.At(at).pos);
				if (!verdict.empty())
					Msg			("%s notice verdict tick=%u %s", c_log_prefix, marks[k].tick, verdict.c_str());
			}
			SStatus				st;
			Session().GetStatus	(st);
			const bool unvouched	= st.unvouched_from != u32(-1) && st.unvouched_from < path.Size();
			// The model's warnings as the top bar shows them (spec R9, R10, R13) and whether the verification covers
			// the tail after the script's end (review B-18).
			SInfoView			info;
			SessionModelImpl().Info	(info);
			for (size_t i = 0; i < info.warnings.size(); ++i)
				Msg				("%s notices warning %s", c_log_prefix, info.warnings[i].c_str());
			Msg					("%s notices marks=%u unvouched_from=%d tail_covered=%d reason=%s", c_log_prefix, (u32)marks.size(), unvouched ? (int)st.unvouched_from : -1,
								 info.tail_covered ? 1 : 0, unvouched ? NoticeReasonItem(path.At(st.unvouched_from).notices, st.unvouched_from, 0, path.At(st.unvouched_from).item,
								 Session().MovedObjectName(st.unvouched_from)).c_str() : "-");
			FlushLog			();
		}
	};

	// "tas_editor_import_markers" (plan 3 Task 24, spec 12): the older replayer's marker zones of the level
	// ($app_data_root$\tas_markers\<level key>.zones.txt, only read) as gates of the script, one undo step
	// (ImportMarkerZones, as the menu's "Import marker zones as gates").
	class CCC_TasEdImportMarkers : public IConsole_Command
	{
	public:
		CCC_TasEdImportMarkers(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR)
		{
			if (!SessionActive())
			{
				Msg				("%s error: no session", c_log_prefix);
				FlushLog		();
				return;
			}
			SMarkerImport		import;
			std::string			summary;
			const bool any		= ImportMarkerZones(SessionModel(), import, summary);
			for (size_t i = 0; i < import.skipped.size(); ++i)
				Msg				("%s import skipped %s", c_log_prefix, import.skipped[i].c_str());
			Msg					("%s import markers zones=%d imported=%d skipped=%u: %s", c_log_prefix, import.zones, any ? import.imported : 0,
								 (u32)import.skipped.size(), summary.c_str());
			FlushLog			();
		}
	};

	class CCC_TasEdHash : public IConsole_Command
	{
	public:
		CCC_TasEdHash(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR)
		{
			Msg			("%s hash ticks=%u hash=%08X", c_log_prefix, (u32)Session().Path().Size(), Session().Path().Hash());
			FlushLog	();
		}
	};

	class CCC_TasEdExportTrace : public IConsole_Command
	{
	public:
		CCC_TasEdExportTrace(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			string256	name, mode, error;
			name[0]		= mode[0] = 0;
			const int read	= args ? sscanf(args, "%255s %255s", name, mode) : 0;
			if (read < 1)
				Msg		("%s error: usage tas_editor_export_trace <name> [live]", c_log_prefix);
			else if (!Session().ExportTrace(name, read == 2 && !xr_strcmp(mode, "live"), error))
				Msg		("%s error: %s", c_log_prefix, error);
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<name> [live]"); }
	};

	class CCC_TasEdReset : public IConsole_Command
	{
	public:
		CCC_TasEdReset(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR)
		{
			if (!SessionActive())	Msg("%s error: no session", c_log_prefix);
			else if (!live_drops("reset"))	{ Msg("%s reset", c_log_prefix); Session().RequestReset(); }
			FlushLog	();
		}
	};

	class CCC_TasEdSeek : public IConsole_Command
	{
	public:
		CCC_TasEdSeek(LPCSTR name, bool step) : IConsole_Command(name), m_step(step) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			int value	= 0;
			if (!SessionActive())
				Msg		("%s error: no session", c_log_prefix);
			else if (!args || 1 != sscanf(args, "%d", &value) || (!m_step && value < 0))
				Msg		("%s error: usage %s", c_log_prefix, m_step ? "tas_editor_step <n>" : "tas_editor_seek <tick>");
			else if (live_drops(m_step ? "step" : "seek"))
				;
			else if (m_step)
			{
				Msg		("%s step %d", c_log_prefix, value);
				Session().RequestStep(value);
			}
			else
			{
				Msg		("%s seek %d", c_log_prefix, value);
				Session().RequestSeek((u32)value);
			}
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, m_step ? "<n>" : "<tick>"); }
	private:
		bool m_step;
	};

	class CCC_TasEdPlay : public IConsole_Command
	{
	public:
		CCC_TasEdPlay(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			float speed	= 1.f;
			if (args && args[0])
				sscanf	(args, "%f", &speed);
			if (!SessionActive())	Msg("%s error: no session", c_log_prefix);
			else if (!live_drops("play"))	{ Msg("%s play %.3f", c_log_prefix, speed); Session().RequestPlay(speed); }
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, "[speed], 0 as fast as possible"); }
	};

	class CCC_TasEdPause : public IConsole_Command
	{
	public:
		CCC_TasEdPause(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR)
		{
			if (!SessionActive())	Msg("%s error: no session", c_log_prefix);
			else					{ Msg("%s pause", c_log_prefix); Session().RequestPause(); }
			FlushLog	();
		}
	};

	class CCC_TasEdSim : public IConsole_Command
	{
	public:
		CCC_TasEdSim(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			if (args && !xr_strcmp(args, "render"))		{ Session().SetSimRender(true); Msg("%s sim render", c_log_prefix); }
			else if (args && !xr_strcmp(args, "fast"))	{ Session().SetSimRender(false); Msg("%s sim fast", c_log_prefix); }
			else										Msg("%s error: usage tas_editor_sim <fast|render>", c_log_prefix);
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<fast|render>"); }
	};

	// "tas_editor_checkpoints <0|1>" (a switch of the tests): checkpoints off for the open session (every
	// seek and every re-simulation then reloads, as after the second checkpoint mismatch) or on again.
	class CCC_TasEdCheckpoints : public IConsole_Command
	{
	public:
		CCC_TasEdCheckpoints(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			if (!SessionActive())
				Msg		("%s error: no session", c_log_prefix);
			else if (!args || (xr_strcmp(args, "0") && xr_strcmp(args, "1")))
				Msg		("%s error: usage tas_editor_checkpoints <0|1>", c_log_prefix);
			else
			{
				Session().SetCheckpointsEnabled(!xr_strcmp(args, "1"));
				Msg		("%s checkpoints %s", c_log_prefix, Session().CheckpointsEnabled() ? "on" : "off");
			}
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<0|1>"); }
	};

	class CCC_TasEdLimit : public IConsole_Command
	{
	public:
		CCC_TasEdLimit(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			u32 tick	= 0;
			if (!SessionActive())
				Msg		("%s error: no session", c_log_prefix);
			else if (args && !xr_strcmp(args, "off"))
				Session().RequestSetLimit(u32(-1));
			else if (args && 1 == sscanf(args, "%u", &tick))
				Session().RequestSetLimit(tick);
			else
				Msg		("%s error: usage tas_editor_limit <tick|off>", c_log_prefix);
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<tick|off>"); }
	};

	// "tas_editor_live [realtime|pass|fast]" and "tas_editor_verify", the live run that verifies, at the
	// pace tas_editor_verify_pace names: real time by default (spec 7.7, F4; fix round 3 of Task 12, P2).
	class CCC_TasEdLive : public IConsole_Command
	{
	public:
		CCC_TasEdLive(LPCSTR name, bool verify) : IConsole_Command(name), m_verify(verify) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			int pace	= 0;
			if (!m_verify && args && args[0])
			{
				if (!xr_strcmp(args, "realtime"))	pace = 0;
				else if (!xr_strcmp(args, "pass"))	pace = 1;
				else if (!xr_strcmp(args, "fast"))	pace = 2;
				else								pace = -1;
			}
			if (!SessionActive())
				Msg		("%s error: no session", c_log_prefix);
			else if (pace < 0)
				Msg		("%s error: usage tas_editor_live [realtime|pass|fast]", c_log_prefix);
			else if (live_drops(m_verify ? "verify" : "live"))
				;
			else if (m_verify)
				SessionModelImpl().StartVerification();     // at the pace tas_editor_verify_pace names
			else
				Session().RequestLive(pace);
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, m_verify ? "the live run that verifies, at the pace tas_editor_verify_pace names" : "[realtime|pass|fast]"); }
	private:
		bool m_verify;
	};

	// "tas_editor_advance <node index|tick <n>>" (plan 3 Task 9, TasEdAdvance.cpp): the world runs live
	// from a reload until the wait of that node (numbered as in the dump) resolves, or until it stands at
	// tick n, is frozen there and the prediction goes on from that epoch. Dropped during a live run.
	class CCC_TasEdAdvance : public IConsole_Command
	{
	public:
		CCC_TasEdAdvance(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			int node	= -1;
			u32 tick	= 0;
			string64	word;
			word[0]		= 0;
			// The whole argument is read: "2abc" or "tick 5x" is no node and no tick.
			int used	= -1;
			const bool by_tick	= args && 2 == sscanf(args, "%63s %u %n", word, &tick, &used) && used >= 0 && !args[used] && !xr_strcmp(word, "tick") && tick > 0;
			used		= -1;
			const bool by_node	= !by_tick && args && 1 == sscanf(args, "%d %n", &node, &used) && used >= 0 && !args[used] && node > 0;
			if (!SessionActive())
				Msg		("%s error: no session", c_log_prefix);
			else if (!by_tick && !by_node)
				Msg		("%s error: usage tas_editor_advance <node index|tick <n>>", c_log_prefix);
			else if (!live_drops("advance"))
				SessionModel().Advance(by_node ? node : -1, by_node ? UINT_MAX : tick);
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<node index|tick <n>>"); }
	};

	// "tas_editor_prediction <frozen|live>" (plan 3 Task 9): the live prediction makes every
	// re-simulation a live run at the fast pace from a reload, without checkpoints.
	class CCC_TasEdPrediction : public IConsole_Command
	{
	public:
		CCC_TasEdPrediction(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			if (!SessionActive())
				Msg		("%s error: no session", c_log_prefix);
			else if (!args || (xr_strcmp(args, "frozen") && xr_strcmp(args, "live")))
				Msg		("%s error: usage tas_editor_prediction <frozen|live>", c_log_prefix);
			else
				SessionModel().SetLivePrediction(!xr_strcmp(args, "live"));
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<frozen|live>"); }
	};

	// "tas_editor_selftest state": the round trip of the actor savestate (TasEdSessionState.cpp).
	// "tas_editor_selftest state_corrupt": restores of damaged copies of a capture, each refused.
	// "tas_editor_selftest lift <tick> <metres>": a test aid, every run moves the actor up after the
	// sample of that tick (0 metres removes it). "tas_editor_selftest zoom <from> <to>": a test aid, every
	// run zooms the active weapon in after the sample of tick from and out after that of tick to (from
	// equal to to removes it). "tas_editor_selftest fault <chunk.field> [delay]": the
	// next restore flips the lowest bit of that field ("-" clears), with a delay that many frozen ticks after it;
	// "<chunk.field>+=<amount>" adds the amount instead (TasEdStateIO.h). "tas_editor_selftest wounds": logs the
	// actor's wounds, bone and size (scenario contact_bone). "tas_editor_selftest [quick|full]": the
	// editor's self-test (TasEdSelftest.cpp); "tas_editor_selftest interactive <file>": interactive edits
	// of the text in $app_data_root$\tas_tests\<file> with @YAW@ replaced (scenario checkpoints).
	class CCC_TasEdSelftest : public IConsole_Command
	{
	public:
		CCC_TasEdSelftest(LPCSTR name) : IConsole_Command(name) { bLowerCaseArgs = FALSE; bEmptyArgsHandled = TRUE; }	// field names are mixed case
		virtual void Execute(LPCSTR args)
		{
			string64	word;
			string128	text;
			u32			tick	= 0;
			u32			to		= 0;
			float		metres	= 0.f;
			word[0]		= 0;
			text[0]		= 0;
			const int read	= args ? sscanf(args, "%63s %127s", word, text) : 0;
			if (!SessionActive())
				Msg		("%s error: no session", c_log_prefix);
			else if (read == 1 && !xr_strcmp(word, "state"))
			{
				Msg		("%s selftest state requested", c_log_prefix);
				Session().RequestStateSelftest();
			}
			else if (read == 2 && !xr_strcmp(word, "lift") && 3 == sscanf(args, "%63s %u %f", word, &tick, &metres))
			{
				Session().SetLift(tick, metres);
				Msg		("%s selftest lift tick=%u metres=%.1f", c_log_prefix, tick, metres);
			}
			else if (read == 2 && !xr_strcmp(word, "zoom") && 3 == sscanf(args, "%63s %u %u", word, &tick, &to))
			{
				Session().SetZoomAid(tick, to);
				Msg		("%s selftest zoom from=%u to=%u", c_log_prefix, tick, to);
			}
			else if (read >= 1 && !xr_strcmp(word, "model"))
			{
				// The checkpoint answers as the front end gets them, through the model: "model on|off"
				// switches interactive mode, then the toasts raised since the last look are logged and
				// ActorAtPlayhead. The toasts are looked at, not taken: the shell takes them every frame,
				// for the user (fix round 4 of Task 12, point 7).
				IEditorModel& model	= SessionModel();
				if (read == 2)
					model.SetInteractive(!xr_strcmp(text, "on"));
				std::string	toast;
				int			kind	= 0;
				while (Session().LookToast(toast, kind))
					Msg		("%s toast raised kind=%d %s", c_log_prefix, kind, toast.c_str());
				Msg			("%s model actor_at_playhead=%d", c_log_prefix, model.ActorAtPlayhead() ? 1 : 0);
			}
			else if (read == 1 && !xr_strcmp(word, "state_corrupt"))
			{
				Msg		("%s selftest state_corrupt requested", c_log_prefix);
				Session().RequestStateSelftest(true);
			}
			else if (read == 2 && (!xr_strcmp(word, "quick") || !xr_strcmp(word, "full")) && 3 == sscanf(args, "%63s %u %u", word, &tick, &to) && tick <= to)
			{
				// E3 only on the checkpoints with ticks in [from, to] (plan 2026-12-03-tas-loot-live-vs-true T6: "E3 range").
				Msg		("%s selftest %s requested e3_range=%u..%u", c_log_prefix, word, tick, to);
				TasEdSelftestE3Range	(tick, to);
				Session().RequestEditorSelftest(!xr_strcmp(word, "full") ? 1 : 0, "");
			}
			else if (read <= 0 || (read == 1 && (!xr_strcmp(word, "quick") || !xr_strcmp(word, "full"))))
			{
				Msg		("%s selftest %s requested", c_log_prefix, read == 1 ? word : "quick");
				Session().RequestEditorSelftest(read == 1 && !xr_strcmp(word, "full") ? 1 : 0, "");
			}
			else if (read == 2 && !xr_strcmp(word, "interactive"))
			{
				Msg		("%s selftest interactive %s requested", c_log_prefix, text);
				Session().RequestEditorSelftest(2, text);
			}
			else if (read == 1 && !xr_strcmp(word, "wounds"))
				StateLogWounds	();
			else if (read == 2 && !xr_strcmp(word, "fault"))
			{
				// An optional delay in frozen ticks after the next restore (a fault that shows late).
				if (3 != sscanf(args, "%63s %127s %u", word, text, &tick))
					tick	= 0;
				StateFaultInject	(xr_strcmp(text, "-") ? text : "", tick);
				Msg		("%s selftest fault %s delay=%u", c_log_prefix, text, tick);
			}
			else
				Msg		("%s error: usage tas_editor_selftest [quick | full] [<e3 from> <e3 to>] | interactive <file> | state | state_corrupt | lift <tick> <metres> | zoom <from> <to> | fault <chunk.field|-> [delay] | wounds | model [on|off]", c_log_prefix);
			FlushLog	();
		}
	};

	// For tests until the document model exists: the bytes of $app_data_root$\tas_tests\<file> become the text.
	class CCC_TasEdLoadText : public IConsole_Command
	{
	public:
		CCC_TasEdLoadText(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; bLowerCaseArgs = FALSE; }
		virtual void Execute(LPCSTR args)
		{
			string256		name;
			name[0]			= 0;
			if (args)		sscanf(args, "%255s", name);
			string_path		relative, path;
			sprintf_s		(relative, sizeof(relative), "tas_tests\\%s", name);
			FS.update_path	(path, "$app_data_root$", relative);
			std::string		bytes;
			FILE* f			= name[0] ? fopen(path, "rb") : 0;
			if (!SessionActive())
				Msg			("%s error: no session", c_log_prefix);
			else if (!f)
				Msg			("%s error: cannot read %s", c_log_prefix, path);
			else
			{
				char		buffer[4096];
				size_t		got;
				while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0)
					bytes.append(buffer, got);
				// The text goes through the document (TasEdSessionModel.cpp, LoadText).
				std::string	error;
				if (SessionModelImpl().LoadText(bytes, error))
					Msg		("%s load_text %s", c_log_prefix, name);
				else
					Msg		("%s error: load_text %s: %s", c_log_prefix, name, error.c_str());
			}
			if (f)			fclose(f);
			FlushLog		();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<file in $app_data_root$\\tas_tests>"); }
	};

	// The editing commands (spec 16): each builds the SEdit a panel would build and applies it through
	// the session's model, with the strafebot state the game has outside the script (SEdit::d). Nodes
	// are numbered as in the dump (node 0 is the start); an item index counts the items of its node that
	// run when the node's wait resolves. Tokens keep their case.
	enum EEditCommand { eCmdNodeAdd = 0, eCmdNodeDel, eCmdItemAdd, eCmdItemSet, eCmdItemDel, eCmdJumpAdd, eCmdLabel, eCmdConvert };
	class CCC_TasEdEdit : public IConsole_Command
	{
	public:
		CCC_TasEdEdit(LPCSTR name, EEditCommand kind) : IConsole_Command(name), m_kind(kind) { bEmptyArgsHandled = TRUE; bLowerCaseArgs = FALSE; }
		virtual void Execute(LPCSTR args)
		{
			// The model's document belongs to the open session only (without one it is the last session's).
			if (!SessionActive())
			{
				Msg				("%s error: no session", c_log_prefix);
				FlushLog		();
				return;
			}
			IEditorModel& model	= SessionModel();
			const int ambient	= model.AmbientStrafebot();
			int node = -1, index = -1, consumed = 0;
			string256			word;
			word[0]				= 0;
			float				ticks = 0.f;
			bool				usage = false;
			SEdit				edit = MakeEdit(eEditAddItem);
			LPCSTR				rest = "";
			if (!args || sscanf(args, "%d%n", &node, &consumed) < 1)
				usage			= true;
			else
				rest			= skip_blanks(args + consumed);
			if (!usage) switch (m_kind)
			{
			case eCmdNodeAdd:	usage = !rest[0]; edit = MakeEdit(eEditInsertNode, node, 0, 0, 0.f, rest, ambient); break;
			case eCmdNodeDel:	edit = MakeEdit(eEditDeleteNode, node, 0, 0, 0.f, std::string(), ambient); break;
			case eCmdItemAdd:	usage = !rest[0]; edit = MakeEdit(eEditAddItem, node, -1, 0, 0.f, rest, ambient); break;
			case eCmdLabel:		edit = MakeEdit(eEditSetLabel, node, 0, 0, 0.f, rest); break;
			case eCmdConvert:
				{
					// Spec 11.4: a gate becomes a timer that resolves on its tick, a timer a gate where the actor is then.
					std::string	why;
					if (!ConvertWaitEdit(model, node, edit, why))
					{
						Msg		("%s error: node %d does not convert: %s (the outline numbers its rows and the dump numbers the nodes, and a jump's row stands for several nodes: tas_editor_dump gives a node's number)", c_log_prefix, node, why.c_str());
						FlushLog();
						return;
					}
					Msg			("%s convert node %d to %s", c_log_prefix, node, edit.text.c_str());
				}
				break;
			case eCmdItemSet:
			case eCmdItemDel:
				if (sscanf(rest, "%d%n", &index, &consumed) < 1)	{ usage = true; break; }
				rest			= skip_blanks(rest + consumed);
				if (m_kind == eCmdItemSet && !rest[0])			{ usage = true; break; }
				if (m_kind == eCmdItemDel && index < 0)			{ usage = true; break; }		// a node's wait goes with its node (tas_editor_node_del)
				if (m_kind == eCmdItemSet && index == -1 && tasg::Classify(rest).kind != tasg::eTokWait)
				{
					// A node keeps a wait: a token that is not a wait in its place would remove the node (RF-M5).
					Msg			("%s error: node %d keeps a wait: '%s' is not a wait (tas_editor_node_del removes a node)", c_log_prefix, node, rest);
					FlushLog	();
					return;
				}
				{
					const int item	= NodeItem(model.Document(), node, index);
					if (item < 0)
					{
						Msg		("%s error: node %d has no item %d", c_log_prefix, node, index);
						FlushLog();
						return;
					}
					edit		= m_kind == eCmdItemSet ? MakeEdit(eEditSetItem, item, 0, 0, 0.f, rest, ambient) : MakeEdit(eEditDeleteItem, item, 0, 0, 0.f, std::string(), ambient);
				}
				break;
			case eCmdJumpAdd:
				{
					if (sscanf(rest, "%255s %f", word, &ticks) < 2)	{ usage = true; break; }
					int strafed = 1, side = 0;
					if (!xr_strcmp(word, "plain"))		strafed = 0;
					else if (!xr_strcmp(word, "left"))	side = 1;
					else if (!xr_strcmp(word, "right"))	side = 2;
					else if (xr_strcmp(word, "auto"))	{ usage = true; break; }
					edit		= MakeEdit(eEditInsertJump, node, strafed, side, ticks, std::string(), ambient);
				}
				break;
			}
			if (usage)
			{
				Msg				("%s error: usage %s %s", c_log_prefix, Name(), usage_text());
				FlushLog		();
				return;
			}
			std::string			error;
			if (!model.Apply(edit, &error))
				Msg				("%s error: %s", c_log_prefix, error.c_str());
			else
				Msg				("%s edit %s %s", c_log_prefix, Name(), args);
			FlushLog			();
		}
		virtual void Info(TInfo& I) { strcpy(I, usage_text()); }
	private:
		static LPCSTR skip_blanks(LPCSTR text)
		{
			while (*text == ' ' || *text == '\t')
				++text;
			return text;
		}
		LPCSTR usage_text() const
		{
			switch (m_kind)
			{
			case eCmdNodeAdd:	return "<after node> <wait token>";
			case eCmdNodeDel:	return "<node>";
			case eCmdItemAdd:	return "<node> <token>";
			case eCmdItemSet:	return "<node> <item index in node, -1 for the node's wait> <token>";
			case eCmdItemDel:	return "<node> <item index in node>";
			case eCmdJumpAdd:	return "<after node> <plain|left|right|auto> <ticks after landing>";
			case eCmdLabel:		return "<node> [label]";
			case eCmdConvert:	return "<node>";
			}
			return "";
		}
		EEditCommand m_kind;
	};

	// "tas_editor_undo", "tas_editor_redo", "tas_editor_save [over]", "tas_editor_export <name> [over]" (the
	// document as it is now into the export folder, no save; the name keeps the case it is typed in),
	// "tas_editor_text" (one line per physical line of the document), "tas_editor_recover" (the recovery
	// copy found at the open, as an edit; "tas_editor_recover discard" removes it), "tas_editor_token_ticks"
	// (per node of the document: its wait item and that item's TokenTick through the front end's model, to
	// be read next to the node ticks of the dump).
	enum EDocumentCommand { eCmdUndo = 0, eCmdRedo, eCmdSave, eCmdText, eCmdRecover, eCmdTokenTicks, eCmdExport };
	class CCC_TasEdDocument : public IConsole_Command
	{
	public:
		CCC_TasEdDocument(LPCSTR name, EDocumentCommand kind) : IConsole_Command(name), m_kind(kind) { bEmptyArgsHandled = TRUE; if (kind == eCmdExport) bLowerCaseArgs = FALSE; }	// the export name keeps its case
		virtual void Execute(LPCSTR args)
		{
			if (!SessionActive())
			{
				Msg				("%s error: no session", c_log_prefix);
				FlushLog		();
				return;
			}
			IEditorModel& model	= SessionModel();
			string256			error;
			std::string			message;
			switch (m_kind)
			{
			case eCmdUndo:	Msg(model.Undo() ? "%s undo" : "%s nothing to undo", c_log_prefix); break;
			case eCmdRedo:	Msg(model.Redo() ? "%s redo" : "%s nothing to redo", c_log_prefix); break;
			case eCmdSave:
				// "tas_editor_save over": the save over a change of the file outside the editor, which keeps
				// the outside text as a found copy first (CSessionModel::SaveOver).
				// A refused save is also told on screen, with the toast the save key gives (the shell's
				// "Cannot save: ..."), so that a refusal names its way on to a user who looks at the editor.
				if (args && !xr_strcmp(args, "over"))
				{
					if (!SessionModelImpl().SaveOver(&message))
					{
						Msg		("%s error: %s", c_log_prefix, message.c_str());
						SessionModelImpl().PushToast("Cannot save: " + message, 3);
					}
				}
				else if (args && args[0])
					Msg			("%s error: usage tas_editor_save [over]", c_log_prefix);
				else if (!Session().SaveDocument(error))
				{
					Msg			("%s error: %s", c_log_prefix, error);
					SessionModelImpl().PushToast(std::string("Cannot save: ") + error, 3);
				}
				break;
			case eCmdExport:
				{
					// "tas_editor_export <name> [over]": the script as it is now into the export folder; "over"
					// allows writing over a file of that name. The model logs the export itself.
					string256	word, second, third;
					word[0]		= 0;
					second[0]	= 0;
					third[0]	= 0;
					const int	got	= args ? sscanf(args, "%255s %255s %255s", word, second, third) : 0;
					const bool	over	= got == 2 && !_stricmp(second, "over");
					if (got < 1 || (got == 2 && !over) || got > 2)
					{
						Msg		("%s error: usage tas_editor_export <name> [over]", c_log_prefix);
						break;
					}
					if (!model.Export(word, over, &message))
					{
						Msg		("%s error: %s", c_log_prefix, message.c_str());
						SessionModelImpl().PushToast("Cannot export: " + message, 3);
					}
					else
					{
						SExportView	view;
						model.ExportLookup(word, view);
						SessionModelImpl().PushToast("Exported to " + view.path, 1);
					}
				}
				break;
			case eCmdRecover:
				if (args && !xr_strcmp(args, "discard"))
				{
					if (SessionModelImpl().DiscardRecovery(message))	Msg("%s recovery copy discarded", c_log_prefix);
					else												Msg("%s error: %s", c_log_prefix, message.c_str());
				}
				else if (args && args[0])
					Msg			("%s error: usage tas_editor_recover [discard]", c_log_prefix);
				else if (SessionModelImpl().Recover(message))	Msg("%s recovered", c_log_prefix);
				else											Msg("%s error: %s", c_log_prefix, message.c_str());
				break;
			case eCmdText:
				{
					const SDocument& doc	= model.Document();
					for (size_t i = 0; i < doc.lines.size(); ++i)
						Msg		("%s text| %s", c_log_prefix, doc.lines[i].raw.c_str());
					Msg			("%s text end lines=%u", c_log_prefix, (u32)doc.lines.size());
				}
				break;
			case eCmdTokenTicks:
				{
					std::vector<SNode>	nodes;
					BuildNodes			(model.Document(), nodes);
					for (size_t n = 1; n < nodes.size(); ++n)
						Msg		("%s token_tick node %u item=%d tick=%d", c_log_prefix, (u32)n, nodes[n].wait_item,
							nodes[n].wait_item >= 0 ? model.TokenTick(nodes[n].wait_item) : -1);
					Msg			("%s token_tick end nodes=%u", c_log_prefix, (u32)nodes.size());
				}
				break;
			}
			FlushLog			();
		}
	private:
		EDocumentCommand m_kind;
	};

	// "tas_editor_group begin|end|cancel" (a test command): the edit group a drag of the front end opens,
	// ends or cancels, so that the game's history runs its groups.
	class CCC_TasEdGroup : public IConsole_Command
	{
	public:
		CCC_TasEdGroup(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			if (!SessionActive())
				Msg				("%s error: no session", c_log_prefix);
			else if (args && !xr_strcmp(args, "begin"))
			{
				SessionModel().BeginEditGroup();
				Msg				("%s group begin", c_log_prefix);
			}
			else if (args && !xr_strcmp(args, "end"))
			{
				SessionModel().EndEditGroup();
				Msg				("%s group end", c_log_prefix);
			}
			else if (args && !xr_strcmp(args, "cancel"))
			{
				SessionModel().CancelGroup();
				Msg				("%s group cancel", c_log_prefix);
			}
			else
				Msg				("%s error: usage tas_editor_group begin|end|cancel", c_log_prefix);
			FlushLog			();
		}
		virtual void Info(TInfo& I) { strcpy(I, "begin|end|cancel"); }
	};

	// "tas_editor_ui demo <page>|demo off|screenshot <name>": development commands of the renderers
	// (TasEdRender.h): a preview page of the front end drawn by the game, and a picture of the back
	// buffer for the tests (the engine's own screenshot refuses a windowed game).
	// "tas_editor_ui <event>": a synthetic input event of the test driver (TasEdInput.h), merged with
	// the real ones in the editor's next input frame. Arguments keep their case (text events).
	// "tas_editor_ui panels <0|1>|rect <name>|at <name>|click <name>|click_wait <name>|click_moved <name>":
	// the editor's frame (TasEdFrame.cpp).
	// "tas_editor_ui camera <free|follow|first|top> [x,y,z,yaw_deg,pitch_deg]": the shell's own camera
	// (not the console's of tas_editor_cam, which draws nothing of the editor), with a pose for free.
	class CCC_TasEdUi : public IConsole_Command
	{
	public:
		CCC_TasEdUi(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; bLowerCaseArgs = FALSE; }
		virtual void Execute(LPCSTR args)
		{
			string256	verb, argument, error;
			verb[0]		= argument[0] = error[0] = 0;
			if (args)	sscanf(args, "%255s %255s", verb, argument);
			_strlwr		(verb);         // the verb in any case; the arguments keep theirs (text events)
			if (!xr_strcmp(verb, "numlock") && argument[0])
			{
				InputForceNumLock(!_stricmp(argument, "on") ? 1 : (!_stricmp(argument, "off") ? 0 : -1));
				Msg			("%s numlock %s", c_log_prefix, argument);
			}
			else if (!xr_strcmp(verb, "dialog") && !_stricmp(argument, "inventory"))
				Msg			("%s dialog inventory %s", c_log_prefix, InputDevToggleInventory() ? "toggled" : "refused");
			else if (!xr_strcmp(verb, "deactivate"))
			{
				// A switch of the test driver: the editor's receiver loses its focus, as at Alt+Tab.
				InputDevDeactivate	();
				Msg			("%s deactivate", c_log_prefix);
			}
			else if (!xr_strcmp(verb, "demo") && !_stricmp(argument, "off"))
			{
				DemoStop	();
				Msg			("%s demo off", c_log_prefix);
			}
			else if (!xr_strcmp(verb, "demo") && argument[0])
			{
				if (DemoStart(argument, error))
					Msg		("%s demo %s on", c_log_prefix, argument);
				else
					Msg		("%s error: %s", c_log_prefix, error);
			}
			else if (!xr_strcmp(verb, "screenshot") && argument[0])
				RequestScreenshot(argument);
			else if (!xr_strcmp(verb, "panels") && argument[0])
				FrameConsolePanels(argument);
			else if (!xr_strcmp(verb, "camera") && argument[0])
			{
				string256	pose;
				pose[0]		= 0;
				sscanf		(args, "%*s %*s %255s", pose);
				FrameConsoleCamera(argument, pose[0] ? pose : NULL);
			}
			else if ((!xr_strcmp(verb, "rect") || !xr_strcmp(verb, "at") || !xr_strcmp(verb, "click")) && argument[0])
				FrameConsoleRect(argument, !xr_strcmp(verb, "rect") ? 0 : (!xr_strcmp(verb, "at") ? 1 : 2));
			else if (!xr_strcmp(verb, "click_wait") && argument[0])
				FrameConsoleRect(argument, 3);
			else if (!xr_strcmp(verb, "click_moved") && argument[0])
				FrameConsoleRect(argument, 4);
			else if (verb[0] && strstr("|move|down|up|wheel|key|keyup|text|", (std::string("|") + verb + "|").c_str()))
				InputPostSynthetic(args);
			else
				Msg			("%s error: tas_editor_ui demo <page>|demo off|screenshot <name>|panels <0|1>|camera <free|follow|first|top> [x,y,z,yaw,pitch]|rect <name>|at <name>|click <name>|click_wait <name>|click_moved <name>|<input event>", c_log_prefix);
			FlushLog		();
		}
		virtual void Info(TInfo& I) { strcpy(I, "demo <page>|demo off|screenshot <name>|panels 0|1|camera <mode> [pose]|rect <name>|at <name>|click <name>|click_wait <name>|click_moved <name>|numlock on|off|real|dialog inventory|deactivate|move x y|down b|up b|wheel d|key <name>|keyup <name>|text <chars>"); }
	};

	// "tas_editor_bind <action id> <slot 0|1> <key name>" and "tas_editor_keys_default": the editor's own
	// key table ($app_data_root$\tas_editor_keys.ltx), never the game's binds.
	class CCC_TasEdBind : public IConsole_Command
	{
	public:
		CCC_TasEdBind(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			string256	action, key, error;
			int			slot = -1;
			action[0]	= key[0] = 0;
			if (!args || sscanf(args, "%255s %d %255s", action, &slot, key) < 2)
				Msg		("%s error: usage tas_editor_bind <action id> <slot 0|1> <key name|none>", c_log_prefix);
			else if (!InputBindKey(action, slot, key, error))
				Msg		("%s error: %s", c_log_prefix, error);
			else
				Msg		("%s bind %s %d %s", c_log_prefix, action, slot, key[0] ? key : "none");
			FlushLog	();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<action id> <slot 0|1> <key name|none>"); }
	};

	class CCC_TasEdKeysDefault : public IConsole_Command
	{
	public:
		CCC_TasEdKeysDefault(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR)
		{
			InputResetKeys	();         // logs "keys default" or the error of a failed save
			FlushLog		();
		}
	};

	// "tas_editor_grid_step <metres>" and "tas_editor_angle_step <degrees>": a preference of the settings
	// page, saved with the configuration (Status). Only the listed values are taken; another one is
	// answered with the list and changes nothing.
	class CCC_TasEdStep : public IConsole_Command
	{
	public:
		CCC_TasEdStep(LPCSTR name, float* value, const float* values, u32 count) : IConsole_Command(name), m_value(value), m_values(values), m_count(count) {}
		virtual void Execute(LPCSTR args)
		{
			const float v		= float(atof(args));
			for (u32 i = 0; i < m_count; ++i)
				if (_abs(v - m_values[i]) < 1e-4f && args && args[0])
				{
					*m_value	= m_values[i];
					return;
				}
			TInfo				list;
			Info				(list);
			Msg					("%s error: %s %s refused: the values are %s", c_log_prefix, cName, args ? args : "", list);
			FlushLog			();
		}
		virtual void Status(TStatus& S) { sprintf_s(S, sizeof(S), "%g", *m_value); }
		virtual void Info(TInfo& I)
		{
			I[0]				= 0;
			for (u32 i = 0; i < m_count; ++i)
			{
				char one[32];
				sprintf_s		(one, sizeof(one), "%s%g", i ? ", " : "", m_values[i]);
				strcat_s		(I, sizeof(TInfo), one);
			}
		}
	private:
		float*			m_value;
		const float*	m_values;
		u32				m_count;
	};

	// Commands of the engine the session watches (spec F3, F12, additions 3; fix round 1 of Task 9): it
	// puts itself in front of the registered command and hands the call on. A guard decides like the
	// command it guards: it acts only when the command would act, and passes everything else on untouched.
	// Quit and disconnect give everything back at once, from the console handler, not as a request (spec
	// F5): typed during a Ticks frame they thaw the world in the middle of a tick, which is harmless
	// because the level is destroyed right after. Alt+F4 and the network's own disconnects post the quit
	// events without the console: the session then ends in ~CLevel (OnLevelDestroy, EndSession), which runs
	// the same Shutdown (a program still running is stopped first, then GiveBack).
	enum EGuard { eGuardQuit = 0, eGuardLoad, eGuardSave, eGuardProgram };
	class CCC_TasEdGuard : public IConsole_Command
	{
	public:
		CCC_TasEdGuard(IConsole_Command* inner, EGuard kind) : IConsole_Command(inner->Name()), m_inner(inner), m_kind(kind)
		{
			// The console reads these of the registered command: the guard takes the inner command's, so that
			// the form without an argument and the case of the arguments reach it as before (the flags are
			// protected members of the base class, read through a pointer to member).
			bEmptyArgsHandled	= inner->*&CCC_TasEdGuard::bEmptyArgsHandled;
			bLowerCaseArgs		= inner->*&CCC_TasEdGuard::bLowerCaseArgs;
		}
		virtual void Execute(LPCSTR args)
		{
			// A start-state job (TasEdJobs.h) is guarded like a session: no save but its own, no program;
			// quit, disconnect and a typed load end it, and it gives the user's files back.
			// The session's own dead save of a level_hardreload boot, or live save of a level_reload boot (SessionSaving), passes as the job's does.
			if (m_kind == eGuardSave && ((SessionActive() && !SessionSaving()) || (JobActive() && !JobSaving())))
			{
				Msg				("%s saving is not available while %s", c_log_prefix, JobActive() ? "a start-state job runs" : "the editor session is open");
				FlushLog		();
				return;
			}
			if (m_kind == eGuardProgram && (SessionActive() || JobActive()))
			{
				Msg				("%s refused: %s while %s", c_log_prefix, Name(), JobActive() ? "a start-state job runs (the job owns the program)" : "a session is open (the session owns the program)");
				FlushLog		();
				return;
			}
			if (m_kind == eGuardQuit)
			{
				Session().OnQuitRequested();
				JobOnQuit		();
			}
			if (m_kind == eGuardLoad && LoadWillHappen(args))
			{
				Session().OnForeignLoad();
				JobOnForeignLoad();
			}
			m_inner->Execute	(args);
		}
		virtual void Status(TStatus& S)	{ m_inner->Status(S); }
		virtual void Info(TInfo& I)		{ m_inner->Info(I); }
		virtual void Save(IWriter* F)	{ m_inner->Save(F); }
	private:
		// The checks of the engine's load command (console_commands.cpp, CCC_ALifeLoadFrom): the simulator
		// runs, a name is given, the save exists. Anything else the command refuses with its own message.
		static bool LoadWillHappen(LPCSTR args)
		{
			if (!ai().get_alife())
				return false;
			string256	saved_game;
			saved_game[0]	= 0;
			if (args)	sscanf(args, "%255s", saved_game);
			return xr_strlen(saved_game) && CSavedGameWrapper::saved_game_exist(saved_game);
		}
		IConsole_Command*	m_inner;
		EGuard				m_kind;
	};

	// The values the session owns (spec F3): while a session is open every form that would change the
	// value is refused, whatever the argument; the form without an argument, which only prints the
	// value, passes. The guard is a CCC_Integer over the same variable, so that CConsole::GetBool and
	// GetInteger on the command name read the value as before (a plain wrapper would make their cast fail).
	class CCC_TasEdOwned : public CCC_Integer
	{
	public:
		CCC_TasEdOwned(IConsole_Command* inner, int* value, int min_value, int max_value) :
			CCC_Integer(inner->Name(), value, min_value, max_value), m_inner(inner)
		{
			// The console answers the form without an argument itself, from Status.
			bEmptyArgsHandled	= FALSE;
		}
		virtual void Execute(LPCSTR args)
		{
			if (SessionActive() || JobActive())
			{
				Msg				("%s refused: %s %s while %s", c_log_prefix, Name(), args ? args : "", JobActive() ? "a start-state job runs (the job owns this value)" : "a session is open (the session owns this value)");
				FlushLog		();
				return;
			}
			m_inner->Execute	(args);
		}
		virtual void Status(TStatus& S)	{ m_inner->Status(S); }
		virtual void Info(TInfo& I)		{ m_inner->Info(I); }
		virtual void Save(IWriter* F)	{ m_inner->Save(F); }
		virtual void PureBind(void* p)	{ CCC_Integer::PureBind(p); m_inner->PureBind(p); }	// srm_pure: both show the same word
	private:
		IConsole_Command*	m_inner;
	};

	// The same guard for a value the engine registers as a CCC_Boolean (tas_replayer_level_scripts_early):
	// a session reads the early start mode at its open and keeps it for its boots, the top bar and the
	// stored environment, so a change typed while it is open is refused as well. tas_lockstep_auto likewise:
	// the session notes at its open whether the game outside replays in lockstep (the warning, VERIFIED
	// (lockstep only), the stored environment) and keeps that for the session.
	class CCC_TasEdOwnedBoolean : public CCC_Boolean
	{
	public:
		CCC_TasEdOwnedBoolean(IConsole_Command* inner, int* value, int min_value, int max_value) :
			CCC_Boolean(inner->Name(), value, min_value, max_value), m_inner(inner)
		{
			bEmptyArgsHandled	= FALSE;
		}
		virtual void Execute(LPCSTR args)
		{
			if (SessionActive() || JobActive())
			{
				Msg				("%s refused: %s %s while %s", c_log_prefix, Name(), args ? args : "", JobActive() ? "a start-state job runs (the job owns this value)" : "a session is open (the session owns this value)");
				FlushLog		();
				return;
			}
			m_inner->Execute	(args);
		}
		virtual void Status(TStatus& S)	{ m_inner->Status(S); }
		virtual void Info(TInfo& I)		{ m_inner->Info(I); }
		virtual void Save(IWriter* F)	{ m_inner->Save(F); }
		virtual void PureBind(void* p)	{ CCC_Boolean::PureBind(p); m_inner->PureBind(p); }	// srm_pure: both show the same word
	private:
		IConsole_Command*	m_inner;
	};

	// The guards replace the registered commands for the rest of the process, as the commands
	// themselves live for it (the game library registers them once and the configuration is saved
	// before it is freed); they are never freed, like the engine's own commands.
	void guard(LPCSTR name, EGuard kind)
	{
		CConsole::vecCMD_IT it		= Console->Commands.find(name);
		if (it == Console->Commands.end())
		{
			Msg						("%s warning: no console command '%s' to guard", c_log_prefix, name);
			return;
		}
		it->second					= xr_new<CCC_TasEdGuard>(it->second, kind);
	}

	void guard_owned(LPCSTR name, int* value, int min_value, int max_value)
	{
		CConsole::vecCMD_IT it		= Console->Commands.find(name);
		if (it == Console->Commands.end())
		{
			Msg						("%s warning: no console command '%s' to guard", c_log_prefix, name);
			return;
		}
		it->second					= xr_new<CCC_TasEdOwned>(it->second, value, min_value, max_value);
	}

	void guard_owned_boolean(LPCSTR name, int* value, int min_value, int max_value)
	{
		CConsole::vecCMD_IT it		= Console->Commands.find(name);
		if (it == Console->Commands.end())
		{
			Msg						("%s warning: no console command '%s' to guard", c_log_prefix, name);
			return;
		}
		it->second					= xr_new<CCC_TasEdOwnedBoolean>(it->second, value, min_value, max_value);
	}

	// Saves and projects (spec 10.1, 10.2, P12): "tas_editor_saves", "tas_editor_projects",
	// "tas_editor_assign_save <script> <source save>", "tas_editor_fix_start <script>",
	// "tas_editor_activate <script>", "tas_editor_save_game <tas_ save>".
	const char* dash_if_empty(const char* text) { return text && text[0] ? text : "-"; }

	class CCC_TasEdProjects : public IConsole_Command
	{
	public:
		enum EKind { eSaves, eProjects, eAssign, eFixStart, eActivate, eSaveGame };
		CCC_TasEdProjects(LPCSTR name, EKind kind) : IConsole_Command(name), m_kind(kind) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			string256	first, second, error;
			first[0]	= second[0] = error[0] = 0;
			if (args)	sscanf(args, "%255s %255s", first, second);
			if (m_kind == eSaves)
			{
				xr_vector<SSaveInfo>	saves;
				SaveList				(saves, true);
				for (u32 i = 0; i < saves.size(); ++i)
				{
					const SSaveInfo& s	= saves[i];
					Msg					("%s save name=%s valid=%d level=%s pos=%.3f,%.3f,%.3f project=%d refused=%d size=%u problem=%s", c_log_prefix, s.name, s.valid ? 1 : 0,
										dash_if_empty(s.level_name), s.position.x, s.position.y, s.position.z, s.is_project_save ? 1 : 0, s.refused_source ? 1 : 0, s.file_size, dash_if_empty(s.problem));
				}
				Msg						("%s saves end %u", c_log_prefix, saves.size());
			}
			else if (m_kind == eProjects)
			{
				xr_vector<SProject>		projects;
				ProjectList				(projects);
				for (u32 i = 0; i < projects.size(); ++i)
				{
					const SProject& p	= projects[i];
					string32			finish;
					if (p.stored_finish_seconds >= 0.f)	sprintf_s(finish, sizeof(finish), "%.3f", p.stored_finish_seconds);
					else								strcpy_s(finish, sizeof(finish), "-");
					Msg					("%s project key=%s status=%s save=%s level=%s active=%d other_active=%s nodes=%u verified=%d finish=%s text=%s", c_log_prefix, p.script.key,
										ProjectStatusName(p.status), dash_if_empty(p.save.name), dash_if_empty(p.save.level_name), p.active ? 1 : 0, dash_if_empty(p.other_active),
										p.node_count, p.has_stored_verify ? 1 : 0, finish, dash_if_empty(p.status_text));
				}
				Msg						("%s projects end %u", c_log_prefix, projects.size());
			}
			else
			{
				bool ok					= false;
				if (m_kind == eAssign)			ok = ProjectAssignSave(first, second, error);
				else if (m_kind == eFixStart)	ok = ProjectFixStartZone(first, error);
				else if (m_kind == eSaveGame)
				{
					// A project's save written again: no stored verification of another save stays (F1-I1).
					ok					= SaveCurrentGameAs(first, error);
					if (ok)
						ProjectsForgetVerification(first);
				}
				else							ok = ProjectSetActive(first, error);
				if (!ok)
					Msg					("%s error: %s", c_log_prefix, error);
			}
			FlushLog	();
		}
		virtual void Info(TInfo& I)
		{
			strcpy(I, m_kind == eAssign ? "<script> <source save>" : (m_kind == eFixStart || m_kind == eActivate) ? "<script>" : m_kind == eSaveGame ? "<save name starting with tas_>" : "");
		}
	private:
		EKind m_kind;
	};

	// "@wait editor <state>": the session is in that state and no request waits. "@wait editor job_done":
	// a start-state job has ended, done or failed ("tas_editor_job" then prints which); "@wait editor
	// job_accept": the job shows the settled position and waits for "tas_editor_job accept" or "cancel".
	bool wait_editor(LPCSTR argument)
	{
		if (argument && !xr_strcmp(argument, "job_done"))
			return JobEnded() && !JobActive();
		if (argument && !xr_strcmp(argument, "job_accept"))
			return JobWaitsForAcceptance();
		return !Session().RequestsPending() && argument && !xr_strcmp(argument, state_name(Session().State()));
	}
}

// Levels and arrival points (plan 3, Task 4): read-only lists, in the main menu and in a game.
#include "TasEdArrivals.h"
namespace
{
	class CCC_TasEdLevels : public IConsole_Command
	{
	public:
		CCC_TasEdLevels(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR)
		{
			xr_vector<tased::SLevelInfo>	levels;
			tased::LevelList	(levels);
			for (u32 i = 0; i < levels.size(); ++i)
				Msg				("[tas_editor] level name=%s id=%u present=%d", levels[i].name, levels[i].id, levels[i].present_on_disk ? 1 : 0);
			Msg					("[tas_editor] levels end count=%u", u32(levels.size()));
			FlushLog			();
		}
	};

	class CCC_TasEdArrivals : public IConsole_Command
	{
	public:
		CCC_TasEdArrivals(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			string64			level;
			level[0]			= 0;
			if (args)			sscanf(args, "%63s", level);
			if (!level[0]) {
				Msg				("[tas_editor] error: tas_editor_arrivals <level>");
				FlushLog		();
				return;
			}
			xr_vector<tased::SArrival>	arrivals;
			tased::ArrivalList	(level, arrivals);
			for (u32 i = 0; i < arrivals.size(); ++i) {
				const tased::SArrival&	a = arrivals[i];
				Msg				("[tas_editor] arrival level=%s from=%s changer=%s pos=%.3f,%.3f,%.3f yaw=%.1f gv=%u lv=%u silent=%d index=%u",
					a.level_name, a.from_level, a.changer_name, a.position.x, a.position.y, a.position.z, rad2deg(a.angles.y),
					u32(a.game_vertex), a.level_vertex, a.silent ? 1 : 0, i);
			}
			Msg					("[tas_editor] arrivals end level=%s count=%u", level, u32(arrivals.size()));
			FlushLog			();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<level>"); }
	};

	// Start-state jobs and project files (plan 3 Task 5, spec P12; TasEdJobs.h):
	// "tas_editor_new <name> <level|level_hardreload|level_reload|default|extended> <level name|-> <start>", the start being
	// "arrival <index|changer name> [base save|*new|*current]", "save <name>", "coords <x,y,z,yaw> [base save]",
	// "current" or "newgame"; "tas_editor_job" prints the job's status; "tas_editor_duplicate <script> <new name>",
	// "tas_editor_rename <script> <new name>", "tas_editor_delete <script>".
	bool parse_new(LPCSTR args, tased::SNewProject& out, string256& out_error)
	{
		using namespace tased;
		string256	t[6];
		for (int i = 0; i < 6; ++i)
			t[i][0]	= 0;
		const int n	= args ? sscanf(args, "%255s %255s %255s %255s %255s %255s", t[0], t[1], t[2], t[3], t[4], t[5]) : 0;
		ZeroMemory	(&out, sizeof(out));
		if (n < 4)
		{
			strcpy_s(out_error, sizeof(out_error), "usage: tas_editor_new <name> <level|level_hardreload|level_reload|default|extended> <level name|-> <arrival <index|changer> [base save|*new|*current] | save <name> | coords <x,y,z,yaw> [base save] | current | newgame>");
			return false;
		}
		strncpy_s	(out.name, sizeof(out.name), t[0], _TRUNCATE);
		out.script_type	= !xr_strcmp(t[1], "level") ? tasg::eScriptLevel : !xr_strcmp(t[1], "default") ? tasg::eScriptDefault
						: !xr_strcmp(t[1], "extended") ? tasg::eScriptExtended : tasg::eScriptInvalid;
		if (!xr_strcmp(t[1], "level_hardreload"))
		{
			out.script_type	= tasg::eScriptLevel;
			out.reload		= tasg::eReloadHard;
		}
		else if (!xr_strcmp(t[1], "level_reload"))
		{
			out.script_type	= tasg::eScriptLevel;
			out.reload		= tasg::eReloadSoft;
		}
		if (xr_strcmp(t[2], "-"))
			strncpy_s	(out.level_name, sizeof(out.level_name), t[2], _TRUNCATE);
		if (!xr_strcmp(t[3], "arrival"))
		{
			out.start	= eStartArrival;
			xr_vector<SArrival>	arrivals;
			ArrivalList	(out.level_name, arrivals);
			u32			index = u32(-1), matches = 0;
			char*		end = 0;
			const unsigned long number = strtoul(t[4], &end, 10);
			if (t[4][0] && end && !*end)
				index	= number < arrivals.size() ? u32(number) : u32(-1);
			else
				for (u32 i = 0; i < arrivals.size(); ++i)
					if (!_stricmp(arrivals[i].changer_name, t[4]))
					{
						index	= i;
						++matches;
					}
			if (matches > 1)
			{
				std::string	list;
				for (u32 i = 0; i < arrivals.size(); ++i)
					if (!_stricmp(arrivals[i].changer_name, t[4]))
						list	+= std::string(list.empty() ? "" : ", ") + "index " + std::to_string((unsigned long long)i) + " from " + arrivals[i].from_level;
				_snprintf_s	(out_error, sizeof(out_error), _TRUNCATE, "%u arrivals into '%s' are named '%s'; give the index: %s", matches, out.level_name, t[4], list.c_str());
				return false;
			}
			if (index == u32(-1))
			{
				_snprintf_s	(out_error, sizeof(out_error), _TRUNCATE, "no arrival '%s' into '%s' (tas_editor_arrivals %s lists them)", t[4], out.level_name, out.level_name);
				return false;
			}
			out.arrival	= arrivals[index];
			if (n >= 6 && xr_strcmp(t[5], "*current"))
				strncpy_s	(out.base_save, sizeof(out.base_save), t[5], _TRUNCATE);
			return true;
		}
		if (!xr_strcmp(t[3], "save") && n >= 5)
		{
			out.start	= eStartExistingSave;
			strncpy_s	(out.base_save, sizeof(out.base_save), t[4], _TRUNCATE);
			return true;
		}
		if (!xr_strcmp(t[3], "coords") && n >= 5)
		{
			out.start	= eStartCoordinates;
			int used	= -1;                // four numbers and nothing after them (F2-M14)
			if (4 != sscanf(t[4], "%f,%f,%f,%f%n", &out.position.x, &out.position.y, &out.position.z, &out.yaw_deg, &used) || used != int(xr_strlen(t[4])))
			{
				_snprintf_s	(out_error, sizeof(out_error), _TRUNCATE, "the coordinates are x,y,z,yaw without spaces, not '%s'", t[4]);
				return false;
			}
			if (n >= 6 && xr_strcmp(t[5], "*current"))
				strncpy_s	(out.base_save, sizeof(out.base_save), t[5], _TRUNCATE);
			return true;
		}
		if (!xr_strcmp(t[3], "current"))
		{
			out.start	= eStartCurrentPosition;
			return true;
		}
		if (!xr_strcmp(t[3], "newgame"))
		{
			out.start	= eStartNewGame;
			strcpy_s	(out.base_save, sizeof(out.base_save), "*new");
			return true;
		}
		_snprintf_s	(out_error, sizeof(out_error), _TRUNCATE, "unknown start '%s': arrival, save, coords, current or newgame", t[3]);
		return false;
	}

	class CCC_TasEdJob : public IConsole_Command
	{
	public:
		enum EKind { eNew, eStatus, eDuplicate, eRename, eDelete };
		CCC_TasEdJob(LPCSTR name, EKind kind) : IConsole_Command(name), m_kind(kind) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			string256	first, second, error;
			first[0]	= second[0] = error[0] = 0;
			if (args)	sscanf(args, "%255s %255s", first, second);
			bool ok		= true;
			switch (m_kind)
			{
			case eNew:
				{
					tased::SNewProject	request;
					if (!parse_new(args, request, error))
					{
						ok	= false;
						tased::JobRefused	(error);
					}
					else
						ok	= tased::JobStart(request, error);
				}
				break;
			case eStatus:
				if (!xr_strcmp(first, "accept"))
					ok	= tased::JobAccept(error);
				else if (!xr_strcmp(first, "cancel"))
					ok	= tased::JobCancel(error);
				else
				{
					tased::JobStatus	(error);
					Msg		("[tas_editor] job status: %s", error);
					error[0]	= 0;
				}
				break;
			case eDuplicate:	ok = tased::ProjectDuplicate(first, second, error);	break;
			case eRename:		ok = tased::ProjectRename(first, second, error);	break;
			case eDelete:		ok = tased::ProjectDelete(first, error);			break;
			}
			if (!ok)
				Msg		("[tas_editor] error: %s", error);
			FlushLog	();
		}
		virtual void Info(TInfo& I)
		{
			strcpy(I, m_kind == eNew ? "<name> <level|level_hardreload|level_reload|default|extended> <level|-> <arrival <index> [save|*new|*current] | save <name> | coords <x,y,z,yaw> [save] | current | newgame>"
				: m_kind == eDelete ? "<script>" : m_kind == eStatus ? "[accept | cancel]" : "<script> <new name>");
		}
	private:
		EKind m_kind;
	};

	// The project browser (plan 3 Task 6, TasEdBrowser.h): "tas_editor" opens it, "tas_editor_browser"
	// drives it as the keyboard and the mouse would.
	class CCC_TasEdBrowser : public IConsole_Command
	{
	public:
		CCC_TasEdBrowser(LPCSTR name, bool open) : IConsole_Command(name), m_open(open) { bEmptyArgsHandled = TRUE; bLowerCaseArgs = FALSE; }
		virtual void Execute(LPCSTR args)
		{
			if (m_open)
				tased::BrowserOpen	();
			else
				tased::BrowserCommand(args);
		}
		virtual void Info(TInfo& I)
		{
			strcpy(I, m_open ? "opens the project browser" : "key <name> | select <key> | page <name> | field <name> <value> | value <row> | button <name> | input <event> | console | numlock <on|off|real> | fits <column> <text> | dump | menukey <name>");
		}
	private:
		bool m_open;
	};

	bool wait_browser(LPCSTR argument) { return tased::BrowserWait(argument); }
}

// The render job of the srm demo player (srm_demo/play/SrmPlayRender.h), for the scenarios: "@wait render -".
namespace srmd { namespace play { bool RenderRunning(); } }
namespace { bool wait_render(LPCSTR) { return !srmd::play::RenderRunning(); } }

// The editor's view (plan 2, Task 13): "tas_editor_cam <free|follow|first|top>", "tas_editor_cam_set
// <x,y,z,yaw_deg,pitch_deg>", "tas_editor_cam_bookmark <save|load> <1..4>", "tas_editor_view_dump",
// "tas_editor_view_hud <auto|show|hide>".
#include "TasEdView.h"
namespace
{
	void view_dump(const char*)		{ tased::ViewConsoleDump(); }

	class CCC_TasEdView : public IConsole_Command
	{
	public:
		typedef void (*PHandler)(const char* args);
		CCC_TasEdView(LPCSTR name, PHandler handler) : IConsole_Command(name), m_handler(handler) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			m_handler			(args);
			FlushLog			();
		}
	private:
		PHandler				m_handler;
	};
}

// Statistics, splits and the comparison (plan 3 Task 8, spec 13, X14, X15): "tas_editor_stats
// [summary|jumps|nodes]", "tas_editor_split_add <x,y,z,yaw>" (a split across a route going in that
// direction, yaw in degrees as the script measures it), "tas_editor_ref_add <x,y,z>",
// "tas_editor_compare <script key|snapshot_<n>|off>", "tas_editor_snapshot".
#include "core/TasEdStats.h"
#include "core/TasEdElements.h"
#include "core/TasEdViewState.h"
namespace
{
	using namespace tased;

	float tick_seconds()
	{
		SInfoView				info;
		SessionModel().Info		(info);
		return info.tick_seconds > 0.f ? info.tick_seconds : 0.01f;
	}

	// The splits of [editor] in document order, with their numbers.
	void doc_splits(const SDocument& doc, std::vector<tasg::SZone>& out, std::vector<int>& numbers)
	{
		out.clear				();
		numbers.clear			();
		for (size_t i = 0; i < doc.editor.size(); ++i)
		{
			const std::string& key	= doc.editor[i].first;
			tasg::SZone			zone;
			if (key.compare(0, 6, "split_") == 0 && tasg::ParseZoneText(doc.editor[i].second, zone))
			{
				out.push_back	(zone);
				numbers.push_back(atoi(key.c_str() + 6));
			}
		}
	}

	bool no_session()
	{
		if (SessionActive())
			return false;
		Msg						("[tas_editor] error: no session");
		FlushLog				();
		return true;
	}

	class CCC_TasEdStats : public IConsole_Command
	{
	public:
		CCC_TasEdStats(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			if (no_session())
				return;
			string64			what;
			strcpy_s			(what, "summary");
			if (args && args[0])
				sscanf			(args, "%63s", what);
			const CPath& path	= Session().Path();
			const float tick	= tick_seconds();
			if (!xr_strcmp(what, "summary"))
			{
				SSummary		s;
				ComputeSummary	(path, tick, s);
				Msg				("[tas_editor] stats summary ticks=%u seconds=%.3f length=%.3f average=%.3f top=%.3f jumps=%u air=%.3f finish_tick=%d finish=%.3f",
								 s.ticks, s.seconds, s.path_length, s.average_speed, s.top_speed, s.jumps, s.air_seconds, s.finish_tick, s.finish_tick >= 0 ? s.finish_seconds : -1.f);
				// The contact with a level changer as the tile "Level changer" and the label above the changer show it
				// (ChangerContact; fix round 1 of Task 20 of plan 2): live 1 once a verified live run met the changer.
				SStatusView		status;
				SessionModel().Status(status);
				const SChangerContact contact = ChangerContact(s.finish_tick, status.live_changer_tick, status.verify);
				Msg				("[tas_editor] stats changer tick=%d live=%d at_start=%d", contact.tick, contact.live ? 1 : 0, contact.at_start ? 1 : 0);
				std::vector<tasg::SZone>	splits;
				std::vector<int>			numbers;
				std::vector<SSplitTime>		times;
				doc_splits		(SessionModel().Document(), splits, numbers);
				ComputeSplitTimes(path, splits, tick, times);
				for (size_t i = 0; i < splits.size(); ++i)
				{
					int			t = -1;
					float		seconds = -1.f;
					for (size_t k = 0; k < times.size(); ++k)
						if (times[k].split == (int)i)	{ t = times[k].tick; seconds = times[k].seconds; }
					Msg			("[tas_editor] stats split %d tick=%d seconds=%.3f", numbers[i], t, seconds);
				}
			}
			else if (!xr_strcmp(what, "jumps"))
			{
				// The strafebot's jump summaries reach the path as kSampleFlagBotSteers (CSession::ApplyJumpSummaries): "bot".
				std::vector<SJumpStats>	jumps;
				ComputeJumps	(path, tick, jumps);
				for (size_t i = 0; i < jumps.size(); ++i)
				{
					const SJumpStats& j	= jumps[i];
					Msg			("[tas_editor] stats jump %u takeoff=%u landing=%u length=%.3f air=%.3f height=%.3f takeoff_speed=%.3f peak_speed=%.3f landing_speed=%.3f bot=%d",
								 (u32)i + 1, j.takeoff_tick, j.landing_tick, j.length, j.air_seconds, j.peak_height, j.takeoff_speed, j.peak_speed, j.landing_speed, j.bot_steered ? 1 : 0);
				}
				// The strafebot's own summaries (spec 13), one line each, by the path indices of the ticks it steered.
				const std::vector<SBotJump>& bot	= Session().BotJumps();
				for (size_t i = 0; i < bot.size(); ++i)
					Msg			("[tas_editor] stats bot_jump %u start=%u end=%u side=%d kicks=%u mismatches=%u max_velocity_error=%.4f",
								 (u32)i + 1, bot[i].index_start, bot[i].index_end, bot[i].side, bot[i].kicks, bot[i].mismatches, bot[i].max_velocity_error);
				Msg				("[tas_editor] stats jumps end count=%u", (u32)jumps.size());
			}
			else if (!xr_strcmp(what, "nodes"))
			{
				// Node 0 is the start, node n + 1 the dump's node n + 1.
				const CSession& session	= Session();
				std::vector<int>	ticks;
				ticks.push_back	(0);
				for (u32 n = 0; n < session.NodeCount(); ++n)
					ticks.push_back(session.TokenTick(session.NodeToken(n)));
				std::vector<SNodeStats>	nodes;
				ComputeNodeStats(path, ticks, tick, nodes);
				for (size_t i = 0; i < nodes.size(); ++i)
					Msg			("[tas_editor] stats node %d tick=%d since=%.3f speed=%.3f pos=%.3f,%.3f,%.3f", nodes[i].node, nodes[i].tick, nodes[i].seconds_since_previous,
								 nodes[i].speed, nodes[i].position[0], nodes[i].position[1], nodes[i].position[2]);
				Msg				("[tas_editor] stats nodes end count=%u", (u32)nodes.size());
			}
			else
				Msg				("[tas_editor] error: usage tas_editor_stats [summary|jumps|nodes]");
			FlushLog			();
		}
		virtual void Info(TInfo& I) { strcpy(I, "[summary|jumps|nodes]"); }
	};

	// A split (the point and the route's yaw) or a reference point, as an undoable edit of [editor].
	class CCC_TasEdMeasure : public IConsole_Command
	{
	public:
		CCC_TasEdMeasure(LPCSTR name, bool split) : IConsole_Command(name), m_split(split) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			if (no_session())
				return;
			float				v[4] = { 0.f, 0.f, 0.f, 0.f };
			const int wanted	= m_split ? 4 : 3;
			if (!args || sscanf(args, " %f , %f , %f , %f", &v[0], &v[1], &v[2], &v[3]) < wanted)
			{
				Msg				("[tas_editor] error: usage %s %s", Name(), m_split ? "<x,y,z,yaw>" : "<x,y,z>");
				FlushLog		();
				return;
			}
			IEditorModel& model	= SessionModel();
			const SDocument& doc	= model.Document();
			// The palette's own edits: a split takes the gate's shape before the last node, a reference point
			// is appended to reference_path (core/TasEdElements.inl).
			SViewState			view;
			DefaultViewState	(view);
			std::vector<SEdit>	edits;
			ElementEditsInWorld	(m_split ? eElSplit : eElReference, doc, -1, v, m_split ? v[3] : 0.f, view, model.AmbientStrafebot(), edits);
			std::string			error;
			if (edits.empty())
				Msg				("[tas_editor] error: no edit for the %s", m_split ? "split" : "reference point");
			for (size_t i = 0; i < edits.size(); ++i)
			{
				if (model.Apply(edits[i], &error))
					Msg			("[tas_editor] %s %s", m_split ? "split added" : "reference point added", edits[i].text.c_str());
				else
					Msg			("[tas_editor] error: %s", error.c_str());
			}
			FlushLog			();
		}
		virtual void Info(TInfo& I) { strcpy(I, m_split ? "<x,y,z,yaw>" : "<x,y,z>"); }
	private:
		bool m_split;
	};

	class CCC_TasEdCompare : public IConsole_Command
	{
	public:
		CCC_TasEdCompare(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; bLowerCaseArgs = FALSE; }
		virtual void Execute(LPCSTR args)
		{
			if (no_session())
				return;
			string256			key;
			key[0]				= 0;
			if (args)			sscanf(args, "%255s", key);
			IEditorModel& model	= SessionModel();
			if (!key[0] || !xr_strcmp(key, "off"))
			{
				model.CompareClear();
				Msg				("[tas_editor] compare off");
				FlushLog		();
				return;
			}
			Msg					("[tas_editor] compare with %s requested", key);
			std::string			error;
			if (!model.CompareLoad(key, &error))
			{
				Msg				("[tas_editor] error: compare: %s", error.c_str());
				FlushLog		();
				return;
			}
			std::string			why;
			if (!Comparable(model.StartHash(), model.CompareStartHash(), why))
			{
				// The panel's sentence when both starts are known and differ; the reason otherwise.
				if (model.StartHash() != kStartHashUnknown && model.CompareStartHash() != kStartHashUnknown)
					Msg			("[tas_editor] compare: These two paths start from different states");
				else
					Msg			("[tas_editor] compare: %s", why.c_str());
				FlushLog		();
				return;
			}
			const float tick	= tick_seconds();
			const CPath& a		= Session().Path();
			const CPath& b		= SessionModelImpl().ComparePath();
			std::vector<tasg::SZone>	splits;
			std::vector<int>			numbers;
			std::vector<SSplitTime>		times_a, times_b;
			doc_splits			(model.Document(), splits, numbers);
			ComputeSplitTimes	(a, splits, tick, times_a);
			ComputeSplitTimes	(b, splits, tick, times_b);
			SSummary			sa, sb;
			ComputeSummary		(a, tick, sa);
			ComputeSummary		(b, tick, sb);
			const bool finish	= sa.finish_tick >= 0 && sb.finish_tick >= 0;
			std::vector<SCompareRow>	rows;
			Compare				(times_a, times_b, finish ? sa.finish_seconds : sa.seconds, finish ? sb.finish_seconds : sb.seconds, rows);
			for (size_t i = 0; i < rows.size(); ++i)
			{
				const SCompareRow& r	= rows[i];
				if (r.split >= 0)
					Msg			("[tas_editor] compare split %d this=%.3f other=%.3f delta=%.3f", r.split < (int)numbers.size() ? numbers[r.split] : r.split + 1, r.seconds_a, r.seconds_b, r.delta);
				else
					Msg			("[tas_editor] compare end this=%.3f other=%.3f delta=%.3f", r.seconds_a, r.seconds_b, r.delta);
			}
			Msg					("[tas_editor] compare done rows=%u other_ticks=%u", (u32)rows.size(), (u32)b.Size());
			FlushLog			();
		}
		virtual void Info(TInfo& I) { strcpy(I, "<script key|snapshot_<n>|off>"); }
	};

	class CCC_TasEdSnapshot : public IConsole_Command
	{
	public:
		CCC_TasEdSnapshot(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR)
		{
			if (no_session())
				return;
			const std::string name	= SessionModelImpl().Snapshot();
			Msg					("[tas_editor] snapshot %s ticks=%u", name.c_str(), (u32)Session().Path().Size());
			FlushLog			();
		}
	};
}

void UIEditorKeyBindRegisterConsoleCommands();     // ui/UIEditorKeyBind.cpp: the options page's test commands

void TasEdRegisterConsoleCommands()
{
	UIEditorKeyBindRegisterConsoleCommands();
	CMD1(CCC_TasEdStats,		"tas_editor_stats");
	CMD2(CCC_TasEdMeasure,		"tas_editor_split_add",		true);
	CMD2(CCC_TasEdMeasure,		"tas_editor_ref_add",		false);
	CMD1(CCC_TasEdCompare,		"tas_editor_compare");
	CMD1(CCC_TasEdSnapshot,		"tas_editor_snapshot");
	CMD1(CCC_TasEdLevels,		"tas_editor_levels");
	CMD1(CCC_TasEdArrivals,		"tas_editor_arrivals");
	CMD1(CCC_TasEdOpen,			"tas_editor_open");
	CMD1(CCC_TasEdClose,		"tas_editor_close");
	CMD1(CCC_TasEdDump,			"tas_editor_dump");
	CMD1(CCC_TasEdSample,		"tas_editor_sample");
	CMD1(CCC_TasEdProjectiles,	"tas_editor_projectiles");
	CMD1(CCC_TasEdProjectileTrack,	"tas_editor_projectile_track");
	CMD1(CCC_TasEdPhysicsDump,	"tas_editor_physics_dump");
	CMD1(CCC_TasEdHash,			"tas_editor_hash");
	CMD1(CCC_TasEdNotices,		"tas_editor_notices");
	CMD1(CCC_TasEdImportMarkers,	"tas_editor_import_markers");
	CMD1(CCC_TasEdExportTrace,	"tas_editor_export_trace");
	CMD4(CCC_Integer,			"tas_editor_stall_seconds",	&g_tas_editor_stall_seconds, 1, 600);
	CMD4(CCC_Integer,			"tas_editor_checkpoint_ticks",	&g_tas_editor_checkpoint_ticks, 5, 500);
	CMD1(CCC_TasEdCheckpoints,	"tas_editor_checkpoints");
	CMD1(CCC_TasEdReset,		"tas_editor_reset");
	CMD2(CCC_TasEdSeek,			"tas_editor_seek",			false);
	CMD2(CCC_TasEdSeek,			"tas_editor_step",			true);
	CMD1(CCC_TasEdPlay,			"tas_editor_play");
	CMD1(CCC_TasEdPause,		"tas_editor_pause");
	CMD1(CCC_TasEdSim,			"tas_editor_sim");
	CMD1(CCC_TasEdLimit,		"tas_editor_limit");
	CMD1(CCC_TasEdLoadText,		"tas_editor_load_text");
	CMD4(CCC_Float,				"tas_editor_ui_scale",		&g_tas_editor_ui_scale, 0.5f, 2.f);
	CMD1(CCC_TasEdUi,			"tas_editor_ui");
	CMD1(CCC_TasEdBind,			"tas_editor_bind");
	CMD1(CCC_TasEdKeysDefault,	"tas_editor_keys_default");
	CMD2(CCC_TasEdLive,			"tas_editor_live",			false);
	CMD1(CCC_TasEdAdvance,		"tas_editor_advance");
	CMD1(CCC_TasEdPrediction,	"tas_editor_prediction");
	CMD2(CCC_TasEdLive,			"tas_editor_verify",		true);
	CMD2(CCC_TasEdProjects,		"tas_editor_saves",			CCC_TasEdProjects::eSaves);
	CMD2(CCC_TasEdProjects,		"tas_editor_projects",		CCC_TasEdProjects::eProjects);
	CMD2(CCC_TasEdProjects,		"tas_editor_assign_save",	CCC_TasEdProjects::eAssign);
	CMD2(CCC_TasEdProjects,		"tas_editor_fix_start",		CCC_TasEdProjects::eFixStart);
	CMD2(CCC_TasEdProjects,		"tas_editor_activate",		CCC_TasEdProjects::eActivate);
	CMD2(CCC_TasEdProjects,		"tas_editor_save_game",	CCC_TasEdProjects::eSaveGame);
	CMD1(CCC_TasEdSelftest,		"tas_editor_selftest");
	CMD2(CCC_TasEdEdit,			"tas_editor_node_add",		eCmdNodeAdd);
	CMD2(CCC_TasEdEdit,			"tas_editor_node_del",		eCmdNodeDel);
	CMD2(CCC_TasEdEdit,			"tas_editor_item_add",		eCmdItemAdd);
	CMD2(CCC_TasEdEdit,			"tas_editor_item_set",		eCmdItemSet);
	CMD2(CCC_TasEdEdit,			"tas_editor_item_del",		eCmdItemDel);
	CMD2(CCC_TasEdEdit,			"tas_editor_jump_add",		eCmdJumpAdd);
	CMD2(CCC_TasEdEdit,			"tas_editor_label",			eCmdLabel);
	CMD2(CCC_TasEdEdit,			"tas_editor_convert",		eCmdConvert);
	CMD2(CCC_TasEdDocument,		"tas_editor_undo",			eCmdUndo);
	CMD2(CCC_TasEdDocument,		"tas_editor_redo",			eCmdRedo);
	CMD2(CCC_TasEdDocument,		"tas_editor_save",			eCmdSave);
	CMD2(CCC_TasEdDocument,		"tas_editor_export",		eCmdExport);
	CMD2(CCC_TasEdDocument,		"tas_editor_text",			eCmdText);
	CMD2(CCC_TasEdDocument,		"tas_editor_recover",		eCmdRecover);
	CMD2(CCC_TasEdDocument,		"tas_editor_token_ticks",	eCmdTokenTicks);
	CMD1(CCC_TasEdGroup,		"tas_editor_group");
	CMD4(CCC_Integer,			"tas_editor_verify_on_save",	&g_tas_editor_verify_on_save, 0, 1);
	// tas_editor_predict_loot (plan 2026-12-03-tas-loot-live-vs-true, A6): 1 (default) the frozen world runs the game's
	// own loot and inventory windows (TasFrozenWindows.cpp); 0 the loot window mirror and its notices as before.
	CMD4(CCC_Integer,			"tas_editor_predict_loot",	&g_tas_editor_predict_loot, 0, 1);
	// tas_editor_predict_drops (design 2026-12-05-tas-drop-prediction, D1): 1 (default; with tas_editor_predict_loot 1) the
	// frozen world runs the actor's drops as live, so the inventory and weight after a drop are predicted (where the item
	// lands is not); 0 every drop refused or unvouched as before (TasFrozenWindows.cpp TasFrozenDropsActive).
	CMD4(CCC_Integer,			"tas_editor_predict_drops",	&g_tas_editor_predict_drops, 0, 1);
	// tas_editor_predict_reload (design 2026-12-05-tas-reload-prediction, R1): 1 (default; with tas_editor_predict_loot 1
	// and tas_editor_predict_drops 1) the frozen world runs the weapon's own reload as live (the box it empties is a
	// predicted drop), except a launcher's grenade mode, RPG7, RG6, a tri-state reload and an unload into a new box; 0
	// every reload refused with its notice as before (TasFrozenWindows.cpp TasFrozenReloadActive).
	CMD4(CCC_Integer,			"tas_editor_predict_reload",	&g_tas_editor_predict_reload, 0, 1);
	// tas_editor_predict_eat (design 2026-12-07-tas-eat-prediction, M1): 1 (default; with tas_editor_predict_loot 1 and
	// tas_editor_predict_drops 1) the frozen world runs the medkit and bandage keys as live (the eat's condition deltas, the
	// portion; an emptied item is a predicted drop); 0 both keep their notices as before (TasFrozenWindows.cpp
	// TasFrozenEatActive).
	CMD4(CCC_Integer,			"tas_editor_predict_eat",	&g_tas_editor_predict_eat, 0, 1);
	// tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N1): 1 (default; with tas_editor_predict_loot 1
	// and tas_editor_predict_drops 1) the frozen world runs the ammo type key with a grenade in hand as live, uses a thrown
	// grenade up as live and predicts its flight, fuse and blast (the hit on the actor included); 0 the stand-in model as
	// before (TasFrozenWindows.cpp TasFrozenGrenadesActive). Latched at each freeze (boot, reload, advance): a change takes
	// effect at the next.
	CMD4(CCC_Integer,			"tas_editor_predict_grenades",	&g_tas_editor_predict_grenades, 0, 1);
	// tas_editor_predict_zones (design 2026-12-06-tas-electra-prediction, E1): 1 (default) the frozen world runs the electras
	// (shock CMosquitoBald zones) as live, their strikes on the actor included; 0 no zone runs there and entering one is the
	// unvouching anomaly notice, as before. Latched at each freeze (boot, reload, advance): a change takes effect at the next.
	CMD4(CCC_Integer,			"tas_editor_predict_zones",	&g_tas_editor_predict_zones, 0, 1);
	CMD3(CCC_Token,				"tas_editor_verify_pace",	&g_tas_editor_verify_pace, c_verify_pace_tokens);
	// Verify within blast spread (design 2026-12-08-tas-grenade-prediction, N18; the defaults and their source at the globals
	// above): the position limit in metres (0 turns the tolerance off), the velocity limit in m/s, the tick slack in samples.
	CMD4(CCC_Float,				"tas_editor_verify_blast_pos",	&g_tas_editor_verify_blast_pos, 0.f, 10.f);
	CMD4(CCC_Float,				"tas_editor_verify_blast_vel",	&g_tas_editor_verify_blast_vel, 0.f, 50.f);
	CMD4(CCC_Integer,			"tas_editor_verify_blast_ticks",	&g_tas_editor_verify_blast_ticks, 0, 5);
	CMD4(CCC_TasEdStep,			"tas_editor_grid_step",		&g_tas_editor_grid_step, c_tas_editor_grid_steps, sizeof(c_tas_editor_grid_steps) / sizeof(c_tas_editor_grid_steps[0]));
	CMD4(CCC_TasEdStep,			"tas_editor_angle_step",	&g_tas_editor_angle_step, c_tas_editor_angle_steps, sizeof(c_tas_editor_angle_steps) / sizeof(c_tas_editor_angle_steps[0]));
	CMD2(CCC_TasEdJob,			"tas_editor_new",			CCC_TasEdJob::eNew);
	CMD2(CCC_TasEdJob,			"tas_editor_job",			CCC_TasEdJob::eStatus);
	CMD2(CCC_TasEdJob,			"tas_editor_duplicate",		CCC_TasEdJob::eDuplicate);
	CMD2(CCC_TasEdJob,			"tas_editor_rename",		CCC_TasEdJob::eRename);
	CMD2(CCC_TasEdJob,			"tas_editor_delete",		CCC_TasEdJob::eDelete);
	CMD2(CCC_TasEdView,			"tas_editor_cam",			tased::ViewConsoleMode);
	CMD2(CCC_TasEdView,			"tas_editor_cam_set",		tased::ViewConsoleSet);
	CMD2(CCC_TasEdView,			"tas_editor_cam_bookmark",	tased::ViewConsoleBookmark);
	CMD2(CCC_TasEdView,			"tas_editor_view_dump",		view_dump);
	CMD2(CCC_TasEdView,			"tas_editor_view_hud",		tased::ViewConsoleHud);
	CMD2(CCC_TasEdBrowser,		"tas_editor",				true);
	CMD2(CCC_TasEdBrowser,		"tas_editor_browser",		false);
	CMD2(CCC_TasEdView,			"tas_editor_project",		tased::FrameConsoleProject);
	guard_owned					("tas_replayer",	&g_tas_replayer, 0, 1);
	guard_owned					("tas_lockstep",	&g_tas_lockstep, 0, 4);
	guard_owned_boolean			("tas_replayer_level_scripts_early",	&g_tas_replayer_level_scripts_early, 0, 1);
	guard_owned_boolean			("tas_lockstep_auto",	&g_tas_lockstep_auto, 0, 1);
	guard						("quit",			eGuardQuit);
	guard						("disconnect",		eGuardQuit);
	guard						("load",			eGuardLoad);
	guard						("save",			eGuardSave);
	guard						("tas_replayer_stop",	eGuardProgram);
	guard						("tas_replayer_run",	eGuardProgram);
	guard						("tas_replayer_reload",	eGuardProgram);
	guard						("tas_replayer_exec",	eGuardProgram);
	guard						("quickhardload",		eGuardProgram);
	TasTestDriverRegisterWait	("editor", wait_editor);
	TasTestDriverRegisterWait	("browser", wait_browser);
	TasTestDriverRegisterWait	("render", wait_render);
}
