// See SrmRecordsWorld.h. As in SrmRecords.cpp every record is described once, by a function Fields that both directions
// run through: CPut writes the fields, CGet reads them, and both apply the same range checks.

#include "SrmRecordsWorld.h"
#include <stdlib.h>

namespace srmd {

namespace {

const uint32_t kPositionBits = 0x47C35000u;		// 100000.f, kMaxPosition
const int32_t kPositionMm = kMaxPosition * 1000;
const int32_t kPixelUnits = 16;					// per pixel
const int32_t kTexelUnits = 4096;				// per width or height of the texture
const uint32_t kMaxText = 127;

bool PositionOk(float v) { return (FloatBits(v) & 0x7FFFFFFFu) <= kPositionBits; }

// Rounded to 1 / unit, half away from zero, and limited. False: not finite.
bool Fixed(float v, int32_t unit, int32_t low, int32_t high, int32_t& out)
{
	out = 0;
	if (!BitsFinite(FloatBits(v)))
		return false;
	const float f = v * (float)unit;			// may overflow to infinity, which the limits catch
	if (f >= (float)high)
		out = high;
	else if (f <= (float)low)
		out = low;
	else
		out = (int32_t)(f < 0.f ? f - 0.5f : f + 0.5f);
	return true;
}

class CPut
{
public:
	template <class T> struct Of { typedef const T Type; };

	CPut(uint8_t* out, size_t cap) : m_w(out, cap), m_ok(true) {}

	void U8(const uint8_t& v, uint32_t low = 0, uint32_t high = 255) { Check(v >= low && v <= high); m_w.U8(v); }
	void Bool(const bool& v) { m_w.U8(v ? 1 : 0); }
	void U16(const uint16_t& v, uint32_t high = 65535) { Check(v <= high); m_w.U16(v); }
	void U32(const uint32_t& v) { m_w.U32(v); }
	void U64(const uint64_t& v) { m_w.U64(v); }
	void I16(const int16_t& v) { m_w.I16(v); }
	void F32(const float& v) { Check(BitsFinite(FloatBits(v))); m_w.F32(v); }
	void Vu64(const uint64_t& v) { m_w.Vu(v); }
	void Vu(const uint32_t& v, uint32_t low = 0, uint32_t high = 0xFFFFFFFFu) { Check(v >= low && v <= high); m_w.Vu(v); }
	void Vs(const int32_t& v) { m_w.Vs(v); }
	void Pixel(const float& v)
	{
		int32_t i;
		Check(Fixed(v, kPixelUnits, -kMax2DCoordinate * kPixelUnits, kMax2DCoordinate * kPixelUnits, i));
		m_w.Vs(i);
	}
	void Texel(const float& v)
	{
		int32_t i;
		Check(Fixed(v, kTexelUnits, -32768, 32767, i));
		m_w.I16((int16_t)i);
	}
	void Edge(const int32_t& v)
	{
		m_w.Vs(v < -kMax2DCoordinate ? -kMax2DCoordinate : v > kMax2DCoordinate ? kMax2DCoordinate : v);
	}
	void Q62(const uint64_t& v) { Check(v >> 62 == 0); m_w.U64(v); }
	void Q47(const uint64_t& v) { Check(v >> 47 == 0); m_w.U32((uint32_t)v); m_w.U16((uint16_t)(v >> 32)); }
	void Text(const char (&text)[kMaxText + 1])
	{
		const void* end = memchr(text, 0, sizeof(text));
		Check(end != nullptr);
		if (end)
			m_w.Str(text, (size_t)((const char*)end - text));
	}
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
	void U16(uint16_t& v, uint32_t high = 65535) { v = m_r.U16(); Check(v <= high); }
	void U32(uint32_t& v) { v = m_r.U32(); }
	void U64(uint64_t& v) { v = m_r.U64(); }
	void I16(int16_t& v) { v = m_r.I16(); }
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
	void Pixel(float& v)
	{
		int32_t i;
		Limited(i, kMax2DCoordinate * kPixelUnits);
		v = (float)i / (float)kPixelUnits;
	}
	void Texel(float& v) { v = (float)m_r.I16() / (float)kTexelUnits; }
	void Edge(int32_t& v) { Limited(v, kMax2DCoordinate); }
	void Q62(uint64_t& v) { v = m_r.U64(); Check(v >> 62 == 0); }
	void Q47(uint64_t& v)
	{
		v = m_r.U32();
		v |= (uint64_t)m_r.U16() << 32;
		Check(v >> 47 == 0);
	}
	void Text(char (&text)[kMaxText + 1])
	{
		const char* s;
		size_t n;
		if (!m_r.Str(s, n, kMaxText))
			return;
		Check(!memchr(s, 0, n));				// it would end the text early in memory
		memcpy(text, s, n);
		text[n] = 0;
	}
	void Check(bool ok) { if (!ok) m_ok = false; }
	bool Done() const { return m_ok && m_r.Ok(); }
	size_t Left() const { return m_r.Left(); }

private:
	void Limited(int32_t& v, int32_t limit)
	{
		const int64_t s = m_r.Vs();
		Check(s >= -limit && s <= limit);
		v = (int32_t)s;
	}

