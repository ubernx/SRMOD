// Reader core of a .srdm file. See SrmReaderCore.h.
#include "SrmReaderCore.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../format/SrmStructure.h"

namespace srmd {

namespace {

const uint32_t kNone = 0xFFFFFFFFu;
const uint32_t kMaxGroupBlocks = 104857;		// blocks of one group besides its SEAL (E.12)
const uint32_t kMaxDictText = 16u << 20;		// string bytes of the dictionary (E.12)
const uint32_t kEndBlock = kBlockHeaderSize + kEndSize;
const uint32_t kSealBlock = kBlockHeaderSize + kSealSize;

void SetPercent(volatile long* percent, long v)
{
	if (percent)
		*percent = v;
}

bool Cancelled(volatile long* cancel) { return cancel && *cancel != 0; }

uint32_t PauseCue(const SEvtPause& pause, const char* reason)
{
	if (!reason)
		return 0;
	if (pause.on && !strcmp(reason, "CChangeLevelWnd_show"))
		return PC_CHANGE_SHOW;
	if (!pause.on && !strcmp(reason, "CChangeLevelWnd_hide"))
		return PC_CHANGE_HIDE;
	// pause_state=off releases an existing pause at start and restores it at
	// stop. That restoration is not the beginning of another movie.
	if (pause.sound && pause.on && (!strcmp(reason, "videoitem_start") || !strcmp(reason, "simpleitem_start")))
		return PC_MOVIE_PAUSE;
	if (pause.sound && !pause.on && (!strcmp(reason, "videoitem_stop") || !strcmp(reason, "simpleitem_stop")))
		return PC_MOVIE_RESUME;
	return 0;
}

// floor(a * b / c) for b < c, without an overflow of the product: the times of a hostile file may be anything.
uint64_t MulDiv(uint64_t a, uint64_t b, uint64_t c)
{
	if (!c)
		return 0;
	const uint64_t q = a / c, r = a % c;
	uint64_t result = q * b;
	// r * b as 128 bits from 32-bit halves, then a long division by c bit by bit.
	const uint64_t r0 = r & 0xFFFFFFFFu, r1 = r >> 32, b0 = b & 0xFFFFFFFFu, b1 = b >> 32;
	const uint64_t p00 = r0 * b0, p01 = r0 * b1, p10 = r1 * b0, p11 = r1 * b1;
	const uint64_t mid = (p00 >> 32) + (p01 & 0xFFFFFFFFu) + (p10 & 0xFFFFFFFFu);
	uint64_t lo = (p00 & 0xFFFFFFFFu) | (mid << 32);
	uint64_t hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
	uint64_t rem = 0, quo = 0;
	for (int i = 127; i >= 0; --i) {
		const uint64_t bit = i >= 64 ? (hi >> (i - 64)) & 1 : (lo >> i) & 1;
		const bool carry = (rem >> 63) != 0;
		rem = (rem << 1) | bit;
		if (carry || rem >= c) {
			rem -= c;
			if (i < 64)
				quo |= uint64_t(1) << i;
		}
	}
	return result + quo;
}

void CopyText(char* out, size_t cap, const char* s)
{
	if (!cap)
		return;
	size_t n = 0;
	if (s)
		while (s[n] && n + 1 < cap) {
			out[n] = s[n];
			++n;
		}
	out[n] = 0;
}

// Days since 1970-01-01 to a date (the civil calendar algorithm of H. Hinnant).
void CivilFromDays(int64_t z, int64_t& y, unsigned& m, unsigned& d)
{
	z += 719468;
	const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
	const unsigned doe = unsigned(z - era * 146097);
	const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	y = int64_t(yoe) + era * 400;
	const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const unsigned mp = (5 * doy + 2) / 153;
	d = doy - (153 * mp + 2) / 5 + 1;
	m = mp < 10 ? mp + 3 : mp - 9;
	if (m <= 2)
		++y;
}

void Slerp(const float a[4], const float b_in[4], float f, float out[4])
{
	float b[4] = { b_in[0], b_in[1], b_in[2], b_in[3] };
	float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	if (dot < 0) {
		for (int i = 0; i < 4; ++i)
			b[i] = -b[i];
		dot = -dot;
	}
	float wa = 1 - f, wb = f;
	if (dot < 0.9995f) {
		const float theta = acosf(dot), s = sinf(theta);
		wa = sinf((1 - f) * theta) / s;
		wb = sinf(f * theta) / s;
	}
	float len = 0;
	for (int i = 0; i < 4; ++i) {
		out[i] = a[i] * wa + b[i] * wb;
		len += out[i] * out[i];
	}
	len = sqrtf(len);
	if (len > 1e-6f)
		for (int i = 0; i < 4; ++i)
			out[i] /= len;
	else
		for (int i = 0; i < 4; ++i)
			out[i] = a[i];
}

// The camera turned about the world's up axis by a, as Fmatrix::rotateY(a) turns its right, top and direction: these are
// the rows of the matrix of q (Fmatrix::rotation), so the turned matrix is that matrix times the transposed turn, and q
// is multiplied from the right by the conjugate of the turn's quaternion (0, sin(a/2), 0, cos(a/2)).
void TurnQuat(float q[4], float a)
{
	if (a == 0.f)
		return;
	const float s = sinf(a * 0.5f), c = cosf(a * 0.5f);
	const float x = q[0], y = q[1], z = q[2], w = q[3];
	q[0] = x * c + z * s;
	q[1] = y * c - w * s;
	q[2] = z * c - x * s;
	q[3] = w * c + y * s;
}

// What a camera sample is turned by, and the shift of the first person model that goes with it, for the turn shown.
float TurnOf(const SCamTurn& t, uint32_t shown)
{
	return shown == CTS_NONE ? -t.drawn : shown == CTS_VIEW ? t.view - t.drawn : 0.f;
}
float HudOf(const SCamTurn& t, uint32_t shown, int i)
{
	const bool drawn = shown == CTS_VIEW ? t.view != 0.f : shown == CTS_DRAWN && t.drawn != 0.f;
	return drawn ? float(t.hud[i]) * 0.0001f : 0.f;
}

}	// namespace

// Passes the reads on, tells the progress and stops at a cancel.
class CReaderCore::CProgress : public ISrmByteSource
{
public:
	CProgress(ISrmByteSource& in, volatile long* cancel, volatile long* percent)
		: m_in(in), m_cancel(cancel), m_percent(percent), m_size(in.Size()) {}
	bool ReadAt(uint64_t offset, void* p, size_t n) override
	{
		if (Cancelled(m_cancel) || !m_in.ReadAt(offset, p, n))
			return false;
		if (m_percent && m_size) {
			uint64_t end = offset + n;
			if (end > m_size)
				end = m_size;
			const long v = long(m_size > (uint64_t(1) << 50) ? end / (m_size / 100) : end * 100 / m_size);
			if (v < 100 && v > *m_percent)
				*m_percent = v;
		}
		return true;
	}
	uint64_t Size() const override { return m_size; }

private:
	CProgress(const CProgress&);
	CProgress& operator=(const CProgress&);
	ISrmByteSource& m_in;
	volatile long* m_cancel;
	volatile long* m_percent;
	uint64_t m_size;
};

struct CReaderCore::SPending { uint64_t offset; SBlockHeader h; uint8_t mark; };

// ---------------------------------------------------------------------------------------------
// Life
// ---------------------------------------------------------------------------------------------

CReaderCore::CReaderCore()
	: m_in(nullptr), m_index(nullptr), m_index_cap(0), m_blk(nullptr), m_nblk(0), m_blk_cap(0), m_grp(nullptr), m_ngrp(0),
	m_grp_cap(0), m_segs(nullptr), m_seg_count(0), m_seg_cap(0), m_marks(nullptr), m_mark_count(0), m_mark_cap(0),
	m_dict(nullptr), m_dict_n(0), m_dict_cap(0), m_text(nullptr), m_text_n(0), m_text_cap(0), m_fonts(0), m_font_rec(nullptr),
	m_font_rec_n(0), m_font_rec_cap(0), m_iv(nullptr), m_iv_cap(0), m_raw(nullptr), m_raw_cap(0), m_2d_buf(nullptr), m_2d_cap(0),
	m_videos(0)
{
	memset(m_cache, 0, sizeof(m_cache));
	m_memory = 0;
	Reset();
}

CReaderCore::~CReaderCore()
{
	Close();
}

void CReaderCore::Reset()
{
	m_in = nullptr;
	m_size = 0;
	m_prologue = SPrologue();
	m_frequency = 0;
	m_overlay_head = SOverlayHead();
	m_info = SReaderInfo();
	m_info.state = ST_NOT_CLOSED;
	m_info.playable = 1;
	m_index_at_end = false;
	m_index_offset = 0;
	m_cut_from = 0;
	m_cut = kTailUs;
	m_have_view = false;
	m_view = CIndexView();
	m_cache_next = 0;
	m_2d_valid = m_2d_have = false;
	m_2d_key = m_2d_group = m_2d_block = m_2d_rec = 0;
	m_2d_t = m_2d_list_t = 0;
	m_2d_n = 0;
	m_2d_buf_block = kNone;
}

void CReaderCore::Close()
{
	DropTimeLine();
	Free((void*&)m_index, m_index_cap, 1);
	Free((void*&)m_raw, m_raw_cap, 1);
	Free((void*&)m_iv, m_iv_cap, 1);
	Reset();
}

// Everything Index builds; the INDEX of the file stays.
void CReaderCore::DropTimeLine()
{
	Free((void*&)m_blk, m_blk_cap, sizeof(SBlk));
	Free((void*&)m_grp, m_grp_cap, sizeof(SGrp));
	Free((void*&)m_segs, m_seg_cap, sizeof(uint32_t));
	Free((void*&)m_marks, m_mark_cap, sizeof(uint32_t));
	Free((void*&)m_dict, m_dict_cap, sizeof(SDictSlot));
	Free((void*&)m_text, m_text_cap, 1);
	Free((void*&)m_font_rec, m_font_rec_cap, 1);
	Free((void*&)m_2d_buf, m_2d_cap, 1);
	for (int i = 0; i < kCacheGroups; ++i) {
		Free((void*&)m_cache[i].f, m_cache[i].f_cap, sizeof(SPt));
		Free((void*&)m_cache[i].c, m_cache[i].c_cap, sizeof(SCamPt));
		m_cache[i].group = kNone;
		m_cache[i].nf = m_cache[i].nc = 0;
	}
	m_nblk = m_ngrp = m_seg_count = m_mark_count = m_dict_n = m_text_n = m_fonts = m_font_rec_n = m_videos = 0;
	m_2d.Reset();
	m_2d_valid = m_2d_have = false;
	m_2d_buf_block = kNone;
	m_2d_n = 0;
	m_memory -= m_pace.Memory();
	m_pace.Identity();
	m_info.source = RS_NONE;
	m_info.first_level[0] = 0;
	m_info.tail_dropped = m_info.skipped = m_info.pace_dropped = 0;
}

bool CReaderCore::Grow(void*& p, uint32_t& cap, uint64_t need, size_t item)
{
	if (need <= cap)
		return true;
	if (need > 0x7FFFFFFFu)
		return false;
	uint64_t n = cap ? cap : 16;
	while (n < need)
		n *= 2;
	const uint64_t old_bytes = uint64_t(cap) * item, bytes = n * item;
	if (bytes > kReaderMemory || m_memory - old_bytes + bytes > kReaderMemory) {
		// The doubling may be what passes the limit; the exact need may still fit.
		n = need;
		const uint64_t exact = n * item;
		if (exact > kReaderMemory || m_memory - old_bytes + exact > kReaderMemory)
			return false;
	}
	void* q = realloc(p, size_t(n * item));
	if (!q)
		return false;
	p = q;
	m_memory = m_memory - old_bytes + n * item;
	cap = uint32_t(n);
	return true;
}

void CReaderCore::Free(void*& p, uint32_t& cap, size_t item)
{
	free(p);
	p = nullptr;
	m_memory -= uint64_t(cap) * item;
	cap = 0;
}

bool CReaderCore::Raw(uint32_t n)
{
	return Grow((void*&)m_raw, m_raw_cap, n ? n : 1, 1);
}

// ---------------------------------------------------------------------------------------------
// Open
// ---------------------------------------------------------------------------------------------

uint32_t CReaderCore::Open(ISrmByteSource& in)
{
	Close();
	m_size = in.Size();
	m_info.file_bytes = m_size;
	if (m_size < kPrologueSize)
		return RO_NOT_SRDM;
	uint8_t pro[kPrologueSize];
	if (!in.ReadAt(0, pro, sizeof(pro)))
		return RO_IO;
	static const uint8_t magic[8] = { 0x53, 0x52, 0x44, 0x4D, 0x0D, 0x0A, 0x1A, 0x0A };
	if (memcmp(pro, magic, 8) != 0)
		return RO_NOT_SRDM;
	if (!DecodePrologue(pro, m_prologue))
		return (pro[8] | pro[9] << 8) != 1 ? RO_VERSION : RO_NOT_SRDM;
	memcpy(m_info.take_id, m_prologue.take_id, 16);
	m_info.ordinal = m_prologue.ordinal;

	SPrologue again;
	if (!m_scan.Open(in, again))
		return RO_IO;
	m_in = &in;

	bool newer = false;
	SBlockRef ref;
	const EScan e = m_scan.Next(ref);
	if (e == SCAN_IO_ERROR) {
		m_in = nullptr;
		return RO_IO;
	}
	if (e == SCAN_BLOCK && ref.offset == kPrologueSize && ref.h.type == BT_HEAD && ref.h.seq == 0) {
		if (Raw(ref.h.stored) && m_scan.Stored(ref, m_raw, m_raw_cap))
			ReadHead(m_raw, ref.h.stored);
		if (ref.h.version > 1) {
			newer = true;
			m_info.playable = 0;
		}
	}
	if (!TryIndexAtEnd()) {
		m_in = nullptr;
		return RO_IO;
	}
	return newer ? RO_VERSION : RO_OK;
}

// Eight hex digits, as the recorder writes a flag word or the bits of a float.
static bool HexWord(const CHeadReader& h, uint16_t tag, const char* key, uint32_t& out)
{
	char text[256];
	out = 0;
	if (!h.Value(tag, key, text, sizeof(text)) || strlen(text) != 8)
		return false;
	uint32_t v = 0;
	for (int i = 0; i < 8; ++i) {
		const char c = text[i];
		const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
			c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
		if (d < 0)
			return false;
		v = v << 4 | uint32_t(d);
	}
	out = v;
	return true;
}

void CReaderCore::ReadHead(const uint8_t* p, size_t n)
{
	CHeadReader h;
	if (!h.Open(p, n))
		return;
	char branch[256], commit[256], config[256];
	h.Value(HT_BUILD, "branch", branch, sizeof(branch));
	h.Value(HT_BUILD, "commit", commit, sizeof(commit));
	h.Value(HT_BUILD, "config", config, sizeof(config));
	commit[12] = 0;		// the first 12 digits name a commit well enough
	char build[64];
	snprintf(build, sizeof(build), "%s%s%s%s%s", branch, branch[0] && commit[0] ? " " : "", commit,
		(branch[0] || commit[0]) && config[0] ? " " : "", config);
	CopyText(m_info.build, sizeof(m_info.build), build);

	uint32_t bits;
	if (HexWord(h, HT_BUILD, "flavour", bits))
		m_info.flavour = bits;

	char full[256];
	m_info.fullscreen = h.Value(HT_VIDEO, "fullscreen", full, sizeof(full)) && full[0] == '1';
	const struct { const char* key; float& to; } picture[] = {
		{ "gamma", m_info.gamma }, { "brightness", m_info.brightness }, { "contrast", m_info.contrast } };
	for (int i = 0; i < 3; ++i) {
		float v = 1.f;
		if (HexWord(h, HT_VIDEO, picture[i].key, bits))
			memcpy(&v, &bits, sizeof(v));
		// By the bits: not a NaN, not infinite, not negative, and no number that the engine's commands would refuse by far.
		picture[i].to = bits < 0x41200000 && v >= 0.1f ? v : 1.f;
	}

	const uint8_t* c;
	size_t cn;
	SHeadTimer timer;
	if (h.Find(HT_TIMER, c, cn) && Decode(c, cn, timer)) {
		m_overlay_head.timer = timer.tf;
		m_overlay_head.has_timer = true;
	}
	const struct { const char* key; uint16_t& to; } size[] = {
		{ "width", m_overlay_head.width }, { "height", m_overlay_head.height } };
	for (int i = 0; i < 2; ++i) {
		const unsigned long v = h.Value(HT_VIDEO, size[i].key, full, sizeof(full)) ? strtoul(full, NULL, 10) : 0;
		size[i].to = v <= 0xFFFF ? uint16_t(v) : 0;
	}
	SHeadClock clock;
	if (h.Find(HT_CLOCK, c, cn) && Decode(c, cn, clock)) {
		m_frequency = clock.qpc_frequency;
		m_overlay_head.qpc0 = clock.qpc;
		m_overlay_head.frequency = clock.qpc_frequency;
		const uint64_t seconds = clock.utc_filetime / 10000000;
		const int64_t days = int64_t(seconds / 86400) - 134774;		// 1601-01-01 to 1970-01-01
		const unsigned rest = unsigned(seconds % 86400);
		int64_t y;
		unsigned mo, d;
		CivilFromDays(days, y, mo, d);
		if (clock.utc_filetime && y >= 1601 && y <= 9999)
			snprintf(m_info.recorded_utc, sizeof(m_info.recorded_utc), "%04d-%02u-%02u %02u:%02u:%02u UTC", int(y), mo, d,
				rest / 3600, rest / 60 % 60, rest % 60);
	}
}

// INDEX, END and the trailer stand at the end: the time line can come from the INDEX. Nothing here is proven (Check
// does that); a file whose end does not fit is scanned. False only for a read error.
bool CReaderCore::TryIndexAtEnd()
{
	if (m_size < kPrologueSize + 2 * kBlockHeaderSize + kEndBlock + kTrailerSize)
		return true;
	uint8_t tr[kTrailerSize];
	if (!m_in->ReadAt(m_size - kTrailerSize, tr, sizeof(tr)))
		return false;
	uint64_t at = 0;
	if (!DecodeTrailer(tr, at))
		return true;
	if (at < kPrologueSize + kBlockHeaderSize || at > m_size - kTrailerSize - kEndBlock - kBlockHeaderSize)
		return true;
	uint8_t hb[kBlockHeaderSize];
	SBlockHeader hi, he;
	if (!m_in->ReadAt(at, hb, sizeof(hb)))
		return false;
	if (!DecodeBlockHeader(hb, hi) || hi.type != BT_INDEX || hi.version != 1)
		return true;
	const uint64_t end_at = at + kBlockHeaderSize + hi.stored;
	if (end_at + kEndBlock + kTrailerSize != m_size)
		return true;
	if (!m_in->ReadAt(end_at, hb, sizeof(hb)))
		return false;
	if (!DecodeBlockHeader(hb, he) || he.type != BT_END || he.version != 1 || he.codec != 0 || he.stored != kEndSize)
		return true;

	SBlockRef ref = SBlockRef();
	ref.h = he;
	ref.offset = end_at;
	uint8_t end[kEndSize];
	SEndPayload ep;
	if (!m_scan.Stored(ref, end, sizeof(end)) || !Decode(end, sizeof(end), ep))
		return true;

	ref.h = hi;
	ref.offset = at;
	if (!Grow((void*&)m_index, m_index_cap, hi.raw ? hi.raw : 1, 1) || !m_scan.Payload(ref, m_z, m_index, m_index_cap) ||
		!m_view.Open(m_index, hi.raw))
		return true;

	// Offsets of the INDEX are its own claims: they must point in front of it.
	for (uint32_t i = 0; i < m_view.Groups(); ++i) {
		SIndexGroup g;
		if (!m_view.Group(i, g) || g.offset < kPrologueSize + kBlockHeaderSize || g.offset + kBlockHeaderSize > at ||
			g.blocks == 0) {
			m_view = CIndexView();
			return true;
		}
	}
	for (uint32_t i = 0; i < m_view.Dicts(); ++i) {
		uint64_t o;
		if (!m_view.Dict(i, o) || o < kPrologueSize + kBlockHeaderSize || o + kBlockHeaderSize > at) {
			m_view = CIndexView();
			return true;
		}
	}

	// The last group is closed by a SEAL in front of INDEX (E.8).
	if (at >= kPrologueSize + kSealBlock + kBlockHeaderSize) {
		SBlockHeader hs;
		if (!m_in->ReadAt(at - kSealBlock, hb, sizeof(hb)))
			return false;
		if (DecodeBlockHeader(hb, hs) && hs.type == BT_SEAL && hs.stored == kSealSize)
			m_info.last_seal_us = hs.t_us;
	}

	m_have_view = true;
	m_index_at_end = true;
	m_index_offset = at;
	m_info.state = ST_CLOSED;
	m_info.end_reason = ep.reason;
	Summarise();
	return true;
}

void CReaderCore::Summarise()
{
	SIndexSummary s;
	if (!m_view.Summary(s))
		return;
	m_info.length_us = s.length_us;
	m_info.run_rta_us = s.run_rta_us;
	m_info.features = s.features;
	m_info.run_state = s.run_state;
}

// ---------------------------------------------------------------------------------------------
// Index
// ---------------------------------------------------------------------------------------------

uint32_t CReaderCore::Index(volatile long* cancel, volatile long* percent)
{
	if (!m_in)
		return RO_IO;
	DropTimeLine();
	SetPercent(percent, 0);
	uint32_t r = m_index_at_end ? FromIndex(cancel, percent) : Scan(cancel, percent);
	if (r == RO_OK)
		r = BuildPace(cancel);
	if (r != RO_OK) {
		DropTimeLine();
		return r;
	}
	SetPercent(percent, 100);
	return RO_OK;
}

bool CReaderCore::AddBlock(uint64_t offset, const SBlockHeader& h, uint8_t mark)
{
	if (!Grow((void*&)m_blk, m_blk_cap, uint64_t(m_nblk) + 1, sizeof(SBlk)))
		return false;
	SBlk& b = m_blk[m_nblk++];
	b.offset = offset;
	b.t_us = h.t_us;
	b.type = h.type;
	b.version = h.version;
	b.mark = mark;
	b.flags = h.flags;
	if (h.type == BT_FRAME && h.version > 1)
		m_info.playable = 0;
	return true;
}

// The groups of the file's INDEX, their blocks found by walking the block headers.
uint32_t CReaderCore::FromIndex(volatile long* cancel, volatile long* percent)
{
	m_cut_from = m_info.last_seal_us;
	m_cut = m_info.last_seal_us + kTailUs;
	const uint32_t n = m_view.Groups();
	uint64_t walked = 0;		// end of the blocks so far: groups do not overlap
	uint8_t damage = 0;
	for (uint32_t i = 0; i < n; ++i) {
		if (Cancelled(cancel))
			return RO_IO;
		SIndexGroup g;
		if (!m_view.Group(i, g))
			continue;
		if (!Grow((void*&)m_grp, m_grp_cap, uint64_t(m_ngrp) + 1, sizeof(SGrp)))
			return RO_LIMIT;
		SGrp& e = m_grp[m_ngrp++];
		e.t_us = g.t_us;
		e.first = m_nblk;
		e.count = 0;
		e.epoch = g.epoch;
		e.flags = g.flags;
		e.streams = g.streams;
		if (g.offset < walked) {
			++m_info.skipped;
			continue;
		}
		const uint8_t tail = (g.flags & IGF_UNSEALED) ? MK_TAIL : 0;
		uint64_t at = g.offset;
		for (uint32_t j = 0; j < g.blocks; ++j) {
			uint8_t hb[kBlockHeaderSize];
			SBlockHeader h;
			if (at + kBlockHeaderSize > m_index_offset) {
				damage = MK_DAMAGE_BEFORE;
				break;
			}
			if (!m_in->ReadAt(at, hb, sizeof(hb)))
				return RO_IO;
			if (!DecodeBlockHeader(hb, h) || h.type == BT_HEAD || h.type == BT_INDEX || h.type == BT_END ||
				at + kBlockHeaderSize + h.stored > m_index_offset) {
				damage = MK_DAMAGE_BEFORE;
				++m_info.skipped;
				break;
			}
			if (!AddBlock(at, h, uint8_t(damage | tail)))
				return RO_LIMIT;
			damage = 0;
			++e.count;
			at += kBlockHeaderSize + h.stored;
		}
		walked = at;
		SetPercent(percent, long(uint64_t(i) * 90 / n));
	}
	m_info.source = RS_INDEX;
	return TimeLine();
}

// A file without INDEX: every good block in file order, fed to the same index builder the writer uses (E.8). The
// blocks of a group are held until its SEAL, so that marks of the unsealed tail get their flag.
uint32_t CReaderCore::Scan(volatile long* cancel, volatile long* percent)
{
	CProgress src(*m_in, cancel, percent);
	CBlockScanner sc;
	SPrologue p;
	if (!sc.Open(src, p))
		return RO_IO;
	CIndexBuilder ix;
	ix.Reset();
	ix.Frequency(m_frequency);

	SPending* pend = nullptr;
	uint32_t npend = 0, pend_cap = 0;
	uint8_t damage = 0;
	uint64_t last_seal = 0;
	uint32_t result = RO_OK;

	// Feeds the held blocks; for the tail without the blocks and records later than the cut.
	struct SFlush
	{
		static bool Run(CReaderCore& r, CBlockScanner& sc, CIndexBuilder& ix, SPending* pend, uint32_t n, bool sealed,
			uint64_t from, uint64_t cut)
		{
			for (uint32_t i = 0; i < n; ++i) {
				const SBlockHeader& h = pend[i].h;
				// No honest tail block starts before the last seal (E.11): its records would stand for the sealed part.
				if (!sealed && (h.t_us > cut || h.t_us < from)) {
					r.m_info.tail_dropped += 1 + (h.records > 0xFFFFu ? 0xFFFFu : h.records);
					continue;
				}
				ix.Block(h.type, h.flags, h.seq, h.epoch, h.t_us, pend[i].offset);
				if (!r.AddBlock(pend[i].offset, h, uint8_t(pend[i].mark | (sealed ? 0 : MK_TAIL))))
					return false;
				if ((h.type != BT_FRAME && h.type != BT_EVT) || h.version != 1)
					continue;
				SBlockRef ref = SBlockRef();
				ref.h = h;
				ref.offset = pend[i].offset;
				if (h.raw > MaxRawOf(h.type)) {
					++r.m_info.skipped;
					continue;
				}
				if (!r.Raw(h.raw))
					return false;
				if (!sc.Payload(ref, r.m_z, r.m_raw, r.m_raw_cap)) {
					++r.m_info.skipped;
					continue;
				}
				CRecordReader rr;
				rr.Begin(r.m_raw, h.raw, h.t_us);
				uint64_t t;
				uint8_t type;
				const uint8_t* body;
				size_t bn;
				while (rr.Next(t, type, body, bn)) {
					if (!sealed && t > cut) {
						++r.m_info.tail_dropped;
						continue;
					}
					ix.Record(h.type, t, type, body, bn, sealed);
				}
				if (rr.Bad())
					++r.m_info.skipped;
			}
			return true;
		}
	};

	for (;;) {
		if (Cancelled(cancel)) {
			result = RO_IO;
			break;
		}
		SBlockRef ref;
		const EScan e = sc.Next(ref);
		if (e == SCAN_IO_ERROR) {
			result = RO_IO;
			break;
		}
		if (e == SCAN_END_OF_FILE)
			break;
		if (e == SCAN_DAMAGED_SKIPPED) {
			damage = MK_DAMAGE_BEFORE;
			++m_info.skipped;
			continue;
		}
		if (ref.h.type == BT_HEAD || ref.h.type == BT_INDEX || ref.h.type == BT_END)
			continue;
		if (!Grow((void*&)pend, pend_cap, uint64_t(npend) + 1, sizeof(SPending))) {
			result = RO_LIMIT;
			break;
		}
		pend[npend].offset = ref.offset;
		pend[npend].h = ref.h;
		pend[npend].mark = damage;
		++npend;
		damage = 0;
		if (ref.h.type == BT_SEAL) {
			if (!SFlush::Run(*this, sc, ix, pend, npend, true, 0, 0)) {
				result = RO_LIMIT;
				break;
			}
			npend = 0;
			last_seal = ref.h.t_us;
		}
		else if (npend > kMaxGroupBlocks) {
			// No recorder writes such a group (E.12): what follows can only be tail.
			if (!SFlush::Run(*this, sc, ix, pend, npend, false, last_seal, last_seal + kTailUs)) {
				result = RO_LIMIT;
				break;
			}
			npend = 0;
		}
	}
	if (result == RO_OK) {
		// After Check the proven values stay in the info; the cut is the scan's own.
		if (!m_info.checked) {
			m_info.last_seal_us = last_seal;
			m_info.tail_blocks = npend;
		}
		m_cut_from = last_seal;
		m_cut = last_seal + kTailUs;
		if (!SFlush::Run(*this, sc, ix, pend, npend, false, m_cut_from, m_cut))
			result = RO_LIMIT;
	}
	Free((void*&)pend, pend_cap, sizeof(SPending));
	if (result != RO_OK)
		return result;

	const size_t bound = ix.Bound();
	if (bound > kMaxRaw + (kMaxRaw >> 1) || !Grow((void*&)m_index, m_index_cap, bound ? bound : 1, 1))
		return RO_LIMIT;
	const size_t n = ix.Finish(m_index, m_index_cap);
	if (!n || !m_view.Open(m_index, n))
		return RO_LIMIT;
	m_have_view = true;
	Summarise();		// the builder saw nothing behind the cut: the length ends there too

	for (uint32_t i = 0; i < m_view.Groups(); ++i) {
		SIndexGroup g;
		if (!m_view.Group(i, g))
			continue;
		if (!Grow((void*&)m_grp, m_grp_cap, uint64_t(m_ngrp) + 1, sizeof(SGrp)))
			return RO_LIMIT;
		SGrp& e = m_grp[m_ngrp++];
		e.t_us = g.t_us;
		e.epoch = g.epoch;
		e.flags = g.flags;
		e.streams = g.streams;
		e.first = BlockAt(g.offset);
		e.count = 0;
		if (e.first == kNone)
			e.first = 0;
		else
			e.count = g.blocks < m_nblk - e.first ? g.blocks : m_nblk - e.first;
	}
	m_info.source = RS_SCAN;
	return TimeLine();
}

// Segments, marks and the dictionary from m_view.
uint32_t CReaderCore::TimeLine()
{
	uint64_t before = 0;			// the starts rise, whatever a file says
	for (uint32_t i = 0; i < m_ngrp; ++i) {
		SGrp& e = m_grp[i];
		e.start_us = e.t_us;
		for (uint32_t k = 0; k < e.count; ++k)
			if (m_blk[e.first + k].type != BT_SEAL && m_blk[e.first + k].t_us < e.start_us)
				e.start_us = m_blk[e.first + k].t_us;
		if (e.start_us < before)
			e.start_us = before;
		before = e.start_us;
	}
	for (uint32_t i = 0; i < m_view.Segments(); ++i) {
		SIndexSegment s;
		if (!m_view.Segment(i, s))
			continue;
		if (!Grow((void*&)m_segs, m_seg_cap, uint64_t(m_seg_count) + 1, sizeof(uint32_t)))
			return RO_LIMIT;
		m_segs[m_seg_count++] = i;
	}
	for (uint32_t i = 0; i < m_view.Marks(); ++i) {
		SIndexMark m;
		if (!m_view.Mark(i, m) || m.kind < MARK_RUN_START || m.kind > MARK_SAVE_LOADED)
			continue;
		if ((m.flags & MKF_UNSEALED) && (m.t_us > m_cut || m.t_us < m_cut_from)) {
			++m_info.tail_dropped;
			continue;
		}
		if (!Grow((void*&)m_marks, m_mark_cap, uint64_t(m_mark_count) + 1, sizeof(uint32_t)))
			return RO_LIMIT;
		m_marks[m_mark_count++] = i;
	}
	if (!LoadDict())
		return RO_LIMIT;
	SIndexSummary s;
	if (m_view.Summary(s))
		Name(s.first_level, m_info.first_level, sizeof(m_info.first_level));
	return RO_OK;
}

// The DICT blocks that the index names. Ids rise; an entry that does not rise, or passes the text limit, is ignored.
bool CReaderCore::LoadDict()
{
	for (uint32_t i = 0; i < m_view.Dicts(); ++i) {
		uint64_t at;
		if (!m_view.Dict(i, at))
			continue;
		const uint32_t bi = BlockAt(at);
		if (bi == kNone || m_blk[bi].type != BT_DICT || m_blk[bi].version != 1)
			continue;
		uint8_t* p;
		uint32_t n;
		if (!ReadBlock(bi, p, n)) {
			++m_info.skipped;
			continue;
		}
		CRecordReader rr;
		rr.Begin(p, n, m_blk[bi].t_us);
		uint64_t t;
		uint8_t type;
		const uint8_t* body;
		size_t bn;
		while (rr.Next(t, type, body, bn)) {
			if (!InCut(bi, t))
				continue;
			if (type == DICT_FONT) {
				// Its name and its texture stand in the dictionary before it. One record per font: the first one counts.
				SDictFontView f;
				SDictFontView known;
				if (m_fonts >= kReaderFonts || !Decode(body, bn, f) || DictKind(f.font) != DK_FONT ||
					DictKind(f.texture) != DK_TEXTURE || Font(f.font, known)) {
					++m_info.skipped;
					continue;
				}
				if (!Grow((void*&)m_font_rec, m_font_rec_cap, uint64_t(m_font_rec_n) + bn, 1))
					return false;
				memcpy(m_font_rec + m_font_rec_n, body, bn);
				const SFont font = { f.font, m_font_rec_n, uint32_t(bn) };
				m_font[m_fonts++] = font;
				m_font_rec_n += uint32_t(bn);
				continue;
			}
			if (type != DICT_ENTRY)
				continue;
			SDictEntry e;
			if (!Decode(body, bn, e) || e.id <= m_dict_n || m_text_n + uint64_t(e.n) + 1 > kMaxDictText) {
				++m_info.skipped;
				continue;
			}
			if (!Grow((void*&)m_dict, m_dict_cap, uint64_t(e.id) + 1, sizeof(SDictSlot)) ||
				!Grow((void*&)m_text, m_text_cap, uint64_t(m_text_n) + e.n + 1, 1))
				return false;
			for (uint32_t k = m_dict_n + 1; k < e.id; ++k)
				m_dict[k] = SDictSlot();
			if (m_dict_n == 0)
				m_dict[0] = SDictSlot();
			SDictSlot& s = m_dict[e.id];
			s.at = m_text_n;
			s.n = e.n;
			s.kind = e.kind;
			s.ok = DictNameOk(e.kind, e.s, e.n) ? 1 : 0;
			memcpy(m_text + m_text_n, e.s, e.n);
			m_text[m_text_n + e.n] = 0;
			m_text_n += e.n + 1;
			m_dict_n = e.id;
		}
		if (rr.Bad())
			++m_info.skipped;
	}
	return true;
}

// W (SrmPaceMap.h) from one pass over the FRAME blocks, decoded as Decoded does, with the LOADSTEP records; the knot of a
// frame is its first camera sample (not a carried one) before the next F record, from the CAM blocks read alongside.
// Only a lockstep take pays for it; any other keeps the identity. A place where F records may be lost, and a sleep gap,
// make the frame behind them real. W never fails Index: when it does not fit its budget (PaceBudget: the reads after it
// keep at least half of what is left) or the take is hostile, it is the identity (pace_dropped).
uint32_t CReaderCore::BuildPace(volatile long* cancel)
{
	if (!m_info.playable || !(m_info.features & (uint64_t(1) << kPacedTimeFeatureBit)))
		return RO_OK;

	struct SBuild
	{
		CReaderCore& r;
		uint8_t* frame; uint32_t frame_cap;		// the FRAME payload: reading a CAM block reuses m_raw
		uint64_t* pic; uint32_t pic_cap, pic_n, pic_at, pic_group;
		uint32_t gap;							// the first segment that may be a gap at or after the held frame
		SPaceFrame held;
		bool have_held, held_loadstep, held_break, ok;

		explicit SBuild(CReaderCore& core) : r(core), frame(nullptr), frame_cap(0), pic(nullptr), pic_cap(0), pic_n(0), pic_at(0),
			pic_group(0), gap(0), held(), have_held(false), held_loadstep(false), held_break(false), ok(true) {}
		~SBuild()
		{
			r.Free((void*&)frame, frame_cap, 1);
			r.Free((void*&)pic, pic_cap, sizeof(uint64_t));
		}
		SBuild& operator=(const SBuild&) = delete;

		// The camera samples of one group, in file order.
		void ReadCam(uint32_t g)
		{
			pic_n = pic_at = 0;
			const SGrp& grp = r.m_grp[g];
			for (uint32_t j = grp.first; j < grp.first + grp.count && ok; ++j) {
				const SBlk& b = r.m_blk[j];
				if (b.type != BT_CAM || b.version != 1)
					continue;
				uint8_t* p;
				uint32_t n;
				if (!r.ReadBlock(j, p, n))
					continue;
				CRecordReader rr;
				rr.Begin(p, n, b.t_us);
				uint64_t t;
				uint8_t type;
				const uint8_t* body;
				size_t bn;
				SCamRec base = SCamRec();
				while (rr.Next(t, type, body, bn) && r.InCut(j, t)) {
					if (type != CAM_C)
						continue;
					SCamRec v;
					if (!Decode(body, bn, base, v))
						break;
					base = v;
					if (v.flags & CAF_CARRIED)
						continue;
					if (!r.Grow((void*&)pic, pic_cap, uint64_t(pic_n) + 1, sizeof(uint64_t))) {
						ok = false;
						break;
					}
					pic[pic_n++] = t;
				}
			}
		}
		// The first camera sample in (t, next); kPaceNoPicture for none. Groups that start at or after next hold none.
		uint64_t Picture(uint64_t t, uint64_t next)
		{
			for (;;) {
				while (pic_at < pic_n && pic[pic_at] <= t)
					++pic_at;
				if (pic_at < pic_n)
					return pic[pic_at] < next ? pic[pic_at] : kPaceNoPicture;
				if (!ok || pic_group >= r.m_ngrp || r.m_grp[pic_group].start_us >= next)
					return kPaceNoPicture;
				ReadCam(pic_group++);
			}
		}
		// A gap segment (the PC slept) between two F records.
		bool Gap(uint64_t a, uint64_t b)
		{
			SIndexSegment s;
			for (; gap < r.m_seg_count; ++gap) {
				if (!r.m_view.Segment(r.m_segs[gap], s))
					continue;
				if (s.t0_us >= b)
					return false;
				if (s.kind == SEG_GAP && s.t1_us > a)
					return true;
				if (s.t1_us > b)
					return false;
			}
			return false;
		}
		// The frame held so far is given when the next F record is known: its picture lies before that one, and only when
		// that one is the next engine frame and says that the frame before was rendered (a frame that ended in a level
		// change has none; the next camera sample is one of the loading screen).
		void Next(const SPaceFrame* f)
		{
			if (have_held && ok) {
				const bool drawn = f && f->frame - held.frame == 1 && (f->flags & FRF_RENDERED);
				held.picture_us = drawn ? Picture(held.t_us, f->t_us) : kPaceNoPicture;
				ok = r.m_pace.Frame(held);
				if (held_loadstep)
					r.m_pace.LoadStep();
				if (held_break || (f && Gap(held.t_us, f->t_us)))
					r.m_pace.Break();
			}
			held_loadstep = held_break = false;
			have_held = f != nullptr;
			if (f)
				held = *f;
		}
	} b(*this);

	m_pace.Begin(PaceBudget(m_memory < kReaderMemory ? kReaderMemory - m_memory : 0));
	for (uint32_t g = 0; g < m_ngrp && b.ok; ++g) {
		if (Cancelled(cancel)) {
			m_pace.Identity();
			return RO_IO;
		}
		const SGrp& grp = m_grp[g];
		for (uint32_t j = grp.first; j < grp.first + grp.count && b.ok; ++j) {
			const SBlk& blk = m_blk[j];
			if (blk.mark & MK_DAMAGE_BEFORE)
				b.held_break = true;
			if (blk.type != BT_FRAME || blk.version != 1)
				continue;
			uint8_t* p;
			uint32_t n;
			if (!ReadBlock(j, p, n)) {
				b.held_break = true;
				continue;
			}
			if (!Grow((void*&)b.frame, b.frame_cap, n ? n : 1, 1)) {
				b.ok = false;
				break;
			}
			memcpy(b.frame, p, n);
			CRecordReader rr;
			rr.Begin(b.frame, n, blk.t_us);
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t bn;
			SFrameAnchor anchor = SFrameAnchor();
			bool have_anchor = false, lost = false;
			while (rr.Next(t, type, body, bn) && InCut(j, t) && b.ok) {
				if (type == FRAME_ANCHOR) {
					if (!Decode(body, bn, anchor)) {
						lost = true;
						break;
					}
					have_anchor = true;
				}
				else if (type == FRAME_F) {
					SFrameRec f;
					if (!have_anchor || !Decode(body, bn, anchor, f)) {
						lost = true;
						break;
					}
					Advance(anchor, f);
					SPaceFrame pf;
					pf.t_us = t;
					pf.picture_us = kPaceNoPicture;
					pf.flags = f.flags;
					pf.time_global = f.time_global;
					pf.time_delta = f.time_delta;
					pf.frame = f.frame;
					pf.epoch = grp.epoch;
					b.Next(&pf);
				}
				else if (type == FRAME_LOADSTEP)
					b.held_loadstep = true;
			}
			if (lost || rr.Bad())
				b.held_break = true;
		}
	}
	b.Next(nullptr);
	if (!b.ok) {
		m_pace.Identity();
		m_info.pace_dropped = 1;
		return RO_OK;
	}
	if (!m_pace.End())
		m_info.pace_dropped = 1;
	m_memory += m_pace.Memory();
	return RO_OK;
}

// ---------------------------------------------------------------------------------------------
// Check
// ---------------------------------------------------------------------------------------------

uint32_t CReaderCore::Check(volatile long* cancel, volatile long* percent)
{
	if (!m_in)
		return ST_IO;
	SetPercent(percent, 0);
	CProgress src(*m_in, nullptr, percent);
	SStructure s;
	const uint32_t st = CheckStructure(src, s, nullptr, cancel);
	if (st == ST_IO || st == ST_CANCELLED)
		return st;
	if (st != ST_CLOSED && m_index_at_end) {
		// The INDEX is not proven: a time line built from it is built again by a scan.
		m_index_at_end = false;
		m_have_view = false;
		m_view = CIndexView();
		m_info.length_us = m_info.run_rta_us = m_info.features = 0;
		m_info.run_state = 0;
		if (m_info.source != RS_NONE)
			Index(cancel, nullptr);
	}
	m_info.checked = 1;
	m_info.state = st;
	m_info.end_reason = s.end_reason;
	m_info.last_seal_us = s.last_seal_us;
	m_info.tail_blocks = s.tail_blocks;
	m_info.head_signature = s.head_signature;
	SetPercent(percent, 100);
	return st;
}

// ---------------------------------------------------------------------------------------------
// Lists
// ---------------------------------------------------------------------------------------------

void CReaderCore::Name(uint32_t id, char* out, size_t cap) const
{
	CopyText(out, cap, DictString(id, nullptr));
}

bool CReaderCore::Segment(uint32_t i, SReaderSegment& out) const
{
	out = SReaderSegment();
	SIndexSegment s;
	if (i >= m_seg_count || !m_view.Segment(m_segs[i], s))
		return false;
	out.kind = s.kind;
	out.epoch = s.epoch;
	out.t0_us = s.t0_us;
	out.t1_us = s.t1_us;
	Name(s.level, out.level, sizeof(out.level));
	Name(s.save, out.save, sizeof(out.save));
	return true;
}

bool CReaderCore::Mark(uint32_t i, SReaderMark& out) const
{
	out = SReaderMark();
	SIndexMark m;
	if (i >= m_mark_count || !m_view.Mark(m_marks[i], m))
		return false;
	out.t_us = m.t_us;
	out.kind = m.kind;
	out.arg = m.arg;
	out.unsealed = (m.flags & MKF_UNSEALED) ? 1 : 0;
	Name(m.text, out.text, sizeof(out.text));
	return true;
}

const char* CReaderCore::DictString(uint32_t id, uint32_t* kind) const
{
	if (kind)
		*kind = 0;
	if (!id || id > m_dict_n || !m_dict[id].kind)
		return nullptr;
	if (kind)
		*kind = m_dict[id].kind;
	return m_dict[id].ok ? m_text + m_dict[id].at : nullptr;
}

// ---------------------------------------------------------------------------------------------
// Blocks and groups
// ---------------------------------------------------------------------------------------------

bool CReaderCore::ReadBlock(uint32_t index, uint8_t*& payload, uint32_t& n)
{
	const SBlk& b = m_blk[index];
	uint8_t hb[kBlockHeaderSize];
	SBlockHeader h;
	if (!m_in->ReadAt(b.offset, hb, sizeof(hb)) || !DecodeBlockHeader(hb, h) || h.type != b.type || h.raw > MaxRawOf(h.type) ||
		!Raw(h.raw))
		return false;
	SBlockRef ref = SBlockRef();
	ref.h = h;
	ref.offset = b.offset;
	if (!m_scan.Payload(ref, m_z, m_raw, m_raw_cap))
		return false;
	payload = m_raw;
	n = h.raw;
	return true;
}

bool CReaderCore::InCut(uint32_t block, uint64_t t_us) const
{
	return !(m_blk[block].mark & MK_TAIL) || (t_us >= m_cut_from && t_us <= m_cut);
}

// The last group that starts at or before t; the first one for an earlier t. kNone without groups.
uint32_t CReaderCore::GroupAt(uint64_t t_us) const
{
	if (!m_ngrp)
		return kNone;
	uint32_t lo = 0, hi = m_ngrp;
	while (hi - lo > 1) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (m_grp[mid].t_us <= t_us)
			lo = mid;
		else
			hi = mid;
	}
	return lo;
}

