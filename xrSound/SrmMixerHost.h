#pragma once

// The sound of a demo (spec I.9, G.7): gives the mixer, sample by sample of the film, the voices that the demo holds at
// that time, the camera as listener and the decoded sound files. Used by the render job and by the sound preview.
//
// TIME. The output starts at sample 0 with Start. At the beginning of every control step of 1/60 s (800 samples at 48000,
// 735 at 44100) the host asks its view for the demo time, the speed and the listener there. A voice starts, rewinds
// and is cut at the exact output sample of its record. A natural end can precede the last sample of a short
// notification in paced time (see List). Volume, place and pitch are read at the steps.
//
// WHAT THE OUTPUT DEPENDS ON. Only on the demo, the view and the sample number: never on how the caller cuts its calls.
// Start runs through 4 to 16 seconds of film before sample 0 without making sound, so that loudness and places are what
// they would be had the film played up to there. The samples after a seek are then bit for bit those of a film that
// played through, when both stand on the same steps (the two starts lie a whole number of 1/20 s apart). Exceptions,
// for voices that are older than the key interval in which the run-through begins:
// - the pitch changed before that interval, or the game was paused since the voice's start: the key group has the
//   place of the voice in ms and without pitch changes, so the voice may stand elsewhere in its sound.
// - more than 32 key intervals would have to be read to find the exact starts: the rest is exact to 1 ms.
// A volume that changed within the last 3 seconds may leave a difference in the last bits of a float. And when the short
// sounds that play at one time are more than the cache and the free windows hold, the ones that came last are silent.
//
// HOW MANY VOICES. All live ones while they are at most 256. Above that the 2D voices, then the 3D voices within their
// range, the nearest first, then the others. Of sounds longer than SRMD_MIX_WHOLE_FRAMES only the first 32 in this order.
// One that comes in or goes out because the listener moves is faded over 5 ms.
//
// A jump of the view's time (by more than half a step) is a cut: every voice goes to its new place over 5 ms.
// No reverse play: the view gives speed 0 and the output is silent.
//
// Pure: C library, no engine header. Nothing throws. One object belongs to one thread at a time. In xrSound.dll the
// 'new' of this code is that of the engine like everywhere else there: out of memory ends the game and gives no null.

#include <stdint.h>
#include "SrmMixer.h"

struct SSrmInterval;				// xr_3da/srm_demo/dev/SrmReaderInterval.h
struct SSrmSndGlobals;
struct SSrmVoiceTrack;
struct SSrmVoiceEvent;

