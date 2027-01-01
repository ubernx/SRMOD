// The engine side of the demo's sound (SrmMixerHost.h): the sound files of the game, the OpenAL source of the preview
// and the exported makers. Nothing here runs, and no source exists, while no demo plays.
#include "stdafx.h"
#pragma hdrstop

#include "SoundRender_CoreA.h"
#include "SrmMixerHost.h"
#include "SrmOggFile.h"

namespace {

struct SOpenSound
{
	IReader*			reader;
	srmd::CSrmOggFile	ogg;
};

struct CGameSounds : srmd::IMixFiles
{
	// The length comes from a demo, and the file system joins the two without a look at the room.
	static bool Find(string_path& fn, LPCSTR root, LPCSTR id)
	{
		if (!FS.path_exist(root) || xr_strlen(FS.get_path(root)->m_Path) + xr_strlen(id) >= sizeof(fn)) return false;
		return 0 != FS.exist(fn, root, id);
	}
	virtual void* Open(const char* name, uint32_t& frames, uint32_t& rate)
	{
		// the rules of CSoundRender_Source::load
		string_path		id, fn;
		if (!name || !*name || xr_strlen(name) + 5 > sizeof(id)) return NULL;
		if (strchr(name, ':') || strstr(name, "..")) return NULL;		// it comes from a demo: never out of the two folders
		strcpy			(id, name);
		_strlwr			(id);
		if (strext(id))	*strext(id) = 0;
		strcat			(id, ".ogg");
		if (!Find(fn, "$level$", id) && !Find(fn, "$game_sounds$", id)) return NULL;
		IReader* reader	= FS.r_open(fn);
		if (!reader)	return NULL;

		SOpenSound* S	= xr_new<SOpenSound>();
		S->reader		= reader;
		if (!S->ogg.Open(reader->pointer(), u32(reader->elapsed())))
		{
			Close		(S);
			return NULL;
		}
		frames			= S->ogg.Frames();
		rate			= S->ogg.Rate();
		return S;
	}
	virtual uint32_t Read(void* file, uint32_t first, uint32_t count, short* out)
	{
		return ((SOpenSound*)file)->ogg.Read(first, count, out);
	}
	virtual void Close(void* file)
	{
		SOpenSound* S	= (SOpenSound*)file;
		IReader* reader	= S->reader;
		xr_delete		(S);					// the decoder first, it reads from the reader's memory
		FS.r_close		(reader);
	}
};

// One stereo source of the sound core's context. Stereo has no place in OpenAL: it plays as it is, under the listener's
// gain (set_master_volume) like everything else.
struct CPreviewOut : srmd::IMixOutput
{
	enum { COUNT = srmd::CSrmSoundPreview::BLOCKS };
	ALuint	source, buffer[COUNT], spare[COUNT];	// source 0: closed
	u32		spares, rate;

	CPreviewOut() : source(0), spares(0), rate(0) {}

	virtual bool Open(uint32_t hz)
	{
		Close			();
		if (!SoundRenderA || SoundRender != SoundRenderA || !SoundRenderA->bPresent) return false;	// none, or DirectSound
		alGenSources	(1, &source);
		if (!source || !alIsSource(source))			{ source = 0; return false; }
		ZeroMemory		(buffer, sizeof(buffer));
		alGenBuffers	(COUNT, buffer);
		if (!buffer[COUNT-1] || !alIsBuffer(buffer[COUNT-1]))
		{
			alDeleteSources	(1, &source);
			source		= 0;
			return false;
		}
		A_CHK			(alSourcei(source, AL_SOURCE_RELATIVE, AL_TRUE));
		A_CHK			(alSource3f(source, AL_POSITION, 0.f, 0.f, 0.f));
		A_CHK			(alSourcef(source, AL_ROLLOFF_FACTOR, 0.f));
		A_CHK			(alSourcef(source, AL_GAIN, 1.f));
		CopyMemory		(spare, buffer, sizeof(buffer));
		spares			= COUNT;
		rate			= hz;
		return true;
	}
	virtual uint32_t Queued(uint32_t& played_frames)
	{
		played_frames	= 0;
		if (!source)	return 0;
		ALint played	= 0;
		A_CHK			(alGetSourcei(source, AL_BUFFERS_PROCESSED, &played));
		for (; played>0 && spares<COUNT; --played)
		{
			A_CHK		(alSourceUnqueueBuffers(source, 1, &spare[spares]));
			++spares;
		}
		const uint32_t queued = COUNT - spares;
		if (queued)
		{
			// OpenAL measures the offset from the start of the remaining queue, in stereo frames.
			ALint offset = 0;
			A_CHK		(alGetSourcei(source, AL_SAMPLE_OFFSET, &offset));
			const uint32_t queued_frames = queued * srmd::CSrmSoundPreview::BLOCK;
			if (offset > 0) played_frames = (uint32_t)offset < queued_frames ? (uint32_t)offset : queued_frames;
		}
		return queued;
	}
	virtual void Queue(const short* stereo, uint32_t frames)
	{
		if (!source || !spares) return;
		ALuint B		= spare[--spares];
		A_CHK			(alBufferData(B, AL_FORMAT_STEREO16, stereo, ALsizei(frames*4), rate));
		A_CHK			(alSourceQueueBuffers(source, 1, &B));
		ALint state		= AL_PLAYING;
		A_CHK			(alGetSourcei(source, AL_SOURCE_STATE, &state));
		if (state!=AL_PLAYING)	A_CHK(alSourcePlay(source));		// the first block, or the queue ran dry
	}
	virtual void Close()
	{
		if (!source)	return;
		A_CHK			(alSourceStop(source));
		A_CHK			(alSourcei(source, AL_BUFFER, NULL));
		alDeleteSources	(1, &source);
		alDeleteBuffers	(COUNT, buffer);
		source			= 0;
		spares			= 0;
	}
};

CGameSounds		s_files;
CPreviewOut		s_out;

} // namespace

void SRMPreviewOutClose()	{ s_out.Close(); }

__declspec(dllexport) srmd::ISrmMixerHost* SRMMixerHostCreate()
{
	return srmd::CreateMixerHost(&s_files);
}

__declspec(dllexport) srmd::ISrmSoundPreview* SRMSoundPreviewCreate()
{
	return srmd::CreateSoundPreview(&s_files, &s_out);
}
