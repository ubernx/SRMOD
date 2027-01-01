// See SrmIndex.h.

#include "SrmIndex.h"
#include <stdlib.h>

namespace srmd {

namespace {

// Block types and flags of E.4. SrmContainer.h has the public names.
enum
{
	kHead = 0x01, kDict = 0x02, kFrame = 0x10, kCam = 0x11, kWorld = 0x12, kFx = 0x13, kEnv = 0x14, kUi2d = 0x15,
	kSnd = 0x16, kActor = 0x17, kInput = 0x20, kEvt = 0x21, kLedger = 0x22, kSeal = 0x30, kEnd = 0x31, kIndex = 0x32
};
enum { kFlagKey = 1, kFlagGap = 4 };

enum { kSummaryId = 1, kGroupId = 2, kSegmentId = 3, kDictId = 4, kMarkId = 5, kSections = 5 };
const uint32_t kEntryBytes[kSections + 1] = { 0, 40, 32, 32, 8, 24 };
enum { kMaxGroups = 262144, kMaxDictBlocks = 262144, kMaxSegments = 65536, kMaxMarks = 65536, kMaxFacts = 65536 };

const uint64_t kMaxTime = 0x7FFFFFFFFFFFFFFFull;
const uint8_t kNoTimerKind = 0xFF;

enum EOp : uint8_t
{
	OP_STATE, OP_KERNEL_START, OP_DISCONNECT, OP_QUICKLOAD, OP_SEQUENCE_START, OP_SEQUENCE_STOP, OP_SLEEP, OP_LEVEL,
	OP_SAVE_LOAD, OP_READY
};

uint16_t StreamBit(uint8_t type)
{
	switch (type) {
	case kDict: return IGS_DICT;
	case kLedger: return IGS_LEDGER;
	case kEvt: return IGS_EVT;
	case kInput: return IGS_INPUT;
	case kFrame: return IGS_FRAME;
	case kActor: return IGS_ACTOR;
	case kCam: return IGS_CAM;
	case kWorld: return IGS_WORLD;
	case kEnv: return IGS_ENV;
	case kFx: return IGS_FX;
	case kUi2d: return IGS_UI2D;
	case kSnd: return IGS_SND;
	}
	return 0;
}

uint64_t TicksToUs(uint64_t ticks, uint64_t frequency)
{
	if (!frequency)
		return 0;
	const uint64_t seconds = ticks / frequency;
	if (seconds >= kMaxTime / 1000000)
		return kMaxTime;
	return seconds * 1000000 + ticks % frequency * 1000000 / frequency;
}

void PutGroup(CByteWriter& w, const SIndexGroup& g)
{
	w.U64(g.t_us);
	w.U64(g.offset);
	w.U32(g.epoch);
	w.U32(g.seq);
	w.U16(g.flags);
	w.U16(g.streams);
	w.U32(g.blocks);
}

void PutSegment(CByteWriter& w, const SIndexSegment& s)
{
	w.U8(s.kind);
	w.U8(0);
	w.U16(0);
	w.U32(s.epoch);
	w.U64(s.t0_us);
	w.U64(s.t1_us);
	w.U32(s.level);
	w.U32(s.save);
}

void PutMark(CByteWriter& w, const SIndexMark& m)
{
	w.U64(m.t_us);
	w.U8(m.kind);
	w.U8(m.flags);
	w.U16(0);
	w.U32(m.arg);
	w.U32(m.arg2);
	w.U32(m.text);
}

void PutSection(CByteWriter& w, uint8_t id, uint32_t entries)
{
	w.U8(id);
	w.U32(entries * kEntryBytes[id]);
}

}	// namespace

// Where finished segments go: into the list of the builder, into a payload, or nowhere (only the count matters).
struct CIndexBuilder::SOut
{
	CIndexBuilder* builder;
	CByteWriter* writer;
	uint32_t count;