namespace srmd {

enum
{
	SRMD_MIX_PREROLL_STEPS	= 240,			// control steps before sample 0 that are run through at least ..
	SRMD_MIX_PREROLL_MOST	= 960,			// .. and at most: back to the key group if it is within this
	SRMD_MIX_CACHE_BYTES	= 32 << 20,		// decoded short sounds
	SRMD_MIX_WHOLE_FRAMES	= 1 << 19,		// 11.9 s; a longer sound is decoded in a window
	SRMD_MIX_WINDOW_FRAMES	= 1 << 16,		// of one window: 128 KiB
	SRMD_MIX_LONG			= 32,			// long sounds that play at one time
	SRMD_MIX_WINDOWS		= 64			// as many again may fade out
};

// The film at the first sample of a control step.
struct SMixStep
{
	int64_t			t_q16;				// demo time in 1/65536 microseconds
	uint32_t		speed_q16;			// demo time per film time x 65536 in this step, 1/100 to 16; else silent
	uint32_t		recorded_listener;	// 1: a view that stands at the recorded player (first person, third person, follow):
										// the recorded occlusion applies. 0: a free or path camera, nothing is occluded
	SMixListener	listener;			// master: the gain of the player, 1 for a render
};

class IMixView
{
public:
	// sample: output samples since Start, at the beginning of a step; negative for the film before the start (a view
	// that has nothing there gives the times it would have, with its first camera). False: a silent step.
	virtual bool StepAt(int64_t sample, SMixStep& out) = 0;
protected:
	~IMixView() {}
};

enum EMixScene { MIX_GAME = 0, MIX_SILENT, MIX_MOVIE };

struct SMixScene
{
	EMixScene mode;
	uint32_t first_voice;	// at a disconnect, only voices started in the new menu
	bool operator!=(const SMixScene& other) const { return mode != other.mode || first_voice != other.first_voice; }
};

class IMixDemo
{
public:
	// The key interval that holds t, or null; valid until the next call (ISrmDemoReader::Interval, results IV_OK and
	// IV_LIMIT). The host asks for other intervals than that of the picture: every SSrmInterval pointer that the caller
	// took from the same reader before ISrmMixerHost::Start, ISrmMixerHost::Render or ISrmSoundPreview::Frame may be dead
	// after it. Ask the reader again.
	virtual const SSrmInterval* IntervalAt(uint64_t t_us) = 0;
	// The name of a sound without extension, or null; valid until the next call. Only a name that
	// ISrmDemoReader::DictString gives for an id of the kind sound: those are checked, and this one becomes a file name.
	virtual const char* SoundName(uint32_t dict_id) = 0;
	// Scene at t_us and its exclusive end, or UINT64_MAX if it has no known end.
	virtual SMixScene SoundScene(uint64_t, uint64_t& until_us) { until_us = UINT64_MAX; return { MIX_GAME, 0 }; }
	// Ignore a pause counter already set at take start until the first evidence of running audio.
	virtual uint64_t PauseFromUs() const { return 0; }
	// True: these replace the recorded snd_volume_eff and snd_volume_music, so that the viewer's own volumes act in a
	// demo. The recorded factor, by which the game and its scripts duck the effects, stays. Held to 0..1; a value that
	// is not finite leaves the recorded one.
	virtual bool Volumes(float& effects, float& music) const { (void)effects; (void)music; return false; }
protected:
	~IMixDemo() {}
};

// Sound files: one channel, 16 bit.
class IMixFiles
{
public:
	virtual void* Open(const char* name, uint32_t& frames, uint32_t& rate) = 0;		// null: missing or not usable
	virtual uint32_t Read(void* file, uint32_t first, uint32_t count, short* out) = 0;	// returns the frames written
	virtual void Close(void* file) = 0;
protected:
	~IMixFiles() {}
};

struct SMixHostInfo
{
	uint32_t	voices;					// alive at the current sample
	uint32_t	listed;					// given to the mixer
	uint32_t	missing_sounds;			// names of this demo without a usable file, as far as they were needed
	uint32_t	cache_bytes;			// decoded short sounds
	uint32_t	windows;				// windows in use
};

// What other modules see (xrSound exports SRMMixerHostCreate below).
class ISrmMixerHost
{
public:
	// rate: 48000 or 44100. The demo and the view must live until Stop, Release or the next Start. Asks the view for
	// steps before sample 0. Keeps the decoded sounds of the same demo object.
	// exact_starts: look for the beginning of every voice that is older than the run-through. That reads up to 32 more key
	// intervals, 1 to 2 ms each; without it such a voice stands up to 1 ms beside its place (the preview does without).
	// Ends the life of every SSrmInterval of this reader, see IMixDemo::IntervalAt.
	virtual bool	Start		(IMixDemo* demo, IMixView* view, uint32_t rate, bool exact_starts = true) = 0;
	// Writes exactly n stereo frames, full scale is 1 (FloatToS16 makes 16 bit of them). Asks for the key intervals of the
	// film that it makes, with the same effect on the caller's pointers.
	virtual void	Render		(float* out_interleaved, int n) = 0;
	// Closes every file and frees the decoded sounds. Call it before another demo is opened in the same demo object.
	virtual void	Stop		() = 0;
	virtual void	Info		(SMixHostInfo& out) const = 0;
	virtual void	Release		() = 0;
protected:
	~ISrmMixerHost() {}
};

class CSrmMixerHost : public ISrmMixerHost
{
public:
	explicit		CSrmMixerHost	(IMixFiles* files);
					~CSrmMixerHost	();

	virtual bool	Start			(IMixDemo* demo, IMixView* view, uint32_t rate, bool exact_starts = true);
	virtual void	Render			(float* out_interleaved, int n);
	virtual void	Stop			();
	virtual void	Info			(SMixHostInfo& out) const;
	virtual void	Release			();

private:
	enum { VOICES = 512 };				// E.12: live voices of a demo

