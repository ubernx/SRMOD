// See SrmCodec.h.

#include "SrmCodec.h"
#include <math.h>

namespace srmd {

namespace {

const uint64_t kMaxTime = 0x7FFFFFFFFFFFFFFFull;	// times are int64_t microseconds everywhere else

size_t VuBytes(uint64_t v, uint8_t out[10])
{
	size_t n = 0;
	while (v >= 0x80) {
		out[n++] = (uint8_t)(v | 0x80);
		v >>= 7;
	}
	out[n++] = (uint8_t)v;
	return n;
}

}	// namespace

// ---------------------------------------------------------------------------------------------
// Writer
// ---------------------------------------------------------------------------------------------

void CByteWriter::Bytes(const void* p, size_t n)
{
	if (!m_ok)
		return;
	if (n > m_cap - m_size) {
		m_ok = false;
		return;
	}
	if (n)
		memcpy(m_p + m_size, p, n);
	m_size += n;
}

void CByteWriter::U8(uint8_t v)
{
	Bytes(&v, 1);
}

void CByteWriter::U16(uint16_t v)
{
	const uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
	Bytes(b, 2);
}

void CByteWriter::U32(uint32_t v)
{
	const uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
	Bytes(b, 4);
}

void CByteWriter::U64(uint64_t v)
{
	uint8_t b[8];
	for (int i = 0; i < 8; ++i)
		b[i] = (uint8_t)(v >> (8 * i));
	Bytes(b, 8);
}

void CByteWriter::I16(int16_t v)
{
	U16((uint16_t)v);
}

void CByteWriter::F32(float v)
{
	U32(FloatBits(v));
}

void CByteWriter::Vu(uint64_t v)
{
	uint8_t b[10];
	Bytes(b, VuBytes(v, b));
}

void CByteWriter::Vs(int64_t v)
{
	const uint64_t u = (uint64_t)v;
	Vu((u << 1) ^ (v < 0 ? ~0ull : 0ull));
}

void CByteWriter::Str(const char* s, size_t n)
{
	uint8_t b[10];
	const size_t length = VuBytes(n, b);
	// Checked together, so that a string that does not fit leaves no lonely length behind.
	if (m_ok && (length > m_cap - m_size || n > m_cap - m_size - length))
		m_ok = false;
	Bytes(b, length);
	Bytes(s, n);
}

// ---------------------------------------------------------------------------------------------
// Reader
// ---------------------------------------------------------------------------------------------

const uint8_t* CByteReader::Bytes(size_t n)
{
	if (!m_ok || n > m_left) {
		Fail();
		return nullptr;
	}
	const uint8_t* p = m_p;
	m_p += n;
	m_left -= n;
	return p;
}

uint8_t CByteReader::U8()
{
	const uint8_t* p = Bytes(1);
	return p ? *p : 0;
}

uint16_t CByteReader::U16()
{
	const uint8_t* p = Bytes(2);
	return p ? (uint16_t)(p[0] | p[1] << 8) : 0;
}

uint32_t CByteReader::U32()
{
	const uint8_t* p = Bytes(4);
	return p ? p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24 : 0;
}

uint64_t CByteReader::U64()
{
	const uint8_t* p = Bytes(8);
	uint64_t v = 0;
	if (p)
		for (int i = 0; i < 8; ++i)
			v |= (uint64_t)p[i] << (8 * i);
	return v;
}

int16_t CByteReader::I16()
{
	return (int16_t)U16();
}

float CByteReader::F32()
{
	const uint32_t u = U32();
	if (!BitsFinite(u)) {
		Fail();
		return 0.f;
	}
	return BitsFloat(u);
}

uint64_t CByteReader::Vu()
{
	uint64_t v = 0;
	for (int i = 0; i < 10; ++i) {
		const uint8_t* p = Bytes(1);
		if (!p)
			return 0;
		if (i == 9 && *p > 1)
			break;		// an eleventh byte, or a bit above bit 63
		v |= (uint64_t)(*p & 0x7F) << (7 * i);
		if (*p < 0x80)
			return v;
	}
	Fail();
	return 0;
}

int64_t CByteReader::Vs()
{
	const uint64_t u = Vu();
	return (int64_t)((u >> 1) ^ (u & 1 ? ~0ull : 0ull));
}

bool CByteReader::Str(const char*& s, size_t& n, size_t max_len)
{
	s = nullptr;
	n = 0;
	const uint64_t length = Vu();
	if (!m_ok || length > max_len || length > m_left) {
		Fail();
		return false;
	}
	n = (size_t)length;
	s = (const char*)Bytes(n);
	return true;
}

// ---------------------------------------------------------------------------------------------
// Quaternions
// ---------------------------------------------------------------------------------------------

namespace {

// The largest value of a stored component; a stored component is at most 1 / sqrt(2) before the scale.
inline int32_t QuatLimit(int bits) { return (1 << (bits - 1)) - 1; }
inline float QuatScale(int bits) { return 1.41421356f * (float)QuatLimit(bits); }

}	// namespace

uint64_t QuatPack(const float xyzw[4], int bits)
{
	float q[4] = { xyzw[0], xyzw[1], xyzw[2], xyzw[3] };
	for (int i = 0; i < 4; ++i)
		if (!BitsFinite(FloatBits(q[i]))) {
			q[0] = q[1] = q[2] = 0.f;
			q[3] = 1.f;
			break;
		}

	int largest = 0;
	for (int i = 1; i < 4; ++i)
		if (fabsf(q[i]) > fabsf(q[largest]))
			largest = i;
	const bool negate = q[largest] < 0.f;

	const float scale = QuatScale(bits);
	const int32_t limit = QuatLimit(bits);
	const uint64_t mask = (1ull << bits) - 1;
	uint64_t v = (uint64_t)largest;
	int shift = 2;
	for (int i = 0; i < 4; ++i) {
		if (i == largest)
			continue;
		const float f = (negate ? -q[i] : q[i]) * scale;
		int32_t n;
		if (f >= (float)limit)
			n = limit;
		else if (f <= -(float)limit)
			n = -limit;
		else
			n = (int32_t)(f < 0.f ? f - 0.5f : f + 0.5f);
		v |= ((uint64_t)(int64_t)n & mask) << shift;
		shift += bits;
	}
	return v;
}

void QuatUnpack(uint64_t v, int bits, float xyzw[4])
{
	const int largest = (int)(v & 3);
	const float scale = QuatScale(bits);
	const uint32_t mask = (1u << bits) - 1;
	const uint32_t sign = 1u << (bits - 1);
	float sum = 0.f;
	int shift = 2;
	for (int i = 0; i < 4; ++i) {
		if (i == largest)
			continue;
		const uint32_t u = (uint32_t)(v >> shift) & mask;
		const float c = (float)((int32_t)(u ^ sign) - (int32_t)sign) / scale;
		xyzw[i] = c;
		sum += c * c;
		shift += bits;
	}
	xyzw[largest] = sum < 1.f ? sqrtf(1.f - sum) : 0.f;
	// Never near zero: either the sum is 1 or more, or the four squares add up to 1.
	const float length = sqrtf(sum + xyzw[largest] * xyzw[largest]);
	for (int i = 0; i < 4; ++i)
		xyzw[i] /= length;
}

// ---------------------------------------------------------------------------------------------
// Record framing
// ---------------------------------------------------------------------------------------------

void CRecordWriter::Begin(uint8_t* buf, size_t cap, uint64_t block_t_us)
{
	m_buf = buf;
	m_cap = cap;
	m_size = 0;
	m_t = block_t_us;
	m_count = 0;
}

bool CRecordWriter::Put(uint64_t t_us, uint8_t type, const void* body, size_t n)
{
	if (t_us < m_t)
		t_us = m_t;
	uint8_t head[21];
	size_t h = VuBytes(t_us - m_t, head);
	head[h++] = type;
	h += VuBytes(n, head + h);
	const size_t room = m_cap - m_size;
	if (h > room || n > room - h)
		return false;
	memcpy(m_buf + m_size, head, h);
	if (n)
		memcpy(m_buf + m_size + h, body, n);
	m_size += h + n;
	m_t = t_us;
	++m_count;
	return true;
}

void CRecordReader::Begin(const uint8_t* payload, size_t n, uint64_t block_t_us)
{
	m_p = payload;
	m_left = n;
	m_t = block_t_us;
	m_bad = block_t_us > kMaxTime;
}

bool CRecordReader::Next(uint64_t& t_us, uint8_t& type, const uint8_t*& body, size_t& n)
{
	if (m_bad || !m_left)
		return false;
	CByteReader r(m_p, m_left);
	const uint64_t dt = r.Vu();
	const uint8_t record_type = r.U8();
	const uint64_t length = r.Vu();
	if (!r.Ok() || length > r.Left() || dt > kMaxTime - m_t) {
		m_bad = true;
		return false;
	}
	m_t += dt;
	t_us = m_t;
	type = record_type;
	n = (size_t)length;
	body = r.Bytes(n);
	m_p = body + n;
	m_left = r.Left();
	return true;
}

bool DictCharOk(uint8_t kind, char c)
{
	const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
	// Kind 9, a command: the engine registers +trail. Kind 1, a visual: the breakable panes and boards of a level are
	// models of the level itself, meshes\brkbl#14 (ModelPool.cpp tells them by the #).
	return letter || c == '_' || c == '-' || c == '\\' || c == '/' || c == '.' || c == ' ' || (c == '+' && kind == 9) || (c == '#' && kind == 1);
}

bool DictNameOk(uint8_t kind, const char* s, size_t n)
{
	// The kinds of SrmRecords.h (EDictKind), which this file does not include: 1 visual to 10 module are names,
	// 11 file, 12 text and 13 save name are treated texts (F.9).
	if (kind >= 11 && kind <= 13)
		return n <= 260;
	if (kind < 1 || kind > 10 || !n || n > kMaxNameBytes || s[0] == '\\' || s[0] == '/')
		return false;
	for (size_t i = 0; i < n; ++i) {
		if (!DictCharOk(kind, s[i]) || (s[i] == '.' && i && s[i - 1] == '.'))
			return false;
	}
	return true;
}

}	// namespace srmd
