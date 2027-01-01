#pragma once

#include <stdint.h>
#include <string.h>
#include "../format/SrmRecordsWorld.h"

namespace srmd {

// ui_movies.xml uses intro\, with localized dialogue under scenario\video.
// The credits sequence has no item sound; older takes record music\credits.
inline bool IsFilmTrack(const char* name)
{
	return name && (!strncmp(name, "intro\\", sizeof("intro\\") - 1) ||
		!strncmp(name, "characters_voice\\scenario\\video\\", sizeof("characters_voice\\scenario\\video\\") - 1) ||
		!strcmp(name, "music\\credits"));
}

inline bool IsFilmSound(const char* name, uint32_t flags)
{
	return (flags & (VOF_2D | VOF_LOOP)) == VOF_2D && IsFilmTrack(name);
}

// CActor::Hit plays this at the actor's head. Scripts and the Controller use the same file.
static const char kTinnitusSound[] = "affects\\tinnitus3a";

inline bool IsPositionalActorOneShot(uint32_t flags)
{
	return (flags & (VOF_ACTOR | VOF_LOOP | VOF_MUSIC | VOF_2D)) == VOF_ACTOR;
}

enum EPresentationCue {
	PC_CHANGE_SHOW = 1, PC_CHANGE_HIDE, PC_MOVIE_PAUSE, PC_MOVIE_RESUME, PC_SEQUENCE_START, PC_SEQUENCE_STOP,
	PC_CAMERA_CUT, PC_LEVEL_READY, PC_LEVEL_PRECACHE, PC_MENU_SOUND, PC_SOUND_RUNNING,
	PC_INITIAL_MOVIE, PC_MENU_ON, PC_MENU_OFF, PC_ACTOR_HIT, PC_ACTOR_DEATH, PC_TINNITUS, PC_ACTOR_PP
};

struct SPresentationCue {
	uint64_t t_us;
	uint32_t kind;
	uint32_t id;		// sequence name, first new menu voice, or actor hit type
	float power = 0.f;	// actor hit power
};

struct IPresentationSink {
	// Cues are not necessarily in time order; an initial sequence start can be inferred at its stop.
	virtual bool Cue(const SPresentationCue& cue) = 0;
protected: ~IPresentationSink() {}
};

}
