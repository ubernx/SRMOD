// See SrmSealedCode.h.
#include "SrmSealedCode.h"

namespace srmd {

namespace {

void name(CByteWriter& w, const SSealedField& f)
{
	const size_t n = f.n < kCodeName ? f.n : size_t(kCodeName);
	w.U8(uint8_t(n));
	for (size_t i = 0; i < n; ++i) w.U8((unsigned char)f.s[i] < 32 || f.s[i] == 127 ? '?' : uint8_t(f.s[i]));
}

bool name(CByteReader& r, SSealedField& f)
{
	f.n = r.U8();
	f.s = reinterpret_cast<const char*>(r.Bytes(f.n));
	return r.Ok() && f.n <= kCodeName;
}

bool bytes(CByteReader& r, void* out, size_t n)
{
	const uint8_t* const p = r.Bytes(n);
	if (p) memcpy(out, p, n);
	return p != nullptr;
}

// A value outside its range: the reader gives nothing more.
template <class T> bool done(CByteReader& r, T& out, bool good)
{
	if (good && r.Ok()) return true;
	out = T();
	r.Bytes(SIZE_MAX);
	return false;
}

}	// namespace

size_t Encode(const SSealedCode& v, uint8_t* out, size_t cap)
{
	CByteWriter w(out, cap);
	w.U8(v.state);
	w.U8(v.flags);
	w.U32(v.full);
	w.U32(v.later);
	w.U64(v.last_us);
	w.U32(v.changes);
	w.U32(v.modules);
	w.U32(v.differ);
	w.U32(v.ranges);
	w.U32(v.slots);
	w.U32(v.regions);
	w.U64(v.region_bytes);
	w.U32(v.kept);
	w.U32(v.not_kept);
	w.Bytes(v.digest, sizeof(v.digest));
	return w.Ok() ? w.Size() : 0;
}

bool Decode(const uint8_t* in, size_t n, SSealedCode& out)
{
	CByteReader r(in, n);
	SSealedCode v = SSealedCode();
	v.state = r.U8();
	v.flags = r.U8();
	v.full = r.U32();
	v.later = r.U32();
	v.last_us = r.U64();
	v.changes = r.U32();
	v.modules = r.U32();
	v.differ = r.U32();
	v.ranges = r.U32();
	v.slots = r.U32();
	v.regions = r.U32();
	v.region_bytes = r.U64();
	v.kept = r.U32();
	v.not_kept = r.U32();
	const bool good = bytes(r, v.digest, sizeof(v.digest)) && v.state <= SCS_FAILED;
	out = good ? v : SSealedCode();
	return good;
}

// ---------------------------------------------------------------------------------------------

void Put(CByteWriter& w, const SCodeHead& v)
{
	w.U8(v.why);
	w.U8(v.flags);
	w.U64(v.at);
	w.U32(v.took_ms);
	w.U32(v.regions);
	w.U64(v.region_bytes);
	w.U64(v.largest);
	w.U32(v.slots_found);
	w.U8(uint8_t(v.functions));
	w.U8(uint8_t(v.modules));
	w.U8(uint8_t(v.slots));
}

bool Get(CByteReader& r, SCodeHead& v)
{
	v.why = r.U8();
	v.flags = r.U8();
	v.at = r.U64();
	v.took_ms = r.U32();
	v.regions = r.U32();
	v.region_bytes = r.U64();
	v.largest = r.U64();
	v.slots_found = r.U32();
	v.functions = r.U8();
	v.modules = r.U8();
	v.slots = r.U8();
	return done(r, v, v.functions <= kCodeFunctions && v.modules <= kCodeModules && v.slots <= kCodeSlots);
}

void Put(CByteWriter& w, const SCodeFunction& v)
{
	name(w, v.name);
	name(w, v.module);
	name(w, v.leads_to);
	w.U32(v.rva);
	w.U8(v.flags);
	w.Bytes(v.memory, sizeof(v.memory));
	w.Bytes(v.file, sizeof(v.file));
}

bool Get(CByteReader& r, SCodeFunction& v)
{
	const bool names = name(r, v.name) && name(r, v.module) && name(r, v.leads_to);
	v.rva = r.U32();
	v.flags = r.U8();
	return done(r, v, names && bytes(r, v.memory, sizeof(v.memory)) && bytes(r, v.file, sizeof(v.file)));
}

void Put(CByteWriter& w, const SCodeModule& v)
{
	name(w, v.name);
	w.U8(v.status);
	w.U8(v.flags);
	w.U32(v.link_time);
	w.U32(v.image_size);
	w.U32(v.file_size);
	w.Bytes(v.file_hash, sizeof(v.file_hash));
	w.U32(v.left_out);
	w.U32(v.ranges_found);
	w.U8(uint8_t(v.sections));
	w.U8(uint8_t(v.ranges));
}

bool Get(CByteReader& r, SCodeModule& v)
{
	bool good = name(r, v.name);
	v.status = r.U8();
	v.flags = r.U8();
	v.link_time = r.U32();
	v.image_size = r.U32();
	v.file_size = r.U32();
	good = good && bytes(r, v.file_hash, sizeof(v.file_hash));
	v.left_out = r.U32();
	v.ranges_found = r.U32();
	v.sections = r.U8();
	v.ranges = r.U8();
	return done(r, v, good && v.status <= SCM_NOT_READ && v.sections <= kCodeSections && v.ranges <= kCodeRanges);
}

void Put(CByteWriter& w, const SCodeSection& v)
{
	for (const char c : v.name) w.U8(c && ((unsigned char)c < 32 || c == 127) ? '?' : uint8_t(c));
	w.U32(v.rva);
	w.U32(v.size);
	w.U8(v.flags);
	w.Bytes(v.flags & SCT_MEMORY_ONLY ? v.memory_hash : v.file_hash, sizeof(v.file_hash));
	if (v.flags & SCT_DIFFERS) w.Bytes(v.memory_hash, sizeof(v.memory_hash));
}

bool Get(CByteReader& r, SCodeSection& v)
{
	bool good = bytes(r, v.name, sizeof(v.name));
	v.rva = r.U32();
	v.size = r.U32();
	v.flags = r.U8();
	good = good && bytes(r, v.file_hash, sizeof(v.file_hash));
	if (v.flags & SCT_DIFFERS) good = good && bytes(r, v.memory_hash, sizeof(v.memory_hash));
	else if ((v.flags & (SCT_NOT_READ | SCT_MEMORY_ONLY)) == SCT_NOT_READ) memset(v.memory_hash, 0, sizeof(v.memory_hash));
	else memcpy(v.memory_hash, v.file_hash, sizeof(v.memory_hash));
	if (v.flags & SCT_MEMORY_ONLY) memset(v.file_hash, 0, sizeof(v.file_hash));
	return done(r, v, good);
}

void Put(CByteWriter& w, const SCodeRange& v)
{
	w.U32(v.rva);
	w.U32(v.length);
	w.U8(uint8_t(v.n));
	w.Bytes(v.file, v.n);
	w.Bytes(v.memory, v.n);
}

bool Get(CByteReader& r, SCodeRange& v)
{
	v.rva = r.U32();
	v.length = r.U32();
	v.n = r.U8();
	const bool good = v.n && v.n <= kCodeBytes && v.n <= v.length;
	v.file = good ? r.Bytes(v.n) : nullptr;
	v.memory = good ? r.Bytes(v.n) : nullptr;
	return done(r, v, good);
}

void Put(CByteWriter& w, const SCodeSlot& v)
{
	w.U8(uint8_t(v.module));
	w.U32(v.rva);
	w.U8(v.flags);
	name(w, v.dll);
	name(w, v.function);
	name(w, v.leads_to);
}

bool Get(CByteReader& r, SCodeSlot& v)
{
	v.module = r.U8();
	v.rva = r.U32();
	v.flags = r.U8();
	const bool names = name(r, v.dll) && name(r, v.function) && name(r, v.leads_to);
	return done(r, v, names && v.module < kCodeModules);
}

}	// namespace srmd
