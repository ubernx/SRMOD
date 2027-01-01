// See SrmMixer.h. Where a formula is taken from the engine, the place is named.

#include "SrmMixer.h"

#include <stdlib.h>
#include <string.h>
#include <emmintrin.h>

namespace srmd {

// All arithmetic that reaches the output goes through SSE: the x87 unit of a game thread is set to 24 bits in one
// place and 53 in another, and a value that stays in an x87 register in one call and goes through memory in the
// next would break the rule that a split changes nothing.
struct SF
{
	__m128 v;
	SF			()						{}
	SF			(float f)				: v(_mm_set_ss(f)) {}
	explicit SF	(__m128 a)				: v(a) {}
	float get	() const				{ float f; _mm_store_ss(&f, v); return f; }
};
static inline SF	operator+	(SF a, SF b)		{ return SF(_mm_add_ss(a.v, b.v)); }
static inline SF	operator-	(SF a, SF b)		{ return SF(_mm_sub_ss(a.v, b.v)); }
static inline SF	operator*	(SF a, SF b)		{ return SF(_mm_mul_ss(a.v, b.v)); }
static inline SF	operator/	(SF a, SF b)		{ return SF(_mm_div_ss(a.v, b.v)); }
static inline bool	operator<	(SF a, SF b)		{ return 0 != _mm_comilt_ss(a.v, b.v); }
static inline SF	s_min		(SF a, SF b)		{ return SF(_mm_min_ss(a.v, b.v)); }
static inline SF	s_max		(SF a, SF b)		{ return SF(_mm_max_ss(a.v, b.v)); }
static inline SF	s_sqrt		(SF a)				{ return SF(_mm_sqrt_ss(a.v)); }
static inline SF	s_int		(int i)				{ return SF(_mm_cvtsi32_ss(_mm_setzero_ps(), i)); }
static inline SF	s_clamp		(SF a, SF lo, SF hi){ return s_min(s_max(a, lo), hi); }

// Round to nearest, no denormal numbers, no exceptions, whatever the engine has set; puts the old state back.
struct SSseState
{
	unsigned old;
	SSseState	() : old(_mm_getcsr())	{ _mm_setcsr(0x1F80 | 0x8000 | 0x0040); }
	~SSseState	()						{ _mm_setcsr(old); }
};

static const float	c_dt			= 1.f / SRMD_MIX_STEPS_PER_SECOND;
static const float	c_cull			= 0.01f;		// psSoundCull
static const float	c_rolloff		= 0.75f;		// psSoundRolloff
static const int	c_taps			= 48;			// of the narrowest low pass
static const int	c_phases		= 256;
static const int	c_kernel_div	= 8;			// low passes per octave
static const int	c_max_taps		= c_taps * SRMD_MIX_MAX_SPEED;
static const int64_t c_one			= (int64_t)1 << 32;
static const uint32_t c_max_frames	= 0x3FFFFFFF;	// more than 6 hours; leaves room for positions past the end
static const int64_t c_far			= (int64_t)1 << 62;

// The values come from a file. Tested on the bits, because /fp:fast removes tests for not-a-number.
static float finite_or(float f, float other)
{
	uint32_t bits;
	memcpy(&bits, &f, 4);
	return (bits & 0x7F800000) == 0x7F800000 ? other : f;
}

static float limited(float f, float other, float lo, float hi)
{
	return s_clamp(finite_or(f, other), lo, hi).get();
}

static SMixVoice checked(const SMixVoice& in)
{
	SMixVoice v = in;
	if (v.channels != 1 && v.channels != 2) v.frames = 0;
	if (v.frames > c_max_frames) v.frames = c_max_frames;
	if (v.rate > (1u << 24)) v.rate = 1u << 24;
	if (v.position > c_far) v.position = c_far;
	if (v.position < -c_far) v.position = -c_far;
	for (int i = 0; i < 3; ++i) v.pos[i] = limited(v.pos[i], 0.f, -1e6f, 1e6f);
	v.volume	= limited(v.volume, 0.f, 0.f, 1e6f);
	v.frequency	= limited(v.frequency, 1.f, 0.001f, 2.f);		// EPS_L and 2 in CSoundRender_TargetA::fill_parameters
	v.min_dist	= limited(v.min_dist, 0.f, 0.f, 1e6f);
	v.max_dist	= limited(v.max_dist, 0.f, 0.f, 1e6f);
	v.occlusion	= limited(v.occlusion, 1.f, 0.f, 1.f);
	return v;
}

static int64_t source_step(uint32_t rate, float frequency, uint32_t out_rate)
{
	// rate is at most 2^24 and frequency at most 2 (checked), so this is exact and fits
	int64_t f = _mm_cvttss_si32((SF(frequency) * SF(268435456.f)).v);	// 2^28
	int64_t s = (((int64_t)rate * f) << 4) / (int64_t)out_rate;
	const int64_t most = SRMD_MIX_MAX_SPEED * c_one;
	return s > most ? most : s;
}

int64_t MixSourceStep(uint32_t rate, float frequency, uint32_t out_rate)
{
	if (!out_rate) return 0;
	return source_step(rate > (1u << 24) ? 1u << 24 : rate, limited(frequency, 1.f, 0.001f, 2.f), out_rate);
}

// ---------------------------------------------------------------------------------------------
// The low passes: windowed sinc (Kaiser, about 80 dB), c_phases positions between two source frames, linear between
// the positions. A step above one source frame needs a lower corner and as many more taps.
// ---------------------------------------------------------------------------------------------

static SF sin_pi(SF x)	// |x| <= 0.5
{
	SF y = x * SF(3.14159265f), q = y * y;
	return y * (SF(1.f) - q * (SF(1.f / 6.f) - q * (SF(1.f / 120.f) - q * (SF(1.f / 5040.f) - q * (SF(1.f / 362880.f)
		- q * SF(1.f / 39916800.f))))));
}

static SF bessel_i0(SF x)
{
	SF sum = 1.f, term = 1.f, q = x * x * SF(0.25f);
	for (int k = 1; k < 24; ++k)
	{
		term = term * q / s_int(k * k);
		sum = sum + term;
	}
	return sum;
}

const CSrmMixer::SKernel* CSrmMixer::Kernel(int64_t step)
{
	// 2^(i / 8)
	static const float c_root[c_kernel_div] = { 1.f, 1.09050773f, 1.18920712f, 1.29683955f, 1.41421356f, 1.54221083f,
		1.68179283f, 1.83400809f };
	int		index = 0;
	SF		scale = 1.f;
	for (; index < KERNELS; ++index)
	{
		scale = SF(c_root[index % c_kernel_div]) * s_int(1 << (index / c_kernel_div));
		// 2^20 parts are enough here and keep the number in 32 bits
		if ((step >> 12) <= (int64_t)_mm_cvttss_si32((scale * SF(1048576.f)).v)) break;
	}
	if (index == KERNELS) --index;

	SKernel& k = m_kernels[index];
	if (k.h) return &k;

	int			taps	= ((int)_mm_cvttss_si32((scale * s_int(c_taps)).v) + 7) & ~7;
	if (taps > c_max_taps) taps = c_max_taps;
	float*		h		= (float*)_mm_malloc((c_phases + 1) * taps * sizeof(float), 16);
	if (!h) return 0;

	const SF	corner	= SF(0.92f) / scale;			// in half source rates
	const SF	beta	= 8.f;
	const SF	norm	= SF(1.f) / bessel_i0(beta);
	const int	half	= taps / 2;
	for (int p = 0; p <= c_phases; ++p)
	{
		float*	row = h + p * taps;
		SF		sum = 0.f;
		for (int j = 0; j < taps; ++j)
		{
			SF	x = s_int((j - (half - 1)) * c_phases - p) * SF(1.f / c_phases);
			SF	w = x / s_int(half);
			SF	in = s_max(SF(1.f) - w * w, 0.f);
			SF	value = bessel_i0(beta * s_sqrt(in)) * norm * corner;
			SF	a = x * corner;
			int	n = _mm_cvtss_si32(a.v);					// nearest, the state is set by SSseState
			if (SF(1e-6f) < s_max(a, SF(0.f) - a))
			{
				SF s = sin_pi(a - s_int(n)) / (a * SF(3.14159265f));
				value = value * ((n & 1) ? SF(0.f) - s : s);
			}
			row[j] = value.get();
			sum = sum + value;
		}
		SF gain = SF(1.f) / sum;							// the same loudness at every position
		for (int j = 0; j < taps; ++j) row[j] = (SF(row[j]) * gain).get();
	}
	k.h		= h;
	k.taps	= taps;
	return &k;
}

// ---------------------------------------------------------------------------------------------
// Voices
// ---------------------------------------------------------------------------------------------

CSrmMixer::CSrmMixer()
{
	memset(m_kernels, 0, sizeof(m_kernels));
	Reset(48000);
}

CSrmMixer::~CSrmMixer()
{
	for (int i = 0; i < KERNELS; ++i)
		if (m_kernels[i].h) _mm_free(m_kernels[i].h);
}

void CSrmMixer::Reset(uint32_t out_rate)
{
	if (out_rate < SRMD_MIX_MIN_RATE) out_rate = SRMD_MIX_MIN_RATE;
	if (out_rate > SRMD_MIX_MAX_RATE) out_rate = SRMD_MIX_MAX_RATE;
	m_count		= 0;
	m_rate		= out_rate;
	m_fade		= (int)(out_rate / SRMD_MIX_FADE_DIV);
	m_step_len	= (int)(out_rate / SRMD_MIX_STEPS_PER_SECOND);
	m_step_rem	= out_rate % SRMD_MIX_STEPS_PER_SECOND;
	m_step_pos	= 0;
}

int CSrmMixer::SamplesToStep() const { return m_step_len - m_step_pos; }

void CSrmMixer::CutVoices(bool keep_soundtrack)
{
	if (!keep_soundtrack)
	{
		m_count = 0;
		return;
	}
	int kept = 0;
	for (int i = 0; i < m_count; ++i)
		if (m_slots[i].v.flags & SRMD_MIX_SOUNDTRACK)
		{
			if (kept != i) m_slots[kept] = m_slots[i];
			++kept;
		}
	m_count = kept;
}

bool CSrmMixer::IsUsing(const short* pcm) const
{
	for (int i = 0; i < m_count; ++i)
		if (m_slots[i].v.pcm == pcm) return true;
	return false;
}

void CSrmMixer::Start(SSlot& s, const SMixVoice& v)
{
	s.v			= v;
	s.pos		= v.position;
	s.step		= source_step(v.rate, v.frequency, m_rate);
	s.leaving	= false;
	// The engine starts a sound without a ramp, and the attack of a shot needs that. In the middle of a sound it clicks.
	bool middle	= v.position >= ((int64_t)v.rate << 32) / SRMD_MIX_FADE_DIV;
	s.env		= middle ? 0 : m_fade;
	s.env_dir	= middle ? 1 : 0;
	s.wrapped	= v.position > 0;
	if (v.loop && v.frames && s.pos > 0) s.pos %= (int64_t)v.frames << 32;
}

// Makes room for a slot. The slots stand in the order of their ids, because the order of a float sum is part of its
// result and may not depend on when a voice was first seen.
// When all are taken, at least SRMD_MIX_SLOTS - SRMD_MIX_MAX_VOICES of them fade out, and the quietest of those goes: 'at'
// moves with the slots behind it.
CSrmMixer::SSlot* CSrmMixer::Insert(int& at)
{
	if (m_count == SRMD_MIX_SLOTS)
	{
		int gone = -1;
		for (int i = 0; i < m_count; ++i)
			if (m_slots[i].leaving && (gone < 0 || m_slots[i].env < m_slots[gone].env)) gone = i;
		--m_count;
		memmove(m_slots + gone, m_slots + gone + 1, (size_t)(m_count - gone) * sizeof(SSlot));
		if (gone < at) --at;
	}
	memmove(m_slots + at + 1, m_slots + at, (size_t)(m_count - at) * sizeof(SSlot));
	++m_count;
	return m_slots + at;
}

// Pairs the list of this call with the voices held from the last one.
bool CSrmMixer::Match(const SMixVoice* v, int count)
{
	int playing = 0;
	bool changed = false;
	for (int i = 0; i < m_count; ++i)
	{
		SSlot& s = m_slots[i];
		s.input = -1;
		if (s.leaving) continue;
		for (int k = 0; k < count; ++k)
			if (v[k].id == s.v.id) { s.input = k; break; }
		if (s.input < 0)
		{
			changed		= true;
			s.leaving	= true;
			s.env_dir	= -1;
			continue;
		}
		++playing;
		const SMixVoice& in = v[s.input];
		if (in.flags & SRMD_MIX_JUMP)
		{
			changed = true;
			SSlot* old	= Insert(i);				// the old place fades out on its own
			*old		= old[1];
			old->leaving = true;
			old->env_dir = -1;
			old->input	= -1;
			++i;
			Start(m_slots[i], checked(in));
			m_slots[i].fresh_gain = true;
		}
		else
		{
			SMixVoice c	= checked(in);
			if (s.v.pcm != c.pcm || s.v.frames != c.frames || s.v.channels != c.channels || s.v.win_count != c.win_count)
			{
				changed = true;
				s.fresh_gain = true;
			}
			s.v.pcm		= c.pcm;
			s.v.frames	= c.frames;
			s.v.channels= c.channels;
			s.v.win_first = c.win_first;
			s.v.win_count = c.win_count;
			s.v.flags = (s.v.flags & ~(uint32_t)SRMD_MIX_SOUNDTRACK) | (c.flags & SRMD_MIX_SOUNDTRACK);
		}
	}
	for (int k = 0; k < count && playing < SRMD_MIX_MAX_VOICES; ++k)
	{
		bool known = false;
		for (int i = 0; i < m_count && !known; ++i)
			known = !m_slots[i].leaving && m_slots[i].v.id == v[k].id;
		if (known) continue;
		int at = m_count;
		while (at > 0 && m_slots[at - 1].v.id > v[k].id) --at;
		SSlot& s = *Insert(at);
		changed = true;
		++playing;
		Start(s, checked(v[k]));
		s.input = k;
		s.smooth = -1.f;		// new: gets its first gains in Render
		s.g1[0] = s.g1[1] = 0.f;
		s.mix_g1[0] = s.mix_g1[1] = 0.f;
		s.fresh_gain = true;
	}
	return changed;
}

// One sound update of the engine (CSoundRender_Emitter::update_culling, 1/60 s) and the gains that OpenAL makes of it.
void CSrmMixer::UpdateGains(SSlot& s, const SMixListener& l, const float right[3])
{
	const SMixVoice&	v = s.v;
	const bool			flat = v.is2d;
	const bool			first = s.smooth < 0.f;
	SF					rel[3];
	for (int i = 0; i < 3; ++i) rel[i] = flat ? SF(v.pos[i]) : SF(v.pos[i]) - SF(l.pos[i]);
	SF					dist = s_sqrt(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
	const SF			volume = v.volume;

	if (first)
	{
		// stStarting: the loudness begins at its full value, not at zero
		s.occlusion	= flat ? 1.f : v.occlusion;
		s.fade		= 1.f;
		s.smooth	= (volume * SF(s.occlusion)).get();
	}

	const bool			stopping = 0 != (v.flags & SRMD_MIX_STOPPING);
	bool				down = stopping;
	bool				out_of_range = false;
	if (flat) s.occlusion = 1.f;
	else
	{
		// The engine stops here for a voice out of range and keeps the occlusion and the fade of the moment it went out. Here
		// both go on unheard, so that a voice that comes back sounds the same after a seek.
		out_of_range = SF(v.max_dist) < dist;
		SF	att = SF(0.f) < dist ? s_min(SF(v.min_dist) / (SF(c_rolloff) * dist), 1.f) : SF(1.f);
		if (att * volume < SF(c_cull)) down = true;
		SF	diff = SF(v.occlusion) - SF(s.occlusion);			// volume_lerp, 1 per second
		s.occlusion = (SF(s.occlusion) + s_clamp(diff, SF(0.f) - SF(c_dt), c_dt)).get();
	}

	SF gain = 0.f;
	SF fade_step = SF(10.f * c_dt);
	s.fade = s_clamp(SF(s.fade) + (down ? SF(0.f) - fade_step : fade_step), 0.f, 1.f).get();
	if (out_of_range) s.smooth = 0.f;							// silent at once; comes back from zero
	else
	{
		if (stopping && s.fade < 1e-6f) s.smooth = 0.f;			// the engine deletes the emitter here
		else
		{
			const SF target = volume * SF(s.occlusion) * SF(s.fade);
			s.smooth = (SF(0.9f) * SF(s.smooth) + SF(0.1f) * target).get();
			// The steps end a few float places beside the target, and where depends on the way: the last millionth is
			// taken at once, so that a voice sounds the same after a seek.
			SF rest = SF(s.smooth) - target;
			if (!(target * SF(1e-6f) < s_max(rest, SF(0.f) - rest))) s.smooth = target.get();
			if (!(s.smooth < c_cull)) gain = s_min(s.smooth, 1.f);
		}
	}

	if (v.channels == 2) gain = gain * SF(l.master);
	else
	{
		// AL_INVERSE_DISTANCE_CLAMPED, the default model; it also holds for 2D voices, at their own small distance
		SF ref = v.min_dist;
		if (SF(0.f) < ref && !(SF(v.max_dist) < ref))
		{
			SF d = s_clamp(dist, ref, v.max_dist);
			gain = gain * (ref / (ref + SF(c_rolloff) * (d - ref)));
		}
		gain = gain * SF(l.master);
	}

	s.g0[0] = s.g1[0];
	s.g0[1] = s.g1[1];
	if (v.channels == 2) s.g1[0] = s.g1[1] = gain.get();
	else
	{
		// Constant power by the sine of the azimuth: the share of the way that goes to the right. Unlike the angle itself it
		// has no jump for a voice that passes overhead.
		SF side = flat ? rel[0] : rel[0] * SF(right[0]) + rel[1] * SF(right[1]) + rel[2] * SF(right[2]);
		side = SF(1e-4f) < dist ? s_clamp(side / dist, -1.f, 1.f) : SF(0.f);
		s.g1[0] = (gain * s_sqrt(SF(0.5f) * (SF(1.f) - side))).get();
		s.g1[1] = (gain * s_sqrt(SF(0.5f) * (SF(1.f) + side))).get();
	}
	if (first)
	{
		s.g0[0] = s.g1[0];
		s.g0[1] = s.g1[1];
	}
}

static void listener_right(const SMixListener& l, float right[3])
{
	// up x dir is right in the engine's left handed axes
	SF r[3];
	for (int i = 0; i < 3; ++i)
	{
		int a = (i + 1) % 3, b = (i + 2) % 3;
		r[i] = SF(l.up[a]) * SF(l.dir[b]) - SF(l.up[b]) * SF(l.dir[a]);
	}
	SF len = s_sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
	for (int i = 0; i < 3; ++i) right[i] = SF(1e-6f) < len ? (r[i] / len).get() : 0.f;
}

void CSrmMixer::ControlStep(const SMixListener& l, const SMixVoice* v)
{
	float right[3];
	listener_right(l, right);
	for (int i = 0; i < m_count; ++i)
	{
		SSlot& s = m_slots[i];
		if (s.leaving)
		{
			s.g0[0] = s.g1[0];
			s.g0[1] = s.g1[1];
			s.mix_g0[0] = s.mix_g1[0];
			s.mix_g0[1] = s.mix_g1[1];
			continue;
		}
		s.v		= checked(v[s.input]);
		s.step	= source_step(s.v.rate, s.v.frequency, m_rate);
		UpdateGains(s, l, right);
	}
	CoherentGains(false);
}

// Replaying virtual emitters advances them all on the same sample clock. Identical spatial loops started together
// can therefore sum in perfect phase, even when they come from many separate places. The live sound device starts
// its targets independently, including when a simulated emitter enters range. Limit the magnitude of the common
// waveform's stereo gain to that of its loudest emitter, retaining the summed direction. The engine's individual
// gains and the positions are unchanged. Collocated copies, 2D tracks, one-shots and independent phases still sum.
void CSrmMixer::CoherentGains(bool middle)
{
	bool grouped[SRMD_MIX_SLOTS] = {};
	for (int i = 0; i < m_count; ++i)
	{
		SSlot& s = m_slots[i];
		if (s.leaving) { grouped[i] = true; continue; }
		if (s.fresh_gain)
		{
			memcpy(s.mix_g0, s.g0, sizeof(s.g0));
			memcpy(s.mix_g1, s.g1, sizeof(s.g1));
		}
		else if (!middle)
		{
			memcpy(s.mix_g0, s.mix_g1, sizeof(s.mix_g0));
			memcpy(s.mix_g1, s.g1, sizeof(s.g1));
		}
		if (!s.v.loop || s.v.is2d || s.v.channels != 1 || !s.v.pcm || !s.v.frames || s.v.win_count ||
			(s.g0[0] == 0.f && s.g0[1] == 0.f && s.g1[0] == 0.f && s.g1[1] == 0.f))
			grouped[i] = true;
	}
	for (int i = 0; i < m_count; ++i)
	{
		if (grouped[i]) continue;
		const SSlot& s = m_slots[i];
		int group[SRMD_MIX_MAX_VOICES];
		int count = 0;
		bool separate = false, existing = false;
		SF sum[2][2] = { { 0.f, 0.f }, { 0.f, 0.f } };
		SF most[2] = { 0.f, 0.f };
		for (int k = i; k < m_count; ++k)
		{
			const SSlot& a = m_slots[k];
			if (grouped[k] || a.v.pcm != s.v.pcm || a.v.frames != s.v.frames || a.pos != s.pos || a.step != s.step || a.wrapped != s.wrapped)
				continue;
			grouped[k] = true;
			group[count++] = k;
			separate = separate || a.v.pos[0] != s.v.pos[0] || a.v.pos[1] != s.v.pos[1] || a.v.pos[2] != s.v.pos[2];
			existing = existing || !a.fresh_gain;
			const float* gain[2] = { a.g0, a.g1 };
			for (int j = 0; j < 2; ++j)
			{
				const SF l = gain[j][0], r = gain[j][1];
				sum[j][0] = sum[j][0] + l;
				sum[j][1] = sum[j][1] + r;
				most[j] = s_max(most[j], l * l + r * r);
			}
		}
		if (!separate) continue;
		SF scale[2];
		for (int j = 0; j < 2; ++j)
		{
			const SF total = sum[j][0] * sum[j][0] + sum[j][1] * sum[j][1];
			scale[j] = most[j] < total ? s_sqrt(most[j] / total) : SF(1.f);
		}
		for (int k = 0; k < count; ++k)
		{
			SSlot& a = m_slots[group[k]];
			// The previous gain of a surviving voice holds across a change of membership. A newcomer of a group
			// already playing comes in from zero at the next control step, when the other gains adjust with it.
			// This also gives a voice that is leaving time to fade out before the survivors return to full gain.
			for (int c = 0; c < 2; ++c)
			{
				if (a.fresh_gain) a.mix_g0[c] = existing ? 0.f : (SF(a.g0[c]) * scale[0]).get();
				if (!middle || a.fresh_gain) a.mix_g1[c] = middle && existing ? 0.f : (SF(a.g1[c]) * scale[1]).get();
			}
		}
	}
	for (int i = 0; i < m_count; ++i) m_slots[i].fresh_gain = false;
}

// Copies the source frames from 'first' on as floats, with silence outside of the sound or with the loop closed.
static void fetch(const SMixVoice& v, int64_t first, int count, bool wrapped, float* out)
{
	const int64_t	frames = v.frames;
	const int		ch = v.channels;
	int				i = 0;
	while (i < count)
	{
		int64_t at = first + i;
		if (v.loop && (wrapped || at >= 0))
		{
			at %= frames;
			if (at < 0) at += frames;
		}
		int64_t run = count - i;
		if (at < 0 || at >= frames)
		{
			if (at < 0 && run > -at) run = -at;
			memset(out + i * ch, 0, (size_t)run * ch * sizeof(float));
			i += (int)run;
			continue;
		}
		if (run > frames - at) run = frames - at;
		int64_t held = at;									// index in pcm
		if (v.win_count)
		{
			if (v.loop && at < v.win_first) held += frames;
			held -= v.win_first;
			if (held < 0 || held >= v.win_count)
			{
				if (at < v.win_first && run > v.win_first - at) run = v.win_first - at;
				memset(out + i * ch, 0, (size_t)run * ch * sizeof(float));
				i += (int)run;
				continue;
			}
			if (run > v.win_count - held) run = v.win_count - held;
		}
		const short*	src = v.pcm + held * ch;
		float*			dst = out + i * ch;
		int				left = (int)run * ch;
		for (; left >= 4; left -= 4, src += 4, dst += 4)
		{
			__m128i x = _mm_loadl_epi64((const __m128i*)src);
			_mm_storeu_ps(dst, _mm_cvtepi32_ps(_mm_srai_epi32(_mm_unpacklo_epi16(x, x), 16)));
		}
		for (; left > 0; --left, ++src, ++dst) _mm_store_ss(dst, _mm_cvtsi32_ss(_mm_setzero_ps(), *src));
		i += (int)run;
	}
}

static inline SF h_sum(__m128 a)
{
	__m128 b = _mm_add_ps(a, _mm_movehl_ps(a, a));
	return SF(_mm_add_ss(b, _mm_shuffle_ps(b, b, 1)));
}

void CSrmMixer::MixVoice(SSlot& s, float* out, int n)
{
	const SMixVoice&	v = s.v;
	const int64_t		pos0 = s.pos;
	const int			env0 = s.env;
	const bool			wrapped0 = s.wrapped;
	const int64_t		length = (int64_t)v.frames << 32;

	// advance first, the early ways out are many
	s.pos += s.step * n;
	// the limit keeps the sum in range; a loop comes back by itself below, and may not stand still before that
	if (!(v.loop && length) && s.pos > c_far) s.pos = c_far;
	// The filter looks back, and before the first lap of a loop there is silence: the first lap is counted on until
	// the filter cannot see its beginning any more.
	if (v.loop && length && s.pos >= length && (s.wrapped || s.pos >= c_max_taps * c_one))
	{
		s.pos %= length;
		s.wrapped = true;
	}
	if (s.env_dir)
	{
		s.env += s.env_dir * n;
		if (s.env >= m_fade) { s.env = m_fade; if (s.env_dir > 0) s.env_dir = 0; }
		if (s.env < 0) s.env = 0;
	}
	if (!out || !v.pcm || !v.frames || !s.step) return;
	if (s.g0[0] == 0.f && s.g0[1] == 0.f && s.g1[0] == 0.f && s.g1[1] == 0.f) return;

	const int			ch = v.channels;
	const bool			direct = s.step == c_one && 0 == (uint32_t)pos0;
	const SKernel*		k = direct ? 0 : Kernel(s.step);
	if (!direct && !k) return;

	const int			before = direct ? 0 : k->taps / 2 - 1;
	const int			after = direct ? 0 : k->taps / 2;
	const int64_t		first = (pos0 >> 32) - before;
	const int64_t		last = ((pos0 + s.step * (n - 1)) >> 32) + after;
	if (last < 0 || (!v.loop && first >= (int64_t)v.frames)) return;

	// the longest way through the source, the taps, and room for the stereo pair
	float				src[(CHUNK * SRMD_MIX_MAX_SPEED + c_max_taps + 8) * 2];
	float				wet[2][CHUNK];
	fetch(v, first, (int)(last - first) + 1, wrapped0, src);

	if (direct)
	{
		for (int c = 0; c < ch; ++c)
			for (int i = 0; i < n; ++i) wet[c][i] = src[i * ch + c];
	}
	else
	{
		const int	taps = k->taps;
		int64_t		pos = pos0;
		for (int i = 0; i < n; ++i, pos += s.step)
		{
			const float*	x = src + ((pos >> 32) - before - first) * ch;
			uint32_t		frac = (uint32_t)pos;
			const float*	h0 = k->h + (frac >> 24) * taps;
			const float*	h1 = h0 + taps;
			SF				t = s_int((int)(frac & 0xFFFFFF)) * SF(1.f / 16777216.f);
			__m128			a0 = _mm_setzero_ps(), a1 = a0;
			if (ch == 1)
			{
				for (int j = 0; j < taps; j += 4)
				{
					__m128 y = _mm_loadu_ps(x + j);
					a0 = _mm_add_ps(a0, _mm_mul_ps(y, _mm_load_ps(h0 + j)));
					a1 = _mm_add_ps(a1, _mm_mul_ps(y, _mm_load_ps(h1 + j)));
				}
				SF r0 = h_sum(a0), r1 = h_sum(a1);
				wet[0][i] = (r0 + t * (r1 - r0)).get();
			}
			else
			{
				__m128	b0 = a0, b1 = a0;
				for (int j = 0; j < taps; j += 4)
				{
					__m128 lo = _mm_loadu_ps(x + j * 2), hi = _mm_loadu_ps(x + j * 2 + 4);
					__m128 l = _mm_shuffle_ps(lo, hi, _MM_SHUFFLE(2, 0, 2, 0));
					__m128 r = _mm_shuffle_ps(lo, hi, _MM_SHUFFLE(3, 1, 3, 1));
					__m128 c0 = _mm_load_ps(h0 + j), c1 = _mm_load_ps(h1 + j);
					a0 = _mm_add_ps(a0, _mm_mul_ps(l, c0));
					a1 = _mm_add_ps(a1, _mm_mul_ps(l, c1));
					b0 = _mm_add_ps(b0, _mm_mul_ps(r, c0));
					b1 = _mm_add_ps(b1, _mm_mul_ps(r, c1));
				}
				SF r0 = h_sum(a0), r1 = h_sum(a1), q0 = h_sum(b0), q1 = h_sum(b1);
				wet[0][i] = (r0 + t * (r1 - r0)).get();
				wet[1][i] = (q0 + t * (q1 - q0)).get();
			}
		}
	}

	// Every gain is worked out from the sample's number in the step, never summed up, so that the place where a call
	// ends cannot show.
	const SF	inv = SF(1.f) / s_int(m_step_len);
	const SF	unit = 1.f / 32768.f;
	const SF	gl = s.mix_g0[0], dl = SF(s.mix_g1[0]) - gl;
	const SF	gr = s.mix_g0[1], dr = SF(s.mix_g1[1]) - gr;
	const SF	env_inv = SF(1.f) / s_int(m_fade);
	const bool	guarded = env0 < m_fade || s.env < m_fade;
	const float*	wl = wet[0];
	const float*	wr = wet[ch - 1];
	for (int i = 0; i < n; ++i)
	{
		SF g = unit;
		if (guarded)
		{
			int e = env0 + (s.env_dir < 0 ? -i : i);
			e = e < 0 ? 0 : e > m_fade ? m_fade : e;
			if (e < m_fade) g = g * s_int(e) * env_inv;		// m_fade * env_inv is not always 1, and not every call multiplies
		}
		SF t = s_int(m_step_pos + i) * inv;
		out[i * 2]		= (SF(out[i * 2])	  + SF(wl[i]) * ((gl + dl * t) * g)).get();
		out[i * 2 + 1]	= (SF(out[i * 2 + 1]) + SF(wr[i]) * ((gr + dr * t) * g)).get();
	}
}

void CSrmMixer::Render(const SMixListener& listener, const SMixVoice* v, int count, float* out, int n)
{
	if (n <= 0) return;
	SSseState state;
	if (out) memset(out, 0, (size_t)n * 2 * sizeof(float));

	SMixListener l = listener;
	for (int i = 0; i < 3; ++i)
	{
		l.pos[i]	= limited(l.pos[i], 0.f, -1e6f, 1e6f);
		l.dir[i]	= limited(l.dir[i], 0.f, -1e6f, 1e6f);
		l.up[i]		= limited(l.up[i], 0.f, -1e6f, 1e6f);
	}
	l.master = limited(l.master, 1.f, 0.f, 1e6f);

	const bool changed = Match(v, count < 0 ? 0 : count);
	if (m_step_pos)		// a voice that comes in the middle of a step does not wait for the next one
	{
		float right[3];
		listener_right(l, right);
		for (int i = 0; i < m_count; ++i)
			if (m_slots[i].smooth < 0.f) UpdateGains(m_slots[i], l, right);
		if (changed) CoherentGains(true);
	}

	while (n > 0)
	{
		if (m_step_pos == 0) ControlStep(l, v);
		int part = m_step_len - m_step_pos;
		if (part > n) part = n;
		if (part > CHUNK) part = CHUNK;
		for (int i = 0; i < m_count; ++i) MixVoice(m_slots[i], out, part);

		int kept = 0;
		for (int i = 0; i < m_count; ++i)
		{
			if (m_slots[i].leaving && m_slots[i].env == 0) continue;
			if (kept != i) m_slots[kept] = m_slots[i];
			++kept;
		}
		m_count = kept;

		if (out) out += part * 2;
		n -= part;
		m_step_pos += part;
		if (m_step_pos == m_step_len)
		{
			m_step_pos = 0;
			m_step_len = (int)(m_rate / SRMD_MIX_STEPS_PER_SECOND);
			m_step_rem += m_rate % SRMD_MIX_STEPS_PER_SECOND;
			if (m_step_rem >= SRMD_MIX_STEPS_PER_SECOND)
			{
				m_step_rem -= SRMD_MIX_STEPS_PER_SECOND;
				++m_step_len;
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------
// Output
// ---------------------------------------------------------------------------------------------

void FloatToS16(const float* in, short* out, int samples)
{
	SSseState		state;
	const __m128	sign = _mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u));
	const __m128	knee = _mm_set1_ps(0.8f), room = _mm_set1_ps(1.f - 0.8f), one = _mm_set1_ps(1.f);
	const __m128	top = _mm_set1_ps(1e6f), full = _mm_set1_ps(32768.f);
	for (int i = 0; i < samples; i += 4)
	{
		const int	part = samples - i < 4 ? samples - i : 4;
		float		buf[4] = { 0.f, 0.f, 0.f, 0.f };
		__m128		x;
		if (part == 4) x = _mm_loadu_ps(in + i);
		else
		{
			memcpy(buf, in + i, part * sizeof(float));
			x = _mm_loadu_ps(buf);
		}
		__m128		a = _mm_min_ps(_mm_andnot_ps(sign, x), top);		// gives 'top' for not-a-number
		__m128		u = _mm_div_ps(_mm_max_ps(_mm_sub_ps(a, knee), _mm_setzero_ps()), room);
		__m128		y = _mm_add_ps(_mm_min_ps(a, knee), _mm_mul_ps(room, _mm_div_ps(u, _mm_add_ps(one, u))));
		y = _mm_or_ps(_mm_mul_ps(y, full), _mm_and_ps(sign, x));
		__m128i		s = _mm_cvtps_epi32(y);
		s = _mm_packs_epi32(s, s);
		short		tmp[8];
		_mm_storeu_si128((__m128i*)tmp, s);
		memcpy(out + i, tmp, part * sizeof(short));
	}
}

int64_t MixSamplesUpTo(int64_t frames, uint32_t rate, uint32_t fps_num, uint32_t fps_den)
{
	if (frames <= 0 || !fps_num) return 0;
	// in two parts, so that no length of a film can overflow
	const int64_t per = (int64_t)rate * fps_den;
	const int64_t whole = frames / fps_num, rest = frames % fps_num;
	return whole * per + rest * per / fps_num;
}

uint32_t MixSamplesMost(uint32_t rate, uint32_t fps_num, uint32_t fps_den)
{
	return (uint32_t)MixSamplesUpTo(1, rate, fps_num, fps_den) + 1;
}

static void put32(uint8_t* p, uint32_t v)
{
	p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

bool CSrmWavWriter::Open(const wchar_t* path, uint32_t rate, int channels)
{
	Close();
	if (!path || (channels != 1 && channels != 2) || !rate || rate > 0xFFFFFFFFu / 4) return false;
	if (_wfopen_s(&m_file, path, L"wb")) m_file = 0;
	if (!m_file) return false;

	m_data	= 0;
	m_align	= (uint32_t)channels * 2;
	uint8_t h[44];
	memcpy(h, "RIFF\0\0\0\0WAVEfmt ", 16);
	put32(h + 16, 16);
	h[20] = 1; h[21] = 0;							// PCM
	h[22] = (uint8_t)channels; h[23] = 0;
	put32(h + 24, rate);
	put32(h + 28, rate * m_align);
	h[32] = (uint8_t)m_align; h[33] = 0;
	h[34] = 16; h[35] = 0;
	memcpy(h + 36, "data\0\0\0\0", 8);
	m_ok = 1 == fwrite(h, sizeof(h), 1, m_file);
	if (!m_ok) Close();
	return m_ok;
}

bool CSrmWavWriter::Write(const short* samples, uint32_t frames)
{
	if (!m_file || !m_ok) return false;
	const uint64_t bytes = (uint64_t)frames * m_align;
	if (!Fits(m_data + bytes)) return false;
	if (!frames) return true;
	const size_t done = fwrite(samples, m_align, frames, m_file);
	m_data += (uint64_t)done * m_align;
	if (done != frames) m_ok = false;
	return m_ok;
}

bool CSrmWavWriter::Close()
{
	if (!m_file) return false;
	uint8_t size[4];
	put32(size, (uint32_t)(36 + m_data));
	if (fseek(m_file, 4, SEEK_SET) || 1 != fwrite(size, 4, 1, m_file)) m_ok = false;
	put32(size, (uint32_t)m_data);
	if (fseek(m_file, 40, SEEK_SET) || 1 != fwrite(size, 4, 1, m_file)) m_ok = false;
	if (fclose(m_file)) m_ok = false;
	m_file = 0;
	return m_ok;
}

} // namespace srmd