uint32_t CReaderCore::BlockAt(uint64_t offset) const
{
	uint32_t lo = 0, hi = m_nblk;
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (m_blk[mid].offset < offset)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < m_nblk && m_blk[lo].offset == offset ? lo : kNone;
}

// The F points and camera samples of one group, decoded once and kept for a few groups.
const CReaderCore::SGroupCache* CReaderCore::Decoded(uint32_t group)
{
	for (int i = 0; i < kCacheGroups; ++i)
		if (m_cache[i].group == group)
			return &m_cache[i];
	SGroupCache& c = m_cache[m_cache_next];
	m_cache_next = (m_cache_next + 1) % kCacheGroups;
	c.group = group;
	c.nf = c.nc = 0;
	const SGrp& g = m_grp[group];
	for (uint32_t j = g.first; j < g.first + g.count; ++j) {
		const SBlk& b = m_blk[j];
		if ((b.type != BT_FRAME && b.type != BT_CAM) || b.version != 1)
			continue;
		uint8_t* p;
		uint32_t n;
		if (!ReadBlock(j, p, n))
			continue;
		CRecordReader rr;
		rr.Begin(p, n, b.t_us);
		uint64_t t;
		uint8_t type;
		const uint8_t* body;
		size_t bn;
		SFrameAnchor anchor = SFrameAnchor();
		bool have_anchor = false;
		SCamRec base = SCamRec();
		while (rr.Next(t, type, body, bn) && InCut(j, t)) {
			if (b.type == BT_FRAME) {
				if (type == FRAME_ANCHOR) {
					if (!Decode(body, bn, anchor))
						break;
					have_anchor = true;
				}
				else if (type == FRAME_F) {
					SFrameRec f;
					if (!have_anchor || !Decode(body, bn, anchor, f))
						break;		// the base is lost
					Advance(anchor, f);
					if (!Grow((void*&)c.f, c.f_cap, uint64_t(c.nf) + 1, sizeof(SPt)))
						break;
					c.f[c.nf].t_us = t;
					c.f[c.nf].tg = f.time_global;
					c.f[c.nf].dt_bits = f.ftime_delta;
					++c.nf;
				}
			}
			else if (type == CAM_C) {
				SCamRec v;
				if (!Decode(body, bn, base, v))
					break;
				base = v;
				if (!Grow((void*&)c.c, c.c_cap, uint64_t(c.nc) + 1, sizeof(SCamPt)))
					break;
				c.c[c.nc].t_us = t;
				c.c[c.nc].c = v;
				c.c[c.nc].turn = SCamTurn();
				++c.nc;
			}
			// A TURN belongs to the C of its time just before it, also when a block ends between the two.
			else if (type == CAM_TURN) {
				SCamTurn v;
				if (c.nc && c.c[c.nc - 1].t_us == t && Decode(body, bn, v))
					c.c[c.nc - 1].turn = v;
			}
		}
	}
	// A carried C repeats the camera of the last rendered frame for a key group that may have none (E.6a CAM). It is
	// the state, not a sample: beside real samples it would hold the camera still at the key group.
	uint32_t real = 0;
	for (uint32_t i = 0; i < c.nc; ++i)
		real += (c.c[i].c.flags & CAF_CARRIED) ? 0u : 1u;
	if (real && real < c.nc) {
		uint32_t k = 0;
		for (uint32_t i = 0; i < c.nc; ++i)
			if (!(c.c[i].c.flags & CAF_CARRIED))
				c.c[k++] = c.c[i];
		c.nc = k;
	}
	return &c;
}

