// The evidence encoder (SrmEncEvidence.h). Writer thread only, except the small helpers of the hooks.

#include "SrmEncEvidence.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace srmd {

namespace {

enum
{
	kBufSize = 256 << 10,		// the largest record body (E.2)
	kMaxCvars = 8192			// items of one CVARSNAP
};

const uint32_t kPositionLimit = 0x47C35000u;	// the bits of 100000.f (kMaxPosition)

bool PositionOk(uint32_t bits) { return (bits & 0x7FFFFFFFu) <= kPositionLimit; }

template <class T> bool Read(const void* p, uint32_t n, T& out)
{
	if (n < sizeof(T))
		return false;
	memcpy(&out, p, sizeof(T));
	return true;
}

// The strings behind a fact with k lengths. False: they leave the payload.
bool Strings(const void* p, uint32_t n, size_t fixed, const uint16_t* len, int k, const char** s)
{
	size_t at = fixed;
	for (int i = 0; i < k; ++i) {
		if (at > n || len[i] > n - at)
			return false;
		s[i] = (const char*)p + at;
		at += len[i];
	}
	return true;
}

size_t Bounded(const char* s, size_t cap)
{
	size_t n = 0;
	while (n < cap && s[n])
		++n;
	return n;
}

void CopyText(char* dst, size_t cap, const char* s, size_t n)
{
	if (n >= cap)
		n = cap - 1;
	memcpy(dst, s, n);
	dst[n] = 0;
}

uint8_t ClampU8(uint32_t v) { return (uint8_t)(v > 255 ? 255 : v); }
uint16_t ClampU16(uint32_t v) { return (uint16_t)(v > 65535 ? 65535 : v); }

const char kSecret[] = "***";

}	// namespace

// ---------------------------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------------------------

uint8_t DeviceResult(int32_t hresult)
{
	if (hresult == 0)
		return 0;
	if (hresult == 1)				// DI_BUFFEROVERFLOW (S_FALSE): normal when a frame was long (07 4.1)
		return 1;
	const uint32_t h = (uint32_t)hresult;
	if (h == 0x8007001Eu || h == 0x8007000Cu)	// DIERR_INPUTLOST, DIERR_NOTACQUIRED
		return 2;
	return 3;
}

void CameraQuat(const float right[3], const float top[3], const float direction[3], float q[4])
{
	const float m11 = right[0], m12 = right[1], m13 = right[2];
	const float m21 = top[0], m22 = top[1], m23 = top[2];
	const float m31 = direction[0], m32 = direction[1], m33 = direction[2];
	const float trace = m11 + m22 + m33;
	float s;
	// A basis of zeros (a camera that was never set) has no rotation.
	if (fabsf(m11) + fabsf(m12) + fabsf(m13) + fabsf(m21) + fabsf(m22) + fabsf(m23) + fabsf(m31) + fabsf(m32) + fabsf(m33) < 1e-6f)
		goto none;
	// The branch of the largest diagonal term keeps the square root away from zero; the signs are those of the
	// engine's Fquaternion::set, so the player's Fmatrix::rotation gives the same basis back.
	if (trace > 0.f) {
		s = sqrtf(trace + 1.f);
		q[3] = s * 0.5f;
		s = 0.5f / s;
		q[0] = (m32 - m23) * s;
		q[1] = (m13 - m31) * s;
		q[2] = (m21 - m12) * s;
	} else if (m11 >= m22 && m11 >= m33) {
		s = sqrtf(m11 - m22 - m33 + 1.f);
		if (!(s > 1e-6f))
			goto none;
		q[0] = s * 0.5f;
		s = 0.5f / s;
		q[3] = (m32 - m23) * s;
		q[1] = (m12 + m21) * s;
		q[2] = (m13 + m31) * s;
	} else if (m22 >= m33) {
		s = sqrtf(m22 - m11 - m33 + 1.f);
		if (!(s > 1e-6f))
			goto none;
		q[1] = s * 0.5f;
		s = 0.5f / s;
		q[3] = (m13 - m31) * s;
		q[0] = (m12 + m21) * s;
		q[2] = (m23 + m32) * s;
	} else {
		s = sqrtf(m33 - m11 - m22 + 1.f);
		if (!(s > 1e-6f))
			goto none;
		q[2] = s * 0.5f;
		s = 0.5f / s;
		q[3] = (m21 - m12) * s;
		q[0] = (m13 + m31) * s;
		q[1] = (m23 + m32) * s;
	}
	return;
none:
	q[0] = q[1] = q[2] = 0.f;
	q[3] = 1.f;
}

void ProjectionNearFar(const float proj[16], float& near_out, float& far_out)
{
	const float m33 = proj[10], m43 = proj[14];
	// A projection without depth gives values that are not finite; the encoder keeps its last ones instead.
	near_out = -m43 / m33;
	far_out = m43 / (1.f - m33);
}

uint32_t StatusHash(const char* s, size_t n)
{
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < n; ++i) {
		h ^= (uint8_t)s[i];
		h *= 16777619u;
	}
	return h;
}

CStatusTable::~CStatusTable()
{
	free(m_keys);
	free(m_values);
}

bool CStatusTable::Init(uint32_t size)
{
	free(m_keys);
	free(m_values);
	m_size = m_count = 0;
	if (!size || (size & (size - 1)))
		size = 4096;
	m_keys = (uint64_t*)calloc(size, sizeof(uint64_t));
	m_values = (uint32_t*)calloc(size, sizeof(uint32_t));
	if (!m_keys || !m_values) {
		free(m_keys);
		free(m_values);
		m_keys = nullptr;
		m_values = nullptr;
		return false;
	}
	m_size = size;
	return true;
}

