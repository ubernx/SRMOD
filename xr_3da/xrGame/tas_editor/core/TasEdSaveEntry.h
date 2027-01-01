#pragma once

// A raw level-change autosave (design 2026-12-05-tas-editor-entry-credit, rule R, S1): the pure part, without the engine, so
// that the unit test reaches it (xr_3da/tests/tas_save_entry_test.cpp). The editor's save reader (TasEdSaves.cpp) reads the
// actor, the level changers and the actor's client data out of the file and applies these functions; the session (S2) arms
// the map-switch stamina credit of its boots on the result.
//
// The autosave of CALifeUpdateManager::change_level is the only save whose actor stands on a level changer's destination
// (graph vertex, position and angles bit for bit the changer's) AND whose actor binder still names the level before: its
// ClientSave runs while the old level is loaded, and the binder's weather manager stores level.name() of the level it was
// reset on (bind_stalker.script net_spawn -> level_weathers.script select_weather). Every save written after the actor's
// spawn on level L stores L. Anything that does not read is "not an entry" (today's behaviour, no credit).
//
// No includes but the pure rules of the level reload types (no C library calls there either), so that the test builds it alone.

#include "../../../TASLevelReloadRules.h"

namespace tased {

// A destination as a level changer's spawn packet stores it (m_tNextGraphID, m_tNextPosition, m_tAngles), or the actor's
// spawn record (graph vertex, o_Position, o_Angle).
struct SSaveEntryPoint
{
	unsigned short gid;
	float pos[3];
	float angle[3];
};

// Two floats equal bit for bit (-0 differs from +0, as the copy of change_level keeps the bits).
inline bool SaveEntrySameBits(float a, float b)
{
	union { float f; unsigned u; } x, y;
	x.f = a;
	y.f = b;
	return x.u == y.u;
}

// (A) for one changer: the actor stands on its destination, graph vertex, position and angles bit for bit.
inline bool SaveEntryOnDestination(const SSaveEntryPoint& changer, const SSaveEntryPoint& actor)
{
	if (changer.gid != actor.gid)
		return false;
	for (int i = 0; i < 3; ++i)
		if (!SaveEntrySameBits(changer.pos[i], actor.pos[i]) || !SaveEntrySameBits(changer.angle[i], actor.angle[i]))
			return false;
	return true;
}

// The level the actor binder's weather manager stores (level_weathers.script save: the level name stringZ, then u32), read
// from the actor's client data as tools/sav_probe.py psy_block reads it: the first match of l\d\d[a-z]?_[a-z0-9_]+\0, scanned
// as Python's finditer scans (a match that is not followed by a u32 and a byte <= 1, the psy antenna flag, is skipped and
// the scan goes on after it), whose u32 and byte follow inside the data. TRUE with the name in out; FALSE: none (out "").
inline bool SaveEntryBinderLevel(const unsigned char* data, unsigned size, char (&out)[64])
{
	out[0] = 0;
	if (!data)
		return false;
	unsigned i = 0;
	while (i < size)
	{
		// The pattern at i: 'l', two digits, an optional lower case letter, '_', one or more of [a-z0-9_], '\0'.
		unsigned end = 0;   // one past the '\0' of a match
		if (data[i] == 'l' && i + 2 < size && data[i + 1] >= '0' && data[i + 1] <= '9' && data[i + 2] >= '0' && data[i + 2] <= '9')
		{
			unsigned at = i + 3;
			if (at + 1 < size && data[at] >= 'a' && data[at] <= 'z' && data[at + 1] == '_')
				++at;
			if (at < size && data[at] == '_')
			{
				unsigned run = at + 1;
				while (run < size && ((data[run] >= 'a' && data[run] <= 'z') || (data[run] >= '0' && data[run] <= '9') || data[run] == '_'))
					++run;
				if (run > at + 1 && run < size && data[run] == 0)
					end = run + 1;
			}
		}
		if (!end)
		{
			++i;
			continue;
		}
		const unsigned flag = end + 4;
		if (flag < size && data[flag] <= 1 && end - 1 - i < 64)
		{
			for (unsigned k = 0; k < end - 1 - i; ++k)
				out[k] = (char)data[i + k];
			out[end - 1 - i] = 0;
			return true;
		}
		i = end;
	}
	return false;
}

// Rule R: (A) some changer's destination is the actor's, and (B) the binder level was read and is another level than the
// save's (keys as tasreload::LevelKey, tasg::NormalizeLevelKey).
inline bool SaveEntryIsLevelChange(bool on_changer_destination, const char* binder_level, const char* save_level)
{
	if (!on_changer_destination || !binder_level || !binder_level[0] || !save_level || !save_level[0])
		return false;
	char binder_key[64], save_key[64];
	tasreload::LevelKey(binder_key, binder_level);
	tasreload::LevelKey(save_key, save_level);
	return binder_key[0] && save_key[0] && !tasreload::SameText(binder_key, save_key);
}

}
