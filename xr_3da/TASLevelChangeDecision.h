#pragma once
// The pure rules that answer the game's change-level box during a replay (design 2026-11-24-tas-levelchange-gate,
// 5.2 and 5.6). No engine includes, so that the unit test builds them alone.

namespace taslc
{
	struct SState
	{
		bool owns_level;			// a replay owns this level (5.6)
		unsigned short sticky[32];	// changer ids answered No, until the 1.5 m superset sphere is clear of that changer
		int sticky_count;
	};

	inline void Reset(SState& s)
	{
		s.owns_level = false;
		s.sticky_count = 0;
		for (int i = 0; i < 32; ++i)
			s.sticky[i] = 0;
	}

	inline bool IsSticky(const SState& s, unsigned short changer_id)
	{
		for (int i = 0; i < s.sticky_count; ++i) {
			if (s.sticky[i] == changer_id)
				return true;
		}
		return false;
	}

	// -1 no answer, 0 No, 1 Yes. gate is the n of the levelchange(n) gate that waits now, -1 when none does (the gate is the
	// replayer's active wait itself, so it is an input here and not stored state). A silent changer never asks, so only a replay that wants to leave answers it with Yes.
	inline int Decide(const SState& s, int gate, unsigned short changer_id, bool silent, bool reask)
	{
		if (silent)
			return (gate >= 0 || s.owns_level) ? 1 : -1;
		if (gate >= 0)
			return gate;
		if (s.owns_level)
			return IsSticky(s, changer_id) ? 0 : 1;
		return -1;
	}

	// Answer 0 remembers the changer until the actor is clear of it (the level's superset test, spec 5.2), so that any
	// touch of it meanwhile, the re-ask or a new touch, is answered No again.
	// The list keeps the newest 32 ids.
	inline void NoteAnswer(SState& s, unsigned short changer_id, int answer)
	{
		if (answer != 0 || IsSticky(s, changer_id))
			return;
		if (s.sticky_count == 32) {
			for (int i = 1; i < 32; ++i)
				s.sticky[i - 1] = s.sticky[i];
			--s.sticky_count;
		}
		s.sticky[s.sticky_count++] = changer_id;
	}

	inline void NoteLeft(SState& s, unsigned short changer_id)
	{
		for (int i = 0; i < s.sticky_count; ++i) {
			if (s.sticky[i] == changer_id) {
				for (int j = i + 1; j < s.sticky_count; ++j)
					s.sticky[j - 1] = s.sticky[j];
				// The vacated slot is zeroed so that the array tail stays zero, which the checkpoint serialization relies on.
				s.sticky[--s.sticky_count] = 0;
				return;
			}
		}
	}
}