void CStatusTable::Clear()
{
	if (m_keys)
		memset(m_keys, 0, m_size * sizeof(uint64_t));
	m_count = 0;
}

bool CStatusTable::Changed(uint64_t key, uint32_t hash)
{
	if (!m_size || !key)
		return true;
	uint32_t i = (uint32_t)((key ^ (key >> 17) ^ (key >> 33)) * 2654435761u) & (m_size - 1);
	for (uint32_t probe = 0; probe < m_size; ++probe, i = (i + 1) & (m_size - 1)) {
		if (m_keys[i] == key) {
			const bool changed = m_values[i] != hash;
			m_values[i] = hash;
			return changed;
		}
		if (!m_keys[i]) {
			// Below 7/8: a lookup always ends at a free slot.
			if ((uint64_t)(m_count + 1) * 8 > (uint64_t)m_size * 7)
				return true;
			m_keys[i] = key;
			m_values[i] = hash;
			++m_count;
			return true;
		}
	}
	return true;
}

bool HeadLine(char* buf, size_t cap, size_t& used, const char* key, const char* value)
{
	const size_t k = strlen(key);
	size_t v = value ? strlen(value) : 0;
	if (v > 255)
		v = 255;
	if (used > cap || k + v + 2 > cap - used)
		return false;
	char* p = buf + used;
	memcpy(p, key, k);
	p[k] = '=';
	for (size_t i = 0; i < v; ++i) {
		const uint8_t c = (uint8_t)value[i];
		p[k + 1 + i] = c < 32 ? ' ' : (char)c;
	}
	p[k + 1 + v] = '\n';
	used += k + v + 2;
	return true;
}

// ---------------------------------------------------------------------------------------------
// The encoder
// ---------------------------------------------------------------------------------------------

CEvidenceEncoder::CEvidenceEncoder()
{
	m_puppets = nullptr;
	m_buf = (uint8_t*)malloc(kBufSize);
	m_items = (SCvarItem*)malloc(sizeof(SCvarItem) * kMaxCvars);
	memset(m_misc_last, 0, sizeof(m_misc_last));
	m_hit_last = 0.f;
	m_replaced = 0;
	m_load_stage = 0;
	m_state_valid = false;
	memset(&m_state, 0, sizeof(m_state));
	CamDefaults();
	memset(m_slow_last, 0, sizeof(m_slow_last));
	memset(&m_actor_last, 0, sizeof(m_actor_last));
	memset(&m_pp_last, 0, sizeof(m_pp_last));
	m_have_base = m_have_pending = m_any_f = false;
	m_actor_valid = m_slow_valid = m_slow_due = m_cam_valid = m_pp_valid = false;
	m_cut = true;
}

CEvidenceEncoder::~CEvidenceEncoder()
{
	free(m_buf);
	free(m_items);
}

template <class T> bool CEvidenceEncoder::Emit(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type, const T& v)
{
	const size_t n = m_buf ? Encode(v, m_buf, kBufSize) : 0;
	if (!n) {
		Lost(out, block, t_us, type);
		return false;
	}
	// A record without a base can open a block too (SLOW, DELIVERED, LEVEL, LOOK, PP): the based records after it
	// are read from a zero base (E.6), so the base starts again here. FRAME has its ANCHOR for that.
	if (out.BlockStart(block)) {
		if (block == BT_ACTOR)
			memset(&m_actor_base, 0, sizeof(m_actor_base));
		else if (block == BT_INPUT)
			memset(&m_input_base, 0, sizeof(m_input_base));
		else if (block == BT_CAM)
			memset(&m_cam_base, 0, sizeof(m_cam_base));
	}
	return out.Put(block, t_us, type, m_buf, n);
}

void CEvidenceEncoder::Lost(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type)
{
	// The writer counts it into the GAP of this group.
	out.Put(block, t_us, type, nullptr, SIZE_MAX);
}

uint32_t CEvidenceEncoder::DictOrNone(CGroupOut& out, uint8_t kind, const char* s, size_t n)
{
	return n ? out.Dict(kind, s, n) : 0;
}

float CEvidenceEncoder::Finite(float v, float& last)
{
	if (BitsFinite(FloatBits(v))) {
		last = v;
		return v;
	}
	++m_replaced;
	return last;
}

void CEvidenceEncoder::TakeStart(CGroupOut&)
{
	memset(&m_frame_base, 0, sizeof(m_frame_base));
	m_have_base = m_have_pending = m_any_f = false;
	m_last_f_t = m_pending_t = 0;
	m_load_stage = 0;
	memset(&m_actor_base, 0, sizeof(m_actor_base));
	memset(&m_actor_last, 0, sizeof(m_actor_last));
	m_actor_valid = m_slow_valid = m_slow_due = false;
	memset(&m_slow, 0, sizeof(m_slow));
	memset(m_slow_last, 0, sizeof(m_slow_last));
	m_slow_section[0] = 0;
	memset(&m_cam_base, 0, sizeof(m_cam_base));
	CamDefaults();
	m_cam_valid = m_pp_valid = false;
	m_cut = true;
	memset(&m_input_base, 0, sizeof(m_input_base));
	memset(&m_state, 0, sizeof(m_state));
	m_state_valid = false;
	m_replaced = 0;
}

void CEvidenceEncoder::Epoch(uint32_t, CGroupOut&)
{
	// Object ids and the camera's continuity end with the epoch; the state tables are written again by Key.
	m_cut = true;
}

