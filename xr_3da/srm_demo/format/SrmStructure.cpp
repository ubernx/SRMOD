#include "SrmStructure.h"

#include <stdlib.h>
#include <string.h>

#include "SrmRecords.h"

namespace srmd {

namespace {

// What a crash leaves behind the last seal at most (E.11).
const uint64_t kTailUs = 1500000;
const uint64_t kTailBytes = 4u << 20;
// The blocks of a group are held until its seal is known. No tail within kTailBytes has more blocks than this, and a
// group of one second is far below it, so a hostile file cannot make the list long.
const uint32_t kGroupBlocks = uint32_t(kTailBytes / kBlockHeaderSize);

const uint32_t kGoOn = 0xFFFFFFFFu;		// no ST_ value: the check continues

// The file as it was when the check began (a running take grows), with the cancel flag in front of every read: one
// call of the scanner may search through a lot of damage.
class CSource : public ISrmByteSource
{
public:
	CSource(ISrmByteSource& in, volatile long* cancel) : m_in(in), m_size(in.Size()), m_cancel(cancel), m_cancelled(false) {}
	CSource(const CSource&) = delete;
	CSource& operator=(const CSource&) = delete;

	bool ReadAt(uint64_t offset, void* p, size_t n) override
	{
		if (m_cancel && *m_cancel)
			m_cancelled = true;
		return !m_cancelled && m_in.ReadAt(offset, p, n);
	}
	uint64_t Size() const override { return m_size; }
	// The state after a failed read.
	uint32_t Failed() const { return m_cancelled ? ST_CANCELLED : ST_IO; }

private:
	ISrmByteSource& m_in;
	uint64_t m_size;
	volatile long* m_cancel;
	bool m_cancelled;
};

bool AllZero(const uint8_t* p, size_t n)
{
	for (size_t i = 0; i < n; ++i)
		if (p[i])
			return false;
	return true;
}

bool SameHash(const SSha256& a, const SSha256& b) { return memcmp(a.b, b.b, sizeof(a.b)) == 0; }

bool Signed(const SPublicKey& key, const SSha256& digest, const SSignature& sig)
{
	return IsLowS(sig) && VerifySignature(key, digest, sig);
}

int HexDigit(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

// 128 hexadecimal digits and nothing else.
bool KeyFromHex(const char* s, SPublicKey& out)
{
	SPublicKey key;
	for (size_t i = 0; i < sizeof(key.xy); ++i) {
		const int high = HexDigit(s[0]);
		const int low = high < 0 ? -1 : HexDigit(s[1]);
		if (low < 0)
			return false;
		key.xy[i] = (unsigned char)(high * 16 + low);
		s += 2;
	}
	if (*s)
		return false;
	out = key;
	return true;
}

class CCheck
{
public:
	CCheck(ISrmByteSource& in, SStructure& out, IStructureOut* each, volatile long* cancel)
		: m_in(in, cancel), m_out(out), m_each(each), m_list(nullptr), m_count(0), m_cap(0), m_key(), m_chain(), m_raw(0),
		m_index(false), m_index_hash()
	{
	}
	~CCheck() { free(m_list); }
	CCheck(const CCheck&) = delete;
	CCheck& operator=(const CCheck&) = delete;

	uint32_t Run();

private:
	uint32_t OneBlock(const SBlockRef& b);
	uint32_t Head(const SBlockRef& b);
	uint32_t Seal(const SBlockRef& b);
	uint32_t Index(const SBlockRef& b);
	uint32_t End(const SBlockRef& b);
	uint32_t Trailer(uint64_t offset);
	uint32_t Damage(uint64_t offset);
	uint32_t Tail();
	uint32_t Altered(uint64_t offset);
	bool HeaderOk(const SBlockHeader& h) const;
	bool Push(const SBlockRef& b);
	void Give(bool sealed);

	CSource m_in;
	CBlockScanner m_scan;
	SStructure& m_out;
	IStructureOut* m_each;
	uint8_t m_prologue[kPrologueSize];
	SBlockRef* m_list;			// good blocks behind the last seal
	uint32_t m_count, m_cap;
	SPublicKey m_key;			// signs the next SEAL or END
	SSha256 m_chain;			// after the last good block
	uint64_t m_raw;				// raw bytes of the blocks so far, without INDEX and END
	bool m_index;				// the last block is an INDEX
	SSha256 m_index_hash;
};

uint32_t CCheck::Run()
{
	if (m_in.Size() < kPrologueSize)
		return ST_NOT_SRDM;
	if (!m_in.ReadAt(0, m_prologue, kPrologueSize))
		return m_in.Failed();
	SPrologue p;
	if (!DecodePrologue(m_prologue, p))
		return ST_NOT_SRDM;
	if (!m_scan.Open(m_in, m_out.prologue))
		return m_in.Failed();
	// Flags and reserved bytes. The decoder lets them pass, no recorder of this container version sets them.
	if (!AllZero(m_prologue + 12, 4) || !AllZero(m_prologue + 52, 8))
		return Altered(0);

	for (;;) {
		SBlockRef b;
		switch (m_scan.Next(b)) {
		case SCAN_IO_ERROR:
			return m_in.Failed();
		case SCAN_END_OF_FILE:
			// The scanner also stops at a trailer. One that stands here has no END before it.
			return b.offset == m_in.Size() ? Tail() : Altered(b.offset);
		case SCAN_DAMAGED_SKIPPED:
			return Damage(b.offset);
		case SCAN_BLOCK:
			const uint32_t state = OneBlock(b);
			if (state != kGoOn)
				return state;
			break;
		}
	}
}

// What can be said from the header alone: number, place in the file, and the fixed form of E.4.
bool CCheck::HeaderOk(const SBlockHeader& h) const
{
	if (h.seq != m_out.blocks || (h.type == BT_HEAD) != (m_out.blocks == 0) || (h.type == BT_END) != m_index)
		return false;
	const bool plain = h.flags == 0 && h.records == 0;
	switch (h.type) {
	case BT_HEAD: return plain && h.codec == 0;		// a later version is still checked (E.11)
	case BT_SEAL: return plain && h.version == 1 && h.codec == 0 && h.stored == kSealSize;
	case BT_END: return plain && h.version == 1 && h.codec == 0 && h.stored == kEndSize;
	// Directly behind a SEAL, or behind HEAD in a take without one.
	case BT_INDEX: return plain && h.version == 1 && m_count == (m_out.seals ? 0u : 1u);
	}
	return true;
}

uint32_t CCheck::OneBlock(const SBlockRef& b)
{
	if (!HeaderOk(b.h))
		return Altered(b.offset);
	uint32_t state = kGoOn;
	switch (b.h.type) {
	case BT_HEAD: state = Head(b); break;
	case BT_SEAL: state = Seal(b); break;
	case BT_INDEX: state = Index(b); break;
	case BT_END: return End(b);
	default:
		if (m_count >= kGroupBlocks)
			return Altered(b.offset);
	}
	if (state != kGoOn)
		return state;
	if (!Push(b))
		return ST_IO;
	if (b.h.type == BT_SEAL) {
		const uint32_t count = m_count;
		Give(true);
		if (m_each && m_each->Enough()) {
			m_out.blocks -= count;
			m_out.stopped = true;
			return ST_NOT_CLOSED;
		}
		++m_out.seals;
		m_out.last_seal_us = b.h.t_us;
		m_out.sealed_end = b.offset + kBlockHeaderSize + b.h.stored;
	}
	return kGoOn;
}

uint32_t CCheck::Head(const SBlockRef& b)
{
	uint8_t head[kMaxHead];
	if (!m_scan.Stored(b, head, sizeof(head)))
		return m_in.Failed();
	CHeadReader r;
	const uint8_t* key;
	size_t n;
	if (!r.Open(head, b.h.stored) || !r.Find(HT_KEY0, key, n) || n != sizeof(m_key.xy))
		return Altered(b.offset);
	memcpy(m_key.xy, key, n);

	const uint8_t* p;
	size_t cert_n, sig_n;
	const bool cert = r.Find(HT_CERTIFICATE, p, cert_n);
	const bool sig = r.Find(HT_SIGNATURE, p, sig_n);
	if (!cert && !sig)
		return kGoOn;
	m_out.head_signature = 2;
	char hex[2 * sizeof(m_key.xy) + 1];
	if (!r.Value(HT_CERTIFICATE, "release_key", hex, sizeof(hex)) || !KeyFromHex(hex, m_out.release_key))
		return kGoOn;
	SSignature s;
	if (!sig || sig_n != sizeof(s.rs))
		return kGoOn;
	memcpy(s.rs, p, sizeof(s.rs));
	if (Signed(m_out.release_key, TakeDigest(m_prologue, head, b.h.stored), s))
		m_out.head_signature = 1;
	return kGoOn;
}

uint32_t CCheck::Seal(const SBlockRef& b)
{
	uint8_t payload[kSealSize];
	if (!m_scan.Stored(b, payload, sizeof(payload)))
		return m_in.Failed();
	SSealPayload s;
	// The first seal counts HEAD too: there is no seal before it.
	if (!Decode(payload, sizeof(payload), s) || s.index != m_out.seals || s.blocks != m_count || !SameHash(s.chain, m_chain)
		|| s.t_us != b.h.t_us || s.seq != b.h.seq || s.epoch != b.h.epoch
		|| !Signed(m_key, SealDigest(m_out.prologue.take_id, payload), s.sig))
		return Altered(b.offset);
	m_key = s.next_key;
	return kGoOn;
}

uint32_t CCheck::Index(const SBlockRef& b)
{
	uint8_t* stored = static_cast<uint8_t*>(malloc(b.h.stored ? b.h.stored : 1));
	if (!stored)
		return ST_IO;
	const bool ok = m_scan.Stored(b, stored, b.h.stored);
	if (ok)
		m_index_hash = Sha256(stored, b.h.stored);
	free(stored);
	return ok ? kGoOn : m_in.Failed();
}

uint32_t CCheck::End(const SBlockRef& b)
{
	uint8_t payload[kEndSize];
	if (!m_scan.Stored(b, payload, sizeof(payload)))
		return m_in.Failed();
	SEndPayload e;
	if (!Decode(payload, sizeof(payload), e) || e.seals != m_out.seals || e.raw_bytes != m_raw || e.t_us != b.h.t_us
		|| e.seq != b.h.seq || e.epoch != b.h.epoch || !Signed(m_key, EndDigest(m_out.prologue.take_id, payload), e.sig))
		return Altered(b.offset);
	if (!SameHash(e.chain, m_chain) || !SameHash(e.index_hash, m_index_hash)) {
		// END is the recorder's own, and everything before INDEX is sealed: INDEX is what was changed.
		--m_count;
		--m_out.blocks;
		return Altered(m_list[m_count].offset);
	}
	if (!Push(b))
		return ST_IO;
	const uint32_t state = Trailer(b.offset + kBlockHeaderSize + b.h.stored);
	if (state == ST_CLOSED) {
		m_out.end_reason = e.reason;
		m_out.final_chain = m_chain;
		Give(true);
	}
	return state;
}

// The file ends with exactly these 16 bytes, or a crash cut them short.
uint32_t CCheck::Trailer(uint64_t offset)
{
	uint8_t want[kTrailerSize], have[kTrailerSize];
	EncodeTrailer(m_list[m_count - 2].offset, want);	// INDEX is the block before END
	const uint64_t left = m_in.Size() - offset;
	const size_t n = left < kTrailerSize ? size_t(left) : size_t(kTrailerSize);
	if (n && !m_in.ReadAt(offset, have, n))
		return m_in.Failed();
	if (n && memcmp(have, want, n) != 0)
		return Altered(offset);
	if (left > kTrailerSize)
		return Altered(offset + kTrailerSize);
	return left == kTrailerSize ? uint32_t(ST_CLOSED) : Tail();
}

// The bytes from 'offset' on are no good block. A crash in the middle of a write leaves the first part of one at the
// very end of the file, a power loss may leave zero bytes there instead (the length of the file reached the disk, its
// last bytes did not); anything else is an alteration.
uint32_t CCheck::Damage(uint64_t offset)
{
	const uint64_t left = m_in.Size() - offset;
	// Zeros prove no more than a cut. Tail() refuses a tail above kTailBytes, so more need not be read.
	if (left <= kTailBytes) {
		uint8_t part[4096];
		uint64_t at = offset;
		while (at < m_in.Size()) {
			const size_t n = m_in.Size() - at < sizeof(part) ? size_t(m_in.Size() - at) : sizeof(part);
			if (!m_in.ReadAt(at, part, n))
				return m_in.Failed();
			if (!AllZero(part, n))
				break;
			at += n;
		}
		if (at == m_in.Size())
			return Tail();
	}
	uint8_t header[kBlockHeaderSize], form[kBlockHeaderSize];
	const size_t n = left < kBlockHeaderSize ? size_t(left) : size_t(kBlockHeaderSize);
	if (!m_in.ReadAt(offset, header, n))
		return m_in.Failed();
	SBlockHeader h = SBlockHeader();
	EncodeBlockHeader(h, form);
	if (memcmp(header, form, n < 4 ? n : 4) != 0)		// the sync word
		return Altered(offset);
	if (n == kBlockHeaderSize && (!DecodeBlockHeader(header, h) || !HeaderOk(h) || h.stored <= left - kBlockHeaderSize))
		return Altered(offset);
	// With a good block behind it, it is a block whose length was changed.
	SBlockRef b;
	switch (m_scan.Next(b)) {
	case SCAN_IO_ERROR: return m_in.Failed();
	case SCAN_END_OF_FILE: return Tail();
	default: return Altered(offset);
	}
}

// The file ends without END and TRAILER. What m_list holds is the unsealed tail, behind it there may be half a block.
uint32_t CCheck::Tail()
{
	const uint64_t start = m_out.seals ? m_out.sealed_end : uint64_t(kPrologueSize);
	uint64_t end = start;
	uint32_t late = m_count;		// the first block later than the seal + kTailUs
	for (uint32_t i = 0; i < m_count; ++i) {
		const SBlockRef& b = m_list[i];
		end = b.offset + kBlockHeaderSize + b.h.stored;
		// The writer opens every group at the time of the seal before it, so an earlier block can only be one that
		// was put there to stand for a moment of the sealed part.
		if (end - start > kTailBytes || b.h.t_us < m_out.last_seal_us) {
			m_out.blocks -= m_count - i;
			m_count = i;
			return Altered(b.offset);
		}
		if (late == m_count && b.h.t_us - m_out.last_seal_us > kTailUs)
			late = i;
	}
	if (m_in.Size() - start > kTailBytes)
		return Altered(end);
	m_out.tail_dropped = m_count - late;
	m_out.blocks -= m_count - late;
	m_count = late;
	Give(false);
	return ST_NOT_CLOSED;
}

uint32_t CCheck::Altered(uint64_t offset)
{
	m_out.altered_seq = m_out.blocks;
	m_out.altered_offset = offset;
	Give(false);
	return ST_ALTERED;
}

bool CCheck::Push(const SBlockRef& b)
{
	if (m_count == m_cap) {
		const uint32_t cap = m_cap ? m_cap * 2 : 64;
		SBlockRef* list = static_cast<SBlockRef*>(realloc(m_list, cap * sizeof(SBlockRef)));
		if (!list)
			return false;
		m_list = list;
		m_cap = cap;
	}
	m_list[m_count++] = b;
	++m_out.blocks;
	m_chain = b.chain_after;
	m_raw += b.h.raw;
	m_index = b.h.type == BT_INDEX;
	if (m_index)
		m_raw -= b.h.raw;
	return true;
}

void CCheck::Give(bool sealed)
{
	for (uint32_t i = 0; i < m_count; ++i) {
		const SBlockRef& b = m_list[i];
		if (!sealed) {
			++m_out.tail_blocks;
			if (b.h.t_us > m_out.last_seal_us && b.h.t_us - m_out.last_seal_us > m_out.tail_us)
				m_out.tail_us = b.h.t_us - m_out.last_seal_us;
		}
		if (m_each)
			m_each->Block(b, sealed);
	}
	m_count = 0;
}

}	// namespace

uint32_t CheckStructure(ISrmByteSource& in, SStructure& out, IStructureOut* each_or_null, volatile long* cancel_or_null)
{
	out = SStructure();
	CCheck check(in, out, each_or_null, cancel_or_null);
	out.state = check.Run();
	return out.state;
}

}	// namespace srmd
