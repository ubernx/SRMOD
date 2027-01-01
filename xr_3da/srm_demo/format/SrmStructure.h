#pragma once

// Pass 1 over a .srdm file (design E.4, E.8, E.11, E.12): does every
// block stand where a recorder puts it, and do the chain, the seals and END prove it? Raw bytes only, nothing is
// inflated and no record is read. For the verifier, the reader and the demo browser.
//
// Pure: standard library types only, nothing throws. Each seal costs a signature check (about 0.7 ms), and the whole
// file is read: call it from a worker thread.

#include "SrmContainer.h"

namespace srmd {

// ST_CLOSED      everything up to the last byte is signed, in a row of keys that starts with key 0 in HEAD.
// ST_NOT_CLOSED  the beginning of such a file, as a crash or a cut leaves it. Nothing proves what lies behind the
//                last valid SEAL (the unsealed tail).
// ST_ALTERED     no recorder leaves such a file.
// ST_IO          a read failed, or there was no memory.
enum { ST_CLOSED = 0, ST_NOT_CLOSED = 1, ST_ALTERED = 2, ST_NOT_SRDM = 3, ST_IO = 4, ST_CANCELLED = 5 };

struct SStructure
{
	uint32_t state;
	// The first block that fails (ST_ALTERED). A block that was changed together with its CRC shows at the SEAL of its
	// group. Bytes behind END count as the block behind END; both fields are 0 for bits in the prologue that no
	// recorder sets.
	uint32_t altered_seq;
	uint64_t altered_offset;
	uint32_t blocks;			// of every type, up to the end or to the block that fails
	uint32_t seals;
	uint64_t last_seal_us;		// 0 without a seal
	uint64_t sealed_end;		// file offset behind the last valid SEAL; 0 without a seal
	// Whole blocks behind the last valid SEAL (with HEAD when there is no seal), and how much later than that seal the
	// latest of them starts. The times are those of the block headers: a record inside may claim a later one. An
	// INDEX in the tail is worth nothing.
	uint32_t tail_blocks;
	uint64_t tail_us;
	// Tail blocks that start later than last_seal_us + 1.5 s: left out of the tail (and of Block() and 'blocks'), the
	// state stays ST_NOT_CLOSED. An honest group is not bounded to 1.5 s (a disk write that stalls delays the seal),
	// so such a torn group is no alteration; a reader would ignore those records anyway (E.11).
	uint32_t tail_dropped;
	uint8_t end_reason;			// 0 unless ST_CLOSED
	// 0: neither certificate nor signature (developer build), 1: valid for the key in the certificate, 2: invalid or
	// incomplete. It does not change 'state'. Whether the key is known or revoked is the caller's question.
	uint32_t head_signature;
	SPublicKey release_key;		// as the certificate names it, also when the signature is invalid; else zero
	SSha256 final_chain;		// after END, for HEAD tag 5 of the next take; zero unless ST_CLOSED
	SPrologue prologue;
	bool stopped;				// ST_NOT_CLOSED because Enough() ended the check: behind the last seal the file was not looked at
};

struct IStructureOut
{
	virtual void Block(const SBlockRef& b, bool sealed) = 0;
	// Asked behind the blocks of every sealed group. True: the check ends in front of that group, which then counts nowhere.
	virtual bool Enough() { return false; }
protected:
	~IStructureOut() {}
};

// Returns out.state. Block() gets the good blocks in file order, group by group: sealed = true once the SEAL of the
// group is verified (INDEX and END: once the file is known to be closed), false for the tail. Nothing behind an
// altered block is looked at, and nothing behind a group with Enough(). After ST_IO and ST_CANCELLED the open group is not reported, and only 'state' and
// what is known about the sealed groups counts. A cancel (any value but 0) is noticed at the next read.
uint32_t CheckStructure(ISrmByteSource& in, SStructure& out, IStructureOut* each_or_null, volatile long* cancel_or_null);

}	// namespace srmd