void CEvidenceEncoder::Key(uint64_t t_us, CGroupOut& out)
{
	// STATE has to be the first record of the EVT block of a key group: this encoder is the first one called.
	if (m_state_valid)
		State(t_us, out);
	if (m_pp_valid)
		Pp(t_us, out);
	// A key group may hold no rendered frame (window not active, a long load): the camera of the last one, flagged as
	// state and not as a sample (E.6a CAM). Not after a cut (a new epoch, a teleport): that camera is gone.
	if (m_cam_valid && !m_cut) {
		SCamRec v = m_cam_rec;
		v.flags = (uint8_t)((v.flags & CAF_PRECACHE) | CAF_CARRIED);
		if (PutCam(v, t_us, out))
			PutTurn(t_us, out);
	}
	m_slow_due = true;
}

void CEvidenceEncoder::Idle(uint64_t t_us, CGroupOut& out)
{
	if (m_replaced) {
		SEvtNote note;
		note.kind = NOTE_NOT_FINITE;
		note.count = m_replaced;
		m_replaced = 0;
		Emit(out, BT_EVT, t_us, EVT_NOTE, note);
	}
}

void CEvidenceEncoder::TakeEnd(CGroupOut& out)
{
	// The frames since the last F belong into the take.
	if (m_have_pending)
		PutFrame(m_pending, m_pending_t, out);
	Idle(out.Now(), out);
}

// ----- FRAME

void CEvidenceEncoder::PutFrame(const SFrameRec& r, uint64_t t_us, CGroupOut& out)
{
	// Without its ANCHOR the block would have no base: the F is lost instead.
	const bool anchored = !out.BlockStart(BT_FRAME) || Emit(out, BT_FRAME, t_us, FRAME_ANCHOR, m_frame_base);
	const size_t n = anchored && m_buf ? Encode(r, m_frame_base, m_buf, kBufSize) : 0;
	if (!n) {
		// The base stays at the F before, so the records after this one still decode.
		Lost(out, BT_FRAME, t_us, FRAME_F);
		return;
	}
	// A record the group refused is not in the file: the base stays, and the next F stands for these frames too.
	if (!out.Put(BT_FRAME, t_us, FRAME_F, m_buf, n))
		return;
	Advance(m_frame_base, r);
	m_last_f_t = t_us;
	m_any_f = true;
	m_have_pending = false;
	// A reader pairs a blend record with the dwTimeGlobal of the last F before it (E.6a): the world encoder gives the
	// age of a record written later than its sample (a key group) against this.
	out.FrameTimeGlobal(r.time_global);
}

void CEvidenceEncoder::Frame(const SFactFrame& f, uint64_t t_us, CGroupOut& out)
{
	SFrameRec r;
	r.qpc = f.qpc;
	r.flags = f.flags;
	r.time_global = f.time_global;
	r.ftime_delta = f.ftime_delta;
	r.measured = f.measured;
	r.time_delta = f.time_delta;
	r.frame = f.frame;
	r.steps = f.steps;
	if (!m_have_base) {
		// The base of the take was lost: this frame becomes the base and its F carries no differences.
		m_frame_base.qpc = f.qpc;
		m_frame_base.time_global = f.time_global;
		m_frame_base.frame = f.frame;
		m_frame_base.ftime_delta = f.ftime_delta;
		m_frame_base.steps = f.steps;
		m_have_base = true;
	}
	if (f.flags & FRF_LEVEL_READY) {
		// Every frame of a level has its own F; frames before it that an F did not stand for yet get theirs first.
		if (m_have_pending)
			PutFrame(m_pending, m_pending_t, out);
		PutFrame(r, t_us, out);
		return;
	}
	if (!m_any_f || t_us - m_last_f_t >= kFrameGapUs) {
		PutFrame(r, t_us, out);
		return;
	}
	m_pending = r;
	m_pending_t = t_us;
	m_have_pending = true;
}

// ----- ACTOR

void CEvidenceEncoder::Actor(const SFactActor& f, uint64_t t_us, CGroupOut& out)
{
	SActorRec v;
	for (int i = 0; i < kActorWords; ++i) {
		uint32_t w = f.word[i];
		const bool ok = i < AW_VELOCITY ? PositionOk(w) : i <= AW_PITCH ? BitsFinite(w) : true;
		if (ok)
			m_actor_last.word[i] = w;
		else {
			w = m_actor_last.word[i];
			++m_replaced;
		}
		v.word[i] = w;
	}
	if (out.BlockStart(BT_ACTOR))
		memset(&m_actor_base, 0, sizeof(m_actor_base));
	const size_t n = m_buf ? Encode(v, m_actor_base, m_buf, kBufSize) : 0;
	if (!n)
		Lost(out, BT_ACTOR, t_us, ACTOR_A);
	else if (out.Put(BT_ACTOR, t_us, ACTOR_A, m_buf, n))
		m_actor_base = v;		// only a record that is in the group is the base of the next
	m_actor_valid = true;
	if (m_slow_due && m_slow_valid) {
		m_slow_due = false;
		Slow(t_us, out);
	}
}

void CEvidenceEncoder::Slow(uint64_t t_us, CGroupOut& out)
{
	SActorSlow v = m_slow;
	v.active_item = DictOrNone(out, DK_SECTION, m_slow_section, strlen(m_slow_section));
	Emit(out, BT_ACTOR, t_us, ACTOR_SLOW, v);
}

// ----- CAM

// The values that stand before the first valid ones: inside the limits of E.12, so that a C is written at all.
void CEvidenceEncoder::CamDefaults()
{
	memset(m_cam_last, 0, sizeof(m_cam_last));
	m_cam_last[CW_FOV] = FloatBits(67.5f);
	m_cam_last[CW_ASPECT] = FloatBits(1.f);
	m_cam_last[CW_NEAR] = FloatBits(0.2f);
	m_cam_last[CW_FAR] = FloatBits(300.f);
	memset(&m_cam_rec, 0, sizeof(m_cam_rec));
	memset(&m_cam_turn, 0, sizeof(m_cam_turn));
}

