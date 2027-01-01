// See SrmSealed.h.
#include "SrmSealed.h"
#include "SrmCodec.h"

namespace srmd {

namespace {

inline size_t written(const CByteWriter& w) { return w.Ok() ? w.Size() : 0; }

// A vu that fits into 32 bits.
bool number(CByteReader& r, uint32_t& out)
{
	const uint64_t v = r.Vu();
	out = uint32_t(v);
	return r.Ok() && v <= 0xFFFFFFFFu;
}

bool copy(CByteReader& r, void* to, size_t n)
{
	const uint8_t* const p = r.Bytes(n);
	if (p) memcpy(to, p, n);
	return p != nullptr;
}

void put32(uint8_t* out, uint32_t v)
{
	for (int i = 0; i < 4; ++i) out[i] = uint8_t(v >> (8 * i));
}

// The schedule: beats 1 to 6 are full, those up to 54 have 32 KiB.
const uint32_t kFirst = 6, kLast = 54, kMiddle = 32 << 10;

}	// namespace

uint32_t SealedBeatSize(uint64_t k)
{
	if (k <= kFirst) return kSealedFull;
	if (k <= kLast) return kMiddle;
	return k % 12 ? kSealedSmall : 64 << 10;
}

uint32_t SealedFlushBundles(uint64_t k)
{
	const uint32_t full = uint32_t(k < kFirst ? k : kFirst), middle = uint32_t(k < kFirst ? 0 : (k < kLast ? k : kLast) - kFirst);
	const uint32_t owed = kSealedSchedule - full * kSealedFull - middle * kMiddle;
	return owed > kSealedFull ? (owed + kSealedFull - 1) / kSealedFull : 1;
}

size_t Encode(const SSealedOpen& v, uint8_t* out, size_t cap)
{
	if (!v.version) return 0;
	CByteWriter w(out, cap);
	w.U8(v.version);
	w.U8(v.status);
	w.Bytes(v.key_id, sizeof(v.key_id));
	w.Bytes(v.ephemeral, sizeof(v.ephemeral));
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedOpen& out)
{
	CByteReader r(in, n);
	out = SSealedOpen();
	SSealedOpen v = SSealedOpen();
	v.version = r.U8();
	v.status = r.U8();
	if (!copy(r, v.key_id, sizeof(v.key_id)) || !copy(r, v.ephemeral, sizeof(v.ephemeral)) || !v.version) return false;
	out = v;
	return true;
}

size_t Encode(const SSealedTwin& v, uint8_t* out, size_t cap)
{
	CByteWriter w(out, cap);
	w.Vu(v.bundle);
	w.Bytes(v.a, sizeof(v.a));
	w.Bytes(v.b, sizeof(v.b));
	if (v.flush) w.Vu(v.flush);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedTwin& out)
{
	CByteReader r(in, n);
	out = SSealedTwin();
	SSealedTwin v = SSealedTwin();
	if (!number(r, v.bundle) || !copy(r, v.a, sizeof(v.a)) || !copy(r, v.b, sizeof(v.b))) return false;
	if (r.Left() && !number(r, v.flush)) return false;
	out = v;
	return true;
}

size_t Encode(const SSealedPart& v, uint8_t* out, size_t cap)
{
	if (!v.n || v.n > kSealedPiece) return 0;
	CByteWriter w(out, cap);
	w.Vu(v.bundle);
	w.Vu(v.piece);
	w.U8(v.flags);
	w.Bytes(v.tag, sizeof(v.tag));
	w.Bytes(v.bytes, v.n);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedPart& out)
{
	CByteReader r(in, n);
	out = SSealedPart();
	SSealedPart v = SSealedPart();
	if (!number(r, v.bundle) || !number(r, v.piece)) return false;
	v.flags = r.U8();
	if (!copy(r, v.tag, sizeof(v.tag)) || !r.Left() || r.Left() > kSealedPiece) return false;
	v.n = uint32_t(r.Left());
	v.bytes = r.Bytes(v.n);
	out = v;
	return true;
}

void SealedAad(const uint8_t take_id[16], uint32_t bundle, uint32_t piece, uint8_t flags, uint8_t out[kSealedAadSize])
{
	memcpy(out, "srdm-v1/part", 12);
	memcpy(out + 12, take_id, 16);
	put32(out + 28, bundle);
	put32(out + 32, piece);
	out[36] = flags;
}

void SealedNonce(uint32_t piece, uint8_t out[12])
{
	memset(out, 0, 12);
	put32(out, piece);
}

// ---------------------------------------------------------------------------------------------

void EncodeItemHead(const SSealedItem& v, uint8_t out[kSealedItemHead])
{
	CByteWriter w(out, kSealedItemHead);
	w.U16(uint16_t(v.type | (v.more ? SI_MORE : 0)));
	w.U16(v.version);
	w.U64(v.t_us);
	w.U32(v.n);
}

bool CSealedItems::Next(SSealedItem& out)
{
	out = SSealedItem();
	if (!m_left || m_bad) return false;
	CByteReader r(m_p, m_left);
	SSealedItem v = SSealedItem();
	const uint16_t type = r.U16();
	v.type = uint16_t(type & ~SI_MORE);
	v.more = (type & SI_MORE) != 0;
	v.version = r.U16();
	v.t_us = r.U64();
	v.n = r.U32();
	if (!r.Ok() || v.n > r.Left())
	{
		m_bad = true;
		return false;
	}
	v.bytes = m_p + kSealedItemHead;
	m_p += kSealedItemHead + v.n;
	m_left -= kSealedItemHead + v.n;
	out = v;
	return true;
}

}	// namespace srmd