bool CReaderCore::SegmentAt(uint64_t t_us, SIndexSegment& out) const
{
	uint32_t lo = 0, hi = m_seg_count;
	SIndexSegment s;
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (m_view.Segment(m_segs[mid], s) && s.t0_us <= t_us)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (!lo || !m_view.Segment(m_segs[lo - 1], out))
		return false;
	return t_us >= out.t0_us && t_us < out.t1_us;
}

// ---------------------------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------------------------

void CReaderCore::Presentation(IPresentationSink& sink, volatile long* cancel)
{
	if (!m_info.playable)
		return;

	SIndexSegment initial = {};
	bool initial_sequence = m_seg_count && m_view.Segment(m_segs[0], initial) && initial.kind == SEG_SEQUENCE;
	// Sleep splits a sequence in the index without starting or stopping it.
	// A later stop can still name it, and its first soundtrack can follow the gap.
	for (uint32_t i = 1; initial_sequence && i + 1 < m_seg_count; i += 2) {
		SIndexSegment gap, resume;
		if (!m_view.Segment(m_segs[i], gap) || gap.kind != SEG_GAP || gap.epoch != initial.epoch ||
			!m_view.Segment(m_segs[i + 1], resume) || resume.kind != SEG_SEQUENCE || resume.epoch != initial.epoch)
			break;
		initial.t1_us = resume.t1_us;
	}
	bool initial_film_sound = false;
	bool have_level_frame = false;
	bool precache = false;
	bool have_actor_pp = false;
	uint32_t menu_epoch = kNone;
	bool have_globals = false, running = false;
	for (uint32_t g = 0; g < m_ngrp; ++g) {
		if (Cancelled(cancel))
			return;
		const SGrp& group = m_grp[g];
		if (!g || group.epoch != m_grp[g - 1].epoch) {
			have_level_frame = false;
			precache = false;
			have_actor_pp = false;
		}
		for (uint32_t j = group.first; j < group.first + group.count; ++j) {
			if (Cancelled(cancel))
				return;
			const SBlk& b = m_blk[j];
			if (b.version != 1 || (b.type != BT_EVT && b.type != BT_CAM && b.type != BT_FRAME && b.type != BT_SND))
				continue;
			uint8_t* p;
			uint32_t n;
			if (!ReadBlock(j, p, n))
				continue;
			CRecordReader rr;
			rr.Begin(p, n, b.t_us);
			SCamRec base = SCamRec();
			SFrameAnchor anchor = SFrameAnchor();
			bool have_anchor = false;
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t bn;
			while (rr.Next(t, type, body, bn)) {
				if (Cancelled(cancel))
					return;
				if ((b.mark & MK_TAIL) && t > m_cut)
					break;
				const bool in_cut = InCut(j, t);
				uint32_t kind = 0, id = 0;
				float power = 0.f;
				if (b.type == BT_FRAME) {
					if (type == FRAME_ANCHOR) {
						if (!Decode(body, bn, anchor))
							break;
						have_anchor = true;
					}
					else if (type == FRAME_F) {
						SFrameRec frame;
						if (!have_anchor || !Decode(body, bn, anchor, frame))
							break;
						Advance(anchor, frame);
						if (!in_cut || !(frame.flags & FRF_LEVEL_READY))
							continue;
						const bool now_precache = (frame.flags & FRF_PRECACHE) != 0;
						if (!have_level_frame || now_precache != precache)
							kind = now_precache ? PC_LEVEL_PRECACHE : PC_LEVEL_READY;
						have_level_frame = true;
						precache = now_precache;
					}
				}
				else if (b.type == BT_CAM && type == CAM_C) {
					SCamRec cam;
					if (!Decode(body, bn, base, cam))
						break;
					base = cam;		// excluded samples can still be the base of the next delta
					if (in_cut && !(cam.flags & CAF_CARRIED) && (cam.flags & CAF_CUT))
						kind = PC_CAMERA_CUT;
				}
				else if (b.type == BT_CAM && type == CAM_PP && in_cut && !have_actor_pp) {
					SCamPp pp;
					if (Decode(body, bn, pp) && ActorPpActive(pp.value)) {
						have_actor_pp = true;
						kind = PC_ACTOR_PP;
					}
				}
				else if (b.type == BT_EVT && in_cut) {
					if (type == EVT_PAUSE) {
						SEvtPause pause;
						if (Decode(body, bn, pause) && DictKind(pause.reason) == DK_TEXT)
							kind = PauseCue(pause, DictString(pause.reason, nullptr));
					}
					else if (type == EVT_MENU) {
						SEvtMenu menu;
						if (Decode(body, bn, menu))
							kind = menu.on ? PC_MENU_ON : PC_MENU_OFF;
					}
					else if (type == EVT_HIT) {
						// Legacy captures wrote 0 for every hit; typed captures can identify explosions.
						const uint8_t explosion_hit_type = 7; // ALife::eHitTypeExplosion
						SEvtHit hit;
						if (Decode(body, bn, hit) && hit.power >= 0.f &&
							(!hit.hit_type || hit.hit_type == explosion_hit_type)) {
							kind = PC_ACTOR_HIT;
							id = hit.hit_type;
							power = hit.power;
						}
					}
					else if (type == EVT_DEATH && !bn)
						kind = PC_ACTOR_DEATH;
					else if (type == EVT_SEQUENCE) {
						SEvtSequence seq;
						const bool decoded = Decode(body, bn, seq);
						const bool named = decoded && DictKind(seq.name) == DK_NAME && DictString(seq.name, nullptr);
						// Older takes only recorded STF_SEQUENCE at startup. The first
						// transition can name it if it closes that initial segment.
						if (initial_sequence) {
							initial_sequence = false;
							if (named && !seq.start && t == initial.t1_us) {
								const SPresentationCue start = { m_pace.Map(initial.t0_us), PC_SEQUENCE_START, seq.name };
								if (!sink.Cue(start) || Cancelled(cancel))
									return;
							}
						}
						if (named) {
							kind = seq.start ? PC_SEQUENCE_START : PC_SEQUENCE_STOP;
							id = seq.name;
						}
					}
				}
				else if (b.type == BT_SND && type == SND_GLOBALS && in_cut && !running) {
					// Some takes begin with a nonzero pause counter that never drops.
					// It is a baseline, not a transition. Find the first running sample
					// here, once, so seeking audio need not decode the preceding world.
					SSndGlobals globals;
					if (Decode(body, bn, globals)) {
						have_globals = true;
						if (!globals.paused) {
							running = true;
							kind = PC_SOUND_RUNNING;
						}
					}
				}
				else if (b.type == BT_SND && type == SND_START && in_cut) {
					SIndexSegment seg;
					const bool in_segment = SegmentAt(t, seg);
					const bool menu = in_segment && seg.kind == SEG_MENU && seg.epoch != menu_epoch;
					const bool check_film = initial_sequence && !initial_film_sound && in_segment &&
						seg.kind == SEG_SEQUENCE && t >= initial.t0_us && t < initial.t1_us;
					SSndStart sound;
					if (!Decode(body, bn, sound))
						continue;
					const bool check_tinnitus = !(sound.flags & VOF_CARRIED) && IsPositionalActorOneShot(sound.flags) &&
						sound.sound && sound.sound <= m_dict_n && m_dict[sound.sound].n == sizeof(kTinnitusSound) - 1;
					if (!check_tinnitus && !menu && !check_film && (have_globals || running))
						continue;
					uint32_t sound_kind;
					const char* sound_name = DictString(sound.sound, &sound_kind);
					if (!sound_name || sound_kind != DK_SOUND)
						continue;
					if (check_film && IsFilmSound(sound_name, sound.flags))
						initial_film_sound = true;
					if (!have_globals && !running) {
						// A later first pause already has live voices to suspend.
						running = true;
						const SPresentationCue start = { m_pace.Map(t), PC_SOUND_RUNNING, 0 };
						if (!sink.Cue(start) || Cancelled(cancel))
							return;
					}
					if (check_tinnitus && !strcmp(sound_name, kTinnitusSound)) {
						const SPresentationCue cue = { m_pace.Map(t), PC_TINNITUS, 0 };
						if (!sink.Cue(cue) || Cancelled(cancel))
							return;
					}
					if (menu && !(sound.flags & VOF_CARRIED)) {
						kind = PC_MENU_SOUND;
						id = sound.voice;
						menu_epoch = seg.epoch;
					}
				}
				if (!kind)
					continue;
				const SPresentationCue cue = { m_pace.Map(t), kind, id, power };
				if (!sink.Cue(cue))
					return;
			}
		}
	}
	// EVT and SND are not interleaved by time. Let an explicit transition found
	// anywhere in the scan outrank the soundtrack, even when read after it.
	if (initial_sequence && initial_film_sound && !Cancelled(cancel)) {
		const SPresentationCue cue = { m_pace.Map(initial.t0_us), PC_INITIAL_MOVIE, 0 };
		sink.Cue(cue);
	}
}

