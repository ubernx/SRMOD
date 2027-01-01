// See SrmRecords.h. Every record is described once, by a function Fields that both directions run through: CPut
// writes the fields, CGet reads them, and both apply the same range checks.

#include "SrmRecords.h"

namespace srmd {

namespace {

const uint32_t kPositionBits = 0x47C35000u;		// 100000.f, kMaxPosition

class CPut
{
public:
	template <class T> struct Of { typedef const T Type; };

	CPut(uint8_t* out, size_t cap) : m_w(out, cap), m_ok(true) {}

	void U8(const uint8_t& v, uint32_t low = 0, uint32_t high = 255) { Check(v >= low && v <= high); m_w.U8(v); }
	void Bool(const bool& v) { m_w.U8(v ? 1 : 0); }
	void U8Bit(const uint8_t& v, const bool& on, uint8_t bit) { m_w.U8(uint8_t(v | (on ? bit : 0))); }		// a number below 'bit', and the bit
	void U16(const uint16_t& v) { m_w.U16(v); }
	void U32(const uint32_t& v) { m_w.U32(v); }
	void I32(const int32_t& v) { m_w.U32((uint32_t)v); }
	void U64(const uint64_t& v) { m_w.U64(v); }
	void F32(const float& v) { Check(BitsFinite(FloatBits(v))); m_w.F32(v); }
	void Vu64(const uint64_t& v) { m_w.Vu(v); }
	void Vu(const uint32_t& v, uint32_t low = 0, uint32_t high = 0xFFFFFFFFu) { Check(v >= low && v <= high); m_w.Vu(v); }
	void Vs(const int32_t& v) { m_w.Vs(v); }
	void Str(const char* const& s, const uint32_t& n) { Check(n <= kMaxStrBytes); if (m_ok) m_w.Str(s, n); }
	void Raw(const void* p, size_t n) { m_w.Bytes(p, n); }
	void Zero(size_t n) { for (; n; --n) m_w.U8(0); }
	void Check(bool ok) { if (!ok) m_ok = false; }
	size_t Done() const { return m_ok && m_w.Ok() ? m_w.Size() : 0; }

private:
	CByteWriter m_w;
	bool m_ok;
};

class CGet
{
public:
	template <class T> struct Of { typedef T Type; };

	CGet(const uint8_t* in, size_t n) : m_r(in, n), m_ok(true) {}