void CEvidenceEncoder::Cam(const SFactCam& f, uint64_t t_us, CGroupOut& out)
{
	SCamRec v;
	memset(&v, 0, sizeof(v));
	float n, fr;
	ProjectionNearFar(f.proj, n, fr);
	// The main menu without a level: the device has no camera yet and its projection has no depth (m33 = 1, m43 = 0). There
	// is no near and far then, which is no bad value: the last ones stay and are not counted (E.9). Compared as bits,
	// because under /fp:fast a NaN may compare equal.
	const bool no_depth = FloatBits(f.proj[10]) == FloatBits(1.f) && !(FloatBits(f.proj[14]) & 0x7FFFFFFFu);
	const float values[kCamWords] = { f.position[0], f.position[1], f.position[2], f.fov, f.aspect, n, fr };
	// The limits that the player can live with (review format-freeze F7): fov 1 to 170, aspect 0.1 to 10, near 0.001 to
	// 10, far beyond near and at most 100 km. Outside, the last valid value stands and is counted (E.9).
	for (int i = 0; i < kCamWords; ++i) {
		const uint32_t w = FloatBits(values[i]);
		const float x = values[i];
		bool ok = BitsFinite(w);
		if (i < CW_FOV)
			ok = PositionOk(w);
		else if (i == CW_FOV)
			ok = ok && x >= kCamFovMin && x <= kCamFovMax;
		else if (i == CW_ASPECT)
			ok = ok && x >= kCamAspectMin && x <= kCamAspectMax;
		else if (i == CW_NEAR)
			ok = ok && x >= kCamNearMin && x <= kCamNearMax;
		else
			ok = ok && x > BitsFloat(m_cam_last[CW_NEAR]) && x <= kCamFarMax;
		if (ok)
			m_cam_last[i] = w;
		else if (!no_depth || i < CW_NEAR)
			++m_replaced;
		v.word[i] = m_cam_last[i];
	}
	float q[4];
	CameraQuat(f.right, f.top, f.direction, q);
	v.rotation = QuatPack(q, 20);
	v.flags = (uint8_t)((f.flags & CAF_PRECACHE) | (m_cut ? CAF_CUT : 0));
	m_cam_rec = v;
	m_cam_rec.flags = (uint8_t)(v.flags & CAF_PRECACHE);

	// The turn of a tool's view (E.6a CAM TURN). A value that is not finite or outside the limit is no turn, and is counted.
	const float turn[2] = { f.turn_drawn, f.turn_view };
	float angle[2];
	for (int i = 0; i < 2; ++i) {
		const bool ok = BitsFinite(FloatBits(turn[i])) && turn[i] >= -kCamTurnMax && turn[i] <= kCamTurnMax;
		angle[i] = ok ? turn[i] : 0.f;
		m_replaced += ok ? 0 : 1;
	}
	m_cam_turn.drawn = angle[0];
	m_cam_turn.view = angle[1];
	for (int i = 0; i < 3; ++i) {
		const float x = f.turn_hud[i];
		const bool ok = BitsFinite(FloatBits(x));
		const float units = ok ? x * 10000.f : 0.f;		// 0.1 mm
		m_cam_turn.hud[i] = (int16_t)(units >= 32767.f ? 32767 : units <= -32767.f ? -32767 : (int)(units < 0.f ? units - 0.5f : units + 0.5f));
		m_replaced += ok ? 0 : 1;
	}
	if (PutCam(v, t_us, out))
		PutTurn(t_us, out);
}

bool CEvidenceEncoder::PutCam(const SCamRec& v, uint64_t t_us, CGroupOut& out)
{
	if (out.BlockStart(BT_CAM))
		memset(&m_cam_base, 0, sizeof(m_cam_base));
	const size_t size = m_buf ? Encode(v, m_cam_base, m_buf, kBufSize) : 0;
	m_cam_valid = true;
	if (!size) {
		Lost(out, BT_CAM, t_us, CAM_C);
		return false;
	}
	if (!out.Put(BT_CAM, t_us, CAM_C, m_buf, size))
		return false;
	m_cam_base = v;		// only a record that is in the group is the base of the next
	if (!(v.flags & CAF_CARRIED))
		m_cut = false;	// a refused C did not carry the cut: the next one does
	return true;
}

// The TURN of the C just written, at its time; none when every value is 0. It has no base: a block that it opens starts the
// base of C again (Emit).
void CEvidenceEncoder::PutTurn(uint64_t t_us, CGroupOut& out)
{
	const SCamTurn& v = m_cam_turn;
	if (v.drawn != 0.f || v.view != 0.f || v.hud[0] || v.hud[1] || v.hud[2])
		Emit(out, BT_CAM, t_us, CAM_TURN, v);
}

void CEvidenceEncoder::Pp(uint64_t t_us, CGroupOut& out)
{
	// A PP that opens a CAM block starts the base of C again too (Emit does that).
	Emit(out, BT_CAM, t_us, CAM_PP, m_pp);
}

// ----- INPUT

