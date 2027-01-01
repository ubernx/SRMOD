#include "stdafx.h"
#pragma hdrstop

#include "SpeedrunTimer.h"
#include "SpeedrunTimerMath.h"
#include "TASLockstep.h"
#include "Speedometer.h"
#include "GameFont.h"
#include "device.h"
#include "xr_ioconsole.h"
#include "IGame_Level.h"
#include "IGame_Persistent.h"
#include "xr_object.h"
#include "xrGame\clsid_game.h"
#include "x_ray.h"
#include "xrGame\SRMChangeLevelPrompt.h"
#include "srm_demo/SRMDemo.h"
#include "srm_demo/SRMFrameHost.h"
#include "srm_demo/overlay/SrmOverlayLayout.h"
#include "srm_demo/dev/SRMOverlay.h"

#include <cmath>

extern ENGINE_API Fvector2 g_current_font_scale;
extern void SRMDemoDrawChainCode(CGameFont& font, float left, float right, float y);	// srm_demo/rec/SrmIndicator.cpp

namespace
{
	BOOL g_srm_change_level_prompt_active = FALSE;
	BOOL g_srm_change_level_transition_pending = FALSE;
	u32  g_srm_change_level_transition_serial = 0;
	// SpeedrunTimerSetSuspended: while set, no run starts, no split is recorded and no time accumulates.
	bool g_srm_timer_suspended = false;
}

namespace
{
	IC BOOL read_console_bool(LPCSTR command, BOOL fallback)
	{
		if (!Console)
			return fallback;

		LPCSTR value = Console->GetString(command);
		if (!value || !*value)
			return fallback;

		if (!xr_strcmp(value, "on") || !xr_strcmp(value, "1") || !xr_strcmp(value, "true"))
			return TRUE;
		if (!xr_strcmp(value, "off") || !xr_strcmp(value, "0") || !xr_strcmp(value, "false"))
			return FALSE;

		return !!atoi(value);
	}

	IC int read_console_int(LPCSTR command, int fallback)
	{
		if (!Console)
			return fallback;

		int value = fallback;
		int min = 0;
		int max = 0;
		Console->GetInteger(command, value, min, max);
		return value;
	}

	// Seconds (or metres) as whole millionths, rounded: floor(x * 1e6 + 0.5). Used by the log lines.
	// It runs at 53-bit precision (SpeedrunTimerMath.h), so the microsecond fields are exact.
	IC s64 to_millionths(double value)
	{
		SSrmPrecise precise;
		volatile double v = value;	// read after the precision is set, so the product cannot be computed before it
		volatile s64 result = (s64)floor(v * 1e6 + 0.5);
		return result;
	}