	void U8(uint8_t& v, uint32_t low = 0, uint32_t high = 255) { v = m_r.U8(); Check(v >= low && v <= high); }
	void Bool(bool& v) { uint8_t u = 0; U8(u, 0, 1); v = u == 1; }
	void U8Bit(uint8_t& v, bool& on, uint8_t bit) { const uint8_t u = m_r.U8(); on = (u & bit) != 0; v = uint8_t(u & ~bit); }
	void U16(uint16_t& v) { v = m_r.U16(); }
	void U32(uint32_t& v) { v = m_r.U32(); }
	void I32(int32_t& v) { v = (int32_t)m_r.U32(); }
	void U64(uint64_t& v) { v = m_r.U64(); }
	void F32(float& v) { v = m_r.F32(); }
	void Vu64(uint64_t& v) { v = m_r.Vu(); }
	void Vu(uint32_t& v, uint32_t low = 0, uint32_t high = 0xFFFFFFFFu)
	{
		const uint64_t u = m_r.Vu();
		Check(u >= low && u <= high);
		v = (uint32_t)u;
	}
	void Vs(int32_t& v)
	{
		const int64_t s = m_r.Vs();
		v = (int32_t)s;
		Check(v == s);
	}
	void Str(const char*& s, uint32_t& n)
	{
		size_t length;
		m_r.Str(s, length, kMaxStrBytes);
		n = (uint32_t)length;
	}
	void Raw(void* p, size_t n)
	{
		const uint8_t* b = m_r.Bytes(n);
		if (b)
			memcpy(p, b, n);
	}
	void Zero(size_t n) { for (; n; --n) Check(m_r.U8() == 0); }
	void Check(bool ok) { if (!ok) m_ok = false; }
	bool Done() const { return m_ok && m_r.Ok(); }
	size_t Left() const { return m_r.Left(); }

private:
	CByteReader m_r;
	bool m_ok;
};

#define FIELDS(T) template <class A> void Fields(A& a, typename A::template Of<T>::Type& v)

// A required id, and one that may be 0.
template <class A, class V> void Dict(A& a, V& v) { a.Vu(v, 1, kMaxDictId); }
template <class A, class V> void DictOrNone(A& a, V& v) { a.Vu(v, 0, kMaxDictId); }

FIELDS(SDictEntry)
{
	Dict(a, v.id);
	a.U8(v.kind, DK_VISUAL, 255);		// later kinds are kept (E.11)
	a.Str(v.s, v.n);
}

FIELDS(SFrameAnchor)
{
	a.U64(v.qpc);
	a.U32(v.time_global);
	a.U32(v.frame);
	a.U32(v.ftime_delta);
	a.U32(v.steps);
}

FIELDS(SFrameLoadStep) { a.U8(v.stage); }

FIELDS(SActorSlow)
{
	a.F32(v.health);
	a.F32(v.power);
	a.F32(v.radiation);
	a.F32(v.psy);
	a.F32(v.bleeding);
	a.F32(v.satiety);
	a.F32(v.armour);
	a.U8(v.slot);
	a.U16(v.ammo_magazine);
	a.U16(v.ammo_total);
	a.U8(v.fire_mode);
	a.U8(v.zoom);
	a.U16(v.items);
	a.U32(v.money);
	a.F32(v.weight);
	DictOrNone(a, v.active_item);
	a.U8(v.dialog);
}

FIELDS(SInputDelivered)
{
	a.U8(v.kind, 0, 7);
	a.Vu(v.key);
	a.Vs(v.dx);
	a.Vs(v.dy);
}

FIELDS(SInputLevel)
{
	a.U8(v.kind, 0, 4);
	a.Vu(v.dik);
	a.Vu(v.action);
	a.Vs(v.dx);
	a.Vs(v.dy);
}

FIELDS(SInputLook)
{
	a.Vs(v.dx);
	a.Vs(v.dy);
	a.F32(v.scale_x);
	a.F32(v.scale_y);
	a.F32(v.yaw0);
	a.F32(v.pitch0);
	a.F32(v.yaw1);
	a.F32(v.pitch1);
}

FIELDS(STimerFacts)
{
	a.U8(v.state);
	a.U8(v.start_reason);
	a.U64(v.rta_ticks);
	a.U64(v.igt_ticks);
	a.U64(v.map_ticks);
	a.U64(v.zero_qpc);
	a.I32(v.split_index);
	a.Check(v.split_index >= -1);
	a.U32(v.split_count);
	a.U32(v.stutter_ms);
	DictOrNone(a, v.split_name);
}

FIELDS(SEvtCmd)
{
	Dict(a, v.name);
	DictOrNone(a, v.args);
	a.Bool(v.enabled);
	a.U8(v.depth);
	a.U8(v.origin, 0, 4);
}

FIELDS(SEvtCvar) { Dict(a, v.name); Dict(a, v.status); }
FIELDS(SCvarItem) { Dict(a, v.name); Dict(a, v.status); }

FIELDS(SEvtKernel)
{
	a.U8(v.kind, KERNEL_QUIT, KERNEL_DISCONNECT);
	DictOrNone(a, v.a);
	DictOrNone(a, v.b);
}

FIELDS(SEvtLoadTitle) { Dict(a, v.text); }
FIELDS(SEvtQuickLoad) { Dict(a, v.save); }
FIELDS(SEvtMenu) { a.Bool(v.on); }

FIELDS(SEvtPause)
{
	a.Bool(v.on);
	a.Bool(v.timer);
	a.Bool(v.sound);
	DictOrNone(a, v.reason);
}

FIELDS(SEvtFocus) { a.Bool(v.active); }

FIELDS(SEvtVidMode)
{
	a.U16(v.width);
	a.U16(v.height);
	a.Bool(v.fullscreen);
	a.U8(v.renderer, 1, 2);
	a.F32(v.gamma);
	a.F32(v.brightness);
	a.F32(v.contrast);
}

FIELDS(SEvtSequence) { a.Bool(v.start); Dict(a, v.name); }
FIELDS(SEvtTimer) { a.U8(v.kind, TIMER_RESET, TIMER_CONFIG_RELOAD); Fields(a, v.tf); }

FIELDS(SEvtSaveWritten)
{
	Dict(a, v.save);
	a.U32(v.raw);
	a.U32(v.stored);
	a.Vu(v.open_ref);
}

FIELDS(SEvtSaveLoad) { Dict(a, v.save); a.Vu(v.open_ref); }

FIELDS(SEvtTeleport)
{
	for (int i = 0; i < 3; ++i) {
		a.F32(v.position[i]);
		a.Check((FloatBits(v.position[i]) & 0x7FFFFFFFu) <= kPositionBits);
	}
}

FIELDS(SEvtTimeFactor) { a.F32(v.factor); }
FIELDS(SEvtHit) { a.F32(v.power); a.U8(v.hit_type); a.Vu(v.attacker); }
FIELDS(SEvtItem) { a.U8(v.op, 0, 1); Dict(a, v.section); }
FIELDS(SEvtShot) { Dict(a, v.section); }
FIELDS(SEvtUse) { Dict(a, v.section); }
FIELDS(SEvtRandom) { a.U32(v.word); }
FIELDS(SEvtFeature) { a.U8(v.bit, 0, 63); a.U8(v.flags); DictOrNone(a, v.detail); }
FIELDS(SEvtGap) { a.Vu(v.dropped); }
FIELDS(SEvtNote) { a.U8(v.kind, NOTE_NOT_FINITE, NOTE_DICT_FULL); a.Vu(v.count); }

FIELDS(SEvtState)
{
	a.U8(v.flags);
	Fields(a, v.tf);
	a.F32(v.time_factor);
	a.U64(v.features);
	DictOrNone(a, v.level);
	DictOrNone(a, v.save);
	a.U8(v.load_stage);
	DictOrNone(a, v.load_title);
}

FIELDS(SEvtSleepGap) { a.U64(v.us); }
FIELDS(SEvtLevel) { Dict(a, v.level); }

FIELDS(SLedgerOpen)
{
	a.Vu(v.ref, 1);
	Dict(a, v.file);
	a.U8(v.cls, FC_OTHER, FC_CONSOLE);
	a.U8(v.flags);
	a.Vu(v.archive);
	a.U32(v.offset);
	a.U32(v.size);
	a.U32(v.stored);
	a.U32(v.mtime);
}

FIELDS(SLedgerHash)
{
	a.Vu(v.ref, 1);
	a.U8(v.status, HASH_EXACT, HASH_STILL_HELD);
	if (v.status != HASH_UNREADABLE && v.status != HASH_STILL_HELD)
		a.Raw(v.hash.b, 32);
	if (v.status == HASH_HELD || v.status == HASH_STILL_HELD)
		a.Vu(v.held_ms);
}

FIELDS(SLedgerArchive)
{
	a.Vu(v.index);
	Dict(a, v.name);
	a.U64(v.size);
	a.Raw(v.table_hash.b, 32);
}

FIELDS(SLedgerModule)
{
	Dict(a, v.name);
	a.U8Bit(v.where, v.renamed, 16);
	a.Check(v.where <= 2);
	a.U32(v.size);
	a.U32(v.link_time);
	for (int i = 0; i < 4; ++i)
		a.U16(v.version[i]);
	a.Bool(v.has_hash);
	if (v.has_hash)
		a.Raw(v.hash.b, 32);
}

FIELDS(SLedgerConfig) { a.U8(v.which, 0, 0); a.Raw(v.hash.b, 32); }
FIELDS(SLedgerRepeat) { a.Vu(v.ref, 1); a.Vu(v.count, 1); }

FIELDS(SHeadPrev) { a.Raw(v.take_id, 16); a.Raw(v.chain.b, 32); }

FIELDS(SHeadClock)
{
	a.U64(v.qpc);
	a.U64(v.qpc_frequency);
	a.Check(v.qpc_frequency != 0);		// everybody divides by it
	for (int i = 0; i < 8; ++i)
		a.U64(v.clock[i]);
	a.U64(v.utc_filetime);
	a.I32(v.bias_min);
	a.Zero(4);
}

FIELDS(SHeadChallenge)
{
	a.U8(v.type, 0, 1);
	a.Zero(3);
	a.Raw(v.text_hash.b, 32);
	a.Raw(v.text, 64);
}

FIELDS(SHeadTimer)
{
	Fields(a, v.tf);
	a.Check(v.tf.split_name == 0);		// HEAD precedes the dictionary
	a.Bool(v.take_has_run);
}

FIELDS(SSealPayload)
{
	a.U32(v.index);
	a.U32(v.blocks);
	a.Raw(v.chain.b, 32);
	a.U64(v.t_us);
	for (int i = 0; i < 8; ++i)
		a.U64(v.clock[i]);
	a.U32(v.flags);
	a.U32(v.dropped);
	a.Raw(v.next_key.xy, 64);
	a.U32(v.seq);
	a.U32(v.epoch);
	a.Raw(v.sig.rs, 64);
}

FIELDS(SEndPayload)
{
	a.U8(v.reason, 1, 255);			// later reasons are read (E.11)
	a.Zero(3);
	a.U32(v.seq);
	a.U64(v.t_us);
	a.U32(v.seals);
	a.U32(v.dropped);
	a.U64(v.raw_bytes);
	a.U64(v.features);
	a.Raw(v.next_take, 16);
	a.Raw(v.chain.b, 32);
	a.Raw(v.index_hash.b, 32);
	a.U32(v.epoch);
	a.Zero(4);
	a.Raw(v.sig.rs, 64);
}

#undef FIELDS

template <class T> size_t EncodeFields(const T& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	Fields(a, v);
	return a.Done();
}

template <class T> bool DecodeFields(const uint8_t* in, size_t n, T& out)
{
	out = T();
	CGet a(in, n);
	Fields(a, out);
	if (a.Done())
		return true;
	out = T();
	return false;
}

}	// namespace

#define RECORD(T) \
	size_t Encode(const T& v, uint8_t* out, size_t cap) { return EncodeFields(v, out, cap); } \
	bool Decode(const uint8_t* in, size_t n, T& out) { return DecodeFields(in, n, out); }

RECORD(SDictEntry)
RECORD(SFrameAnchor)
RECORD(SFrameLoadStep)
RECORD(SActorSlow)
RECORD(SInputDelivered)
RECORD(SInputLevel)
RECORD(SInputLook)
RECORD(SEvtCmd)
RECORD(SEvtCvar)
RECORD(SEvtKernel)
RECORD(SEvtLoadTitle)
RECORD(SEvtQuickLoad)
RECORD(SEvtMenu)
RECORD(SEvtPause)
RECORD(SEvtFocus)
RECORD(SEvtVidMode)
RECORD(SEvtSequence)
RECORD(SEvtTimer)
RECORD(SEvtSaveWritten)
RECORD(SEvtSaveLoad)
RECORD(SEvtTeleport)
RECORD(SEvtTimeFactor)
RECORD(SEvtHit)
RECORD(SEvtItem)
RECORD(SEvtShot)
RECORD(SEvtUse)
RECORD(SEvtRandom)
RECORD(SEvtFeature)
RECORD(SEvtGap)
RECORD(SEvtNote)
RECORD(SEvtState)
RECORD(SEvtSleepGap)
RECORD(SEvtLevel)
RECORD(SLedgerOpen)
RECORD(SLedgerHash)
RECORD(SLedgerArchive)
RECORD(SLedgerModule)
RECORD(SLedgerConfig)
RECORD(SLedgerRepeat)
RECORD(SHeadPrev)
RECORD(SHeadClock)
RECORD(SHeadChallenge)
RECORD(SHeadTimer)
#undef RECORD

size_t Encode(const SEvtDeath&, uint8_t*, size_t) { return 0; }
bool Decode(const uint8_t*, size_t, SEvtDeath&) { return true; }

size_t Encode(const SSealPayload& v, uint8_t* out, size_t cap) { return EncodeFields(v, out, cap); }
size_t Encode(const SEndPayload& v, uint8_t* out, size_t cap) { return EncodeFields(v, out, cap); }

bool Decode(const uint8_t* in, size_t n, SSealPayload& out)
{
	return DecodeFields(in, n == kSealSize ? n : 0, out);
}

bool Decode(const uint8_t* in, size_t n, SEndPayload& out)
{
	return DecodeFields(in, n == kEndSize ? n : 0, out);
}

// ---------------------------------------------------------------------------------------------
// Base-coded records
// ---------------------------------------------------------------------------------------------

size_t Encode(const SFrameRec& v, const SFrameAnchor& base, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	a.Vu64(v.qpc - base.qpc);
	a.Vu(v.flags);
	a.Vu(v.time_global - base.time_global);
	a.U32(v.ftime_delta);
	a.U32(v.measured);
	a.Vu(v.time_delta);
	a.Vu(v.frame - base.frame);
	a.Vu(v.steps - base.steps);
	return a.Done();
}

bool Decode(const uint8_t* in, size_t n, const SFrameAnchor& base, SFrameRec& out)
{
	SFrameRec v = SFrameRec();
	CGet a(in, n);
	a.Vu64(v.qpc);
	a.Vu(v.flags);
	a.Vu(v.time_global);
	a.U32(v.ftime_delta);
	a.U32(v.measured);
	a.Vu(v.time_delta);
	a.Vu(v.frame);
	a.Vu(v.steps);
	if (!a.Done()) {
		out = SFrameRec();
		return false;
	}
	v.qpc += base.qpc;
	v.time_global += base.time_global;
	v.frame += base.frame;
	v.steps += base.steps;
	out = v;
	return true;
}

void Advance(SFrameAnchor& base, const SFrameRec& v)
{
	base.qpc = v.qpc;
	base.time_global = v.time_global;
	base.frame = v.frame;
	base.ftime_delta = v.ftime_delta;
	base.steps = v.steps;
}

static bool ActorWordsOk(const SActorRec& v)
{
	for (int i = AW_POSITION; i < AW_VELOCITY; ++i)
		if ((v.word[i] & 0x7FFFFFFFu) > kPositionBits)
			return false;
	for (int i = AW_VELOCITY; i <= AW_PITCH; ++i)
		if (!BitsFinite(v.word[i]))
			return false;
	return true;
}

size_t Encode(const SActorRec& v, const SActorRec& base, uint8_t* out, size_t cap)
{
	uint16_t mask = 0;
	for (int i = 0; i < kActorWords; ++i)
		if (v.word[i] != base.word[i])
			mask = (uint16_t)(mask | 1u << i);
	CPut a(out, cap);
	a.Check(ActorWordsOk(v));
	a.U16(mask);
	for (int i = 0; i < kActorWords; ++i)
		if (mask >> i & 1)
			a.Vu(v.word[i] ^ base.word[i]);
	return a.Done();
}

bool Decode(const uint8_t* in, size_t n, const SActorRec& base, SActorRec& out)
{
	SActorRec v = base;
	uint16_t mask = 0;
	CGet a(in, n);
	a.U16(mask);
	a.Check(mask >> kActorWords == 0);
	for (int i = 0; i < kActorWords; ++i)
		if (mask >> i & 1) {
			uint32_t x = 0;
			a.Vu(x);
			v.word[i] ^= x;
		}
	if (!a.Done() || !ActorWordsOk(v)) {
		out = SActorRec();
		return false;
	}
	out = v;
	return true;
}

// ---------------------------------------------------------------------------------------------
// Records with a list
// ---------------------------------------------------------------------------------------------

// One item of INPUT DEVICE; time and sequence move on.
static void GetInputItem(CGet& a, uint32_t& time_ms, uint32_t& sequence, SInputItem& item)
{
	uint32_t d_time = 0, d_sequence = 0;
	a.Vu(item.offset);
	a.Vs(item.data);
	a.Vu(d_time);
	a.Vu(d_sequence);
	item.time_ms = time_ms += d_time;
	item.sequence = sequence += d_sequence;
}

size_t Encode(const SInputDevice& v, const SInputBase& base, uint8_t* out, size_t cap)
{
	if (v.device > 1 || v.count > kMaxInputItems)
		return 0;
	CPut a(out, cap);
	a.U8(v.device);
	a.U8(v.result, 0, 3);
	a.Vu(v.count);
	uint32_t time_ms = base.time_ms[v.device], sequence = base.sequence[v.device];
	for (uint32_t i = 0; i < v.count; ++i) {
		const SInputItem& item = v.items[i];
		a.Vu(item.offset);
		a.Vs(item.data);
		a.Vu(item.time_ms - time_ms);
		a.Vu(item.sequence - sequence);
		time_ms = item.time_ms;
		sequence = item.sequence;
	}
	return a.Done();
}

bool Decode(const uint8_t* in, size_t n, const SInputBase& base, SInputDeviceView& out)
{
	SInputDeviceView v = SInputDeviceView();
	out = v;
	CGet a(in, n);
	a.U8(v.device, 0, 1);
	a.U8(v.result, 0, 3);
	a.Vu(v.count, 0, kMaxInputItems);
	if (!a.Done())
		return false;
	v.first = v.last = base;
	const size_t left = a.Left();
	v.items = in + (n - left);
	for (uint32_t i = 0; i < v.count; ++i) {
		SInputItem item;
		GetInputItem(a, v.last.time_ms[v.device], v.last.sequence[v.device], item);
	}
	if (!a.Done())
		return false;
	v.item_bytes = (uint32_t)(left - a.Left());
	v.at_time = base.time_ms[v.device];
	v.at_sequence = base.sequence[v.device];
	out = v;
	return true;
}

bool Item(const SInputDeviceView& v, uint32_t i, SInputItem& out)
{
	out = SInputItem();
	if (i >= v.count)
		return false;
	if (i < v.at) {
		v.at = v.at_byte = 0;
		v.at_time = v.first.time_ms[v.device];
		v.at_sequence = v.first.sequence[v.device];
	}
	const size_t left = v.item_bytes - v.at_byte;
	CGet a(v.items + v.at_byte, left);
	for (; v.at <= i; ++v.at)
		GetInputItem(a, v.at_time, v.at_sequence, out);
	v.at_byte += (uint32_t)(left - a.Left());
	return true;
}

void Advance(SInputBase& base, const SInputDevice& v)
{
	if (v.device <= 1 && v.count) {
		base.time_ms[v.device] = v.items[v.count - 1].time_ms;
		base.sequence[v.device] = v.items[v.count - 1].sequence;
	}
}

void Advance(SInputBase& base, const SInputDeviceView& v)
{
	base = v.last;
}

size_t Encode(const SEvtCvarSnap& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	a.U8(v.reason, 0, 2);
	a.Vu(v.count);
	for (uint32_t i = 0; i < v.count; ++i)
		Fields(a, v.items[i]);
	return a.Done();
}

bool Decode(const uint8_t* in, size_t n, SEvtCvarSnapView& out)
{
	SEvtCvarSnapView v = SEvtCvarSnapView();
	out = v;
	CGet a(in, n);
	a.U8(v.reason, 0, 2);
	a.Vu(v.count);
	const size_t left = a.Left();
	if (!a.Done() || v.count > left / 2)		// an item has at least two bytes
		return false;
	v.items = in + (n - left);
	for (uint32_t i = 0; i < v.count; ++i) {
		SCvarItem item;
		Fields(a, item);
	}
	if (!a.Done())
		return false;
	v.item_bytes = (uint32_t)(left - a.Left());
	out = v;
	return true;
}

bool Item(const SEvtCvarSnapView& v, uint32_t i, SCvarItem& out)
{
	out = SCvarItem();
	if (i >= v.count)
		return false;
	if (i < v.at)
		v.at = v.at_byte = 0;
	const size_t left = v.item_bytes - v.at_byte;
	CGet a(v.items + v.at_byte, left);
	for (; v.at <= i; ++v.at)
		Fields(a, out);
	v.at_byte += (uint32_t)(left - a.Left());
	return true;
}

// ---------------------------------------------------------------------------------------------
// HEAD
// ---------------------------------------------------------------------------------------------

namespace {

enum { kHeadLimit = 16 << 10, kCertificateLimit = 4096, kValueLimit = 255, kSignatureBytes = 64 };

// The next tag of a list. False at the end, and for a damaged list: r.Ok() tells them apart.
bool NextTag(CByteReader& r, uint16_t& tag, const uint8_t*& p, size_t& n)
{
	if (!r.Left())
		return false;
	tag = r.U16();
	n = r.U32();
	p = r.Bytes(n);
	return r.Ok();
}

struct SLine { const char* key; size_t key_n; const char* value; size_t value_n; };

// Takes one line from the front of p. False for a malformed one.
bool NextLine(const char*& p, size_t& n, SLine& line)
{
	const char* end = (const char*)memchr(p, '\n', n);
	const char* equals = end ? (const char*)memchr(p, '=', (size_t)(end - p)) : nullptr;
	if (!equals || equals == p)
		return false;
	line.key = p;
	line.key_n = (size_t)(equals - p);
	line.value = equals + 1;
	line.value_n = (size_t)(end - line.value);
	if (line.value_n > kValueLimit || memchr(p, 0, (size_t)(end - p)) || memchr(p, '\r', (size_t)(end - p)))
		return false;
	n -= (size_t)(end + 1 - p);
	p = end + 1;
	return true;
}

bool KeyOk(const SLine& line)
{
	for (size_t i = 0; i < line.key_n; ++i) {
		const char c = line.key[i];
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
			return false;
	}
	return true;
}

bool SameKey(const SLine& line, const char* key, size_t n)
{
	return line.key_n == n && memcmp(line.key, key, n) == 0;
}

bool TextOk(uint16_t tag, const char* p, size_t n)
{
	if (n > (size_t)(tag == HT_CERTIFICATE ? kCertificateLimit : kHeadLimit))
		return false;
	SLine line, other;
	while (n) {
		if (!NextLine(p, n, line) || (tag != HT_CERTIFICATE && !KeyOk(line)))
			return false;
		const char* rest = p;
		size_t left = n;
		while (left)
			if (!NextLine(rest, left, other) || SameKey(other, line.key, line.key_n))
				return false;
	}
	return true;
}

}	// namespace

void CHeadWriter::Begin(uint8_t* buf, size_t cap)
{
	m_buf = buf;
	m_cap = cap < kHeadLimit ? cap : kHeadLimit;
	m_size = 0;
	m_ok = true;
}

void CHeadWriter::Text(uint16_t tag, const char* key_value_lines, size_t n)
{
	if (TextOk(tag, key_value_lines, n))
		Bin(tag, key_value_lines, n);
	else
		m_ok = false;
}

void CHeadWriter::Bin(uint16_t tag, const void* p, size_t n)
{
	if (!m_ok)
		return;
	CByteReader before(m_buf, m_size);
	uint16_t other;
	const uint8_t* data;
	size_t length;
	while (NextTag(before, other, data, length))
		if (other == tag) {
			m_ok = false;
			return;
		}
	CByteWriter w(m_buf + m_size, m_cap - m_size);
	w.U16(tag);
	w.U32((uint32_t)n);
	w.Bytes(p, n);
	m_ok = w.Ok();
	if (m_ok)
		m_size += w.Size();
}

bool CHeadReader::Open(const uint8_t* payload, size_t n)
{
	m_p = nullptr;
	m_n = 0;
	if (n > kHeadLimit)
		return false;
	CByteReader r(payload, n);
	uint16_t tag, other;
	const uint8_t* p;
	size_t length;
	while (NextTag(r, tag, p, length)) {
		CByteReader rest = r;
		while (NextTag(rest, other, p, length))
			if (other == tag)
				return false;
	}
	if (!r.Ok())
		return false;
	m_p = payload;
	m_n = n;
	return true;
}

bool CHeadReader::Find(uint16_t tag, const uint8_t*& p, size_t& n) const
{
	CByteReader r(m_p, m_n);
	uint16_t other;
	while (NextTag(r, other, p, n))
		if (other == tag)
			return true;
	p = nullptr;
	n = 0;
	return false;
}

bool CHeadReader::Value(uint16_t tag, const char* key, char* out, size_t cap) const
{
	if (!cap)
		return false;
	out[0] = 0;
	const uint8_t* text;
	size_t n;
	if (!Find(tag, text, n))
		return false;
	const char* p = (const char*)text;
	const size_t key_n = strlen(key);
	SLine line, found = SLine();
	while (n) {
		if (!NextLine(p, n, line))
			return false;
		if (SameKey(line, key, key_n)) {
			if (found.key)
				return false;
			found = line;
		}
	}
	if (!found.key || found.value_n >= cap)
		return false;
	memcpy(out, found.value, found.value_n);
	out[found.value_n] = 0;
	return true;
}

SSha256 TakeDigest(const uint8_t prologue[64], const uint8_t* head, size_t n)
{
	static const uint8_t zero[kSignatureBytes] = {};
	// Without a signature tag the payload goes in as it is.
	size_t before = n, zeroed = 0;
	CByteReader r(head, n);
	uint16_t tag;
	const uint8_t* p;
	size_t length;
	while (NextTag(r, tag, p, length))
		if (tag == HT_SIGNATURE && length == kSignatureBytes) {
			before = (size_t)(p - head);
			zeroed = kSignatureBytes;
			break;
		}
	const size_t behind = before + zeroed;
	return PurposeHash("srdm1/take", SSpan{ prologue, 64 }, SSpan{ head, before }, SSpan{ zero, zeroed },
		SSpan{ head + behind, n - behind });
}

// ---------------------------------------------------------------------------------------------
// Digests of SEAL and END
// ---------------------------------------------------------------------------------------------

SSha256 SealDigest(const uint8_t take_id[16], const uint8_t payload[kSealSize])
{
	return PurposeHash("srdm1/seal", SSpan{ take_id, 16 }, SSpan{ payload, kSealSize - kSignatureBytes });
}

SSha256 EndDigest(const uint8_t take_id[16], const uint8_t payload[kEndSize])
{
	return PurposeHash("srdm1/end", SSpan{ take_id, 16 }, SSpan{ payload, kEndSize - kSignatureBytes });
}

}	// namespace srmd