int64_t CReaderCore::GlobalUs(uint64_t t_us, float* frame_dt)
{
	if (frame_dt)
		*frame_dt = 0.f;
	const uint32_t gi = GroupAt(t_us);
	if (gi == kNone || !m_info.playable)
		return 0;
	// Records of the next group may lie before its first block's time: look one group further.
	const uint32_t hi = gi + 1 < m_ngrp ? gi + 1 : gi, lo = gi > kSearchGroups ? gi - kSearchGroups : 0;
	bool have_prev = false, have_next = false;
	SPt prev = SPt(), next = SPt();
	for (uint32_t g = hi + 1; g-- > lo && !have_prev;) {
		const SGroupCache* c = Decoded(g);
		for (uint32_t k = c->nf; k-- > 0;)
			if (c->f[k].t_us <= t_us) {
				prev = c->f[k];
				have_prev = true;
				break;
			}
	}
	for (uint32_t g = gi; g < m_ngrp && g <= gi + kSearchGroups && !have_next; ++g) {
		const SGroupCache* c = Decoded(g);
		for (uint32_t k = 0; k < c->nf; ++k)
			if (c->f[k].t_us > t_us) {
				next = c->f[k];
				have_next = true;
				break;
			}
	}
	if (frame_dt) {
		const uint32_t bits = have_prev ? prev.dt_bits : next.dt_bits;
		if (BitsFinite(bits) && BitsFloat(bits) > 0.f)
			*frame_dt = BitsFloat(bits);
	}
	if (!have_prev)
		return have_next ? int64_t(next.tg) * 1000 : 0;
	const int64_t g0 = int64_t(prev.tg) * 1000;
	if (!have_next || next.t_us <= prev.t_us)
		return g0;
	const int64_t g1 = int64_t(next.tg) * 1000;
	if (g1 < g0)
		return g0;		// dwTimeGlobal started again: hold until the later sample
	return g0 + int64_t(MulDiv(uint64_t(g1 - g0), t_us - prev.t_us, next.t_us - prev.t_us));
}