	// What lasts of a voice from one key interval to the next.
	struct SVoice
	{
		uint32_t	id;
		uint32_t	sound;				// index in m_sounds
		int64_t		pos;				// source frame, 32.32, counted as the mixer counts
		int64_t		played;				// the same without pitch: the engine cuts a sound at its nominal length. -1: a loop
		int64_t		step, step1;		// per output sample, of pos and of played
		uint64_t	offset_t_us;		// the START or REWIND that pos counts from
		float		frequency;			// as of the last control step
		bool		frozen;				// existed when the game was paused
		bool		soundtrack;			// a recorded film track
		bool		tinnitus;			// actor's explosion hit, including a carried voice after a seek
		bool		jump;				// tell the mixer to go to pos
		const SSrmVoiceEvent* now;		// its state in the running segment; null outside of BeginSegment
		const SSrmVoiceTrack* track;
	};
	struct SSound						// a name of the demo
	{
		uint32_t	dict;
		uint32_t	frames, rate;		// 0 frames: not usable
		short*		pcm;				// the whole sound, or null
		uint64_t	used;				// m_tick of the last use
		bool		soundtrack;			// name belongs to the film soundtrack
		bool		tinnitus;			// file also used for other effects
	};
	struct SWindow						// the decoded part of a long sound, for one voice
	{
		void*		file;
		short*		buf;				// null: free
		uint32_t	voice;				// 0: the mixer fades it out, nobody fills it any more
		uint64_t	used;				// m_tick of the last use
		uint32_t	first, count;
	};
	struct SExact { uint32_t id; uint64_t start_us; bool found; };
	struct SFinish { SMixVoice voice; uint32_t sound, epoch; };

					CSrmMixerHost	(const CSrmMixerHost&);
	void			operator=		(const CSrmMixerHost&);

	void			Run				(float* out, int n);
	void			BeginStep		();
	void			BeginSegment	();
	bool			Paused			(const SSrmSndGlobals& globals) const;
	int				SplitAt			(const SSrmInterval& iv, int from) const;
	int64_t			TimeOf			(int i) const;
	int				SampleOf		(uint64_t t_us) const;
	int64_t			SamplesBetween	(int64_t from_q16, int64_t to_q16) const;
	void			NewVoice		(SVoice& v, const SSrmInterval& iv, const SSrmVoiceTrack& tr, const SSrmVoiceEvent& e, int i);
	void			FindStarts		(const SSrmInterval* iv, uint64_t t_us);
	void			List			(const SSrmInterval& iv, uint64_t t_us, int n);
	void			SetSteps		(SVoice& v, float frequency);
	void			Advance			(SVoice& v, int64_t n) const;
	uint32_t		Sound			(uint32_t dict);
	void			GivePcm			(SVoice& v, SMixVoice& out, int n);
	bool			Whole			(SSound& s);
	bool			Window			(SVoice& v, SMixVoice& out, int n);
	void			FreeWindow		(SWindow& w);
	void			FreeUnused		();

	IMixFiles*		m_files;
	IMixDemo*		m_demo;
	IMixView*		m_view;
	CSrmMixer		m_mixer;
	uint32_t		m_rate;
	int				m_step_len;
	int64_t			m_sample;			// of the next sample to make
	int				m_in_step;			// samples made of the running step
	int				m_seg_start, m_seg_end;	// the running segment of the step: nothing starts or ends inside
	SMixStep		m_step;
	bool			m_step_ok;			// the running step has sound
	bool			m_have_last;		// m_next_q16 is where the next step is expected
	bool			m_fresh;			// after Start and a cut: every voice is placed anew
	bool			m_dry;				// pre-roll: no sound is made or decoded
	bool			m_search;			// look for exact starts
	bool			m_paused;
	uint64_t		m_pause_from_us;		// first evidence that the pause flag represents transitions
	SMixScene		m_scene;
	int64_t			m_next_q16;
	uint64_t		m_tick;