	void Add(const SIndexSegment& s)
	{
		if (count >= kMaxSegments)
			return;
		++count;
		if (builder)
			builder->Append(builder->m_segments, &s, sizeof(s), kMaxSegments);
		if (writer)
			PutSegment(*writer, s);
	}
};

// ---------------------------------------------------------------------------------------------
// Builder
// ---------------------------------------------------------------------------------------------

CIndexBuilder::CIndexBuilder() : m_groups(), m_segments(), m_dicts(), m_marks(), m_facts()
{
	Reset();
}

CIndexBuilder::~CIndexBuilder()
{
	free(m_groups.p);
	free(m_segments.p);
	free(m_dicts.p);
	free(m_marks.p);
	free(m_facts.p);
}

void CIndexBuilder::Reset()
{
	m_groups.count = m_segments.count = m_dicts.count = m_marks.count = m_facts.count = 0;
	m_facts_done = 0;
	m_failed = false;
	m_frequency = 0;
	m_last_t = 0;
	m_group_open = false;
	m_group = SIndexGroup();
	m_seg = SSegments();
	m_have_state = false;
	m_sum = SIndexSummary();
	m_rta_ticks = 0;
	m_rta_runs = false;
	m_rta_zero_us = 0;
	m_sealed_t = 0;
	m_level = 0;
	m_features_marked = 0;
}

void CIndexBuilder::Frequency(uint64_t qpc_frequency)
{
	// Above this TicksToUs would overflow; no counter runs at a terahertz.
	m_frequency = qpc_frequency <= 1000000000000ull ? qpc_frequency : 0;
}

void CIndexBuilder::Append(SList& list, const void* item, size_t size, uint32_t limit)
{
	if (list.count >= limit)
		return;
	if (list.count == list.cap) {
		const uint32_t cap = list.cap ? list.cap * 2 : 64;
		uint8_t* p = (uint8_t*)realloc(list.p, cap * size);
		if (!p) {
			m_failed = true;
			return;
		}
		list.p = p;
		list.cap = cap;
	}
	memcpy(list.p + list.count * size, item, size);
	++list.count;
}

void CIndexBuilder::Block(uint8_t type, uint8_t flags, uint32_t seq, uint32_t epoch, uint64_t t_us, uint64_t offset)
{
	if (type == kHead || type == kIndex || type == kEnd)
		return;
	if (t_us > kMaxTime)
		t_us = kMaxTime;
	if (t_us > m_last_t)
		m_last_t = t_us;
	// A group holds one epoch. Another one means that the seal between them is missing (a damaged file).
	if (m_group_open && epoch != m_group.epoch)
		CloseGroup(false);
	if (!m_group_open) {
		m_group = SIndexGroup();
		m_group.t_us = t_us;
		m_group.offset = offset;
		m_group.epoch = epoch;
		m_group.seq = seq;
		m_group_open = true;
		m_seg.loading = m_seg.open && m_seg.now.kind == SEG_LOADING;
	}
	++m_group.blocks;
	m_group.streams |= StreamBit(type);
	if (flags & kFlagKey)
		m_group.flags |= IGF_KEY;
	if (flags & kFlagGap)
		m_group.flags |= IGF_GAP;
	if (type == kDict)
		Append(m_dicts, &offset, sizeof(offset), kMaxDictBlocks);
	if (type == kSeal)
		CloseGroup(true);
}

void CIndexBuilder::CloseGroup(bool sealed)
{
	Drain(kMaxTime);
	if (m_seg.loading)
		m_group.flags |= IGF_LOADING;
	if (!sealed)
		m_group.flags |= IGF_UNSEALED;
	if (m_group.flags & IGF_KEY)
		++m_sum.key_groups;
	Append(m_groups, &m_group, sizeof(m_group), kMaxGroups);
	// The record that began this epoch may have been dropped.
	if (m_seg.epoch < m_group.epoch)
		m_seg.epoch = m_group.epoch;
	m_group_open = false;
}

void CIndexBuilder::Record(uint8_t block_type, uint64_t t_us, uint8_t rec_type, const uint8_t* body, size_t n, bool sealed)
{
	if (t_us > kMaxTime)
		t_us = kMaxTime;
	if (sealed && (block_type == kEvt || block_type == kFrame) && t_us > m_sealed_t)
		m_sealed_t = t_us;
	if (block_type == kEvt) {
		if (t_us > m_last_t)
			m_last_t = t_us;
		Evt(t_us, rec_type, body, n, sealed);
	}
	else if (block_type == kFrame) {
		if (t_us > m_last_t)
			m_last_t = t_us;
		SFrameRec f;
		if (rec_type == FRAME_LOADSTEP)
			m_group.flags |= IGF_LOADING;
		else if (rec_type == FRAME_F && Decode(body, n, SFrameAnchor(), f)) {
			// The EVT blocks of a group stand before its FRAME blocks: this is where the two meet in time.
			Drain(t_us);
			if (f.flags & FRF_LEVEL_READY) {
				SFact ready = SFact();
				ready.t = t_us;
				ready.op = OP_READY;
				SOut out = { this, nullptr, m_segments.count };
				Step(m_seg, ready, m_group.epoch, out);
			}
		}
	}
}

void CIndexBuilder::Mark(uint64_t t_us, uint8_t kind, bool sealed, uint32_t arg, uint32_t text)
{
	SIndexMark m = SIndexMark();
	m.t_us = t_us;
	m.kind = kind;
	m.flags = sealed ? 0 : MKF_UNSEALED;
	m.arg = arg;
	m.text = text;
	Append(m_marks, &m, sizeof(m), kMaxMarks);
}

void CIndexBuilder::Fact(uint64_t t_us, uint8_t op, uint32_t a, uint32_t b, uint8_t flags, uint64_t us)
{
	if (m_facts.count == kMaxFacts)
		Drain(kMaxTime);
	SFact f = SFact();
	f.t = t_us;
	f.us = us;
	f.a = a;
	f.b = b;
	f.op = op;
	f.flags = flags;
	Append(m_facts, &f, sizeof(f), kMaxFacts);
}

// Runs the waiting facts up to a time through the segments.
void CIndexBuilder::Drain(uint64_t t_us)
{
	const SFact* f = (const SFact*)m_facts.p;
	SOut out = { this, nullptr, m_segments.count };
	while (m_facts_done < m_facts.count && f[m_facts_done].t <= t_us)
		Step(m_seg, f[m_facts_done++], m_group.epoch, out);
	if (m_facts_done == m_facts.count)
		m_facts_done = m_facts.count = 0;
}

// kind: of a TIMER record, kNoTimerKind for a STATE.
void CIndexBuilder::Timer(uint64_t t_us, const STimerFacts& tf, uint8_t kind)
{
	const bool run_start = kind == TIMER_START;
	m_sum.run_state = tf.state;
	// A timer that stands at zero after a reset must not hide the run before it.
	if (run_start || tf.rta_ticks)
		m_rta_ticks = tf.rta_ticks;

	// RTA is the wall clock, as the times of the take are, so a running run lasts to the end of the take and not to its
	// last timer record. A record holds the RTA of the last timer frame, which can lie a whole load back: of all records
	// of the run the one with the smallest lag counts. The facts of a reset are those from before it.
	const bool runs = (tf.state & (TFS_RUNNING | TFS_FINISHED | TFS_SUSPENDED)) == TFS_RUNNING && kind != TIMER_RESET &&
		kind != TIMER_CONFIG_RELOAD;
	if (runs) {
		const int64_t zero = (int64_t)t_us - (int64_t)TicksToUs(tf.rta_ticks, m_frequency);
		if (run_start || !m_rta_runs || zero < m_rta_zero_us)
			m_rta_zero_us = zero;
	}
	m_rta_runs = runs;
}

// The RTA of the last run, for a running one at the end of the sealed records.
uint64_t CIndexBuilder::RunUs() const
{
	const uint64_t last = TicksToUs(m_rta_ticks, m_frequency);
	if (!m_rta_runs || !m_frequency)
		return last;
	// Unsigned: with a hostile RTA the difference passes int64_t.
	const uint64_t now = m_sealed_t - (uint64_t)m_rta_zero_us;
	return now > kMaxTime ? kMaxTime : now > last ? now : last;
}

void CIndexBuilder::Evt(uint64_t t_us, uint8_t rec_type, const uint8_t* body, size_t n, bool sealed)
{
	switch (rec_type) {
	case EVT_KERNEL: {
		SEvtKernel v;
		if (!Decode(body, n, v))
			break;
		if (v.kind == KERNEL_START)
			Fact(t_us, OP_KERNEL_START, 0);
		else if (v.kind == KERNEL_DISCONNECT)
			Fact(t_us, OP_DISCONNECT, 0);
		break;
	}
	case EVT_QUICKLOAD: {
		SEvtQuickLoad v;
		if (!Decode(body, n, v))
			break;
		Fact(t_us, OP_QUICKLOAD, v.save);
		Mark(t_us, MARK_QUICK_LOAD, sealed, 0, v.save);
		break;
	}
	case EVT_PAUSE: {
		// The timer, not the sound alone: opening the main menu sends a PAUSE for each (E.8).
		SEvtPause v;
		if (Decode(body, n, v) && v.on && v.timer)
			Mark(t_us, MARK_PAUSE, sealed, 0, 0);
		break;
	}
	case EVT_VIDMODE: {
		SEvtVidMode v;
		if (Decode(body, n, v))
			Mark(t_us, MARK_VIDMODE, sealed, 0, 0);
		break;
	}
	case EVT_SEQUENCE: {
		SEvtSequence v;
		if (Decode(body, n, v))
			Fact(t_us, v.start ? OP_SEQUENCE_START : OP_SEQUENCE_STOP, 0);
		break;
	}
	case EVT_TIMER: {
		SEvtTimer v;
		if (!Decode(body, n, v))
			break;
		// The summary of the browser is made of sealed records only: an unsealed tail proves nothing (E.11). Its
		// marks carry the flag instead.
		if (sealed)
			Timer(t_us, v.tf, v.kind);
		if (v.kind == TIMER_START)
			Mark(t_us, MARK_RUN_START, sealed, v.tf.start_reason, 0);
		else if (v.kind == TIMER_SPLIT)
			Mark(t_us, MARK_SPLIT, sealed, (uint32_t)v.tf.split_index, v.tf.split_name);
		else if (v.kind == TIMER_FINISH)
			Mark(t_us, MARK_FINISH, sealed, 0, 0);
		else if (v.kind == TIMER_RESET)
			Mark(t_us, MARK_TIMER_RESET, sealed, 0, 0);
		else if (v.kind == TIMER_IGT_SETBACK)
			Mark(t_us, MARK_IGT_SETBACK, sealed, 0, 0);
		break;
	}
	case EVT_SAVE_WRITTEN: {
		SEvtSaveWritten v;
		if (Decode(body, n, v))
			Mark(t_us, MARK_SAVE_WRITTEN, sealed, 0, v.save);
		break;
	}
	case EVT_SAVE_LOAD: {
		SEvtSaveLoad v;
		if (!Decode(body, n, v))
			break;
		Fact(t_us, OP_SAVE_LOAD, v.save);
		Mark(t_us, MARK_SAVE_LOADED, sealed, 0, v.save);
		break;
	}
	case EVT_TELEPORT: {
		SEvtTeleport v;
		if (Decode(body, n, v))
			Mark(t_us, MARK_TELEPORT, sealed, 0, 0);
		break;
	}
	case EVT_DEATH:
		Mark(t_us, MARK_DEATH, sealed, 0, 0);
		break;
	case EVT_FEATURE: {
		SEvtFeature v;
		if (!Decode(body, n, v))
			break;
		const uint64_t bit = 1ull << v.bit;
		if (!(m_features_marked & bit))
			Mark(t_us, MARK_FEATURE, sealed, v.bit, 0);
		m_features_marked |= bit;
		if (sealed)
			m_sum.features |= bit;
		break;
	}
	case EVT_GAP: {
		SEvtGap v;
		if (!Decode(body, n, v))
			break;
		m_group.flags |= IGF_GAP;
		m_sum.dropped = v.dropped > 0xFFFFFFFFu - m_sum.dropped ? 0xFFFFFFFFu : m_sum.dropped + v.dropped;
		Mark(t_us, MARK_DROPPED, sealed, v.dropped, 0);
		break;
	}
	case EVT_STATE: {
		SEvtState v;
		if (!Decode(body, n, v))
			break;
		// Only key groups hold a STATE, and a take without state streams has no block that could carry the flag KEY.
		m_group.flags |= IGF_KEY;
		if (sealed) {
			Timer(t_us, v.tf, kNoTimerKind);
			m_sum.features |= v.features;
			if (!m_sum.first_level)
				m_sum.first_level = v.level;
		}
		if (v.level)
			m_level = v.level;
		if (!m_have_state)
			Fact(t_us, OP_STATE, v.level, v.save, v.flags);
		m_have_state = true;
		break;
	}
	case EVT_SLEEPGAP: {
		SEvtSleepGap v;
		if (!Decode(body, n, v))
			break;
		Fact(t_us, OP_SLEEP, 0, 0, 0, v.us);
		const uint64_t seconds = v.us / 1000000;
		Mark(t_us, MARK_SLEEP_GAP, sealed, seconds > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)seconds, 0);
		break;
	}
	case EVT_LEVEL: {
		SEvtLevel v;
		if (!Decode(body, n, v))
			break;
		Fact(t_us, OP_LEVEL, v.level);
		if (sealed && !m_sum.first_level)
			m_sum.first_level = v.level;
		if (m_level && m_level != v.level)
			Mark(t_us, MARK_LEVEL_CHANGE, sealed, 0, v.level);
		m_level = v.level;
		break;
	}
	}
}

