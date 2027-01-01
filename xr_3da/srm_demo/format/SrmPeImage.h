#pragma once

// Reads the file of a 32-bit Windows program or DLL and says what the loader makes of it in memory: which bytes stand
// where, which of them it changes. Every byte of the file is taken as wrong until it is checked. Pure: standard library
// only, no allocation, nothing throws. Pointers point into the file, which has to stay.

#include <stddef.h>
#include <stdint.h>

namespace srmd {

enum { kPeSections = 32, kPeImports = 256, kPeLeftOut = 512, kPePage = 4096, kPeMaxImage = 256 << 20 };

struct SPeSection
{
	char name[9];				// with a terminator
	uint32_t rva;				// a multiple of the page size
	uint32_t size;				// in memory, whole pages
	uint32_t raw, raw_size;		// the bytes that the file has for it; zeros follow
	bool writable, executable;
};
struct SPeRange { uint32_t rva, n; };
struct SPeImport
{
	const char* dll; size_t dll_n;
	const char* name; size_t name_n;	// null: by its ordinal
	uint32_t ordinal;
	uint32_t slot;				// rva of the pointer that the loader fills
};

class CPeImage
{
public:
	CPeImage() { Clear(); }
	// False: no 32-bit image for this processor, or a header that does not hold.
	bool Open(const uint8_t* file, size_t n);
	// The same from the headers alone, as they lie in memory: the sections have no bytes then, so of what follows only the numbers count.
	bool OpenHeaders(const uint8_t* headers, size_t n) { return Parse(headers, n, HEADERS); }
	// The same from a copy of the whole image as it lies in memory at 'base', which becomes Base(): the loader writes over the one that the
	// file asked for. Only the lists are of use; the loader has filled in what they name.
	bool OpenMemory(const uint8_t* image, size_t n, uint32_t base);

	uint32_t Base() const { return m_base; }			// where the file wants to lie
	uint32_t ImageSize() const { return m_image; }
	uint32_t LinkTime() const { return m_time; }
	uint32_t TimeAt() const { return m_time_at; }		// rva of the link time, and of the size of the image, in the headers
	uint32_t SizeAt() const { return m_size_at; }
	uint32_t Sections() const { return m_sections; }
	const SPeSection& Section(uint32_t i) const { return m_section[i]; }

	// The bytes that the loader puts there before it changes any of them. False: not all inside one section.
	bool Read(uint32_t rva, void* out, uint32_t n) const;

	// Every place where the loader adds the way that the image was moved to a 32-bit word. False: a part of the list does not
	// hold, or an entry is of another kind; the places before it were given.
	typedef void (*SiteFn)(void* ctx, uint32_t rva);
	bool Relocations(SiteFn each, void* ctx) const;
	// Every import, without those that are loaded late. False as above.
	typedef void (*ImportFn)(void* ctx, const SPeImport& v);
	bool Imports(ImportFn each, void* ctx) const;
	// What the loader writes in sections that are not writable: the table of imports and the pointers of the control flow
	// guard. 'n' ranges, not sorted. False: they are not all there.
	bool LeftOut(SPeRange* out, size_t cap, size_t& n) const;

private:
	enum EFrom { WHOLE_FILE, HEADERS, MEMORY };
	void Clear();
	bool Parse(const uint8_t* file, size_t n, EFrom from);
	const uint8_t* At(uint32_t rva, uint32_t n) const;	// in the file; null: not all of it is there
	bool Text(uint32_t rva, const char*& s, size_t& n) const;
	bool Thunks(uint32_t descriptor, ImportFn each, void* ctx, SPeRange& slots, bool& end) const;

	struct SDirectory { uint32_t rva, n; };
	const uint8_t* m_file;
	size_t m_n;
	uint32_t m_base, m_image, m_time, m_time_at, m_size_at, m_sections;
	SDirectory m_import, m_reloc, m_config, m_iat;
	SPeSection m_section[kPeSections];
};

// The bytes of a section as they were found in memory, back to what the file has: 'moved' is how far the image lies from its
// Base. A range that is left out becomes zeros; do the same with the bytes of the file. False: the list of places does not
// hold, and some of them may not be done.
bool PeUndo(const CPeImage& image, uint32_t rva, uint8_t* bytes, uint32_t n, uint32_t moved);
void PeLeaveOut(const SPeRange* ranges, size_t count, uint32_t rva, uint8_t* bytes, uint32_t n);

}	// namespace srmd