	IC void trim_in_place(xr_string& value)
	{
		while (!value.empty() && (value[0] == ' ' || value[0] == '\t' || value[0] == '\r' || value[0] == '\n' || (unsigned char)value[0] == 0xA0))
			value.erase(value.begin());

		while (!value.empty()) {
			char c = value[value.size() - 1];
			if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && (unsigned char)c != 0xA0)
				break;
			value.erase(value.end() - 1);
		}
	}

	IC xr_string strip_quotes(LPCSTR value)
	{
		xr_string result = value ? value : "";
		trim_in_place(result);
		if (result.size() >= 2 && result[0] == '"' && result[result.size() - 1] == '"') {
			result.erase(result.begin());
			result.erase(result.end() - 1);
		}
		trim_in_place(result);
		return result;
	}

	IC bool contains_case_insensitive(LPCSTR haystack, LPCSTR needle)
	{
		if (!haystack || !needle || !*needle)
			return false;

		const size_t hay_len = xr_strlen(haystack);
		const size_t needle_len = xr_strlen(needle);
		if (needle_len > hay_len)
			return false;

		for (size_t i = 0; i + needle_len <= hay_len; ++i) {
			size_t j = 0;
			for (; j < needle_len; ++j) {
				const char a = (char)tolower((unsigned char)haystack[i + j]);
				const char b = (char)tolower((unsigned char)needle[j]);
				if (a != b)
					break;
			}
			if (j == needle_len)
				return true;
		}

		return false;
	}

	IC bool split_assignment_line(const xr_string& source, xr_string& left, xr_string& right)
	{
		const xr_string::size_type delimiter = source.find('=');
		if (delimiter == xr_string::npos)
			return false;

		left = source.substr(0, delimiter);
		right = source.substr(delimiter + 1);
		trim_in_place(left);
		trim_in_place(right);
		return !left.empty();
	}

	IC xr_string utf8_to_cp1251_if_needed(const xr_string& value)
	{
		if (value.empty())
			return value;

		int wide_length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.c_str(), (int)value.size(), 0, 0);
		if (wide_length <= 0)
			return value;

		xr_vector<wchar_t> wide_buffer;
		wide_buffer.resize(wide_length + 1, 0);
		if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.c_str(), (int)value.size(), &wide_buffer[0], wide_length))
			return value;

		int ansi_length = WideCharToMultiByte(1251, 0, &wide_buffer[0], wide_length, 0, 0, 0, 0);
		if (ansi_length <= 0)
			return value;

		xr_string result;
		result.resize(ansi_length);
		WideCharToMultiByte(1251, 0, &wide_buffer[0], wide_length, &result[0], ansi_length, 0, 0);
		return result;
	}

	IC bool resolve_timer_config_path(string_path& out_path)
	{
		const LPCSTR candidates[][2] = {
			{ "$game_data$",   "speedrun\\timer.ltx" },
			{ "$game_config$", "speedrun\\timer.ltx" },
			{ "$game_config$", "timer.ltx" },
		};

		for (u32 i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
			FS.update_path(out_path, candidates[i][0], candidates[i][1]);
			if (FS.exist(out_path))
				return true;
		}

		out_path[0] = 0;
		return false;
	}

	IC bool is_final_tutorial_name(LPCSTR tutorial_name)
	{
		if (!tutorial_name || !*tutorial_name)
			return false;

		if (contains_case_insensitive(tutorial_name, "final"))
			return true;

		return
			!xr_strcmp(tutorial_name, "mov_desire_1") ||
			!xr_strcmp(tutorial_name, "mov_desire_2") ||
			!xr_strcmp(tutorial_name, "mov_desire_3") ||
			!xr_strcmp(tutorial_name, "mov_desire_4") ||
			!xr_strcmp(tutorial_name, "mov_desire_5") ||
			!xr_strcmp(tutorial_name, "mov_join_osoznanie") ||
			!xr_strcmp(tutorial_name, "mov_refuse_osoznanie");
	}

	IC bool try_parse_time_value(LPCSTR text, double& out_seconds)
	{
		xr_string value = strip_quotes(text);
		const xr_string::size_type semicolon = value.find(';');
		if (semicolon != xr_string::npos)
			value.erase(semicolon);
		const xr_string::size_type comment = value.find("//");
		if (comment != xr_string::npos)
			value.erase(comment);
		trim_in_place(value);
		if (value.empty() || value == "-")
			return false;

		for (xr_string::size_type i = 0; i < value.size(); ++i) {
			if (value[i] == ',')
				value[i] = '.';
		}

		char* end_ptr = 0;
		if (value.find(':') == xr_string::npos) {
			const double seconds = strtod(value.c_str(), &end_ptr);
			if (end_ptr && *end_ptr)
				return false;
			out_seconds = seconds;
			return true;
		}

		double total = 0.0;
		xr_string::size_type part_start = 0;
		while (part_start <= value.size()) {
			const xr_string::size_type part_end = value.find(':', part_start);
			xr_string part = value.substr(part_start, (part_end == xr_string::npos) ? xr_string::npos : (part_end - part_start));
			trim_in_place(part);
			if (part.empty())
				return false;

			const double component = strtod(part.c_str(), &end_ptr);
			if (end_ptr && *end_ptr)
				return false;

			total = total * 60.0 + component;
			if (part_end == xr_string::npos)
				break;
			part_start = part_end + 1;
		}

		out_seconds = total;
		return true;
	}

	enum ESplitState
	{
		eSplitPending = 0,
		eSplitCompleted,
		eSplitSkipped,
	};

	struct SSplitDefinition
	{
		xr_string	id;
		xr_string	default_text;
		bool		has_default_time;
		double		default_time;			// parsed at the ambient precision (the engine's 24 bits): no longer read by the display
		double		default_time_precise;	// the same text parsed at 53 bits: what the display reads
	};

	struct SSplitResult
	{
		ESplitState	state;
		double		run_time;

		SSplitResult() : state(eSplitPending), run_time(0.0) {}
		SSplitResult(ESplitState split_state, double split_time) : state(split_state), run_time(split_time) {}
	};

	struct STimerSnapshot
	{
		bool		loading;
		bool		main_menu_active;
		bool		prompt;
		u32		change_level_transition_serial;
		bool		is_paused;
		float		sync;
		float		global_timer;
		bool		final_sequence;
		bool		load_screen_active;
		xr_string	level_name;
		bool		pri_exit_box;	// the actor (as the position overlay finds it) stands inside the Pripyat exit cube
		int		pri_x_mm, pri_y_mm, pri_z_mm;	// its position, rounded to millimetres, for the log
	};

	class CSpeedrunTimer
	{
	public:
		CSpeedrunTimer()
		{
			m_config_loaded = false;
			m_category_text = "-";
			m_sync_lower_bound = 0.057f;
			m_sync_upper_bound = 0.11f;
			m_last_load_screen_frame = u32(-1);
			m_last_consumed_transition_serial = 0;
			m_game_time_gate_open = false;
			m_prev_tick_ms = 0;
			m_prev_lockstep = false;
			m_load_gap_pending = false;
			m_load_title_pending = false;
			m_pri_exit_hold = false;	// not in ResetState: the latch belongs to the level instance
			m_srm_start_manual = false;
			ResetState();
		}

		void ResetState()
		{
			m_timer_running = false;
			m_game_time_paused = true;
			m_display_total = false;
			m_final_split_triggered = false;
			m_auto_start_armed = true;
			m_finished_run_time = 0.0;
			m_real.reset();
			m_run.reset();
			m_run_raw.reset();
			{
				SSrmPrecise precise;
				srm_hr_rebase(m_hand_reload, m_run);	// inside a hand-reload span the copy follows the fresh clock
			}
			m_sim_time = 0.0;
			m_last_qpc = CPU::QPC();
			m_recorded_splits.clear();
			m_pri_exit_split_taken = false;	// the reset run may take the Pripyat exit split again
			m_last_consumed_transition_serial = GetSRMChangeLevelTransitionSerial();
			m_has_previous_snapshot = false;
			m_load_title_pending = false;	// a reset between a loading title and the next timer frame: no armed load is shown live
			m_srm_start_reason = 0;
			m_srm_zero_qpc = 0;
		}

		void ReloadConfig()
		{
			m_config_loaded = false;
			LoadConfig();
			ResetState();
		}

		void NotifyLoading()
		{
			m_last_load_screen_frame = Device.dwFrame;
			// The stretch that ends on the next timer frame contains a load: it is never credited to IGT.
			m_load_gap_pending = true;
			// Only a load whose first timer frame starts the run (auto-start fires there through level_ready, unpause or
			// load_screen_started) is shown live while armed: the start credits it to the new run. load_screen_started can fire
			// on that frame only for a same-level load (F9 on the level that is ready): its titles come from Engine.Event inside
			// FrameMove, outside the loading-event loop (g_loading_events empty), while a full disconnect+start load runs its titles
			// inside net_start events (list not empty) and starts through level_ready or unpause instead.
			m_load_title_pending = m_has_previous_snapshot && (!m_previous_snapshot.loading || m_previous_snapshot.is_paused ||
				(!m_previous_snapshot.load_screen_active && g_loading_events.empty()));
		}

		void NotifyLoadGap()
		{
			// A load without a loading title (quickhardload frames): the stretch is not credited to IGT,
			// but the loading-screen frame is left alone so the game-time gate is not closed by it.
			m_load_gap_pending = true;
		}

		bool GameTimeGateOpen() const { return m_game_time_gate_open; }

		// Hand hard reload (SpeedrunTimerMath.h, srm_hr_*): a quicksave made before the actor's first update,
		// then a quickload of it, costs no IGT. The hooks call these; each logs its event with srm_timer_log.
		void HandReloadLevelNew()
		{
			PriExitHoldDrop("level_new");
			LogHandReload(srm_hr_level_new(m_hand_reload), 0, 0, 0);
		}

		void HandReloadSchedulerPoint(bool actor_present)
		{
			const u32 game_ms = Device.dwTimeGlobal;
			const bool paused = !!Device.Paused();
			SSrmHrEvent ev;
			{
				// The clock copy and the span bookkeeping run at 53 bits like every other clock computation.
				SSrmPrecise precise;
				ev = srm_hr_scheduler_point(m_hand_reload, m_run, !g_srm_timer_suspended, paused, actor_present, game_ms);
			}
			if (ev.opened && ev.code != SRM_HR_OPEN)
				LogHandReload(SSrmHrEvent(SRM_HR_OPEN, SRM_HR_WHY_LEVEL_NEW, true), 0, 0, 0);
			LogHandReload(ev, 0, u32(game_ms - m_hand_reload.close_ms), 0);	// live_ms: read by the expire line only
		}

		void HandReloadSaveWritten(LPCSTR file_name, bool actor_present)
		{
			LogHandReload(srm_hr_save_written(m_hand_reload, file_name, actor_present), file_name, 0, 0);
		}

		void HandReloadQuickLoad(LPCSTR save_name)
		{
			PriExitHoldDrop("quick_load");
			const u32 game_ms = Device.dwTimeGlobal;
			const bool window_was_open = m_hand_reload.window_open;
			const u32 close_ms = m_hand_reload.close_ms;
			const bool can_apply = m_timer_running && !m_final_split_triggered;
			const int why_not = m_final_split_triggered ? SRM_HR_WHY_FINISHED : SRM_HR_WHY_NO_RUN;
			SSrmClock removed;
			SSrmHrEvent ev;
			{
				// The removed span (a clock difference) is computed at 53 bits.
				SSrmPrecise precise;
				ev = srm_hr_quick_load(m_hand_reload, m_run, !g_srm_timer_suspended, can_apply,
					save_name, game_ms, &removed, why_not);
			}
			// live_ms: the game clock since W closed (0 while W was still open), for the confirm and timeout lines.
			const u32 live_ms = window_was_open ? 0 : u32(game_ms - close_ms);
			LogHandReload(ev, save_name, live_ms, (ev.code == SRM_HR_CONFIRM) ? &removed : 0);
			if (g_srm_demo_on && ev.code == SRM_HR_CONFIRM)	SrmTimerEvent(SRM_TIMER_IGT_SETBACK);	// srm demo hook 14: IGT set back
			if (ev.opened && ev.code != SRM_HR_OPEN)
				LogHandReload(SSrmHrEvent(SRM_HR_OPEN, SRM_HR_WHY_QUICK_LOAD, true), 0, 0, 0);
		}

		void HandReloadCancel()
		{
			LogHandReload(srm_hr_cancel(m_hand_reload), 0, 0, 0);
		}

		void StartSplit()
		{
			EnsureConfigLoaded();
			if (m_final_split_triggered || g_srm_timer_suspended)
				return;

			if (!m_timer_running) {
				if (!CanManualStart())
					return;
				m_srm_start_manual = true;	// srm demos: the start reason of the timer facts
				const u64 now_qpc = CPU::QPC();
				BeginRun(false, now_qpc, now_qpc);	// no stretch is credited to this start: RTA is 0 here
				LogBegin("manual");
				return;
			}

			AppendSplitResult(eSplitCompleted);
		}

		void SkipSplit()
		{
			EnsureConfigLoaded();
			if (m_final_split_triggered || g_srm_timer_suspended)
				return;

			if (!m_timer_running) {
				if (!CanManualStart())
					return;
				m_srm_start_manual = true;	// srm demos: the start reason of the timer facts
				const u64 now_qpc = CPU::QPC();
				BeginRun(false, now_qpc, now_qpc);	// no stretch is credited to this start: RTA is 0 here
				LogBegin("manual");
				return;
			}

			AppendSplitResult(eSplitSkipped);
		}

		void UndoSplit()
		{
			if (m_final_split_triggered || m_recorded_splits.empty() || g_srm_timer_suspended)
				return;

			m_recorded_splits.pop_back();
			m_display_total = false;
			m_final_split_triggered = false;
			HandReloadCancel();
			if (g_srm_demo_on)	SrmTimerEvent(SRM_TIMER_UNDO);	// srm demo hook 14: undo
		}

		void OnFrame()
		{
			EnsureConfigLoaded();

			// The stretch since the previous timer frame: its wall time, and what the previous frame was.
			const u64 now_qpc = CPU::QPC();
			SSrmStretch stretch;
			stretch.wall_seconds = 0.0;
			if (m_last_qpc && CPU::qpc_freq) {
				// The stretch is divided at 53 bits (the engine runs the x87 at 24): a 24-bit quotient and a 24-bit
				// sum into the clocks below drift by seconds over a long run when the frame time is steady.
				SSrmPrecise precise;
				volatile double wall = double(now_qpc - m_last_qpc) / double(CPU::qpc_freq);	// read after the precision is set
				stretch.wall_seconds = wall;
			}
			const u64 srm_zero_qpc = srm_run_zero_qpc(m_last_qpc, now_qpc, CPU::qpc_freq);	// srm demos: the zero of a run that this frame starts
			m_last_qpc = now_qpc;
			stretch.prev_tick_ms = m_prev_tick_ms;
			stretch.prev_lockstep = m_prev_lockstep;
			stretch.load_gap = m_load_gap_pending;
			m_load_gap_pending = false;
			m_load_title_pending = false;
			const bool was_running = m_timer_running;

			const STimerSnapshot current = CaptureSnapshot();
			const bool loading_changed = m_has_previous_snapshot ? (current.loading != m_previous_snapshot.loading) : false;
			const bool paused_changed = m_has_previous_snapshot ? (current.is_paused != m_previous_snapshot.is_paused) : false;
			const bool global_timer_changed = m_has_previous_snapshot ? (_abs(current.global_timer - m_previous_snapshot.global_timer) > EPS_S) : false;
			const bool unloaded_this_frame = m_has_previous_snapshot && m_previous_snapshot.loading && !current.loading;
			const bool load_screen_started = current.load_screen_active && (!m_has_previous_snapshot || !m_previous_snapshot.load_screen_active);
			const bool level_changed =
				m_has_previous_snapshot &&
				current.loading &&
				m_previous_snapshot.loading &&
				!m_previous_snapshot.level_name.empty() &&
				!current.level_name.empty() &&
				xr_strcmp(m_previous_snapshot.level_name.c_str(), current.level_name.c_str());

			// Suspended: the snapshot and the game-time gate are still computed below, nothing else.
			const bool suspended = g_srm_timer_suspended;
			const bool on_pripyat = current.loading && !stricmp(current.level_name.c_str(), "l11_pripyat");
			const ESrmPriExitHoldEvent pri_event = srm_pri_exit_hold_step(m_pri_exit_hold, current.loading, on_pripyat,
				current.pri_exit_box, suspended);
			if (current.final_sequence && !suspended) {
				if (!m_final_split_triggered) {
					m_final_split_triggered = true;
					if (m_timer_running)
						AppendSplitResult(eSplitCompleted);
					m_finished_run_time = srm_seconds(m_run);
					m_timer_running = false;
					m_display_total = true;
					m_game_time_paused = true;
					m_auto_start_armed = false;
					HandReloadCancel();
					if (g_srm_demo_on && was_running)	SrmTimerEvent(SRM_TIMER_FINISH);	// srm demo hook 14: finish
				}
			}

			if (!suspended && !m_final_split_triggered && !m_timer_running && m_auto_start_armed) {
				m_display_total = false;

				if (load_screen_started || (current.loading && loading_changed))
					BeginRun(true, now_qpc, srm_zero_qpc);
				else if (!current.is_paused && paused_changed && (current.loading || current.load_screen_active))
					BeginRun(false, now_qpc, srm_zero_qpc);
			}

			const bool external_loading =
				unloaded_this_frame ||
				(!current.loading && current.main_menu_active) ||
				current.load_screen_active ||
				(current.sync > m_sync_lower_bound && current.sync < m_sync_upper_bound) ||
				current.prompt ||
				(!current.is_paused && _abs(current.sync) <= EPS_S && !global_timer_changed);

			const bool confirmed_transition_completed =
				!suspended &&
				m_timer_running &&
				level_changed &&
				current.change_level_transition_serial > m_last_consumed_transition_serial;

			if (confirmed_transition_completed) {
				AppendSplitResult(eSplitCompleted);
				m_last_consumed_transition_serial = current.change_level_transition_serial;
			}

			// The Pripyat exit split (manual 5.1): the changer to CNPP is silent, so leaving Pripyat records no transition
			// split. One completed split is recorded on the frame the Pripyat exit hold starts, at the IGT the hold keeps,
			// once per stay on Pripyat: a load and a second entry into the cube do not split again. A ready level other
			// than l11_pripyat ends the stay. Only a run that was already going before this frame splits: a run that
			// auto-starts on this frame (a save inside the cube loaded after a reset) would record the split at IGT 0, so
			// the entry is taken without one. (pri_event is never eSrmPriExitOn while suspended.)
			if (current.loading && !on_pripyat)
				m_pri_exit_split_taken = false;
			if (pri_event == eSrmPriExitOn && !m_pri_exit_split_taken) {
				if (was_running && m_timer_running && !m_final_split_triggered)
					AppendSplitResult(eSplitCompleted);
				m_pri_exit_split_taken = true;
			}

			if (m_final_split_triggered)
				m_game_time_paused = true;

			int stutter_threshold_ms = read_console_int("srm_timer_stutter_threshold_ms", 0);
			if (stutter_threshold_ms > 0 && stutter_threshold_ms < 35) stutter_threshold_ms = 0;
			const bool stutter_pause = stutter_threshold_ms > 0 && int(Device.dwTimeDelta) >= stutter_threshold_ms;
			m_game_time_gate_open = !(external_loading || stutter_pause);

			if (m_timer_running && !m_final_split_triggered)
				m_game_time_paused = external_loading || stutter_pause || m_pri_exit_hold;

			if (m_timer_running && !suspended) {
				SSrmPrecise precise;	// the sums into RTA / IGT run at 53 bits: only timer maths inside this scope
				m_sim_time += double(Device.fTimeDelta);
				srm_credit(m_real, m_run, stretch, !m_game_time_paused);
				srm_credit_raw(m_run_raw, stretch, !m_game_time_paused);	// IGT without any hand-reload discount (the dump's igt_raw_us)
			}
			if (pri_event != eSrmPriExitNone)
				LogPriExitHold(pri_event, current);
			m_prev_lockstep = !!TASLockstepActive();
			m_prev_tick_ms = TASLockstepAdvancedThisFrame() ? Device.dwTimeDelta : 0;

			// The event lines of srm_timer_log. A run that began in this frame was started by the
			// auto-start block above; its reason follows from the same locals that block tested.
			if (!was_running && m_timer_running) {
				if (load_screen_started)
					LogBegin("load_screen");
				else if (current.loading && loading_changed)
					LogBegin("level_ready");
				else
					LogBegin("unpause");
			}
			if (stretch.load_gap && read_console_bool("srm_timer_log", FALSE)) {
				Msg("[srm_timer] load_gap frame=%u tick=%I64u lockstep=%d running=%d gate=%d wall_us=%I64d",
					Device.dwFrame, g_tas_tick, TASLockstepActive() ? 1 : 0, m_timer_running ? 1 : 0,
					m_game_time_gate_open ? 1 : 0, to_millionths(stretch.wall_seconds));
				FlushLog();
			}

			m_previous_snapshot = current;
			m_has_previous_snapshot = true;
		}

		// One line with the timer's state, the panel's texts and the speedometer's totals.
		void Dump(LPCSTR tag)
		{
			shared_str level_name;
			if (g_pGameLevel && g_pGameLevel->bReady)
				level_name = g_pGameLevel->name();
			LPCSTR level_text = (level_name.size() && level_name.c_str()) ? level_name.c_str() : "-";

			double spd_time = 0.0, spd_distance = 0.0;
			u32 spd_calls = 0;
			SpeedometerGetTotals(spd_time, spd_distance, spd_calls);

			// The three times as the panel shows them at 3 decimals, in the precision Render uses (always 53 bits).
			// rta_hud is RTA as stored at the last timer frame, without the live wall time the panel adds.
			// ref1_hud is the first split's reference as its pending row shows it ("-" without one).
			EnsureConfigLoaded();
			char igt_hud[64], map_hud[64], rta_hud[64], ref1_hud[64];
			strcpy(ref1_hud, "-");
			{
				SSrmPrecise precise(true);
				srmd::FormatTime(srm_seconds(m_run), 3, igt_hud, sizeof(igt_hud));
				srmd::FormatTime(MapTime(), 3, map_hud, sizeof(map_hud));
				srmd::FormatTime(srm_seconds(m_real), 3, rta_hud, sizeof(rta_hud));
				if (!m_split_definitions.empty() && m_split_definitions[0].has_default_time)
					srmd::FormatTime(DefaultTime(m_split_definitions[0]), 3, ref1_hud, sizeof(ref1_hud));
			}

			Msg("[srm_timer] dump tag=%s frame=%u tick=%I64u lockstep=%d adv=%d level=%s running=%d armed=%d gate=%d igt_open=%d"
				" rta_us=%I64d igt_us=%I64d map_us=%I64d rta_tick_ms=%I64u igt_tick_ms=%I64u rta_wall_us=%I64d igt_wall_us=%I64d"
				" sim_us=%I64d splits=%u spd_us=%I64d spd_dist_um=%I64d spd_calls=%u igt_hud=%s map_hud=%s rta_hud=%s ref1_hud=%s"
				" igt_raw_us=%I64d pri_hold=%d",
				(tag && *tag) ? tag : "-", Device.dwFrame, g_tas_tick,
				TASLockstepActive() ? 1 : 0, TASLockstepAdvancedThisFrame() ? 1 : 0, level_text,
				m_timer_running ? 1 : 0, m_auto_start_armed ? 1 : 0, m_game_time_gate_open ? 1 : 0, m_game_time_paused ? 0 : 1,
				to_millionths(srm_seconds(m_real)), to_millionths(srm_seconds(m_run)), to_millionths(MapTime()),
				m_real.tick_ms, m_run.tick_ms, to_millionths(m_real.wall_seconds), to_millionths(m_run.wall_seconds),
				to_millionths(m_sim_time), (u32)m_recorded_splits.size(),
				to_millionths(spd_time), to_millionths(spd_distance), spd_calls, igt_hud, map_hud, rta_hud, ref1_hud,
				to_millionths(srm_seconds(m_run_raw)), m_pri_exit_hold ? 1 : 0);
			FlushLog();
		}

		// What the drawing of the panel (srm_demo/overlay/SrmOverlayLayout.h) reads of the timer.
		struct SLivePanel
		{
			const CSpeedrunTimer&	timer;
			const SSrmClock&		rta_shown;
			bool					counting;

			SLivePanel(const CSpeedrunTimer& t, const SSrmClock& r, bool c) : timer(t), rta_shown(r), counting(c) {}

			const char* Category() const { return timer.m_category_text.c_str(); }
			u32 Count() const { return (u32)timer.m_split_definitions.size(); }
			const char* Name(u32 i) const { return timer.m_split_definitions[i].id.c_str(); }
			const char* RefText(u32 i) const { return timer.m_split_definitions[i].default_text.c_str(); }
			bool HasRef(u32 i) const { return timer.m_split_definitions[i].has_default_time; }
			double Ref(u32 i) const { return timer.DefaultTime(timer.m_split_definitions[i]); }
			u32 Done() const { return (u32)timer.m_recorded_splits.size(); }
			u32 State(u32 i) const { return timer.m_recorded_splits[i].state == eSplitSkipped ? srmd::SPS_SKIPPED : srmd::SPS_DONE; }
			bool Known(u32) const { return true; }
			double Time(u32 i) const { return timer.m_recorded_splits[i].run_time; }
			const char* TimeText(u32) const { return 0; }
			const char* DeltaText(u32, u32&) const { return 0; }
			double Rta() const { return srm_seconds(rta_shown); }
			double Igt() const { return srm_seconds(timer.m_run); }
			double Map() const { return timer.MapTime(); }
			bool Counting() const { return counting; }
			bool ShowTotal() const { return timer.m_display_total; }
			double Total() const { return timer.m_finished_run_time; }
		};

		void Render(CGameFont& font)
		{
			EnsureConfigLoaded();
			// The panel is drawn at 53-bit precision in every run, so its times and their differences (Map, split rows)
			// show the exact time (tick time included) and a long run's large values lose nothing. The scope opens after
			// the configuration is loaded, so the configuration is always parsed at the ambient precision.
			SSrmPrecise precise(true);
			// The shown RTA adds the live wall time since the last timer frame (none runs on a loading screen).
			// It is built here, at 53 bits, as the next frame's srm_credit builds the stored
			// wall time (rta.wall_seconds += stretch), so the shown value is the one the next credit makes and
			// never steps back while the timer keeps counting. The frame that fires the final split or suspends the timer
			// credits nothing (as before), so the shown RTA can drop by the live part of the last panel frame. If an armed
			// auto-start does not fire on the first timer frame after the load, the load is not credited and the panel falls back.
			// An armed auto-start is shown live only for a loading title whose first timer frame will start the run
			// (m_load_title_pending: no ready level before the load, a paused one, or a same-level load). An unpaused armed full disconnect+start load
			// (another level, or quickhardload's reload of the same level) is not credited, and quickhardload's load-gap frames are not shown live either.
			// The volatile keeps the add from moving ahead of the precision change above.
			const bool panel_counting = srm_panel_counting(m_timer_running, m_auto_start_armed, m_load_title_pending,
				g_srm_timer_suspended, m_final_split_triggered);
			SSrmClock rta_shown = m_real;
			{
				volatile double shown_wall = m_real.wall_seconds + srm_live_rta_seconds(
					panel_counting,
					m_last_qpc, CPU::QPC(), CPU::qpc_freq);
				rta_shown.wall_seconds = shown_wall;
			}

			srmd::STimerLook look;
			SRMOverlayTimerLook(look);

			CGameFont* pFontToUse = &font;
			static CGameFont* s_segoe_font = 0;
			const LPCSTR font_section = SRMOverlayTimerFontSection();
			if (font_section && *font_section && pSettings && pSettings->section_exist(font_section)) {
				if (!s_segoe_font)
					s_segoe_font = xr_new<CGameFont>(font_section, CGameFont::fsDeviceIndependent);
				if (s_segoe_font)
					pFontToUse = s_segoe_font;
			} else if (pApp && pApp->pFontSystem) {
				pFontToUse = pApp->pFontSystem;
			}

			const float old_height = pFontToUse->GetHeight();
			const float old_di = (Device.dwHeight > 0) ? (old_height / float(Device.dwHeight)) : old_height;
			const Fvector2 old_scale = g_current_font_scale;

			// The strings, the places and the flush are those of the shared drawing.
			COverlayGameFont overlay_font(*pFontToUse);
			const SLivePanel panel(*this, rta_shown, panel_counting);
			float chain_left, chain_right, chain_y;
			srmd::DrawTimerPanel(overlay_font, panel, look, chain_left, chain_right, chain_y);
			if (g_srm_demo_on) {
				// srm demo: the chain code beside the rows (F.7), after the flush, so that it is alone in its 2D group. Always at
				// size 1: the letter distance grows with the square of the size, so larger titles and rows leave the panel.
				ApplyFontScale(*pFontToUse, old_di, 1.0f);
				SRMDemoDrawChainCode(*pFontToUse, chain_left, chain_right, chain_y);	// srm demo: F.7
			}
			pFontToUse->SetHeight(old_height);
			pFontToUse->SetInterval(1.0f, 1.0f);
			g_current_font_scale = old_scale;
		}

		// The configuration for the demo player, cut to the limits of the table.
		void CopyTable(srmd::STimerTable& out)
		{
			EnsureConfigLoaded();
			ZeroMemory(&out, sizeof(out));
			strncpy_s(out.category, sizeof(out.category), m_category_text.c_str(), _TRUNCATE);
			out.count = _min((u32)m_split_definitions.size(), (u32)srmd::kOverlayMaxSplits);
			for (u32 i = 0; i < out.count; ++i) {
				const SSplitDefinition& definition = m_split_definitions[i];
				srmd::STimerSplitDef& to = out.split[i];
				strncpy_s(to.id, sizeof(to.id), definition.id.c_str(), _TRUNCATE);
				strncpy_s(to.text, sizeof(to.text), definition.default_text.c_str(), _TRUNCATE);
				to.has_ref = definition.has_default_time;
				SSrmPrecise precise;
				to.ref_s = DefaultTime(definition);
			}
		}

	private:
		void EnsureConfigLoaded()
		{
			if (!m_config_loaded)
				LoadConfig();
		}

		void LoadConfig()
		{
			m_category_text = "-";
			m_split_definitions.clear();

			string_path file_name;
			if (!resolve_timer_config_path(file_name)) {
				m_config_loaded = false;
				return;
			}

			m_config_loaded = true;

			IReader* reader = FS.r_open(file_name);
			if (!reader) {
				m_config_loaded = false;
				return;
			}

			enum EConfigSection
			{
				eSectionNone = 0,
				eSectionCategory,
				eSectionSplits,
			};

			EConfigSection current_section = eSectionNone;
			string4096 raw_line;
			while (!reader->eof()) {
				raw_line[0] = 0;
				reader->r_string(raw_line, sizeof(raw_line));

				xr_string line = raw_line;
				if (line.size() >= 3 && (u8)line[0] == 0xEF && (u8)line[1] == 0xBB && (u8)line[2] == 0xBF)
					line.erase(0, 3);

				trim_in_place(line);
				if (line.empty())
					continue;
				if (line[0] == ';')
					continue;
				if (line.size() >= 2 && line[0] == '/' && line[1] == '/')
					continue;

				if (line[0] == '[' && line[line.size() - 1] == ']') {
					xr_string section_name = line.substr(1, line.size() - 2);
					trim_in_place(section_name);
					if (!xr_strcmp(section_name.c_str(), "category_text"))
						current_section = eSectionCategory;
					else if (!xr_strcmp(section_name.c_str(), "splits_table"))
						current_section = eSectionSplits;
					else
						current_section = eSectionNone;
					continue;
				}

				xr_string left;
				xr_string right;
				if (!split_assignment_line(line, left, right))
					continue;

				if (current_section == eSectionCategory) {
					if (!xr_strcmp(left.c_str(), "text"))
						m_category_text = utf8_to_cp1251_if_needed(strip_quotes(right.c_str()));
					continue;
				}

				if (current_section != eSectionSplits)
					continue;

				SSplitDefinition definition;
				definition.id = utf8_to_cp1251_if_needed(strip_quotes(left.c_str()));
				definition.default_text = utf8_to_cp1251_if_needed(strip_quotes(right.c_str()));
				definition.has_default_time = try_parse_time_value(definition.default_text.c_str(), definition.default_time);
				definition.default_time_precise = definition.default_time;
				if (definition.has_default_time) {
					SSrmPrecise precise;
					try_parse_time_value(definition.default_text.c_str(), definition.default_time_precise);
				} else {
					definition.default_time = 0.0;
					definition.default_time_precise = 0.0;
				}
				if (!definition.id.empty())
					m_split_definitions.push_back(definition);
			}

			FS.r_close(reader);
		}

		static void ApplyFontScale(CGameFont& font, float old_di, float scale, float interval_y = 1.0f)
		{
			font.SetHeightI(old_di * scale);
			font.SetInterval(scale, interval_y);
			g_current_font_scale.set(scale, scale);
		}

		// srm_zero_qpc: the QPC at which the run's RTA is 0, for the srm demo recorder's facts only.
		void BeginRun(bool paused, u64 now_qpc, u64 srm_zero_qpc)
		{
			m_timer_running = true;
			m_game_time_paused = paused;
			m_display_total = false;
			m_final_split_triggered = false;
			m_auto_start_armed = false;
			m_finished_run_time = 0.0;
			m_real.reset();
			m_run.reset();
			m_run_raw.reset();
			{
				SSrmPrecise precise;
				srm_hr_rebase(m_hand_reload, m_run);	// inside a hand-reload span the copy follows the fresh clock
			}
			m_sim_time = 0.0;
			m_last_qpc = now_qpc;
			m_recorded_splits.clear();
			m_pri_exit_split_taken = false;	// the new run may take the Pripyat exit split
			m_srm_start_reason = m_srm_start_manual ? 1 : (paused ? 2 : 3);
			m_srm_start_manual = false;
			m_srm_zero_qpc = srm_zero_qpc;
			if (g_srm_demo_on)	SrmTimerEvent(SRM_TIMER_START);	// srm demo hook 14: start
		}

		// With srm_timer_log on, one line per hand-reload event (SpeedrunTimerMath.h):
		//   [srm_timer] hand_reload <open|dead_save|close|expire|cancel|confirm|skip> why=<why|-> frame=<n> tick=<n>
		//     igt_us=<n> [name=<save>] [live_ms=<n>] [removed_wall_us=<n> removed_tick_ms=<n>]
		// name is printed when a save name is involved, live_ms on expire, confirm and cancel why=live_timeout,
		// removed_* on a confirm.
		void LogHandReload(const SSrmHrEvent& ev, LPCSTR name, u32 live_ms, const SSrmClock* removed)
		{
			if (ev.code == SRM_HR_NONE || !read_console_bool("srm_timer_log", FALSE))
				return;
			LPCSTR why = srm_hr_why_name(ev.why);
			string512 extra;
			extra[0] = 0;
			if (name && *name) {
				string512 part;
				sprintf(part, " name=%.255s", name);
				strcat(extra, part);
			}
			const bool live_line =
				(ev.code == SRM_HR_EXPIRE) ||
				(ev.code == SRM_HR_CONFIRM) ||
				(ev.code == SRM_HR_CANCEL && ev.why == SRM_HR_WHY_LIVE_TIMEOUT);
			if (live_line) {
				string64 part;
				sprintf(part, " live_ms=%u", live_ms);
				strcat(extra, part);
			}
			if (removed) {
				string128 part;
				sprintf(part, " removed_wall_us=%I64d removed_tick_ms=%I64u",
					to_millionths(removed->wall_seconds), removed->tick_ms);
				strcat(extra, part);
			}
			Msg("[srm_timer] hand_reload %s why=%s frame=%u tick=%I64u igt_us=%I64d%s",
				srm_hr_event_name(ev.code), (why && *why) ? why : "-", Device.dwFrame, g_tas_tick,
				to_millionths(srm_seconds(m_run)), extra);
			FlushLog();
		}

		// The Pripyat exit hold line of srm_timer_log: one per latch change. igt_us is the clock after this frame's credit.
		void LogPriExitHold(ESrmPriExitHoldEvent ev, const STimerSnapshot& snap)
		{
			if (!read_console_bool("srm_timer_log", FALSE))
				return;
			if (ev == eSrmPriExitOn)
				Msg("[srm_timer] pri_exit_hold on=1 why=%s frame=%u tick=%I64u igt_us=%I64d x_mm=%d y_mm=%d z_mm=%d",
					srm_pri_exit_event_why(ev), Device.dwFrame, g_tas_tick, to_millionths(srm_seconds(m_run)),
					snap.pri_x_mm, snap.pri_y_mm, snap.pri_z_mm);
			else
				Msg("[srm_timer] pri_exit_hold on=0 why=%s frame=%u tick=%I64u igt_us=%I64d",
					srm_pri_exit_event_why(ev), Device.dwFrame, g_tas_tick, to_millionths(srm_seconds(m_run)));
			FlushLog();
		}

		// A load hook ends the hold at once (level_new, quick_load).
		void PriExitHoldDrop(LPCSTR why)
		{
			if (!m_pri_exit_hold)
				return;
			m_pri_exit_hold = false;
			if (!read_console_bool("srm_timer_log", FALSE))
				return;
			Msg("[srm_timer] pri_exit_hold on=0 why=%s frame=%u tick=%I64u igt_us=%I64d",
				why, Device.dwFrame, g_tas_tick, to_millionths(srm_seconds(m_run)));
			FlushLog();
		}

		// With srm_timer_log on (off by default, not saved), one line when a run begins.
		void LogBegin(LPCSTR why)
		{
			if (!read_console_bool("srm_timer_log", FALSE))
				return;
			Msg("[srm_timer] begin frame=%u tick=%I64u igt_paused=%d why=%s",
				Device.dwFrame, g_tas_tick, m_game_time_paused ? 1 : 0, why);
			FlushLog();
		}

		bool CanManualStart() const
		{
			return !!(g_pGameLevel && g_pGameLevel->bReady && !g_srm_frame_host);	// the level of an srm demo is no run
		}

		bool IsLoadScreenActive() const
		{
			return m_last_load_screen_frame != u32(-1) && Device.dwFrame >= m_last_load_screen_frame && (Device.dwFrame - m_last_load_screen_frame) <= 2;
		}

		STimerSnapshot CaptureSnapshot() const
		{
			STimerSnapshot snapshot;
			snapshot.loading = !!(g_pGameLevel && g_pGameLevel->bReady);
			snapshot.main_menu_active = !!(g_pGamePersistent && g_pGamePersistent->m_pMainMenu && g_pGamePersistent->m_pMainMenu->IsActive());
			snapshot.prompt = !!GetSRMChangeLevelPromptActive();
			snapshot.change_level_transition_serial = GetSRMChangeLevelTransitionSerial();
			snapshot.is_paused = !!Device.Paused();
			snapshot.sync = Device.fTimeDelta;
			snapshot.global_timer = Device.fTimeGlobal;
			snapshot.load_screen_active = IsLoadScreenActive();
			snapshot.level_name = snapshot.loading ? g_pGameLevel->name().c_str() : "";

			// The actor as the position overlay finds it (Speedometer.cpp get_actor): its feet position against the Pripyat exit cube.
			snapshot.pri_exit_box = false;
			snapshot.pri_x_mm = snapshot.pri_y_mm = snapshot.pri_z_mm = 0;
			if (snapshot.loading) {
				CObject* actor = g_pGameLevel->CurrentEntity();
				if (!(actor && actor->CLS_ID == CLSID_OBJECT_ACTOR)) {
					actor = g_pGameLevel->CurrentViewEntity();
					if (!(actor && actor->CLS_ID == CLSID_OBJECT_ACTOR))
						actor = 0;
				}
				if (actor) {
					const Fvector& pos = actor->Position();
					snapshot.pri_exit_box = srm_pri_exit_box_contains(pos.x, pos.y, pos.z);
					{
						SSrmPrecise precise;
						snapshot.pri_x_mm = (int)floor(double(pos.x) * 1000.0 + 0.5);
						snapshot.pri_y_mm = (int)floor(double(pos.y) * 1000.0 + 0.5);
						snapshot.pri_z_mm = (int)floor(double(pos.z) * 1000.0 + 0.5);
					}
				}
			}

			LPCSTR active_tutorial = g_pGamePersistent ? g_pGamePersistent->GetActiveTutorialName() : 0;
			snapshot.final_sequence = is_final_tutorial_name(active_tutorial);
			return snapshot;
		}

		void AppendSplitResult(ESplitState state)
		{
			m_recorded_splits.push_back(SSplitResult(state, srm_seconds(m_run)));
			if (read_console_bool("srm_timer_log", FALSE)) {
				Msg("[srm_timer] split frame=%u tick=%I64u n=%u igt_us=%I64d",
					Device.dwFrame, g_tas_tick, (u32)m_recorded_splits.size(), to_millionths(srm_seconds(m_run)));
				FlushLog();
			}
			HandReloadCancel();	// a split, a skip or the final split inside a hand-reload span drops it
			if (g_srm_demo_on)	SrmTimerEvent(state == eSplitSkipped ? SRM_TIMER_SKIP : SRM_TIMER_SPLIT);	// srm demo hook 14: split
		}

		// The timer as the srm demo recorder sees it (SSrmTimerFacts, design 2026-12-14-srm-demos D.5): the clocks as
		// QPC ticks, converted at 53 bits like every other clock computation here.
		static u64 SrmTicks(double seconds)
		{
			if (!(seconds > 0.0) || !CPU::qpc_freq)
				return 0;
			SSrmPrecise precise;
			volatile double s = seconds;	// read after the precision is set
			volatile double f = double(CPU::qpc_freq);
			volatile double t = floor(s * f + 0.5);
			return (u64)t;
		}

	public:
		void GetFacts(SSrmTimerFacts& out)
		{
			// A take that starts at SRMDemoStartup reads the facts before the first frame loads the configuration:
			// its HEAD would say split_count 0 and the TIMER records after it the real count.
			EnsureConfigLoaded();
			ZeroMemory(&out, sizeof(out));
			out.state = (m_auto_start_armed && !m_timer_running && !m_final_split_triggered ? 1u : 0u) |
				(m_timer_running ? 2u : 0u) | (m_final_split_triggered ? 4u : 0u) | (g_srm_timer_suspended ? 8u : 0u);
			out.rta_ticks = SrmTicks(srm_seconds(m_real));
			out.igt_ticks = SrmTicks(srm_seconds(m_run));
			out.map_ticks = SrmTicks(MapTime());
			out.zero_qpc = m_srm_zero_qpc;
			out.split_index = m_recorded_splits.empty() ? -1 : s32(m_recorded_splits.size()) - 1;
			out.split_count = (u32)m_split_definitions.size();
			if (out.split_index >= 0 && u32(out.split_index) < m_split_definitions.size())
				strncpy_s(out.split_name, sizeof(out.split_name), m_split_definitions[out.split_index].id.c_str(), _TRUNCATE);
			int stutter_threshold_ms = read_console_int("srm_timer_stutter_threshold_ms", 0);
			if (stutter_threshold_ms > 0 && stutter_threshold_ms < 35) stutter_threshold_ms = 0;
			out.stutter_threshold_ms = stutter_threshold_ms > 0 ? u32(stutter_threshold_ms) : 0;
			out.start_reason = m_srm_start_reason;
		}

		// srm demo hook 14: a TIMER event with the facts as they are now. Called only while the recorder lives.
		void SrmTimerEvent(u32 kind)
		{
			SSrmTimerFacts facts;
			GetFacts(facts);
			SRMDemoOnTimer(kind, facts);
		}

	private:

		// The reference time of a split: the 53-bit parse (the display always runs at 53 bits, see Render).
		double DefaultTime(const SSplitDefinition& definition) const
		{
			return definition.default_time_precise;
		}

		double MapTime() const
		{
			if (m_recorded_splits.empty())
				return srm_seconds(m_run);
			return srm_difference(srm_seconds(m_run), m_recorded_splits.back().run_time, true);
		}

	private:
		bool				m_config_loaded;
		xr_string			m_category_text;
		xr_vector<SSplitDefinition> m_split_definitions;
		xr_vector<SSplitResult>	m_recorded_splits;
		float				m_sync_lower_bound;
		float				m_sync_upper_bound;
		bool				m_timer_running;
		bool				m_game_time_paused;
		bool				m_display_total;
		bool				m_final_split_triggered;
		bool				m_auto_start_armed;
		double				m_finished_run_time;
		SSrmClock			m_real;				// RTA: raw wall clock in every mode (tick_ms stays 0)
		SSrmClock			m_run;				// IGT
		SSrmClock			m_run_raw;			// IGT credited exactly as m_run but never discounted by a hand reload (the dump's igt_raw_us)
		SSrmHandReload		m_hand_reload;		// the hand-reload window and span (SpeedrunTimerMath.h, srm_hr_*)
		double				m_sim_time;			// the sum of Device.fTimeDelta while a run is going (read by the dump)
		u32				m_prev_tick_ms;		// the tick length when the previous timer frame advanced a lockstep tick, else 0
		bool				m_prev_lockstep;	// the previous timer frame ran in lockstep
		bool				m_load_title_pending;	// a loading title was shown since the last timer frame and the first timer frame after it will auto-start (NotifyLoading only; NotifyLoadGap leaves it alone): the panel shows an armed auto-start live only then
		bool				m_load_gap_pending;	// the stretch that ends on the next timer frame holds a load (a loading title, or a quickhardload frame): it is not credited
		u64				m_last_qpc;
		u32				m_last_load_screen_frame;
		u32				m_last_consumed_transition_serial;
		STimerSnapshot		m_previous_snapshot;
		bool				m_has_previous_snapshot;
		bool				m_game_time_gate_open;
		bool				m_pri_exit_hold;	// the Pripyat exit hold latch (SpeedrunTimerMath.h, srm_pri_exit_hold_step): IGT stopped until the next load or level change
		bool				m_pri_exit_split_taken;	// the Pripyat exit split was recorded in this stay on Pripyat (cleared by a ready other level, a reset or a new run)
		// The srm demo recorder's timer facts (design 2026-12-14-srm-demos, D.5): how the run started and its zero.
		bool				m_srm_start_manual;	// the next BeginRun is a manual start
		u32					m_srm_start_reason;	// 0 none, 1 manual, 2 auto paused, 3 auto
		u64					m_srm_zero_qpc;		// QPC at which the run's RTA is 0: the timer frame (or reset) before an automatic start, a manual start itself; 0 without a run
	};

	CSpeedrunTimer& speedrun_timer()
	{
		static CSpeedrunTimer instance;
		return instance;
	}
}