	SVoice			m_voice[VOICES], m_voice_new[VOICES];		// in rising id order
	int				m_voices;
	SExact			m_exact[VOICES];
	int				m_exacts;
	SMixVoice		m_list[SRMD_MIX_MAX_VOICES];
	int				m_listed;
	SFinish			m_finish[SRMD_MIX_MAX_VOICES];		// 2D cues still reaching the end of their PCM
	int				m_finishing;

	SSound*			m_sounds;
	uint32_t		m_sound_count, m_sound_cap;
	uint32_t		m_missing;
	uint32_t		m_cache_bytes;
	SWindow			m_window[SRMD_MIX_WINDOWS];
};

// The preview (G.7): keeps a short queue of 20 ms blocks of the film at 1x in front of a sound device.
class IMixOutput
{
public:
	virtual bool		Open	(uint32_t rate) = 0;					// false: no device
	// Remaining blocks and the stereo frames already played since the start of that queue (zero if empty).
	virtual uint32_t	Queued	(uint32_t& played_frames) = 0;
	virtual void		Queue	(const short* stereo, uint32_t frames) = 0;	// plays on by itself
	virtual void		Close	() = 0;
protected:
	~IMixOutput() {}
};

class ISrmSoundPreview
{
public:
	// Once per frame while a demo is open, on the main thread. t_q16: the demo time on the screen (1/65536 us).
	// play_1x: the film runs forward at normal speed; anything else is silent. The listener is the camera of this frame.
	// While it plays it reads 160 ms ahead of the picture, at its start also 4 to 16 s before it: every SSrmInterval that
	// the caller holds from this reader is dead afterwards (IMixDemo::IntervalAt).
	virtual void	Frame	(IMixDemo* demo, int64_t t_q16, const SMixListener& listener, bool recorded_listener,
							 bool play_1x) = 0;
	virtual void	Stop	() = 0;				// before the demo closes: silence, frees the decoded sounds
	virtual void	Release	() = 0;
protected:
	~ISrmSoundPreview() {}
};

class CSrmSoundPreview : public ISrmSoundPreview, private IMixView
{
public:
	enum { RATE = 44100, BLOCK = RATE / 50, BLOCKS = 8 };		// 8 x 20 ms
	enum { DRIFT_US = 100000 };									// further from the picture: start again

					CSrmSoundPreview	(IMixFiles* files, IMixOutput* output);
					~CSrmSoundPreview	();

	virtual void	Frame	(IMixDemo* demo, int64_t t_q16, const SMixListener& listener, bool recorded_listener,
							 bool play_1x);
	virtual void	Stop	();
	virtual void	Release	();

private:
					CSrmSoundPreview	(const CSrmSoundPreview&);
	void			operator=			(const CSrmSoundPreview&);
	virtual bool	StepAt				(int64_t sample, SMixStep& out);
	void			Silence				();

	CSrmMixerHost	m_host;
	IMixOutput*		m_output;
	IMixDemo*		m_demo;
	int64_t			m_start_q16;		// demo time of sample 0
	int64_t			m_made;				// samples given to the output
	bool			m_playing;
	bool			m_no_device;		// until play is pressed again
	SMixListener	m_listener;
	bool			m_recorded;
};

// Release gives them back. Null without files (or output), and outside of the engine when there is no memory.
ISrmMixerHost*		CreateMixerHost		(IMixFiles* files);
ISrmSoundPreview*	CreateSoundPreview	(IMixFiles* files, IMixOutput* output);

} // namespace srmd

// Exported by xrSound. Both use the sound files of the game ($level$, $game_sounds$) and are called on the main thread;
// SRMMixerHostCreate works without a sound device.
#ifdef SRM_MIXER_HOST_PURE
#elif defined(XRSOUND_EXPORTS)
__declspec(dllexport) srmd::ISrmMixerHost*		SRMMixerHostCreate		();
__declspec(dllexport) srmd::ISrmSoundPreview*	SRMSoundPreviewCreate	();
void SRMPreviewOutClose();			// the sound core calls it before its device goes
#else
__declspec(dllimport) srmd::ISrmMixerHost*		SRMMixerHostCreate		();
__declspec(dllimport) srmd::ISrmSoundPreview*	SRMSoundPreviewCreate	();
#endif
