#pragma once
// The quickhardload console command (plan 2026-11-26-quickhardload): a full load of a save, a pause on its first
// frame, then on the first frame with the actor an unpause, a save to <user>_quicksave and a quickload of it.
// The rules live in HardReloadMachine.h; this is the engine side.

// The console command "quickhardload [save_name]". Refuses with a log line and changes nothing when it cannot run.
void HardReloadRequest(LPCSTR args);
// CGamePersistent::OnFrame, before its level checks.
void HardReloadPoll();
// CGamePersistent::OnFrame, after the scheduler pass.
void HardReloadAct();
// CGamePersistent::OnEvent, after a quickload restarted the simulator.
void HardReloadOnQuickLoadDone();
