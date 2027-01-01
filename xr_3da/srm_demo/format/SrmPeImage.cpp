// See SrmPeImage.h.
#include "SrmPeImage.h"

#include <string.h>

namespace srmd {

namespace {

uint32_t u16(const uint8_t* p) { return p[0] | uint32_t(p[1]) << 8; }
uint32_t u32(const uint8_t* p) { return u16(p) | u16(p + 2) << 16; }
void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }

enum { kMostThunks = 65536, kMostName = 512 };

// The part of [rva, rva + n) that lies in [from, from + size), as places in the latter.
bool overlap(uint32_t rva, uint32_t n, uint32_t from, uint32_t size, uint32_t& begin, uint32_t& end)
{
	const uint64_t a = rva > from ? rva : from;
	const uint64_t b = uint64_t(rva) + n < uint64_t(from) + size ? uint64_t(rva) + n : uint64_t(from) + size;
	if (a >= b) return false;
	begin = uint32_t(a - from);
	end = uint32_t(b - from);
	return true;
}

}	// namespace

void CPeImage::Clear()
{
	m_file = nullptr;
	m_n = 0;
	m_base = m_image = m_time = m_time_at = m_size_at = m_sections = 0;
	m_import = m_reloc = m_config = m_iat = SDirectory();
	memset(m_section, 0, sizeof(m_section));
}

bool CPeImage::Open(const uint8_t* file, size_t n) { return Parse(file, n, WHOLE_FILE); }

bool CPeImage::OpenMemory(const uint8_t* image, size_t n, uint32_t base)
{
	if (!Parse(image, n, MEMORY)) return false;
	m_base = base;
	return true;
}

bool CPeImage::Parse(const uint8_t* file, size_t n, EFrom from)
{
	Clear();
	if (!file || n < 64 || n > 0x7FFFFFFF || u16(file) != 0x5A4D) return false;
	const size_t pe = u32(file + 0x3C);
	if (pe > n - 24 || memcmp(file + pe, "PE\0\0", 4)) return false;
	const uint32_t machine = u16(file + pe + 4), count = u16(file + pe + 6), optional = u16(file + pe + 20);
	const size_t head = pe + 24;
	if (machine != 0x14C || !count || count > kPeSections || optional < 96 || optional > n - head) return false;
	const uint32_t alignment = u32(file + head + 32);		// of the sections; kernel32.dll has 64 KiB
	if (u16(file + head) != 0x10B || !alignment || alignment % kPePage) return false;
	const uint32_t image = u32(file + head + 56);
	if (!image || image > kPeMaxImage) return false;
	const size_t table = head + optional;
	if (count * size_t(40) > n - table) return false;

	uint32_t end = 0;			// the sections stand in the order of memory and do not overlap
	for (uint32_t i = 0; i < count; ++i)
	{
		const uint8_t* const s = file + table + i * size_t(40);
		SPeSection& v = m_section[i];
		memcpy(v.name, s, 8);
		const uint32_t size = u32(s + 8), raw_size = from == WHOLE_FILE ? u32(s + 16) : 0, flags = u32(s + 36);
		const uint32_t used = size ? size : u32(s + 16);
		v.rva = u32(s + 12);
		if (v.rva % kPePage || v.rva < end || v.rva > image || used > image - v.rva) return Clear(), false;
		v.size = (used + kPePage - 1) / kPePage * kPePage;
		if (v.size > (image + kPePage - 1) / kPePage * kPePage - v.rva) return Clear(), false;
		end = v.rva + v.size;
		v.raw = raw_size ? u32(s + 20) / 512 * 512 : 0;
		v.raw_size = raw_size < v.size ? raw_size : v.size;
		if (from == MEMORY)
		{
			v.raw = v.rva;
			v.raw_size = v.size;
		}
		if (v.raw > n || v.raw_size > n - v.raw) return Clear(), false;
		v.writable = (flags & 0x80000000u) != 0;
		v.executable = (flags & 0x20000000u) != 0;
	}
	m_file = file;
	m_n = n;
	m_sections = count;
	m_image = image;
	m_base = u32(file + head + 28);
	m_time = u32(file + pe + 8);
	m_time_at = uint32_t(pe + 8);
	m_size_at = uint32_t(head + 56);
	const uint32_t room = (optional - 96) / 8, told = u32(file + head + 92), directories = told < room ? told : room;
	const auto directory = [&](uint32_t i, SDirectory& d) {
		if (i >= directories) return;
		d.rva = u32(file + head + 96 + i * 8);
		d.n = u32(file + head + 100 + i * 8);
	};
	directory(1, m_import);
	directory(5, m_reloc);
	directory(10, m_config);
	directory(12, m_iat);
	return true;
}

const uint8_t* CPeImage::At(uint32_t rva, uint32_t n) const
{
	for (uint32_t i = 0; i < m_sections; ++i)
	{
		const SPeSection& s = m_section[i];
		if (rva >= s.rva && rva - s.rva < s.raw_size) return n <= s.raw_size - (rva - s.rva) ? m_file + s.raw + (rva - s.rva) : nullptr;
	}
	return nullptr;
}

bool CPeImage::Read(uint32_t rva, void* out, uint32_t n) const
{
	for (uint32_t i = 0; i < m_sections; ++i)
	{
		const SPeSection& s = m_section[i];
		if (rva < s.rva || rva - s.rva >= s.size) continue;
		const uint32_t at = rva - s.rva;
		if (n > s.size - at) return false;
		const uint32_t have = at >= s.raw_size ? 0 : n < s.raw_size - at ? n : s.raw_size - at;
		if (have) memcpy(out, m_file + s.raw + at, have);
		memset(static_cast<uint8_t*>(out) + have, 0, n - have);
		return true;
	}
	return false;
}

