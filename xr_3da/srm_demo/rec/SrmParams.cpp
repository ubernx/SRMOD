// See SrmParams.h.

#include "SrmParams.h"

#include <chrono>
#include <string.h>
#include <thread>

namespace srmd {

namespace {

// Floats by their bits, in the order of their values; not-a-number stands outside of the infinities.
uint32_t order(uint32_t bits) { return bits & 0x80000000u ? ~bits : bits | 0x80000000u; }

uint64_t micros(uint64_t qpc, uint64_t start, uint64_t frequency)
{
	const uint64_t ticks = qpc > start ? qpc - start : 0;
	return frequency ? ticks / frequency * 1000000 + ticks % frequency * 1000000 / frequency : 0;
}

}	// namespace

CParams::CParams() : m_name(), m_owner(), m_count(0), m_place(), m_to(0), m_inside(false), m_take(0), m_before(), m_known(), m_gear(),
	m_late(false), m_out(), m_next()
{
}

void CParams::Names(const char* const* names, uint32_t count)
{
	if (m_count) return;
	count = count < kSealedMaxParams ? count : uint32_t(kSealedMaxParams);
	for (uint32_t i = 0; i < count; ++i)
	{
		const char* const s = names[i] && names[i][0] ? names[i] : "?";
		const size_t n = strnlen(s, kSealedParamName);
		memcpy(m_name[i], s, n);
		const char* const dot = static_cast<const char*>(memchr(m_name[i], '.', n));
		for (uint32_t k = 0; dot && k < i && !m_owner[i]; ++k)
		{
			const size_t owner = size_t(dot - m_name[i]);
			if (strlen(m_name[k]) == owner && !memcmp(m_name[k], m_name[i], owner)) m_owner[i] = uint16_t(k + 1);
		}
	}
	m_count = count;
}

void CParams::Frame(uint64_t take, uint64_t qpc, const uint32_t* values, const char* outfit, const char* belt)
{
	if (take != m_take)
	{
		m_take = take;
		memset(m_known, 0, sizeof(m_known));
		memset(m_gear, 0, sizeof(m_gear));
	}
	const char* const text[2] = { outfit, belt };
	const size_t room[2] = { kOutfit, kBelt };
	bool other[2];
	for (int i = 0; i < 2; ++i)
	{
		other[i] = strncmp(m_gear[i].outfit_or_belt, text[i], room[i] - 1) != 0;
		if (!other[i]) continue;
		const size_t n = strnlen(text[i], room[i] - 1);
		memcpy(m_gear[i].outfit_or_belt, text[i], n);
		m_gear[i].outfit_or_belt[n] = 0;
		m_gear[i].qpc = qpc;
	}

	// The flag must be seen before the place is read, and the writer's turn before he reads the flag: both are full barriers.
	m_inside.store(true, std::memory_order_seq_cst);
	SPlace& p = m_place[m_to.load(std::memory_order_seq_cst)];
	const bool fresh = !p.used || p.take != take;
	if (fresh)
	{
		memset(p.value, 0, m_count * sizeof(p.value[0]));
		p.take = take;
		p.used = true;
	}
	p.told = false;
	for (int i = 0; i < 2; ++i)
		if (fresh || other[i]) p.gear[i] = m_gear[i];
	for (uint32_t i = 0; i < m_count; ++i)
	{
		SValue& v = p.value[i];
		if (m_owner[i] && !(values[m_owner[i] - 1] & 0x7FFFFFFFu))
		{
			v.last = 0;
			continue;
		}
		const uint32_t now = values[i];
		v.last = now;
		if (!v.seen)
		{
			v.smallest = v.largest = m_known[i] && m_before[i] != now ? m_before[i] : now;
			v.seen = true;
		}
		if (m_known[i] && m_before[i] != now && !v.changes++) v.first = qpc;
		if (order(now) < order(v.smallest)) v.smallest = now;
		if (order(now) > order(v.largest)) v.largest = now;
		m_before[i] = now;
		m_known[i] = true;
	}
	m_inside.store(false, std::memory_order_seq_cst);
}

size_t CParams::Write(const SPlace& p, uint32_t count, uint64_t take, uint64_t frequency, uint8_t* out, size_t cap) const
{
	SSealedParam v[kSealedMaxParams];
	SSealedGear gear[2] = {};
	for (uint32_t i = 0; i < count; ++i)
	{
		const SValue& from = p.value[i];
		v[i].name.s = m_name[i];
		v[i].name.n = strlen(m_name[i]);
		v[i].last = from.last;
		v[i].smallest = from.smallest;
		v[i].largest = from.largest;
		v[i].changes = from.changes;
		v[i].first_us = from.changes ? micros(from.first, take, frequency) : 0;
	}
	for (int i = 0; count && i < 2; ++i)
	{
		gear[i].t_us = p.gear[i].qpc ? micros(p.gear[i].qpc, take, frequency) : 0;
		gear[i].text.s = p.gear[i].outfit_or_belt;
		gear[i].text.n = strlen(p.gear[i].outfit_or_belt);
	}
	return EncodeParams(v, count, gear, out, cap);
}

size_t CParams::End(uint64_t take, uint64_t frequency, uint8_t* out, size_t cap)
{
	m_inside.store(true, std::memory_order_seq_cst);
	SPlace& p = m_place[m_to.load(std::memory_order_seq_cst)];
	const size_t n = p.used && !p.told && p.take == take ? Write(p, m_count, take, frequency, out, cap) : 0;
	if (n) Told(p);			// not empty: the next beat may come before the next frame
	m_inside.store(false, std::memory_order_seq_cst);
	return n;
}

// The last values alone.
void CParams::Told(SPlace& p) const
{
	for (uint32_t i = 0; i < m_count; ++i)
	{
		SValue& v = p.value[i];
		v.smallest = v.largest = v.last;
		v.changes = 0;
		v.first = 0;
		if (m_owner[i] && !(p.value[m_owner[i] - 1].last & 0x7FFFFFFFu)) v = SValue();
	}
	p.told = true;
}

// What the place has, to what 'to' has of the same take and of the time before.
void CParams::Add(const SPlace& p, SPlace& to) const
{
	if (!to.used || to.take != p.take)
	{
		memcpy(to.value, p.value, m_count * sizeof(p.value[0]));
		to.take = p.take;
		to.used = true;
	}
	else for (uint32_t i = 0; i < m_count; ++i)
	{
		const SValue& from = p.value[i];
		SValue& v = to.value[i];
		v.last = from.last;
		if (!from.seen) continue;
		if (!v.seen || order(from.smallest) < order(v.smallest)) v.smallest = from.smallest;
		if (!v.seen || order(from.largest) > order(v.largest)) v.largest = from.largest;
		if (!v.changes) v.first = from.first;
		v.changes += from.changes;
		v.seen = true;
	}
	memcpy(to.gear, p.gear, sizeof(p.gear));
}

size_t CParams::Beat(uint64_t take, uint64_t frequency, uint8_t* out, size_t cap)
{
	bool fresh = false;			// m_out has something that no beat has told
	if (m_next.used && m_next.take == take)
	{
		m_out = m_next;
		m_next.used = false;
		fresh = true;
	}
	if (m_out.take != take) m_out.used = false;
	if (!m_late) m_to.store(m_to.load(std::memory_order_relaxed) ^ 1, std::memory_order_seq_cst);
	m_late = m_inside.load(std::memory_order_seq_cst);
	const auto begin = std::chrono::steady_clock::now();
	while (m_late && std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(kMostWaitMs))
	{
		std::this_thread::sleep_for(std::chrono::microseconds(50));
		m_late = m_inside.load(std::memory_order_seq_cst);
	}
	if (!m_late)
	{
		SPlace& p = m_place[m_to.load(std::memory_order_relaxed) ^ 1];
		if (p.used && p.take == take)
		{
			if (!fresh) m_out.used = false;
			Add(p, m_out);
		}
		else if (p.used && p.take > take) Add(p, m_next);		// the main thread is at the next take already
		p.used = false;
	}

	const size_t n = Write(m_out, m_out.used ? m_count : 0, take, frequency, out, cap);
	if (m_out.used) Told(m_out);
	return n;
}

size_t CParams::Aside(uint64_t take, uint64_t frequency, uint8_t* out, size_t cap)
{
	const size_t n = m_next.used && m_next.take == take ? Write(m_next, m_count, take, frequency, out, cap) : 0;
	if (n) m_next.used = false;
	return n;
}

}	// namespace srmd
