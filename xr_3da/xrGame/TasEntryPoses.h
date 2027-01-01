#pragma once
// The entry-pose keeper of level_hardreload (plan 2026-12-05 level_hardreload keeps the entry save's poses, 3.2). The rules are
// in ../TASEntryPosesRules.h (unit-tested); this is the side over the engine's server entities.
//
// Capture: CALifeStorageManager::load, right after objects().load(source) and before the register loop (which overwrites a
//   child's o_Position with its parent's): one const record per ALife object (ID, section, ID_Parent, pose fields). Passive.
// Clear:   CALifeSimulatorBase::unload.
// Apply / Restore: CALifeStorageManager::save(NET_Packet&) around the one save the flag g_tas_save_entry_poses (TASLevelReload.h)
//   names: every eligible entity (a record with its ID, the same section and ID_Parent, a client object now) gets the record's
//   pose fields for the save; Restore puts the live values back, so the live world after the save is the world without the keeper.

class CALifeObjectRegistry;

namespace tas_entry_poses
{
	void Capture	(CALifeObjectRegistry& objects);	// replaces the records with those of this registry
	void Clear		();
	bool HasRecords	();
	// Writes the records' pose fields into the eligible entities of the registry and stashes their live values; the counts are
	// those of the kept line. Restore puts the stash back and drops it. Apply without a Restore is never left: the caller pairs them.
	void Apply		(CALifeObjectRegistry& objects, u32& n, u32& creatures, u32& skeletons, u32& ground_items);
	void Restore	();
}
