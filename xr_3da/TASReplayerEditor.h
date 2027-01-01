#ifndef XR_3DA_TAS_REPLAYER_EDITOR_H_INCLUDED
#define XR_3DA_TAS_REPLAYER_EDITOR_H_INCLUDED
#pragma once

// The replayer's interface for the in-game TAS editor (spec 8.2, 8.4, amendments R1, R3 to R5, K7, K9).
// Everything here runs on the main thread. Data crosses the module boundary as plain structs and caller
// buffers. Not to be included from a header of xrGame's precompiled-header chain.

#include "TASScriptGrammar.h"
#include "TASTrace.h"

typedef int TASProgramId;						// > 0; 0 means none
const TASProgramId TAS_PROGRAM_NOTHING = -1;	// observer answer: start nothing

// Programs. A program is compiled from the bytes of a whole script file, exactly as a reload would compile that
// file; run() resolves against the library as it is at the call.
ENGINE_API TASProgramId	TASEdCompileText(LPCSTR file_bytes, u32 size, LPCSTR owner_name);	// 0 when the text is not an accepted script
ENGINE_API void			TASEdReleaseProgram(TASProgramId id);
ENGINE_API u32			TASEdProgramCellCount(TASProgramId id);
ENGINE_API BOOL			TASEdProgramCell(TASProgramId id, u32 index, int& opcode, float& value, int& token);
ENGINE_API u32			TASEdProgramZoneCount(TASProgramId id);
ENGINE_API BOOL			TASEdProgramZone(TASProgramId id, u32 index, tasg::SZone& out);
ENGINE_API u32			TASEdProgramConsoleCount(TASProgramId id);
ENGINE_API LPCSTR		TASEdProgramConsole(TASProgramId id, u32 index);					// valid until the program is released
ENGINE_API int			TASEdFirstDifferentCell(TASProgramId a, TASProgramId b);			// tasg::FirstDifferentCell
ENGINE_API BOOL			TASEdZoneContains(const tasg::SZone& zone, const float position[3]);	// the replayer's own test, computed in the engine

// Running. The session must be active for these.
ENGINE_API void TASEdSetSessionActive(BOOL active);
ENGINE_API BOOL TASEdSessionActive();
ENGINE_API LPCSTR TASEdStopReason();				// the reason of the replayer's own last stop (a lift token that cannot go on,
														// ruling S-62); empty for any other stop; cleared when a program starts
ENGINE_API BOOL TASEdLiftOn();					// the replayer's lift watch holds a lift on (design 2026-12-04-tas-elevator-optimizations,
														// 9): a running program whose last watched tick was a lift step or kept one going
ENGINE_API void TASEdArmStart(TASProgramId id);			// started on the next TASReplayerOnFrame at the autostart position, before that frame's tick dispatch
ENGINE_API void TASEdSwapProgram(TASProgramId id);		// replaces cells, zones and console strings of the running program; execution state is kept
														// and not checked against the new program: an ip past its end finishes the program, and a
														// pending zone wait whose zone index no longer exists never resolves
ENGINE_API void TASEdSetBreakCell(u32 cell_index);		// execution stops before this cell runs and stays there; u32(-1) clears
ENGINE_API BOOL TASEdAtBreakCell();						// the program stands at its break cell with no wait pending (a paused frame reaches it too)
ENGINE_API void TASEdRefreshLibrary();					// rebuilds the library and its compile cache; does not stop a program, does not touch a pending autostart
ENGINE_API BOOL TASEdAutostartPending();				// a load armed an autostart decision that has not been taken yet (plan 2026-11-27-tas-level-reload-types, 3)