// ---------------------------------------------------------------------------------------------
// Segments
// ---------------------------------------------------------------------------------------------

// Ends the open segment at a time and begins the next one there. A segment without length is not written.
void CIndexBuilder::Open(SSegments& s, uint8_t kind, uint64_t t_us, SOut& out)
{
	if (s.open && t_us > s.now.t0_us) {
		s.now.t1_us = t_us;
		out.Add(s.now);
	}
	s.now = SIndexSegment();
	s.now.kind = kind;
	s.now.epoch = s.epoch;
	s.now.t0_us = t_us;
	if (kind == SEG_LEVEL || (kind == SEG_SEQUENCE && s.before == SEG_LEVEL))
		s.now.level = s.level;
	if (kind != SEG_MENU && kind != SEG_GAP)
		s.now.save = s.save;
	s.open = true;
	if (kind == SEG_LOADING)
		s.loading = true;
}

void CIndexBuilder::Step(SSegments& s, const SFact& f, uint32_t group_epoch, SOut& out)
{
	const uint64_t t = s.open && f.t < s.now.t0_us ? s.now.t0_us : f.t;

	// The record that begins an epoch is the last one of the old epoch or the first one of the new one, depending on
	// the group it fell into.
	if (f.op == OP_KERNEL_START || f.op == OP_DISCONNECT || f.op == OP_QUICKLOAD)
		s.epoch = s.epoch + 1 > group_epoch ? s.epoch + 1 : group_epoch;

	switch (f.op) {
	case OP_STATE: {
		if (s.open)
			break;
		const uint8_t kind = f.flags & STF_LOADING ? SEG_LOADING : f.flags & STF_LEVEL_READY ? SEG_LEVEL : SEG_MENU;
		s.before = kind;
		s.epoch = group_epoch;
		s.level = kind == SEG_LEVEL ? f.a : 0;
		s.save = kind == SEG_MENU ? 0 : f.b;
		Open(s, f.flags & STF_SEQUENCE ? (uint8_t)SEG_SEQUENCE : kind, 0, out);		// the time line has no hole at its start
		break;
	}
	case OP_KERNEL_START:
		s.level = s.save = 0;
		Open(s, SEG_LOADING, t, out);
		break;
	case OP_DISCONNECT:
		s.level = s.save = 0;
		Open(s, SEG_MENU, t, out);
		break;
	case OP_QUICKLOAD:
		s.save = f.a;
		Open(s, SEG_LEVEL, t, out);		// the same level until LEVEL says otherwise
		break;
	case OP_SEQUENCE_START:
		if (s.open && s.now.kind == SEG_SEQUENCE)
			break;
		s.before = s.open ? s.now.kind : (uint8_t)SEG_MENU;
		Open(s, SEG_SEQUENCE, t, out);
		break;
	case OP_SEQUENCE_STOP:
		if (s.open && s.now.kind == SEG_SEQUENCE)
			Open(s, s.before, t, out);
		break;
	case OP_SLEEP: {
		if (!s.open)
			break;
		const uint8_t kind = s.now.kind;
		const uint64_t length = t - s.now.t0_us;
		if (f.us) {
			Open(s, SEG_GAP, t - (f.us < length ? f.us : length), out);
			Open(s, kind, t, out);
		}
		break;
	}
	case OP_LEVEL:
		s.level = f.a;
		if (s.open && (s.now.kind == SEG_LEVEL || (s.now.kind == SEG_SEQUENCE && s.before == SEG_LEVEL)))
			s.now.level = f.a;
		break;
	case OP_SAVE_LOAD:
		s.save = f.a;
		if (s.open && s.now.kind != SEG_MENU)
			s.now.save = f.a;
		break;
	case OP_READY:
		if (!s.open || s.now.kind == SEG_LOADING)
			Open(s, SEG_LEVEL, t, out);
		else if (s.now.kind == SEG_SEQUENCE && s.before == SEG_LOADING) {
			// A sequence that began during the load: it returns to the level.
			s.before = SEG_LEVEL;
			s.now.level = s.level;
		}
		break;
	}
}

