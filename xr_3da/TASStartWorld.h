#ifndef XR_3DA_TAS_START_WORLD_H_INCLUDED
#define XR_3DA_TAS_START_WORLD_H_INCLUDED
#pragma once

// The start world of a level script as the game module reads it (plan 2026-12-03-tas-loot-live-vs-true, W1, W2): plain
// types only, so that the engine (the true run's start check, through an IGame_Level virtual) and the game module (the
// editor's capture at boot) share one reader, xrGame's TasStartWorldRead (tas_editor/TasEdStartWorld.h). The key formats
// and the compare rules are in xrGame/tas_editor/core/TasEdStartWorld.h.

enum { TAS_START_NAME_SIZE = 64, TAS_START_ENV_SIZE = 1024, TAS_START_CLASS_SIZE = 16 };

// One object looked up by name in the running level (Level().Objects, then its server entity by the found object's id).
// found: an online object of that name exists (the first one; runtime and duplicate tell why it would not be listed).
// has_pose/pose: P (FNV-1a of CSE_PHSkeleton::STATE_Write called qualified on the server entity, saved bones only).
// has_shell/shell: S (FNV-1a of the shell state the physics dump prints as state=, except that an auto-disable flag the
// game never set is hashed as clear: tased::StartShellHash, plan 2026-12-05 section 10); never set for an object class
// whose S is not stable across load kinds (tased::StartShellClassComparable, the exit rule of W1).
// shell_unset: the number of such never-set flags in the shell S was taken from; 0 without S.
// cls: the object's class id as text (CLSID2TEXT, trailing spaces cut), for the S table of the tests.
struct STASStartObject
{
	char			name[TAS_START_NAME_SIZE];
	char			cls[TAS_START_CLASS_SIZE];
	unsigned short	id;
	bool			found;
	bool			runtime;	// spawn id -1 (spawned at run time: its name holds its id)
	bool			duplicate;	// another online object has the same name
	bool			has_pose;
	unsigned		pose;
	bool			has_shell;
	unsigned		shell;
	unsigned		shell_unset;	// never-set auto-disable flags in the shell S was taken from (0 without S)
};

// The actor at the reading: inventory TotalWeight, m_all count, TasEventInventoryHash, power. valid: an actor exists.
struct STASStartActor
{
	bool			valid;
	float			weight;
	unsigned		items;
	unsigned		inv_hash;
	float			power;
};

#endif
