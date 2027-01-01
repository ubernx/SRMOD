#pragma once
// The pure state machine of the quickhardload console command (plan 2026-11-26-quickhardload). No engine includes,
// so that the unit test builds it alone. xrGame/HardReload.cpp feeds it the level, pause and actor state of each
// frame and carries out the actions it returns.
//
// Frames: N is the frame of the command, F1 the first frame after the load events, F2 the first frame with the actor.
// The command full-loads a save, pauses on F1, and on F2 unpauses, saves and quickloads that save. A save written
// before the actor binder's first scheduled update holds empty restrictor logic, which is the speedrun hard reload.

namespace hardreload
{
	enum EState
	{
		eIdle = 0,
		eArmed,			// the load events are queued; the old level may still be there for a few frames
		eLoading,		// the old level is gone; waiting for the new one to be ready
		ePaused,		// the new level is ready and paused; waiting for the actor
		eSaving,		// the save is being written in this frame
		eSaved,			// the save is written; the quickload waits for load_delay frames
		eReloading		// the quickload was issued; waiting for it to run
	};

	enum ELevel { eLevelNone, eLevelNotReady, eLevelReady };
	enum EActor { eActorNone, eActorDead, eActorAlive };

	enum EAbort
	{
		eAbortNone,
		eAbortNoStart,
		eAbortLoadFailed,
		eAbortForeignLoad,
		eAbortForeignQuickLoad,
		eAbortLevelLost,
		eAbortNoActor,
		eAbortActorDead,
		eAbortNoSave,
		eAbortNoQuickLoad
	};

	// Action bits returned by the functions below. The caller applies eDoAbort first and stops there; otherwise
	// pause, unpause, save, load, finish and gap, in that order.
	enum
	{
		eDoPause		= 1u << 0,
		eDoRepauseLog	= 1u << 1,	// with eDoPause: the pause was lost and is set again
		eDoUnpause		= 1u << 2,
		eDoSave			= 1u << 3,
		eDoLoad			= 1u << 4,
		eDoGap			= 1u << 5,	// the frame is not credited to IGT
		eDoFinish		= 1u << 6,
		eDoAbort		= 1u << 7
	};

	// The armed state ends when the old level stays ready for this many polls: the load events never ran.
	const unsigned kArmedLimit		= 3;
	// The paused state ends when no actor exists after this many frames.
	const unsigned kActorLimit		= 600;
	// The reloading state ends when the quickload has not run after more than this many polls.
	const unsigned kQuickLoadLimit	= 600;

	struct SInput
	{
		ELevel	level;
		bool	paused;
		EActor	actor;			// eActorNone unless the level is ready
		bool	options_match;	// the level's server options name the requested save; false unless the level is ready
	};

	struct SState
	{
		EState		state;
		unsigned	frames;
		unsigned	load_delay;		// frames between the save and the quickload; 0 issues the quickload with the save
		unsigned	delay_left;
		bool		paused_by_us;	// the pause now set is the machine's own, so an abort lifts it
		EAbort		abort;			// the reason of the last abort, eAbortNone after a clean run
	};

	inline void Reset(SState& s, unsigned load_delay)
	{
		s.state			= eIdle;
		s.frames		= 0;
		s.load_delay	= load_delay;
		s.delay_left	= 0;
		s.paused_by_us	= false;
		s.abort			= eAbortNone;
	}

	inline bool Busy(const SState& s)
	{
		return s.state != eIdle;
	}

	// Idle to Armed. A running command refuses a second one.
	inline bool Accept(SState& s)
	{
		if (Busy(s))
			return false;
		s.state			= eArmed;
		s.frames		= 0;
		s.delay_left	= 0;
		s.paused_by_us	= false;
		s.abort			= eAbortNone;
		return true;
	}

	// Every abort ends the command. A pause the machine set itself is lifted, a pause of the user is left alone.
	inline unsigned AbortWith(SState& s, EAbort reason)
	{
		const unsigned actions	= eDoAbort | (s.paused_by_us ? unsigned(eDoUnpause) : 0u);
		s.state			= eIdle;
		s.abort			= reason;
		s.paused_by_us	= false;
		s.frames		= 0;
		s.delay_left	= 0;
		return actions;
	}

