#pragma once

// Offline sound mixer of the srm demo system (spec I.9): mixes decoded 16 bit voices into stereo float samples
// with the loudness model of the engine's own sound code. Pure: C library only, no engine header, so that it is
// tested without the game. Needs SSE2. Not thread safe; one object per output.
//
// THE CONTROL STEP RULE
//
// The output is cut into control steps of 1/60 second: step k begins at output sample floor(k * rate / 60),
// counted from Reset. Listener and voice parameters are read ONLY when the rendering reaches the beginning of a
// step, from the arguments of the Render call that contains this sample. There the engine's per-update formulas
// run once, and the gains move in a straight line from their old to their new values until the step ends.
// Four things take effect at the beginning of a Render call instead: a new voice, a missing voice,
// SRMD_MIX_JUMP and a changed pcm address. A voice that fades out never keeps a new one waiting (when SRMD_MIX_SLOTS are
// in use, the one that is nearest to its end goes at once), so a call with the list of the call before changes nothing.
// Whole spatial loops with identical samples and phase but different positions share a corrected gain to avoid coherent
// buildup. The correction is calculated at the control step and whenever the set of playing samples changes.
//
// It follows that Render(n) equals Render(a) + Render(n - a) bit for bit, for every a, when the arguments are
// the same. It also follows that a caller that moves the listener or the voices should end a call at every
// step (SamplesToStep): then the motion has 60 points per second whatever the frame rate of the video is, and
// the sound does not depend on that frame rate.
//
// The caller decides when a voice exists. The engine cuts a pitched sound at its nominal length (dwTimeToStop), so
// the caller drops it there, with a call that ends at this sample. The end of the samples is silent by itself.
//
// The result does not depend on the x87 precision or on the rounding mode of the calling thread; both are left
// as they were.

#include <stdint.h>
#include <stdio.h>

namespace srmd {

enum
{
	SRMD_MIX_STEPS_PER_SECOND	= 60,
	SRMD_MIX_MAX_VOICES			= 256,		// that play; further ones are not started
	SRMD_MIX_SLOTS				= 512,		// with the voices that are fading out
	SRMD_MIX_FADE_DIV			= 200,		// the length of the click guard is rate / 200: 5 ms
	SRMD_MIX_MAX_SPEED			= 16,		// source frames per output sample; faster voices are held at this speed
	SRMD_MIX_MIN_RATE			= 8000,
	SRMD_MIX_MAX_RATE			= 192000
};

enum ESMixVoiceFlags
{
	SRMD_MIX_STOPPING	= 1 << 0,	// ref_sound::stop_deffered: 100 ms fade, then silent while the voice is listed
	SRMD_MIX_JUMP		= 1 << 1,	// go to 'position' now (rewind, seek); set it for one call only
	SRMD_MIX_SOUNDTRACK	= 1 << 2	// keep this slot when entering a movie
};

struct SMixVoice
{
	uint32_t		id;				// the same number is the same voice between calls
	const short*	pcm;			// may move between calls; see CSrmMixer::IsUsing for the end of its life. Null: silent, but
									// the voice goes on
	uint32_t		frames;			// length of the whole sound
	int				channels;		// 1; with 2 the channels go left and right without panning and distance
	uint32_t		rate;			// of the file, times the film speed
	bool			loop;
	bool			is2d;			// pos is relative to the listener: x right, y up, z ahead
	int64_t			position;		// source frame in 32.32 fixed point; read at the first sight of the voice and with
									// SRMD_MIX_JUMP, otherwise the mixer counts by itself. Negative: starts later
	float			pos[3];
	float			volume;			// base volume of the file x volume x class volume (effects x ducking, or music)
	float			frequency;		// limited to 0.001 .. 2 as in the engine; the film speed belongs into 'rate'
	float			min_dist, max_dist;
	float			occlusion;		// unsmoothed, 0..1; the mixer moves towards it by 1 per second. Ignored in 2D
	uint32_t		flags;
	// The decoded part: pcm points at frame win_first and holds win_count frames; 0: pcm holds the whole sound. The
	// window of a loop may go on over the end of the sound, frame 'frames' + i is then frame i. What a call needs
	// outside of the window is silent.
	uint32_t		win_first, win_count;
};

struct SMixListener
{
	float	pos[3], dir[3], up[3];	// engine axes (left handed)
	float	master;
};

class CSrmMixer
{
public:
				CSrmMixer		();
				~CSrmMixer		();

	// Forgets every voice and starts the step grid at sample 0. out_rate is limited to SRMD_MIX_MIN_RATE .. MAX_RATE.
	void		Reset			(uint32_t out_rate);
	// Cut voices immediately, including any fades, without moving the control-step grid.
	void		CutVoices		(bool keep_soundtrack);

