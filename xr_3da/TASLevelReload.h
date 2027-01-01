#pragma once
// The record of the last save file this process wrote, for the entry certificate of the script types level_hardreload and
// level_reload (plan 2026-11-27-tas-level-reload-types, 1.4). xrGame writes it: CALifeStorageManager::save after every save
// file (TASSaveTrackWritten), CALifeUpdateManager::change_level and ::new_game right after their save (TASSaveTrackEntry).
// The replayer reads it. Write-only bookkeeping: no log lines.
#include "TASLevelReloadRules.h"

ENGINE_API void TASSaveTrackWritten(LPCSTR file_name);                     // a save file was written (name with or without ".sav"): serial one more, entry none, stamp now
ENGINE_API void TASSaveTrackEntry(int entry, LPCSTR level_name);           // the save just written is the entry save (tasreload::EEntry) of that level
ENGINE_API void TASSaveTrackLast(tasreload::SSaveRecord& out);             // a copy of the record
ENGINE_API void TASSaveTrackRestore(const tasreload::SSaveRecord& r);     // the record becomes r again (serial too): an editor session's private dead save leaves it as it was (TasEdSessionBoot.cpp HardReloadDrop)
ENGINE_API void TASSaveTrackStamp(LPCSTR name, tasreload::SFileStamp& out);   // the stamp of <name>.sav in $game_saves$ now; not existing for ""

// The entry-pose keeper of level_hardreload (plan 2026-12-05 level_hardreload keeps the entry save's poses, 3.1, 3.3):
// g_tas_hardreload_entry_poses is the cvar tas_hardreload_entry_poses (default TRUE; FALSE = the in-place reload saves as a
// hand quicksave does). g_tas_save_entry_poses is the one-shot save flag: TRUE only around the quicksave of the replayer's
// in-place level_hardreload and of a hard editor job; CALifeStorageManager::save(NET_Packet&) reads and lowers it.
ENGINE_API extern BOOL g_tas_hardreload_entry_poses;
ENGINE_API extern BOOL g_tas_save_entry_poses;
