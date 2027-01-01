// See SrmSealedFiles.h.
#include "SrmSealedFiles.h"
#include "SrmCodec.h"
#include "SrmHeapSort.h"

#include <stdlib.h>
#include <string.h>

namespace srmd {

namespace {

inline size_t written(const CByteWriter& w) { return w.Ok() ? w.Size() : 0; }

void copy(CByteReader& r, SSha256& to)
{
	const uint8_t* const p = r.Bytes(sizeof(to.b));
	if (p) memcpy(to.b, p, sizeof(to.b));
}

// u16 length, bytes. 'n' is at most kSealedMaxName.
bool name(CByteReader& r, const char*& s, uint32_t& n)
{
	n = r.U16();
	s = n <= kSealedMaxName ? (const char*)r.Bytes(n) : nullptr;
	return s != nullptr && r.Ok();
}

template <class T> bool done(const CByteReader& r, bool good, const T& v, T& out)
{
	good = good && r.Ok();
	out = good ? v : T();
	return good;
}

void put_le(uint8_t* out, uint64_t v, int n)
{
	for (int i = 0; i < n; ++i) out[i] = uint8_t(v >> (8 * i));
}

uint32_t get32(const uint8_t* p) { return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

}	// namespace

// ---------------------------------------------------------------------------------------------
// Extents
// ---------------------------------------------------------------------------------------------

void* CExtentTable::Get(size_t n) { return m_memory ? m_memory->Get(n) : malloc(n); }
void CExtentTable::Give(void* p) { m_memory ? m_memory->Give(p) : free(p); }

void CExtentTable::Clear()
{
	Give(m_table);
	Give(m_rows);
	Give(m_of);
	Give(m_extents);
	m_table = nullptr;
	m_rows = nullptr;
	m_of = nullptr;
	m_extents = nullptr;
	m_row_count = m_count = 0;
	m_damaged = false;
}

namespace {

struct SRows { SArchiveEntry* p; uint32_t n, cap; };

void CountRow(void* ctx, const SArchiveEntry&) { ++*(uint32_t*)ctx; }
void KeepRow(void* ctx, const SArchiveEntry& e)
{
	SRows& r = *(SRows*)ctx;
	if (r.n < r.cap) r.p[r.n++] = e;
}

}	// namespace

bool CExtentTable::Read(const uint8_t* stored, size_t n, bool compressed)
{
	Clear();
	if (!n || n > kSealedMaxTable)
		return false;
	uint8_t* const bytes = (uint8_t*)Get(n);
	if (!bytes)
		return false;
	memcpy(bytes, stored, n);
	size_t table_n = n;
	m_table = bytes;
	bool cut = false;
	if (compressed)
	{
		ArchiveUnscramble(bytes, n);
		const bool good = LzhufDecode(bytes, n, &m_table, &table_n, kSealedMaxTable, m_memory, &cut);
		Give(bytes);
		if (!good)
		{
			m_table = nullptr;
			return false;
		}
	}
	uint32_t rows = 0;
	const bool damaged = ArchiveParseTable(m_table, table_n, CountRow, &rows) < 0 || cut;
	if (damaged && !rows)
	{
		Clear();
		return false;
	}
	// A row has at least 18 bytes, so there are at most 233016 of them.
	uint32_t* const order = (uint32_t*)Get((rows + 1) * sizeof(uint32_t));
	m_rows = (SArchiveEntry*)Get((rows + 1) * sizeof(SArchiveEntry));
	m_of = (uint32_t*)Get((rows + 1) * sizeof(uint32_t));
	m_extents = (SArchiveExtent*)Get((rows + 1) * sizeof(SArchiveExtent));
	if (!order || !m_rows || !m_of || !m_extents)
	{
		Give(order);
		Clear();
		return false;
	}
	SRows keep = { m_rows, 0, rows };
	ArchiveParseTable(m_table, table_n, KeepRow, &keep);
	m_row_count = keep.n;
	m_damaged = damaged;

	// Rows with the same place stand together after the sort, the first one of the table in front.
	uint32_t n_order = 0;
	for (uint32_t i = 0; i < m_row_count; ++i)
	{
		m_of[i] = kNoExtent;
		if (m_rows[i].size_compressed || m_rows[i].size_real) order[n_order++] = i;
	}
	const SArchiveEntry* const row = m_rows;
	HeapSort(order, n_order, [row](uint32_t x, uint32_t y)
	{
		const SArchiveEntry &a = row[x], &b = row[y];
		if (a.ptr != b.ptr) return a.ptr < b.ptr;
		if (a.size_compressed != b.size_compressed) return a.size_compressed < b.size_compressed;
		if (a.size_real != b.size_real) return a.size_real < b.size_real;
		return x < y;
	});
	for (uint32_t i = 0, first = 0; i < n_order; ++i)
	{
		const SArchiveEntry &a = row[order[first]], &b = row[order[i]];
		if (a.ptr != b.ptr || a.size_compressed != b.size_compressed || a.size_real != b.size_real) first = i;
		m_of[order[i]] = order[first];
	}
	Give(order);
	// From the first row of an extent to its number. A first row comes before the others of its extent.
	for (uint32_t i = 0; i < m_row_count; ++i)
	{
		if (m_of[i] == kNoExtent)
			continue;
		if (m_of[i] != i)
		{
			m_of[i] = m_of[m_of[i]];
			continue;
		}
		const SArchiveExtent e = { m_rows[i].ptr, m_rows[i].size_compressed, m_rows[i].size_real };
		m_extents[m_count] = e;
		m_of[i] = m_count++;
	}
	return true;
}

void CArchiveRoot::Begin(uint64_t size, const SSha256& table_hash, uint32_t n)
{
	m_hash.Reset();
	uint8_t v[8];
	m_hash.Update("srdm-v1/archive", 15);
	put_le(v, size, 8);
	m_hash.Update(v, 8);
	m_hash.Update(table_hash.b, sizeof(table_hash.b));
	put_le(v, n, 4);
	m_hash.Update(v, 4);
}

// ---------------------------------------------------------------------------------------------
// Bodies
// ---------------------------------------------------------------------------------------------

size_t Encode(const SSealedTable& v, uint8_t* out, size_t cap)
{
	const bool left_out = (v.flags & STF_LEFT_OUT) != 0;
	if (left_out ? v.size <= kSealedMaxTable : v.size > kSealedMaxTable) return 0;
	CByteWriter w(out, cap);
	w.U32(v.archive);
	w.U8(v.flags);
	w.U32(v.size);
	if (!left_out) w.Bytes(v.bytes, v.size);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedTable& out)
{
	CByteReader r(in, n);
	SSealedTable v = SSealedTable();
	v.archive = r.U32();
	v.flags = r.U8();
	v.size = r.U32();
	bool good = r.Ok();
	if (good && !(v.flags & STF_LEFT_OUT))
	{
		good = v.size <= kSealedMaxTable;
		if (good) v.bytes = r.Bytes(v.size);
	}
	return done(r, good, v, out);
}

SExtentBad SSealedExtents::Bad(uint32_t i) const
{
	const uint8_t* const p = bad + 5 * (size_t)i;
	const SExtentBad b = { get32(p), p[4] };
	return b;
}

size_t Encode(uint32_t archive, uint32_t first, uint32_t count, const SExtentBad* bad, uint32_t bad_count, const uint8_t* digests,
	uint8_t* out, size_t cap)
{
	if (!count || count > kSealedMaxExtents || bad_count > count || first > kArchiveMaxEntries) return 0;
	CByteWriter w(out, cap);
	w.U32(archive);
	w.U32(first);
	w.U32(count);
	w.U32(bad_count);
	for (uint32_t i = 0; i < bad_count; ++i)
	{
		if (bad[i].at >= count || (i && bad[i].at <= bad[i - 1].at)) return 0;
		w.U32(bad[i].at);
		w.U8(bad[i].status);
	}
	w.Bytes(digests, 8 * (size_t)count);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedExtents& out)
{
	CByteReader r(in, n);
	SSealedExtents v = SSealedExtents();
	v.archive = r.U32();
	v.first = r.U32();
	v.count = r.U32();
	v.bad_count = r.U32();
	bool good = r.Ok() && v.count && v.count <= kSealedMaxExtents && v.bad_count <= v.count && v.first <= kArchiveMaxEntries;
	if (good)
	{
		v.bad = r.Bytes(5 * (size_t)v.bad_count);
		v.digests = r.Bytes(8 * (size_t)v.count);
		good = r.Ok();
		for (uint32_t i = 0; good && i < v.bad_count; ++i)
			good = v.Bad(i).at < v.count && (!i || v.Bad(i).at > v.Bad(i - 1).at);
	}
	return done(r, good, v, out);
}

size_t Encode(const SSealedArchive& v, uint8_t* out, size_t cap)
{
	CByteWriter w(out, cap);
	w.U32(v.archive);
	w.U8(v.status);
	w.U64(v.size);
	w.Bytes(v.root.b, sizeof(v.root.b));
	w.U32(v.extents);
	w.U32(v.unreadable);
	w.U64(v.hashed_at);
	w.U32(v.ms);
	w.U32(v.rows);
	w.U8(v.flags);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedArchive& out)
{
	CByteReader r(in, n);
	SSealedArchive v = SSealedArchive();
	v.archive = r.U32();
	v.status = r.U8();
	v.size = r.U64();
	copy(r, v.root);
	v.extents = r.U32();
	v.unreadable = r.U32();
	v.hashed_at = r.U64();
	v.ms = r.U32();
	v.rows = r.U32();
	v.flags = r.U8();
	return done(r, v.unreadable <= v.extents, v, out);
}

size_t Encode(const SSealedLoose& v, uint8_t* out, size_t cap)
{
	if (v.name_n > kSealedMaxName) return 0;
	CByteWriter w(out, cap);
	w.U8(v.status);
	w.U8(v.flags);
	w.U8(v.cls);
	w.U64(v.size);
	w.Bytes(v.hash.b, sizeof(v.hash.b));
	w.U64(v.hashed_at);
	w.U16(uint16_t(v.name_n));
	w.Bytes(v.name, v.name_n);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedLoose& out)
{
	CByteReader r(in, n);
	SSealedLoose v = SSealedLoose();
	v.status = r.U8();
	v.flags = r.U8();
	v.cls = r.U8();
	v.size = r.U64();
	copy(r, v.hash);
	v.hashed_at = r.U64();
	const bool good = name(r, v.name, v.name_n);
	return done(r, good, v, out);
}

size_t Encode(const SSealedLooseText& v, uint8_t* out, size_t cap)
{
	if (v.name_n > kSealedMaxName) return 0;
	CByteWriter w(out, cap);
	w.U16(uint16_t(v.name_n));
	w.Bytes(v.name, v.name_n);
	w.U32(v.changed);
	w.U32(v.text_n);
	w.Bytes(v.text, v.text_n);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedLooseText& out)
{
	CByteReader r(in, n);
	SSealedLooseText v = SSealedLooseText();
	bool good = name(r, v.name, v.name_n);
	v.changed = r.U32();
	v.text_n = r.U32();
	good = good && r.Ok() && v.text_n <= r.Left();
	if (good) v.text = (const char*)r.Bytes(v.text_n);
	return done(r, good, v, out);
}

size_t Encode(const SSealedProbe& v, uint8_t* out, size_t cap)
{
	if (v.size > kProbeBlock) return 0;
	CByteWriter w(out, cap);
	w.U32(v.number);
	w.U32(v.archive);
	w.U64(v.offset);
	w.U32(v.size);
	w.Bytes(v.hash.b, sizeof(v.hash.b));
	w.U8(v.flags);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedProbe& out)
{
	CByteReader r(in, n);
	SSealedProbe v = SSealedProbe();
	v.number = r.U32();
	v.archive = r.U32();
	v.offset = r.U64();
	v.size = r.U32();
	copy(r, v.hash);
	v.flags = r.U8();
	return done(r, v.size <= kProbeBlock, v, out);
}

bool ProbePlace(uint64_t value, const uint64_t* sizes, uint32_t n, uint32_t& archive, uint64_t& offset, uint32_t& size)
{
	archive = 0;
	offset = 0;
	size = 0;
	uint64_t blocks = 0;
	for (uint32_t i = 0; i < n; ++i) blocks += sizes[i] / kProbeBlock + (sizes[i] % kProbeBlock != 0);
	if (!blocks)
		return false;
	uint64_t at = value % blocks;
	for (uint32_t i = 0; i < n; ++i)
	{
		const uint64_t here = sizes[i] / kProbeBlock + (sizes[i] % kProbeBlock != 0);
		if (at < here)
		{
			archive = i;
			offset = at * kProbeBlock;
			const uint64_t left = sizes[i] - offset;
			size = left < kProbeBlock ? uint32_t(left) : uint32_t(kProbeBlock);
			return true;
		}
		at -= here;
	}
	return false;
}

size_t Encode(const SSealedScan& v, uint8_t* out, size_t cap)
{
	CByteWriter w(out, cap);
	w.U8(v.state);
	w.U8(v.slowed);
	w.U8(v.waits);
	w.U8(v.trickles);
	w.U32(v.steps);
	w.U32(v.archives_done);
	w.U32(v.archives);
	w.U32(v.extents_done);
	w.U32(v.extents);
	w.U64(v.bytes_done);
	w.U64(v.bytes);
	w.U32(v.loose_done);
	w.U32(v.loose);
	w.U32(v.waiting);
	w.U32(v.looked);
	w.U32(v.queued);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedScan& out)
{
	CByteReader r(in, n);
	SSealedScan v = SSealedScan();
	v.state = r.U8();
	v.slowed = r.U8();
	v.waits = r.U8();
	v.trickles = r.U8();
	v.steps = r.U32();
	v.archives_done = r.U32();
	v.archives = r.U32();
	v.extents_done = r.U32();
	v.extents = r.U32();
	v.bytes_done = r.U64();
	v.bytes = r.U64();
	v.loose_done = r.U32();
	v.loose = r.U32();
	v.waiting = r.U32();
	v.looked = r.U32();
	v.queued = r.U32();
	return done(r, true, v, out);
}

// ---------------------------------------------------------------------------------------------
// Lines
// ---------------------------------------------------------------------------------------------

CMountLines::~CMountLines() { m_memory ? m_memory->Give(m_p) : free(m_p); }

void CMountLines::Add(const char* s, size_t n)
{
	if (!m_ok) return;
	if (n > m_cap - m_n)
	{
		size_t cap = m_cap ? m_cap : 4096;
		while (cap - m_n < n && cap < (size_t(1) << 30)) cap *= 2;
		char* const p = cap - m_n < n ? nullptr : (char*)(m_memory ? m_memory->Get(cap) : malloc(cap));
		if (!p)
		{
			m_ok = false;
			return;
		}
		if (m_n) memcpy(p, m_p, m_n);
		m_memory ? m_memory->Give(m_p) : free(m_p);
		m_p = p;
		m_cap = cap;
	}
	if (n) memcpy(m_p + m_n, s, n);
	m_n += n;
}

void CMountLines::Field(const char* s, size_t n)
{
	if (!m_first) Add("\t", 1);
	m_first = false;
	const size_t at = m_n;
	Add(s, n);
	if (!m_ok) return;
	for (size_t i = at; i < m_n; ++i)
		if ((unsigned char)m_p[i] < 32 || m_p[i] == 127) m_p[i] = '?';
}

void CMountLines::Field(const char* s) { Field(s, strlen(s)); }

void CMountLines::Number(uint64_t v)
{
	char text[20];
	size_t at = sizeof(text);
	do text[--at] = char('0' + v % 10); while (v /= 10);
	Field(text + at, sizeof(text) - at);
}

void CMountLines::Hash(const SSha256& v)
{
	static const char digits[] = "0123456789abcdef";
	char text[64];
	for (int i = 0; i < 32; ++i)
	{
		text[2 * i] = digits[v.b[i] >> 4];
		text[2 * i + 1] = digits[v.b[i] & 15];
	}
	Field(text, 64);
}

void CMountLines::End()
{
	Add("\n", 1);
	m_first = true;
}

namespace {

void Maybe(CMountLines& out, bool known, uint64_t v) { if (known) out.Number(v); else out.Unknown(); }

}	// namespace

void CLooseRest::Add(const char* name, size_t n, uint32_t size, uint32_t mtime)
{
	uint8_t v[9] = {};
	put_le(v + 1, size, 4);
	put_le(v + 5, mtime, 4);
	m_hash.Update(name, n);
	m_hash.Update(v, sizeof(v));
}

void AddLine(CMountLines& out, const SMountHead& v)
{
	out.Field("mount");
	out.Field(v.kind == MNT_START ? "start" : v.kind == MNT_LATER ? "later" : "end");
	out.Number(v.now);
	out.Number(v.process_start);
	if (v.config_known) out.Hash(v.config); else out.Unknown();
	out.Number(v.archives);
	out.Number(v.aliases);
	out.Number(v.loose);
	out.Number(v.other);
	out.Number(v.looked_at);
	out.Number(v.looked_from);
	out.Number(v.part);
	out.Number(v.more ? 1 : 0);
	out.Number(v.missing);
	Maybe(out, v.folder_known, v.folder_same ? 1 : 0);
	Maybe(out, v.usn_known, v.usn);
	out.Number(v.behind ? 1 : 0);
	out.Number(v.mount);
	out.Number(v.rest);
	if (v.rest_known) out.Hash(v.rest_hash); else out.Unknown();
	out.End();
}

void AddLine(CMountLines& out, const SMountArchive& v)
{
	out.Field("archive");
	out.Number(v.index);
	out.Field(v.name, v.name_n);
	out.Number(v.size);
	if (v.table_known) out.Hash(v.table); else out.Unknown();
	out.Number(v.writer_at_mount ? 1 : 0);
	Maybe(out, v.disk.known, v.disk.written);
	Maybe(out, v.disk.known, v.disk.changed);
	Maybe(out, v.same_known, v.same ? 1 : 0);
	Maybe(out, v.disk.usn_known, v.disk.usn);
	out.Number(v.noticed);
	out.End();
}

void AddLine(CMountLines& out, const SMountAlias& v)
{
	out.Field("alias");
	out.Field(v.name, v.name_n);
	out.Number(v.flags);
	out.Field(v.path, v.path_n);
	out.End();
}

void AddLine(CMountLines& out, const SMountLoose& v)
{
	out.Field("loose");
	out.Field(v.name, v.name_n);
	out.Number(v.cls);
	out.Number(v.size);
	out.Number(v.mtime);
	Maybe(out, v.disk.known, v.disk.size);
	Maybe(out, v.disk.known, v.disk.written);
	Maybe(out, v.disk.known, v.disk.changed);
	Maybe(out, v.disk.usn_known, v.disk.usn);
	Maybe(out, v.disk.folders_known, v.disk.folders);
	Maybe(out, v.disk.elsewhere_known, v.disk.elsewhere ? 1 : 0);
	Maybe(out, v.disk.first_known, v.disk.first ? 1 : 0);
	Maybe(out, v.disk.writer_known, v.disk.writer ? 1 : 0);
	out.Number(v.used ? 1 : 0);
	out.End();
}

namespace {

struct SField { const char* s; size_t n; };

bool Is(const SField& f, const char* s) { return f.n == strlen(s) && !memcmp(f.s, s, f.n); }

struct SFields
{
	enum { kMax = 24 };
	SField f[kMax];
	size_t n, at;
	bool ok;

