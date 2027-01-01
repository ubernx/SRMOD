// ISrmDemoReader (SRMDemoReader.h, spec C.7.10) over the pure reader core and the interval decoder: a Win32 file and the
// engine types. The border of demo time: the core works in file time, so every time that comes in is unmapped through
// the pace map W and every time that goes out is mapped (the decoded interval maps its own).
#include "stdafx.h"

#include "../SRMDemoReader.h"
#include "../SRMDemoFacts.h"
#include "SrmDraw2DExpand.h"
#include "SrmReaderCore.h"

static_assert(srmd::kPacedTimeFeatureBit == SRMD_FEATURE_LOCKSTEP, "the pure reader names the lockstep feature bit itself");

namespace
{

// SRMDemoViewTurnSource: NULL shows every camera as it was drawn.
const BOOL* s_turn_source = NULL;

u32 TurnShown()
{
	const BOOL* const source = s_turn_source;
	return !source ? srmd::CTS_DRAWN : *source ? srmd::CTS_VIEW : srmd::CTS_NONE;
}

// The file of a demo. The running take is open for writing by the recorder, so writing and deleting stay shared.
class CSrmDemoFile : public srmd::ISrmByteSource
{
public:
	CSrmDemoFile() : m_file(INVALID_HANDLE_VALUE), m_size(0) {}
	~CSrmDemoFile() { Close(); }

	bool Open(const wchar_t* path)
	{
		Close();
		if (!path || !path[0])
			return false;
		m_file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL, NULL);
		if (m_file == INVALID_HANDLE_VALUE)
			return false;
		LARGE_INTEGER size;
		if (!GetFileSizeEx(m_file, &size) || size.QuadPart < 0) {
			Close();
			return false;
		}
		m_size = u64(size.QuadPart);
		return true;
	}
	void Close()
	{
		if (m_file != INVALID_HANDLE_VALUE)
			CloseHandle(m_file);
		m_file = INVALID_HANDLE_VALUE;
		m_size = 0;
	}
	virtual bool ReadAt(uint64_t offset, void* p, size_t n)
	{
		if (m_file == INVALID_HANDLE_VALUE || offset > m_size || n > m_size - offset)
			return false;
		u8* out = (u8*)p;
		while (n) {
			const DWORD part = n > (1u << 30) ? DWORD(1u << 30) : DWORD(n);
			OVERLAPPED at;
			ZeroMemory(&at, sizeof(at));
			at.Offset = DWORD(offset);
			at.OffsetHigh = DWORD(offset >> 32);
			DWORD got = 0;
			if (!ReadFile(m_file, out, part, &got, &at) || got != part)
				return false;
			out += part;
			offset += part;
			n -= part;
		}
		return true;
	}
	virtual uint64_t Size() const { return m_size; }

private:
	CSrmDemoFile(const CSrmDemoFile&);
	CSrmDemoFile& operator=(const CSrmDemoFile&);
	HANDLE m_file;
	u64 m_size;
};

class CSrmDemoReader : public ISrmDemoReader
{
public:
	CSrmDemoReader() : m_fonts(0) {}
	virtual ~CSrmDemoReader() { Close(); }

	virtual u32 Open(const wchar_t* path)
	{
		Close();
		if (!m_file.Open(path))
			return SRM_OPEN_IO;
		const u32 r = m_core.Open(m_file);
		if (r != SRM_OPEN_OK && r != SRM_OPEN_VERSION)
			Close();
		return r;
	}
	// Both can build the time line anew: intervals and fonts of the old one are dropped.
	virtual u32 Index(volatile long* cancel, volatile long* percent)
	{
		Drop();
		return m_core.Index(cancel, percent);
	}
	virtual u32 Check(volatile long* cancel, volatile long* percent)
	{
		Drop();
		return m_core.Check(cancel, percent);
	}

	virtual void Info(SSrmDemoInfo& out) const
	{
		srmd::SReaderInfo i;
		m_core.Info(i);
		ZeroMemory(&out, sizeof(out));
		CopyMemory(out.take_id, i.take_id, sizeof(out.take_id));
		out.ordinal = i.ordinal;
		out.length_us = Paced(i.length_us);
		out.file_bytes = i.file_bytes;
		out.checked = i.checked;
		out.state = i.state;
		out.end_reason = i.end_reason;
		out.last_seal_us = Paced(i.last_seal_us);
		out.tail_blocks = i.tail_blocks;
		out.flavour = i.flavour;
		out.features = i.features;
		out.head_signature = i.head_signature;
		CopyMemory(out.build, i.build, sizeof(out.build));
		CopyMemory(out.first_level, i.first_level, sizeof(out.first_level));
		CopyMemory(out.recorded_utc, i.recorded_utc, sizeof(out.recorded_utc));
		out.run_rta_us = i.run_rta_us;
		out.run_state = i.run_state;
		out.playable = i.playable;
		out.fullscreen = i.fullscreen;
		out.gamma = i.gamma;
		out.brightness = i.brightness;
		out.contrast = i.contrast;
		out.pace_dropped = i.pace_dropped;
	}

