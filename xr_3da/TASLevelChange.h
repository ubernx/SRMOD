#pragma once
// The replayer's answers to the game's change-level box (design 2026-11-24-tas-levelchange-gate, 5.2 to 5.6).
// Implemented in TASReplayer.cpp. Includable from xrGame: it needs only the engine basic types and ENGINE_API,
// no standard library header, the way level_changer.cpp avoids the session headers.

// -1 no answer (the game asks the player), 0 No, 1 Yes. A silent changer never shows the box. An answer >= 0 is
// latched and delivered to the level at the top of the next frame (TASReplayerBeforeFrame).
ENGINE_API int  TASLevelChangeDecide(u16 changer_id, BOOL silent, BOOL reask);
// The editor session ends or stops with no program running: the replay no longer owns the level.
ENGINE_API void TASReplayReleaseLevel();
// The actor is clear of this changer (or the changer is destroyed): its No no longer sticks.
ENGINE_API void TASLevelChangeLeft(u16 changer_id);
// True while this changer's No sticks.
ENGINE_API BOOL TASLevelChangeIsSticky(u16 changer_id);
// S1: the active wait is levelchange(0), or a sticky No exists, so a changer must be touched exactly.
ENGINE_API BOOL TASLevelChangeExactContact();
// S3: a replay owns this level (a program was started on it and it was not stopped by the user, loaded over or quickloaded).
ENGINE_API BOOL TASReplayOwnsLevel();
// An answer waits for the frame top.
ENGINE_API BOOL TASLevelChangePending();
// -1 when no levelchange gate is the active wait, else that gate's n (0 or 1).
ENGINE_API int  TASLevelChangeWaitingGate();
// Drops a latched answer without delivering it and closes an open mirror of the box with no warp (a stop, the end
// of ownership, a checkpoint restore). Safe with nothing latched.
ENGINE_API void TASLevelChangeAbort();
// The frame-top hook: delivers the pending answer to the level (the level calls it before its changers run).
ENGINE_API void TASReplayerBeforeFrame();
