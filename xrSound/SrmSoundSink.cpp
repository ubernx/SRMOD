// The emitter walk of the demo recorder (spec D.5 "Sound (SND)", hook 29): reads each emitter after its update
// in CSoundRender_Core::update and forwards what changed to the recorder's sink (SrmSound.h). Nothing here writes
// an emitter field the engine uses, draws a random number or changes the FPU state; the decisions are in
// SrmSoundDiff.cpp.
#include "stdafx.h"
#pragma hdrstop

#include "SrmSound.h"
#include "SoundRender_Core.h"
#include "SoundRender_Emitter.h"
#include "SoundRender_Source.h"

XRSOUND_API ISrmSoundSink* g_srm_snd_sink = NULL;

XRSOUND_API bool SRMSoundPresent()
{
	return SoundRender && SoundRender->bPresent;
}

namespace {

// Forwards the events of the walk to the sink of this update.
struct CSndForward : srmd::ISndEvents
{
	ISrmSoundSink*		sink;
	const void*			object;

	CSndForward() : sink(NULL), object(NULL) {}

	virtual void Start(uint32_t id, uint32_t flags, const srmd::SSndSeen& s)
	{
		SSrmSndStart	st;
		st.id				= id;
		st.name				= s.name;
		st.flags			= flags;
		st.start_offset_ms	= s.offset_ms;
		st.pos[0]			= s.pos[0];
		st.pos[1]			= s.pos[1];
		st.pos[2]			= s.pos[2];
		st.volume			= s.volume;
		st.frequency		= s.frequency;
		st.min_dist			= s.min_dist;
		st.max_dist			= s.max_dist;
		st.occlusion		= s.occlusion;
		st.object_or_null	= s.object;
		sink->Start			(st);
	}
	virtual void Update(uint32_t id, uint32_t mask, const float pos[3], float volume, float frequency, float occlusion)
	{
		sink->Update		(id, mask, pos, volume, frequency, occlusion);
	}
	virtual void Rewind(uint32_t id, uint32_t offset_ms)	{ sink->Rewind(id, offset_ms); }
	virtual void Stopping(uint32_t id)						{ sink->Stopping(id); }
	virtual void Stop(uint32_t id, uint32_t cut)			{ sink->Stop(id, cut); }
};

srmd::CSndWalk		s_walk;
CSndForward			s_forward;

// What the walk needs of one emitter, read after its update.
void read_emitter(CSoundRender_Emitter* E, u32 timer_ms, srmd::SSndSeen& s)
{
	typedef CSoundRender_Emitter EM;
	switch (E->state)
	{
	case EM::stStartingDelayed:
	case EM::stStartingLoopedDelayed:	s.phase = srmd::SND_WAITING; s.delayed = 1; break;
	case EM::stPlaying:
	case EM::stPlayingLooped:
	case EM::stSimulating:
	case EM::stSimulatingLooped:		s.phase = srmd::SND_RUNNING; s.delayed = 0; break;
	default:							s.phase = srmd::SND_WAITING; s.delayed = 0; break;
	}
	const BOOL loop		= E->state==EM::stStartingLoopedDelayed || E->state==EM::stStartingLooped ||
						  E->state==EM::stPlayingLooped || E->state==EM::stSimulatingLooped;
	ref_sound_data*	O	= E->owner_data._get();
	s.flags				= (loop ? srmd::SND_F_LOOP : 0) | (E->b2D ? srmd::SND_F_2D : 0) |
						  ((O && O->s_type==st_Music) ? srmd::SND_F_MUSIC : 0);
	s.offset_ms			= srmd::SndOffsetMs(timer_ms, E->dwTimeStarted);
	s.pos[0]			= E->p_source.position.x;
	s.pos[1]			= E->p_source.position.y;
	s.pos[2]			= E->p_source.position.z;
	s.volume			= E->p_source.base_volume*E->p_source.volume;
	s.frequency			= E->p_source.freq;
	s.min_dist			= E->p_source.min_distance;
	s.max_dist			= E->p_source.max_distance;
	s.occlusion			= E->occluder_volume;
	s.stopping			= E->bStopping ? 1 : 0;
	s.rewinds			= E->srm_voice.rewinds;
	s.name				= E->source ? E->source->file_name() : "";
	s.object			= O ? (const void*)O->g_object : NULL;
}

} // namespace

void SRMSoundWalkBegin(ISrmSoundSink* sink, u32 update_no, u32 timer_ms, int pause_counter)
{
	s_forward.sink		= sink;
	sink->Begin			(timer_ms);
	s_walk.Begin		(sink, update_no, timer_ms, s_forward);

	srmd::SSndGlobals	g;
	g.effects			= psSoundVEffects;
	g.factor			= psSoundVFactor;
	g.music				= psSoundVMusic;
	g.master			= 1.f;
	g.paused			= pause_counter>0 ? 1 : 0;
	if (s_walk.GlobalsChanged(g))
		sink->Globals	(g.effects, g.factor, g.music, g.master, g.paused);
}

void SRMSoundWalkSeen(ISrmSoundSink* sink, CSoundRender_Emitter* E, u32 timer_ms)
{
	VERIFY				(sink==s_forward.sink);
	srmd::SSndSeen		s;
	read_emitter		(E, timer_ms, s);
	s_walk.Seen			(E->srm_voice, s, s_forward);
}

void SRMSoundWalkGone(ISrmSoundSink* sink, CSoundRender_Emitter* E)
{
	VERIFY				(sink==s_forward.sink);
	s_walk.Gone			(E->srm_voice, E->bStopping ? 1 : 0, E->dwTimeToStop, s_forward);
}

void SRMSoundWalkEnd(ISrmSoundSink* sink)
{
	VERIFY				(sink==s_forward.sink);
	s_walk.End			(s_forward);
	sink->End			();
}
