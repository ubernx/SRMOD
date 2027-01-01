// Unit test of the pure level change answer rules (design 2026-11-24-tas-levelchange-gate, 5.2, 5.6).
#include "../TASLevelChangeDecision.h"
#include <cstdio>

namespace
{
	int g_failures = 0;

	void check(bool ok, const char* name)
	{
		if (!ok) {
			std::printf("FAIL %s\n", name);
			++g_failures;
		}
	}

	taslc::SState fresh()
	{
		taslc::SState s;
		taslc::Reset(s);
		return s;
	}
}

int main()
{
	{ taslc::SState s = fresh(); check(taslc::Decide(s, 0, 5, false, false) == 0, "gate 0 answers No"); }
	{ taslc::SState s = fresh(); check(taslc::Decide(s, 1, 5, false, false) == 1, "gate 1 answers Yes"); }
	{ taslc::SState s = fresh(); check(taslc::Decide(s, 0, 5, false, true) == 0, "gate 0 re-ask answers No"); }
	{
		taslc::SState s = fresh(); taslc::NoteAnswer(s, 5, 0);
		check(taslc::Decide(s, 1, 5, false, true) == 1, "gate 1 re-ask with sticky answers Yes");
	}
	{ taslc::SState s = fresh(); s.owns_level = true; check(taslc::Decide(s, -1, 5, false, false) == 1, "owned level answers Yes"); }
	{
		taslc::SState s = fresh(); s.owns_level = true; taslc::NoteAnswer(s, 5, 0);
		check(taslc::Decide(s, -1, 5, false, true) == 0, "owned level re-ask sticky answers No");
	}
	{
		taslc::SState s = fresh(); s.owns_level = true; taslc::NoteAnswer(s, 5, 0);
		check(taslc::Decide(s, -1, 5, false, false) == 0, "owned level new touch of a sticky changer answers No");
	}
	{ taslc::SState s = fresh(); s.owns_level = true; check(taslc::Decide(s, -1, 5, false, true) == 1, "owned level re-ask not sticky answers Yes"); }
	{ taslc::SState s = fresh(); check(taslc::Decide(s, -1, 5, false, false) == -1, "nothing answers none"); }
	{ taslc::SState s = fresh(); check(taslc::Decide(s, 0, 5, true, false) == 1, "silent with gate 0 answers Yes"); }
	{ taslc::SState s = fresh(); check(taslc::Decide(s, -1, 5, true, false) == -1, "silent with nothing answers none"); }
	{
		taslc::SState s = fresh(); s.owns_level = true;
		taslc::NoteAnswer(s, 5, 1);
		check(s.sticky_count == 0, "answer 1 adds no sticky");
		taslc::NoteAnswer(s, 5, 0);
		check(taslc::Decide(s, -1, 5, false, true) == 0, "answer 0 adds sticky");
		taslc::NoteLeft(s, 5);
		check(taslc::Decide(s, -1, 5, false, true) == 1 && s.sticky_count == 0, "NoteLeft clears sticky");
		bool tail_zero = true;
		for (int i = 0; i < 32; ++i)
			if (s.sticky[i] != 0)
				tail_zero = false;
		check(tail_zero, "NoteAnswer(0) then NoteLeft leaves the whole array zero");
	}
	{
		taslc::SState s = fresh(); s.owns_level = true;
		for (unsigned short id = 1; id <= 33; ++id)
			taslc::NoteAnswer(s, id, 0);
		check(s.sticky_count == 32, "33 sticky ids keep 32");
		check(taslc::Decide(s, -1, 1, false, true) == 1, "oldest sticky id dropped");
		check(taslc::Decide(s, -1, 2, false, true) == 0 && taslc::Decide(s, -1, 33, false, true) == 0, "newest 32 sticky ids kept");
	}
	if (g_failures) {
		std::printf("%d failures\n", g_failures);
		return 1;
	}
	std::printf("all ok\n");
	return 0;
}
