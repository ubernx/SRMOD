// Definitions of core/TasEdHorizon.h. The includer includes xr_3da/TASScriptGrammar.h first.

#include <string>
#include "TasEdHorizon.h"

namespace tased {

namespace horizon_detail {

// The first word of a console text, lower case: the grammar's one rule for the name of a console
// cell (tasg::ConsoleCommandName), which the replayer's session filter uses as well.
inline std::string command_name(const std::string& command)
{
	std::string name = tasg::ConsoleCommandName(command);
	for (std::string::size_type i = 0; i < name.size(); ++i)
		if (name[i] >= 'A' && name[i] <= 'Z') name[i] = (char)(name[i] - 'A' + 'a');
	return name;
}

inline bool starts_with(const std::string& text, const char* prefix)
{
	return text.compare(0, std::string(prefix).size(), prefix) == 0;
}

// The keyword of a cell the frozen world stops at, or 0 when it can run there. No pulse is here: a frozen run
// goes on past every pulse, and FrozenPulseRule (below) decides per pulse whether the replayer dispatches it
// (design 2026-11-25-tas-pulses-keep-prediction, 2). What stays is the wait for a loading stage, which is not a pulse.
// The holds of fire and zoom, press and release, run (design 2026-11-27-tas-fire-zoom-prediction, 2): the frozen world
// runs the game's own code of the actor and its items, and leaves out with a notice only what reaches outside them
// (the bullet, a launcher's round, the thrown object, and the automatic reload unless tas_editor_predict_reload runs it:
// design 2026-12-05-tas-reload-prediction, R3). timeaccel and timedeccel change only the
// game-time factor in 1.0000, which the frozen world simulates (the checkpoint holds the ALife time anchor, TasEdSavestateWorld.cpp). cursorX and
// cursorY only place the UI cursor, which a frozen run leaves alone (TASReplayer.cpp set_cursor_axis).
inline const char* frozen_stop_keyword(int opcode)
{
	switch (opcode) {
	case tasg::opWaitLoadingStage: return "loadingStage";
	default: return 0;
	}
}

inline const char* live_stop_keyword(int opcode)
{
	switch (opcode) {
	case tasg::opTriggerQuicksave: return "quicksave";
	case tasg::opTriggerQuickload: return "quickload";
	case tasg::opTriggerEscape: return "escape";
	default: return 0;
	}
}

}

// The decision of design 3, rows in order; the first matching row decides: 1 the menu mirror, 2 the change-level box
// and escape, 2a the loot window mirror (design 2026-12-01-tas-corpse-use-prediction, 3), 3 the script's pause, 4 a
// holder, 5 unpaused on foot (a use that opens a corpse's loot window opens the loot mirror there).
EFrozenPulse FrozenPulseRule(int opcode, const SFrozenPulseContext& ctx)
{
	if (opcode < tasg::opTriggerInventory || opcode > tasg::opTriggerMouse2Click) return eFrozenPulseRun;
	const bool escape = opcode == tasg::opTriggerEscape;
	// Row 1: the menu mirror is open; escape closes it, everything else is taken by the menu.
	if (ctx.menu_open) return escape ? eFrozenPulseMenuClose : eFrozenPulseSwallow;
	// Row 2: the change-level box waits; live, Esc answers it. Unreachable today (the answer comes at the frame top).
	if (ctx.box_pending && escape) return eFrozenPulseUnvouch;
	// Row 2a: the loot window mirror is open (design 2026-12-01-tas-corpse-use-prediction, 3). Before row 3: live, the
	// UI eats the keys while the window is the main input receiver, before CLevel::IR_OnKeyboardPress looks at
	// Device.Paused(); paused, the window does not act on them (CUIDialogWnd::IR_process). Escape closes it, paused or
	// not (no main menu). Use is dispatched: the level's loot gate closes the mirror on its press unless the game is
	// paused (Level_input.cpp), and its release reaches the actor as live. quicksave saves; quickload loads live; drop
	// acts on its release, which can land after the close (as row 3). pause, timeaccel and timedeccel act in the
	// first switch of CLevel::IR_OnKeyboardPress, before the UI. The clicks are the window's (LootClick); every other
	// key is eaten by the window.
	if (ctx.loot_open) {
		switch (opcode) {
		case tasg::opTriggerEscape: return eFrozenPulseLootClose;
		case tasg::opTriggerUse: return eFrozenPulseRun;
		case tasg::opTriggerQuicksave: return eFrozenPulseNoEffect;
		case tasg::opTriggerQuickload:
		case tasg::opTriggerDrop: return eFrozenPulseUnvouch;
		case tasg::opTriggerPause: case tasg::opTriggerTimeAccel: case tasg::opTriggerTimeDecel: return eFrozenPulseRun;
		case tasg::opTriggerMouse1Click: case tasg::opTriggerMouse2Click: return eFrozenPulseLootClick;
		default: return eFrozenPulseSwallow;
		}
	}
	// Row 3: the script's pause. The paused level drops every key outside the first switch of CLevel::IR_OnKeyboardPress.
	if (ctx.paused) {
		switch (opcode) {
		case tasg::opTriggerEscape: return eFrozenPulseMenuOpen;
		case tasg::opTriggerQuicksave: return eFrozenPulseNoEffect;
		case tasg::opTriggerQuickload:
		case tasg::opTriggerDrop: return eFrozenPulseUnvouch;   // drop acts on its release, which can land after the unpause
		default: return eFrozenPulseRun;
		}
	}
	// Row 4: the actor drives a vehicle or a mounted weapon: a slot switch is not the actor's own.
	if (ctx.holder) {
		switch (opcode) {
		case tasg::opTriggerKnife: case tasg::opTriggerPistol: case tasg::opTriggerRifle:
		case tasg::opTriggerNade: case tasg::opTriggerBinoc: case tasg::opTriggerBolt: return eFrozenPulseUnvouch;
		default: break;
		}
	}
	// Row 5: unpaused, on foot. firemode runs (design 2026-11-27-tas-fire-zoom-prediction, 2): the shots after it run in
	// the frozen world, and the mode decides how many there are and the recoil they write into the camera.
	// The grenade slot's key with the spent grenade in that slot has no effect: live, the slot is empty after the last
	// grenade's throw, and CInventory::Activate of an empty slot returns at once, both with empty hands and with
	// another item in hand; the frozen world keeps the spent object there, which the key would show again
	// (design 2026-11-27-tas-fire-zoom-prediction, 3.3). Row 3 (paused) and row 4 (holder) come first, as live.
	switch (opcode) {
	case tasg::opTriggerEscape: return eFrozenPulseMenuOpen;
	case tasg::opTriggerQuicksave: return eFrozenPulseNoEffect;
	case tasg::opTriggerNade: return ctx.grenade_spent ? eFrozenPulseNoEffect : eFrozenPulseRun;
	// A use that opens the loot window of a corpse opens the loot mirror (design 2026-12-01-tas-corpse-use-prediction,
	// 3); any other use stays unvouched.
	case tasg::opTriggerUse: return ctx.loot_target ? eFrozenPulseLootOpen : eFrozenPulseUnvouch;
	// With drops (tas_editor_predict_drops, design 2026-12-05-tas-drop-prediction, D2) the drop runs: the actor's release
	// drops its active item through the game's own chain, so the inventory and the weight after it are the live ones;
	// where the item lands is not predicted. Rows 2a and 3 keep it unvouched.
	case tasg::opTriggerDrop: return ctx.drops ? eFrozenPulseRun : eFrozenPulseUnvouch;
	// With reloads (tas_editor_predict_reload, design 2026-12-05-tas-reload-prediction, R2) the reload runs: the weapon's
	// own reload moves the rounds and drops an emptied box through the drop chain, as live; the engine refuses, with a
	// notice, the reloads it does not predict (launchers, rockets, tri-state, an unload into a new box). Rows 2a and 3
	// keep it as before; ammotype stays unvouched (but with a grenade in hand, below).
	case tasg::opTriggerReload: return ctx.reload ? eFrozenPulseRun : eFrozenPulseUnvouch;
	// With eats (tas_editor_predict_eat, design 2026-12-07-tas-eat-prediction, M2) medkit and bandage run: the actor eats
	// the first such item through the game's own chain (CInventory::Eat), as live; without one nothing happens, as live.
	// Rows 2a and 3 keep them as before.
	case tasg::opTriggerMedkit: case tasg::opTriggerBandage: return ctx.eat ? eFrozenPulseRun : eFrozenPulseUnvouch;
	// With a grenade in hand and grenades predicted (tas_editor_predict_grenades, design 2026-12-08-tas-grenade-prediction,
	// N2) the ammo type key runs: CGrenade::Action(kWPN_NEXT) moves the grenade in hand to the ruck and slots the first
	// grenade of another section, as live (without one nothing happens, as live). With any other item in hand, or none,
	// it stays unvouched (a firearm's ammo type change is not predicted). Rows 2a and 3 keep it as before.
	case tasg::opTriggerAmmoType: return ctx.nade_type ? eFrozenPulseRun : eFrozenPulseUnvouch;
	case tasg::opTriggerInventory:
	case tasg::opTriggerLauncher:
	case tasg::opTriggerMouse1Click: case tasg::opTriggerMouse2Click: case tasg::opTriggerQuickload: return eFrozenPulseUnvouch;
	default: return eFrozenPulseRun;   // jump, sprint, timeaccel, timedeccel, the slots, pause, firemode
	}
}

unsigned PausedStallFrames(int stall_seconds, unsigned tick_ms)
{
	const unsigned ms = tick_ms ? tick_ms : 10u;
	return (stall_seconds > 0 ? (unsigned)stall_seconds : 0u) * 1000u / ms;
}

bool LiveFinishedInPause(int live_finish, size_t live_samples)
{
	return live_finish >= 0 && (size_t)live_finish + 1 >= live_samples;
}

ELivePausedEnd LivePausedEnd(bool finished, bool at_break, unsigned paused_frames, unsigned stall_frames)
{
	if (finished)
		return eLivePausedScriptEnds;
	if (at_break)
		return eLivePausedBreak;
	if (paused_frames >= stall_frames)
		return eLivePausedStall;
	return eLivePausedGoesOn;
}

// tas_ignore_item_collision (exact name) is run like tas_strafebot*, and the prediction goes on past it. With
// tas_editor_predict_drops 1 the frozen world drops the actor's items as live (design 2026-12-05-tas-drop-prediction):
// the switch decides at each drop's reject whether the drop is vouched (1: live, the item cannot touch the actor) or
// raises the "fall" notice (0); the dropped item itself is parked and touches nothing in the prediction. With
// tas_editor_predict_drops 0 a drop is "not predicted" and unvouches the path from its tick, and the switch changes
// nothing there. The replayer records it at the program's start and puts it back at the stop (spec A7).
// tas_ghost_bullets (exact name, design 2026-12-10-tas-ghost-bullets, D6) is run the same way: the frozen world flies no
// bullet, so the switch cannot change a prediction; it is in the A7 record and the savestate too.
bool IsHarmlessConsole(const std::string& command)
{
	const std::string name = horizon_detail::command_name(command);
	return horizon_detail::starts_with(name, "tas_strafebot") || horizon_detail::starts_with(name, "tas_trace")
		|| name == "+trail" || name == "-trail" || horizon_detail::starts_with(name, "tas_cgaz") || horizon_detail::starts_with(name, "tas_highlight")
		|| horizon_detail::starts_with(name, "hud_") || horizon_detail::starts_with(name, "srm_")
		|| name == "tas_ignore_item_collision" || name == "tas_ghost_bullets";
}

bool IsLiveStopConsole(const std::string& command)
{
	const std::string name = horizon_detail::command_name(command);
	return name == "save" || name == "load" || name == "start" || name == "disconnect" || name == "quit" || name == "main_menu"
		|| horizon_detail::starts_with(name, "tas_replayer") || horizon_detail::starts_with(name, "tas_editor")
		|| horizon_detail::starts_with(name, "tas_lockstep") || name == "quickhardload";
}

// The holds of fire and zoom stop no run: the frozen world runs both, the release as well as the press.
int FirstStopCell(const tasg::SProgram& program, bool live, std::string& out_reason, size_t from)
{
	out_reason.clear();
	for (size_t i = from; i < program.cells.size(); ++i) {
		const tasg::SCell& cell = program.cells[i];
		if (cell.opcode == tasg::opConsoleCommand) {
			const int index = (int)cell.value;
			const std::string text = index >= 0 && index < (int)program.console_commands.size() ? program.console_commands[index] : std::string();
			const bool stop = live ? IsLiveStopConsole(text) : !IsHarmlessConsole(text);
			if (stop) {
				out_reason = "console: " + text;
				return (int)i;
			}
			continue;
		}
		const char* keyword = live ? horizon_detail::live_stop_keyword(cell.opcode) : horizon_detail::frozen_stop_keyword(cell.opcode);
		if (keyword) {
			out_reason = keyword;
			return (int)i;
		}
	}
	return -1;
}

}
