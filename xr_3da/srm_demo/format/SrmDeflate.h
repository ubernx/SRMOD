// Raw deflate, inflate and CRC-32 for the blocks of a .srdm file (spec E.10, E.12), over the library srm_zlib.
// Standard library only. An object belongs to one thread at a time.
#ifndef SRM_DEFLATE_H
#define SRM_DEFLATE_H
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace srmd
{
	struct SZStream;

	class CDeflater
	{
	public:
		CDeflater() : m_stream(0) {}
		~CDeflater();

		// Allocates everything the object will ever need (about 270 KB). Levels 1 to 9. May be called again.
		bool Init(int level);

		// Room that Compress needs at most for raw bytes; SIZE_MAX if raw is above the limit of 1 GiB.
		size_t Bound(size_t raw) const;

		// Writes one complete, independent raw deflate stream. False (and written = 0) if it does not fit into cap;
		// the content of out is then undefined and the object stays usable.
		bool Compress(const void* raw, size_t n, void* out, size_t cap, size_t& written);

	private:
		CDeflater(const CDeflater&);
		CDeflater& operator=(const CDeflater&);
		SZStream* m_stream;
	};

	class CInflater
	{
	public:
		CInflater() : m_stream(0) {}
		~CInflater();

		// True only if in holds exactly one complete raw deflate stream of exactly exact_raw bytes. A stream that
		// ends early or late, input behind its end and any error give false; out is then undefined. Never writes
		// behind out + exact_raw.
		bool Decompress(const void* in, size_t n, void* out, size_t exact_raw);
		// The same for a stream that is filled up with zeros behind its end. Any other byte there gives false.
		bool DecompressPadded(const void* in, size_t n, void* out, size_t exact_raw);

	private:
		CInflater(const CInflater&);
		CInflater& operator=(const CInflater&);
		bool Run(const void* in, size_t n, void* out, size_t exact_raw, size_t& left);
		SZStream* m_stream;
	};

	// CRC-32 as in zip and gzip. Start with 0 and pass the result back in to continue.
	uint32_t Crc32(uint32_t crc, const void* data, size_t size);
}

#endif