void SpeedrunTimerCopyTable(srmd::STimerTable& out)
{
	speedrun_timer().CopyTable(out);
}

BOOL SpeedrunTimerEnabled()
{
	return read_console_bool("srm_timer", TRUE);
}

void SpeedrunTimerOnFrame()
{
	speedrun_timer().OnFrame();
}

void SpeedrunTimerRender(CGameFont& font)
{
	if (!SpeedrunTimerEnabled())
		return;

	speedrun_timer().Render(font);
}

void SpeedrunTimerReset()
{
	SSrmTimerFacts srm_facts = SSrmTimerFacts();	// srm demo hook 14: the facts from before the reset
	if (g_srm_demo_on)	SpeedrunTimerGetFacts(srm_facts);	// srm demo hook 14: before the reset
	speedrun_timer().ResetState();
	if (g_srm_demo_on)	SRMDemoOnTimer(SRM_TIMER_RESET, srm_facts);	// srm demo hook 14: reset
}

void SpeedrunTimerStartSplit()
{
	speedrun_timer().StartSplit();
}

void SpeedrunTimerSkip()
{
	speedrun_timer().SkipSplit();
}

void SpeedrunTimerUndo()
{
	speedrun_timer().UndoSplit();
}

void SpeedrunTimerReloadConfig()
{
	SSrmTimerFacts srm_facts = SSrmTimerFacts();	// srm demo hook 14: the facts from before the reload
	if (g_srm_demo_on)	SpeedrunTimerGetFacts(srm_facts);	// srm demo hook 14: before the reload
	speedrun_timer().ReloadConfig();
	if (g_srm_demo_on)	SRMDemoOnTimer(SRM_TIMER_RELOAD_CONFIG, srm_facts);	// srm demo hook 14: configuration reload
}