bool CPeImage::Text(uint32_t rva, const char*& s, size_t& n) const
{
	for (uint32_t i = 0; i < m_sections; ++i)
	{
		const SPeSection& v = m_section[i];
		if (rva < v.rva || rva - v.rva >= v.raw_size) continue;
		const size_t left = v.raw_size - (rva - v.rva), room = left < kMostName ? left : size_t(kMostName);
		s = reinterpret_cast<const char*>(m_file + v.raw + (rva - v.rva));
		const void* const end = memchr(s, 0, room);
		n = end ? size_t(static_cast<const char*>(end) - s) : 0;
		return end != nullptr;
	}
	return false;
}

bool CPeImage::Relocations(SiteFn each, void* ctx) const
{
	if (!m_reloc.rva || !m_reloc.n) return true;
	const uint8_t* const p = At(m_reloc.rva, m_reloc.n);
	if (!p) return false;
	uint32_t at = 0;
	while (m_reloc.n - at >= 8)
	{
		const uint32_t page = u32(p + at), size = u32(p + at + 4);
		if (size < 8 || size % 2 || size > m_reloc.n - at || page % kPePage || page >= m_image) return false;
		for (uint32_t i = 8; i < size; i += 2)
		{
			const uint32_t entry = u16(p + at + i), kind = entry >> 12;
			if (kind == 3) each(ctx, page + (entry & 0xFFF));
			else if (kind) return false;
		}
		at += size;
	}
	return true;
}

// The imports of one DLL.
bool CPeImage::Thunks(uint32_t descriptor, ImportFn each, void* ctx, SPeRange& slots, bool& end) const
{
	uint8_t d[20];
	slots = SPeRange();
	end = true;
	if (descriptor < m_import.rva || !Read(descriptor, d, sizeof(d))) return false;
	const uint32_t names = u32(d), dll = u32(d + 12), table = u32(d + 16);
	if (!dll || !table) return true;
	end = false;
	SPeImport v = SPeImport();
	if (!Text(dll, v.dll, v.dll_n)) return false;
	for (uint32_t i = 0; i < kMostThunks; ++i)
	{
		uint8_t t[4];
		const uint32_t from = names ? names : table;
		if (from > 0x7FFFFFFF || table > 0x7FFFFFFF || !Read(from + i * 4, t, 4)) return false;
		const uint32_t thunk = u32(t);
		slots.rva = table;
		slots.n = i * 4;
		if (!thunk) return true;
		v.slot = table + i * 4;
		v.name = nullptr;
		v.name_n = 0;
		v.ordinal = thunk & 0xFFFF;
		if (!(thunk & 0x80000000u))
		{
			v.ordinal = 0;
			if (!Text(thunk + 2, v.name, v.name_n)) return false;
		}
		if (each) each(ctx, v);
	}
	return false;
}

bool CPeImage::Imports(ImportFn each, void* ctx) const
{
	if (!m_import.rva) return true;
	for (uint32_t i = 0; i < kPeImports; ++i)
	{
		SPeRange slots;
		bool end;
		if (!Thunks(m_import.rva + i * 20, each, ctx, slots, end)) return false;
		if (end) return true;
	}
	return false;
}

bool CPeImage::LeftOut(SPeRange* out, size_t cap, size_t& n) const
{
	n = 0;
	const auto add = [&](uint32_t rva, uint32_t size) {
		if (!rva || !size) return true;
		if (n == cap) return false;
		out[n].rva = rva;
		out[n++].n = size;
		return true;
	};
	if (!add(m_iat.rva, m_iat.n)) return false;
	for (uint32_t i = 0; m_import.rva; ++i)
	{
		SPeRange slots;
		bool end;
		if (i == kPeImports || !Thunks(m_import.rva + i * 20, nullptr, nullptr, slots, end)) return false;
		if (end) break;
		if (!add(slots.rva, slots.n)) return false;
	}
	if (!m_config.rva) return true;
	// IMAGE_LOAD_CONFIG_DIRECTORY32: its first word is its length. The fields hold the addresses of the pointers: check and
	// dispatch of the guard, the two of return flow, three of XFG, the mode of cast guard, memcpy.
	static const uint8_t fields[] = { 0x48, 0x4C, 0x84, 0x90, 0xAC, 0xB0, 0xB4, 0xB8, 0xBC };
	uint8_t word[4];
	if (!Read(m_config.rva, word, 4)) return false;
	const uint32_t length = u32(word);
	for (const uint8_t field : fields)
	{
		if (field + 4u > length) break;
		if (!Read(m_config.rva + field, word, 4)) return false;
		const uint32_t address = u32(word);
		if (address > m_base && address - m_base < m_image && !add(address - m_base, 4)) return false;
	}
	return true;
}

bool PeUndo(const CPeImage& image, uint32_t rva, uint8_t* bytes, uint32_t n, uint32_t moved)
{
	if (!moved) return true;
	struct STo { uint32_t rva; uint8_t* bytes; uint32_t n, moved; } to = { rva, bytes, n, moved };
	return image.Relocations([](void* ctx, uint32_t site) {
		const STo& t = *static_cast<STo*>(ctx);
		if (site < t.rva || t.n < 4 || site - t.rva > t.n - 4) return;
		uint8_t* const p = t.bytes + (site - t.rva);
		put32(p, u32(p) - t.moved);
	}, &to);
}

void PeLeaveOut(const SPeRange* ranges, size_t count, uint32_t rva, uint8_t* bytes, uint32_t n)
{
	for (size_t i = 0; i < count; ++i)
	{
		uint32_t begin, end;
		if (overlap(ranges[i].rva, ranges[i].n, rva, n, begin, end)) memset(bytes + begin, 0, end - begin);
	}
}

}	// namespace srmd