bool CReaderCore::CameraSpan(uint64_t t_us, uint64_t reach_us, uint64_t& t0_us, uint64_t& t1_us)
{
	t0_us = t1_us = t_us;
	SReaderCam c;
	SIndexSegment seg, before, after;
	if (!Camera(t_us, c) || !SegmentAt(t_us, seg))
		return false;
	uint64_t from = seg.t0_us;
	if (from && SegmentAt(from - 1, before) && before.epoch == seg.epoch && before.level && before.level == seg.level)
		from = before.t0_us;					// as Camera
	uint64_t to = seg.t1_us;					// and on into the segment Camera would go back from
	if (SegmentAt(to, after) && after.epoch == seg.epoch && after.level && after.level == seg.level &&
	    (after.kind == SEG_LEVEL || after.kind == SEG_SEQUENCE))
		to = after.t1_us;
	if (reach_us > kSpanReachUs)
		reach_us = kSpanReachUs;
	uint64_t t0 = t_us > reach_us ? t_us - reach_us : 0, t1 = t_us + reach_us;
	if (t0 < from)
		t0 = from;
	if (t1 >= to)
		t1 = to - 1;
	const uint32_t gi = GroupAt(t_us), hi = gi + 1 < m_ngrp ? gi + 1 : gi;
	uint64_t first = t_us;						// the earliest sample of the level that was seen
	for (uint32_t g = gi ? gi - 1 : 0; g <= hi; ++g) {
		const SGroupCache* s = Decoded(g);
		for (uint32_t k = 0; k < s->nc; ++k) {
			const uint64_t at = s->c[k].t_us;
			if (at < from)
				continue;
			if (at < first)
				first = at;
			if (!(s->c[k].c.flags & CAF_CUT))
				continue;
			if (at <= t_us && at > t0)
				t0 = at;
			if (at > t_us && at <= t1)
				t1 = at - 1;
		}
	}
	if (t0 < first && !Camera(t0, c))			// no camera before its first sample
		t0 = first;
	t0_us = t0;
	t1_us = t1;
	return true;
}