// The script library (spec 8.3, 8.6, amendments R1, R2). Root 0 is the physical folder of $game_config$, root 1
// $app_data_root$\tas_scripts\. Every call hands out copies; when no library is loaded yet, the first call loads it
// without stopping anything (a pending autostart is kept). Indices are in collection order and valid until the next
// reload. Fixed-size fields cut longer texts (level_name and level_key at 63 characters, reason at 159).
struct STASEdScriptInfo {
	char key[72];            // name key: path relative to its root, lower case, backslashes, no extension; at most 64 characters
	char path[520];          // absolute path of the file in use
	int  root;               // 0 config folder, 1 application data
	int  type;               // tasg::EScriptType
	char level_name[64];     // as written in the file
	char level_key[64];
	BOOL has_start_zone; tasg::SZone start_zone;
	BOOL autostart;          // [script_stats] autostart = on|off (also 1|0, true|false), default on
	BOOL writable;           // the file can be opened for writing
	BOOL overrides;          // an application-data file that replaces a config file of the same key
	int  reload;             // tasg::EScriptReload of a level script: 0 none, 1 level_hardreload, 2 level_reload
};
struct STASEdRejectedInfo { char path[520]; int root; char reason[160]; };
ENGINE_API u32    TASEdScriptCount();
ENGINE_API BOOL   TASEdScriptInfo(u32 index, STASEdScriptInfo& out);       // index in collection order
ENGINE_API int    TASEdFindScript(LPCSTR key);                             // index or -1; accepts the same spellings as tas_replayer_run
ENGINE_API u32    TASEdRejectedCount();
ENGINE_API BOOL   TASEdRejectedInfo(u32 index, STASEdRejectedInfo& out);   // files with a [script_stats] section that are not scripts
ENGINE_API LPCSTR TASEdScriptRoot(int root);                               // absolute path of root 0 or 1 with a trailing backslash; creates nothing; valid until the next call for that root
ENGINE_API LPCSTR TASEdAppDataScriptRoot();                                // absolute path of <app data>\tas_scripts\ with a trailing backslash; the folder is created on first use

// Execution state: every per-run member of the replayer and the step clock of TASReplayPhysics, field by field,
// no padding, frame stamps relative to the current frame, no pointers and no copies of clocks.
ENGINE_API u32  TASEdExecStateSave(void* buffer, u32 capacity);	// returns the size needed; writes only when capacity is large enough
ENGINE_API BOOL TASEdExecStateLoad(const void* buffer, u32 size);		// FALSE, and nothing changed, for a buffer of another size or layout
// The state holds no program: to resume a run, load the state, then swap the program in (TASEdSwapProgram) before
// the next frame. It holds the record of the strafebot values (and tas_ignore_item_collision, tas_ghost_bullets) the run's start took (spec A7): a run restored into
// the running program puts them back when it stops, as the run it continues would have.

// The stamps of the clocks inside a stored execution state, in their order, for the savestate's normalized view
// (amendment K2): where each lies in the buffer, its size (4 or 8), its clock and the value that means "none".
// TASED_STAMP_MS: the logical clock; TASED_STAMP_STEP: the step clock of TASReplayPhysics, whose own value is the
// one field of kind TASED_STAMP_STEP_CLOCK; TASED_STAMP_TICK: the tick counter; TASED_STAMP_BOOT: a count of the
// boot that loaded the level (its loading titles), not of the run.
enum { TASED_STAMP_MS = 1, TASED_STAMP_STEP = 2, TASED_STAMP_TICK = 3, TASED_STAMP_BOOT = 4, TASED_STAMP_STEP_CLOCK = 5 };
struct STASEdStateStamp { u32 offset; u32 size; int clock; BOOL has_none; u64 none; char name[40]; };
ENGINE_API u32  TASEdExecStateStamps(const void* buffer, u32 size, STASEdStateStamp* out, u32 capacity);	// their number (at most capacity
																												// written); 0 for a buffer that does not load

