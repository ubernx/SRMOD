// Container of a .srdm file (spec E.1 to E.4, E.11, E.12): prologue, block header, hash chain, trailer, block
// writer and block scanner. What the payloads mean is not known here.
// Standard library only. No function throws. An object belongs to one thread at a time.
#ifndef SRM_CONTAINER_H
#define SRM_CONTAINER_H
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../crypto/SrmCrypto.h"
#include "SrmDeflate.h"

namespace srmd
{
	enum : uint8_t {
		BT_HEAD = 0x01, BT_DICT = 0x02, BT_FRAME = 0x10, BT_CAM = 0x11, BT_WORLD = 0x12, BT_FX = 0x13,
		BT_ENV = 0x14, BT_UI2D = 0x15, BT_SND = 0x16, BT_ACTOR = 0x17, BT_INPUT = 0x20, BT_EVT = 0x21,
		BT_LEDGER = 0x22, BT_SEAL = 0x30, BT_END = 0x31, BT_INDEX = 0x32, BT_SEALED = 0x33	// SrmSealed.h
	};
	enum : uint8_t { BF_KEY = 1, BF_EPOCH_FIRST = 2, BF_GAP = 4, BF_CONT = 8 };
	enum {
		kPrologueSize = 64, kBlockHeaderSize = 40, kTrailerSize = 16,
		kMaxStored = 4u << 20, kMaxRaw = 16u << 20, kMaxHead = 16u << 10, kSplitRaw = 256u << 10,
		// A stream block is closed behind the record that reaches kSplitRaw, and a record has at most kSplitRaw
		// (E.2 rule 4); the rest is framing.
		kMaxStreamRaw = 2 * kSplitRaw + (64u << 10)
	};

	struct SPrologue
	{
		uint8_t take_id[16];
		uint8_t process_id[16];
		uint32_t ordinal;
	};

	struct SBlockHeader
	{
		uint8_t type, version, codec, flags;	// codec: 0 stored, 1 raw deflate
		uint32_t seq, epoch;
		uint64_t t_us;
		uint32_t stored, raw, records, crc;
	};

	// The Decode functions leave 'out' alone when they return false.
	void EncodePrologue(const SPrologue& p, uint8_t out[kPrologueSize]);
	// Magic, version, size and CRC.
	bool DecodePrologue(const uint8_t in[kPrologueSize], SPrologue& out);
	// Writes h.crc as given.
	void EncodeBlockHeader(const SBlockHeader& h, uint8_t out[kBlockHeaderSize]);
	// Sync and the length limits of E.12; not the CRC. An unknown type, version, codec or flag is no error here:
	// the chain covers such a block like any other.
	bool DecodeBlockHeader(const uint8_t in[kBlockHeaderSize], SBlockHeader& out);
	uint32_t BlockCrc(const uint8_t header[36], const void* stored, size_t n);
	// The raw length a reader accepts for the content of a block of this type: kMaxStreamRaw for the stream types
	// (DICT, 10 to 17, 20 to 22, 33), kMaxHead for HEAD, kMaxRaw for INDEX and every other type. Pass 1 does not use it:
	// a block above it is still a good block of the chain.
	uint32_t MaxRawOf(uint8_t type);
	void EncodeTrailer(uint64_t index_offset, uint8_t out[kTrailerSize]);
	// Mark and CRC. Whether the offset is the right one is for the caller to find out.
	bool DecodeTrailer(const uint8_t in[kTrailerSize], uint64_t& index_offset);

	// Running hash over the blocks as stored. A copy continues from the same head.
	class CChain
	{
	public:
		CChain() : m_head() {}
		void Start(const uint8_t prologue[kPrologueSize]);
		void Add(const uint8_t header[kBlockHeaderSize], const void* stored, size_t n);
		const SSha256& Head() const { return m_head; }

	private:
		SSha256 m_head;
	};

	struct ISrmByteSink
	{
		virtual bool Write(const void* p, size_t n) = 0;
		virtual uint64_t Tell() const = 0;
	protected:
		~ISrmByteSink() {}
	};

	struct ISrmByteSource
	{
		virtual bool ReadAt(uint64_t offset, void* p, size_t n) = 0;	// false unless all n bytes were read
		virtual uint64_t Size() const = 0;
	protected:
		~ISrmByteSource() {}
	};

	class CBlockWriter
	{
	public:
		CBlockWriter(ISrmByteSink& out, CDeflater& z);
		~CBlockWriter();

