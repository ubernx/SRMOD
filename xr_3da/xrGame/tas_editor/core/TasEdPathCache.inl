// Definitions of core/TasEdPathCache.h.

#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "TasEdPathCache.h"

namespace tased {

namespace cache_detail {

const char kMagic[8] = { 'T', 'A', 'S', 'P', 'A', 'T', 'H', 0 };
const size_t kUsedBytes = offsetof(SSample, bag) + sizeof(unsigned);    // the bytes of SSample before its tail padding (4 bytes)
static_assert(kUsedBytes == kSampleUsedBytes, "a field of SSample moved or was added before bag: raise kPathCacheVersion and set the layout constants");

inline FILE* Open(const std::string& file, const char* mode)
{
#ifdef _MSC_VER
	FILE* f = 0;
	return fopen_s(&f, file.c_str(), mode) == 0 ? f : 0;
#else
	return fopen(file.c_str(), mode);
#endif
}

inline bool Exists(const std::string& file)
{
	FILE* f = Open(file, "rb");
	if (f) fclose(f);
	return f != 0;
}

// Opens the cache and checks its magic, header and length: the file positioned at its first sample,
// 0 when a check fails.
inline FILE* OpenChecked(const std::string& file, SPathCacheHeader& out_header)
{
	FILE* f = Open(file, "rb");
	if (!f) return 0;
	char magic[sizeof(kMagic)];
	SPathCacheHeader header = SPathCacheHeader();
	// Only the current version is read: an older cache lacks the notice bits of its time (the verdict marks), so
	// its path is predicted again. The header is read in two parts, the second being finish_tick.
	const size_t v3_size = offsetof(SPathCacheHeader, finish_tick);
	bool ok = fread(magic, 1, sizeof(magic), f) == sizeof(magic) && memcmp(magic, kMagic, sizeof(magic)) == 0
		&& fread(&header, v3_size, 1, f) == 1
		&& header.version == kPathCacheVersion;
	if (ok) ok = fread(&header.finish_tick, sizeof(header.finish_tick), 1, f) == 1;
	ok = ok && header.sample_size == sizeof(SSample) && header.sample_fields == (unsigned)kSampleFields
		&& header.sample_used == (unsigned)kUsedBytes
		&& header.finish_tick >= -1 && (header.finish_tick < 0 || (unsigned)header.finish_tick < header.sample_count);
	if (ok) {
		// The file must hold exactly the promised samples; nothing is allocated before that is known.
		const long body = ftell(f);
		ok = body >= 0 && fseek(f, 0, SEEK_END) == 0;
		const long total = ok ? ftell(f) : -1;
		ok = ok && total >= body && fseek(f, body, SEEK_SET) == 0
			&& (unsigned long long)header.sample_count * sizeof(SSample) == (unsigned long long)(total - body);
	}
	if (!ok) { fclose(f); return 0; }
	out_header = header;
	return f;
}

inline bool Finite(float v) { return v == v && v <= 3.402823466e+38f && v >= -3.402823466e+38f; }

// A sample a path can hold: the values that are drawn and compared are finite, the replayer's cell
// range is a range, and only the flags a cache stores are set (kSampleFlagFromRestore is not stored).
inline bool Plausible(const SSample& s)
{
	const float values[] = { s.pos[0], s.pos[1], s.pos[2], s.vel[0], s.vel[1], s.vel[2], s.yaw, s.pitch, s.body[0], s.body[1], s.body[2], s.health, s.power, s.weight };
	for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i)
		if (!Finite(values[i])) return false;
	return s.cell_begin <= s.cell_end && (s.flags & ~(kSampleFlagBotSteers | 2u)) == 0;
}

}

bool WritePathCache(const std::string& file, unsigned script_hash, unsigned start_hash, float tick_seconds, const CPath& path, int finish_tick)
{
	SPathCacheHeader header;
	header.version = kPathCacheVersion;
	header.finish_tick = finish_tick >= 0 && (size_t)finish_tick < path.Size() ? finish_tick : -1;
	header.script_hash = script_hash;
	header.start_hash = start_hash;
	header.tick_seconds = tick_seconds;
	header.sample_count = (unsigned)path.Size();
	header.sample_size = (unsigned)sizeof(SSample);
	header.sample_fields = kSampleFields;
	header.sample_used = (unsigned)cache_detail::kUsedBytes;
	const std::string temporary = file + ".tmp";
	const std::string previous = file + ".old";
	FILE* f = cache_detail::Open(temporary, "wb");
	if (!f) return false;
	bool ok = fwrite(cache_detail::kMagic, 1, sizeof(cache_detail::kMagic), f) == sizeof(cache_detail::kMagic)
		&& fwrite(&header, sizeof(header), 1, f) == 1;
	unsigned char record[sizeof(SSample)];
	for (size_t i = 0; ok && i < path.Size(); ++i) {
		// The provenance bit kSampleFlagFromRestore is the session's, not the path's: it is not stored.
		SSample sample = path.At(i);
		sample.flags &= ~kSampleFlagFromRestore;
		memset(record, 0, sizeof(record));
		memcpy(record, &sample, cache_detail::kUsedBytes);
		ok = fwrite(record, sizeof(record), 1, f) == 1;
	}
	if (fclose(f) != 0) ok = false;
	if (ok) {
		// Standard C has no replacing rename: the old cache steps aside to <file>.old, the new one
		// takes its name, and only then is the old one removed. When the new one cannot take the
		// name, the old one is put back.
		remove(previous.c_str());
		const bool had_old = rename(file.c_str(), previous.c_str()) == 0;
		if (!had_old && cache_detail::Exists(file)) ok = false;           // the old cache cannot move: keep it
		else if (rename(temporary.c_str(), file.c_str()) != 0) {
			ok = false;
			if (had_old) rename(previous.c_str(), file.c_str());
		}
		else if (had_old) remove(previous.c_str());
	}
	if (!ok) remove(temporary.c_str());
	return ok;
}

bool ReadPathCacheHeader(const std::string& file, SPathCacheHeader& out_header)
{
	FILE* f = cache_detail::OpenChecked(file, out_header);
	if (!f) return false;
	fclose(f);
	return true;
}

bool ReadPathCache(const std::string& file, SPathCacheHeader& out_header, CPath& out_path)
{
	SPathCacheHeader header = SPathCacheHeader();
	FILE* f = cache_detail::OpenChecked(file, header);
	if (!f) return false;
	bool ok = true;
	CPath loaded;
	for (unsigned i = 0; ok && i < header.sample_count; ++i) {
		SSample s;
		ok = fread(&s, sizeof(s), 1, f) == 1 && cache_detail::Plausible(s);
		if (ok) loaded.Push(s);
	}
	fclose(f);
	if (!ok) return false;
	out_header = header;
	out_path = loaded;
	return true;
}

unsigned ScriptHash(const std::string& event_source)
{
	unsigned hash = 2166136261u;
	for (size_t i = 0; i < event_source.size(); ++i) {
		hash ^= (unsigned char)event_source[i];
		hash *= 16777619u;
	}
	return hash;
}

}
