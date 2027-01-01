#pragma once
// The pure rules of the script types level_hardreload and level_reload (plan 2026-11-27-tas-level-reload-types, 1.2 to
// 1.7): the entry certificate, the choice of the one reload of a start, the outcome of an issued reload. No includes and no
// C library calls (xrCore marks the string compare deprecated: C4995 in every engine file that includes this), so that the unit test
// builds them alone (xr_3da/tests/tas_level_reload_test.cpp) and the engine's files stay free of warnings.

namespace tasreload
{
	// The reload kind of a level script; the values equal tasg::EScriptReload (TASScriptGrammar.h).
	enum EKind { eKindNone = 0, eKindHard = 1, eKindSoft = 2 };
	// What the last save file written in this process was written for.
	enum EEntry { eEntryNone = 0, eEntryLevelChange = 1, eEntryNewGame = 2 };

	// A save file as the disk shows it: exists, size, last write time (the two FILETIME words).
	struct SFileStamp
	{
		bool      exists;
		unsigned  size;
		unsigned  time_low, time_high;
	};

	inline void ResetStamp(SFileStamp& s) { s.exists = false; s.size = 0; s.time_low = 0; s.time_high = 0; }

	inline bool SameStamp(const SFileStamp& a, const SFileStamp& b)
	{
		return a.exists == b.exists && a.size == b.size && a.time_low == b.time_low && a.time_high == b.time_high;
	}

	// The tracker's record of the last save file written in this process (TASLevelReload.h).
	struct SSaveRecord
	{
		char        name[260];   // lower case, without ".sav"; empty before the first save
		unsigned    serial;      // 0 before the first save; one more for every save file written
		SFileStamp  stamp;       // the file right after it was written
		int         entry;       // EEntry
		char        level[64];   // the level of the actor's game vertex when the entry was set, as the engine names it
	};

	inline void ResetRecord(SSaveRecord& r) { r.name[0] = 0; r.serial = 0; ResetStamp(r.stamp); r.entry = eEntryNone; r.level[0] = 0; }

	// Two C strings equal byte for byte; a null string equals only a null string. A loop instead of the C compare (see the top).
	inline bool SameText(const char* a, const char* b)
	{
		if (!a || !b)
			return a == b;
		while (*a && *a == *b) {
			++a;
			++b;
		}
		return *a == *b;
	}

	// A save name as these rules compare it: ASCII lower case, one trailing ".sav" removed, at most 259 characters.
	inline void NormaliseName(char (&out)[260], const char* name)
	{
		int n = 0;
		if (name) {
			for (; name[n] && n < 259; ++n) {
				char c = name[n];
				if (c >= 'A' && c <= 'Z')
					c = char(c - 'A' + 'a');
				out[n] = c;
			}
		}
		out[n] = 0;
		if (n >= 4 && out[n - 4] == '.' && out[n - 3] == 's' && out[n - 2] == 'a' && out[n - 1] == 'v')
			out[n - 4] = 0;
	}

	// Two save names, each normalised first.
	inline bool SameName(const char* a, const char* b)
	{
		char na[260], nb[260];
		NormaliseName(na, a);
		NormaliseName(nb, b);
		return SameText(na, nb);
	}

	// S, the save the level was loaded from: the server options up to their first '/', normalised ("" for null).
	inline void LoadedFromOptions(char (&out)[260], const char* options)
	{
		char head[260];
		int n = 0;
		if (options) {
			for (; options[n] && options[n] != '/' && n < 259; ++n)
				head[n] = options[n];
		}
		head[n] = 0;
		NormaliseName(out, head);
	}

	// A level name as a key: ASCII lower case letters and digits only (as tasg::NormalizeLevelKey), at most 63 characters.
	inline void LevelKey(char (&out)[64], const char* name)
	{
		int n = 0;
		if (name) {
			for (int i = 0; name[i] && n < 63; ++i) {
				char c = name[i];
				if (c >= 'A' && c <= 'Z')
					c = char(c - 'A' + 'a');
				if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
					out[n++] = c;
			}
		}
		out[n] = 0;
	}

	enum ECertify { eCertified = 0, eCertNoSave, eCertNotEntry, eCertNewGame, eCertOtherSave, eCertOtherLevel, eCertFileChanged };