bool CReaderCore::Camera(uint64_t t_us, SReaderCam& out, uint32_t turn)
{
	out = SReaderCam();
	const uint32_t gi = GroupAt(t_us);
	SIndexSegment seg;
	if (gi == kNone || !m_info.playable || !SegmentAt(t_us, seg) || (seg.kind != SEG_LEVEL && !(seg.kind == SEG_SEQUENCE && seg.level)))
		return false;
	// A sequence over a level ("game over") goes on with the pictures of the level, and the level with those of the sequence.
	uint64_t from = seg.t0_us;
	SIndexSegment before;
	if (from && SegmentAt(from - 1, before) && before.epoch == seg.epoch && before.level && before.level == seg.level)
		from = before.t0_us;
	const uint32_t hi = gi + 1 < m_ngrp ? gi + 1 : gi, lo = gi > kSearchGroups ? gi - kSearchGroups : 0;
	bool have_prev = false, have_next = false;
	SCamPt prev = SCamPt(), next = SCamPt();
	for (uint32_t g = hi + 1; g-- > lo && !have_prev;) {
		const SGroupCache* c = Decoded(g);
		for (uint32_t k = c->nc; k-- > 0;)
			if (c->c[k].t_us <= t_us) {
				prev = c->c[k];
				have_prev = true;
				break;
			}
	}
	if (!have_prev || prev.t_us < from)
		return false;
	for (uint32_t g = gi; g < m_ngrp && g <= gi + kSearchGroups && !have_next; ++g) {
		const SGroupCache* c = Decoded(g);
		for (uint32_t k = 0; k < c->nc; ++k)
			if (c->c[k].t_us > t_us) {
				next = c->c[k];
				have_next = true;
				break;
			}
	}
	// No interpolation across a cut, or into the next segment: the earlier sample holds (G.4).
	if (have_next && (next.t_us >= seg.t1_us || (next.c.flags & CAF_CUT) || next.t_us <= prev.t_us))
		have_next = false;
	float f = 0;
	if (have_next)
		f = float(int64_t(t_us - prev.t_us)) / float(int64_t(next.t_us - prev.t_us));
	const SCamRec& a = prev.c;
	const SCamRec& b = have_next ? next.c : prev.c;
	const SCamTurn& ta = prev.turn;
	const SCamTurn& tb = have_next ? next.turn : prev.turn;
	for (int i = 0; i < 3; ++i) {
		const float x0 = BitsFloat(a.word[CW_POSITION + i]), x1 = BitsFloat(b.word[CW_POSITION + i]);
		out.pos[i] = x0 + (x1 - x0) * f;
		const float h0 = HudOf(ta, turn, i), h1 = HudOf(tb, turn, i);
		out.hud[i] = h0 + (h1 - h0) * f;
	}
	const float fov0 = BitsFloat(a.word[CW_FOV]), asp0 = BitsFloat(a.word[CW_ASPECT]);
	const float near0 = BitsFloat(a.word[CW_NEAR]), far0 = BitsFloat(a.word[CW_FAR]);
	out.fov = fov0 + (BitsFloat(b.word[CW_FOV]) - fov0) * f;
	out.aspect = asp0 + (BitsFloat(b.word[CW_ASPECT]) - asp0) * f;
	out.znear = near0 + (BitsFloat(b.word[CW_NEAR]) - near0) * f;
	out.zfar = far0 + (BitsFloat(b.word[CW_FAR]) - far0) * f;
	float q0[4], q1[4];
	QuatUnpack(a.rotation, 20, q0);
	QuatUnpack(b.rotation, 20, q1);
	TurnQuat(q0, TurnOf(ta, turn));
	TurnQuat(q1, TurnOf(tb, turn));
	Slerp(q0, q1, f, out.rot);
	out.t_us = t_us;
	out.flags = a.flags;
	return true;
}

