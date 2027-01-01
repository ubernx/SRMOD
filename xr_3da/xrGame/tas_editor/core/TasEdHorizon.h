#pragma once

// The items a frozen-world run cannot execute truthfully and the console commands a live run must
// not execute (spec 7.6, amendments F14, R4, R8, W17). The session sets the replayer's break cell from
// FirstStopCell, so a run stops before such an item. No pulse ends a frozen run any more (design
// 2026-11-25-tas-pulses-keep-prediction, 2): FrozenPulseRule says what the session does with each pulse the
// replayer is about to dispatch. The stop items of a frozen run are the wait for a loading stage and the console
// commands that are not harmless. The holds of fire and zoom run since design 2026-11-27-tas-fire-zoom-prediction (2):
// the frozen world runs the game's own weapon code and leaves out only what reaches outside the actor and its own
// items (a bullet, a reload, a launcher, a thrown object), each with a notice. Definitions are in TasEdHorizon.inl; the
// program type is the one of xr_3da/TASScriptGrammar.h, which the includer includes first.
// PausedStallFrames, LiveFinishedInPause and LivePausedEnd decide how a run in the script's pause ends
// (design 2026-11-25-tas-pulses-keep-prediction, 4 and 10).

#include <string>

namespace tased {

// What the session does with a pulse cell of a frozen run (design 3). Run: the replayer dispatches it. Swallow: left out,
// nothing raised (the live menu takes the key). NoEffect: left out, a point notice, the path stays vouched. Unvouch: left
// out, an unvouching notice. MenuOpen and MenuClose: the main-menu mirror opens or closes (design 5). LootOpen and
// LootClose: the loot window mirror opens or closes, left out without a notice; LootClick: a click the loot window
// takes, left out, with a notice when the corpse still holds items (design 2026-12-01-tas-corpse-use-prediction, 3, 6).
enum EFrozenPulse { eFrozenPulseRun = 0, eFrozenPulseSwallow, eFrozenPulseNoEffect, eFrozenPulseUnvouch, eFrozenPulseMenuOpen, eFrozenPulseMenuClose,
	eFrozenPulseLootOpen, eFrozenPulseLootClose, eFrozenPulseLootClick };
// menu_open: the menu mirror is open; box_pending: the change-level box mirror waits; paused: the script's pause;
// holder: the actor drives a vehicle or a mounted weapon; grenade_spent: the grenade slot holds the spent last
// grenade the frozen world keeps there after its own hide used it up (live's slot is empty: design 2026-11-27-tas-fire-zoom-prediction, 3.3).
// loot_open: the loot window mirror is open; loot_target: a use now would open the loot window of a corpse
// (CActor::TasUseLootsCorpse; design 2026-12-01-tas-corpse-use-prediction, 2). drops: the frozen world runs the actor's
// drops as live (TasFrozenDropsActive, tas_editor_predict_drops; design 2026-12-05-tas-drop-prediction, D2). reload: the
// frozen world runs the actor's weapon reloads as live (TasFrozenReloadActive, tas_editor_predict_reload; design
// 2026-12-05-tas-reload-prediction, R2). eat: the frozen world runs the actor's medkit and bandage as live (TasFrozenEatActive,
// tas_editor_predict_eat; design 2026-12-07-tas-eat-prediction, M2). nade_type: the frozen world predicts grenades
// (TasFrozenGrenadesActive, tas_editor_predict_grenades) and the actor holds a grenade (its active item is a CGrenade): the
// ammo type key then runs the game's own grenade type switch (design 2026-12-08-tas-grenade-prediction, N2). Fields are appended at the end, so that an aggregate initialisation with fewer
// values leaves the new ones false.
struct SFrozenPulseContext { bool menu_open; bool box_pending; bool paused; bool holder; bool grenade_spent; bool loot_open; bool loot_target; bool drops; bool reload; bool eat; bool nade_type; };
EFrozenPulse FrozenPulseRule(int opcode, const SFrozenPulseContext& ctx);   // opcodes outside the trigger range (100 to 124) run

// A run in the script's pause ends after as many paused frames in a row as there are ticks in tas_editor_stall_seconds
// (design 2026-11-25-tas-pulses-keep-prediction, 4 and 10); a tick length of 0 counts as 10 ms.
unsigned PausedStallFrames(int stall_seconds, unsigned tick_ms);
// OnProgramStopped points a live run's finish at its next sample: true for a finish on the last sample's tick or on a
// paused frame after it (design 10). -1: the program has not finished.
bool LiveFinishedInPause(int live_finish, size_t live_samples);
// How a paused frame of a live run ends it (design 10), in this order: the program finished (LiveFinishedInPause), the
// program stands at its break cell, the stall. GoesOn: the run goes on.
enum ELivePausedEnd { eLivePausedGoesOn = 0, eLivePausedScriptEnds, eLivePausedBreak, eLivePausedStall };
ELivePausedEnd LivePausedEnd(bool finished, bool at_break, unsigned paused_frames, unsigned stall_frames);

bool IsHarmlessConsole(const std::string& command);     // tas_strafebot*, tas_trace*, +trail, -trail, tas_cgaz*, tas_highlight*, hud_*, srm_*, tas_ignore_item_collision, tas_ghost_bullets (exact)  (command name compared, lower case)
bool IsLiveStopConsole(const std::string& command);     // save, load, start, disconnect, quit, main_menu, tas_replayer*, tas_editor*, tas_lockstep*
int  FirstStopCell(const tasg::SProgram& program, bool live, std::string& out_reason, size_t from = 0);   // -1 when none; reason is the keyword or "console: <text>"; from: the first cell looked at (an advanced world: the cell its epoch stands at)

}