	// The entry certificate (1.4), steps in this order. kind: eKindHard or eKindSoft. loaded_from: S. level_key: the key of the
	// current level. stamp_now: the stamp of "<last.name>.sav" now.
	inline int Certify(int kind, const SSaveRecord& last, const char* loaded_from, const char* level_key, const SFileStamp& stamp_now)
	{
		if (last.serial == 0)
			return eCertNoSave;
		if (last.entry == eEntryNone)
			return eCertNotEntry;
		if (kind == eKindHard && last.entry != eEntryLevelChange)
			return eCertNewGame;
		if (!loaded_from || !loaded_from[0] || !SameName(loaded_from, last.name))
			return eCertOtherSave;
		char key[64];
		LevelKey(key, last.level);
		if (!key[0] || !level_key || !SameText(key, level_key))
			return eCertOtherLevel;
		if (!stamp_now.exists || !SameStamp(stamp_now, last.stamp))
			return eCertFileChanged;
		return eCertified;
	}

	inline const char* CertifyText(int code)
	{
		switch (code) {
		case eCertNoSave:       return "no save was written in this game";
		case eCertNotEntry:     return "the last save written is not the entry save of a level change or a new game";
		case eCertNewGame:      return "a new game has no level-change autosave";
		case eCertOtherSave:    return "the level was not loaded from the entry save";
		case eCertOtherLevel:   return "the entry save belongs to another level";
		case eCertFileChanged:  return "the entry save changed or is missing";
		default:                return "";
		}
	}

	// The one reload of a start (1.2). kind: the reload that runs (eKindNone: none). failed_kind: the strongest matched kind
	// whose certificate failed (eKindNone: none failed), failed_code its ECertify. A hard failure with a soft reload instead
	// gives kind eKindSoft and failed_kind eKindHard.
	struct SChoice { int kind; int failed_kind; int failed_code; };

	inline SChoice Choose(bool matched_hard, int hard_code, bool matched_soft, int soft_code)
	{
		SChoice c;
		c.kind = eKindNone;
		c.failed_kind = eKindNone;
		c.failed_code = eCertified;
		if (matched_hard) {
			if (hard_code == eCertified) {
				c.kind = eKindHard;
				return c;
			}
			c.failed_kind = eKindHard;
			c.failed_code = hard_code;
		}
		if (matched_soft) {
			if (soft_code == eCertified) {
				c.kind = eKindSoft;
				return c;
			}
			if (c.failed_kind == eKindNone) {
				c.failed_kind = eKindSoft;
				c.failed_code = soft_code;
			}
		}
		return c;
	}

	// 1.7: a hard reload completed when quickhardload's done counter moved since the issue.
	inline bool HardCompleted(unsigned done_at_issue, unsigned done_now) { return done_now != done_at_issue; }
	// 1.7: a soft reload completed when no save was written since its quicksave and the level was loaded from that quicksave.
	inline bool SoftCompleted(unsigned issued_serial, const char* issued_name, unsigned serial_now, const char* loaded_from)
	{
		return serial_now == issued_serial && loaded_from && loaded_from[0] && SameName(issued_name, loaded_from);
	}

	// Plan 2026-11-30-level-reload-timing, R1: a certified hard reload runs in place (a dead quicksave and a quickload) while no
	// scheduler pass ran unpaused with the actor yet (g_tas_live_pass); once one ran, a save would be live, so quickhardload of
	// the entry save instead.
	inline bool HardInPlace(bool live_pass) { return !live_pass; }
	// 1.7 with R1 of plan 2026-11-30-level-reload-timing: whether an issued reload completed. A hard reload through the
	// quickhardload machine: its done counter moved; an in-place hard reload and a soft reload: SoftCompleted.
	inline bool IssuedCompleted(int kind, bool in_place, unsigned done_at_issue, unsigned done_now,
		unsigned issued_serial, const char* issued_name, unsigned serial_now, const char* loaded_from)
	{
		if (kind == eKindHard && !in_place)
			return HardCompleted(done_at_issue, done_now);
		return SoftCompleted(issued_serial, issued_name, serial_now, loaded_from);
	}

	enum EOutcome { eOutcomeReloaded = 0, eOutcomeFailed, eOutcomeOtherLevel };

	inline int Outcome(bool same_level, bool completed)
	{
		if (!same_level)
			return eOutcomeOtherLevel;
		return completed ? eOutcomeReloaded : eOutcomeFailed;
	}

	// The script type of a kind for the log lines.
	inline const char* TypeName(int kind)
	{
		return kind == eKindHard ? "level_hardreload" : (kind == eKindSoft ? "level_reload" : "level");
	}
}
