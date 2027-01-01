#include "SrmArchive.h"

#include <stdlib.h>
#include <string.h>

namespace srmd {

namespace {

uint32_t U32(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

// ---------------------------------------------------------------------------------------------
// Trivial encryptor (xr_3da/trivial_encryptor.h), decoding direction
// ---------------------------------------------------------------------------------------------

struct SRandom32
{
	uint32_t seed;
	uint32_t Next(uint32_t range)
	{
		seed = 0x08088405u * seed + 1;
		return (uint32_t)((uint64_t)seed * range >> 32);
	}
};

struct SUnscrambler
{
	uint8_t back[256];
	uint32_t encrypt_seed;

	explicit SUnscrambler(bool russian)
	{
		const uint32_t iterations = russian ? 2048 : 1024;
		const uint32_t table_seed = russian ? 20091958u : 6011979u;
		encrypt_seed = russian ? 20031955u : 24031979u;
		uint8_t alphabet[256];
		for (uint32_t i = 0; i < 256; ++i)
			alphabet[i] = (uint8_t)i;
		SRandom32 r = { table_seed };
		for (uint32_t i = 0; i < iterations; ++i) {
			const uint32_t j = r.Next(256);
			uint32_t k = r.Next(256);
			while (j == k)
				k = r.Next(256);
			const uint8_t t = alphabet[j];
			alphabet[j] = alphabet[k];
			alphabet[k] = t;
		}
		for (uint32_t i = 0; i < 256; ++i)
			back[alphabet[i]] = (uint8_t)i;
	}
};

// ---------------------------------------------------------------------------------------------
// LZHUF decoder (xrCore/lzhuf.cpp, Okumura's LZSS with adaptive Huffman coding), state in an object
// ---------------------------------------------------------------------------------------------

enum
{
	kN = 4096,
	kF = 60,
	kThreshold = 2,
	kNChar = 256 - kThreshold + kF,
	kT = kNChar * 2 - 1,
	kR = kT - 1,
	kMaxFreq = 0x4000
};

const uint8_t kDCode[256] = {
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
	0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
	0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
	0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05,
	0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
	0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09,
	0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B,
	0x0C, 0x0C, 0x0C, 0x0C, 0x0D, 0x0D, 0x0D, 0x0D, 0x0E, 0x0E, 0x0E, 0x0E, 0x0F, 0x0F, 0x0F, 0x0F,
	0x10, 0x10, 0x10, 0x10, 0x11, 0x11, 0x11, 0x11, 0x12, 0x12, 0x12, 0x12, 0x13, 0x13, 0x13, 0x13,
	0x14, 0x14, 0x14, 0x14, 0x15, 0x15, 0x15, 0x15, 0x16, 0x16, 0x16, 0x16, 0x17, 0x17, 0x17, 0x17,
	0x18, 0x18, 0x19, 0x19, 0x1A, 0x1A, 0x1B, 0x1B, 0x1C, 0x1C, 0x1D, 0x1D, 0x1E, 0x1E, 0x1F, 0x1F,
	0x20, 0x20, 0x21, 0x21, 0x22, 0x22, 0x23, 0x23, 0x24, 0x24, 0x25, 0x25, 0x26, 0x26, 0x27, 0x27,
	0x28, 0x28, 0x29, 0x29, 0x2A, 0x2A, 0x2B, 0x2B, 0x2C, 0x2C, 0x2D, 0x2D, 0x2E, 0x2E, 0x2F, 0x2F,
	0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F,
};

// Number of bits of the upper part of a position code by its first byte, from the d_len table.
uint8_t DLen(uint32_t i)
{
	if (i < 0x20) return 3;
	if (i < 0x50) return 4;
	if (i < 0x90) return 5;
	if (i < 0xC0) return 6;
	if (i < 0xF0) return 7;
	return 8;
}

struct SLzhuf
{
	unsigned freq[kT + 1];
	int prnt[kT + kNChar + 1];
	int son[kT];
	uint8_t text[kN + kF];

	const uint8_t* in;
	const uint8_t* in_end;
	uint32_t eof_reads;			// reads past the end; the bit reader looks up to two bytes ahead
	unsigned getbuf, getlen;

	int GetByteRaw()
	{
		if (in == in_end) {
			++eof_reads;
			return -1;
		}
		return *in++;
	}

	void Fill()
	{
		while (getlen <= 8) {
			int i = GetByteRaw();
			if (i < 0)
				i = 0;
			getbuf |= (unsigned)i << (8 - getlen);
			getlen += 8;
		}
	}

	int GetBit()
	{
		Fill();
		const unsigned i = getbuf;
		getbuf <<= 1;
		getlen--;
		return (int)((i & 0x8000) >> 15);
	}

	int GetByte()
	{
		Fill();
		const unsigned i = getbuf;
		getbuf <<= 8;
		getlen -= 8;
		return (int)((i & 0xff00) >> 8);
	}

	void StartHuff()
	{
		int i, j;
		for (i = 0; i < kNChar; i++) {
			freq[i] = 1;
			son[i] = i + kT;
			prnt[i + kT] = i;
		}
		i = 0;
		j = kNChar;
		while (j <= kR) {
			freq[j] = freq[i] + freq[i + 1];
			son[j] = i;
			prnt[i] = prnt[i + 1] = j;
			i += 2;
			j++;
		}
		freq[kT] = 0xffff;
		prnt[kR] = 0;
	}

	void Reconst()
	{
		int i, j, k;
		unsigned f, l;
		j = 0;
		for (i = 0; i < kT; i++) {
			if (son[i] >= kT) {
				freq[j] = (freq[i] + 1) / 2;
				son[j] = son[i];
				j++;
			}
		}
		for (i = 0, j = kNChar; j < kT; i += 2, j++) {
			k = i + 1;
			f = freq[j] = freq[i] + freq[k];
			for (k = j - 1; f < freq[k]; k--) {}
			k++;
			l = (unsigned)(j - k) * sizeof(unsigned);
			memmove(&freq[k + 1], &freq[k], l);
			freq[k] = f;
			memmove(&son[k + 1], &son[k], l);
			son[k] = i;
		}
		for (i = 0; i < kT; i++) {
			if ((k = son[i]) >= kT)
				prnt[k] = i;
			else
				prnt[k] = prnt[k + 1] = i;
		}
	}

	void Update(int c)
	{
		int i, j, k, l;
		if (freq[kR] == kMaxFreq)
			Reconst();
		c = prnt[c + kT];
		do {
			k = (int)++freq[c];
			if ((unsigned)k > freq[l = c + 1]) {
				while ((unsigned)k > freq[++l]) {}
				l--;
				freq[c] = freq[l];
				freq[l] = (unsigned)k;
				i = son[c];
				prnt[i] = l;
				if (i < kT)
					prnt[i + 1] = l;
				j = son[l];
				son[l] = i;
				prnt[j] = c;
				if (j < kT)
					prnt[j + 1] = c;
				son[c] = j;
				c = l;
			}
		} while ((c = prnt[c]) != 0);
	}

	int DecodeChar()
	{
		unsigned c = (unsigned)son[kR];
		while (c < (unsigned)kT) {
			c += (unsigned)GetBit();
			c = (unsigned)son[c];
		}
		c -= kT;
		Update((int)c);
		return (int)c;
	}

	int DecodePosition()
	{
		unsigned i = (unsigned)GetByte();
		const unsigned c = (unsigned)kDCode[i] << 6;
		unsigned j = DLen(i);
		j -= 2;
		while (j--)
			i = (i << 1) + (unsigned)GetBit();
		return (int)(c | (i & 0x3f));
	}
};

}	// namespace

// ---------------------------------------------------------------------------------------------

bool ArchiveFindTable(IArchiveSource& in, STableChunk& out, bool* cut)
{
	out = STableChunk();
	if (cut)
		*cut = false;
	const uint64_t size = in.Size();
	uint64_t at = 0;
	uint8_t ahead[4096];			// heads that lie close together come with one read
	uint64_t ahead_at = 0;
	uint32_t ahead_n = 0;
	// The next step follows from the place alone, so a walk that sees a place again never ends. The place to compare with moves on at
	// every power of two (Brent).
	uint64_t seen = ~(uint64_t)0, next_seen = 1;
	// The engine walks from the start and takes the first chunk of the id.
	for (uint64_t chunks = 0; size >= 8 && at <= size - 8 && (cut || chunks < (uint32_t)kArchiveMaxChunks); ++chunks) {
		if (at == seen)
			return false;
		if (chunks == next_seen) {
			seen = at;
			next_seen *= 2;
		}
		if (at < ahead_at || at + 8 > ahead_at + ahead_n) {
			const bool close = ahead_n && at >= ahead_at && at - ahead_at <= sizeof(ahead);
			const uint64_t rest = size - at;
			ahead_at = at;
			ahead_n = !close ? 8 : rest < sizeof(ahead) ? (uint32_t)rest : (uint32_t)sizeof(ahead);
			if (!in.ReadAt(at, ahead, ahead_n))
				return false;
		}
		const uint8_t* const h = ahead + (at - ahead_at);
		const uint32_t type = U32(h), n = U32(h + 4);
		const uint64_t left = size - at - 8;
		if (n > left && !cut)
			return false;
		if ((type & ~kArchiveCompressMark) == kArchiveTableChunk) {
			out.offset = at + 8;
			out.size = n > left ? (uint32_t)left : n;
			out.compressed = (type & kArchiveCompressMark) != 0;
			if (cut)
				*cut = n > left;
			return true;
		}
		at += 8;
		// SetFilePointer gives the engine 32 bits, and the largest number is its word for a failure: there it stops.
		if (cut && at + (n >> 31 ? 0 : n) >= 0xFFFFFFFFu)
			return false;
		if (n >> 31 && cut) {
			const uint32_t back = 0u - n;		// SetFilePointer
			if (back > at)
				return false;
			at -= back;
		}
		else
			at += n;
	}
	return false;
}

void ArchiveUnscramble(uint8_t* p, size_t n, bool russian)
{
	const SUnscrambler u(russian);
	SRandom32 r = { u.encrypt_seed };
	for (size_t i = 0; i < n; ++i)
		p[i] = u.back[p[i] ^ (uint8_t)(r.Next(256) & 0xff)];
}

bool LzhufDecode(const uint8_t* in, size_t n, uint8_t** out, size_t* out_n, size_t cap, IArchiveMemory* memory, bool* cut)
{
	*out = nullptr;
	*out_n = 0;
	if (cut)
		*cut = false;
	if (n < 4)
		return false;
	const uint32_t size = U32(in);
	if (!size || size > cap)
		return false;
	const auto give = [memory](void* p) { memory ? memory->Give(p) : free(p); };
	SLzhuf* const z = (SLzhuf*)(memory ? memory->Get(sizeof(SLzhuf)) : malloc(sizeof(SLzhuf)));
	uint8_t* const dst = (uint8_t*)(memory ? memory->Get(size + (size_t)kF) : malloc(size + (size_t)kF));
	if (!z || !dst) {
		give(z);
		give(dst);
		return false;
	}
	z->in = in + 4;
	z->in_end = in + n;
	z->eof_reads = 0;
	z->getbuf = z->getlen = 0;
	z->StartHuff();
	memset(z->text, 0, sizeof(z->text));
	for (int i = 0; i < kN - kF; i++)
		z->text[i] = 0x20;
	int r = kN - kF;
	uint32_t count = 0;
	bool unset = false;			// a match took a byte of the window that nobody has set
	while (count < size && (cut || z->eof_reads <= 2)) {
		const int c = z->DecodeChar();
		if (c < 256) {
			dst[count++] = (uint8_t)c;
			z->text[r++] = (uint8_t)c;
			r &= kN - 1;
		} else {
			const int i = (r - z->DecodePosition() - 1) & (kN - 1);
			const int j = c - 255 + kThreshold;
			for (int k = 0; k < j && (cut || count < size); k++) {
				const uint32_t from = (uint32_t)(i + k) & (kN - 1);
				unset = unset || from >= (uint32_t)(kN - kF) + count;		// the first bytes of the result fill that part
				const uint8_t b = z->text[from];
				dst[count++] = b;
				z->text[r++] = b;
				r &= kN - 1;
			}
		}
	}
	if (cut)
		*cut = z->eof_reads > 2 || unset;
	const bool ok = cut || (count == size && z->eof_reads <= 2 && !unset);
	give(z);
	if (!ok) {
		give(dst);
		return false;
	}
	*out = dst;
	*out_n = count;
	return true;
}

int ArchiveParseTable(const uint8_t* table, size_t n, void (*each)(void* ctx, const SArchiveEntry& e), void* ctx)
{
	size_t at = 0;
	int count = 0;
	bool good = true;
	while (at < n) {
		if (n - at < 2)
			return -1;
		const uint32_t size = table[at] | (uint32_t)table[at + 1] << 8;
		at += 2;
		// size_real, size_compressed, crc, name, ptr; the engine's name buffer holds 260 bytes with the terminator. A longer name goes
		// over what lies behind the buffer, and the engine goes on.
		if (size < 16 || size > n - at || count >= kArchiveMaxEntries)
			return -1;
		good = good && size - 16 < 260;
		const uint8_t* p = table + at;
		SArchiveEntry e;
		e.size_real = U32(p);
		e.size_compressed = U32(p + 4);
		e.crc = U32(p + 8);
		e.name = (const char*)(p + 12);
		e.ptr = U32(p + size - 4);
		const void* const end = memchr(e.name, 0, size - 16);
		e.name_n = end ? uint32_t((const char*)end - e.name) : size - 16;
		at += size;
		++count;
		if (each)
			each(ctx, e);
	}
	return good ? count : -1;
}

uint64_t ArchiveNameKey(const char* s, size_t n)
{
	uint64_t h = 14695981039346656037ull;
	for (size_t i = 0; i < n; ++i) {
		uint8_t c = (uint8_t)s[i];
		if (c >= 'A' && c <= 'Z')
			c = (uint8_t)(c + 32);
		h = (h ^ c) * 1099511628211ull;
	}
	return h;
}

// ---------------------------------------------------------------------------------------------

namespace {

struct SFill { CArchiveTable::SItem* items; uint32_t n, cap; };

void FillOne(void* ctx, const SArchiveEntry& e)
{
	SFill& f = *(SFill*)ctx;
	if (f.n >= f.cap)
		return;
	CArchiveTable::SItem& it = f.items[f.n++];
	it.key = ArchiveNameKey(e.name, e.name_n);
	it.ptr = e.ptr;
	it.size_real = e.size_real;
	it.size_compressed = e.size_compressed;
}

void CountOne(void* ctx, const SArchiveEntry&) { ++*(uint32_t*)ctx; }

int CompareItems(const void* a, const void* b)
{
	const uint64_t x = ((const CArchiveTable::SItem*)a)->key, y = ((const CArchiveTable::SItem*)b)->key;
	return x < y ? -1 : x > y ? 1 : 0;
}

}	// namespace

void CArchiveTable::Clear()
{
	free(m_items);
	m_items = nullptr;
	m_count = 0;
	m_table_size = 0;
	m_hash = SSha256();
	m_ok = false;
}

bool CArchiveTable::Read(IArchiveSource& in)
{
	Clear();
	STableChunk c;
	if (!ArchiveFindTable(in, c) || !c.size || c.size > (uint32_t)kArchiveMaxTable)
		return false;
	uint8_t* const stored = (uint8_t*)malloc(c.size);
	if (!stored)
		return false;
	if (!in.ReadAt(c.offset, stored, c.size)) {
		free(stored);
		return false;
	}
	CSha256Fast h;
	h.Update(stored, c.size);
	m_hash = h.Final();
	if (!h.Ok())
		m_hash = Sha256(stored, c.size);
	m_table_size = c.size;

	uint8_t* table = stored;
	size_t table_n = c.size;
	if (c.compressed) {
		ArchiveUnscramble(stored, c.size);
		const bool decoded = LzhufDecode(stored, c.size, &table, &table_n);
		free(stored);
		if (!decoded)
			return false;
	}
	// Counted first: the items stay for the life of the process, and a bound from the table's size is four times what
	// the game's entries need (2.9 against 0.7 MiB, gate L.3).
	uint32_t cap = 0;
	ArchiveParseTable(table, table_n, CountOne, &cap);
	m_items = (SItem*)malloc((cap ? cap : 1) * sizeof(SItem));
	if (!m_items) {
		free(table);
		return false;
	}
	SFill f = { m_items, 0, cap };
	const int parsed = ArchiveParseTable(table, table_n, FillOne, &f);
	free(table);
	m_count = f.n;
	if (parsed < 0)
		return false;
	qsort(m_items, m_count, sizeof(SItem), CompareItems);
	m_ok = true;
	return true;
}

const CArchiveTable::SItem* CArchiveTable::Find(uint64_t key) const
{
	uint32_t lo = 0, hi = m_count;
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (m_items[mid].key < key)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < m_count && m_items[lo].key == key ? &m_items[lo] : nullptr;
}

}	// namespace srmd
