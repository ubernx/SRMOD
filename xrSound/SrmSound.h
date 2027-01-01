// Sound events of the demo recorder (spec C.7.9, D.5 "Sound (SND)", hook 29). The emitter walk of
// CSoundRender_Core::update calls the sink that the recorder sets; P07c implements it in
// xr_3da/srm_demo/rec/SrmEvSound.cpp. With g_srm_snd_sink NULL the walk does nothing else than one test per
// update, and the game's sound is the same with or without a sink: the walk only reads emitters.
//
// Order of the calls in one update: Begin; Stop (cut 1) for every voice of an earlier generation (another sink,
// or an update ran without a sink since); Globals when they changed or in a new generation; per emitter, in the
// order of the walk, Start or Rewind, Update, Stopping, or Stop; Stop (cut 1) for voices whose emitters vanished
// outside the walk; End. All calls of one update come from one thread (the sound thread, or the main thread when
// the sound runs there) between Begin and End.
//
// Meaning of the values:
// - id: own voice id of the walk, never 0, never used twice in a process. A Stop for an id that the sink does not
//   know (a voice of a sink set before) is to be ignored.
// - Start comes when the emitter first plays or simulates, not while it waits for its delay (flag bit 3 says that
//   it waited) or while it waits paused before its start. start_offset_ms is Timer_Value - dwTimeStarted.
// - name points to the source's file name; it is valid during the call only.
// - volume is the emitter's base volume x volume: without class volume (Globals), occlusion and fade.
// - occlusion is the emitter's occluder_volume (1 for 2D sounds).
// - flag bit 4 (the actor's own) is never set here: the sink compares object_or_null with the actor.
// - Rewind's offset is the time since the rewind; a rewind also ends a Stopping.
// - Stop: cut 0 when a non-looped sound reached its end or a deferred stop faded it out, 1 otherwise.
// - Globals: effects volume, psSoundVFactor, music volume, master, paused (1 while the core's pause counter is
//   above 0). master is always 1: the core does not keep the value of set_master_volume (the device sets it
//   to 0 and 1 around focus changes, which FOCUS records).
#ifndef SRM_SOUND_H
#define SRM_SOUND_H
#pragma once

#include "Sound.h"

struct SSrmSndStart {
	u32 id; const char* name; u32 flags;       // bit 0 loop, 1 2D, 2 music, 3 delayed, 4 the actor's own
	u32 start_offset_ms; float pos[3]; float volume, frequency, min_dist, max_dist, occlusion; const void* object_or_null;
};
struct ISrmSoundSink {
	virtual void Begin   (u32 timer_ms) = 0;   // once per CSoundRender_Core::update, before the walk
	virtual void Start   (const SSrmSndStart& s) = 0;
	virtual void Update  (u32 id, u32 mask, const float pos[3], float volume, float frequency, float occlusion) = 0;   // mask: 1 position, 2 volume, 4 frequency, 8 occlusion
	virtual void Rewind  (u32 id, u32 offset_ms) = 0;
	virtual void Stopping(u32 id) = 0;
	virtual void Stop    (u32 id, u32 cut) = 0;
	virtual void Globals (float v_effects, float v_factor, float v_music, float master, u32 paused) = 0;
	virtual void End     () = 0;               // the sink hands its buffer to the ring here
protected: ~ISrmSoundSink() {}
};
XRSOUND_API extern ISrmSoundSink* g_srm_snd_sink;
XRSOUND_API bool SRMSoundPresent();			// false: no sound device (-nosound, or it could not be created); HEAD tag 10

#ifdef XRSOUND_EXPORTS
// Inside xrSound only: the walk (SrmSoundSink.cpp) and the state it keeps in every emitter.
#include "SrmSoundDiff.h"

class CSoundRender_Emitter;
typedef srmd::SSndVoiceState SRMSndVoice;

void SRMSoundWalkBegin	(ISrmSoundSink* sink, u32 update_no, u32 timer_ms, int pause_counter);
void SRMSoundWalkSeen	(ISrmSoundSink* sink, CSoundRender_Emitter* emitter, u32 timer_ms);
void SRMSoundWalkGone	(ISrmSoundSink* sink, CSoundRender_Emitter* emitter);
void SRMSoundWalkEnd	(ISrmSoundSink* sink);
#endif

#endif
