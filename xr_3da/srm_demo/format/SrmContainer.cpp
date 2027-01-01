#include "SrmContainer.h"

#include <stdlib.h>
#include <string.h>

namespace srmd
{
	namespace
	{
		const uint8_t kMagic[8] = { 0x53, 0x52, 0x44, 0x4D, 0x0D, 0x0A, 0x1A, 0x0A };	// "SRDM\r\n\x1A\n"
		const uint8_t kSync[4] = { 0x53, 0x52, 0x42, 0x31 };			// "SRB1"
		const uint8_t kTrailerMark[4] = { 0x53, 0x52, 0x49, 0x58 };	// "SRIX"
		const uint16_t kContainerVersion = 1;
		const size_t kMinDeflate = 64;

		void put16(uint8_t* p, uint16_t v)
		{
			p[0] = uint8_t(v);
			p[1] = uint8_t(v >> 8);
		}
		void put32(uint8_t* p, uint32_t v)
		{
			for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i));
		}
		void put64(uint8_t* p, uint64_t v)
		{
			put32(p, uint32_t(v));
			put32(p + 4, uint32_t(v >> 32));
		}
		uint16_t get16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
		uint32_t get32(const uint8_t* p)
		{
			return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
		}
		uint64_t get64(const uint8_t* p) { return get32(p) | uint64_t(get32(p + 4)) << 32; }

		// The limits of E.12 for one block; the same test for the writer and for the reader.
		bool lengths_ok(const SBlockHeader& h)
		{
			if (h.stored > kMaxStored || h.raw > kMaxRaw) return false;
			if (h.codec == 0 && h.stored != h.raw) return false;
			return h.type != BT_HEAD || (h.stored <= kMaxHead && h.raw <= kMaxHead);
		}

		// Room for n bytes in a malloc buffer whose old content is not needed. n is checked by the caller.
		bool reserve(uint8_t*& buf, size_t& cap, size_t n)
		{
			if (n <= cap) return true;
			size_t want = cap ? cap : size_t(64) << 10;
			while (want < n) want *= 2;
			free(buf);
			cap = 0;
			buf = static_cast<uint8_t*>(malloc(want));
			if (!buf) return false;
			cap = want;
			return true;
		}
	}

	// -----------------------------------------------------------------------------------------
	// Fixed layouts
	// -----------------------------------------------------------------------------------------

	void EncodePrologue(const SPrologue& p, uint8_t out[kPrologueSize])
	{
		memset(out, 0, kPrologueSize);
		memcpy(out, kMagic, sizeof(kMagic));
		put16(out + 8, kContainerVersion);
		put16(out + 10, kPrologueSize);
		memcpy(out + 16, p.take_id, 16);
		memcpy(out + 32, p.process_id, 16);
		put32(out + 48, p.ordinal);
		put32(out + 60, Crc32(0, out, 60));
	}

	bool DecodePrologue(const uint8_t in[kPrologueSize], SPrologue& out)
	{
		if (memcmp(in, kMagic, sizeof(kMagic)) != 0) return false;
		if (get16(in + 8) != kContainerVersion || get16(in + 10) != kPrologueSize) return false;
		if (get32(in + 60) != Crc32(0, in, 60)) return false;
		memcpy(out.take_id, in + 16, 16);
		memcpy(out.process_id, in + 32, 16);
		out.ordinal = get32(in + 48);
		return true;
	}

	void EncodeBlockHeader(const SBlockHeader& h, uint8_t out[kBlockHeaderSize])
	{
		memcpy(out, kSync, sizeof(kSync));
		out[4] = h.type;
		out[5] = h.version;
		out[6] = h.codec;
		out[7] = h.flags;
		put32(out + 8, h.seq);
		put32(out + 12, h.epoch);
		put64(out + 16, h.t_us);
		put32(out + 24, h.stored);
		put32(out + 28, h.raw);
		put32(out + 32, h.records);
		put32(out + 36, h.crc);
	}

	bool DecodeBlockHeader(const uint8_t in[kBlockHeaderSize], SBlockHeader& out)
	{
		if (memcmp(in, kSync, sizeof(kSync)) != 0) return false;
		SBlockHeader h;
		h.type = in[4];
		h.version = in[5];
		h.codec = in[6];
		h.flags = in[7];
		h.seq = get32(in + 8);
		h.epoch = get32(in + 12);
		h.t_us = get64(in + 16);
		h.stored = get32(in + 24);
		h.raw = get32(in + 28);
		h.records = get32(in + 32);
		h.crc = get32(in + 36);
		if (!lengths_ok(h)) return false;
		out = h;
		return true;
	}

	uint32_t BlockCrc(const uint8_t header[36], const void* stored, size_t n)
	{
		return Crc32(Crc32(0, header, 36), stored, n);
	}

	void EncodeTrailer(uint64_t index_offset, uint8_t out[kTrailerSize])
	{
		put64(out, index_offset);
		memcpy(out + 8, kTrailerMark, sizeof(kTrailerMark));
		put32(out + 12, Crc32(0, out, 12));
	}

	bool DecodeTrailer(const uint8_t in[kTrailerSize], uint64_t& index_offset)
	{
		if (memcmp(in + 8, kTrailerMark, sizeof(kTrailerMark)) != 0) return false;
		if (get32(in + 12) != Crc32(0, in, 12)) return false;
		index_offset = get64(in);
		return true;
	}

	// -----------------------------------------------------------------------------------------
	// Chain
	// -----------------------------------------------------------------------------------------

	void CChain::Start(const uint8_t prologue[kPrologueSize])
	{
		m_head = PurposeHash("srdm1/chain", SSpan{ prologue, kPrologueSize });
	}

	void CChain::Add(const uint8_t header[kBlockHeaderSize], const void* stored, size_t n)
	{
		CSha256Fast fast;
		fast.Update(m_head.b, sizeof(m_head.b));
		fast.Update(header, kBlockHeaderSize);
		if (n) fast.Update(stored, n);
		const SSha256 next = fast.Final();
		if (fast.Ok()) {
			m_head = next;
			return;
		}
		// CNG failed in the middle of the message. The chain must never hold anything but the real hash.
		CSha256 slow;
		slow.Update(m_head.b, sizeof(m_head.b));
		slow.Update(header, kBlockHeaderSize);
		if (n) slow.Update(stored, n);
		m_head = slow.Final();
	}

	// -----------------------------------------------------------------------------------------
	// Writer
	// -----------------------------------------------------------------------------------------

	CBlockWriter::CBlockWriter(ISrmByteSink& out, CDeflater& z)
		: m_out(out), m_z(z), m_buf(0), m_cap(0), m_raw_bytes(0), m_seq(0), m_ready(false)
	{
	}

	CBlockWriter::~CBlockWriter()
	{
		free(m_buf);
	}

	bool CBlockWriter::Begin(const SPrologue& p)
	{
		uint8_t prologue[kPrologueSize];
		EncodePrologue(p, prologue);
		m_chain.Start(prologue);
		m_raw_bytes = 0;
		m_seq = 0;
		m_ready = m_out.Write(prologue, sizeof(prologue));
		return m_ready;
	}

	void CBlockWriter::Resume(uint32_t next_seq, const CChain& chain, uint64_t raw_bytes)
	{
		m_chain = chain;
		m_raw_bytes = raw_bytes;
		m_seq = next_seq;
		m_ready = true;
	}

	bool CBlockWriter::Put(uint8_t type, uint8_t version, uint8_t flags, uint32_t epoch, uint64_t t_us,
		uint32_t records, const void* raw, size_t n, bool codec_allowed)
	{
		if (!m_ready || n > kMaxRaw || (!raw && n)) return false;

		SBlockHeader h;
		h.type = type;
		h.version = version;
		h.codec = 0;
		h.flags = flags;
		h.seq = m_seq;
		h.epoch = epoch;
		h.t_us = t_us;
		h.stored = uint32_t(n);
		h.raw = uint32_t(n);
		h.records = records;
		h.crc = 0;

		const void* stored = raw;
		if (codec_allowed && n >= kMinDeflate && type != BT_HEAD && type != BT_SEAL && type != BT_END) {
			// Only a smaller result is of use, so no more room than that is offered.
			const size_t room = n - 1 < kMaxStored ? n - 1 : size_t(kMaxStored);
			size_t packed = 0;
			if (reserve(m_buf, m_cap, room) && m_z.Compress(raw, n, m_buf, room, packed)) {
				h.codec = 1;
				h.stored = uint32_t(packed);
				stored = m_buf;
			}
		}
		if (!lengths_ok(h)) return false;

		uint8_t header[kBlockHeaderSize];
		EncodeBlockHeader(h, header);
		h.crc = BlockCrc(header, stored, h.stored);
		EncodeBlockHeader(h, header);

		if (!m_out.Write(header, sizeof(header)) || (h.stored && !m_out.Write(stored, h.stored))) {
			m_ready = false;
			return false;
		}
		m_chain.Add(header, stored, h.stored);
		m_raw_bytes += n;
		++m_seq;
		return true;
	}

	// -----------------------------------------------------------------------------------------
	// Scanner
	// -----------------------------------------------------------------------------------------

	CBlockScanner::CBlockScanner()
		: m_in(0), m_size(0), m_pos(0), m_bad_budget(0), m_chained(false), m_buf(0), m_cap(0), m_buf_offset(0),
		m_buf_size(0)
	{
	}

	CBlockScanner::~CBlockScanner()
	{
		free(m_buf);
	}

	bool CBlockScanner::Open(ISrmByteSource& in, SPrologue& out)
	{
		m_in = 0;
		m_buf_offset = 0;
		const uint64_t size = in.Size();
		uint8_t prologue[kPrologueSize];
		if (size < kPrologueSize || !in.ReadAt(0, prologue, sizeof(prologue))) return false;
		if (!DecodePrologue(prologue, out)) return false;
		m_in = &in;
		m_size = size;
		m_pos = kPrologueSize;
		// A file may be full of headers that each announce 4 MiB and have a wrong CRC, 40 bytes apart; checking them
		// all would take hours. Real damage costs each byte about once, so this bound is out of its reach.
		m_bad_budget = (uint64_t(64) << 20) + (size < UINT64_MAX / 8 ? size * 4 : UINT64_MAX / 2);
		m_chain.Start(prologue);
		m_chained = true;
		return true;
	}

	// Brings the stored payload of the block at 'offset' into the buffer. The caller has checked n and the bounds.
	bool CBlockScanner::Load(uint64_t offset, uint32_t n) const
	{
		if (m_buf_offset == offset && m_buf_size == n) return true;
		m_buf_offset = 0;
		if (!reserve(m_buf, m_cap, n)) return false;
		if (n && !m_in->ReadAt(offset + kBlockHeaderSize, m_buf, n)) return false;
		m_buf_offset = offset;
		m_buf_size = n;
		return true;
	}

	CBlockScanner::ETry CBlockScanner::TryBlock(uint64_t offset, uint8_t header[kBlockHeaderSize], SBlockHeader& h)
	{
		if (m_size - offset < kBlockHeaderSize) return TRY_BAD;
		if (!m_in->ReadAt(offset, header, kBlockHeaderSize)) return TRY_IO;
		if (!DecodeBlockHeader(header, h)) return TRY_BAD;
		if (h.stored > m_size - offset - kBlockHeaderSize) return TRY_BAD;
		if (h.stored > m_bad_budget) return TRY_BAD;
		if (!Load(offset, h.stored)) return TRY_IO;
		if (BlockCrc(header, m_buf, h.stored) == h.crc) return TRY_GOOD;
		m_bad_budget -= h.stored;
		return TRY_BAD;
	}

	EScan CBlockScanner::Next(SBlockRef& out)
	{
		memset(&out, 0, sizeof(out));
		if (!m_in) return SCAN_IO_ERROR;
		out.offset = m_pos;
		if (m_pos == m_size) return SCAN_END_OF_FILE;
		if (m_size - m_pos == kTrailerSize) {
			uint8_t trailer[kTrailerSize];
			uint64_t index_offset;
			if (!m_in->ReadAt(m_pos, trailer, sizeof(trailer))) return SCAN_IO_ERROR;
			if (DecodeTrailer(trailer, index_offset)) return SCAN_END_OF_FILE;
		}

		uint8_t header[kBlockHeaderSize];
		SBlockHeader h;
		switch (TryBlock(m_pos, header, h)) {
		case TRY_IO: return SCAN_IO_ERROR;
		case TRY_BAD: return SkipDamage(out);
		case TRY_GOOD: break;
		}
		out.h = h;
		if (m_chained) {
			m_chain.Add(header, m_buf, h.stored);
			out.chain_after = m_chain.Head();
			out.chained = true;
		}
		m_pos += kBlockHeaderSize + h.stored;
		return SCAN_BLOCK;
	}

	// Moves from the bad block at m_pos to the next good one, or to the end of the file.
	EScan CBlockScanner::SkipDamage(SBlockRef& out)
	{
		// The longest block there is has 4 MiB behind its header, so the one behind it is still found.
		const uint64_t reach = kBlockHeaderSize + uint64_t(kMaxStored);
		const uint64_t last = m_size - m_pos > reach ? m_pos + reach : m_size;	// last offset worth a look
		uint64_t next = m_size;
		uint64_t at = m_pos + 1;
		uint8_t part[4096];
		while (next == m_size && at <= last && m_size - at >= kBlockHeaderSize) {
			const size_t n = m_size - at < sizeof(part) ? size_t(m_size - at) : sizeof(part);
			if (!m_in->ReadAt(at, part, n)) return SCAN_IO_ERROR;
			// A sync word that the part cuts is found by the next part, which starts 3 bytes before the end of this one.
			const size_t starts = n - (sizeof(kSync) - 1);
			for (size_t i = 0; i < starts && at + i <= last; ++i) {
				if (memcmp(part + i, kSync, sizeof(kSync)) != 0) continue;
				SBlockHeader h;
				// A file may be full of sync words. Where the part holds the whole header, a bad one costs no read.
				if (i + kBlockHeaderSize <= n && !DecodeBlockHeader(part + i, h)) continue;
				uint8_t header[kBlockHeaderSize];
				const ETry result = TryBlock(at + i, header, h);
				if (result == TRY_IO) return SCAN_IO_ERROR;
				if (result == TRY_GOOD) {
					next = at + i;
					break;
				}
			}
			at += starts;
		}
		m_pos = next;
		m_chained = false;
		memset(&out.h, 0, sizeof(out.h));
		return SCAN_DAMAGED_SKIPPED;
	}

	bool CBlockScanner::LoadChecked(const SBlockRef& b) const
	{
		if (!m_in || !lengths_ok(b.h)) return false;
		if (b.offset < kPrologueSize || b.offset > m_size || m_size - b.offset < kBlockHeaderSize) return false;
		if (b.h.stored > m_size - b.offset - kBlockHeaderSize) return false;
		if (!Load(b.offset, b.h.stored)) return false;
		uint8_t header[kBlockHeaderSize];
		EncodeBlockHeader(b.h, header);
		return BlockCrc(header, m_buf, b.h.stored) == b.h.crc;
	}

	bool CBlockScanner::Stored(const SBlockRef& b, void* out, size_t cap) const
	{
		if (b.h.stored > cap || (!out && b.h.stored) || !LoadChecked(b)) return false;
		if (b.h.stored) memcpy(out, m_buf, b.h.stored);
		return true;
	}

	uint32_t MaxRawOf(uint8_t type)
	{
		if (type == BT_HEAD) return kMaxHead;
		if (type == BT_DICT || (type >= BT_FRAME && type <= BT_ACTOR) || (type >= BT_INPUT && type <= BT_LEDGER) || type == BT_SEALED)
			return kMaxStreamRaw;
		return kMaxRaw;
	}

	bool CBlockScanner::Payload(const SBlockRef& b, CInflater& z, void* raw_out, size_t cap) const
	{
		// A hostile stream block could make every reader inflate 16 MiB for a few KiB of stored bytes.
		if (b.h.raw > cap || (!raw_out && b.h.raw) || b.h.raw > MaxRawOf(b.h.type)) return false;
		if (b.h.codec == 0) return Stored(b, raw_out, cap);
		return b.h.codec == 1 && LoadChecked(b) && z.Decompress(m_buf, b.h.stored, raw_out, b.h.raw);
	}
}
