#include "SrmDeflate.h"

#include <stdlib.h>

// Must match srm_zlib.vcxproj. The prefix keeps the library apart from any other zlib in the same program.
#ifndef Z_PREFIX
#define Z_PREFIX
#endif
#include "../../../3rd party/FreeImage/FreeImage/Source/ZLib/zlib.h"

namespace srmd
{
	namespace
	{
		const int kWindowBits = -15;	// negative: no zlib or gzip wrapper
		const size_t kMaxSize = 0x40000000;

		// What the two kinds of stream need is fixed by the window size and the memory level. The caps are the next
		// round numbers above it, so that a damaged stream can never make zlib take more.
		const size_t kDeflateMemory = 320 * 1024;
		const size_t kInflateMemory = 64 * 1024;
	}

	struct SZStream
	{
		z_stream z;
		size_t used;
		size_t cap;
	};

	namespace
	{
		// The allocations are never returned one by one (zlib frees all of them at the end of a stream object), so
		// the sum only grows.
		voidpf capped_alloc(voidpf opaque, uInt items, uInt size)
		{
			SZStream* s = static_cast<SZStream*>(opaque);
			const uint64_t bytes = uint64_t(items) * size;
			if (bytes > s->cap - s->used) return Z_NULL;
			void* p = calloc(items, size);
			if (p) s->used += size_t(bytes);
			return p;
		}

		void capped_free(voidpf, voidpf address)
		{
			free(address);
		}

		SZStream* create(size_t cap)
		{
			SZStream* s = static_cast<SZStream*>(calloc(1, sizeof(SZStream)));
			if (!s) return 0;
			s->cap = cap;
			s->z.zalloc = capped_alloc;
			s->z.zfree = capped_free;
			s->z.opaque = s;
			return s;
		}
	}

	CDeflater::~CDeflater()
	{
		if (!m_stream) return;
		deflateEnd(&m_stream->z);
		free(m_stream);
	}

	bool CDeflater::Init(int level)
	{
		if (level < 1 || level > 9) return false;
		SZStream* s = create(kDeflateMemory);
		if (!s) return false;
		// Memory level 8 and the default strategy are not open to the caller: the distance table of this zlib
		// version is only safe with them (CVE-2018-25032).
		if (deflateInit2(&s->z, level, Z_DEFLATED, kWindowBits, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
			free(s);
			return false;
		}
		if (m_stream) {
			deflateEnd(&m_stream->z);
			free(m_stream);
		}
		m_stream = s;
		return true;
	}

	size_t CDeflater::Bound(size_t raw) const
	{
		if (raw > kMaxSize) return SIZE_MAX;
		return deflateBound(m_stream ? &m_stream->z : Z_NULL, uLong(raw));
	}

	bool CDeflater::Compress(const void* raw, size_t n, void* out, size_t cap, size_t& written)
	{
		written = 0;
		if (!m_stream || (!raw && n) || !out || n > kMaxSize) return false;
		if (cap > kMaxSize * 2) cap = kMaxSize * 2;
		z_stream& z = m_stream->z;
		if (deflateReset(&z) != Z_OK) return false;
		z.next_in = static_cast<Bytef*>(const_cast<void*>(raw));
		z.avail_in = uInt(n);
		z.next_out = static_cast<Bytef*>(out);
		z.avail_out = uInt(cap);
		int result = deflate(&z, Z_FINISH);
		size_t left = z.avail_out;
		if (result == Z_OK && !left) {
			// zlib does not say whether a full buffer holds the whole stream. Offer one byte more: the stream did fit
			// if that byte stays unused.
			Bytef spare;
			z.next_out = &spare;
			z.avail_out = 1;
			result = deflate(&z, Z_FINISH);
			if (!z.avail_out) result = Z_BUF_ERROR;
		}
		z.next_in = Z_NULL;
		z.next_out = Z_NULL;
		if (result != Z_STREAM_END) return false;
		written = cap - left;
		return true;
	}

	CInflater::~CInflater()
	{
		if (!m_stream) return;
		inflateEnd(&m_stream->z);
		free(m_stream);
	}

	bool CInflater::Decompress(const void* in, size_t n, void* out, size_t exact_raw)
	{
		size_t left = 0;
		return Run(in, n, out, exact_raw, left) && !left;
	}

	bool CInflater::DecompressPadded(const void* in, size_t n, void* out, size_t exact_raw)
	{
		size_t left = 0;
		if (!Run(in, n, out, exact_raw, left)) return false;
		for (const unsigned char* p = static_cast<const unsigned char*>(in) + (n - left); left; --left, ++p) {
			if (*p) return false;
		}
		return true;
	}

	// 'left': the bytes of the input behind the end of the stream.
	bool CInflater::Run(const void* in, size_t n, void* out, size_t exact_raw, size_t& left)
	{
		if (!in || (!out && exact_raw) || n > kMaxSize || exact_raw > kMaxSize) return false;
		if (!m_stream) {
			SZStream* s = create(kInflateMemory);
			if (!s) return false;
			if (inflateInit2(&s->z, kWindowBits) != Z_OK) {
				free(s);
				return false;
			}
			m_stream = s;
		}
		else if (inflateReset(&m_stream->z) != Z_OK) return false;

		// zlib refuses a null output pointer even when no room is offered.
		Bytef nothing;
		z_stream& z = m_stream->z;
		z.next_in = static_cast<Bytef*>(const_cast<void*>(in));
		z.avail_in = uInt(n);
		z.next_out = out ? static_cast<Bytef*>(out) : &nothing;
		z.avail_out = uInt(exact_raw);
		const int result = inflate(&z, Z_FINISH);
		z.next_in = Z_NULL;
		z.next_out = Z_NULL;
		left = z.avail_in;
		return result == Z_STREAM_END && !z.avail_out;
	}

	uint32_t Crc32(uint32_t crc, const void* data, size_t size)
	{
		// zlib answers a null pointer with the start value instead of the value so far.
		if (!data) return crc;
		const Bytef* p = static_cast<const Bytef*>(data);
		while (size) {
			const uInt part = size > kMaxSize ? uInt(kMaxSize) : uInt(size);
			crc = uint32_t(crc32(crc, p, part));
			p += part;
			size -= part;
		}
		return crc;
	}
}
