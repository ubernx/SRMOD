// Decisions of the sound walk (see SrmSoundDiff.h). Pure: compiled without the precompiled header.
#include "SrmSoundDiff.h"

#include <string.h>

namespace srmd {

namespace {

uint32_t Bits(float f)
{
	uint32_t u;
	memcpy(&u, &f, sizeof(u));
	return u;
}

// By the bits: the game's code runs with /fp:fast, where a compare with a NaN may be folded away.
bool IsNan(float f)
{
	const uint32_t u = Bits(f);
	return (u & 0x7F800000u) == 0x7F800000u && (u & 0x007FFFFFu) != 0;
}

// Changed by more than eps. A value that is not a number counts as changed once, not in every walk.
bool Differs(float sent, float now, float eps)
{
	if (Bits(sent) == Bits(now)) return false;
	if (IsNan(sent) || IsNan(now)) return true;
	const float d = now - sent;
	return d > eps || d < -eps;
}

} // namespace

SSndVoiceState::SSndVoiceState()
{
	memset(this, 0, sizeof(*this));
}

uint32_t SndOffsetMs(uint32_t now_ms, uint32_t started_ms)
{
	const uint32_t d = now_ms - started_ms;
	return (d & 0x80000000u) ? 0 : d;
}

uint32_t SndOcclusionByte(float occlusion)
{
	if (IsNan(occlusion) || !(occlusion > 0.f)) return 0;
	if (!(occlusion < 1.f)) return 255;
	const uint32_t q = (uint32_t)(occlusion * 255.f + .5f);
	return q > 255 ? 255 : q;
}

uint32_t SndUpdateMask(const SSndVoiceState& v, uint32_t now_ms, const SSndSeen& s)
{
	uint32_t mask = 0;
	if (now_ms - v.pos_ms >= SND_POS_MIN_MS)
	{
		const float dx = s.pos[0] - v.pos[0], dy = s.pos[1] - v.pos[1], dz = s.pos[2] - v.pos[2];
		const float d2 = dx * dx + dy * dy + dz * dz;
		// A position that is not a number is sent once; a NaN distance is never "past 5 cm" by itself.
		const bool nan_now = IsNan(s.pos[0]) || IsNan(s.pos[1]) || IsNan(s.pos[2]);
		const bool nan_sent = IsNan(v.pos[0]) || IsNan(v.pos[1]) || IsNan(v.pos[2]);
		if (nan_now || nan_sent)
		{
			if (memcmp(s.pos, v.pos, sizeof(v.pos)) != 0) mask |= SND_UPD_POS;
		}
		else if (d2 > SND_POS_MIN_DIST2)
			mask |= SND_UPD_POS;
	}
	if (Differs(v.volume, s.volume, SND_VOLUME_EPS))			mask |= SND_UPD_VOLUME;
	if (Differs(v.frequency, s.frequency, SND_FREQ_EPS))		mask |= SND_UPD_FREQ;
	if (SndOcclusionByte(s.occlusion) != v.occlusion)			mask |= SND_UPD_OCCL;
	return mask;
}

uint32_t SndStopIsCut(uint32_t flags, uint32_t stopping, uint32_t now_ms, uint32_t time_to_stop_ms)
{
	if (stopping) return 0;
	if (!(flags & SND_F_LOOP) && now_ms >= time_to_stop_ms) return 0;
	return 1;
}

CSndWalk::CSndWalk()
{
	m_sink = 0;
	m_update_no = 0;
	m_gen = 0;
	m_next_id = 0;
	m_now = 0;
	m_live = 0;
	m_free = 0;
	m_globals_sent = false;
	memset(&m_globals, 0, sizeof(m_globals));
	memset(m_slot, 0, sizeof(m_slot));
}

void CSndWalk::StopAll(ISndEvents& out)
{
	for (uint32_t i = 0; i < SND_LIVE_MAX; ++i)
		if (m_slot[i].id) out.Stop(m_slot[i].id, 1);
	// Every slot free, in rising order.
	for (uint32_t i = 0; i < SND_LIVE_MAX; ++i)
	{
		m_slot[i].id = 0;
		m_slot[i].mark = 0;
		m_slot[i].next_free = i + 1 < SND_LIVE_MAX ? i + 2 : 0;
	}
	m_free = 1;
	m_live = 0;
}

void CSndWalk::Free(uint32_t slot)
{
	SSlot& s = m_slot[slot - 1];
	s.id = 0;
	s.next_free = m_free;
	m_free = slot;
	--m_live;
}

bool CSndWalk::Begin(const void* sink, uint32_t update_no, uint32_t now_ms, ISndEvents& out)
{
	const bool fresh = m_gen == 0 || sink != m_sink || update_no != m_update_no + 1;
	m_sink = sink;
	m_update_no = update_no;
	m_now = now_ms;
	if (!fresh) return false;
	StopAll(out);
	if (++m_gen == 0) m_gen = 1;
	m_globals_sent = false;
	return true;
}

bool CSndWalk::Owns(const SSndVoiceState& v) const
{
	// The slot may have been swept (End) and given to another voice since.
	return v.gen == m_gen && v.id && v.slot && v.slot <= SND_LIVE_MAX && m_slot[v.slot - 1].id == v.id;
}

void CSndWalk::Seen(SSndVoiceState& v, const SSndSeen& s, ISndEvents& out)
{
	if (!Owns(v))
	{
		if (s.delayed) v.was_delayed = 1;
		if (s.phase != SND_RUNNING || !m_free) return;
		const uint32_t slot = m_free;
		SSlot& e = m_slot[slot - 1];
		m_free = e.next_free;
		++m_live;
		if (++m_next_id == 0) m_next_id = 1;
		e.id = m_next_id;
		e.mark = m_update_no;

		v.gen = m_gen;
		v.id = e.id;
		v.slot = slot;
		v.flags = (s.flags & (SND_F_LOOP | SND_F_2D | SND_F_MUSIC)) | (v.was_delayed ? SND_F_DELAYED : 0);
		v.pos_ms = m_now;
		memcpy(v.pos, s.pos, sizeof(v.pos));
		v.volume = s.volume;
		v.frequency = s.frequency;
		v.occlusion = SndOcclusionByte(s.occlusion);
		v.stopping = 0;
		v.rewinds_seen = s.rewinds;
		out.Start(v.id, v.flags, s);
	}
	else
	{
		m_slot[v.slot - 1].mark = m_update_no;
		if (s.rewinds != v.rewinds_seen)
		{
			// rewind() also ends a deferred stop.
			v.rewinds_seen = s.rewinds;
			v.stopping = 0;
			out.Rewind(v.id, s.offset_ms);
		}
		const uint32_t mask = SndUpdateMask(v, m_now, s);
		if (mask)
		{
			if (mask & SND_UPD_POS)
			{
				v.pos_ms = m_now;
				memcpy(v.pos, s.pos, sizeof(v.pos));
			}
			if (mask & SND_UPD_VOLUME)	v.volume = s.volume;
			if (mask & SND_UPD_FREQ)	v.frequency = s.frequency;
			if (mask & SND_UPD_OCCL)	v.occlusion = SndOcclusionByte(s.occlusion);
			out.Update(v.id, mask, s.pos, s.volume, s.frequency, s.occlusion);
		}
	}
	if (s.stopping && !v.stopping)
	{
		v.stopping = 1;
		out.Stopping(v.id);
	}
}

void CSndWalk::Gone(SSndVoiceState& v, uint32_t stopping, uint32_t time_to_stop_ms, ISndEvents& out)
{
	if (!Owns(v)) return;
	const uint32_t id = v.id;
	Free(v.slot);
	v.gen = 0;
	v.id = 0;
	v.slot = 0;
	out.Stop(id, SndStopIsCut(v.flags, stopping, m_now, time_to_stop_ms));
}

void CSndWalk::End(ISndEvents& out)
{
	if (!m_live) return;
	for (uint32_t i = 0; i < SND_LIVE_MAX; ++i)
	{
		SSlot& e = m_slot[i];
		if (e.id && e.mark != m_update_no)
		{
			const uint32_t id = e.id;
			Free(i + 1);
			out.Stop(id, 1);
		}
	}
}

bool CSndWalk::GlobalsChanged(const SSndGlobals& g)
{
	if (m_globals_sent && memcmp(&g, &m_globals, sizeof(g)) == 0) return false;
	m_globals = g;
	m_globals_sent = true;
	return true;
}

} // namespace srmd
