// Definitions of SrmSpeedMap.h. Compiled once per program: by the game module through SrmCamUnit.cpp, by
// a standalone test through its only source file.
//
// Between two keys 1 / v is taken as straight between 256 exact values, so the film time is a quadratic in
// each cell, its slope (the play speed) has no jump, and the value is one exact integer division. The
// integral over the whole interval is far better than the cells suggest, because v is flat at both keys.

#include <string.h>
#include "SrmSpeedMap.h"

namespace srmui {

namespace speed_detail {

const int64_t kSpeedOne = (int64_t)1 << 28;           // speeds in Q28: 0.05 to 8 is 2^23.7 to 2^31
const uint32_t kRestMask = (1u << 24) - 1;

// 1 / v in Q24 from v in Q28, rounded.
inline int64_t Slowness(int64_t speed) { return (((int64_t)1 << 52) + speed / 2) / speed; }

// Film time of dt at a constant speed, with the rest carried in and out.
inline int64_t ConstantFilm(int64_t dt, int64_t speed, uint32_t& rest)
{
	const int64_t whole = dt / speed, part = (dt % speed) << 28;      // below 2^59
	const int64_t sum = (((part % speed) << 24) / speed) + rest;
	rest = (uint32_t)(sum & kRestMask);
	return (whole << 28) + part / speed + (sum >> 24);
}

// Start of cell k of an interval.
inline int64_t CellStart(int64_t length, int k) { return length * k / kSpeedCells; }

// Film time dx after the start of a cell of length h whose slowness runs from s0 to s1.
inline int64_t CellFilm(int64_t dx, int64_t h, int64_t s0, int64_t s1, uint32_t& rest)
{
	int64_t sum = dx * s0;                                            // below 2^61 for the longest cell
	// Subtracted rounded down as well: the sum still rises with dx, by at least 2^21 - 1 each time.
	if (s1 >= s0) sum += MulDivFloor(dx * (s1 - s0), dx, 2 * h);
	else          sum -= MulDivFloor(dx * (s0 - s1), dx, 2 * h);
	sum += rest;
	rest = (uint32_t)(sum & kRestMask);
	return sum >> 24;
}

}   // namespace speed_detail

int64_t MulDivFloor(int64_t a, int64_t b, int64_t c)
{
	if (a == 0 || b == 0) return 0;
	if (a <= INT64_MAX / b) return a * b / c;
	const uint64_t div = (uint64_t)c, part = (uint64_t)(a % c);
	uint64_t q = 0, r = 0;
	int bit = 62;
	while (!((b >> bit) & 1)) --bit;
	for (; bit >= 0; --bit)                                           // part * b / c, one bit of b at a time
	{
		q <<= 1; r <<= 1;
		if (r >= div) { r -= div; ++q; }
		if ((b >> bit) & 1)
		{
			r += part;
			if (r >= div) { r -= div; ++q; }
		}
	}
	return (a / c) * b + (int64_t)q;
}

bool CSpeedMap::Build(const SSpeedKey* key, int count)
{
	using namespace speed_detail;
	m_key.clear();
	m_node.clear();
	if (count < 0 || count > kSpeedMaxKeys || (count > 0 && !key)) return false;
	for (int i = 0; i < count; ++i)
	{
		// The bits are compared because the game is built with /fp:fast, which may drop a test for NaN.
		// For positive numbers the order of the bits is the order of the values.
		uint32_t v, lo, hi;
		memcpy(&v, &key[i].v, 4); memcpy(&lo, &kSpeedMin, 4); memcpy(&hi, &kSpeedMax, 4);
		if (v < lo || v > hi) return false;
		if (key[i].t_us < 0 || key[i].t_us > kCamMaxTime || (i && key[i].t_us <= key[i - 1].t_us)) return false;
	}
	for (int i = 0; i < count; ++i)
	{
		SKey k;
		k.t_us = key[i].t_us;
		k.speed = (int64_t)(key[i].v * (float)kSpeedOne);            // exact, or cut below 2^-28
		k.film_us = 0; k.rest = 0; k.table = -1;
		m_key.push_back(k);
	}
	for (int i = 0; i < count; ++i)
	{
		SKey& k = m_key[i];
		if (i == 0) k.film_us = ConstantFilm(k.t_us, k.speed, k.rest);
		if (i + 1 == count) break;
		SKey& n = m_key[i + 1];
		const int64_t length = n.t_us - k.t_us;
		if (n.speed == k.speed)
		{
			n.rest = k.rest;
			n.film_us = k.film_us + ConstantFilm(length, k.speed, n.rest);
			continue;
		}
		k.table = (int)m_node.size();
		SNode node = { k.film_us, k.rest, (uint32_t)Slowness(k.speed) };
		m_node.push_back(node);
		for (int c = 1; c <= kSpeedCells; ++c)
		{
			// c * c * (3 * 256 - 2 * c) / 2^24 is smoothstep(c / 256), exactly.
			const int64_t speed = k.speed + (n.speed - k.speed) * ((int64_t)c * c * (768 - 2 * c)) / ((int64_t)1 << 24);
			const uint32_t slow = (uint32_t)Slowness(speed);
			const int64_t h = CellStart(length, c) - CellStart(length, c - 1);
			if (h > 0) node.film_us += CellFilm(h, h, node.slow, slow, node.rest);
			node.slow = slow;
			m_node.push_back(node);
		}
		n.film_us = node.film_us; n.rest = node.rest;
	}
	return true;
}

// Film time dt after key k, inside the interval that starts there.
int64_t CSpeedMap::FilmAfter(const SKey& k, int64_t dt, uint32_t& rest) const
{
	using namespace speed_detail;
	rest = k.rest;
	if (k.table < 0) return k.film_us + ConstantFilm(dt, k.speed, rest);
	const int64_t length = (&k + 1)->t_us - k.t_us;
	int lo = 0, hi = kSpeedCells;                                     // the cell with start <= dt < next start
	while (hi - lo > 1)
	{
		const int mid = (lo + hi) / 2;
		if (CellStart(length, mid) <= dt) lo = mid; else hi = mid;
	}
	const SNode& a = m_node[k.table + lo];
	const SNode& b = m_node[k.table + lo + 1];
	const int64_t start = CellStart(length, lo);
	rest = a.rest;
	return a.film_us + CellFilm(dt - start, CellStart(length, lo + 1) - start, a.slow, b.slow, rest);
}

int64_t CSpeedMap::FilmOfDemo(int64_t demo_us) const
{
	using namespace speed_detail;
	if (m_key.empty()) return demo_us;
	uint32_t rest = 0;
	if (demo_us < 0)
	{
		const int64_t film = ConstantFilm(-demo_us, m_key[0].speed, rest);
		return rest ? -film - 1 : -film;                              // rounded down here too
	}
	if (demo_us < m_key[0].t_us) return ConstantFilm(demo_us, m_key[0].speed, rest);
	int lo = 0, hi = (int)m_key.size();
	while (hi - lo > 1)
	{
		const int mid = (lo + hi) / 2;
		if (m_key[mid].t_us <= demo_us) lo = mid; else hi = mid;
	}
	return FilmAfter(m_key[lo], demo_us - m_key[lo].t_us, rest);
}

int64_t CSpeedMap::DemoOfFilm(int64_t film_us) const
{
	if (m_key.empty()) return film_us;
	// Bracket the answer by keys, then by cells, then halve. FilmOfDemo is monotone, so the first demo time
	// that reaches film_us is well defined. Outside the keys a film microsecond is at most 8 of the demo.
	int64_t lo, hi;                                                   // FilmOfDemo(lo) < film_us <= FilmOfDemo(hi)
	if (film_us <= m_key[0].film_us)
	{
		hi = m_key[0].t_us;
		lo = film_us > 0 ? -1 : film_us * 8 - 16;
	}
	else
	{
		int a = 0, b = (int)m_key.size();
		while (b - a > 1)
		{
			const int mid = (a + b) / 2;
			if (m_key[mid].film_us < film_us) a = mid; else b = mid;
		}
		const SKey& k = m_key[a];
		lo = k.t_us;
		if (b == (int)m_key.size()) hi = k.t_us + (film_us - k.film_us) * 8 + 16;
		else
		{
			hi = m_key[b].t_us;
			if (k.table >= 0)
			{
				int c = 0, d = kSpeedCells;
				while (d - c > 1)
				{
					const int mid = (c + d) / 2;
					if (m_node[k.table + mid].film_us < film_us) c = mid; else d = mid;
				}
				const int64_t length = hi - lo;
				hi = lo + speed_detail::CellStart(length, d);
				lo = lo + speed_detail::CellStart(length, c);
			}
		}
	}
	while (hi - lo > 1)
	{
		const int64_t mid = lo + (hi - lo) / 2;
		if (FilmOfDemo(mid) < film_us) lo = mid; else hi = mid;
	}
	return hi;
}

float CSpeedMap::SpeedAt(int64_t demo_us) const
{
	if (m_key.empty()) return 1;
	const float scale = 1.f / (float)speed_detail::kSpeedOne;
	size_t i = 0;
	while (i < m_key.size() && m_key[i].t_us <= demo_us) ++i;
	if (i == 0) return (float)m_key[0].speed * scale;
	const SKey& a = m_key[i - 1];
	if (i == m_key.size()) return (float)a.speed * scale;
	const SKey& b = m_key[i];
	const float x = (float)(demo_us - a.t_us) / (float)(b.t_us - a.t_us);
	return ((float)a.speed + (float)(b.speed - a.speed) * x * x * (3 - 2 * x)) * scale;
}

int64_t CSpeedMap::FrameTime(int64_t n, uint32_t fps_num, uint32_t fps_den)
{
	if (n <= 0 || fps_num == 0) return 0;
	return MulDivFloor(n, (int64_t)fps_den * 1000000, fps_num);
}

}
