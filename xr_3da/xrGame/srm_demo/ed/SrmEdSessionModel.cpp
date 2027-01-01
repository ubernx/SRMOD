// The demo editor over an open demo (SrmEdHost.h; design 2026-12-14-srm-demos, H.10.1, H.8, G.1): the model that the pure
// shell asks (facts from the session and its reader, files, the render job) and the frame host that stands in front of
// the session while the editor is open. Part of SrmGameUnitEd.cpp. Main thread only, but for the probe of the encoder.
//
// Everything here is made when the first demo is opened for the editor and empty again when that demo closes (R5).

#include "SrmEdHost.h"
#include "SrmEdProject.h"
#include "SrmEdCamera.h"
#include "SrmEdCommands.h"
#include "SrmEdRenderDlg.h"
#include "SrmEdKeys.h"
#include "SrmEdBrowser.h"
#include "../play/SrmSession.h"
#include "../play/SrmPuppets.h"
#include "../play/SrmPlayRender.h"
#include "../play/SrmEffectorRuntime.h"
#include "../../MainMenu.h"
#include "../../Level.h"
#include "../../../x_ray.h"
#include "../../../srm_demo/SRMDemoFacts.h"
#include "../../../srm_demo/SRMDemoReader.h"
#include "../../../srm_demo/dev/SrmEncClient.h"
#include "../../../srm_demo/dev/SrmReaderInterval.h"
#include "../../../srm_demo/format/SrmIndex.h"
#include "../../../srm_demo/format/SrmStructure.h"
#include "../../../../xrSound/SrmMixerHost.h"
#include <algorithm>
#include <process.h>

namespace srmd { namespace ed { namespace model_detail {

using play::Session;

const char* const	c_log		= "srm editor:";
const float			c_degrees	= 57.2957795f;

// ---------------------------------------------------------------------------------------------
// Tracks of the puppets, kept per key interval
// ---------------------------------------------------------------------------------------------

// The trail, a lag and a look-at ask for many times around the playhead, but the reader keeps two decoded intervals of 4 s
// only. So the moves of the one puppet asked for are copied out of each interval once.
class CTracks
{
public:
	static const u32 c_actor = 0xFFFFFFFF;

	struct SRun { u64 t0, t1; u32 visual, cls; std::vector<SSrmXSample> x; };

	CTracks() : m_clock(0), m_bytes(0) {}

	void Clear()
	{
		for (int i = 0; i < c_blocks; ++i)
			m_block[i] = SBlock();
		m_clock = 0;
		m_bytes = 0;
	}

	// The puppet that is alive at t, or NULL. which: c_actor, or the low 16 bits of its id. Valid until the next call.
	const SRun* At(u32 which, u32 epoch, u64 t)
	{
		SBlock* block = NULL;
		SBlock* oldest = &m_block[0];
		for (int i = 0; i < c_blocks && !block; ++i)
		{
			SBlock& b = m_block[i];
			if (b.used && b.which == which && b.t0 <= t && t < b.t1)
				block = &b;
			else if (b.used < oldest->used)
				oldest = &b;
		}
		if (!block)
		{
			const SSrmInterval* iv = NULL;
			Session().Reader().Interval(t, &iv);
			if (!iv)
				return NULL;
			block			= oldest;
			m_bytes			-= block->bytes;
			block->bytes	= 0;
			block->which	= which;
			block->t0		= iv->t0_us;
			block->t1		= iv->t1_us;
			block->epoch	= iv->epoch;
			block->runs.clear();
			for (u32 i = 0; i < iv->puppets; ++i)
			{
				const SSrmPuppetTrack& p = iv->puppet[i];
				if (which == c_actor ? !(p.flags & PUF_ACTOR) : (p.id & 0xFFFF) != which)
					continue;
				// Closer than a millisecond no film needs them, but a cut is a place of its own. What a hostile file holds beyond the
				// limit is left out.
				const SSrmXSample* const x = iv->x + p.x_first;
				u32 count	= 0;
				u64 last	= 0;
				for (u32 k = 0; k < p.x_count; ++k)
					if (Wanted(x[k], count, last))
						++count;
				if (block->bytes + sizeof(SRun) + count * sizeof(SSrmXSample) > c_bytes)
					break;
				block->bytes	+= sizeof(SRun) + count * sizeof(SSrmXSample);
				block->runs.push_back(SRun());
				SRun& r		= block->runs.back();
				r.t0		= p.t0_us;
				r.t1		= p.t1_us;
				r.visual	= p.visual;
				r.cls		= p.cls;
				r.x.reserve	(count);
				count		= 0;
				for (u32 k = 0; k < p.x_count; ++k)
					if (Wanted(x[k], count, last))
					{
						r.x.push_back(x[k]);
						++count;
					}
			}
			m_bytes			+= block->bytes;
			block->used		= ++m_clock;
			while (m_bytes > c_bytes)				// ends: the new block alone is within the limit
			{
				SBlock* old = NULL;
				for (int i = 0; i < c_blocks; ++i)
					if (&m_block[i] != block && m_block[i].bytes && (!old || m_block[i].used < old->used))
						old = &m_block[i];
				if (!old)
					break;
				m_bytes		-= old->bytes;
				*old		= SBlock();
			}
		}
		block->used = ++m_clock;
		if (block->epoch != epoch)
			return NULL;
		for (size_t i = 0; i < block->runs.size(); ++i)
			if (Live(block->runs[i].t0, block->runs[i].t1, t) && !block->runs[i].x.empty())
				return &block->runs[i];
		return NULL;
	}

	// A cut behind t0 and not after t1.
	static bool Cut(const SRun& r, u64 t0, u64 t1)
	{
		size_t lo = 0, hi = r.x.size();
		while (lo < hi)
		{
			const size_t mid = (lo + hi) / 2;
			if (r.x[mid].t_us <= t0)
				lo = mid + 1;
			else
				hi = mid;
		}
		for (; lo < r.x.size() && r.x[lo].t_us <= t1; ++lo)
			if (r.x[lo].cut)
				return true;
		return false;
	}