	// Writes exactly n stereo frames. A voice starts at its full loudness, as in the engine; one that starts more than
	// 5 ms into its sound fades in over 5 ms. One that is no longer listed fades out over 5 ms.
	// Of two voices with the same id the second one is ignored. With a null 'out' everything moves on as if the sound had
	// been made, at a small part of the cost, and no pcm is read: the pre-roll of a seek.
	// Two mixers that start at different times give the same bits as soon as their voices stand at the same places: the
	// voices are added in the order of their ids, and a loudness that has come close to its target stays there. That takes
	// 4 seconds without a change of volume at most (srm_mixer_host_test).
	void		Render			(const SMixListener& listener, const SMixVoice* v, int count, float* out_interleaved, int n);

	// Output samples until the next control step begins; a whole step when the grid is at such a point.
	int			SamplesToStep	() const;

	// True while the next Render may read this memory, also for a voice that the caller has dropped: it fades out first.
	// Free samples only when this is false (or after Reset).
	bool		IsUsing			(const short* pcm) const;

	// Voices that the mixer holds, with the ones that fade out.
	int			VoiceCount		() const { return m_count; }

private:
	struct SSlot
	{
		SMixVoice	v;				// the parameters of the running step
		int64_t		pos;			// 32.32
		int64_t		step;			// 32.32 source frames per output sample
		float		smooth, occlusion, fade;	// the engine's smooth_volume, occluder_volume, fade_volume
		float		g0[2], g1[2];	// gains at the beginning and at the end of the running step
		float		mix_g0[2], mix_g1[2];	// gains after correcting coherent spatial loops
		int			env, env_dir;	// click guard, 0..m_fade
		int			input;			// index in the voice list of the running call, -1: not listed
		bool		leaving, wrapped, fresh_gain;
	};
	struct SKernel { float* h; int taps; };
	enum { KERNELS = 33, CHUNK = 256 };

				CSrmMixer		(const CSrmMixer&);
	void		operator=		(const CSrmMixer&);

	SSlot*		Insert			(int& at);
	bool		Match			(const SMixVoice* v, int count);
	void		Start			(SSlot& s, const SMixVoice& v);
	void		UpdateGains		(SSlot& s, const SMixListener& l, const float right[3]);
	void		ControlStep		(const SMixListener& l, const SMixVoice* v);
	void		CoherentGains	(bool middle);
	void		MixVoice		(SSlot& s, float* out, int n);
	const SKernel*	Kernel		(int64_t step);

	SSlot		m_slots[SRMD_MIX_SLOTS];		// at most SRMD_MIX_MAX_VOICES of them are not leaving
	int			m_count;
	uint32_t	m_rate;
	int			m_fade;							// samples of the click guard
	int			m_step_len, m_step_pos;
	uint32_t	m_step_rem;						// the part of a sample that the grid is behind, in 1/60
	SKernel		m_kernels[KERNELS];				// low passes for growing source steps, built when first needed
};

// Source frames per output sample in 32.32 fixed point, as the mixer counts them for a voice with these values.
int64_t MixSourceStep(uint32_t rate, float frequency, uint32_t out_rate);

// Stereo or mono floats to 16 bit, exact up to 0.8 of full scale; above that the peaks are bent so that they never
// reach it. No memory, so it may be called with any piece of the sound. Not-a-number becomes a full scale value.
void FloatToS16(const float* in, short* out, int samples);

// Samples per channel that belong to the first 'frames' video frames at fps_num / fps_den frames per second,
// rounded down. Frame n gets MixSamplesUpTo(n + 1) - MixSamplesUpTo(n): no drift at any length.
int64_t MixSamplesUpTo(int64_t frames, uint32_t rate, uint32_t fps_num, uint32_t fps_den);
// No frame gets more than this: the size of a buffer for one of them.
uint32_t MixSamplesMost(uint32_t rate, uint32_t fps_num, uint32_t fps_den);

// RIFF WAVE, 16 bit PCM. The two sizes in the header are written by Close; a file without Close has size 0 in them.
class CSrmWavWriter
{
public:
				CSrmWavWriter	() : m_file(0), m_data(0), m_align(0), m_ok(false) {}
				~CSrmWavWriter	() { Close(); }

	bool		Open			(const wchar_t* path, uint32_t rate, int channels);
	// False when the disk is full or the file would pass the 4 GiB of the format; nothing is written then in the second
	// case, and the file stays good with what it has.
	bool		Write			(const short* samples, uint32_t frames);
	// False if anything failed since Open, except for a refused Write.
	bool		Close			();
	uint64_t	DataBytes		() const { return m_data; }

	static bool	Fits			(uint64_t data_bytes) { return data_bytes <= 0xFFFFFFFFull - 36; }	// the RIFF size is 36 + data

private:
				CSrmWavWriter	(const CSrmWavWriter&);
	void		operator=		(const CSrmWavWriter&);

	FILE*		m_file;
	uint64_t	m_data;
	uint32_t	m_align;
	bool		m_ok;
};

} // namespace srmd