// The slot table runs forward from the last key group at or before t; a later t in the same key interval goes on
// from where the call before stopped, so play costs one record at a time.
bool CReaderCore::List2D(uint64_t t_us, S2DList& out)
{
	const uint32_t gi = GroupAt(t_us);
	if (gi == kNone || !m_info.playable)
		return false;
	uint32_t key = gi;
	while (key > 0 && !(m_grp[key].flags & IGF_KEY))
		--key;
	if (!m_2d_valid || m_2d_key != key || t_us < m_2d_t) {
		m_2d.Reset();
		m_2d_valid = true;
		m_2d_have = false;
		m_videos = 0;
		m_2d_key = m_2d_group = key;
		m_2d_block = m_2d_rec = 0;
		m_2d_buf_block = kNone;
	}
	m_2d_t = t_us;
	const uint32_t last = gi + 1 < m_ngrp ? gi + 1 : gi;
	bool stop = false;
	while (!stop && m_2d_group <= last) {
		const SGrp& g = m_grp[m_2d_group];
		while (m_2d_block < g.count) {
			const uint32_t j = g.first + m_2d_block;
			const SBlk& b = m_blk[j];
			const bool first_visit = m_2d_buf_block != j;
			if (first_visit && m_2d_rec == 0 && (b.mark & MK_DAMAGE_BEFORE)) {
				// A lost block may have been one of this stream: the lists wait for the next complete one.
				m_2d.Reset();
				m_2d_have = false;
			}
			if (b.type != BT_UI2D || b.version != 1) {
				m_2d_buf_block = j;
				++m_2d_block;
				m_2d_rec = 0;
				continue;
			}
			if (first_visit) {
				uint8_t* p;
				uint32_t n;
				m_2d_buf_block = j;
				m_2d_n = 0;
				if (!ReadBlock(j, p, n) || !Grow((void*&)m_2d_buf, m_2d_cap, n ? n : 1, 1)) {
					m_2d.Reset();
					m_2d_have = false;
					++m_2d_block;
					m_2d_rec = 0;
					continue;
				}
				memcpy(m_2d_buf, p, n);
				m_2d_n = n;
			}
			CRecordReader rr;
			rr.Begin(m_2d_buf, m_2d_n, b.t_us);
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t bn;
			uint32_t k = 0;
			bool more;
			while ((more = rr.Next(t, type, body, bn)) && k < m_2d_rec)
				++k;
			for (; more; more = rr.Next(t, type, body, bn)) {
				if (t > t_us) {
					stop = true;
					break;
				}
				++m_2d_rec;
				if (!InCut(j, t))
					continue;
				SUi2dVideo v;
				if (type == UI2D_LIST)
					m_videos = 0;			// the films of a list follow it
				else if (type == UI2D_VIDEO && m_videos < kReaderVideos && Decode(body, bn, v)) {
					m_video[m_videos].texture = v.texture;
					m_video[m_videos++].time_ms = v.time_ms;
				}
				if (m_2d.Apply(type, body, bn)) {
					m_2d_have = true;
					m_2d_list_t = t;
				}
			}
			if (stop)
				break;
			if (rr.Bad()) {
				m_2d.Reset();
				m_2d_have = false;
			}
			++m_2d_block;
			m_2d_rec = 0;
		}
		if (!stop) {
			++m_2d_group;
			m_2d_block = 0;
			m_2d_rec = 0;
		}
	}
	if (!m_2d_have)
		return false;
	out = m_2d.List();
	return true;
}