	static bool Move(const SRun& r, u64 t, float pos[3], float rot[4])
	{
		return MoveAt(&r.x[0], u32(r.x.size()), t, pos, rot);
	}

private:
	// Every frame the world drawing asks for the target of each shown key that looks at the actor or a puppet: 256 blocks hold 17 minutes.
	enum { c_blocks = 256, c_bytes = 16 << 20 };		// an honest take needs about 12 MiB
	struct SBlock
	{
		u32 which, epoch, used;				// used 0: empty
		u64 t0, t1;
		size_t bytes;
		std::vector<SRun> runs;
		SBlock() : which(0), epoch(0), used(0), t0(0), t1(0), bytes(0) {}
	};
	// count: of the samples taken before it; last: the time of the last of them.
	static bool Wanted(const SSrmXSample& x, u32 count, u64& last)
	{
		if (count && !x.cut && x.t_us < last + 1000)
			return false;
		last = x.t_us;
		return true;
	}
	SBlock	m_block[c_blocks];
	u32		m_clock;
	size_t	m_bytes;							// of all blocks
};

// ---------------------------------------------------------------------------------------------
// The probe of the encoder, on a thread: it starts a process and writes a few pictures (about a second)
// ---------------------------------------------------------------------------------------------

class CProbe
{
public:
	CProbe() : m_thread(NULL), m_stop(0), m_auto(false), m_done(false), m_good(false)
	{
		ZeroMemory(&m_set, sizeof(m_set));
		m_text[0] = 0;
	}

	// 0: not known yet, 1: there is one (text names it), 2: none (text says why). One parameter set at a time.
	int Ask(const SEncSettings& set, bool any, char* text, int cap)
	{
		if (m_thread && WaitForSingleObject(m_thread, 0) == WAIT_OBJECT_0)
		{
			CloseHandle(m_thread);
			m_thread	= NULL;
			m_done		= true;
		}
		if (m_thread)
			return 0;
		if (!m_done || memcmp(&m_set, &set, sizeof(set)) || m_auto != any)
		{
			m_set		= set;
			m_auto		= any;
			m_done		= m_good = false;
			m_thread	= HANDLE(_beginthreadex(NULL, 0, Work, this, 0, NULL));
			if (m_thread)
				return 0;
			m_done		= true;
			strcpy_s	(m_text, "no thread for the test of the encoder");
		}
		strncpy_s(text, cap, m_text, _TRUNCATE);
		return m_good ? 1 : 2;
	}

	bool Running() const		{ return m_thread != NULL; }

	// The client answers within the limits of Work, as a rule within a second.
	void Clear()
	{
		if (m_thread)
		{
			InterlockedExchange(&m_stop, 1);
			WaitForSingleObject(m_thread, INFINITE);
			CloseHandle(m_thread);
			m_thread = NULL;
			m_stop = 0;
		}
		m_done = false;
	}

private:
	static unsigned __stdcall Work(void* self)
	{
		CProbe& p = *(CProbe*)self;
		wchar_t exe[kEncPathChars];
		const DWORD length	= GetModuleFileNameW(NULL, exe, kEncPathChars);			// the helper lies beside the exe
		wchar_t* const name	= length && length < kEncPathChars ? wcsrchr(exe, L'\\') : NULL;
		const size_t room	= name ? size_t(exe + kEncPathChars - (name + 1)) : 0;
		if (room < 16 || wcscpy_s(name + 1, room, L"srm_encode.exe"))
		{
			strcpy_s(p.m_text, "the path of srm_encode.exe is too long");
			return 0;
		}
		CSrmEncClient client;
		client.SetLimits(10000, 10000);							// a demo that closes waits for this
		SEncSettings set = p.m_set;
		p.m_good = client.Probe(exe, set);
		if (!p.m_good && p.m_auto && !set.hardware && !p.m_stop)		// as the job: software first, then the card
		{
			strncpy_s(p.m_text, client.Error(), _TRUNCATE);
			set.hardware = 1;
			p.m_good = client.Probe(exe, set);
			if (!p.m_good)
				return 0;
		}
		strncpy_s(p.m_text, p.m_good ? client.Encoder() : client.Error(), _TRUNCATE);
		return 0;
	}