	SField Take()
	{
		const SField none = { "", 0 };
		if (at >= n) ok = false;
		return ok ? f[at++] : none;
	}
	uint64_t Number(uint64_t most = ~0ull)
	{
		const SField t = Take();
		uint64_t v = 0;
		if (!t.n) ok = false;
		for (size_t i = 0; ok && i < t.n; ++i)
		{
			const unsigned d = unsigned(t.s[i]) - '0';
			ok = d < 10 && v <= (~0ull - d) / 10;
			if (ok) v = v * 10 + d;
		}
		if (v > most) ok = false;
		return ok ? v : 0;
	}
	// A number or '-'.
	uint64_t Maybe(bool& known, uint64_t most = ~0ull)
	{
		known = !Unknown();
		const uint64_t v = known ? Number(most) : 0;
		known = known && ok;
		return v;
	}
	uint32_t Number32() { return uint32_t(Number(0xFFFFFFFFu)); }
	bool Unknown()
	{
		if (at >= n || !Is(f[at], "-")) return false;
		++at;
		return true;
	}
	bool Hash(SSha256& out)
	{
		if (Unknown()) return false;
		const SField t = Take();
		if (t.n != 64) ok = false;
		for (size_t i = 0; ok && i < 64; ++i)
		{
			const char c = t.s[i];
			const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
			ok = v >= 0;
			if (ok) out.b[i / 2] = uint8_t(i & 1 ? out.b[i / 2] | v : v << 4);
		}
		return ok;
	}
	void Name(const char*& s, uint32_t& length)
	{
		const SField t = Take();
		if (t.n > kSealedMaxName) ok = false;
		s = ok ? t.s : "";
		length = ok ? uint32_t(t.n) : 0;
	}
};

}	// namespace

bool CMountReader::Next(SMountLine& out)
{
	out = SMountLine();
	if (!m_left || m_bad) return false;
	const char* const end = (const char*)memchr(m_p, '\n', m_left);
	if (!end)
	{
		m_bad = true;
		return false;
	}
	SFields f = SFields();
	f.ok = true;
	const char* from = m_p;
	for (const char* p = m_p; p <= end && f.n < SFields::kMax; ++p)
	{
		if (p != end && *p != '\t') continue;
		f.f[f.n].s = from;
		f.f[f.n++].n = size_t(p - from);
		from = p + 1;
	}
	m_left -= size_t(end + 1 - m_p);
	m_p = end + 1;

	SMountLine v = SMountLine();
	const SField kind = f.Take();
	if (Is(kind, "mount"))
	{
		v.kind = ML_HEAD;
		const SField which = f.Take();
		v.head.kind = Is(which, "start") ? MNT_START : Is(which, "later") ? MNT_LATER : MNT_END;
		if (v.head.kind == MNT_END && !Is(which, "end")) f.ok = false;
		v.head.now = f.Number();
		v.head.process_start = f.Number();
		v.head.config_known = f.Hash(v.head.config);
		v.head.archives = f.Number32();
		v.head.aliases = f.Number32();
		v.head.loose = f.Number32();
		v.head.other = f.Number32();
		v.head.looked_at = f.Number32();
		v.head.looked_from = f.Number32();
		v.head.part = f.Number32();
		v.head.more = f.Number(1) != 0;
		v.head.missing = f.Number32();
		v.head.folder_same = f.Maybe(v.head.folder_known, 1) != 0;
		v.head.usn = f.Maybe(v.head.usn_known);
		v.head.behind = f.Number(1) != 0;
		v.head.mount = f.Number32();
		v.head.rest = f.Number32();
		v.head.rest_known = f.Hash(v.head.rest_hash);
	}
	else if (Is(kind, "archive"))
	{
		v.kind = ML_ARCHIVE;
		v.archive.index = f.Number32();
		f.Name(v.archive.name, v.archive.name_n);
		v.archive.size = f.Number();
		v.archive.table_known = f.Hash(v.archive.table);
		v.archive.writer_at_mount = f.Number(1) != 0;
		v.archive.disk.known = !f.Unknown();
		if (v.archive.disk.known)
		{
			v.archive.disk.written = f.Number();
			v.archive.disk.changed = f.Number();
		}
		else if (!f.Unknown())
			f.ok = false;
		v.archive.same_known = !f.Unknown();
		if (v.archive.same_known) v.archive.same = f.Number(1) != 0;
		v.archive.disk.usn = f.Maybe(v.archive.disk.usn_known);
		v.archive.noticed = f.Number();
	}
	else if (Is(kind, "alias"))
	{
		v.kind = ML_ALIAS;
		f.Name(v.alias.name, v.alias.name_n);
		v.alias.flags = f.Number32();
		f.Name(v.alias.path, v.alias.path_n);
	}
	else if (Is(kind, "loose"))
	{
		v.kind = ML_LOOSE;
		f.Name(v.loose.name, v.loose.name_n);
		v.loose.cls = uint8_t(f.Number(255));
		v.loose.size = f.Number32();
		v.loose.mtime = f.Number32();
		v.loose.disk.known = !f.Unknown();
		if (v.loose.disk.known)
		{
			v.loose.disk.size = f.Number();
			v.loose.disk.written = f.Number();
			v.loose.disk.changed = f.Number();
		}
		else if (!f.Unknown() || !f.Unknown())
			f.ok = false;
		v.loose.disk.usn = f.Maybe(v.loose.disk.usn_known);
		v.loose.disk.folders = f.Maybe(v.loose.disk.folders_known);
		v.loose.disk.elsewhere = f.Maybe(v.loose.disk.elsewhere_known, 1) != 0;
		v.loose.disk.first = f.Maybe(v.loose.disk.first_known, 1) != 0;
		v.loose.disk.writer = f.Maybe(v.loose.disk.writer_known, 1) != 0;
		v.loose.used = f.Number(1) != 0;
	}
	if (!f.ok)
	{
		m_bad = true;
		return false;
	}
	out = v;
	return true;
}

}	// namespace srmd