void SpeedrunTimerNotifyLoading()
{
	speedrun_timer().NotifyLoading();
}

void SpeedrunTimerNotifyLoadGap()
{
	speedrun_timer().NotifyLoadGap();
}

void SpeedrunTimerSetSuspended(BOOL suspended)
{
	g_srm_timer_suspended = !!suspended;
	if (suspended)
		speedrun_timer().HandReloadCancel();
}

void SpeedrunTimerHandReloadLevelNew()
{
	speedrun_timer().HandReloadLevelNew();
}

void SpeedrunTimerHandReloadSchedulerPoint(BOOL actor_present)
{
	speedrun_timer().HandReloadSchedulerPoint(!!actor_present);
}

void SpeedrunTimerHandReloadSaveWritten(LPCSTR file_name, BOOL actor_present)
{
	speedrun_timer().HandReloadSaveWritten(file_name, !!actor_present);
}

void SpeedrunTimerHandReloadQuickLoad(LPCSTR save_name)
{
	speedrun_timer().HandReloadQuickLoad(save_name);
}

void SpeedrunTimerHandReloadCancel()
{
	speedrun_timer().HandReloadCancel();
}

BOOL SpeedrunTimerGameTimeGateOpen()
{
	return speedrun_timer().GameTimeGateOpen() ? TRUE : FALSE;
}

void SpeedrunTimerDump(LPCSTR tag)
{
	speedrun_timer().Dump(tag);
}

// The facts of the srm demo recorder (SRMDemo.h, design 2026-12-14-srm-demos D.5).
void SpeedrunTimerGetFacts(SSrmTimerFacts& out)
{
	speedrun_timer().GetFacts(out);
}

BOOL GetSRMChangeLevelPromptActive()
{
	return g_srm_change_level_prompt_active || g_srm_change_level_transition_pending;
}

u32 GetSRMChangeLevelTransitionSerial()
{
	return g_srm_change_level_transition_serial;
}

void SetSRMChangeLevelPromptActive(BOOL active)
{
	g_srm_change_level_prompt_active = active;
}

void SetSRMChangeLevelTransitionPending(BOOL pending)
{
	if (pending && !g_srm_change_level_transition_pending)
		++g_srm_change_level_transition_serial;
	g_srm_change_level_transition_pending = pending;
}

