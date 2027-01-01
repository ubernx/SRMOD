// See SrmMixerHost.h.

#define SRM_MIXER_HOST_PURE
#include "SrmMixerHost.h"
#include "../xr_3da/srm_demo/dev/SrmReaderInterval.h"
#include "../xr_3da/srm_demo/dev/SrmPresentation.h"

#include <stdlib.h>
#include <string.h>
#include <new>
#include <xmmintrin.h>

namespace srmd {

// Demo times are whole microseconds, samples are not: a sample counts as at or after an event when it is at most this
// much before it, so that a rounded step time does not move a voice by a sample.
static const int64_t	c_eps			= 1024;				// 1/64 us
static const int64_t	c_second_us		= 1000000;
static const uint32_t	c_min_speed		= 656;				// 1/100
static const uint32_t	c_max_speed		= SRMD_MIX_MAX_SPEED << 16;
static const int		c_reach			= 24 * SRMD_MIX_MAX_SPEED + 8;	// source frames that the mixer's filter reads on each side
static const int		c_window_chunk	= 1 << 14;			// decoded ahead when a window has to move
static const uint32_t	c_always_whole	= 1 << 14;			// so short that no window can hold it as a loop
static const int		c_max_asks		= 32;				// key intervals read to find exact starts
static const uint32_t	c_max_sounds	= 1 << 14;

// SSE, so that the result does not depend on the x87 state of the caller.
static float mul(float a, float b)
{
	return _mm_cvtss_f32(_mm_mul_ss(_mm_set_ss(a), _mm_set_ss(b)));
}
static float distance(const float a[3], const float b[3])
{
	__m128 sum = _mm_setzero_ps();
	for (int i = 0; i < 3; ++i)
	{
		__m128 d = _mm_sub_ss(_mm_set_ss(a[i]), _mm_set_ss(b[i]));
		sum = _mm_add_ss(sum, _mm_mul_ss(d, d));
	}
	return _mm_cvtss_f32(_mm_sqrt_ss(sum));
}

// A present volume in the place of the recorded one. By its bits: /fp:fast may take a test for a NaN away.
static float present_volume(float v, float recorded)
{
	uint32_t bits;
	memcpy(&bits, &v, 4);
	if ((bits & 0x7f800000u) == 0x7f800000u) return recorded;
	return v < 0.f ? 0.f : v > 1.f ? 1.f : v;
}

static int64_t floor_div(int64_t a, int64_t b)		// b > 0
{
	int64_t q = a / b;
	return a % b < 0 ? q - 1 : q;
}

// a * m / d rounded down without an overflow; d below 2^41, m below 2^17
static int64_t scale(int64_t a, int64_t m, int64_t d)
{
	const int64_t q = floor_div(a, d), r = a - q * d;
	return q * m + r * m / d;
}

// The time that n output samples last, in 1/65536 us.
static int64_t samples_q16(int64_t n, uint32_t rate)
{
	const int64_t q = floor_div(n, rate), r = n - q * rate;
	return q * (c_second_us * 65536) + r * (c_second_us * 65536) / rate;
}

// The number of items at or before t in an array that rises by t_us.
template <class T> static uint32_t up_to(const T* p, uint32_t n, uint64_t t)
{
	uint32_t lo = 0, hi = n;
	while (lo < hi)
	{
		const uint32_t mid = lo + (hi - lo) / 2;
		if (p[mid].t_us <= t) lo = mid + 1;
		else hi = mid;
	}
	return lo;
}

static const SSrmVoiceTrack* find_track(const SSrmInterval& iv, uint32_t id)
{
	uint32_t lo = 0, hi = iv.voices;
	while (lo < hi)
	{
		const uint32_t mid = lo + (hi - lo) / 2;
		if (iv.voice[mid].id < id) lo = mid + 1;
		else hi = mid;
	}
	return lo < iv.voices && iv.voice[lo].id == id ? iv.voice + lo : 0;
}

// The START that a key group writes for a voice that lives already: its offset is whole ms and counts from the key group.
static bool from_key_group(const SSrmVoiceTrack& tr, const SSrmVoiceEvent& e)
{
	return (tr.flags & VOF_CARRIED) && e.offset_t_us == tr.t0_us;
}

static const SSrmSndGlobals* globals_at(const SSrmInterval& iv, uint64_t t)
{
	const uint32_t k = up_to(iv.globals, iv.globals_count, t);
	return k ? iv.globals + k - 1 : 0;
}

// ---------------------------------------------------------------------------------------------
// Life
// ---------------------------------------------------------------------------------------------

CSrmMixerHost::CSrmMixerHost(IMixFiles* files) :
	m_files(files), m_demo(0), m_view(0), m_rate(0), m_step_len(0), m_sample(0), m_in_step(0), m_seg_start(0),
	m_seg_end(0), m_step_ok(false), m_have_last(false), m_fresh(true), m_dry(false), m_search(true), m_paused(false),
	m_pause_from_us(0), m_scene(), m_next_q16(0), m_tick(1),
	m_voices(0), m_exacts(0), m_listed(0), m_finishing(0), m_sounds(0), m_sound_count(0), m_sound_cap(0), m_missing(0),
	m_cache_bytes(0)
{
	memset(&m_step, 0, sizeof(m_step));
	memset(m_window, 0, sizeof(m_window));
}

CSrmMixerHost::~CSrmMixerHost() { Stop(); }

void CSrmMixerHost::Release() { delete this; }

ISrmMixerHost* CreateMixerHost(IMixFiles* files)
{
	return files ? new (std::nothrow) CSrmMixerHost(files) : 0;
}

void CSrmMixerHost::Stop()
{
	m_mixer.Reset(48000);			// it holds no pcm any more
	for (int i = 0; i < SRMD_MIX_WINDOWS; ++i) FreeWindow(m_window[i]);
	for (uint32_t i = 0; i < m_sound_count; ++i) free(m_sounds[i].pcm);
	free(m_sounds);
	m_sounds		= 0;
	m_sound_count	= m_sound_cap = m_missing = m_cache_bytes = 0;
	m_voices		= m_listed = m_exacts = m_finishing = 0;
	m_demo			= 0;
	m_view			= 0;
}

bool CSrmMixerHost::Start(IMixDemo* demo, IMixView* view, uint32_t rate, bool exact_starts)
{
	if (!demo || !view || (rate != 48000 && rate != 44100)) return false;
	if (demo != m_demo) Stop();
	m_mixer.Reset(rate);
	for (int i = 0; i < SRMD_MIX_WINDOWS; ++i) FreeWindow(m_window[i]);

	if (!m_sounds)
	{
		m_sounds = (SSound*)calloc(256, sizeof(SSound));
		if (!m_sounds) return false;
		m_sound_cap		= 256;
		m_sound_count	= 1;				// the sound that does not exist
	}

	m_demo		= demo;
	m_view		= view;
	m_rate		= rate;
	m_search	= exact_starts;
	m_step_len	= (int)(rate / SRMD_MIX_STEPS_PER_SECOND);
	m_in_step	= m_seg_start = m_seg_end = 0;
	m_voices	= m_listed = m_finishing = 0;
	m_have_last	= false;
	m_fresh		= true;
	m_paused	= false;
	m_pause_from_us = demo->PauseFromUs();
	m_scene		= { MIX_GAME, 0 };

	// Back to the key group: there the state of every voice is known.
	int			steps = SRMD_MIX_PREROLL_STEPS;
	SMixStep	at;
	if (view->StepAt(-(int64_t)steps * m_step_len, at) && at.t_q16 >= 0 && at.speed_q16 >= c_min_speed &&
		at.speed_q16 <= c_max_speed)
	{
		const uint64_t		t = (uint64_t)at.t_q16 >> 16;
		const SSrmInterval*	iv = demo->IntervalAt(t);
		if (iv && iv->t0_us <= t)
		{
			const int64_t	since = at.t_q16 - (int64_t)(iv->t0_us << 16);
			const int64_t	more = scale(since, SRMD_MIX_STEPS_PER_SECOND, c_second_us * at.speed_q16);
			steps = more > SRMD_MIX_PREROLL_MOST - steps ? SRMD_MIX_PREROLL_MOST : steps + (int)more;
		}
	}
	m_sample	= -(int64_t)steps * m_step_len;
	m_dry		= true;
	Run(0, (steps - 1) * m_step_len);
	m_dry		= false;
	// The last step for real: a voice that ends just before sample 0 is still fading out there.
	float		unheard[48000 / SRMD_MIX_STEPS_PER_SECOND * 2];
	Run(unheard, m_step_len);
	return true;
}

void CSrmMixerHost::Info(SMixHostInfo& out) const
{
	out.voices			= (uint32_t)m_voices;
	out.listed			= (uint32_t)m_listed;
	out.missing_sounds	= m_missing;
	out.cache_bytes		= m_cache_bytes;
	out.windows			= 0;
	for (int i = 0; i < SRMD_MIX_WINDOWS; ++i) out.windows += m_window[i].buf ? 1 : 0;
}

// ---------------------------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------------------------

// Demo time of sample i of the running step.
int64_t CSrmMixerHost::TimeOf(int i) const
{
	return m_step.t_q16 + (int64_t)i * c_second_us * m_step.speed_q16 / m_rate;
}

// The first sample of the running step at or after t; may lie behind the step.
int CSrmMixerHost::SampleOf(uint64_t t_us) const
{
	const int64_t t = (int64_t)(t_us << 16) - c_eps;
	if (t <= m_step.t_q16) return 0;
	if (t > TimeOf(m_step_len)) return m_step_len;
	int i = (int)((t - m_step.t_q16) * m_rate / (c_second_us * m_step.speed_q16));
	while (TimeOf(i) < t) ++i;
	return i;
}

// Output samples from one demo time to another at the speed of this step.
int64_t CSrmMixerHost::SamplesBetween(int64_t from_q16, int64_t to_q16) const
{
	const int64_t d = to_q16 + c_eps - from_q16;
	return d <= 0 ? 0 : scale(d, m_rate, c_second_us * m_step.speed_q16);
}

// ---------------------------------------------------------------------------------------------
// Output
// ---------------------------------------------------------------------------------------------

void CSrmMixerHost::Render(float* out, int n)
{
	if (!out || n <= 0) return;
	if (!m_demo)
	{
		memset(out, 0, (size_t)n * 2 * sizeof(float));
		return;
	}
	Run(out, n);
}

void CSrmMixerHost::Run(float* out, int n)
{
	while (n > 0)
	{
		if (m_in_step == 0) BeginStep();
		if (m_in_step == m_seg_end) BeginSegment();

		int part = m_seg_end - m_in_step;
		if (part > n) part = n;
		m_mixer.Render(m_step.listener, m_list, m_listed, out, part);
		for (int i = 0; i < m_listed; ++i) m_list[i].flags &= ~(uint32_t)SRMD_MIX_JUMP;

		if (out) out += part * 2;
		n			-= part;
		m_in_step	+= part;
		m_sample	+= part;
		if (m_in_step < m_seg_end) continue;
		for (int i = 0; i < m_voices; ++i)
			if (!m_voice[i].frozen) Advance(m_voice[i], m_seg_end - m_seg_start);
		if (m_in_step == m_step_len) m_in_step = 0;
	}
}

void CSrmMixerHost::BeginStep()
{
	m_seg_start	= m_seg_end = 0;
	memset(&m_step, 0, sizeof(m_step));
	m_step_ok	= m_view->StepAt(m_sample, m_step) && m_step.speed_q16 >= c_min_speed && m_step.speed_q16 <= c_max_speed &&
		m_step.t_q16 < ((int64_t)1 << 60) && m_step.t_q16 > -((int64_t)1 << 60);
	if (!m_step_ok)
	{
		m_have_last	= false;
		m_fresh		= true;
		return;
	}
	const int64_t length = TimeOf(m_step_len) - m_step.t_q16;
	if (m_have_last)
	{
		const int64_t off = m_step.t_q16 - m_next_q16;
		if (off > length / 2 || off < -length / 2) m_fresh = true;
	}
	m_have_last	= true;
	m_next_q16	= m_step.t_q16 + length;
}

bool CSrmMixerHost::Paused(const SSrmSndGlobals& globals) const
{
	return globals.paused && globals.t_us >= m_pause_from_us;
}

// The next sample of the step at which a voice starts, rewinds or ends, or the game pauses or goes on.
int CSrmMixerHost::SplitAt(const SSrmInterval& iv, int from) const
{
	const uint64_t	now = (uint64_t)(TimeOf(from) + c_eps) >> 16;
	uint64_t		first = (uint64_t)(TimeOf(m_step_len) + c_eps) >> 16;
	if (iv.t1_us < first) first = iv.t1_us;
	for (uint32_t i = 0; i < iv.voices; ++i)
	{
		const SSrmVoiceTrack& tr = iv.voice[i];
		if (tr.t0_us >= first || tr.t1_us <= now) continue;
		if (tr.t0_us > now) first = tr.t0_us;
		else
		{
			if (tr.t1_us < first) first = tr.t1_us;
			const SSrmVoiceEvent* e = iv.voice_event + tr.ev_first;
			for (uint32_t k = up_to(e, tr.ev_count, now); k < tr.ev_count && e[k].t_us < first; ++k)
				if (e[k].kind == SND_REWIND) first = e[k].t_us;
		}
	}
	for (uint32_t k = up_to(iv.globals, iv.globals_count, now); k < iv.globals_count && iv.globals[k].t_us < first; ++k)
		if (Paused(iv.globals[k]) != m_paused) first = iv.globals[k].t_us;
	const int at = SampleOf(first);
	return at > from ? at : from + 1;
}

void CSrmMixerHost::BeginSegment()
{
	const int i = m_in_step;
	m_seg_start	= i;
	m_seg_end	= m_step_len;
	m_listed	= 0;
	++m_tick;
	FreeUnused();

	const SSrmInterval*	iv = 0;
	const int64_t		t_q16 = m_step_ok ? TimeOf(i) + c_eps : -1;
	const uint64_t		t = t_q16 < 0 ? 0 : (uint64_t)t_q16 >> 16;
	if (t_q16 >= 0)
	{
		uint64_t until = UINT64_MAX;
		const SMixScene scene = m_demo->SoundScene(t, until);
		if (scene != m_scene && (scene.mode != MIX_GAME || scene.first_voice))
		{
			m_mixer.CutVoices(scene.mode == MIX_MOVIE);
			for (int w = 0; w < SRMD_MIX_WINDOWS; ++w)
				if (m_window[w].buf && !m_mixer.IsUsing(m_window[w].buf)) FreeWindow(m_window[w]);
		}
		m_scene = scene;
		if (until > t && until <= ((uint64_t)(TimeOf(m_step_len) + c_eps) >> 16))
			m_seg_end = SampleOf(until);
		iv = m_demo->IntervalAt(t);
		if (iv && (t < iv->t0_us || t >= iv->t1_us)) iv = 0;
	}
	else if (m_step_ok && TimeOf(m_step_len) + c_eps >= 0)
		m_seg_end = SampleOf(0);
	if (m_fresh || !iv || m_scene.mode != MIX_GAME || m_scene.first_voice) m_finishing = 0;
	if (m_fresh) m_voices = 0;
	if (!iv)
	{
		m_voices	= 0;
		m_paused	= false;
		for (int w = 0; w < SRMD_MIX_WINDOWS; ++w) m_window[w].voice = 0;
		return;
	}

	FindStarts(iv, t);
	if (m_exacts)
	{
		iv = m_demo->IntervalAt(t);			// the search has asked for other ones
		if (!iv || t < iv->t0_us || t >= iv->t1_us) { m_voices = 0; return; }
	}

	const SSrmSndGlobals*	g = globals_at(*iv, t);
	const bool				paused = g && Paused(*g);
	const bool				stops = paused && !m_paused && !m_fresh, goes_on = !paused;
	m_paused = paused;

	// Both lists rise by id.
	int held = 0, count = 0;
	for (uint32_t k = 0; k < iv->voices && count < VOICES; ++k)
	{
		const SSrmVoiceTrack& tr = iv->voice[k];
		if (t < tr.t0_us || t >= tr.t1_us) continue;
		const uint32_t n = up_to(iv->voice_event + tr.ev_first, tr.ev_count, t);
		if (!n) continue;
		const SSrmVoiceEvent& e = iv->voice_event[tr.ev_first + n - 1];

		while (held < m_voices && m_voice[held].id < tr.id) ++held;
		SVoice& v = m_voice_new[count++];
		if (held < m_voices && m_voice[held].id == tr.id)
		{
			v		= m_voice[held];
			v.jump	= false;
			if (stops) v.frozen = true;
			if (goes_on) v.frozen = false;
			if (!from_key_group(tr, e) && e.offset_t_us != v.offset_t_us)		// rewound
			{
				const bool frozen = v.frozen;
				NewVoice(v, *iv, tr, e, i);
				v.frozen	= frozen;
				v.jump		= true;
			}
			else if (i == 0) SetSteps(v, e.frequency);							// the mixer reads it at the steps only
		}
		else NewVoice(v, *iv, tr, e, i);
		if (m_scene.mode == MIX_MOVIE && v.soundtrack) v.frozen = false;
		v.now	= &e;
		v.track	= &tr;
	}
	memcpy(m_voice, m_voice_new, (size_t)count * sizeof(SVoice));
	m_voices = count;

	const int split = SplitAt(*iv, i);
	if (split < m_seg_end) m_seg_end = split;
	List(*iv, t, m_seg_end - i);
	for (int k = 0; k < m_voices; ++k)
	{
		m_voice[k].now		= 0;		// the interval may go with the next call
		m_voice[k].track	= 0;
	}
	m_fresh = false;
}

// ---------------------------------------------------------------------------------------------
// Voices
// ---------------------------------------------------------------------------------------------

void CSrmMixerHost::SetSteps(SVoice& v, float frequency)
{
	const uint32_t rate = (uint32_t)((uint64_t)m_sounds[v.sound].rate * m_step.speed_q16 >> 16);
	v.frequency	= frequency;
	v.step		= MixSourceStep(rate, frequency, m_rate);
	v.step1		= MixSourceStep(rate, 1.f, m_rate);
}

void CSrmMixerHost::Advance(SVoice& v, int64_t n) const
{
	const int64_t	length = (int64_t)m_sounds[v.sound].frames << 32;
	const int64_t	most = 1 << 20;								// keeps the products in range
	if (!length) return;
	if (v.played < 0)											// a loop, see NewVoice
	{
		int64_t s = v.step;
		if (n > most)											// (n * step) % length by doubling
		{
			for (s %= length; n > 0; n >>= 1, s = s * 2 % length)
				if (n & 1) v.pos = (v.pos + s) % length;
			return;
		}
		v.pos += n * s;
		if (v.pos >= length) v.pos %= length;
		return;
	}
	for (; n > 0 && v.played < length && v.step1; n -= most)
	{
		const int64_t k = n > most ? most : n;
		v.pos		+= k * v.step;
		v.played	+= k * v.step1;
	}
}

// Places a voice that is seen for the first time (or was rewound) at sample i of the step.
void CSrmMixerHost::NewVoice(SVoice& v, const SSrmInterval& iv, const SSrmVoiceTrack& tr, const SSrmVoiceEvent& e, int i)
{
	v.sound = Sound(tr.sound);
	v.soundtrack = m_sounds[v.sound].soundtrack && (tr.flags & (VOF_2D | VOF_LOOP)) == VOF_2D;
	v.tinnitus = m_sounds[v.sound].tinnitus && IsPositionalActorOneShot(tr.flags);
	const bool	key = from_key_group(tr, e);
	int64_t		start = (int64_t)e.offset_t_us - (int64_t)e.offset_ms * 1000;		// when the sound was at its beginning
	bool		exact = false;
	if (key)
		for (int k = 0; k < m_exacts; ++k)
			if (m_exact[k].id == tr.id && m_exact[k].found)
			{
				start = (int64_t)m_exact[k].start_us;
				exact = true;
			}

	// A pause holds the voices that live at its beginning; one that starts later plays (the music of the menu).
	int64_t		until = TimeOf(i);
	bool		frozen = false;
	uint32_t	g = up_to(iv.globals, iv.globals_count, (uint64_t)(TimeOf(i) + c_eps) >> 16);
	if (g && Paused(iv.globals[g - 1]) && !(m_scene.mode == MIX_MOVIE && v.soundtrack))
	{
		while (g > 1 && Paused(iv.globals[g - 2])) --g;
		uint64_t since = iv.globals[g - 1].t_us;
		if (g == 1 && since <= iv.t0_us)						// since some time before the interval
		{
			since	= iv.t0_us;
			frozen	= key && !exact;							// no exact start: the time of the pause is missing in the offset
		}
		else frozen = e.offset_t_us < since;
		if (frozen) until = (int64_t)(since << 16);
	}

	v.id			= tr.id;
	v.pos			= 0;
	v.played		= (tr.flags & VOF_LOOP) ? -1 : 0;
	v.offset_t_us	= e.offset_t_us;
	v.frozen		= frozen;
	v.jump			= m_fresh;									// a cut: the mixer may still have this id at the old place
	v.now			= 0;
	v.track			= 0;
	SetSteps(v, e.frequency);
	Advance(v, SamplesBetween(start * 65536, until));
}

// A key group gives the offset of a voice in whole ms. Its START or REWIND stands in an earlier interval, just 'offset'
// before the key group if the game was not paused since; with it the voice gets its exact place.
void CSrmMixerHost::FindStarts(const SSrmInterval* iv, uint64_t t_us)
{
	struct SLook { uint32_t id, offset_ms; uint64_t key_us; };
	SLook	look[VOICES];
	int		looks = 0, held = 0;
	m_exacts = 0;
	if (!m_search) return;
	for (uint32_t k = 0; k < iv->voices && looks < VOICES; ++k)
	{
		const SSrmVoiceTrack& tr = iv->voice[k];
		if (!(tr.flags & VOF_CARRIED) || t_us < tr.t0_us || t_us >= tr.t1_us) continue;
		while (held < m_voices && m_voice[held].id < tr.id) ++held;
		if (held < m_voices && m_voice[held].id == tr.id) continue;
		const uint32_t n = up_to(iv->voice_event + tr.ev_first, tr.ev_count, t_us);
		if (!n || !from_key_group(tr, iv->voice_event[tr.ev_first + n - 1])) continue;
		const SSrmVoiceEvent& e = iv->voice_event[tr.ev_first + n - 1];
		if ((uint64_t)e.offset_ms * 1000 > tr.t0_us) continue;
		SLook& l	= look[looks++];
		l.id		= tr.id;
		l.offset_ms	= e.offset_ms;
		l.key_us	= tr.t0_us;
	}

	int asks = 0;
	iv = 0;
	for (int k = 0; k < looks; ++k)
	{
		SExact& x	= m_exact[m_exacts++];
		x.id		= look[k].id;
		x.start_us	= 0;
		x.found		= false;
		// the start lies in (latest - 1 ms, latest]
		const uint64_t latest = look[k].key_us - (uint64_t)look[k].offset_ms * 1000;
		for (int round = 0; round < 2 && !x.found; ++round)
		{
			const uint64_t t = round ? (latest > 999 ? latest - 999 : 0) : latest;
			if (!iv || t < iv->t0_us || t >= iv->t1_us)
			{
				if (asks == c_max_asks) break;
				++asks;
				iv = m_demo->IntervalAt(t);
				if (iv && (t < iv->t0_us || t >= iv->t1_us)) iv = 0;
			}
			else if (round) break;								// the same interval again
			const SSrmVoiceTrack* tr = iv ? find_track(*iv, x.id) : 0;
			if (!tr) continue;
			for (uint32_t n = 0; n < tr->ev_count && !x.found; ++n)
			{
				const SSrmVoiceEvent& e = iv->voice_event[tr->ev_first + n];
				if (e.kind != SND_REWIND && (e.kind != SND_START || (tr->flags & VOF_CARRIED))) continue;
				const int64_t start = (int64_t)e.offset_t_us - (int64_t)e.offset_ms * 1000;
				if (start < 0 || start > (int64_t)latest || start + 1000 <= (int64_t)latest) continue;
				x.start_us	= (uint64_t)start;
				x.found		= true;
			}
		}
	}
}

namespace {
struct SRank { uint32_t key, voice; };
const uint32_t c_out_of_range = 0x80000000u;
int __cdecl by_rank(const void* a, const void* b)
{
	const SRank& x = *(const SRank*)a;
	const SRank& y = *(const SRank*)b;
	if (x.key != y.key) return x.key < y.key ? -1 : 1;
	return x.voice < y.voice ? -1 : x.voice > y.voice ? 1 : 0;
}
}

// The voices that play, for the mixer: all of them while they are few enough, else the nearest. Voices beyond their
// range come last and not never, because the mixer lets a voice that it knows come back as the game does, from silence.
// Long sounds need a window each: the nearest get them, whoever asked first, so that a seek gives what playing gives.
void CSrmMixerHost::List(const SSrmInterval& iv, uint64_t t_us, int n)
{
	const SSrmSndGlobals*	g = globals_at(iv, t_us);
	if (m_in_step == 0 && g) m_step.listener.master = mul(m_step.listener.master, g->master);
	if (m_scene.mode == MIX_SILENT)
	{
		for (int w = 0; w < SRMD_MIX_WINDOWS; ++w) m_window[w].voice = 0;
		return;
	}

	SRank	rank[VOICES];
	int		count = 0, longs = 0;
	for (int k = 0; k < m_voices; ++k)
	{
		const SVoice&	v = m_voice[k];
		const SSound&	s = m_sounds[v.sound];
		if (v.frozen || !s.frames) continue;
		if (v.id < m_scene.first_voice || (m_scene.mode == MIX_MOVIE && !v.soundtrack)) continue;
		// over, at the nominal length also when the pitch is below 1 (dwTimeToStop)
		if (v.played >= 0 && v.played >= (int64_t)s.frames << 32) continue;
		SRank& r = rank[count++];
		r.voice	= (uint32_t)k;
		r.key	= 0;
		if (!v.tinnitus && !(v.track->flags & VOF_2D))
		{
			const float d = distance(v.now->pos, m_step.listener.pos);
			memcpy(&r.key, &d, 4);								// floats from 0 on rise as their bits do
			if (d > v.track->max_distance) r.key |= c_out_of_range;
		}
		if (s.frames > SRMD_MIX_WHOLE_FRAMES && r.key < c_out_of_range) ++longs;
	}
	if (count > SRMD_MIX_MAX_VOICES || longs > SRMD_MIX_LONG)
	{
		qsort(rank, (size_t)count, sizeof(SRank), by_rank);
		int kept = 0;
		longs = 0;
		for (int k = 0; k < count && kept < SRMD_MIX_MAX_VOICES; ++k)
		{
			const bool is_long = m_sounds[m_voice[rank[k].voice].sound].frames > SRMD_MIX_WHOLE_FRAMES;
			if (is_long && rank[k].key < c_out_of_range && ++longs > SRMD_MIX_LONG) continue;
			rank[kept++] = rank[k];
		}
		count = kept;
	}

	// eff: without the factor, for the ringing of a blast.
	float					eff = g ? g->effects : 1.f, music = g ? g->music : 1.f;
	float					now_eff = eff, now_music = music;
	if (m_demo->Volumes(now_eff, now_music))
	{
		eff		= present_volume(now_eff, eff);
		music	= present_volume(now_music, music);
	}
	const float				effects = g ? mul(eff, g->factor) : eff;

	// A natural STOP reports that the sound clock reached the end of the file. The pace map can bring
	// that report forward without changing the PCM rate. Let a notification finish, even across a key.
	// Live voices have first claim on every slot. No pointer into a past interval or PCM cache survives here.
	m_listed = count;
	int kept = 0;
	for (int k = 0; k < m_finishing && m_listed < SRMD_MIX_MAX_VOICES; ++k)
	{
		SFinish& f = m_finish[k];
		SMixVoice& v = f.voice;
		if (f.epoch != iv.epoch || v.position >= (int64_t)v.frames << 32) continue;
		if (!m_paused)
		{
			SSound& s = m_sounds[f.sound];
			SMixVoice& o = m_list[m_listed++];
			o = v;
			o.volume = mul(v.volume, effects);
			o.rate = (uint32_t)((uint64_t)s.rate * m_step.speed_q16 >> 16);
			if (!m_dry && Whole(s)) { s.used = m_tick; o.pcm = s.pcm; }
			v.position += MixSourceStep(o.rate, o.frequency, m_rate) * n;
		}
		m_finish[kept++] = f;
	}
	m_finishing = kept;

	const uint64_t end = (uint64_t)(TimeOf(m_seg_end) + c_eps) >> 16;
	for (int k = 0; k < count; ++k)
	{
		SVoice&					v = m_voice[rank[k].voice];
		const SSrmVoiceTrack&	tr = *v.track;
		const SSrmVoiceEvent&	e = *v.now;
		const SSound&			s = m_sounds[v.sound];
		SMixVoice&				o = m_list[k];
		memset(&o, 0, sizeof(o));
		o.id		= v.id;
		o.frames	= s.frames;
		o.channels	= 1;
		o.rate		= (uint32_t)((uint64_t)s.rate * m_step.speed_q16 >> 16);
		o.loop		= 0 != (tr.flags & VOF_LOOP);
		o.is2d		= v.tinnitus || (tr.flags & VOF_2D);
		o.position	= v.pos;
		// The blast ducks the world. Keep the ringing at the listener's ears (zero relative
		// offset) at the effects level without the factor even as the actor leaves the hit position.
		if (v.tinnitus)
			o.volume = mul(e.volume, eff);
		else
		{
			for (int c = 0; c < 3; ++c) o.pos[c] = e.pos[c];
			o.volume = mul(e.volume, (tr.flags & VOF_MUSIC) ? music : effects);
		}
		o.frequency	= e.frequency;
		o.min_dist	= tr.min_distance;
		o.max_dist	= tr.max_distance;
		o.occlusion	= m_step.recorded_listener ? mul((float)(int)e.occlusion, 1.f / 255.f) : 1.f;
		o.flags		= (e.stopping ? SRMD_MIX_STOPPING : 0) | (v.jump ? SRMD_MIX_JUMP : 0);
		if (v.soundtrack) o.flags |= SRMD_MIX_SOUNDTRACK;
		if (tr.t1_us <= end && (tr.flags & (VOF_2D | VOF_ACTOR | VOF_LOOP | VOF_MUSIC)) == (VOF_2D | VOF_ACTOR) &&
			!v.soundtrack && m_scene.mode == MIX_GAME && !m_scene.first_voice && s.frames <= SRMD_MIX_WHOLE_FRAMES &&
			v.step == v.step1 && v.pos == v.played && v.pos + n * v.step < (int64_t)s.frames << 32 &&
			m_finishing < SRMD_MIX_MAX_VOICES)
		{
			const SSrmVoiceEvent& stop = iv.voice_event[tr.ev_first + tr.ev_count - 1];
			if (stop.kind == SND_STOP && !stop.cut && !stop.stopping)
			{
				SFinish& f = m_finish[m_finishing++];
				f.sound = v.sound;
				f.epoch = iv.epoch;
				f.voice = o;
				f.voice.position += n * v.step;
				f.voice.volume = e.volume;
				f.voice.flags = 0;
			}
		}
		// far away: silent in the mixer, not worth the decoding; with room for the mixer's own rounding
		if (m_dry) continue;
		if (!o.is2d && distance(e.pos, m_step.listener.pos) > mul(tr.max_distance, 1.001f) + 0.01f) continue;
		GivePcm(v, o, n);
	}
	for (int w = 0; w < SRMD_MIX_WINDOWS; ++w)
		if (m_window[w].used != m_tick) m_window[w].voice = 0;
}

// ---------------------------------------------------------------------------------------------
// Sound files
// ---------------------------------------------------------------------------------------------

// Index in m_sounds; entry 0 is the sound that does not exist.
uint32_t CSrmMixerHost::Sound(uint32_t dict)
{
	for (uint32_t i = 1; i < m_sound_count; ++i)
		if (m_sounds[i].dict == dict) return i;
	if (m_sound_count == m_sound_cap)
	{
		const uint32_t	cap = m_sound_cap * 2;
		SSound*			p = cap > c_max_sounds ? 0 : (SSound*)realloc(m_sounds, cap * sizeof(SSound));
		if (!p) return 0;
		m_sounds	= p;
		m_sound_cap	= cap;
	}
	SSound& s = m_sounds[m_sound_count];
	memset(&s, 0, sizeof(s));
	s.dict = dict;
	const char* name = m_demo->SoundName(dict);
	if (name)
	{
		s.soundtrack = IsFilmTrack(name);
		s.tinnitus = !strcmp(name, kTinnitusSound);
		void* file = m_files->Open(name, s.frames, s.rate);
		if (file) m_files->Close(file);
		if (!file || s.frames >= 0x3FFFFFFF || s.rate < 4000 || s.rate > 192000) s.frames = 0;
	}
	if (!s.frames)
	{
		s.rate = 0;
		++m_missing;
	}
	return m_sound_count++;
}

void CSrmMixerHost::GivePcm(SVoice& v, SMixVoice& out, int n)
{
	SSound& s = m_sounds[v.sound];
	if (s.frames <= SRMD_MIX_WHOLE_FRAMES && Whole(s))
	{
		out.pcm	= s.pcm;
		s.used	= m_tick;
	}
	else if (s.frames <= c_always_whole || !Window(v, out, n)) out.pcm = 0;
}

// Has the whole sound decoded. False: no room in the cache, or no memory.
bool CSrmMixerHost::Whole(SSound& s)
{
	if (s.pcm) return true;
	const uint32_t bytes = s.frames * 2;
	while (m_cache_bytes + bytes > SRMD_MIX_CACHE_BYTES)
	{
		SSound* old = 0;
		for (uint32_t i = 1; i < m_sound_count; ++i)
		{
			SSound& o = m_sounds[i];
			if (o.pcm && o.used != m_tick && (!old || o.used < old->used) && !m_mixer.IsUsing(o.pcm)) old = &o;
		}
		if (!old)
		{
			if (s.frames <= c_always_whole) break;			// at most 256 play and as many fade out: 16 MiB over the limit
			return false;
		}
		free(old->pcm);
		old->pcm		= 0;
		m_cache_bytes	-= old->frames * 2;
	}
	short* pcm = (short*)malloc(bytes);
	if (!pcm) return false;
	uint32_t	frames = 0, rate = 0, got = 0;
	const char*	name = m_demo->SoundName(s.dict);
	void*		file = name ? m_files->Open(name, frames, rate) : 0;
	if (file)
	{
		got = m_files->Read(file, 0, s.frames, pcm);
		m_files->Close(file);
	}
	if (got < s.frames) memset(pcm + got, 0, (size_t)(s.frames - got) * 2);		// a damaged file
	s.pcm			= pcm;
	m_cache_bytes	+= bytes;
	return true;
}

void CSrmMixerHost::FreeWindow(SWindow& w)
{
	if (w.file) m_files->Close(w.file);
	free(w.buf);
	memset(&w, 0, sizeof(w));
}

void CSrmMixerHost::FreeUnused()
{
	for (int i = 0; i < SRMD_MIX_WINDOWS; ++i)
		if (m_window[i].buf && !m_window[i].voice && !m_mixer.IsUsing(m_window[i].buf)) FreeWindow(m_window[i]);
}

// Decodes what the next n samples of the voice need. The frames of a window count on over the end of a loop.
bool CSrmMixerHost::Window(SVoice& v, SMixVoice& out, int n)
{
	SWindow* w = 0;
	for (int i = 0; i < SRMD_MIX_WINDOWS; ++i)
	{
		SWindow& x = m_window[i];
		if (!x.buf || x.voice != v.id) continue;
		if (v.jump) x.voice = 0;				// the mixer fades the old place out of this window
		else w = &x;
	}
	if (!w)
	{
		int used = 0;
		for (int i = 0; i < SRMD_MIX_WINDOWS; ++i)
		{
			if (m_window[i].buf) ++used;
			else if (!w) w = &m_window[i];
		}
		// a short sound that the cache has no room for leaves enough of them for the long ones
		if (!w || (used >= SRMD_MIX_LONG && m_sounds[v.sound].frames <= SRMD_MIX_WHOLE_FRAMES)) return false;
		uint32_t	frames = 0, rate = 0;
		const char*	name = m_demo->SoundName(m_sounds[v.sound].dict);
		w->buf	= (short*)malloc(SRMD_MIX_WINDOW_FRAMES * sizeof(short));
		w->file	= name && w->buf ? m_files->Open(name, frames, rate) : 0;
		if (!w->file)
		{
			FreeWindow(*w);
			return false;
		}
		w->voice = v.id;
	}
	w->used = m_tick;

	// what the mixer reads in this segment, and in the 5 ms after it if the voice ends there
	const int64_t	frames = m_sounds[v.sound].frames;
	int64_t			lo = (v.pos >> 32) - c_reach;
	int64_t			hi = ((v.pos + v.step * (n + m_rate / SRMD_MIX_FADE_DIV + 1)) >> 32) + c_reach;
	if (out.loop)
	{
		if (lo < 0) { lo += frames; hi += frames; }
		if (lo < w->first && lo + frames <= (int64_t)w->first + w->count) { lo += frames; hi += frames; }
	}
	else
	{
		if (lo < 0) lo = 0;
		if (hi > frames) hi = frames;
		if (lo >= hi) return false;				// over
	}

	const int64_t end = (int64_t)w->first + w->count;
	if (lo < w->first || lo > end)
	{
		w->first	= (uint32_t)lo;
		w->count	= 0;
	}
	if (hi > (int64_t)w->first + w->count)
	{
		const uint32_t drop = (uint32_t)(lo - w->first);
		memmove(w->buf, w->buf + drop, (size_t)(w->count - drop) * sizeof(short));
		w->first	+= drop;
		w->count	-= drop;
		int64_t to = hi + c_window_chunk;
		if (!out.loop && to > frames) to = frames;
		if (to > (int64_t)w->first + SRMD_MIX_WINDOW_FRAMES) to = (int64_t)w->first + SRMD_MIX_WINDOW_FRAMES;
		while ((int64_t)w->first + w->count < to)
		{
			const int64_t	at = ((int64_t)w->first + w->count) % frames;
			int64_t			run = to - w->first - w->count;
			if (run > frames - at) run = frames - at;
			short*			dst = w->buf + w->count;
			const uint32_t	got = m_files->Read(w->file, (uint32_t)at, (uint32_t)run, dst);
			if (got < run) memset(dst + got, 0, (size_t)(run - got) * sizeof(short));
			w->count += (uint32_t)run;
		}
		if (w->first >= (uint32_t)frames) w->first -= (uint32_t)frames;
	}
	out.pcm			= w->buf;
	out.win_first	= w->first;
	out.win_count	= w->count;
	return true;
}

// ---------------------------------------------------------------------------------------------
// Preview
// ---------------------------------------------------------------------------------------------

CSrmSoundPreview::CSrmSoundPreview(IMixFiles* files, IMixOutput* output) :
	m_host(files), m_output(output), m_demo(0), m_start_q16(0), m_made(0), m_playing(false), m_no_device(false), m_recorded(false)
{
	memset(&m_listener, 0, sizeof(m_listener));
}

CSrmSoundPreview::~CSrmSoundPreview() { Stop(); }

void CSrmSoundPreview::Release() { delete this; }

ISrmSoundPreview* CreateSoundPreview(IMixFiles* files, IMixOutput* output)
{
	return files && output ? new (std::nothrow) CSrmSoundPreview(files, output) : 0;
}

void CSrmSoundPreview::Silence()
{
	if (m_playing) m_output->Close();
	m_playing = false;
}

void CSrmSoundPreview::Stop()
{
	Silence();
	m_host.Stop();
	m_demo		= 0;
	m_no_device	= false;
}

bool CSrmSoundPreview::StepAt(int64_t sample, SMixStep& out)
{
	out.t_q16				= m_start_q16 + samples_q16(sample, RATE);
	out.speed_q16			= 1 << 16;
	out.recorded_listener	= m_recorded ? 1 : 0;
	out.listener			= m_listener;
	return true;
}

void CSrmSoundPreview::Frame(IMixDemo* demo, int64_t t_q16, const SMixListener& listener, bool recorded_listener, bool play_1x)
{
	if (demo != m_demo) Stop();
	m_listener	= listener;
	m_recorded	= recorded_listener;
	if (!demo || !play_1x)
	{
		Silence();
		m_no_device = false;
		return;
	}
	if (m_no_device) return;

	m_demo = demo;
	uint32_t played_frames = 0;
	uint32_t queued = m_playing ? m_output->Queued(played_frames) : 0;
	if (m_playing)
	{
		const int64_t queue_start = m_made - (int64_t)queued * BLOCK;
		const int64_t block_start = m_start_q16 + samples_q16(queue_start, RATE);
		const int64_t heard = m_start_q16 + samples_q16(queue_start + played_frames, RATE);
		const int64_t off = t_q16 - heard;
		if (off > (int64_t)DRIFT_US * 65536 || off < -(int64_t)DRIFT_US * 65536) Silence();
		else if (t_q16 > block_start && block_start >= 0)
		{
			// A short forward seek or a late device may be within the normal drift
			// tolerance but still playing gameplay over the first frame of a cut.
			uint64_t until;
			const SMixScene scene = demo->SoundScene((uint64_t)t_q16 >> 16, until);
			if ((scene.mode != MIX_GAME || scene.first_voice) && demo->SoundScene((uint64_t)block_start >> 16, until) != scene)
				Silence();
		}
	}
	if (!m_playing)
	{
		if (!m_output->Open(RATE))
		{
			m_no_device = true;
			return;
		}
		m_playing	= true;
		m_start_q16	= t_q16;
		m_made		= 0;
		queued		= 0;
		if (!m_host.Start(demo, this, RATE, false)) return;			// nobody hears 1 ms here, and the picture waits
	}
	for (; queued < BLOCKS; ++queued)
	{
		float mix[BLOCK * 2];
		short pcm[BLOCK * 2];
		m_host.Render(mix, BLOCK);
		FloatToS16(mix, pcm, BLOCK * 2);
		m_output->Queue(pcm, BLOCK);
		m_made += BLOCK;
	}
}

} // namespace srmd
