// Decisions of the sound walk of the demo recorder (spec D.5 "Sound (SND)", C.7.9, hook 29): which emitter
// gives a START, an UPDATE, a REWIND, a STOPPING or a STOP, and when. Pure: standard library only, no engine
// header, so the thresholds can be tested without the game (xr_3da/tests/srm_sound_diff_test.cpp).
//
// The glue in SrmSoundSink.cpp reads each emitter after its update in CSoundRender_Core::update into an
// SSndSeen and forwards the events of ISndEvents to the recorder's ISrmSoundSink. This file never reads an
// emitter and never writes one: the game's sound does not depend on anything here.
#ifndef SRM_SOUND_DIFF_H
#define SRM_SOUND_DIFF_H
#pragma once

#include <stdint.h>

namespace srmd {

// Thresholds of D.5: position at most 20 Hz and only past 5 cm; volume and frequency by epsilon; occlusion
// when its stored byte (x 1/255, E.6a SND START) changes.
const uint32_t SND_POS_MIN_MS		= 50;
const float    SND_POS_MIN_DIST2	= 0.05f * 0.05f;
const float    SND_VOLUME_EPS		= 1.f / 1024.f;
const float    SND_FREQ_EPS			= 1.f / 1024.f;

// Room of the walk's own table of live voices. Measured: at most 160 live emitters (S4); the recorder keeps
// at most 512 (D.5). An emitter that finds the table full is started as soon as there is room again.
const uint32_t SND_LIVE_MAX			= 1024;

enum { SND_UPD_POS = 1, SND_UPD_VOLUME = 2, SND_UPD_FREQ = 4, SND_UPD_OCCL = 8 };
// Bits of SSrmSndStart::flags and of the record START. Bit 4 (the actor's own) is set by the sink, which knows
// the actor; the walk never sets it.
enum { SND_F_LOOP = 1, SND_F_2D = 2, SND_F_MUSIC = 4, SND_F_DELAYED = 8, SND_F_ACTOR = 16 };
// Phase of an emitter as the walk sees it after the emitter's update.
enum { SND_WAITING = 0, SND_RUNNING = 1 };

// One emitter after its update in the walk.
struct SSndSeen
{
	uint32_t	phase;			// SND_WAITING: delayed or starting (not started by the engine yet, or paused
								// before it could start); SND_RUNNING: playing or simulating
	uint32_t	delayed;		// in a delayed state (stStartingDelayed, stStartingLoopedDelayed)
	uint32_t	flags;			// SND_F_LOOP, SND_F_2D, SND_F_MUSIC
	uint32_t	offset_ms;		// SndOffsetMs(Timer_Value, dwTimeStarted); meaningful when running
	float		pos[3];
	float		volume;			// base volume x volume of the emitter: no class volume, occlusion or fade
	float		frequency;
	float		min_dist, max_dist;
	float		occlusion;		// occluder_volume
	uint32_t	stopping;		// bStopping: a deferred stop fades the emitter out
	uint32_t	rewinds;		// SSndVoiceState::rewinds as read now
	const char*	name;			// source file name, valid during the call only
	const void*	object;			// the game object of the sound, or 0
};

// What the walk remembers of one emitter. It lives in the emitter (member srm_voice of CSoundRender_Emitter);
// a new emitter starts with all zero, which means "not seen".
struct SSndVoiceState
{
	uint32_t	gen;			// generation of the walk in which this emitter was started; 0: none
	uint32_t	id;				// voice id given at START
	uint32_t	slot;			// 1 + index in the live table
	uint32_t	flags;			// flags given at START
	uint32_t	pos_ms;			// walk time of the last position sent
	float		pos[3];
	float		volume, frequency;
	uint32_t	occlusion;		// SndOcclusionByte of the last value sent
	uint32_t	stopping;		// a STOPPING was sent and no rewind has cleared it since
	uint32_t	was_delayed;	// seen in a delayed state before START
	uint32_t	rewinds_seen;	// rewinds already answered
	// Raised by CSoundRender_Emitter::rewind (main thread) while a sink is set. Only the walk reads it. A
	// rewind is the one event the walk cannot see in the emitter's own fields: update() clears bRewind.
	uint32_t	rewinds;