		// Writes the prologue and starts the chain.
		bool Begin(const SPrologue& p);
		// Instead of Begin, for a sink that already holds the blocks before next_seq (the tail of a snapshot, D.6).
		void Resume(uint32_t next_seq, const CChain& chain, uint64_t raw_bytes);

		// One block. Deflates it when codec_allowed and the result is smaller; HEAD, SEAL, END and payloads under
		// 64 bytes are always stored (E.10).
		// False for a block over a limit of E.12: nothing was written and the writer goes on as if not called.
		// False also when the sink fails. The file may then end in half a block, so every later Put fails as well
		// until Begin or Resume; NextSeq, Chain and RawBytes still describe the last complete block.
		bool Put(uint8_t type, uint8_t version, uint8_t flags, uint32_t epoch, uint64_t t_us, uint32_t records,
			const void* raw, size_t n, bool codec_allowed);

		uint32_t NextSeq() const { return m_seq; }
		const CChain& Chain() const { return m_chain; }
		uint64_t RawBytes() const { return m_raw_bytes; }	// sum of the raw lengths so far (a field of END)

	private:
		CBlockWriter(const CBlockWriter&);
		CBlockWriter& operator=(const CBlockWriter&);

		ISrmByteSink& m_out;
		CDeflater& m_z;
		uint8_t* m_buf;		// deflated payload
		size_t m_cap;
		CChain m_chain;
		uint64_t m_raw_bytes;
		uint32_t m_seq;
		bool m_ready;
	};

	enum EScan { SCAN_BLOCK, SCAN_END_OF_FILE, SCAN_DAMAGED_SKIPPED, SCAN_IO_ERROR };

	struct SBlockRef
	{
		SBlockHeader h;
		uint64_t offset;		// of the header
		SSha256 chain_after;	// chain head after this block; all zero unless 'chained'
		bool chained;			// no damage before this block
	};

	// Walks over the blocks of a file. Raw bytes only, nothing is inflated. The file length is read once, in Open.
	class CBlockScanner
	{
	public:
		CBlockScanner();
		~CBlockScanner();

		// False: not a demo, or not readable. 'in' must live as long as the scanner is used.
		bool Open(ISrmByteSource& in, SPrologue& out);

		// SCAN_BLOCK: a block with a good header, inside the file, with a good CRC.
		// SCAN_DAMAGED_SKIPPED: the bytes from out.offset on are no such block; the other fields are zero. The next
		// call gives the next good block, if one starts within 4 MiB behind the bad header, else SCAN_END_OF_FILE.
		// SCAN_END_OF_FILE: the file ends here, or its last 16 bytes are a trailer.
		// SCAN_IO_ERROR: a read failed or there is no memory; the same call may be tried again.
		EScan Next(SBlockRef& out);

		// The payload of a block, as stored and inflated. They may be called for any block at any time after Open,
		// also with a reference made from an offset of INDEX and DecodeBlockHeader. The CRC is checked again, because
		// the file may have changed since. False: does not fit into cap, damaged, not readable, an unknown codec, or
		// not exactly h.raw bytes; Payload also refuses a raw length above MaxRawOf(type). The buffer is then undefined.
		bool Stored(const SBlockRef& b, void* out, size_t cap) const;
		bool Payload(const SBlockRef& b, CInflater& z, void* raw_out, size_t cap) const;

	private:
		CBlockScanner(const CBlockScanner&);
		CBlockScanner& operator=(const CBlockScanner&);

		enum ETry { TRY_GOOD, TRY_BAD, TRY_IO };
		ETry TryBlock(uint64_t offset, uint8_t header[kBlockHeaderSize], SBlockHeader& h);
		EScan SkipDamage(SBlockRef& out);
		bool Load(uint64_t offset, uint32_t n) const;
		bool LoadChecked(const SBlockRef& b) const;

		ISrmByteSource* m_in;
		uint64_t m_size, m_pos;
		uint64_t m_bad_budget;	// bytes of blocks with a wrong CRC that may still be read
		CChain m_chain;
		bool m_chained;

		// The stored payload read last, so that Payload after Next needs no second read.
		mutable uint8_t* m_buf;
		mutable size_t m_cap;
		mutable uint64_t m_buf_offset;	// of its block header; 0: the buffer holds nothing
		mutable uint32_t m_buf_size;
	};
}

#endif
