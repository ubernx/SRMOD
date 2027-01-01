// The pace map W. See SrmPaceMap.h.
#include "SrmPaceMap.h"

#include <stdlib.h>

#include "../format/SrmRecords.h"

namespace srmd {

namespace {

const uint64_t kPaceHigh = uint64_t(1) << 63;		// at and above: not a time, passes unchanged
// A knot at or past it (in file or in paced time) stops the building: no sum of a knot and a time below 2^63 can then
// pass the range of int64. No honest take comes near (2^62 us are 146 000 years).
const int64_t kPaceTop = int64_t(1) << 62;
// Paced frames without a picture whose steps wait for the next knot; a longer stretch (no camera stream) gets a knot at
// the F record of every fifth frame, the average of their jitter.
const uint32_t kPaceCarryFrames = 4;

// floor(a * b / c) and the remainder, for a quotient below 2^64 (here a <= c). The fast path holds for every honest
// take; file times of a hostile one go up to 2^63, so the product may need 128 bits (as MulDiv of SrmReaderCore.cpp).
uint64_t PaceMulDiv(uint64_t a, uint64_t b, uint64_t c, uint64_t& rest)
{
	rest = 0;
	if (!c || !a || !b)
		return 0;
	if (a <= UINT64_MAX / b) {
		rest = a * b % c;
		return a * b / c;
	}
	const uint64_t a0 = a & 0xFFFFFFFFu, a1 = a >> 32, b0 = b & 0xFFFFFFFFu, b1 = b >> 32;
	const uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
	const uint64_t mid = (p00 >> 32) + (p01 & 0xFFFFFFFFu) + (p10 & 0xFFFFFFFFu);
	const uint64_t lo = (p00 & 0xFFFFFFFFu) | (mid << 32);
	const uint64_t hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
	uint64_t rem = 0, quo = 0;
	for (int i = 127; i >= 0; --i) {
		const uint64_t bit = i >= 64 ? (hi >> (i - 64)) & 1 : (lo >> i) & 1;
		const bool carry = (rem >> 63) != 0;
		rem = (rem << 1) | bit;
		if (carry || rem >= c) {
			rem -= c;
			if (i < 64)
				quo |= uint64_t(1) << i;
		}
	}
	rest = rem;
	return quo;
}

// A frame that a lockstep (or driven) clock stepped in a running level.
bool PaceInGame(uint32_t flags)
{
	const uint32_t need = FRF_LEVEL_READY | FRF_DRIVEN_BRANCH;
	return (flags & need) == need && !(flags & (FRF_PAUSED | FRF_MENU | FRF_PRECACHE));
}

}	// namespace

CPaceMap::CPaceMap() : m_k(nullptr), m_n(0), m_cap(0), m_limit(0), m_failed(false), m_have_prev(false), m_prev_ok(false),
	m_last_real(false), m_loadstep(false), m_paced_any(false), m_prev(), m_carry(0), m_carry_at(0), m_carried(0) {}

CPaceMap::~CPaceMap()
{
	Identity();
}

void CPaceMap::Identity()
{
	free(m_k);
	m_k = nullptr;
	m_n = m_cap = 0;
	m_have_prev = m_prev_ok = m_last_real = m_loadstep = m_paced_any = false;
	m_carry = m_carry_at = 0;
	m_carried = 0;
}

void CPaceMap::Begin(uint64_t max_bytes)
{
	Identity();
	m_limit = max_bytes;
	m_failed = false;
}

bool CPaceMap::Push(int64_t t, int64_t w)
{
	if (t < 0 || w < 0 || t >= kPaceTop || w >= kPaceTop) {
		m_failed = true;
		return false;
	}
	if (m_n == m_cap) {
		uint64_t want = m_cap ? uint64_t(m_cap) * 2 : 256;
		if (want * sizeof(SKnot) > m_limit)
			want = m_limit / sizeof(SKnot);		// the doubling may be what passes the limit
		if (want <= m_n || want > 0x7FFFFFFFu) {
			m_failed = true;
			return false;
		}
		void* q = realloc(m_k, size_t(want * sizeof(SKnot)));
		if (!q) {
			m_failed = true;
			return false;
		}
		m_k = (SKnot*)q;
		m_cap = uint32_t(want);
	}
	m_k[m_n].t = t;
	m_k[m_n].w = w;
	++m_n;
	return true;
}

// The carried steps of paced frames without a picture get the knot of the last of them.
bool CPaceMap::Settle()
{
	m_carried = 0;
	if (!m_carry)
		return true;
	const SKnot last = m_k[m_n - 1];
	const int64_t carry = m_carry;
	m_carry = 0;
	if (m_carry_at <= last.t)
		return true;			// only a hostile order of pictures and F records gets here: the steps are lost
	m_last_real = false;
	return Push(m_carry_at, last.w + carry);
}

// A real piece up to t: slope 1, so a run of them is one piece whose end moves on.
bool CPaceMap::Real(int64_t t)
{
	if (!Settle())
		return false;
	SKnot& last = m_k[m_n - 1];
	if (t <= last.t)
		return true;
	const int64_t w = last.w + (t - last.t);
	if (w >= kPaceTop) {
		m_failed = true;
		return false;
	}
	if (m_last_real && m_n >= 2) {
		last.t = t;
		last.w = w;
		return true;
	}
	m_last_real = true;
	return Push(t, w);
}

bool CPaceMap::Frame(const SPaceFrame& f)
{
	if (m_failed)
		return false;
	if (f.t_us >= uint64_t(kPaceTop)) {
		m_failed = true;
		return false;
	}
	const bool picture = f.picture_us != kPaceNoPicture && f.picture_us > f.t_us && f.picture_us < kPaceHigh;
	const int64_t knot = int64_t(picture ? f.picture_us : f.t_us);
	if (m_have_prev && f.t_us < m_prev.t_us) {
		// Time does not go back in an honest take: this F is not used, and the frame after it is real.
		m_have_prev = false;
		return true;
	}
	const bool ok = PaceInGame(f.flags);
	bool good = true;
	if (!m_n)
		good = Push(knot, knot);
	else {
		const int64_t dtg = int64_t(f.time_global) - int64_t(m_prev.time_global);
		const int64_t frames = int64_t(uint32_t(f.frame - m_prev.frame));
		const bool paced = m_have_prev && m_prev_ok && ok && !m_loadstep && f.epoch == m_prev.epoch &&
			f.t_us > m_prev.t_us && f.time_delta > 0 && dtg > 0 && dtg <= int64_t(kPaceMaxStepMs) &&
			frames <= dtg && dtg == frames * int64_t(f.time_delta);		// frames first: hostile ones would overflow the product
		if (paced) {
			m_paced_any = true;
			m_carry += dtg * 1000;
			m_carry_at = int64_t(f.t_us);
			++m_carried;
			const SKnot last = m_k[m_n - 1];
			if (picture && knot > last.t) {
				good = Push(knot, last.w + m_carry);
				m_carry = 0;
				m_carried = 0;
				m_last_real = false;
			}
			else if (m_carried > kPaceCarryFrames)
				good = Settle();		// a stretch without pictures: a knot at every few F records
		}
		else
			good = Real(knot);
	}
	m_have_prev = true;
	m_prev = f;
	m_prev_ok = ok;
	m_loadstep = false;
	return good;
}

void CPaceMap::LoadStep()
{
	m_loadstep = true;
}

void CPaceMap::Break()
{
	m_have_prev = false;
}

bool CPaceMap::End()
{
	if (!m_failed && m_n)
		Settle();
	if (m_failed || !m_paced_any) {
		const bool good = !m_failed;
		Identity();
		return good;
	}
	if (m_n < m_cap) {
		void* q = realloc(m_k, size_t(m_n) * sizeof(SKnot));
		if (q) {
			m_k = (SKnot*)q;
			m_cap = m_n;
		}
	}
	return true;
}

uint64_t CPaceMap::Map(uint64_t file_us) const
{
	if (!m_n || file_us >= kPaceHigh)
		return file_us;
	const int64_t x = int64_t(file_us);
	uint32_t lo = 0, hi = m_n;		// the first knot after x
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (m_k[mid].t <= x)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (!lo)
		return file_us;				// the first knot maps to itself, the slope before it is 1
	const SKnot& a = m_k[lo - 1];
	if (lo == m_n) {
		// Knots lie below 2^62, so the sum fits 64 bits; a time is kept below 2^63 (the result stays a time).
		const uint64_t m = uint64_t(a.w) + uint64_t(x - a.t);
		return m < kPaceHigh ? m : kPaceHigh - 1;
	}
	const SKnot& b = m_k[lo];
	if (b.w - a.w == b.t - a.t)
		return uint64_t(a.w + (x - a.t));
	uint64_t rest;
	return uint64_t(a.w) + PaceMulDiv(uint64_t(x - a.t), uint64_t(b.w - a.w), uint64_t(b.t - a.t), rest);
}

int64_t CPaceMap::MapSigned(int64_t file_us) const
{
	if (file_us < 0)
		return file_us;
	const uint64_t m = Map(uint64_t(file_us));
	return m >= kPaceHigh ? INT64_MAX : int64_t(m);
}

// The smallest file time x with Map(x) >= q, for 0 <= q < 2^63.
uint64_t CPaceMap::FirstAtLeast(int64_t q) const
{
	uint32_t lo = 0, hi = m_n;		// the first knot whose w is q or more
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (m_k[mid].w < q)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (!lo)
		return uint64_t(q);			// q is at or before the first knot, where W(x) = x
	const SKnot& a = m_k[lo - 1];
	if (lo == m_n) {
		// As in Map: no overflow; past the last time there is no file time, 2^63 says so.
		const uint64_t x = uint64_t(a.t) + uint64_t(q - a.w);
		return x < kPaceHigh ? x : kPaceHigh;
	}
	const SKnot& b = m_k[lo];
	if (b.w - a.w == b.t - a.t)
		return uint64_t(a.t + (q - a.w));
	// x - a.t >= ceil((q - a.w) * dt / dw); q - a.w <= dw.
	uint64_t rest;
	const uint64_t d = PaceMulDiv(uint64_t(q - a.w), uint64_t(b.t - a.t), uint64_t(b.w - a.w), rest);
	return uint64_t(a.t) + d + (rest ? 1 : 0);
}

uint64_t CPaceMap::Unmap(uint64_t paced_us) const
{
	if (!m_n || paced_us >= kPaceHigh - 1)
		return paced_us;
	return FirstAtLeast(int64_t(paced_us) + 1) - 1;
}

uint64_t CPaceMap::UnmapCeil(uint64_t paced_us) const
{
	if (!m_n || paced_us >= kPaceHigh)
		return paced_us;
	return FirstAtLeast(int64_t(paced_us));
}

int64_t CPaceMap::RemovedUs(uint64_t a_us, uint64_t b_us) const
{
	return (int64_t(b_us) - int64_t(a_us)) - (int64_t(Map(b_us)) - int64_t(Map(a_us)));
}

}	// namespace srmd