void CEvidenceEncoder::Device(const SFactDevice& f, const SFactInputItem* items, uint64_t t_us, CGroupOut& out)
{
	SInputItem chunk[kMaxInputItems];
	uint32_t done = 0;
	do {
		const uint32_t count = f.count - done < (uint32_t)kMaxInputItems ? f.count - done : (uint32_t)kMaxInputItems;
		for (uint32_t i = 0; i < count; ++i) {
			SFactInputItem it;
			memcpy(&it, items + done + i, sizeof(it));
			chunk[i].offset = f.masked && f.device == 0 ? (uint32_t)kMaskedKey : it.offset;
			chunk[i].data = (int32_t)it.data;
			chunk[i].time_ms = it.time_ms;
			chunk[i].sequence = it.sequence;
		}
		SInputDevice d;
		d.device = (uint8_t)(f.device ? 1 : 0);
		d.result = DeviceResult(f.hresult);
		d.count = count;
		d.items = chunk;
		if (out.BlockStart(BT_INPUT))
			memset(&m_input_base, 0, sizeof(m_input_base));
		const size_t n = m_buf ? Encode(d, m_input_base, m_buf, kBufSize) : 0;
		if (!n)
			Lost(out, BT_INPUT, t_us, INPUT_DEVICE);
		else if (out.Put(BT_INPUT, t_us, INPUT_DEVICE, m_buf, n))
			Advance(m_input_base, d);		// only a record that is in the group is the base of the next
		done += count;
	} while (done < f.count);
}

// ----- EVT

void CEvidenceEncoder::Timer(STimerFacts& tf, const SFactTimer& f, CGroupOut& out)
{
	tf.state = (uint8_t)(f.state & 0x0F);
	tf.start_reason = ClampU8(f.start_reason);
	tf.rta_ticks = f.rta_ticks;
	tf.igt_ticks = f.igt_ticks;
	tf.map_ticks = f.map_ticks;
	tf.zero_qpc = f.zero_qpc;
	tf.split_index = f.split_index < -1 ? -1 : f.split_index;
	tf.split_count = f.split_count;
	tf.stutter_ms = f.stutter_ms;
	tf.split_name = DictOrNone(out, DK_TEXT, f.split_name, Bounded(f.split_name, sizeof(f.split_name)));
}

void CEvidenceEncoder::State(uint64_t t_us, CGroupOut& out)
{
	SEvtState v;
	memset(&v, 0, sizeof(v));
	v.flags = (uint8_t)m_state.flags;
	Timer(v.tf, m_state.tf, out);
	v.time_factor = Finite(m_state.time_factor, m_misc_last[0]);
	v.features = m_state.features;
	v.level = DictOrNone(out, DK_LEVEL, m_state.level, strlen(m_state.level));
	v.save = DictOrNone(out, DK_SAVE, m_state.save, strlen(m_state.save));
	v.load_stage = ClampU8(m_state.load_stage);
	v.load_title = DictOrNone(out, DK_TEXT, m_state.title, strlen(m_state.title));
	Emit(out, BT_EVT, t_us, EVT_STATE, v);
}

void CEvidenceEncoder::CvarSnap(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SFactCvarSnap f;
	if (!Read(p, n, f) || !m_items) {
		Lost(out, BT_EVT, t_us, EVT_CVARSNAP);
		return;
	}
	uint32_t count = 0;
	size_t at = sizeof(f);
	for (uint32_t i = 0; i < f.count && count < (uint32_t)kMaxCvars; ++i) {
		uint16_t len[2];
		if (at > n || n - at < sizeof(len))
			break;
		memcpy(len, p + at, sizeof(len));
		const char* s[2];
		if (!Strings(p, n, at + sizeof(len), len, 2, s))
			break;
		at += sizeof(len) + len[0] + len[1];
		SCvarItem item;
		item.name = DictOrNone(out, DK_COMMAND, s[0], len[0]);
		if (!item.name)
			continue;			// counted by the dictionary (NOTE 6)
		const bool secret = SecretCommand(s[0], len[0]);
		item.status = secret ? out.Dict(DK_TEXT, kSecret, 3) : out.Dict(DK_TEXT, s[1], len[1]);
		if (!item.status)
			continue;
		m_items[count++] = item;
	}
	SEvtCvarSnap v;
	v.reason = ClampU8(f.reason);
	v.count = count;
	v.items = m_items;
	const size_t size = m_buf ? Encode(v, m_buf, kBufSize) : 0;
	if (!size)
		Lost(out, BT_EVT, t_us, EVT_CVARSNAP);
	else
		out.Put(BT_EVT, t_us, EVT_CVARSNAP, m_buf, size);
}

// ----- Facts

