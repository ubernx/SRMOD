// Unit test of the pure quickhardload state machine (plan 2026-11-26-quickhardload).
#include "../xrGame/HardReloadMachine.h"
#include <cstdio>

namespace
{
	using namespace hardreload;

	int g_failures = 0;

	void check(bool ok, const char* name)
	{
		if (!ok) {
			std::printf("FAIL %s\n", name);
			++g_failures;
		}
	}

	bool same_text(const char* a, const char* b)
	{
		while (*a && *a == *b) {
			++a;
			++b;
		}
		return *a == *b;
	}

	SState fresh(unsigned load_delay = 0)
	{
		SState s;
		Reset(s, load_delay);
		return s;
	}

	SInput in(ELevel level, bool paused, EActor actor = eActorNone, bool options_match = true)
	{
		SInput i;
		i.level			= level;
		i.paused		= paused;
		i.actor			= level == eLevelReady ? actor : eActorNone;
		i.options_match	= level == eLevelReady ? options_match : false;
		return i;
	}

	const SInput kNone		= { eLevelNone, false, eActorNone, false };
	const SInput kNotReady	= { eLevelNotReady, false, eActorNone, false };

	// Accept and run the old level's frame, then the load frames, up to the end of F1 (state Paused, the game paused by us).
	SState to_paused(unsigned load_delay = 0)
	{
		SState s = fresh(load_delay);
		Accept(s);
		Poll(s, kNotReady);
		Act(s, kNotReady);
		Poll(s, in(eLevelReady, false));
		Act(s, in(eLevelReady, false));
		return s;
	}

	// F2: the actor is there; after this the state is Saving.
	SState to_saving(unsigned load_delay = 0)
	{
		SState s = to_paused(load_delay);
		Poll(s, in(eLevelReady, true, eActorAlive));
		Act(s, in(eLevelReady, true, eActorAlive));
		return s;
	}
}