// The records of a group's blocks lie at or after its earliest block and before the next group's records, so the search
// ends at the first group that starts at t1 or later. A LIST without its run table has the runs of the list before it:
// the search follows them from the key group at or before t0, whose first list states them (as List2D begins there).
uint64_t CReaderCore::FirstList(uint64_t t0_us, uint64_t t1_us, uint32_t groups)
{
	const uint32_t first = GroupAt(t0_us);
	if (first == kNone || !m_info.playable || t1_us <= t0_us)
		return UINT64_MAX;
	uint32_t key = first;
	while (key > 0 && !(m_grp[key].flags & IGF_KEY))
		--key;
	uint32_t held = 0;			// the groups of the runs so far, bit n for group n
	bool known = false;			// false until a list with its run table, and after a lost block
	for (uint32_t g = key; g < m_ngrp && m_grp[g].start_us < t1_us; ++g) {
		const SGrp& grp = m_grp[g];
		for (uint32_t j = grp.first; j < grp.first + grp.count; ++j) {
			const SBlk& b = m_blk[j];
			if (b.type != BT_UI2D || b.version != 1 || b.t_us >= t1_us)
				continue;
			uint8_t* p;
			uint32_t n;
			const bool read = ReadBlock(j, p, n);
			if (!read || (b.mark & MK_DAMAGE_BEFORE))
				known = false;		// a lost block may have been one of this stream (List2D)
			if (!read)
				continue;
			CRecordReader rr;
			rr.Begin(p, n, b.t_us);
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t bn;
			while (rr.Next(t, type, body, bn) && t < t1_us) {
				if (type != UI2D_LIST || !InCut(j, t))
					continue;
				SUi2dListView v;
				if (!Decode(body, bn, v)) {
					known = false;
					continue;
				}
				if (v.flags & ULF_RUNS) {
					held = 0;
					for (uint32_t i = 0; i < v.run_count; ++i) {
						SUi2dRun run;
						if (Item(v, i, run) && run.count && run.group < 32)
							held |= 1u << run.group;
					}
					known = true;
				}
				if (known && t >= t0_us && (held & groups))
					return t;
			}
			if (rr.Bad())
				known = false;
		}
	}
	return UINT64_MAX;
}

uint32_t CReaderCore::Videos(SReaderVideo out[kReaderVideos]) const
{
	if (!m_2d_have)
		return 0;
	memcpy(out, m_video, m_videos * sizeof(SReaderVideo));
	return m_videos;
}

bool CReaderCore::Font(uint32_t dict_font, SDictFontView& out) const
{
	for (uint32_t i = 0; i < m_fonts; ++i)
		if (m_font[i].id == dict_font)
			return Decode(m_font_rec + m_font[i].at, m_font[i].n, out);
	return false;
}

// ---------------------------------------------------------------------------------------------
// IIntervalSource
// ---------------------------------------------------------------------------------------------

// Block i of a group in file order, where a damaged place takes a number of its own in front of the block behind it. Not
// in front of the first block of a key group: what was lost there belongs to the group before, and a key group states
// everything anew.
uint32_t CReaderCore::BlockOf(uint32_t group, uint32_t i) const
{
	const SGrp& g = m_grp[group];
	for (uint32_t k = 0; k < g.count; ++k) {
		const bool damage = (m_blk[g.first + k].mark & MK_DAMAGE_BEFORE) && (k || !(g.flags & IGF_KEY));
		if (damage && i-- == 0)
			return kNone;
		if (i-- == 0)
			return g.first + k;
	}
	return kNone;
}

bool CReaderCore::Group(uint32_t g, SIvGroup& out)
{
	out = SIvGroup();
	if (g >= Groups())
		return false;
	const SGrp& e = m_grp[g];
	out.t_us = e.start_us;			// what starts at the beginning of a key group belongs to its interval
	out.epoch = e.epoch;
	out.flags = e.flags;
	out.streams = e.streams;
	out.blocks = e.count;
	for (uint32_t k = 0; k < e.count; ++k)
		if ((m_blk[e.first + k].mark & MK_DAMAGE_BEFORE) && (k || !(e.flags & IGF_KEY)))
			++out.blocks;
	if (e.count && m_blk[e.first + e.count - 1].type == BT_SEAL)
		--out.blocks;
	return true;
}

bool CReaderCore::BlockHead(uint32_t g, uint32_t i, SIvBlock& head)
{
	head = SIvBlock();
	const uint32_t b = g < Groups() ? BlockOf(g, i) : kNone;
	if (b == kNone)
		return false;
	head.type = m_blk[b].type;
	head.version = m_blk[b].version;
	head.flags = m_blk[b].flags;
	head.t_us = m_blk[b].t_us;
	return true;
}

bool CReaderCore::BlockPayload(uint32_t g, uint32_t i, const uint8_t*& payload, uint32_t& n)
{
	payload = nullptr;
	n = 0;
	const uint32_t b = g < Groups() ? BlockOf(g, i) : kNone;
	uint8_t* p;
	uint32_t size;
	if (b == kNone || !ReadBlock(b, p, size) || !Grow((void*&)m_iv, m_iv_cap, size ? size : 1, 1))
		return false;
	memcpy(m_iv, p, size);
	payload = m_iv;
	n = size;
	return true;
}

uint64_t CReaderCore::CutUs()
{
	return m_nblk && (m_blk[m_nblk - 1].mark & MK_TAIL) ? m_cut : UINT64_MAX;
}

int64_t CReaderCore::FrameGlobalMs(uint64_t t_us)
{
	const uint32_t gi = GroupAt(t_us);
	if (gi == kNone || !m_info.playable)
		return 0;
	const uint32_t hi = gi + 1 < m_ngrp ? gi + 1 : gi, lo = gi > kSearchGroups ? gi - kSearchGroups : 0;
	for (uint32_t g = hi + 1; g-- > lo;) {
		const SGroupCache* c = Decoded(g);
		for (uint32_t k = c->nf; k-- > 0;)
			if (c->f[k].t_us <= t_us)
				return c->f[k].tg;
	}
	for (uint32_t g = gi; g < m_ngrp && g <= gi + kSearchGroups; ++g) {
		const SGroupCache* c = Decoded(g);
		if (c->nf)
			return c->f[0].tg;
	}
	return 0;
}

}	// namespace srmd