void CEvidenceEncoder::Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out)
{
	const uint8_t* const bytes = (const uint8_t*)p;
	switch (ring_type) {
	case EF_FRAME_BASE: {
		SFactFrame f;
		if (!Read(p, n, f))
			return;
		m_frame_base.qpc = f.qpc;
		m_frame_base.time_global = f.time_global;
		m_frame_base.frame = f.frame;
		m_frame_base.ftime_delta = f.ftime_delta;
		m_frame_base.steps = f.steps;
		m_have_base = true;
		return;
	}
	case EF_FRAME: {
		SFactFrame f;
		if (Read(p, n, f))
			Frame(f, t_us, out);
		else
			Lost(out, BT_FRAME, t_us, FRAME_F);
		return;
	}
	case EF_LOADSTEP: {
		SFactU32 f;
		if (!Read(p, n, f))
			return;
		m_state.load_stage = f.value;
		m_state.flags |= STF_LOADING;
		// A menu F that is held goes before the load; behind the LOADSTEP the writer would move it to its time.
		if (m_have_pending)
			PutFrame(m_pending, m_pending_t, out);
		// Without its ANCHOR the LOADSTEP would open a block that has no base for the F after it: it is lost too.
		if (out.BlockStart(BT_FRAME) && !Emit(out, BT_FRAME, t_us, FRAME_ANCHOR, m_frame_base)) {
			Lost(out, BT_FRAME, t_us, FRAME_LOADSTEP);
			return;
		}
		SFrameLoadStep v;
		v.stage = ClampU8(f.value);
		Emit(out, BT_FRAME, t_us, FRAME_LOADSTEP, v);
		return;
	}
	case EF_ACTOR: {
		SFactActor f;
		if (Read(p, n, f))
			Actor(f, t_us, out);
		return;
	}
	case EF_ACTOR_SLOW: {
		SFactActorSlow f;
		const char* s[1];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 1, s))
			return;
		SActorSlow v;
		memset(&v, 0, sizeof(v));
		const float in[8] = { f.health, f.power, f.radiation, f.psy, f.bleeding, f.satiety, f.armour, f.weight };
		float o[8];
		for (int i = 0; i < 8; ++i)
			o[i] = Finite(in[i], m_slow_last[i]);
		v.health = o[0];
		v.power = o[1];
		v.radiation = o[2];
		v.psy = o[3];
		v.bleeding = o[4];
		v.satiety = o[5];
		v.armour = o[6];
		v.weight = o[7];
		v.slot = ClampU8(f.slot);
		v.ammo_magazine = ClampU16(f.ammo_magazine);
		v.ammo_total = ClampU16(f.ammo_total);
		v.fire_mode = ClampU8(f.fire_mode);
		v.zoom = ClampU8(f.zoom);
		v.items = ClampU16(f.items);
		v.money = f.money;
		v.dialog = ClampU8(f.dialog);
		char section[kMaxStrBytes + 1];
		CopyText(section, sizeof(section), s[0], f.len[0]);
		const bool changed = !m_slow_valid || memcmp(&v, &m_slow, sizeof(v)) || strcmp(section, m_slow_section);
		m_slow = v;
		memcpy(m_slow_section, section, sizeof(section));
		m_slow_valid = true;
		// In a key group SLOW follows the first A (E.6a); until that A comes the newest values wait for it.
		if (m_slow_due || !m_actor_valid) {
			m_slow_due = true;
			return;
		}
		if (changed)
			Slow(t_us, out);
		return;
	}
	case EF_CAM: {
		SFactCam f;
		if (Read(p, n, f))
			Cam(f, t_us, out);
		return;
	}
	case EF_PP: {
		SFactPp f;
		if (!Read(p, n, f))
			return;
		SCamPp v;
		for (int i = 0; i < 16; ++i)
			v.value[i] = Finite(f.value[i], m_pp_last.value[i]);
		if (m_pp_valid && !memcmp(&v, &m_pp, sizeof(v)))
			return;
		m_pp = v;
		m_pp_valid = true;
		Pp(t_us, out);
		return;
	}
	case EF_DEVICE: {
		SFactDevice f;
		if (!Read(p, n, f) || f.count > (n - sizeof(f)) / sizeof(SFactInputItem)) {
			Lost(out, BT_INPUT, t_us, INPUT_DEVICE);
			return;
		}
		Device(f, (const SFactInputItem*)(bytes + sizeof(f)), t_us, out);
		return;
	}
	case EF_DELIVERED: {
		SFactDelivered f;
		if (!Read(p, n, f))
			return;
		SInputDelivered v;
		v.kind = ClampU8(f.kind);
		const bool key = f.kind <= 2;
		v.key = f.masked && key ? (uint32_t)kMaskedKey : (uint32_t)f.key;
		v.dx = f.dx;
		v.dy = f.dy;
		Emit(out, BT_INPUT, t_us, INPUT_DELIVERED, v);
		return;
	}
	case EF_LEVEL_INPUT: {
		SFactLevelInput f;
		if (!Read(p, n, f))
			return;
		SInputLevel v;
		v.kind = ClampU8(f.kind);
		v.dik = (uint32_t)f.dik;
		v.action = (uint32_t)f.action;
		v.dx = f.dx;
		v.dy = f.dy;
		Emit(out, BT_INPUT, t_us, INPUT_LEVEL, v);
		return;
	}
	case EF_LOOK: {
		SFactLook f;
		if (!Read(p, n, f))
			return;
		SInputLook v;
		v.dx = f.dx;
		v.dy = f.dy;
		v.scale_x = Finite(f.scale_x, m_misc_last[1]);
		v.scale_y = Finite(f.scale_y, m_misc_last[2]);
		v.yaw0 = Finite(f.yaw0, m_misc_last[3]);
		v.pitch0 = Finite(f.pitch0, m_misc_last[4]);
		v.yaw1 = Finite(f.yaw1, m_misc_last[5]);
		v.pitch1 = Finite(f.pitch1, m_misc_last[6]);
		Emit(out, BT_INPUT, t_us, INPUT_LOOK, v);
		return;
	}
	case EF_STATE: {
		SFactState f;
		const char* s[3];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 3, s)) {
			Lost(out, BT_EVT, t_us, EVT_STATE);
			return;
		}
		m_state.flags = f.flags;
		m_state.load_stage = f.load_stage;
		m_state.time_factor = f.time_factor;
		m_state.features = f.features;
		m_state.tf = f.tf;
		CopyText(m_state.level, sizeof(m_state.level), s[0], f.len[0]);
		CopyText(m_state.save, sizeof(m_state.save), s[1], f.len[1]);
		CopyText(m_state.title, sizeof(m_state.title), s[2], f.len[2]);
		m_state_valid = true;
		State(t_us, out);
		return;
	}
	case EF_CVARSNAP:
		CvarSnap(bytes, n, t_us, out);
		return;
	case EF_CVAR: {
		SFactStrings2 f;
		const char* s[2];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 2, s))
			return;
		SEvtCvar v;
		v.name = DictOrNone(out, DK_COMMAND, s[0], f.len[0]);
		v.status = SecretCommand(s[0], f.len[0]) ? out.Dict(DK_TEXT, kSecret, 3) : out.Dict(DK_TEXT, s[1], f.len[1]);
		if (!v.name || !v.status)
			Lost(out, BT_EVT, t_us, EVT_CVAR);
		else
			Emit(out, BT_EVT, t_us, EVT_CVAR, v);
		return;
	}
	case EF_CMD: {
		SFactCmd f;
		const char* s[2];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 2, s))
			return;
		SEvtCmd v;
		v.name = DictOrNone(out, DK_COMMAND, s[0], f.len[0]);
		v.args = 0;
		if (f.len[1]) {
			char args[2048];
			v.args = out.Dict(DK_TEXT, args, TreatArguments(s[0], f.len[0], s[1], f.len[1], args, sizeof(args)));
		}
		v.enabled = f.enabled != 0;
		v.depth = ClampU8(f.depth);
		v.origin = (uint8_t)(f.origin > 4 ? 4 : f.origin);
		if (!v.name)
			Lost(out, BT_EVT, t_us, EVT_CMD);
		else
			Emit(out, BT_EVT, t_us, EVT_CMD, v);
		return;
	}
	case EF_KERNEL: {
		SFactKernel f;
		const char* s[2];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 2, s))
			return;
		SEvtKernel v;
		v.kind = (uint8_t)(f.kind > KERNEL_DISCONNECT ? KERNEL_QUIT : f.kind);
		char server[2048], client[2048];
		v.a = DictOrNone(out, DK_TEXT, server, TreatServer(s[0], f.len[0], server, sizeof(server)));
		v.b = DictOrNone(out, DK_TEXT, client, TreatClient(s[1], f.len[1], client, sizeof(client)));
		// The frames before a level starts to load belong before it.
		if (v.kind == KERNEL_START && m_have_pending)
			PutFrame(m_pending, m_pending_t, out);
		Emit(out, BT_EVT, t_us, EVT_KERNEL, v);
		// The mirror holds the loading state before the Key of the new epoch (the main thread calls WriterEpoch
		// after this fact).
		if (v.kind == KERNEL_START) {
			m_state.flags = (m_state.flags | STF_LOADING) & ~(uint32_t)STF_LEVEL_READY;
			m_state.level[0] = 0;
			m_state.title[0] = 0;
			m_state.load_stage = 0;
			m_cut = true;
		} else if (v.kind == KERNEL_DISCONNECT) {
			m_state.flags &= ~(uint32_t)(STF_LEVEL_READY | STF_LOADING);
			m_state.level[0] = 0;
			m_cut = true;
		}
		return;
	}
	case EF_LOADTITLE:
	case EF_QUICKLOAD:
	case EF_SAVE_LOAD:
	case EF_SHOT:
	case EF_USE:
	case EF_LEVEL: {
		SFactStrings1 f;
		const char* s[1];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 1, s))
			return;
		switch (ring_type) {
		case EF_LOADTITLE: {
			SEvtLoadTitle v;
			v.text = out.Dict(DK_TEXT, s[0], f.len[0]);
			CopyText(m_state.title, sizeof(m_state.title), s[0], f.len[0]);
			if (v.text)
				Emit(out, BT_EVT, t_us, EVT_LOADTITLE, v);
			else
				Lost(out, BT_EVT, t_us, EVT_LOADTITLE);
			break;
		}
		case EF_QUICKLOAD:
		case EF_SAVE_LOAD: {
			const uint32_t save = DictOrNone(out, DK_SAVE, s[0], f.len[0]);
			CopyText(m_state.save, sizeof(m_state.save), s[0], f.len[0]);
			const uint8_t type = ring_type == EF_QUICKLOAD ? EVT_QUICKLOAD : EVT_SAVE_LOAD;
			if (ring_type == EF_QUICKLOAD)
				m_cut = true;
			if (!save)
				Lost(out, BT_EVT, t_us, type);
			else if (type == EVT_QUICKLOAD) {
				SEvtQuickLoad v;
				v.save = save;
				Emit(out, BT_EVT, t_us, type, v);
			} else {
				SEvtSaveLoad v;
				v.save = save;
				v.open_ref = 0;		// the save hook does not know the ledger's reference yet
				Emit(out, BT_EVT, t_us, type, v);
			}
			break;
		}
		case EF_SHOT:
		case EF_USE: {
			const uint32_t section = DictOrNone(out, DK_SECTION, s[0], f.len[0]);
			const uint8_t type = ring_type == EF_SHOT ? EVT_SHOT : EVT_USE;
			if (!section)
				Lost(out, BT_EVT, t_us, type);
			else if (type == EVT_SHOT) {
				SEvtShot v;
				v.section = section;
				Emit(out, BT_EVT, t_us, type, v);
			} else {
				SEvtUse v;
				v.section = section;
				Emit(out, BT_EVT, t_us, type, v);
			}
			break;
		}
		default: {		// EF_LEVEL
			SEvtLevel v;
			v.level = DictOrNone(out, DK_LEVEL, s[0], f.len[0]);
			CopyText(m_state.level, sizeof(m_state.level), s[0], f.len[0]);
			m_state.flags = (m_state.flags | STF_LEVEL_READY) & ~(uint32_t)STF_LOADING;
			if (v.level)
				Emit(out, BT_EVT, t_us, EVT_LEVEL, v);
			else
				Lost(out, BT_EVT, t_us, EVT_LEVEL);
			break;
		}
		}
		return;
	}
	case EF_MENU:
	case EF_FOCUS:
	case EF_RANDOM: {
		SFactU32 f;
		if (!Read(p, n, f))
			return;
		if (ring_type == EF_MENU) {
			SEvtMenu v;
			v.on = f.value != 0;
			m_state.flags = v.on ? m_state.flags | STF_MENU : m_state.flags & ~(uint32_t)STF_MENU;
			Emit(out, BT_EVT, t_us, EVT_MENU, v);
		} else if (ring_type == EF_FOCUS) {
			SEvtFocus v;
			v.active = f.value != 0;
			m_state.flags = v.active ? m_state.flags | STF_ACTIVE : m_state.flags & ~(uint32_t)STF_ACTIVE;
			Emit(out, BT_EVT, t_us, EVT_FOCUS, v);
		} else {
			SEvtRandom v;
			v.word = f.value;
			Emit(out, BT_EVT, t_us, EVT_RANDOM, v);
		}
		return;
	}
	case EF_PAUSE: {
		SFactPause f;
		const char* s[1];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 1, s))
			return;
		SEvtPause v;
		v.on = f.on != 0;
		v.timer = f.timer != 0;
		v.sound = f.sound != 0;
		v.reason = DictOrNone(out, DK_TEXT, s[0], f.len[0]);
		// The bit says what Device.Paused() says; a PAUSE of the sound alone leaves the timer as it is (E.6a).
		if (v.timer)
			m_state.flags = v.on ? m_state.flags | STF_PAUSED : m_state.flags & ~(uint32_t)STF_PAUSED;
		Emit(out, BT_EVT, t_us, EVT_PAUSE, v);
		return;
	}
	case EF_VIDMODE: {
		SFactVidMode f;
		if (!Read(p, n, f))
			return;
		SEvtVidMode v;
		v.width = ClampU16(f.width);
		v.height = ClampU16(f.height);
		v.fullscreen = f.fullscreen != 0;
		v.renderer = (uint8_t)(f.renderer == 2 ? 2 : 1);
		v.gamma = Finite(f.gamma, m_misc_last[7]);
		v.brightness = Finite(f.brightness, m_misc_last[8]);
		v.contrast = Finite(f.contrast, m_misc_last[9]);
		Emit(out, BT_EVT, t_us, EVT_VIDMODE, v);
		return;
	}
	case EF_SEQUENCE: {
		SFactSequence f;
		const char* s[1];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 1, s))
			return;
		SEvtSequence v;
		v.start = f.start != 0;
		v.name = DictOrNone(out, DK_NAME, s[0], f.len[0]);
		m_state.flags = v.start ? m_state.flags | STF_SEQUENCE : m_state.flags & ~(uint32_t)STF_SEQUENCE;
		if (v.name)
			Emit(out, BT_EVT, t_us, EVT_SEQUENCE, v);
		else
			Lost(out, BT_EVT, t_us, EVT_SEQUENCE);
		return;
	}
	case EF_TIMER: {
		SFactTimerEvent f;
		if (!Read(p, n, f))
			return;
		SEvtTimer v;
		v.kind = ClampU8(f.kind);
		Timer(v.tf, f.tf, out);
		// A reset record holds the facts from before the reset (D.5); the mirror follows the next EF_TIMER_MIRROR.
		m_state.tf = f.tf;
		Emit(out, BT_EVT, t_us, EVT_TIMER, v);
		return;
	}
	case EF_TIMER_MIRROR: {
		SFactTimer f;
		if (Read(p, n, f))
			m_state.tf = f;
		return;
	}
	case EF_TELEPORT: {
		SFactFloat3 f;
		if (!Read(p, n, f))
			return;
		SEvtTeleport v;
		for (int i = 0; i < 3; ++i) {
			const uint32_t w = FloatBits(f.value[i]);
			if (PositionOk(w))
				m_misc_last[10 + i] = f.value[i];
			else
				++m_replaced;
			v.position[i] = m_misc_last[10 + i];
		}
		m_cut = true;
		if (m_puppets)
			m_puppets->Cut();
		Emit(out, BT_EVT, t_us, EVT_TELEPORT, v);
		return;
	}
	case EF_TIMEFACTOR: {
		SFactFloat f;
		if (!Read(p, n, f))
			return;
		SEvtTimeFactor v;
		v.factor = Finite(f.value, m_misc_last[13]);
		m_state.time_factor = v.factor;
		Emit(out, BT_EVT, t_us, EVT_TIMEFACTOR, v);
		return;
	}
	case EF_HIT: {
		SFactHit f;
		if (!Read(p, n, f))
			return;
		SEvtHit v;
		v.power = Finite(f.power, m_hit_last);
		v.hit_type = ClampU8(f.hit_type);
		v.attacker = m_puppets ? m_puppets->PuppetOf(m_puppets->KeyOf(f.attacker)) : 0;
		Emit(out, BT_EVT, t_us, EVT_HIT, v);
		return;
	}
	case EF_DEATH:
		// The body is empty.
		out.Put(BT_EVT, t_us, EVT_DEATH, m_buf, 0);
		return;
	case EF_ITEM: {
		SFactItem f;
		const char* s[1];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 1, s))
			return;
		SEvtItem v;
		v.op = (uint8_t)(f.op ? 1 : 0);
		v.section = DictOrNone(out, DK_SECTION, s[0], f.len[0]);
		if (v.section)
			Emit(out, BT_EVT, t_us, EVT_ITEM, v);
		else
			Lost(out, BT_EVT, t_us, EVT_ITEM);
		return;
	}
	case EF_FEATURE: {
		SFactFeature f;
		const char* s[1];
		if (!Read(p, n, f) || !Strings(p, n, sizeof(f), f.len, 1, s) || f.bit > 63)
			return;
		SEvtFeature v;
		v.bit = (uint8_t)f.bit;
		v.flags = ClampU8(f.flags);
		v.detail = DictOrNone(out, DK_TEXT, s[0], f.len[0]);
		m_state.features |= 1ull << f.bit;
		Emit(out, BT_EVT, t_us, EVT_FEATURE, v);
		return;
	}
	default:
		return;
	}
}

}	// namespace srmd