	HANDLE			m_thread;
	volatile LONG	m_stop;
	SEncSettings	m_set;
	bool			m_auto, m_done, m_good;
	char			m_text[160];
};

// ---------------------------------------------------------------------------------------------
// Files (H.8)
// ---------------------------------------------------------------------------------------------

struct SFolder { LPCSTR path, extension; size_t limit; };
const SFolder c_folder[eFolderCount] =
{
	{ "demos\\projects\\",				".srproj",	kEdMaxProjectFile },
	{ "demos\\campaths\\",				".srcam",	srmui::kCamMaxFile },
	{ "demos\\",						".ltx",		kEdMaxPresetFile },
	{ "demos\\",						".ltx",		kEdMaxPresetFile },
	{ "demos\\projects\\_recovery\\",	".srproj",	kEdMaxProjectFile },
};

// A name that the system keeps for a device opens that, whatever its extension.
bool device_name(LPCSTR name)
{
	static LPCSTR const names[] = { "con", "prn", "aux", "nul" };
	for (u32 i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
		if (!xr_strcmp(name, names[i]))
			return true;
	return xr_strlen(name) == 4 && (!strncmp(name, "com", 3) || !strncmp(name, "lpt", 3)) && name[3] >= '0' && name[3] <= '9';
}

bool file_path(int folder, LPCSTR name, string_path& out)
{
	if (folder < 0 || folder >= eFolderCount || !srmui::CamNameValid(name) || device_name(name))
		return false;
	string_path base;
	FS.update_path(base, "$app_data_root$", c_folder[folder].path);
	return _snprintf_s(out, _TRUNCATE, "%s%s%s", base, name, c_folder[folder].extension) > 0;
}

bool read_file(LPCSTR path, size_t limit, std::string& out)
{
	out.clear();
	const HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	LARGE_INTEGER size;
	DWORD got = 0;
	bool good = !!GetFileSizeEx(h, &size) && size.QuadPart >= 0 && size.QuadPart <= s64(limit);
	if (good && size.QuadPart)
	{
		out.resize(size_t(size.QuadPart));
		good = ::ReadFile(h, &out[0], DWORD(out.size()), &got, NULL) && got == out.size();
	}
	CloseHandle(h);
	if (!good)
		out.clear();
	return good;
}

// What stood there stays until the new text is whole on the disk: the data too, before the file takes the name.
bool write_file(LPCSTR path, const std::string& text)
{
	string_path part;
	if (_snprintf_s(part, _TRUNCATE, "%s.tmp", path) < 0)
		return false;
	const HANDLE h = CreateFileA(part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	DWORD put = 0;
	const bool good = ::WriteFile(h, text.data(), DWORD(text.size()), &put, NULL) && put == text.size() && FlushFileBuffers(h);
	CloseHandle(h);
	if (good && MoveFileExA(part, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		return true;
	DeleteFileA(part);
	return false;
}

// A file of the user that a new one would take the place of: it becomes <name>_old<n>. new_name may be NULL.
bool aside(int folder, LPCSTR path, LPCSTR name, char (*new_name)[64] = NULL)
{
	if (new_name)
		strncpy_s(*new_name, name, _TRUNCATE);
	if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
		return true;
	string_path base, to;
	FS.update_path(base, "$app_data_root$", c_folder[folder].path);
	for (int n = 1; n < 1000; ++n)
	{
		_snprintf_s(to, _TRUNCATE, "%s%s_old%d%s", base, name, n, c_folder[folder].extension);
		if (GetFileAttributesA(to) != INVALID_FILE_ATTRIBUTES)
			continue;
		if (!MoveFileA(path, to))
			return false;
		Msg("%s the file that stood there is kept: %s_old%d%s", c_log, name, n, c_folder[folder].extension);
		if (new_name)
			_snprintf_s(*new_name, _TRUNCATE, "%s_old%d", name, n);
		return true;
	}
	return false;
}

// ---------------------------------------------------------------------------------------------
// The model
// ---------------------------------------------------------------------------------------------

class CSessionModel : public IEdModel, private IMixDemo
{
public:
	virtual const char* EffectsStatus() const { return srmd::EffectorStatus(); }
	CSessionModel() : m_there(false), m_want(0), m_hud(0), m_weapon(true), m_sound(false), m_preview(NULL),
		m_preview_us(-1), m_starting(false), m_free_mib(0), m_largest_mib(0)
	{
		m_refused[0] = 0;
		ZeroMemory(&m_info, sizeof(m_info));
	}

	// The demo is open and its first level is there.
	void Attach()
	{
		ISrmDemoReader& reader	= Session().Reader();
		SSrmDemoInfo info;
		reader.Info				(info);
		ZeroMemory				(&m_info, sizeof(m_info));
		strncpy_s				(m_info.name, Session().Name(), _TRUNCATE);
		CopyMemory				(m_info.take_id, info.take_id, sizeof(m_info.take_id));
		m_info.length_us		= s64(info.length_us);
		m_info.sealed_us		= info.state == ST_CLOSED ? m_info.length_us : _min(s64(info.last_seal_us), s64(m_info.length_us));
		m_info.tas				= SRMDemoToolFeatures(info.features) ? eTasUsed : (info.flavour & SRMD_FLAVOUR_TAS_CAPABLE) ? eTasBuiltIn : eTasNotBuiltIn;
		m_info.checked			= info.checked;
		m_info.state			= info.state == ST_CLOSED ? eFileClosed : info.state == ST_NOT_CLOSED ? eFileNotClosed : eFileAltered;
		strcpy_s				(m_info.status, info.state == ST_CLOSED ? "consistent" : info.state == ST_NOT_CLOSED ? "not closed" : "altered");
		m_info.frame_us			= 1000000.f / 60;

		m_segments.resize		(reader.SegmentCount());
		m_epochs.resize			(m_segments.size());
		for (u32 i = 0; i < m_segments.size(); ++i)
		{
			SSrmSegment s;
			reader.Segment		(i, s);
			SEdSegment& to		= m_segments[i];
			ZeroMemory			(&to, sizeof(to));
			to.kind				= int(s.kind);
			to.t0_us			= s64(s.t0_us);
			to.t1_us			= s64(s.t1_us);
			strncpy_s			(to.level, s.level, _TRUNCATE);
			to.installed		= s.kind != SEG_LEVEL || (s.level[0] && pApp->Level_ID(s.level) >= 0);
			m_epochs[i]			= s.epoch;
		}
		m_marks.resize			(reader.MarkCount());
		for (u32 i = 0; i < m_marks.size(); ++i)
		{
			SSrmMark s;
			reader.Mark			(i, s);
			SEdMark& to			= m_marks[i];
			ZeroMemory			(&to, sizeof(to));
			to.t_us				= s64(s.t_us);
			to.kind				= int(s.kind);
			to.unsealed			= s.unsealed != 0;
			srmd::FillNames		(s.text, Core.UserName, Core.CompName, to.text, sizeof(to.text));	// a save of %user% is one of this machine's account (F.9)
		}
		m_tracks.Clear			();
		m_free_mib				= 0;
		m_want					= s64(Session().Time());
		m_refused[0]			= 0;
		m_there					= true;
		m_sound					= false;
		m_preview				= SRMSoundPreviewCreate();
	}

	void Detach()
	{
		if (m_preview)
			m_preview->Release();
		m_preview				= NULL;
		m_preview_us			= -1;
		m_probe.Clear			();
		m_there					= false;
		m_tracks.Clear			();
		m_segments.clear		();
		m_epochs.clear			();
		m_marks.clear			();
	}

	s64  Want() const			{ return m_want; }
	void Stands(s64 t_us)		{ m_want = t_us; }		// the session refused to go on
	u32  Hud() const			{ return m_hud; }
	bool Weapon() const			{ return m_weapon; }
	bool Starting() const		{ return m_starting; }	// a job, by a command of the shell

	void SilencePreview()
	{
		if (m_preview_us < 0)
			return;
		const SMixListener silent = {};
		m_preview->Frame(this, 0, silent, false, false);
		m_preview_us = -1;
	}

	void Preview(const SEdState& state, const SSrmRenderCamera* camera, bool recorded)
	{
		const s64 t = state.play.t_us;		// the playhead advances even when a freeze shot holds the world
		if (!m_preview || !m_there || !m_sound || !state.play.playing || state.play.direction <= 0 ||
			state.play.speed != 1 || state.drag.kind == eDragPlayhead || t < 0 || t >= m_info.length_us ||
			t > INT64_MAX / 65536 - 1000000)	// leave room for the preview queue in Q16 time
		{
			SilencePreview();
			return;
		}
		if (!camera)
		{
			const size_t lo = SegmentsTo(t);
			if (!lo || (m_segments[lo - 1].kind != eSegSequence && m_segments[lo - 1].kind != eSegMenu) ||
				!EdInSegment(m_segments[lo - 1], lo == m_segments.size(), t))
			{
				SilencePreview();
				return;
			}
		}
		if (t < m_preview_us)				// a loop back, even one shorter than the mixer's drift tolerance
			SilencePreview();
		SMixListener listener = {};
		if (camera)
		{
			CopyMemory(listener.pos, &camera->position, sizeof(listener.pos));
			CopyMemory(listener.dir, &camera->direction, sizeof(listener.dir));
			CopyMemory(listener.up, &camera->top, sizeof(listener.up));
		}
		else							// a recorded film or menu without a world camera
		{
			listener.dir[2] = 1.f;
			listener.up[1] = 1.f;
		}
		listener.master = 1.f;				// the sound device already applies the master gain
		m_preview->Frame(this, t * 65536, listener, camera && recorded, true);
		m_preview_us = t;
	}

	// Facts ------------------------------------------------------------------------------------------------------------
	void	Info		(SEdInfo& out) const override				{ out = m_info; }
	int		SegmentCount() const override							{ return int(m_segments.size()); }
	void	Segment		(int i, SEdSegment& out) const override
	{
		if (i >= 0 && i < int(m_segments.size()))
			out = m_segments[i];
		else
			ZeroMemory(&out, sizeof(out));
	}
	int		MarkCount	() const override							{ return int(m_marks.size()); }
	void	Mark		(int i, SEdMark& out) const override
	{
		if (i >= 0 && i < int(m_marks.size()))
			out = m_marks[i];
		else
			ZeroMemory(&out, sizeof(out));
	}
	int64_t	ShownTime	() const override							{ return m_there ? s64(Session().Time()) : 0; }
	int64_t	DemoOfFile	(int64_t file_us) const override			{ return m_there && file_us >= 0 ? s64(Session().Reader().PacedUs(u64(file_us))) : file_us; }
	int64_t	FileOfDemo	(int64_t demo_us) const override			{ return m_there && demo_us >= 0 ? s64(Session().Reader().FileUs(u64(demo_us))) : demo_us; }
	int64_t	PictureTime	(int64_t t_us) const override				{ return m_there && t_us >= 0 ? s64(Session().PictureAt(u64(t_us))) : t_us; }
	int		PointLimit	() const override							{ return g_srm_demos_shotpath_limit; }
	bool	Busy		(float* percent) const override
	{
		if (percent)
			*percent = 0.f;
		return m_there && !Session().Showing();
	}

	bool	Actor		(int64_t t_us, SEdActor& out) const override
	{
		ZeroMemory		(&out, sizeof(out));
		u32 epoch;
		float rot[4];
		if (!Here(t_us, epoch))
			return false;
		const CTracks::SRun* r = m_tracks.At(CTracks::c_actor, epoch, u64(t_us));
		if (!r || !CTracks::Move(*r, u64(t_us), out.pos, rot))
			return false;
		Fquaternion q;
		Fmatrix m;
		q.set			(rot[3], rot[0], rot[1], rot[2]);		// w first
		m.rotation		(q);
		out.yaw			= atan2f(m.k.x, m.k.z) * c_degrees;
		out.pitch		= atan2f(-m.k.y, _sqrt(m.k.x * m.k.x + m.k.z * m.k.z)) * c_degrees;
		// Over a tenth of a second; none across a cut (a teleport): that is no speed.
		const u64 half = 50000, t0 = u64(t_us) > half ? u64(t_us) - half : 0, t1 = u64(t_us) + half;
		float a[3], b[3];
		if (!CTracks::Cut(*r, t0, t1) && CTracks::Move(*r, t0, a, rot) && CTracks::Move(*r, t1, b, rot))
			for (int i = 0; i < 3; ++i)
				out.vel[i] = (b[i] - a[i]) * 10.f;
		out.present		= true;
		return true;
	}

	void	CameraSpan	(int64_t t_us, int64_t reach_us, int64_t& t0_us, int64_t& t1_us) const override
	{
		u32 epoch;
		u64 t0 = u64(t_us), t1 = u64(t_us);
		const bool here	= Here(t_us, epoch);
		if (here)
			Session().Reader().CameraSpan(u64(t_us), u64(_max(reach_us, int64_t(0))), t0, t1);
		t0_us			= s64(t0);
		t1_us			= s64(t1);
		if (!here)
			return;
		// The reader goes on over a sequence; RecCamera of this model ends at the segment, and so does the span.
		const SEdSegment& s = m_segments[SegmentsTo(t_us) - 1];
		t0_us			= _max(t0_us, s.t0_us);
		t1_us			= _max(t_us, _min(t1_us, s.t1_us - 1));
	}

	// The times lie a tenth of a second apart: the cut is in the block of one of them.
	bool	ActorCut	(int64_t t0_us, int64_t t1_us) const override
	{
		const s64 at[2]	= { t0_us, t1_us };
		for (int k = 0; k < 2; ++k)
		{
			u32 epoch;
			const CTracks::SRun* r = Here(at[k], epoch) ? m_tracks.At(CTracks::c_actor, epoch, u64(at[k])) : NULL;
			if (!r)
				return true;
			if (CTracks::Cut(*r, u64(t0_us), u64(t1_us)))
				return true;
		}
		return false;
	}

	bool	RecCamera	(int64_t t_us, SEdRecCamera& out) const override
	{
		ZeroMemory		(&out, sizeof(out));
		u32 epoch;
		SSrmCamSample c;
		if (!Here(t_us, epoch) || !Session().Reader().Camera(u64(t_us), c))
			return false;
		Fmatrix m;										// right, top and direction are its rows (CSrmSession::PlaceCamera)
		m.rotation		(c.rot);
		CopyMemory		(out.pos, &c.pos, sizeof(out.pos));
		CopyMemory		(out.dir, &m.k, sizeof(out.dir));
		CopyMemory		(out.top, &m.j, sizeof(out.top));
		out.fov			= c.fov;
		out.aspect		= c.aspect;
		out.present		= true;
		return true;
	}

	// A puppet is named by its model and the low 16 bits of its id, which the recorder counts up over the take: another take
	// that has another model under that number has no such target.
	bool	Target		(int kind, const char* name, int ordinal, int64_t t_us, float out[3]) const override
	{
		u32 epoch;
		float rot[4];
		if ((kind != srmui::eLookActor && kind != srmui::eLookPuppet) || !Here(t_us, epoch))
			return false;
		const CTracks::SRun* r = m_tracks.At(kind == srmui::eLookActor ? CTracks::c_actor : u32(ordinal) & 0xFFFF, epoch, u64(t_us));
		if (!r || !CTracks::Move(*r, u64(t_us), out, rot))
			return false;
		if (kind == srmui::eLookPuppet)
		{
			LPCSTR const visual = Visual(r->visual);
			if (!visual || !name || _stricmp(visual, name))
				return false;
		}
		out[1]			+= Middle(r->cls);
		return true;
	}

	bool	Pick		(const float origin[3], const float dir[3], int64_t t_us, SEdPick& out) const override
	{
		ZeroMemory		(&out, sizeof(out));
		u32 epoch;
		if (!Here(t_us, epoch) || !Session().WorldShown())
			return false;
		const float far_away = 1000.f;
		float best		= RayStatic(origin, dir, far_away);
		if (best < far_away)
			out.kind	= ePickPoint;
		const Fvector o = { origin[0], origin[1], origin[2] }, d = { dir[0], dir[1], dir[2] };
		const xr_vector<play::CSrmPuppet*>& list = play::Puppets().List();
		for (u32 i = 0; i < list.size(); ++i)
		{
			const play::CSrmPuppet& p = *list[i];
			const float hit = play::RayPuppet(p, o, d);
			const bool actor = !!(p.m_flags & PUF_ACTOR);
			LPCSTR const visual = actor ? "actor" : Visual(p.m_visual_dict);
			if (hit < 0.f || hit >= best || !visual || xr_strlen(visual) >= sizeof(out.name))
				continue;
			best		= hit;
			out.kind	= actor ? ePickActor : ePickPuppet;
			out.ordinal	= actor ? 0 : int(p.m_id & 0xFFFF);
			strcpy_s	(out.name, visual);
		}
		if (out.kind == ePickNothing)
			return false;
		for (int i = 0; i < 3; ++i)
			out.point[i] = origin[i] + dir[i] * best;
		out.distance	= best;
		return true;
	}

	float	RayStatic	(const float origin[3], const float dir[3], float max_dist) const override
	{
		const Fvector o = { origin[0], origin[1], origin[2] }, d = { dir[0], dir[1], dir[2] };
		return play::RayWorld(o, d, max_dist, false);
	}

	// Commands ---------------------------------------------------------------------------------------------------------
	void	Show		(int64_t t_us) override
	{
		const s64 t		= clampr(s64(t_us), s64(0), s64(m_info.length_us)), step = t - m_want;
		m_want			= t;
		// The clock of the shell moves by at most a quarter of a second at eight times the speed.
		if (EditorShell().State().play.playing && step >= -2000000 && step <= 2000000)
			Session().Play	(u64(t));
		else
			Session().Seek	(u64(t));
	}
	void	SetHud		(uint32_t group_mask, bool weapon_model) override	{ m_hud = group_mask; m_weapon = weapon_model; }
	void	SetSound	(bool on) override
	{
		m_sound = on;
		if (!on)
			SilencePreview();
	}

	// The job ----------------------------------------------------------------------------------------------------------
	void	StartRender	(const SEdProject& p, int range, const SEdRenderParams& r) override
	{
		SilencePreview();
		string256 why;
		m_refused[0]	= 0;
		m_starting		= true;
		if (!play::RenderStart(p, range, r, why))
			strncpy_s	(m_refused, why, _TRUNCATE);
		m_starting		= false;
	}
	void	CancelRender() override		{ play::RenderCancel("cancelled"); }
	void	Job			(SEdJob& out) const override
	{
		if (m_refused[0])
		{
			ZeroMemory	(&out, sizeof(out));
			strcpy_s	(out.message, m_refused);
			return;
		}
		play::RenderState(out);
		if (!out.running && out.message[0] && play::RenderFile()[0])
		{
			char text[sizeof(out.message)];
			strcpy_s	(text, out.message);
			_snprintf_s	(out.message, _TRUNCATE, "%s: %s", play::RenderFile(), text);
		}
	}
	void	RenderCheck	(const SEdProject& p, int range, const SEdRenderParams& r, SEdRenderCheck& out) override;
	// Single pictures and the check panel are not in version 1 (H); the editor does not offer them.
	void	StartFrame	(const SEdProject&, int, int64_t, const SEdRenderParams&) override	{ strcpy_s(m_refused, "this version writes no single pictures"); }
	void	StartCheck	() override											{}
	bool	CheckText	(char* out, size_t cap) const override
	{
		strcpy_s		(out, cap, "The browser of the demos checks a file.");
		return true;
	}

	// Files ------------------------------------------------------------------------------------------------------------
	bool	ReadFile	(int folder, const char* name, std::string& out) override
	{
		string_path path;
		return file_path(folder, name, path) && read_file(path, c_folder[folder].limit, out);
	}

	bool	WriteFile	(int folder, const char* name, const std::string& text, bool quiet = false) override
	{
		string_path path;
		if (!file_path(folder, name, path))
			return false;
		if (text.empty())									// the shell's way to take a recovery copy away
			return DeleteFileA(path) || GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
		string_path base;
		static LPCSTR const above[] = { "demos", "demos\\projects" };
		for (int i = 0; i < 2; ++i)
			if (!i || folder == eFolderRecovery)
			{
				FS.update_path	(base, "$app_data_root$", above[i]);
				CreateDirectoryA(base, NULL);
			}
		FS.update_path	(base, "$app_data_root$", c_folder[folder].path);
		CreateDirectoryA(base, NULL);
		if ((folder == eFolderProjects && !Keep(path, name)) || !write_file(path, text))
			return false;
		if (!quiet)
			Msg			("%s wrote %s%s%s", c_log, c_folder[folder].path, name, c_folder[folder].extension);
		return true;
	}

	int		ListFiles	(int folder, char names[][64], int cap) override
	{
		if (folder < 0 || folder >= eFolderCount || cap <= 0)
			return 0;
		string_path pattern;
		FS.update_path	(pattern, "$app_data_root$", c_folder[folder].path);
		strcat_s		(pattern, "*");
		strcat_s		(pattern, c_folder[folder].extension);
		std::vector<std::string> found;
		WIN32_FIND_DATAA data;
		const HANDLE h	= FindFirstFileA(pattern, &data);
		if (h == INVALID_HANDLE_VALUE)
			return 0;
		const size_t tail = strlen(c_folder[folder].extension);
		do
		{
			const size_t n = strlen(data.cFileName);
			if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || n <= tail || _stricmp(data.cFileName + n - tail, c_folder[folder].extension))
				continue;
			std::string name(data.cFileName, n - tail);
			for (size_t i = 0; i < name.size(); ++i)
				if (name[i] >= 'A' && name[i] <= 'Z')
					name[i] = char(name[i] + 'a' - 'A');
			if (srmui::CamNameValid(name.c_str()))
				found.push_back(name);
		}
		while (found.size() < 4096 && FindNextFileA(h, &data));
		FindClose		(h);
		std::sort		(found.begin(), found.end());
		int count		= 0;
		for (; count < cap && count < int(found.size()); ++count)
			strncpy_s	(names[count], 64, found[count].c_str(), _TRUNCATE);
		return count;
	}

	int64_t	FileTime	(int folder, const char* name) override
	{
		string_path path;
		WIN32_FILE_ATTRIBUTE_DATA data;
		if (!file_path(folder, name, path) || !GetFileAttributesExA(path, GetFileExInfoStandard, &data))
			return 0;
		return s64(u64(data.ftLastWriteTime.dwHighDateTime) << 32 | data.ftLastWriteTime.dwLowDateTime);
	}

	bool	Aside		(int folder, const char* name, char (&to)[64]) override
	{
		string_path path;
		return file_path(folder, name, path) && aside(folder, path, name, &to);
	}

	void	CloseDemo	() override		{ SilencePreview(); }	// SEdFrameOut::close closes the session

private:
	const SSrmInterval* IntervalAt(uint64_t t_us) override
	{
		const SSrmInterval* iv = NULL;
		if (m_there)
			Session().Reader().Interval(t_us, &iv);
		return iv;
	}

	const char* SoundName(uint32_t dict) override
	{
		u32 kind = 0;
		LPCSTR const name = m_there ? Session().Reader().DictString(dict, &kind) : NULL;
		return kind == DK_SOUND ? name : NULL;
	}

	SMixScene SoundScene(uint64_t t_us, uint64_t& until_us) override
	{
		return Session().SoundScene(t_us, until_us);
	}

	uint64_t PauseFromUs() const override { return Session().PauseFromUs(); }

	// snd_volume_eff and snd_volume_music as they are now, not as they were recorded.
	bool Volumes(float& effects, float& music) const override
	{
		effects		= psSoundVEffects;
		music		= psSoundVMusic;
		return true;
	}

	// How many segments begin at t or before.
	size_t	SegmentsTo	(int64_t t_us) const
	{
		size_t lo = 0, hi = m_segments.size();
		while (lo < hi)
		{
			const size_t mid = (lo + hi) / 2;
			if (m_segments[mid].t0_us <= t_us)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo;
	}

	// The level segment of t, or the sequence over a level, when its level is the loaded one. A render job asks for
	// cameras beyond a level switch too (its sound runs ahead); where a recorded camera stands does not depend on the
	// loaded level.
	bool	Here		(int64_t t_us, u32& epoch) const
	{
		const size_t lo = SegmentsTo(t_us);
		if (!m_there || !lo || t_us < 0)
			return false;
		const SEdSegment& s = m_segments[lo - 1];
		if (!EdRecordedCameraSegment(s) || !EdInSegment(s, lo == m_segments.size(), t_us))
			return false;
		epoch = m_epochs[lo - 1];
		return play::RenderRunning() || (Session().Showing() && !_stricmp(s.level, Session().LevelName()));
	}

	static LPCSTR Visual(u32 dict)
	{
		u32 kind = 0;
		LPCSTR const name = Session().Reader().DictString(dict, &kind);
		return kind == DK_VISUAL ? name : NULL;
	}

	static float Middle(u32 cls)
	{
		return cls == PC_ACTOR || cls == PC_STALKER ? 1.2f : cls == PC_MONSTER ? 0.6f : cls == PC_VEHICLE ? 1.f : 0.1f;
	}

	// A save writes over the project of this take only. One that cannot be read, or that belongs to another take of the same
	// name, goes aside first.
	bool Keep(LPCSTR path, LPCSTR name) const
	{
		if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
			return true;
		std::string text;
		SEdProject old;
		srmui::SCamFileError error;
		if (read_file(path, kEdMaxProjectFile, text) && EdProjectParse(text.data(), text.size(), old, error) &&
				!memcmp(old.take_id, m_info.take_id, sizeof(old.take_id)))
			return true;
		return aside	(eFolderProjects, path, name);
	}

	bool						m_there;
	SEdInfo						m_info;
	std::vector<SEdSegment>		m_segments;
	std::vector<u32>			m_epochs;			// of the segments
	std::vector<SEdMark>		m_marks;
	s64							m_want;				// what the shell shows
	u32							m_hud;
	bool						m_weapon;
	bool						m_sound;
	ISrmSoundPreview*			m_preview;
	s64							m_preview_us;		// last feed, or -1 while silent
	char						m_refused[160];		// why the last start did not happen
	bool						m_starting;
	int							m_free_mib, m_largest_mib;	// as the last walk through the address space found them
	mutable CTracks				m_tracks;
	CProbe						m_probe;
};

// I.1 and I.5: what is known before a job starts.
void CSessionModel::RenderCheck(const SEdProject& p, int range, const SEdRenderParams& r, SEdRenderCheck& out)
{
	ZeroMemory			(&out, sizeof(out));
	out.frames			= EdRenderFrames(p, range, r);
	double bytes = 0, seconds = 0;
	EdRenderEstimate	(r, out.frames, bytes, seconds);
	out.est_bytes		= s64(bytes);
	out.est_seconds		= float(seconds);

	if (!m_free_mib || !m_probe.Running())				// the dialog asks in every frame while the probe runs
	{
		u64 free_bytes	= 0;
		SIZE_T largest	= 0;
		MEMORY_BASIC_INFORMATION info;
		for (const u8* at = NULL; VirtualQuery(at, &info, sizeof(info)) == sizeof(info); )
		{
			if (info.State == MEM_FREE)
			{
				free_bytes	+= info.RegionSize;
				largest		= _max(largest, info.RegionSize);
			}
			const u8* const next = (const u8*)info.BaseAddress + info.RegionSize;
			if (next <= at)
				break;
			at			= next;
		}
		m_free_mib		= int(free_bytes >> 20);
		m_largest_mib	= int(largest >> 20);
	}
	out.free_mib		= m_free_mib;
	out.largest_mib		= m_largest_mib;
	out.video_mib		= HW.pDevice ? int(HW.pDevice->GetAvailableTextureMem() >> 20) : 0;
	// One block: the mapping to the encoder (three NV12 pictures, two seconds of sound) or one picture of 32 bits.
	const bool pictures	= r.output == eOutTga;
	const s64 pixels	= s64(r.width) * r.height, block = pictures ? pixels * 4 : pixels * 3 / 2 * 3 + 2 * 48000 * 4;
	const int need		= int(block >> 20) + 64;
	out.memory			= out.free_mib >= 400 && out.largest_mib >= need ? 1 : 2;
	if (out.memory == 2)
		_snprintf_s		(out.message, _TRUNCATE, "Not enough memory left in the game: choose a smaller size, or restart the game and open the demo first");

	if (pictures)
	{
		out.encoder		= 1;
		strcpy_s		(out.encoder_name, "TGA pictures");
		return;
	}
	if (r.output != eOutMp4 || r.supersample != 1)
	{
		out.encoder		= 2;
		strcpy_s		(out.message, r.output != eOutMp4 ? "This version writes mp4 files and TGA pictures" : "This version has no supersampling: sub-frames with jitter smooth the edges");
		return;
	}
	SEncSettings set;
	ZeroMemory			(&set, sizeof(set));
	set.width			= u32(r.width);
	set.height			= u32(r.height);
	set.fps_num			= u32(r.fps_num);
	set.fps_den			= u32(r.fps_den);
	set.codec			= r.codec == eCodecHevc ? ENC_HEVC : ENC_H264;
	set.hardware		= r.codec == eCodecHevc || r.encoder == eEncoderHardware ? 1 : 0;
	set.container		= r.container == eContainerFragmented ? ENC_FRAGMENTED_MP4 : ENC_MP4;
	set.rate_mode		= r.rate_mode == eRateQuality ? ENC_QUALITY : ENC_MEAN_BITRATE;
	set.qp				= u32(r.qp);
	set.bitrate_kbps	= u32(r.bitrate_kbps);
	set.gop_frames		= u32(clampr(s64(r.gop_ms) * r.fps_num / (s64(_max(r.fps_den, 1)) * 1000), s64(1), s64(2400)));
	set.profile			= r.profile == eProfileMain ? 77 : 100;
	set.audio_rate		= r.audio == eAudioAac ? u32(r.audio_rate) : 0;
	set.audio_kbps		= u32(r.audio_kbps);
	char text[160];
	text[0]				= 0;
	if (const char* wrong = EncSettingsError(set))
	{
		out.encoder		= 2;
		strncpy_s		(text, wrong, _TRUNCATE);
	}
	else
		out.encoder		= m_probe.Ask(set, r.encoder == eEncoderAuto, text, sizeof(text));
	if (out.encoder == 1)
		strncpy_s		(out.encoder_name, text, _TRUNCATE);
	else if (out.encoder == 2 && out.memory == 1)
		strncpy_s		(out.message, text, _TRUNCATE);
}

// ---------------------------------------------------------------------------------------------
// The host
// ---------------------------------------------------------------------------------------------

class CEditorHost : public ISrmFrameHost
{
public:
	CEditorHost() : m_closing(false), m_input(false)	{ ZeroMemory(&m_camera, sizeof(m_camera)); }

	void Begin()		{ m_closing = m_input = false; ZeroMemory(&m_camera, sizeof(m_camera)); }

	void End()
	{
		EditorClose		();							// the shell writes its recovery copy here, while the model still answers
		PluginFree		();							// before the game is free again: no take may see the DLL
		m_model.Detach	();
		g_ed_extras		= true;
		m_input			= false;
	}

	virtual void PlanFrame(SSrmFramePlan& plan)
	{
		play::CSrmSession& s = Session();
		ZeroMemory		(&m_camera, sizeof(m_camera));
		const bool menu	= MainMenu() && MainMenu()->IsActive();
		if (!s.Showing() || m_closing || menu)
		{
			m_model.SilencePreview();
			RenderSetLists	(NULL);
			if (EditorIsOpen() && m_input && !menu)	// what is pressed while a level loads belongs to nothing
			{
				SEdFrameIn in	= {};
				InputFrame		(EditorShell().Keys(), false, in);
			}
			s.SetSpeed		(0.f);
			s.PlanFrame		(plan);
			return;
		}
		if (!EditorIsOpen())
		{
			g_ed_extras		= false;				// what version 1 does not offer (H)
			m_model.Attach	();
			EditorOpen		(m_model);
			m_input			= true;
			Msg				("%s open on '%s'", c_log, s.Name());
			PluginLoad		(s.Path(), m_model);
		}
		else if (!m_input)							// after a render job, which had the window for itself
		{
			InputAttach		();
			m_input			= true;
			EditorShell().Plugin().Pause(false);
		}
		s.SetSpeed		(0.f);						// the shell owns the clock
		if (s64(s.Time()) != m_model.Want())		// a job left it somewhere else
			s.Seek		(u64(m_model.Want()));

		const EEditorFrame frame = EditorFrame(m_camera);
		if (frame != eEditorGoesOn)
		{
			m_model.SilencePreview();
			m_closing	= true;
			RenderSetLists	(NULL);
			s.Close		(frame == eEditorClosed ? "by the user" : "the interface cannot be drawn");
			s.PlanFrame	(plan);
			return;
		}
		if (play::RenderRunning())					// started in this frame: from the next one on its host stands here
		{
			GoAside		();
			s.PlanFrame	(plan);
			return;
		}
		s.SetHud		(m_model.Hud());
		s.SetHudModel	(m_model.Weapon());
		PlaceHud		(EditorShell().Project());
		s.SetView		(CameraKind() == srmui::eShotFirst ? play::eViewRecorded : play::eViewFree);
		s.PlanFrame		(plan);
		if (EditorShell().State().effects_bypass)
			plan.flags |= SRM_FRAME_FX_BYPASS;
		else if (plan.flags & SRM_FRAME_WORLD)
			plan.effectors = EditorShell().Project().effectors;
		if (!s.Showing())
			m_model.SilencePreview();
		if (s64(s.Time()) != m_model.Want())		// play would change the level again too soon (G.7)
		{
			CEdShell& shell	= EditorShell();
			shell.State().play.playing	= false;
			m_model.SilencePreview();
			shell.State().play.t_us		= s64(s.Time());
			m_model.Stands	(s64(s.Time()));
			SEdMessage told;
			told.text	= "Play stops: the next level comes too soon after the last one. Press play again to go on";
			told.kind	= 1;
			shell.Ctx().messages.push_back(told);
		}
	}

	// A job has the window and the keys for itself.
	void GoAside()
	{
		m_model.SilencePreview();
		RenderSetLists	(NULL);
		InputDetach		();
		m_input			= false;
		EditorShell().Plugin().Pause(true);
	}

	virtual BOOL BeginShow(SSrmRenderCamera& camera)
	{
		if (!Session().BeginShow(camera))
		{
			m_model.SilencePreview();
			return FALSE;
		}
		const bool editor_camera = m_camera.aspect > 0.f && Session().WorldShown();
		if (editor_camera)
		{
			const float far_plane	= camera.far_plane;
			camera					= m_camera;
			camera.far_plane		= far_plane;
		}
		if (EditorIsOpen() && m_input && !m_closing && !play::RenderRunning() && Device.b_is_Ready && !Device.Paused() &&
			!(MainMenu() && MainMenu()->IsActive()))
		{
			const bool world_camera = Session().WorldShown() && camera.aspect > 0.f;
			const int kind = CameraKind();
			const bool recorded = kind == srmui::eShotFirst ||
				(editor_camera && (kind == srmui::eShotFollow || kind == srmui::eShotThird));
			// Preview may evict decoded intervals. The picture's consumers fetch their interval from the reader.
			m_model.Preview(EditorShell().State(), world_camera ? &camera : NULL, recorded);
		}
		else
			m_model.SilencePreview();
		return TRUE;
	}

	virtual void AfterRender()		{ Session().AfterRender(); }

	CSessionModel		m_model;

private:
	// EdCamera's shot and fallback order for the recorded HUD and listener, but at the playhead also on a held picture.
	static int CameraKind()
	{
		const SEdState& s	= EditorShell().State();
		const SEdProject& p	= EditorShell().Project();
		const int shot = s.view.active == eViewPath ? EdShotAt(p, s.play.t_us) : -1;
		return EdCameraKind(s.view.active, p, s.play.t_us, shot);
	}

	bool				m_closing;
	bool				m_input;					// the receiver is ours
	SSrmRenderCamera	m_camera;
};

CEditorHost& host()
{
	static CEditorHost s;
	return s;
}

}	// namespace model_detail

void PlaceHud(const SEdProject& p)
{
	play::CSrmSession::SHudPlace place[3];
	for (int i = 0; i < 3; ++i)
	{
		place[i].scale	= p.hud_xf[i].scale;
		place[i].x		= p.hud_xf[i].x;
		place[i].y		= p.hud_xf[i].y;
	}
	play::Session().SetHudPlace(place);
}

IEdModel& SessionModel()	{ return model_detail::host().m_model; }

// The shell starts a job in the middle of its frame: it has written the copy, and PlanFrame lets go behind that frame. The
// console command srm_demos_render comes from anywhere, and the job's host stands before the editor's from now on.
void EditorJobStarted()
{
	model_detail::CEditorHost& h = model_detail::host();
	if (!EditorIsOpen() || h.m_model.Starting())
		return;
	CEdShell& shell = EditorShell();
	if (shell.Ctx().dirty)
	{
		EdWriteRecovery(shell.Project(), h.m_model, shell.Ctx());
		Msg("! srm_demos_render: the project in the editor has unsaved changes: they are not in the film, which is made from the saved file");
	}
	h.GoAside();
}

void KeysReset()
{
	using namespace model_detail;
	srmui::SKeyTable keys;
	srmui::DefaultKeys(EdActions(), keys);
	string_path path;
	const bool good = file_path(eFolderKeys, kEdKeysFile, path) && aside(eFolderKeys, path, kEdKeysFile) &&
		host().m_model.WriteFile(eFolderKeys, kEdKeysFile, srmui::WriteKeys(EdActions(), keys));
	if (!good)
		Msg("! srm_demos_keys_reset: demos\\%s.ltx cannot be written", kEdKeysFile);
	else if (EditorIsOpen())
		EditorShell().Keys() = keys;
}

bool EditorOpenDemo(const wchar_t* path, LPCSTR name, LPCSTR giver)
{
	play::GuardCommands();
	return play::Session().OpenForEditor(path, name, &model_detail::host(), giver);
}

void SessionBegins()
{
	model_detail::host().Begin();
	BrowserHandOver();
}

void SessionEnds()
{
	model_detail::host().End();
}

void SessionOver(LPCSTR name, LPCSTR why)
{
	BrowserBack(name, why);
}

}}