	CByteReader m_r;
	bool m_ok;
};

#define FIELDS(T) template <class A> void Fields(A& a, typename A::template Of<T>::Type& v)

// A dictionary id, one that may be 0, and the running id of an object.
template <class A, class V> void Dict(A& a, V& v) { a.Vu(v, 1, kMaxDictId); }
template <class A, class V> void DictOrNone(A& a, V& v) { a.Vu(v, 0, kMaxDictId); }
template <class A, class V> void Id(A& a, V& v) { a.Vu(v, 1); }

// A float between two limits. F32 has refused what is not finite.
template <class A, class V> void Range(A& a, V& v, float low, float high)
{
	a.F32(v);
	a.Check(v >= low && v <= high);
}

// Sound values that a mixer multiplies with or divides by (E.12).
template <class A, class V> void Volume(A& a, V& v) { Range(a, v, 0.f, 16.f); }
template <class A, class V> void Frequency(A& a, V& v) { Range(a, v, 0.01f, 100.f); }

template <class A, class V, int N> void Floats(A& a, V (&v)[N])
{
	for (int i = 0; i < N; ++i)
		a.F32(v[i]);
}

// Three coordinates, or the twelve elements of a matrix.
template <class A, class V, int N> void Positions(A& a, V (&v)[N])
{
	for (int i = 0; i < N; ++i) {
		a.F32(v[i]);
		a.Check(PositionOk(v[i]));
	}
}

// --- items of lists -------------------------------------------------------------------------

enum { kGlyphBytes = 6, kBlendBytes = 38, kClockBytes = 8, kSpinBytes = 8, kBoneBytes = 11 };

FIELDS(SFontGlyph) { a.U16(v.u0); a.U16(v.v0); a.U16(v.w); }

FIELDS(SBlendState)
{
	a.U8(v.slot, 0, kMaxBlends - 1);
	a.U32(v.motion);
	a.U8(v.kind, BLK_CYCLE, BLK_FX);
	a.U16(v.bone_or_part, v.kind == BLK_FX ? kMaxBones - 1 : kMaxParts - 1);
	a.U8(v.state, BLC_FIXED, BLC_FALLOFF);
	a.U8(v.flags);
	const float most = v.kind == BLK_FX ? (float)kMaxFxPower : 1.001f;
	Range(a, v.amount, 0.f, most);
	Range(a, v.power, 0.f, most);
	Range(a, v.accrue, 0.f, 1000.f);
	Range(a, v.falloff, 0.f, 1000.f);
	// The engine never wraps the clock of a looped motion (it takes the key modulo the length), so the clock of a
	// puppet that stands in one loop grows past the length of any motion.
	Range(a, v.time_current, 0.f, 1000000.f);
	Range(a, v.time_total, 0.f, 3600.f);
	Range(a, v.speed, -16.f, 16.f);
}

// The record does not say what kind the blend has.
FIELDS(SBlendClock) { Range(a, v.time_current, 0.f, 1000000.f); Range(a, v.amount, 0.f, (float)kMaxFxPower); }
FIELDS(SSpin) { a.U8(v.bone, 0, kMaxBones - 1); a.U8(v.side, 0, 1); a.Q47(v.turn); }

FIELDS(SBonePose)
{
	a.U8(v.bone, 0, kMaxBones - 1);
	a.U32(v.rotation);
	for (int i = 0; i < 3; ++i)
		a.I16(v.position[i]);
}

FIELDS(SUi2dRun) { a.U8(v.group, 0, kMax2DGroups - 1); a.Vu(v.count, 0, kMax2DCommands); }

// What one item does not show by itself.
template <class T> struct SListCheck { bool Add(const T&) { return true; } };

template <> struct SListCheck<SBlendState>
{
	uint64_t slots;
	uint32_t cycles[kMaxParts];
	uint32_t fx;

	SListCheck() : slots(0), cycles(), fx(0) {}
	bool Add(const SBlendState& b)				// an item that passed its own checks
	{
		const uint64_t bit = 1ull << b.slot;
		const bool twice = (slots & bit) != 0;
		slots |= bit;
		return !twice && ++(b.kind == BLK_FX ? fx : cycles[b.bone_or_part]) <= kMaxPartBlends;
	}
};

template <> struct SListCheck<SUi2dRun>
{
	uint32_t total;

	SListCheck() : total(0) {}
	bool Add(const SUi2dRun& r) { return (total += r.count) <= kMax2DCommands; }
};

// The items of a list whose count has been read or written.
template <class T> bool Items(CPut& a, uint32_t count, const T* items)
{
	SListCheck<T> list;
	for (uint32_t i = 0; i < count && a.Done(); ++i) {
		Fields(a, items[i]);
		if (a.Done())
			a.Check(list.Add(items[i]));
	}
	return a.Done() != 0;
}

template <class T> bool Items(CGet& a, uint32_t count, SListCheck<T>& list)
{
	for (uint32_t i = 0; i < count && a.Done(); ++i) {
		T item = T();
		Fields(a, item);
		if (a.Done())
			a.Check(list.Add(item));
	}
	return a.Done();
}

// The list that ends a record, with items of one size. 'items' is where it begins.
template <class T> bool LastItems(CGet& a, const uint8_t* in, size_t n, uint32_t count, const uint8_t*& items)
{
	if (!a.Done())
		return false;
	items = in + (n - a.Left());
	SListCheck<T> list;
	return Items<T>(a, count, list);
}

template <class T, class V> bool FixedItem(const V& v, uint32_t i, size_t size, T& out)
{
	out = T();
	if (i >= v.count)
		return false;
	CGet a(v.items + i * size, size);
	Fields(a, out);
	return true;
}

// --- DICT, CAM ------------------------------------------------------------------------------

// One description for the structure to write and for the view.
template <class A, class V> void FontFields(A& a, V& v)
{
	Dict(a, v.font);
	Dict(a, v.texture);
	a.U16(v.texture_width);
	a.U16(v.texture_height);
	a.F32(v.line_height);
	a.F32(v.interval_x);
	a.F32(v.interval_y);
	a.U16(v.count, kMaxGlyphs);
}

template <class A, class V> void BlendListFields(A& a, V& v)
{
	a.Vs(v.age_ms);
	a.U8(v.flags);
	a.U8(v.count, 0, kMaxBlends);
}

template <class A, class V> void TickFields(A& a, V& v)
{
	a.Vs(v.age_ms);
	a.U8(v.flags);
	if (v.flags & BLL_CLOCKS)
		a.U8(v.count, 0, kMaxBlends);
	else
		a.Check(v.count == 0);
}

FIELDS(SCamPp) { Floats(a, v.value); }

FIELDS(SCamHudSet)
{
	a.U8(v.flags);
	DictOrNone(a, v.section);
	DictOrNone(a, v.visual);
	a.U64(v.bone_mask);
	Range(a, v.hud_fov, 0.05f, 2.f);
}

FIELDS(SCamHudX)
{
	for (int i = 0; i < 3; ++i)
		a.I16(v.position[i]);
	a.Q62(v.rotation);
	a.U8(v.flags);
}

FIELDS(SCamTurn)
{
	Range(a, v.drawn, -kCamTurnMax, kCamTurnMax);
	Range(a, v.view, -kCamTurnMax, kCamTurnMax);
	for (int i = 0; i < 3; ++i)
		a.I16(v.hud[i]);
}

// --- WORLD ----------------------------------------------------------------------------------

template <class A, class V> void Attachment(A& a, uint32_t puppet, V& v)
{
	a.Vu(v.parent);
	a.Check(v.parent < puppet);
	a.U8(v.mode, ATT_NONE, ATT_HANDS);
	const int used = v.mode == ATT_HANDS ? 3 : v.mode == ATT_BONE ? 1 : 0;
	for (int i = 0; i < 3; ++i)
		a.U8(v.bones[i], 0, i < used ? kMaxBones - 1 : 255);
	if (v.mode != ATT_NONE)
		Positions(a, v.offset);
}

FIELDS(SWorldSpawn)
{
	Id(a, v.puppet);
	a.U8(v.cls, PC_OTHER, PC_CROW);
	Dict(a, v.visual);
	Dict(a, v.section);
	a.U8(v.flags);
	Attachment(a, v.puppet, v.attachment);
}

FIELDS(SWorldDespawn) { Id(a, v.puppet); }
FIELDS(SWorldPose) { Id(a, v.puppet); a.U8(v.flags); a.U8(v.root_bone, 0, kMaxBones - 1); }
FIELDS(SWorldMask) { Id(a, v.puppet); a.U64(v.bones); }
FIELDS(SWorldVisual) { Id(a, v.puppet); Dict(a, v.visual); }
FIELDS(SWorldAttach) { Id(a, v.puppet); Attachment(a, v.puppet, v.attachment); }

// --- ENV ------------------------------------------------------------------------------------

FIELDS(SEnvLight)
{
	Id(a, v.light);
	a.U8(v.flags);
	a.Check((v.flags & LIF_TYPE) <= 2);
	Positions(a, v.position);
	a.Q47(v.rotation);
	a.U16(v.range_cm);
	a.U16(v.cone);
	Floats(a, v.colour);
	DictOrNone(a, v.texture);
}

FIELDS(SEnvLightGone) { Id(a, v.light); }

FIELDS(SEnvWeather)
{
	Dict(a, v.cycle);
	DictOrNone(a, v.effect);
	a.F32(v.effect_time);
	Range(a, v.game_time, 0.f, 86400.f);
	Range(a, v.time_factor, 0.f, 100000.f);
	a.F32(v.wind);
	a.F32(v.rain);
}

FIELDS(SEnvBolt) { a.U8(v.model); Positions(a, v.matrix); a.F32(v.life); }

// --- FX -------------------------------------------------------------------------------------

FIELDS(SFxCreate) { Id(a, v.fx); Dict(a, v.effect); a.U8(v.flags); }
FIELDS(SFxPlay) { Id(a, v.fx); }
FIELDS(SFxStop) { Id(a, v.fx); a.Bool(v.deferred); }
FIELDS(SFxParent) { Id(a, v.fx); a.U8(v.flags, 0, EPF_XFORM); Positions(a, v.matrix); Floats(a, v.velocity); }
FIELDS(SFxDestroy) { Id(a, v.fx); }
// A huge wallmark would be clipped against every triangle of the level.
FIELDS(SFxWallmark) { Dict(a, v.texture); Positions(a, v.point); Range(a, v.size, 0.f, 16.f); a.U32(v.triangle); }

FIELDS(SFxBullet)
{
	Id(a, v.bullet);
	Positions(a, v.position);
	Floats(a, v.direction);
	a.F32(v.speed);
	a.U8(v.flags);
	a.U8(v.colour);
}

FIELDS(SFxBulletEnd) { Id(a, v.bullet); Positions(a, v.position); }

FIELDS(SFxLive)
{
	Id(a, v.fx);
	Dict(a, v.effect);
	a.U8(v.flags, 0, EFF_AUTO_REMOVE | EFF_PLAYING | EFF_STOPPING | EFF_PARENT_XFORM);
	a.Vu64(v.since_play_us);
	Positions(a, v.matrix);
	Floats(a, v.velocity);
}

// --- SND ------------------------------------------------------------------------------------

FIELDS(SSndStart)
{
	Id(a, v.voice);
	Dict(a, v.sound);
	a.U8(v.flags);
	a.Vu(v.offset_ms);
	Positions(a, v.position);
	Volume(a, v.volume);
	Frequency(a, v.frequency);
	Range(a, v.min_distance, 0.01f, 10000.f);
	Range(a, v.max_distance, 0.01f, 10000.f);
	a.U8(v.occlusion);
	a.Vu(v.puppet);
}

FIELDS(SSndUpdate)
{
	Id(a, v.voice);
	a.U8(v.mask, 0, VUF_POSITION | VUF_VOLUME | VUF_FREQUENCY | VUF_OCCLUSION);
	if (v.mask & VUF_POSITION)
		Positions(a, v.position);
	if (v.mask & VUF_VOLUME)
		Volume(a, v.volume);
	if (v.mask & VUF_FREQUENCY)
		Frequency(a, v.frequency);
	if (v.mask & VUF_OCCLUSION)
		a.U8(v.occlusion);
}

FIELDS(SSndRewind) { Id(a, v.voice); a.Vu(v.offset_ms); }
FIELDS(SSndStopping) { Id(a, v.voice); }
FIELDS(SSndStop) { Id(a, v.voice); a.Bool(v.cut); }

FIELDS(SSndGlobals)
{
	Volume(a, v.effects);
	Volume(a, v.factor);
	Volume(a, v.music);
	Volume(a, v.master);
	a.Bool(v.paused);
}

// --- UI2D -----------------------------------------------------------------------------------

template <class A, class V> void ListFields(A& a, V& v)
{
	a.U16(v.width);
	a.U16(v.height);
	a.U8(v.kind, 0, 2);
	a.U8(v.flags);
	if (v.flags & ULF_RUNS)
		a.Vu(v.run_count, 0, kMax2DRuns);
	else
		a.Check(v.run_count == 0);
}

FIELDS(SUi2dVideo) { Dict(a, v.texture); a.U32(v.time_ms); }

template <class A, class S, class C> void SetHead(A& a, S& slot, C& c)
{
	a.U8(c.group, 0, kMax2DGroups - 1);
	a.Vu(slot, 0, kMax2DCommands - 1);
	a.U8(c.prim, PRIM_QUAD, PRIM_LINES);
	a.U8(c.blender);
	a.Check(c.blender <= B2D_FOG_OF_WAR || c.blender == B2D_OTHER);
	a.U8(c.flags);
	DictOrNone(a, c.texture);
	a.U32(c.colour);
}

template <class A, class V> void QuadFields(A& a, V& p, V& q)
{
	a.Pixel(p.x);
	a.Pixel(p.y);
	a.Pixel(q.x);
	a.Pixel(q.y);
	a.Texel(p.u);
	a.Texel(p.v);
	a.Texel(q.u);
	a.Texel(q.v);
}

template <class A, class C, class V> void TextFields(A& a, C& c, V& p)
{
	Dict(a, c.font);
	a.Pixel(p.x);
	a.Pixel(p.y);
	a.F32(c.text_height);
	a.F32(c.text_scale);
	a.U8(c.align);
	a.Text(c.text);
}

bool VertexColours(const S2DCmd& c)
{
	return (c.prim == PRIM_TRIANGLES || c.prim == PRIM_LINES) && (c.flags & F2D_VERTEX_COLOURS);
}

// One vertex of a rotated quad, a triangle or a line.
template <class A, class V> void VertexFields(A& a, const S2DCmd& c, V& p)
{
	a.Pixel(p.x);
	a.Pixel(p.y);
	if (c.prim != PRIM_LINES) {
		a.Texel(p.u);
		a.Texel(p.v);
	}
	if (VertexColours(c))
		a.U32(p.colour);
}

// Triangles and lines have a count in the file, the others have a fixed one.
template <class A, class V> void VertexCount(A& a, uint8_t prim, V& count)
{
	const bool lines = prim == PRIM_LINES;
	a.Vu(count, 0, lines ? kMax2DLineVertices : kMax2DTriangleVertices);
	a.Check(count % (lines ? 2 : 3) == 0);
}

uint32_t FixedVertexCount(uint8_t prim)
{
	return prim == PRIM_QUAD ? 2 : prim == PRIM_ROTATED ? 4 : prim == PRIM_TEXT ? 1 : 0;
}

// --- both directions ------------------------------------------------------------------------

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

// Room for 'want' elements; the old ones stay.
template <class T> bool Room(T*& p, uint32_t& cap, uint32_t want)
{
	if (want <= cap)
		return true;
	uint32_t grown = cap ? cap : 64;
	while (grown < want)
		grown *= 2;
	T* q = (T*)realloc(p, grown * sizeof(T));
	if (!q)
		return false;
	p = q;
	cap = grown;
	return true;
}

}	// namespace

#define RECORD(T) \
	size_t Encode(const T& v, uint8_t* out, size_t cap) { return EncodeFields(v, out, cap); } \
	bool Decode(const uint8_t* in, size_t n, T& out) { return DecodeFields(in, n, out); }

RECORD(SCamPp)
RECORD(SCamHudSet)
RECORD(SCamHudX)
RECORD(SCamTurn)
RECORD(SWorldSpawn)
RECORD(SWorldDespawn)
RECORD(SWorldPose)
RECORD(SWorldMask)
RECORD(SWorldVisual)
RECORD(SWorldAttach)
RECORD(SEnvLight)
RECORD(SEnvLightGone)
RECORD(SEnvWeather)
RECORD(SEnvBolt)
RECORD(SFxCreate)
RECORD(SFxPlay)
RECORD(SFxStop)
RECORD(SFxParent)
RECORD(SFxDestroy)
RECORD(SFxWallmark)
RECORD(SFxBullet)
RECORD(SFxBulletEnd)
RECORD(SFxLive)
RECORD(SSndStart)
RECORD(SSndUpdate)
RECORD(SSndRewind)
RECORD(SSndStopping)
RECORD(SSndStop)
RECORD(SSndGlobals)
RECORD(SUi2dVideo)
#undef RECORD
#undef FIELDS

uint32_t PeekId(const uint8_t* in, size_t n)
{
	CGet a(in, n);
	uint32_t id = 0;
	Id(a, id);
	return a.Done() ? id : 0;
}

// ---------------------------------------------------------------------------------------------
// Base-coded records
// ---------------------------------------------------------------------------------------------

static bool InRange(uint32_t bits, float low, float high)
{
	const float x = BitsFloat(bits);
	return BitsFinite(bits) && x >= low && x <= high;
}

// Positions within 100 km, and the scalars that the player hands to its projection within their limits (E.12).
static bool CamWordsOk(const SCamRec& v)
{
	for (int i = 0; i < CW_FOV; ++i)
		if ((v.word[i] & 0x7FFFFFFFu) > kPositionBits)
			return false;
	return InRange(v.word[CW_FOV], kCamFovMin, kCamFovMax) && InRange(v.word[CW_ASPECT], kCamAspectMin, kCamAspectMax) &&
		InRange(v.word[CW_NEAR], kCamNearMin, kCamNearMax) && InRange(v.word[CW_FAR], kCamNearMin, kCamFarMax) &&
		BitsFloat(v.word[CW_FAR]) > BitsFloat(v.word[CW_NEAR]);
}

size_t Encode(const SCamRec& v, const SCamRec& base, uint8_t* out, size_t cap)
{
	uint8_t mask = 0;
	for (int i = 0; i < kCamWords; ++i)
		if (v.word[i] != base.word[i])
			mask = (uint8_t)(mask | 1u << i);
	CPut a(out, cap);
	a.Check(CamWordsOk(v));
	a.U8(v.flags);
	a.U8(mask);
	for (int i = 0; i < kCamWords; ++i)
		if (mask >> i & 1)
			a.Vu(v.word[i] ^ base.word[i]);
	a.Q62(v.rotation);
	return a.Done();
}

bool Decode(const uint8_t* in, size_t n, const SCamRec& base, SCamRec& out)
{
	SCamRec v = base;
	uint8_t mask = 0;
	CGet a(in, n);
	a.U8(v.flags);
	a.U8(mask, 0, (1 << kCamWords) - 1);
	for (int i = 0; i < kCamWords; ++i)
		if (mask >> i & 1) {
			uint32_t x = 0;
			a.Vu(x);
			v.word[i] ^= x;
		}
	a.Q62(v.rotation);
	if (!a.Done() || !CamWordsOk(v)) {
		out = SCamRec();
		return false;
	}
	out = v;
	return true;
}

size_t Encode(const SWorldX& v, const SWorldX& base, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	Id(a, v.puppet);
	a.U8(v.flags);
	for (int i = 0; i < 3; ++i) {
		const int32_t p = v.position[i], from = base.position[i];
		const bool ok = p >= -kPositionMm && p <= kPositionMm && from >= -kPositionMm && from <= kPositionMm;
		a.Check(ok);
		a.Vs(ok ? p - from : 0);
	}
	a.Q47(v.rotation);
	return a.Done();
}

bool Decode(const uint8_t* in, size_t n, const SWorldX& base, SWorldX& out)
{
	SWorldX v = SWorldX();
	CGet a(in, n);
	Id(a, v.puppet);
	a.U8(v.flags);
	for (int i = 0; i < 3; ++i) {
		int32_t d = 0;
		a.Vs(d);
		const int64_t p = (int64_t)base.position[i] + d;
		a.Check(p >= -kPositionMm && p <= kPositionMm);
		v.position[i] = (int32_t)p;
	}
	a.Q47(v.rotation);
	out = a.Done() ? v : SWorldX();
	return a.Done();
}

// ---------------------------------------------------------------------------------------------
// Records with a list of items of one size
// ---------------------------------------------------------------------------------------------

namespace {
template <class A, class V> void PuppetAndCount(A& a, V& v, uint32_t limit)
{
	Id(a, v.puppet);
	a.U8(v.count, 0, limit);
}
}	// namespace

size_t Encode(const SDictFont& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	FontFields(a, v);
	return Items(a, v.count, v.items) ? a.Done() : 0;
}

bool Decode(const uint8_t* in, size_t n, SDictFontView& out)
{
	SDictFontView v = SDictFontView();
	CGet a(in, n);
	FontFields(a, v);
	const bool ok = LastItems<SFontGlyph>(a, in, n, v.count, v.items);
	out = ok ? v : SDictFontView();
	return ok;
}

bool Item(const SDictFontView& v, uint32_t i, SFontGlyph& out)
{
	return FixedItem(v, i, kGlyphBytes, out);
}

size_t Encode(const SBlendList& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	BlendListFields(a, v);
	return Items(a, v.count, v.items) ? a.Done() : 0;
}

bool Decode(const uint8_t* in, size_t n, SBlendListView& out)
{
	SBlendListView v = SBlendListView();
	CGet a(in, n);
	BlendListFields(a, v);
	const bool ok = LastItems<SBlendState>(a, in, n, v.count, v.items);
	out = ok ? v : SBlendListView();
	return ok;
}

size_t Encode(const SWorldBlends& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	Id(a, v.puppet);
	BlendListFields(a, v.blends);
	return Items(a, v.blends.count, v.blends.items) ? a.Done() : 0;
}

bool Decode(const uint8_t* in, size_t n, SWorldBlendsView& out)
{
	SWorldBlendsView v = SWorldBlendsView();
	CGet a(in, n);
	Id(a, v.puppet);
	BlendListFields(a, v.blends);
	const bool ok = LastItems<SBlendState>(a, in, n, v.blends.count, v.blends.items);
	out = ok ? v : SWorldBlendsView();
	return ok;
}

bool Item(const SBlendListView& v, uint32_t i, SBlendState& out)
{
	return FixedItem(v, i, kBlendBytes, out);
}

size_t Encode(const SBlendTick& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	TickFields(a, v);
	return Items(a, v.count, v.items) ? a.Done() : 0;
}

bool Decode(const uint8_t* in, size_t n, SBlendTickView& out)
{
	SBlendTickView v = SBlendTickView();
	CGet a(in, n);
	TickFields(a, v);
	const bool ok = LastItems<SBlendClock>(a, in, n, v.count, v.items);
	out = ok ? v : SBlendTickView();
	return ok;
}

size_t Encode(const SWorldTick& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	Id(a, v.puppet);
	TickFields(a, v.tick);
	return Items(a, v.tick.count, v.tick.items) ? a.Done() : 0;
}

bool Decode(const uint8_t* in, size_t n, SWorldTickView& out)
{
	SWorldTickView v = SWorldTickView();
	CGet a(in, n);
	Id(a, v.puppet);
	TickFields(a, v.tick);
	const bool ok = LastItems<SBlendClock>(a, in, n, v.tick.count, v.tick.items);
	out = ok ? v : SWorldTickView();
	return ok;
}

bool Item(const SBlendTickView& v, uint32_t i, SBlendClock& out)
{
	return FixedItem(v, i, kClockBytes, out);
}

size_t Encode(const SWorldSpins& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	PuppetAndCount(a, v, kMaxSpins);
	return Items(a, v.count, v.items) ? a.Done() : 0;
}

bool Decode(const uint8_t* in, size_t n, SWorldSpinsView& out)
{
	SWorldSpinsView v = SWorldSpinsView();
	CGet a(in, n);
	PuppetAndCount(a, v, kMaxSpins);
	const bool ok = LastItems<SSpin>(a, in, n, v.count, v.items);
	out = ok ? v : SWorldSpinsView();
	return ok;
}

bool Item(const SWorldSpinsView& v, uint32_t i, SSpin& out)
{
	return FixedItem(v, i, kSpinBytes, out);
}

size_t Encode(const SWorldBones& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	PuppetAndCount(a, v, kMaxBones);
	return Items(a, v.count, v.items) ? a.Done() : 0;
}

bool Decode(const uint8_t* in, size_t n, SWorldBonesView& out)
{
	SWorldBonesView v = SWorldBonesView();
	CGet a(in, n);
	PuppetAndCount(a, v, kMaxBones);
	const bool ok = LastItems<SBonePose>(a, in, n, v.count, v.items);
	out = ok ? v : SWorldBonesView();
	return ok;
}

bool Item(const SWorldBonesView& v, uint32_t i, SBonePose& out)
{
	return FixedItem(v, i, kBoneBytes, out);
}

// ---------------------------------------------------------------------------------------------
// UI2D records
// ---------------------------------------------------------------------------------------------

size_t Encode(const SUi2dList& v, uint8_t* out, size_t cap)
{
	CPut a(out, cap);
	ListFields(a, v);
	if (!Items(a, v.run_count, v.runs))
		return 0;
	uint32_t most = v.flags & ULF_RUNS ? 0 : kMax2DCommands;
	for (uint32_t i = 0; i < v.run_count; ++i)
		most += v.runs[i].count;
	a.Vu(v.set_count, 0, most);
	return a.Done();
}

bool Decode(const uint8_t* in, size_t n, SUi2dListView& out)
{
	SUi2dListView v = SUi2dListView();
	out = v;
	CGet a(in, n);
	ListFields(a, v);
	const size_t left = a.Left();
	SListCheck<SUi2dRun> runs;
	if (!Items<SUi2dRun>(a, v.run_count, runs))
		return false;
	v.runs = in + (n - left);
	v.run_bytes = (uint32_t)(left - a.Left());
	a.Vu(v.set_count, 0, v.flags & ULF_RUNS ? runs.total : kMax2DCommands);
	if (!a.Done())
		return false;
	out = v;
	return true;
}

bool Item(const SUi2dListView& v, uint32_t i, SUi2dRun& out)
{
	out = SUi2dRun();
	if (i >= v.run_count)
		return false;
	if (i < v.at)
		v.at = v.at_byte = 0;
	const size_t left = v.run_bytes - v.at_byte;
	CGet a(v.runs + v.at_byte, left);
	for (; v.at <= i; ++v.at)
		Fields(a, out);
	v.at_byte += (uint32_t)(left - a.Left());
	return true;
}

size_t Encode(const SUi2dSet& v, uint8_t* out, size_t cap)
{
	S2DCmd c = v.cmd;
	c.flags = (uint8_t)((c.flags & ~F2D_SCISSOR) | (c.has_scissor ? F2D_SCISSOR : 0));
	const uint32_t fixed = FixedVertexCount(c.prim);
	if (fixed && c.vertex_count != fixed)
		return 0;
	CPut a(out, cap);
	SetHead(a, v.slot, c);
	if (c.prim == PRIM_QUAD)
		QuadFields(a, v.vertices[0], v.vertices[1]);
	else if (c.prim == PRIM_TEXT)
		TextFields(a, c, v.vertices[0]);
	else {
		if (!fixed)
			VertexCount(a, c.prim, c.vertex_count);
		for (uint32_t i = 0; i < c.vertex_count && a.Done(); ++i)
			VertexFields(a, c, v.vertices[i]);
	}
	if (c.has_scissor)
		for (int i = 0; i < 4; ++i)
			a.Edge(c.scissor[i]);
	return a.Done();
}

bool Decode(const uint8_t* in, size_t n, SUi2dSetView& out)
{
	SUi2dSetView v = SUi2dSetView();
	out = v;
	S2DCmd& c = v.cmd;
	S2DVertex p, q;
	CGet a(in, n);
	SetHead(a, v.slot, c);
	if (!a.Done())
		return false;
	c.vertex_count = FixedVertexCount(c.prim);
	if (!c.vertex_count)
		VertexCount(a, c.prim, c.vertex_count);
	const size_t left = a.Left();
	v.items = in + (n - left);
	if (c.prim == PRIM_QUAD)
		QuadFields(a, p, q);
	else if (c.prim == PRIM_TEXT)
		TextFields(a, c, p);
	else
		for (uint32_t i = 0; i < c.vertex_count && a.Done(); ++i)
			VertexFields(a, c, p);
	v.item_bytes = (uint32_t)(left - a.Left());
	c.has_scissor = c.flags & F2D_SCISSOR ? 1 : 0;
	if (c.has_scissor)
		for (int i = 0; i < 4; ++i)
			a.Edge(c.scissor[i]);
	if (!a.Done())
		return false;
	v.body_bytes = (uint32_t)(n - a.Left());
	out = v;
	return true;
}

bool Item(const SUi2dSetView& v, uint32_t i, S2DVertex& out)
{
	out = S2DVertex();
	if (i >= v.cmd.vertex_count)
		return false;
	if (v.cmd.prim == PRIM_QUAD) {
		S2DVertex p = S2DVertex(), q = S2DVertex();
		CGet a(v.items, v.item_bytes);
		QuadFields(a, p, q);
		out = i ? q : p;
	}
	else if (v.cmd.prim == PRIM_TEXT) {
		uint32_t font;
		CGet a(v.items, v.item_bytes);
		Dict(a, font);
		a.Pixel(out.x);
		a.Pixel(out.y);
	}
	else {
		if (i < v.at)
			v.at = v.at_byte = 0;
		const size_t left = v.item_bytes - v.at_byte;
		CGet a(v.items + v.at_byte, left);
		for (; v.at <= i; ++v.at)
			VertexFields(a, v.cmd, out);
		v.at_byte += (uint32_t)(left - a.Left());
	}
	if (!VertexColours(v.cmd))
		out.colour = v.cmd.colour;
	return true;
}

// ---------------------------------------------------------------------------------------------
// C2DListState
// ---------------------------------------------------------------------------------------------

C2DListState::C2DListState()
{
	memset(m_table, 0, sizeof(m_table));
	m_held = &m_table[0];
	m_next = &m_table[1];
	Reset();
}

C2DListState::~C2DListState()
{
	for (int i = 0; i < 2; ++i) {
		free(m_table[i].bytes);
		free(m_table[i].cmd);
		free(m_table[i].vtx);
	}
}

// The buffers stay.
void C2DListState::Clear(STable& t)
{
	t.run_count = 0;
	memset(t.start, 0, sizeof(t.start));
	memset(t.slot, 0, sizeof(t.slot));
	t.bytes_size = 0;
	t.list = S2DList();
}

void C2DListState::Reset()
{
	Clear(*m_held);
	m_lost = true;
	m_pending = false;
	m_use_held = false;
	m_to_come = m_vertices = m_refused = 0;
}

// Fills 'start' from the run table, whose sum has been checked.
void C2DListState::Starts(STable& t)
{
	uint32_t count[kMax2DGroups] = {};
	for (uint32_t i = 0; i < t.run_count; ++i)
		count[t.runs[i].group] += t.runs[i].count;
	t.start[0] = 0;
	for (int g = 0; g < kMax2DGroups; ++g)
		t.start[g + 1] = t.start[g] + count[g];
}

// Makes the next table the held one. False when a slot has no command, the list has too many vertices or there is no
// memory: the held table stays as it is.
bool C2DListState::Complete(bool use_held)
{
	STable& t = *m_next;
	const STable& old = *m_held;
	if (use_held)
		for (int g = 0; g < kMax2DGroups; ++g)
			for (uint32_t i = t.start[g], j = old.start[g]; i < t.start[g + 1] && j < old.start[g + 1]; ++i, ++j) {
				if (t.slot[i].size)
					continue;
				const SSlot& from = old.slot[j];
				if (!Room(t.bytes, t.bytes_cap, t.bytes_size + from.size))
					return false;
				memcpy(t.bytes + t.bytes_size, old.bytes + from.at, from.size);
				t.slot[i].at = t.bytes_size;
				t.slot[i].size = from.size;
				t.bytes_size += from.size;
			}

	if (!Room(t.cmd, t.cmd_cap, Total(t)))
		return false;
	uint32_t next[kMax2DGroups];
	memcpy(next, t.start, sizeof(next));
	uint32_t commands = 0, vertices = 0;
	for (uint32_t r = 0; r < t.run_count; ++r)
		for (uint32_t k = 0; k < t.runs[r].count; ++k) {
			const SSlot& s = t.slot[next[t.runs[r].group]++];
			SUi2dSetView v;
			if (!s.size || !Decode(t.bytes + s.at, s.size, v))
				return false;
			const uint32_t n = v.cmd.vertex_count;
			if (n > kMax2DVertices - vertices || !Room(t.vtx, t.vtx_cap, vertices + n))
				return false;
			v.cmd.first_vertex = vertices;
			for (uint32_t i = 0; i < n; ++i)
				Item(v, i, t.vtx[vertices + i]);
			vertices += n;
			t.cmd[commands++] = v.cmd;
		}
	t.list.count = commands;
	t.list.cmd = t.cmd;
	t.list.vtx = t.vtx;
	t.list.vertex_total = vertices;

	STable* const swap = m_held;
	m_held = m_next;
	m_next = swap;
	m_lost = false;
	return true;
}

bool C2DListState::Diff(const S2DList& next, bool full, uint8_t* out, size_t cap, size_t& written, uint32_t& records)
{
	written = 0;
	records = 0;
	m_pending = false;			// 'm_next' is used here
	full = full || m_lost;
	if (next.count > kMax2DCommands)
		return false;

	STable& t = *m_next;
	const STable& old = *m_held;
	Clear(t);
	for (uint32_t i = 0; i < next.count; ++i) {
		const uint8_t group = next.cmd[i].group;
		if (group >= kMax2DGroups)
			return false;
		if (!t.run_count || t.runs[t.run_count - 1].group != group) {
			if (t.run_count == kMax2DRuns)
				return false;
			t.runs[t.run_count].group = group;
			t.runs[t.run_count++].count = 0;
		}
		++t.runs[t.run_count - 1].count;
	}
	Starts(t);

	// The bodies, and which of them the reader does not have yet.
	bool changed[kMax2DCommands];
	uint32_t used[kMax2DGroups] = {}, sets = 0, vertices = 0;
	for (uint32_t i = 0; i < next.count; ++i) {
		SUi2dSet set;
		set.cmd = next.cmd[i];
		const uint32_t group = set.cmd.group, first = set.cmd.first_vertex, n = set.cmd.vertex_count;
		if (first > next.vertex_total || n > next.vertex_total - first || n > kMax2DVertices - vertices)
			return false;
		vertices += n;
		set.vertices = next.vtx + first;
		set.slot = used[group]++;
		// More than any body needs: at most 14 bytes a vertex, and the fixed fields with a full text.
		const uint32_t most = 256 + n * 16;
		if (!Room(t.bytes, t.bytes_cap, t.bytes_size + most))
			return false;
		SSlot& s = t.slot[t.start[group] + set.slot];
		s.at = t.bytes_size;
		s.size = (uint32_t)Encode(set, t.bytes + t.bytes_size, most);
		if (!s.size)
			return false;
		t.bytes_size += s.size;

		changed[i] = full || set.slot >= old.start[group + 1] - old.start[group];
		if (!changed[i]) {
			const SSlot& o = old.slot[old.start[group] + set.slot];
			changed[i] = o.size != s.size || memcmp(old.bytes + o.at, t.bytes + s.at, s.size) != 0;
		}
		if (changed[i])
			++sets;
	}

	bool runs = full || t.run_count != old.run_count;
	for (uint32_t i = 0; i < t.run_count && !runs; ++i)
		runs = t.runs[i].group != old.runs[i].group || t.runs[i].count != old.runs[i].count;

	SUi2dList list = SUi2dList();
	list.width = next.width;
	list.height = next.height;
	list.kind = next.kind;
	list.flags = runs ? ULF_RUNS : 0;
	list.run_count = runs ? t.run_count : 0;
	list.runs = t.runs;
	list.set_count = sets;
	uint8_t body[16 + 4 * kMax2DRuns];
	const size_t body_bytes = Encode(list, body, sizeof(body));
	CRecordWriter w;
	w.Begin(out, cap, 0);
	if (!body_bytes || !w.Put(0, UI2D_LIST, body, body_bytes))
		return false;
	memset(used, 0, sizeof(used));
	for (uint32_t i = 0; i < next.count; ++i) {
		const uint32_t group = next.cmd[i].group;
		const SSlot& s = t.slot[t.start[group] + used[group]++];
		if (changed[i] && !w.Put(0, UI2D_SET, t.bytes + s.at, s.size))
			return false;
	}

	t.list.width = next.width;
	t.list.height = next.height;
	t.list.kind = next.kind;
	if (!Complete(false))
		return false;
	written = w.Size();
	records = w.Count();
	return true;
}

// The list that was being read cannot become complete, and the ones behind it build on it.
bool C2DListState::Drop()
{
	m_pending = false;
	m_lost = true;
	++m_refused;
	return false;
}

bool C2DListState::ApplyList(const uint8_t* body, size_t n)
{
	if (m_pending)
		Drop();
	SUi2dListView v;
	if (!Decode(body, n, v))
		return Drop();

	STable& t = *m_next;
	const STable& old = *m_held;
	Clear(t);
	const bool has_runs = (v.flags & ULF_RUNS) != 0;
	if (has_runs) {
		t.run_count = v.run_count;
		for (uint32_t i = 0; i < v.run_count; ++i)
			Item(v, i, t.runs[i]);
	}
	else {
		t.run_count = old.run_count;
		memcpy(t.runs, old.runs, sizeof(t.runs));
	}
	Starts(t);
	const bool full = has_runs && v.set_count == Total(t);
	if ((m_lost && !full) || v.set_count > Total(t))
		return Drop();

	t.list.width = v.width;
	t.list.height = v.height;
	t.list.kind = v.kind;
	m_pending = true;
	m_use_held = !full;
	m_to_come = v.set_count;
	m_vertices = 0;
	return true;
}

bool C2DListState::ApplySet(const uint8_t* body, size_t n)
{
	if (!m_pending) {
		++m_refused;
		return false;
	}
	SUi2dSetView v;
	if (!Decode(body, n, v))
		return Drop();
	STable& t = *m_next;
	const uint32_t first = t.start[v.cmd.group], slots = t.start[v.cmd.group + 1] - first;
	--m_to_come;
	if (!slots) {				// a group without a run: the rest of the list may still be good
		++m_refused;
		return true;
	}
	if (v.slot >= slots || v.cmd.vertex_count > kMax2DVertices - m_vertices ||
		!Room(t.bytes, t.bytes_cap, t.bytes_size + v.body_bytes))
		return Drop();
	m_vertices += v.cmd.vertex_count;
	memcpy(t.bytes + t.bytes_size, body, v.body_bytes);
	t.slot[first + v.slot].at = t.bytes_size;
	t.slot[first + v.slot].size = v.body_bytes;
	t.bytes_size += v.body_bytes;
	return true;
}

bool C2DListState::Apply(uint8_t rec_type, const uint8_t* body, size_t n)
{
	if (rec_type != UI2D_LIST && rec_type != UI2D_SET)
		return false;
	const bool good = rec_type == UI2D_LIST ? ApplyList(body, n) : ApplySet(body, n);
	if (!good || m_to_come)
		return false;
	m_pending = false;
	return Complete(m_use_held) || Drop();
}

}	// namespace srmd