// The segments as they are when the waiting facts are done and the file ends here.
void CIndexBuilder::Simulate(SSegments& s, SOut& out) const
{
	const SFact* f = (const SFact*)m_facts.p;
	s = m_seg;
	for (uint32_t i = m_facts_done; i < m_facts.count; ++i)
		Step(s, f[i], m_group.epoch, out);
	if (s.open && m_last_t > s.now.t0_us) {
		s.now.t1_us = m_last_t;
		out.Add(s.now);
	}
}

size_t CIndexBuilder::Bound() const
{
	// A fact ends at most two segments, and the end of the file one more.
	const uint32_t segments = m_segments.count + 2 * (m_facts.count - m_facts_done) + 1;
	return 5 * kSections + kEntryBytes[kSummaryId] + (m_groups.count + 1) * kEntryBytes[kGroupId] +
		(segments < kMaxSegments ? segments : kMaxSegments) * kEntryBytes[kSegmentId] +
		m_dicts.count * kEntryBytes[kDictId] + m_marks.count * kEntryBytes[kMarkId];
}

size_t CIndexBuilder::Finish(uint8_t* out, size_t cap) const
{
	if (m_failed)
		return 0;

	// First without output: the length of the segment section and the flags of the open group depend on it.
	SSegments end;
	SOut counted = { nullptr, nullptr, m_segments.count };
	Simulate(end, counted);

	SIndexGroup group = m_group;
	const bool tail = m_group_open && m_groups.count < kMaxGroups;
	if (m_group_open) {
		group.flags |= IGF_UNSEALED;
		if (end.loading)
			group.flags |= IGF_LOADING;
	}

	CByteWriter w(out, cap);
	PutSection(w, kSummaryId, 1);
	w.U64(m_last_t);
	w.U64(RunUs());
	w.U64(m_sum.features);
	w.U32(m_sum.run_state);
	w.U32(m_sum.first_level);
	w.U32(m_sum.key_groups + (m_group_open && (group.flags & IGF_KEY) ? 1 : 0));
	w.U32(m_sum.dropped);

	PutSection(w, kGroupId, m_groups.count + (tail ? 1 : 0));
	for (uint32_t i = 0; i < m_groups.count; ++i)
		PutGroup(w, ((const SIndexGroup*)m_groups.p)[i]);
	if (tail)
		PutGroup(w, group);

	PutSection(w, kSegmentId, counted.count);
	for (uint32_t i = 0; i < m_segments.count; ++i)
		PutSegment(w, ((const SIndexSegment*)m_segments.p)[i]);
	SOut written = { nullptr, &w, m_segments.count };
	Simulate(end, written);

	PutSection(w, kDictId, m_dicts.count);
	for (uint32_t i = 0; i < m_dicts.count; ++i)
		w.U64(((const uint64_t*)m_dicts.p)[i]);

	PutSection(w, kMarkId, m_marks.count);
	for (uint32_t i = 0; i < m_marks.count; ++i)
		PutMark(w, ((const SIndexMark*)m_marks.p)[i]);
	return w.Ok() ? w.Size() : 0;
}

