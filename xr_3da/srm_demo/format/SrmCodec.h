#pragma once

// Byte level of the .srdm format (design E.1, E.6, E.9): bounded
// reader and writer, varints, the packed quaternions and the framing of records inside a block payload.
//
// Pure: standard library types only, no allocation, nothing throws. Every object belongs to one thread.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace srmd {

// Floats travel as bit patterns. The tests for "finite" and for limits work on the bits as well, because
// /fp:fast may drop a comparison of a value with itself.
inline uint32_t FloatBits(float v) { uint32_t u; memcpy(&u, &v, 4); return u; }
inline float BitsFloat(uint32_t u) { float v; memcpy(&v, &u, 4); return v; }
inline bool BitsFinite(uint32_t u) { return (u & 0x7F800000u) != 0x7F800000u; }

// After an overflow every call does nothing and Ok() is false. A call writes all of its bytes or none.
class CByteWriter
{
public:
	CByteWriter(uint8_t* p, size_t cap) : m_p(p), m_cap(cap), m_size(0), m_ok(true) {}

	void U8(uint8_t v);
	void U16(uint16_t v);
	void U32(uint32_t v);
	void U64(uint64_t v);
	void I16(int16_t v);
	void F32(float v);						// bit pattern, whatever it is: the records check their values
	void Vu(uint64_t v);
	void Vs(int64_t v);
	void Str(const char* s, size_t n);		// vu length, bytes
	void Bytes(const void* p, size_t n);

	size_t Size() const { return m_size; }
	bool Ok() const { return m_ok; }

private:
	uint8_t* m_p;
	size_t m_cap;
	size_t m_size;
	bool m_ok;
};

// After an error every call gives 0 and Ok() is false.
class CByteReader
{
public:
	CByteReader(const uint8_t* p, size_t n) : m_p(p), m_left(n), m_ok(true) {}

	uint8_t U8();
	uint16_t U16();
	uint32_t U32();
	uint64_t U64();
	int16_t I16();
	float F32();							// an infinite or not-a-number pattern is an error
	uint64_t Vu();							// more than 10 bytes or more than 64 bits is an error
	int64_t Vs();
	bool Str(const char*& s, size_t& n, size_t max_len);	// s points into the input and has no terminator
	const uint8_t* Bytes(size_t n);			// null after an error

	size_t Left() const { return m_ok ? m_left : 0; }
	bool Ok() const { return m_ok; }

private:
	void Fail() { m_ok = false; m_left = 0; }

	const uint8_t* m_p;
	size_t m_left;
	bool m_ok;
};

// Unit quaternion x, y, z, w in 2 + 3 * bits bits (E.9): bits 20 gives Q62, 15 Q47, 10 Q32. The length of the
// input is not corrected. A component that is not finite gives the packed form of "no rotation".
uint64_t QuatPack(const float xyzw[4], int bits);
// Any value gives a unit quaternion; bits above 2 + 3 * bits are ignored. q and -q are the same rotation: the
// result has a positive largest component.
void QuatUnpack(uint64_t v, int bits, float xyzw[4]);

enum { kMaxNameBytes = 128 };	// a string of the dictionary kinds 1 to 10

// The character set of a dictionary string by its kind (E.12). Kinds 1 to 10 are names: 1 to 128 bytes of
// [a-z0-9_\-\\/. ] (capitals count as small letters), no "..", no separator in front; a longer one counts as one
// outside the set. Kind 9, a command, may also hold '+', kind 1, a visual, '#'. Kinds 11 to 13 take any bytes up to 260. Other kinds: false.
// The recorder refuses a string that fails or gives it another name (PlainName, SrmSanitise.h), a reader keeps the entry but resolves it to
// nothing. One rule for both, so they cannot drift apart.
bool DictNameOk(uint8_t kind, const char* s, size_t n);
// Whether a name of kind 1 to 10 may hold this character.
bool DictCharOk(uint8_t kind, char c);

// Builds one block payload: vu dt_us, u8 type, vu length, body.
class CRecordWriter
{
public:
	CRecordWriter() { Begin(nullptr, 0, 0); }

	void Begin(uint8_t* buf, size_t cap, uint64_t block_t_us);
	// False: does not fit, nothing was written. A time below the last one is raised to it.
	bool Put(uint64_t t_us, uint8_t type, const void* body, size_t n);
	size_t Size() const { return m_size; }
	uint32_t Count() const { return m_count; }

private:
	uint8_t* m_buf;
	size_t m_cap;
	size_t m_size;
	uint64_t m_t;
	uint32_t m_count;
};

class CRecordReader
{
public:
	CRecordReader() { Begin(nullptr, 0, 0); }

	void Begin(const uint8_t* payload, size_t n, uint64_t block_t_us);
	// False: end or malformed, see Bad. Records of unknown types come out as well: the caller skips them.
	// Times never run backwards and fit into int64_t.
	bool Next(uint64_t& t_us, uint8_t& type, const uint8_t*& body, size_t& n);
	bool Bad() const { return m_bad; }

private:
	const uint8_t* m_p;
	size_t m_left;
	uint64_t m_t;
	bool m_bad;
};

}	// namespace srmd
