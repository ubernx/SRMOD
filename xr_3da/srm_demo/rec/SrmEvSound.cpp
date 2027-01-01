// The sound sink of the srm demo recorder (spec C.7.9, D.3, D.5 "Sound (SND)", hook 29): the object that the emitter
// walk of xrSound calls through g_srm_snd_sink, and the recorder part that sets that pointer while a take records.
//
// The sink runs on the thread of the sound update (the secondary thread, or the main thread when the sound runs
// there). It only copies the calls of one update into one ring fact (CSndFactBuilder); the voice table, the ids of
// the file, the limits and the key state are the encoder's, on the writer thread (SrmEncSound.cpp). Nothing here
// does float arithmetic, allocates on the sound thread, draws from ::Random or touches the FPU control word.
//
// Generations. The walk starts every live voice again (new ids, STOP for the old ones) when the sink pointer differs
// from the one of its last update (P16). A take must begin with the complete set of voices, and a fact that the ring
// refused leaves the encoder with a table it cannot trust; in both cases the main thread installs the other of two
// sink objects with a new serial. The serial is in every fact, so the encoder ends what it holds when it changes.
// The sink that is about to be installed is never the one the walk used last, so it is not in the middle of an update.

#include "stdafx.h"

#include "../SRMDemo.h"
#include "../SRMDemoGame.h"
#include "SrmRecorder.h"
#include "SrmEncSound.h"
#include "SrmEncWorld.h"
#include "../../IGame_Level.h"
#include "../../../xrSound/SrmSound.h"

using namespace srmd;

namespace {

class CSoundSink;

CSoundEncoder s_encoder;					// writer thread
CSndFactBuilder s_builder;					// sound thread, after the first install
uint8_t* s_buffer = nullptr;				// kSndBuffer, allocated and touched by the main thread once
bool s_buffer_failed = false;

const void* volatile s_actor = nullptr;		// main thread writes it every frame, the sound thread compares with it
CSoundSink* volatile s_last_begun = nullptr;	// the sink of the walk's last update (sound thread)
volatile LONG s_refused = 0;				// a fact was refused while the take recorded (sound thread sets it)
u32 s_serial = 0;							// main thread

bool PushFact(void*, const void* p, uint32_t n)
{
	// SRMDemoPush refuses while no take records and while the start of a take is not in the ring.
	return SRMDemoPush(SF_EVENTS, SRMDemoStamp(), p, n) != FALSE;
}

class CSoundSink : public ISrmSoundSink
{
public:
	volatile u32 serial;		// set by the main thread before the sink is installed

	CSoundSink() : serial(0), m_serial(0) {}

	virtual void Begin(u32 timer_ms)
	{
		s_last_begun = this;
		m_serial = serial;		// one serial for all facts of one update
		s_builder.Begin(m_serial, timer_ms);
	}
	virtual void Start(const SSrmSndStart& s)
	{
		u32 flags = s.flags;
		if (s.object_or_null && s.object_or_null == s_actor)
			flags |= VOF_ACTOR;
		s_builder.Start(s.id, s.name, flags, s.start_offset_ms, s.pos, s.volume, s.frequency, s.min_dist, s.max_dist,
		                s.occlusion, (u32)(size_t)s.object_or_null);
	}
	virtual void Update(u32 id, u32 mask, const float pos[3], float volume, float frequency, float occlusion)
	{
		s_builder.Update(id, mask, pos, volume, frequency, occlusion);
	}
	virtual void Rewind(u32 id, u32 offset_ms)	{ s_builder.Rewind(id, offset_ms); }
	virtual void Stopping(u32 id)				{ s_builder.Stopping(id); }
	virtual void Stop(u32 id, u32 cut)			{ s_builder.Stop(id, cut); }
	virtual void Globals(float v_effects, float v_factor, float v_music, float master, u32 paused)
	{
		s_builder.Globals(v_effects, v_factor, v_music, master, paused);
	}
	virtual void End()
	{
		s_builder.End();
		// A refusal after the take ended is no loss: the sink is about to go.
		if (s_builder.TakeRefused() && g_srm_take_open)
			InterlockedExchange(&s_refused, 1);
	}

private:
	u32 m_serial;
};

CSoundSink s_sink[2];

void Publish(ISrmSoundSink* sink)
{
	// A full barrier: the serial of the sink is stored before the walk can see the pointer.
	InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&g_srm_snd_sink), sink);
}

const void* Actor()
{
	return g_pGameLevel ? static_cast<const void*>(g_pGameLevel->CurrentEntity()) : nullptr;
}

// Main thread: a sink the walk has not used last, with a new serial.
void Install()
{
	CSoundSink* const last = s_last_begun;
	CSoundSink* const next = last == &s_sink[0] ? &s_sink[1] : &s_sink[0];
	next->serial = ++s_serial;
	InterlockedExchange(&s_refused, 0);
	Publish(next);
}

bool Buffer()
{
	if (s_buffer)
		return true;
	if (s_buffer_failed)
		return false;
	s_buffer = static_cast<uint8_t*>(xr_malloc(kSndBuffer));
	if (!s_buffer) {
		s_buffer_failed = true;
		Msg("! srm_demos: no memory for the sound sink; takes are recorded without sound");
		return false;
	}
	// Touched here, so that the sound thread never meets a page fault in it.
	ZeroMemory(s_buffer, kSndBuffer);
	s_builder.Attach(s_buffer, kSndBuffer, PushFact, nullptr);
	return true;
}

class CSoundPart : public ISrmRecorderPart
{
public:
	CSoundPart()
	{
		// The address of the world encoder, which need not be constructed yet.
		s_encoder.Puppets(&WorldPuppets());
		// Both only store a pointer into a table that is zero before any constructor runs.
		WriterRegister(RT_SOUND, &s_encoder);
		RecorderAddPart(this);
	}
	virtual void TakeStart()
	{
		// The stream switch is read at the start of a take: HEAD tag 12 names the streams of the whole take.
		if (!g_srm_rec.rec_sound || !Buffer())
			return;
		s_actor = Actor();
		Install();
	}
	virtual void TakeEnd()
	{
		// The walk reads the pointer once per update; an update in flight finishes with the old sink, whose facts
		// SRMDemoPush refuses once no take records. The sink objects live as long as the process.
		Publish(nullptr);
	}
	virtual void FrameMove()
	{
		s_actor = Actor();
		if (s_refused && g_srm_snd_sink)
			Install();
	}
	virtual void Present(u32) {}
	virtual void EpochStart() {}
};

CSoundPart s_part;

}	// namespace