struct STASEdTick {
	u64 tick; u64 step;				// g_tas_tick and the step clock at this dispatch
	u32 cell_begin, cell_end;		// cells executed on this tick: [begin, end)
	u32 ip;							// next cell; equals the program size after the last cell, also on the tick the program finishes
	int wait_kind;					// 0 none, 1 PH, 2 MS, 3 loading stage, 4 airborne, 5 ground, 6 zone, 7 stopped at the break cell,
									// 8 velH >=, 9 velH <=, 10 velV >=, 11 velV <=, 12 lift window, 13 rise, 14 fall, 15 liftaccel,
									// 16 liftexit, 17 jump lead, 18 start height (design 2026-11-21-tas-elevator, 3.4),
									// 19 levelchange (design 2026-11-24-tas-levelchange-gate),
									// 20 liftprimerfast release (design 2026-12-04-tas-elevator-optimizations, 10),
									// 21 liftturn (design 2026-12-04-tas-elevator-optimizations, 6)
	BOOL running;					// FALSE from the tick on which the program finished or was stopped
};

// A wait of the run (STASEdTick::wait_kind 1 to 6 and 8 to 21); 7 is the stop at the break cell.
inline bool TASEdIsWaitKind(int k) { return k >= 1 && k != 7; }

// STASTraceRecord is declared in TASTrace.h.

// The timing of an autostart decision point (plan 2026-11-27-tas-level-reload-types, 1.3 and ruling L1). TASED_TIMING_USUAL:
// today's timing (tas_replayer_level_scripts_early decides); TASED_TIMING_EARLY: the early point; TASED_TIMING_LIVE: the early
// point, and not before a scheduler pass ran unpaused with the actor (g_tas_live_pass), so that a quicksave there is a live save.
// Since plan 2026-11-30-level-reload-timing (R2, R3) both reload types and both reload jobs decide at TASED_TIMING_EARLY; a soft
// reload's live quicksave is written at the live save point (OnLiveSavePoint) instead. TASED_TIMING_LIVE is kept, unused.
enum { TASED_TIMING_USUAL = 0, TASED_TIMING_EARLY = 1, TASED_TIMING_LIVE = 2 };
class ITASEdObserver {
public:
	virtual TASProgramId OnAutostartPoint(BOOL early) = 0;		// 0: proceed as usual; TAS_PROGRAM_NOTHING; or a program to start here
	virtual void OnTick(const STASEdTick& tick) = 0;			// end of the dispatch of every advancing lockstep tick while the session is active
	virtual void OnSample(const STASTraceRecord& record) = 0;	// the recorder's record of that tick, taken at the recorder's place in the frame
	virtual void OnProgramStopped(BOOL finished) = 0;
	virtual void OnLoadingTitle() = 0;							// every loading title, before the replayer's own handling
	// A pulse cell (opTriggerInventory..opTriggerMouse2Click) of a frozen run, before it is dispatched (design
	// 2026-11-25-tas-pulses-keep-prediction, 6). FALSE leaves it out: no press and no scheduled release. The ip is already
	// past the cell. Live runs, boots and replays outside the editor never call it.
	virtual BOOL OnFrozenPulse(int opcode) { return TRUE; }
	// Asked on every frame that reaches the autostart decision while no reload of a level_hardreload / level_reload start is due:
	// the timing this decision point wants (TASED_TIMING_*). A level_hardreload or level_reload start-state job answers
	// TASED_TIMING_EARLY at its saving decision (plan 2026-11-30-level-reload-timing, R3).
	virtual int AutostartPointTiming() { return TASED_TIMING_USUAL; }
	// Every scheduler pass that ran unpaused with an actor, right after it (CGamePersistent::OnFrame, TASReplayerLiveSavePoint):
	// a quicksave here is a live save. A level_reload start-state job writes its quicksave here (plan
	// 2026-11-30-level-reload-timing, R2, R3).
	virtual void OnLiveSavePoint() {}
};
ENGINE_API void TASEdSetObserver(ITASEdObserver* observer);	// NULL removes it

#endif // XR_3DA_TAS_REPLAYER_EDITOR_H_INCLUDED