	SSndVoiceState();
};

// The events, in the types of this file. SrmSoundSink.cpp forwards them to ISrmSoundSink.
struct ISndEvents
{
	virtual void Start   (uint32_t id, uint32_t flags, const SSndSeen& s) = 0;
	virtual void Update  (uint32_t id, uint32_t mask, const float pos[3], float volume, float frequency, float occlusion) = 0;
	virtual void Rewind  (uint32_t id, uint32_t offset_ms) = 0;
	virtual void Stopping(uint32_t id) = 0;
	virtual void Stop    (uint32_t id, uint32_t cut) = 0;
protected:
	~ISndEvents() {}
};

struct SSndGlobals
{
	float		effects, factor, music, master;
	uint32_t	paused;
};

// Milliseconds since dwTimeStarted, 0 if the start lies in the future (a rewind on the main thread after the
// walk took its time).
uint32_t SndOffsetMs		(uint32_t now_ms, uint32_t started_ms);
// Occlusion as the byte of the record: clamped to 0..1, x 255, rounded; not a number gives 0.
uint32_t SndOcclusionByte	(float occlusion);
// Mask of the UPDATE that the values of `s` need against what was sent before (SND_UPD_*).
uint32_t SndUpdateMask		(const SSndVoiceState& v, uint32_t now_ms, const SSndSeen& s);
// 1 if a stopped emitter was cut, 0 if it ended by itself: a non-looped sound reached its end time
// (dwTimeToStop, the engine's own test `dwTime >= dwTimeToStop`), or a deferred stop faded it out.
uint32_t SndStopIsCut		(uint32_t flags, uint32_t stopping, uint32_t now_ms, uint32_t time_to_stop_ms);

// The walk. One object for the whole sound core, used on the thread of CSoundRender_Core::update.
class CSndWalk
{
public:
	CSndWalk();

	// Before the walk. A new generation starts when the sink differs from the one of the last walk, or when an
	// update ran without a sink in between (`update_no` is the core's s_emitters_u, raised once per update).
	// Then every voice of the old generation gets a STOP with cut 1 and every emitter counts as unseen.
	// Returns true for a new generation.
	bool		Begin		(const void* sink, uint32_t update_no, uint32_t now_ms, ISndEvents& out);
	// A living emitter after its update.
	void		Seen		(SSndVoiceState& v, const SSndSeen& s, ISndEvents& out);
	// A stopped emitter, right before the core deletes it.
	void		Gone		(SSndVoiceState& v, uint32_t stopping, uint32_t time_to_stop_ms, ISndEvents& out);
	// After the walk: a voice that the walk did not meet in this update is gone without passing Gone (the core
	// cleared its emitters elsewhere) and gets a STOP with cut 1.
	void		End			(ISndEvents& out);
	// True when the globals differ from the ones sent last in this generation (always in a new generation).
	bool		GlobalsChanged(const SSndGlobals& g);

	uint32_t	Generation	() const	{ return m_gen; }
	uint32_t	LiveCount	() const	{ return m_live; }

private:
	bool		Owns		(const SSndVoiceState& v) const;
	void		StopAll		(ISndEvents& out);
	void		Free		(uint32_t slot);

	const void*	m_sink;
	uint32_t	m_update_no;
	uint32_t	m_gen;
	uint32_t	m_next_id;
	uint32_t	m_now;
	uint32_t	m_live;
	uint32_t	m_free;							// head of the free list, 1 + index; 0: full
	bool		m_globals_sent;
	SSndGlobals	m_globals;
	struct SSlot { uint32_t id; uint32_t mark; uint32_t next_free; };
	SSlot		m_slot[SND_LIVE_MAX];
};

} // namespace srmd

#endif