	// Called once per frame before the level checks of the game's frame (CGamePersistent::OnFrame).
	inline unsigned Poll(SState& s, const SInput& in)
	{
		switch (s.state) {
		case eArmed:
			if (in.level == eLevelReady) {
				if (++s.frames >= kArmedLimit)
					return AbortWith(s, eAbortNoStart);
				return 0;
			}
			s.state		= eLoading;
			return 0;
		case eLoading:
			if (in.level == eLevelNone)
				return AbortWith(s, eAbortLoadFailed);
			return 0;
		case ePaused: {
			if (in.level != eLevelReady)
				return AbortWith(s, eAbortLevelLost);
			unsigned actions	= 0;
			// Something lifted the pause between frames: the scheduler must not run before the save, so it is set again.
			if (!in.paused) {
				actions			|= eDoPause | eDoRepauseLog;
				s.paused_by_us	= true;
			}
			return actions | eDoGap;
		}
		case eSaving:
		case eSaved:
			// The save is written: the scheduler may run now, so no pause is enforced.
			if (in.level != eLevelReady)
				return AbortWith(s, eAbortLevelLost);
			return eDoGap;
		case eReloading:
			if (in.level != eLevelReady)
				return AbortWith(s, eAbortLevelLost);
			if (++s.frames > kQuickLoadLimit)
				return AbortWith(s, eAbortNoQuickLoad);
			return eDoGap;
		default:
			return 0;
		}
	}

	// Called once per frame after the game's scheduler pass (CGamePersistent::OnFrame).
	inline unsigned Act(SState& s, const SInput& in)
	{
		switch (s.state) {
		case eLoading: {
			if (in.level != eLevelReady)
				return 0;
			if (!in.options_match)
				return AbortWith(s, eAbortForeignLoad);
			unsigned actions	= 0;
			// F1: the spawns run in this frame's level update; the pause keeps the actor binder from its first update.
			// The actor is not looked at here, because it is spawned only after this call.
			if (!in.paused) {
				actions			|= eDoPause;
				s.paused_by_us	= true;
			}
			s.state		= ePaused;
			s.frames	= 0;
			return actions | eDoGap;
		}
		case ePaused:
			if (in.actor == eActorNone) {
				if (++s.frames >= kActorLimit)
					return AbortWith(s, eAbortNoActor);
				return 0;
			}
			if (in.actor == eActorDead)
				return AbortWith(s, eAbortActorDead);
			// F2: the actor exists and its binder has not run yet. The save needs an unpaused game.
			s.paused_by_us	= false;
			s.state			= eSaving;
			return eDoUnpause | eDoSave;
		case eSaved:
			if (s.delay_left > 0 && --s.delay_left == 0) {
				s.state		= eReloading;
				s.frames	= 0;
				return eDoLoad | eDoGap;
			}
			return 0;
		default:
			return 0;
		}
	}

	// The result of the save that eDoSave asked for: written means the save file changed.
	inline unsigned SaveResult(SState& s, bool written)
	{
		if (s.state != eSaving)
			return 0;
		if (!written)
			return AbortWith(s, eAbortNoSave);
		if (s.load_delay == 0) {
			s.state		= eReloading;
			s.frames	= 0;
			return eDoLoad | eDoGap;
		}
		s.state			= eSaved;
		s.delay_left	= s.load_delay;
		return eDoGap;
	}

	// A quickload ran (CGamePersistent::OnEvent, Game:QuickLoad). Only the machine's own one, in eReloading, ends it well.
	inline unsigned QuickLoadRan(SState& s)
	{
		switch (s.state) {
		case eReloading:
			s.state		= eIdle;
			s.frames	= 0;
			return eDoFinish;
		case eLoading:
		case ePaused:
		case eSaving:
		case eSaved:
			return AbortWith(s, eAbortForeignQuickLoad);
		default:
			return 0;
		}
	}

	inline const char* AbortText(EAbort reason)
	{
		switch (reason) {
		case eAbortNoStart:				return "the load did not start";
		case eAbortLoadFailed:			return "the load failed";
		case eAbortForeignLoad:			return "another save was loaded";
		case eAbortForeignQuickLoad:	return "another quickload ran";
		case eAbortLevelLost:			return "the level was lost";
		case eAbortNoActor:				return "no actor after 600 frames";
		case eAbortActorDead:			return "the actor is dead";
		case eAbortNoSave:				return "the save was not written";
		case eAbortNoQuickLoad:			return "the quickload did not run";
		default:						return "";
		}
	}
}