// ---------------------------------------------------------------------------------------------
// View
// ---------------------------------------------------------------------------------------------

CIndexView::CIndexView() : m_p(), m_count()
{
}

bool CIndexView::Open(const uint8_t* payload, size_t n)
{
	*this = CIndexView();
	CIndexView v;
	CByteReader r(payload, n);
	while (r.Left()) {
		const uint8_t id = r.U8();
		const uint32_t length = r.U32();
		const uint8_t* p = r.Bytes(length);
		if (!r.Ok())
			return false;
		if (id < 1 || id > kSections)
			continue;
		if (v.m_p[id] || length % kEntryBytes[id] || (id == kSummaryId && length != kEntryBytes[id]))
			return false;
		v.m_p[id] = p;
		v.m_count[id] = length / kEntryBytes[id];
	}

	uint64_t last = 0;		// the prologue stands at offset 0, so every block has a higher one
	for (uint32_t i = 0; i < v.m_count[kGroupId]; ++i) {
		CByteReader g(v.m_p[kGroupId] + i * kEntryBytes[kGroupId] + 8, 8);
		const uint64_t offset = g.U64();
		if (offset <= last)
			return false;
		last = offset;
	}
	last = 0;
	for (uint32_t i = 0; i < v.m_count[kDictId]; ++i) {
		uint64_t offset;
		v.Dict(i, offset);
		if (offset <= last)
			return false;
		last = offset;
	}
	*this = v;
	return true;
}