int main()
{
	// Happy path, typed in the console: the old level is still ready on the first poll.
	{
		SState s = fresh();
		check(Accept(s) && s.state == eArmed, "typed: accept arms");
		check(Poll(s, in(eLevelReady, false, eActorAlive)) == 0 && s.state == eArmed && s.frames == 1, "typed: armed poll with the old level");
		check(Act(s, in(eLevelReady, false, eActorAlive)) == 0 && s.state == eArmed, "typed: armed act does nothing");
		check(Poll(s, kNotReady) == 0 && s.state == eLoading, "typed: level not ready moves to loading");
		check(Act(s, kNotReady) == 0 && s.state == eLoading, "typed: loading act without a level does nothing");
		check(Poll(s, kNotReady) == 0 && s.state == eLoading, "typed: loading poll while not ready");
		check(Poll(s, in(eLevelReady, false)) == 0 && s.state == eLoading, "typed: F1 poll does nothing");
		check(Act(s, in(eLevelReady, false)) == (eDoPause | eDoGap) && s.state == ePaused && s.paused_by_us && s.frames == 0, "typed: F1 act pauses");
		check(Poll(s, in(eLevelReady, true, eActorAlive)) == eDoGap && s.state == ePaused, "typed: F2 poll gives a gap");
		check(Act(s, in(eLevelReady, true, eActorAlive)) == (eDoUnpause | eDoSave) && s.state == eSaving && !s.paused_by_us, "typed: F2 act unpauses and saves");
		check(SaveResult(s, true) == (eDoLoad | eDoGap) && s.state == eReloading && s.frames == 0, "typed: written save loads");
		check(QuickLoadRan(s) == eDoFinish && s.state == eIdle && s.abort == eAbortNone, "typed: quickload finishes");
		check(!Busy(s), "typed: idle after finish");
	}
	// Happy path from a script cell: the level is already gone on the first poll.
	{
		SState s = fresh();
		check(Accept(s), "cell: accept");
		check(Poll(s, kNotReady) == 0 && s.state == eLoading, "cell: first poll not ready moves to loading");
		check(Act(s, kNotReady) == 0, "cell: loading act without a level");
		check(Poll(s, in(eLevelReady, false)) == 0, "cell: F1 poll");
		check(Act(s, in(eLevelReady, false)) == (eDoPause | eDoGap) && s.state == ePaused, "cell: F1 act pauses");
		check(Poll(s, in(eLevelReady, true, eActorAlive)) == eDoGap, "cell: F2 poll gap");
		check(Act(s, in(eLevelReady, true, eActorAlive)) == (eDoUnpause | eDoSave), "cell: F2 act saves");
		check(SaveResult(s, true) == (eDoLoad | eDoGap), "cell: save loads");
		check(QuickLoadRan(s) == eDoFinish && s.state == eIdle, "cell: finish");
	}
	// F1 with a pause already set by the user: no pause action, and an abort later leaves that pause alone.
	{
		SState s = fresh();
		Accept(s);
		Poll(s, kNotReady);
		check(Act(s, in(eLevelReady, true)) == eDoGap && s.state == ePaused && !s.paused_by_us, "user pause: F1 act without a pause action");
		check(Poll(s, kNotReady) == eDoAbort && s.abort == eAbortLevelLost, "user pause: abort carries no unpause");
	}
	// A Paused frame that arrives unpaused is paused again.
	{
		SState s = to_paused();
		check(Poll(s, in(eLevelReady, false)) == (eDoPause | eDoRepauseLog | eDoGap) && s.paused_by_us, "repause: unpaused frame is paused again");
		check(Act(s, in(eLevelReady, true)) == 0 && s.frames == 1, "repause: no actor yet counts a frame");
	}
	{
		SState s = fresh();
		Accept(s);
		Poll(s, kNotReady);
		Act(s, in(eLevelReady, true));
		check(Poll(s, in(eLevelReady, false)) == (eDoPause | eDoRepauseLog | eDoGap) && s.paused_by_us, "repause: the machine owns a pause it set again");
		check(Poll(s, kNone) == (eDoAbort | eDoUnpause), "repause: abort then lifts it");
	}
	// Another save was loaded.
	{
		SState s = fresh();
		Accept(s);
		Poll(s, kNotReady);
		check(Act(s, in(eLevelReady, false, eActorNone, false)) == eDoAbort && s.state == eIdle && s.abort == eAbortForeignLoad, "foreign load aborts");
	}
	// The load failed: no level at all while loading.
	{
		SState s = fresh();
		Accept(s);
		Poll(s, kNotReady);
		check(Poll(s, kNone) == eDoAbort && s.state == eIdle && s.abort == eAbortLoadFailed, "failed load aborts");
	}
	{
		SState s = fresh();
		Accept(s);
		check(Poll(s, kNone) == 0 && s.state == eLoading, "armed with no level moves to loading");
		check(Poll(s, kNone) == eDoAbort && s.abort == eAbortLoadFailed, "then no level aborts");
	}
	// The load never started: the old level stays ready for 3 polls.
	{
		SState s = fresh();
		Accept(s);
		check(Poll(s, in(eLevelReady, false)) == 0, "armed timeout: poll 1");
		check(Poll(s, in(eLevelReady, false)) == 0, "armed timeout: poll 2");
		check(Poll(s, in(eLevelReady, false)) == eDoAbort && s.state == eIdle && s.abort == eAbortNoStart, "armed timeout: poll 3 aborts");
	}
	// The actor never appears.
	{
		SState s = to_paused();
		unsigned last = 0;
		unsigned frames = 0;
		while (Busy(s) && frames < 1000) {
			Poll(s, in(eLevelReady, true));
			last = Act(s, in(eLevelReady, true));
			++frames;
		}
		check(frames == 600 && last == (eDoAbort | eDoUnpause) && s.abort == eAbortNoActor, "no actor aborts at 600 with unpause");
	}
	// The actor is dead.
	{
		SState s = to_paused();
		Poll(s, in(eLevelReady, true, eActorDead));
		check(Act(s, in(eLevelReady, true, eActorDead)) == (eDoAbort | eDoUnpause) && s.abort == eAbortActorDead, "dead actor aborts with unpause");
	}
	// The save was not written: no load.
	{
		SState s = to_saving();
		const unsigned a = SaveResult(s, false);
		check(a == eDoAbort && !(a & eDoLoad) && s.state == eIdle && s.abort == eAbortNoSave, "unwritten save aborts without a load");
	}
	// The level is lost in Paused, Saved and Reloading.
	{
		SState s = to_paused();
		check(Poll(s, kNotReady) == (eDoAbort | eDoUnpause) && s.abort == eAbortLevelLost, "level lost in paused");
	}
	{
		SState s = to_saving(1);
		SaveResult(s, true);
		check(s.state == eSaved, "saved state with load delay 1");
		check(Poll(s, kNotReady) == eDoAbort && s.abort == eAbortLevelLost, "level lost in saved");
	}
	{
		SState s = to_saving();
		SaveResult(s, true);
		check(Poll(s, kNone) == eDoAbort && s.abort == eAbortLevelLost, "level lost in reloading");
	}
	// A second command while one runs is refused and changes nothing.
	{
		SState s = to_paused();
		const unsigned frames = s.frames;
		check(!Accept(s) && s.state == ePaused && s.frames == frames && s.paused_by_us, "double accept refused");
	}
	// The quickload runs one frame late.
	{
		SState s = to_saving();
		SaveResult(s, true);
		check(Poll(s, in(eLevelReady, false, eActorAlive)) == eDoGap && s.state == eReloading, "late quickload: extra poll gives a gap");
		check(Act(s, in(eLevelReady, false, eActorAlive)) == 0, "late quickload: reloading act does nothing");
		check(QuickLoadRan(s) == eDoFinish && s.state == eIdle, "late quickload: finishes");
	}
	// The quickload never runs.
	{
		SState s = to_saving();
		SaveResult(s, true);
		unsigned polls = 0;
		unsigned last = 0;
		bool gaps = true;
		while (Busy(s) && polls < 1000) {
			last = Poll(s, in(eLevelReady, false, eActorAlive));
			if (polls < 600)
				gaps = gaps && last == eDoGap;
			++polls;
		}
		check(gaps, "quickload wait: each of the first 600 polls gives exactly a gap");
		check(polls == 601 && last == eDoAbort && s.abort == eAbortNoQuickLoad, "quickload timeout after 600 polls");
	}
	// Another quickload runs.
	{
		SState s = fresh();
		Accept(s);
		Poll(s, kNotReady);
		check(QuickLoadRan(s) == eDoAbort && s.abort == eAbortForeignQuickLoad, "foreign quickload in loading");
	}
	{
		SState s = to_paused();
		check(QuickLoadRan(s) == (eDoAbort | eDoUnpause) && s.abort == eAbortForeignQuickLoad, "foreign quickload in paused");
	}
	{
		SState s = to_saving(1);
		SaveResult(s, true);
		check(QuickLoadRan(s) == eDoAbort && s.abort == eAbortForeignQuickLoad, "foreign quickload in saved");
	}
	{
		SState s = fresh();
		Accept(s);
		check(QuickLoadRan(s) == 0 && s.state == eArmed, "quickload in armed ignored");
	}
	// Load delay 1: the quickload waits one unpaused frame.
	{
		SState s = to_saving(1);
		check(SaveResult(s, true) == eDoGap && s.state == eSaved && s.delay_left == 1, "delay 1: save gives no load");
		check(Poll(s, in(eLevelReady, false, eActorAlive)) == eDoGap, "delay 1: saved poll enforces no pause");
		check(Act(s, in(eLevelReady, false, eActorAlive)) == (eDoLoad | eDoGap) && s.state == eReloading && s.frames == 0, "delay 1: next act loads");
		check(Poll(s, in(eLevelReady, false, eActorAlive)) == eDoGap, "delay 1: reloading poll gap");
		check(QuickLoadRan(s) == eDoFinish && s.state == eIdle, "delay 1: finish");
	}
	{
		SState s = to_saving(2);
		SaveResult(s, true);
		check(Act(s, in(eLevelReady, false, eActorAlive)) == 0 && s.state == eSaved, "delay 2: first act waits");
		check(Act(s, in(eLevelReady, false, eActorAlive)) == (eDoLoad | eDoGap), "delay 2: second act loads");
	}
	// eDoGap in every Paused, Saved and Reloading poll.
	{
		SState s = to_paused();
		bool all = true;
		for (int i = 0; i < 5; ++i)
			all = all && (Poll(s, in(eLevelReady, true)) & eDoGap) != 0;
		check(all, "gap in every paused poll");
	}
	{
		SState s = to_saving(3);
		SaveResult(s, true);
		bool all = true;
		for (int i = 0; i < 2; ++i)
			all = all && Poll(s, in(eLevelReady, false, eActorAlive)) == eDoGap;
		check(all, "gap in every saved poll");
	}
	// Idle: every function returns 0 and changes nothing.
	{
		SState s = fresh();
		check(Poll(s, in(eLevelReady, true, eActorAlive)) == 0, "idle poll");
		check(Act(s, in(eLevelReady, true, eActorAlive)) == 0, "idle act");
		check(SaveResult(s, true) == 0 && SaveResult(s, false) == 0, "idle save result");
		check(QuickLoadRan(s) == 0, "idle quickload");
		check(s.state == eIdle && s.frames == 0 && s.abort == eAbortNone && !s.paused_by_us, "idle state unchanged");
	}
	{
		SState s = fresh();
		Accept(s);
		Poll(s, kNotReady);
		Poll(s, kNone);
		check(s.abort == eAbortLoadFailed, "abort reason kept");
		check(Poll(s, kNone) == 0 && Act(s, in(eLevelReady, false)) == 0 && s.abort == eAbortLoadFailed, "idle after abort changes nothing");
		check(Accept(s) && s.abort == eAbortNone && s.state == eArmed, "accept after abort clears the reason");
	}
	// The abort texts.
	{
		check(same_text(AbortText(eAbortNoStart), "the load did not start"), "abort text: no start");
		check(same_text(AbortText(eAbortLoadFailed), "the load failed"), "abort text: load failed");
		check(same_text(AbortText(eAbortForeignLoad), "another save was loaded"), "abort text: foreign load");
		check(same_text(AbortText(eAbortForeignQuickLoad), "another quickload ran"), "abort text: foreign quickload");
		check(same_text(AbortText(eAbortLevelLost), "the level was lost"), "abort text: level lost");
		check(same_text(AbortText(eAbortNoActor), "no actor after 600 frames"), "abort text: no actor");
		check(same_text(AbortText(eAbortActorDead), "the actor is dead"), "abort text: actor dead");
		check(same_text(AbortText(eAbortNoSave), "the save was not written"), "abort text: no save");
		check(same_text(AbortText(eAbortNoQuickLoad), "the quickload did not run"), "abort text: no quickload");
		check(same_text(AbortText(eAbortNone), ""), "abort text: none");
	}
	if (g_failures) {
		std::printf("%d failures\n", g_failures);
		return g_failures;
	}
	std::printf("all ok\n");
	return 0;
}