	virtual u32 SegmentCount() const { return m_core.SegmentCount(); }
	virtual void Segment(u32 i, SSrmSegment& out) const
	{
		srmd::SReaderSegment s;
		m_core.Segment(i, s);
		out.kind = s.kind;
		out.epoch = s.epoch;
		out.t0_us = Paced(s.t0_us);
		out.t1_us = Paced(s.t1_us);
		CopyMemory(out.level, s.level, sizeof(out.level));
		CopyMemory(out.save, s.save, sizeof(out.save));
	}
	virtual u32 MarkCount() const { return m_core.MarkCount(); }
	virtual void Mark(u32 i, SSrmMark& out) const
	{
		srmd::SReaderMark m;
		m_core.Mark(i, m);
		out.t_us = Paced(m.t_us);
		out.kind = m.kind;
		out.arg = m.arg;
		out.unsealed = m.unsealed;
		CopyMemory(out.text, m.text, sizeof(out.text));
	}
	virtual LPCSTR DictString(u32 id, u32* kind) const { return m_core.DictString(id, kind); }
	virtual s64 GlobalUs(u64 t_us, float* frame_dt) const { return m_core.GlobalUs(File(t_us), frame_dt); }

	virtual BOOL Camera(u64 t_us, SSrmCamSample& out)
	{
		srmd::SReaderCam c;
		const u64 file = File(t_us);
		const bool ok = m_core.Camera(file, c, TurnShown());
		out.t_us = c.t_us == file ? t_us : Paced(c.t_us);
		out.pos.set(c.pos[0], c.pos[1], c.pos[2]);
		out.rot.x = c.rot[0];
		out.rot.y = c.rot[1];
		out.rot.z = c.rot[2];
		out.rot.w = c.rot[3];
		out.fov = c.fov;
		out.aspect = c.aspect;
		out.znear = c.znear;
		out.zfar = c.zfar;
		out.flags = c.flags;
		out.hud.set(c.hud[0], c.hud[1], c.hud[2]);
		return ok ? TRUE : FALSE;
	}
	// The reach is demo time to each side: the core gets the wider of the two sides in file time, and the span it gives is
	// cut back to the reach. Unmap(p) is the largest file time at or before p, so [Map(t0), Map(t1 + 1) - 1] holds the
	// demo times of [t0, t1] and no other.
	virtual BOOL CameraSpan(u64 t_us, u64 reach_us, u64& t0_us, u64& t1_us)
	{
		const srmd::CPaceMap& w = m_core.Pace();
		const u64 file = File(t_us);
		const u64 lo = t_us > reach_us ? t_us - reach_us : 0, hi = reach_us < ~u64(0) - t_us ? t_us + reach_us : ~u64(0);
		const u64 back = file - w.Unmap(lo), ahead = w.Unmap(hi) - file;
		uint64_t t0 = file, t1 = file;
		const bool ok = m_core.CameraSpan(file, back > ahead ? back : ahead, t0, t1);
		if (!ok) {
			t0_us = t1_us = t_us;
			return FALSE;
		}
		t0_us = w.Map(t0);
		// The last demo time whose file time is t1 or earlier.
		t1_us = t1 < ~u64(0) ? Paced(t1 + 1) - 1 : t1;
		if (t0_us < lo)
			t0_us = lo;
		if (t1_us > hi)
			t1_us = hi;
		if (t0_us > t_us)
			t0_us = t_us;
		if (t1_us < t_us)
			t1_us = t_us;
		return TRUE;
	}
	virtual BOOL List2D(u64 t_us, SSrm2DList& out) { return m_core.List2D(File(t_us), out) ? TRUE : FALSE; }
	// [t0, t1) of demo time is the file time from the first one at or after t0 to the first one at or after t1.
	virtual u64 FirstList(u64 t0_us, u64 t1_us, u32 groups)
	{
		const srmd::CPaceMap& w = m_core.Pace();
		return Paced(m_core.FirstList(w.UnmapCeil(t0_us), w.UnmapCeil(t1_us), groups));
	}
	virtual u32 Videos(SSrmVideo out[8])
	{
		static_assert(srmd::kReaderVideos == 8 && sizeof(SSrmVideo) == sizeof(srmd::SReaderVideo), "SSrmVideo layout");
		return m_core.Videos((srmd::SReaderVideo*)out);
	}
	virtual const float* FontTable(u32 dict_font)
	{
		for (u32 i = 0; i < m_fonts; ++i)
			if (m_font[i].id == dict_font)
				return m_font[i].table;
		srmd::SDictFontView view;
		if (m_fonts >= srmd::kReaderFonts || !m_core.Font(dict_font, view))
			return NULL;
		float* table = new float[srmd::kFontTableFloats];
		srmd::FontTable(view, table);			// a font that does not decode gives a table of zeros: its texts are not drawn
		m_font[m_fonts].id = dict_font;
		m_font[m_fonts++].table = table;
		return table;
	}
	virtual u32 Interval(u64 t_us, struct SSrmInterval const** out)
	{
		const SSrmInterval* interval = NULL;
		const u32 r = m_intervals.At(m_core, File(t_us), &interval);
		if (out)
			*out = r == srmd::IV_NONE ? NULL : interval;
		return r;
	}
	virtual void Close()
	{
		Drop();
		m_core.Close();
		m_file.Close();
	}
	virtual void Release() { delete this; }
	virtual u64 PacedUs(u64 file_us) const { return Paced(file_us); }
	virtual u64 FileUs(u64 paced_us) const { return File(paced_us); }
	virtual u64 List2DTime() const { return Paced(m_core.List2DTime()); }
	virtual void Presentation(srmd::IPresentationSink& sink, volatile long* cancel)
	{
		m_core.Presentation(sink, cancel);
	}
	virtual u32 OverlayBuild(volatile long* cancel)
	{
		// Without a usable clock the track still gives speed and position (D25).
		srmd::SOverlayHead head;
		m_core.OverlayHead(head);
		return m_overlay.Build(head, m_core, m_core, cancel);
	}
	virtual BOOL OverlayAt(u64 t_us, srmd::SOverlayState& out) { return m_overlay.At(File(t_us), out) ? TRUE : FALSE; }
	virtual BOOL CvarAt(u64 t_us, LPCSTR name, LPSTR out, u32 cap)
	{
		return m_overlay.Cvar(File(t_us), name, out, cap) ? TRUE : FALSE;
	}
	virtual BOOL OverlayTable(u64 t_us, const srmd::STimerTable& game, srmd::STimerTable& out)
	{
		return m_overlay.Table(File(t_us), game, out) ? TRUE : FALSE;
	}
	virtual BOOL OverlayFont(BOOL crosshair, u32& font, u32& texture)
	{
		return m_overlay.Font(!!crosshair, font, texture) ? TRUE : FALSE;
	}
	virtual u64 OverlayTakenUs(u64 mark_t_us)
	{
		// The events are in time order and demo time never runs back over file time.
		uint64_t event_us, taken_us;
		u32 lo = 0, hi = m_overlay.RunEnds();
		while (lo < hi) {
			const u32 mid = lo + (hi - lo) / 2;
			if (m_overlay.RunEndEvent(mid, event_us, taken_us) && Paced(event_us) < mark_t_us)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (m_overlay.RunEndEvent(lo, event_us, taken_us) && Paced(event_us) == mark_t_us)
			return Paced(taken_us);
		return ~u64(0);
	}
	virtual BOOL OverlaySize(u32& width, u32& height)
	{
		srmd::SOverlayHead head;
		m_core.OverlayHead(head);
		width = head.width;
		height = head.height;
		return width && height;
	}

private:
	u64 Paced(u64 file_us) const { return m_core.Pace().Map(file_us); }
	u64 File(u64 paced_us) const { return m_core.Pace().Unmap(paced_us); }

	void Drop()
	{
		m_intervals.Reset();
		m_overlay.Clear();
		for (u32 i = 0; i < m_fonts; ++i)
			delete[] m_font[i].table;
		m_fonts = 0;
	}

	CSrmDemoReader(const CSrmDemoReader&);
	CSrmDemoReader& operator=(const CSrmDemoReader&);
	CSrmDemoFile m_file;
	mutable srmd::CReaderCore m_core;		// GlobalUs keeps decoded groups even in a const call
	srmd::CIntervalCache m_intervals;
	srmd::COverlayTrack m_overlay;
	struct { u32 id; float* table; } m_font[srmd::kReaderFonts];
	u32 m_fonts;
};

}	// namespace

ENGINE_API ISrmDemoReader* SRMDemoReaderCreate()
{
	return new CSrmDemoReader();
}

ENGINE_API void SRMDemoViewTurnSource(const BOOL* tool_view)
{
	s_turn_source = tool_view;
}