bool CIndexView::Group(uint32_t i, SIndexGroup& out) const
{
	out = SIndexGroup();
	if (i >= m_count[kGroupId])
		return false;
	CByteReader r(m_p[kGroupId] + i * kEntryBytes[kGroupId], kEntryBytes[kGroupId]);
	out.t_us = r.U64();
	out.offset = r.U64();
	out.epoch = r.U32();
	out.seq = r.U32();
	out.flags = r.U16();
	out.streams = r.U16();
	out.blocks = r.U32();
	return out.t_us <= kMaxTime;
}

bool CIndexView::Segment(uint32_t i, SIndexSegment& out) const
{
	out = SIndexSegment();
	if (i >= m_count[kSegmentId])
		return false;
	CByteReader r(m_p[kSegmentId] + i * kEntryBytes[kSegmentId], kEntryBytes[kSegmentId]);
	out.kind = r.U8();
	r.Bytes(3);
	out.epoch = r.U32();
	out.t0_us = r.U64();
	out.t1_us = r.U64();
	out.level = r.U32();
	out.save = r.U32();
	return out.kind <= SEG_GAP && out.t0_us <= out.t1_us && out.t1_us <= kMaxTime;
}

bool CIndexView::Mark(uint32_t i, SIndexMark& out) const
{
	out = SIndexMark();
	if (i >= m_count[kMarkId])
		return false;
	CByteReader r(m_p[kMarkId] + i * kEntryBytes[kMarkId], kEntryBytes[kMarkId]);
	out.t_us = r.U64();
	out.kind = r.U8();
	out.flags = r.U8();
	r.U16();
	out.arg = r.U32();
	out.arg2 = r.U32();
	out.text = r.U32();
	return out.t_us <= kMaxTime;
}

bool CIndexView::Dict(uint32_t i, uint64_t& offset) const
{
	offset = 0;
	if (i >= m_count[kDictId])
		return false;
	CByteReader r(m_p[kDictId] + i * kEntryBytes[kDictId], kEntryBytes[kDictId]);
	offset = r.U64();
	return true;
}

bool CIndexView::Summary(SIndexSummary& out) const
{
	out = SIndexSummary();
	if (!m_count[kSummaryId])
		return false;
	CByteReader r(m_p[kSummaryId], kEntryBytes[kSummaryId]);
	out.length_us = r.U64();
	out.run_rta_us = r.U64();
	out.features = r.U64();
	out.run_state = r.U32();
	out.first_level = r.U32();
	out.key_groups = r.U32();
	out.dropped = r.U32();
	return out.length_us <= kMaxTime;
}

}	// namespace srmd
