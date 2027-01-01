// The session of an open demo (SrmSession.h, design 2026-12-14-srm-demos, G.1 to G.4, G.7). Part of SrmGameUnitPlay.cpp.

#include "SrmSession.h"
#include "SrmPuppets.h"
#include "SrmFx.h"
#include "SrmShots.h"
#include "SrmDemoLevel.h"
#include "SrmPlayRender.h"
#include "../ed/SrmEdHost.h"
#include "../../MainMenu.h"
#include "../../../Environment.h"
#include "../../ui/UIMessageBox.h"
#include "../../game_base_space.h"
#include "../../xr_level_controller.h"
#include "../../../x_ray.h"
#include "../../../XR_IOConsole.h"
#include "../../../render.h"
#include "../../../fbasicvisual.h"
#include "../../../resourcemanager.h"
#include "../../../xrTheora_Surface.h"
#include "../../../srm_demo/SRMDemoFacts.h"
#include "../../../srm_demo/SRMDraw2D.h"
#include "../../../srm_demo/crypto/SrmCrypto.h"
#include "../../../srm_demo/format/SrmIndex.h"
#include "../../../srm_demo/format/SrmStructure.h"
#include <process.h>

u32 GameID();
extern void (*g_srm_hud_draw)(u32 pass);	// HUDManager.cpp

namespace srmd { namespace play {

namespace session_detail {

LPCSTR const	c_log			= "srm demo:";
LPCSTR const	c_owner			= "srm_demos_editor";	// the recorder and the TAS side know the player by this name (G.1)
const u32		c_step_us		= 100000;				// longest step of one picture
const u32		c_preload_us	= 100000;				// per loading frame
const u32		c_key_us		= 4000000;				// distance of two key groups
const u64		c_ahead_us		= 600000000;			// the names of this much of the segment are loaded with the level
const u32		c_names_told	= 20;					// missing names in the log, per level and kind
const u32		c_light_textures	= 32;				// of lamps and torches, loaded with the level
const u32		c_names_ahead	= 512;					// names loaded with the level: a real one has up to 150, a file may name them all
const u64		c_stay_us		= 2000000;				// real time that play leaves from a level that is ready to the next one
const u32		c_no_segment	= u32(-1);
const u64		c_list_unknown	= u64(-1) - 1;			// of m_first_list; the reader's "none" is u64(-1)
const u32		c_held_segments	= 8;					// a picture is held over at most this many segments without one

// Group masks of the recorded 2D list (G.7): HUD and windows 1 to 9, cursor 10, timer 11, speedometer 12, position 13,
// loading screen 14, console 15, other overlays 16, chain code 17.
const u32		c_groups_live	= 0x00003800;	// timer, speedometer, position: never drawn as recorded (SrmLiveOverlay.h)
const u32		c_crosshair		= 3;
const u32		c_chain_code	= 17;			// drawn only with srm_timer 1 (D23)
const u32		c_groups_under	= 0x000000F6;	// 1, 2, 4 to 7: what lies under a crosshair that was not recorded (D1)
const u32		c_groups_all	= 0xFFFFFFFF;
const u32		c_groups_first	= 0x00007FFE;
const u32		c_groups_timer	= 0x00003800;
// What only lies over the picture under it: cursor, timer, speedometer, position, console, other overlays and chain code. A
// list of these alone is no picture of the game's own (a frame of the main loop during a load draws the timer and nothing else).
const u32		c_groups_overlay	= 0x0003BC00;

CSrmSession*	s_session		= NULL;
CSrmDemoStage	s_stage;

// Microseconds in 64-bit integers: the x87 unit has 24 bits here.
u64 now_us()
{
	const u64 t = CPU::QPC(), f = CPU::qpc_freq;
	return t / f * 1000000 + t % f * 1000000 / f;
}

LPCSTR status(const SSrmDemoInfo& info)
{
	if (!info.checked)
		return "not checked";
	return info.state == srmd::ST_CLOSED ? "consistent, closed" : info.state == srmd::ST_NOT_CLOSED ? "not closed" : "altered";
}

LPCSTR kind_name(u32 kind)
{
	static LPCSTR const names[] = { "menu", "loading", "level", "sequence", "gap" };
	return kind < 5 ? names[kind] : "?";
}

bool level_installed(LPCSTR name)
{
	return name[0] && pApp->Level_ID(name) >= 0;
}

// The recorder of this or another process writes to the file.
bool in_use(const wchar_t* path)
{
	const HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return GetLastError() == ERROR_SHARING_VIOLATION;
	CloseHandle(h);
	return false;
}

// seen: one byte per dictionary id, so that a name is taken once.
void add_name(xr_vector<u32>& to, xr_vector<u8>& seen, u32 id)
{
	if (!id || id >= 1u << 20)				// E.12: 262 144 entries
		return;
	if (id >= seen.size())
		seen.resize(id + 1, 0);
	if (!seen[id])
	{
		seen[id] = 1;
		to.push_back(id);
	}
}

}	// namespace session_detail

// Made at its first use and kept for the life of the process, as the event queue holds its address; nothing frees it.
CSrmSession& Session()
{
	if (!session_detail::s_session)
		session_detail::s_session = xr_new<CSrmSession>();
	return *session_detail::s_session;
}

u32 ShowSeed(const u8 take_id[16], u64 t_us, u32 sub_frame)
{
	u8 bytes[28];
	CopyMemory(bytes, take_id, 16);
	const u64 step = t_us / 33333;
	for (u32 i = 0; i < 8; ++i)
		bytes[16 + i] = u8(step >> (8 * i));
	for (u32 i = 0; i < 4; ++i)
		bytes[24 + i] = u8(sub_frame >> (8 * i));
	srmd::CSha256 sha;
	sha.Update(bytes, sizeof(bytes));
	const srmd::SSha256 h = sha.Final();
	return u32(h.b[0]) | u32(h.b[1]) << 8 | u32(h.b[2]) << 16 | u32(h.b[3]) << 24;
}

CSrmSession::CSrmSession() : m_phase(eClosed), m_reader(NULL), m_thread(NULL), m_cancel(0), m_percent(0), m_told(0), m_open_result(0),
	m_index_result(0), m_overlay_result(0), m_switch(false), m_level(NULL), m_request_us(0), m_stage(false), m_closing(false), m_front(NULL), m_ready_us(0),
	m_editor(NULL), m_quits(false), m_asked(0), m_play_from(0), m_played(false), m_hud_set(false), m_hud(0), m_hud_placed(false), m_hud_model(true), m_t_us(0), m_shown_t_us(0), m_global_us(0),
	m_speed(0.f), m_until_us(0), m_real_us(0), m_engine_rest_us(0), m_picture_us(0), m_picture_held(false), m_in_segment(false), m_world(false),
	m_list_commands(0), m_view(eViewRecorded), m_free_set(false), m_cam_valid(false), m_preload(0), m_missing_visuals(0), m_missing_effects(0),
	m_refused_names(0), m_true_rta(false)
{
	m_name[0] = m_next[0] = m_why[0] = m_ended[0] = m_level_name[0] = 0;
	m_path[0] = m_next_path[0] = 0;
	ZeroMemory(&m_info, sizeof(m_info));
	ZeroMemory(&m_segment, sizeof(m_segment));
	ZeroMemory(&m_world_segment, sizeof(m_world_segment));
	ZeroMemory(&m_free, sizeof(m_free));
	ZeroMemory(&m_cam, sizeof(m_cam));
	ZeroMemory(&m_shown_camera, sizeof(m_shown_camera));
	// Attached for the life of the process: the event queue may be calling this object when a demo closes.
	m_event_open		= Engine.Event.Handler_Attach("KERNEL:srm_demo", this);
	m_event_disconnect	= Engine.Event.Handler_Attach("KERNEL:disconnect", this);	// behind CApplication, which took it first
}

// ---------------------------------------------------------------------------------------------
// Open and close
// ---------------------------------------------------------------------------------------------

// The file of a name, or FALSE with a line in the log. An open demo is not touched by a wrong name.
bool CSrmSession::Find(LPCSTR name, wchar_t (&path)[512]) const
{
	using namespace session_detail;
	LPCSTR const prefix	= "_unsaved\\";
	const u32 np		= xr_strlen(prefix);
	const bool unsaved	= 0 == _strnicmp(name, prefix, np);
	LPCSTR const stem	= unsaved ? name + np : name;
	if (!stem[0] || strpbrk(stem, "\\/:*?\"<>|") || xr_strlen(name) >= sizeof(m_name))
	{
		Msg("! %s no file name: '%s'", c_log, name);
		return false;
	}
	string_path folder;
	FS.update_path(folder, "$app_data_root$", unsaved ? "demos\\_unsaved" : "demos");
	bool found = false;
	for (u32 i = 0; i < 2 && !found; ++i)
	{
		string1024 file;
		_snprintf_s(file, _TRUNCATE, "%s\\%s%s", folder, stem, i ? ".srdm.part" : ".srdm");
		found = 0 != MultiByteToWideChar(CP_ACP, 0, file, -1, path, sizeof(path) / sizeof(path[0])) &&
			INVALID_FILE_ATTRIBUTES != GetFileAttributesW(path);
	}
	if (!found)
		Msg("! %s no such demo: '%s' in %s", c_log, stem, folder);
	return found;
}

void CSrmSession::Open(LPCSTR name)
{
	using namespace session_detail;
	while (*name == ' ')
		++name;
	wchar_t path[512];
	if (Find(name, path))
		OpenPath(path, name);
}

bool CSrmSession::OpenForEditor(const wchar_t* path, LPCSTR name, ISrmFrameHost* editor, LPCSTR giver)
{
	return OpenFile(path, name, editor, giver);
}

bool CSrmSession::Refuse(LPCSTR why)
{
	strncpy_s(m_ended, why, _TRUNCATE);
	Msg("! %s %s", session_detail::c_log, why);
	return false;
}

bool CSrmSession::Reading(u32& percent) const
{
	percent = u32(clampr(int(m_percent), 0, 100));
	return m_phase == eReading || m_phase == eWaiting;
}

bool CSrmSession::OpenFile(const wchar_t* path, LPCSTR name, ISrmFrameHost* editor, LPCSTR giver)
{
	using namespace session_detail;
	string1024 text;
	if (!path[0] || wcslen(path) >= sizeof(m_path) / sizeof(m_path[0]) || !name[0] || xr_strlen(name) >= sizeof(m_name))
	{
		_snprintf_s(text, _TRUNCATE, "no file name: '%s'", name);
		return Refuse(text);
	}
	if (in_use(path))
	{
		_snprintf_s(text, _TRUNCATE, "'%s' is being recorded", name);
		return Refuse(text);
	}
	if (Owns())
	{
		if (editor)
			return Refuse("a demo is open already");
		strcpy_s(m_next, name);
		wcscpy_s(m_next_path, path);
		Close("another demo is opened");
		return true;
	}
	Finish("another demo is opened");		// one that is still being read
	LPCSTR const owner	= SRMDemoExclusiveOwner();
	if (g_srm_frame_host || (owner && (!giver || xr_strcmp(owner, giver))))
	{
		_snprintf_s(text, _TRUNCATE, "'%s' is not opened: %s holds the game", name, owner ? owner : "a frame host");
		return Refuse(text);
	}
	if (g_pGameLevel && GameID() != GAME_SINGLE)
		return Refuse("not in a multiplayer game");

	wcscpy_s(m_path, path);
	strcpy_s(m_name, name);
	m_reader	= SRMDemoReaderCreate();
	m_cancel	= m_percent = m_told = 0;
	m_thread	= HANDLE(_beginthreadex(NULL, 0, Worker, this, 0, NULL));
	if (!m_thread)
	{
		m_reader->Release();
		m_reader = NULL;
		_snprintf_s(text, _TRUNCATE, "'%s' cannot be read: no thread", name);
		return Refuse(text);
	}
	m_phase		= eReading;
	m_editor	= editor;
	Device.seqFrame.Add	(this);
	Device.seqAppEnd.Add(this);
	Msg("%s opening '%s'", c_log, m_name);
	return true;
}

// Touches the reader and the numbers it writes here, nothing of the engine. The main thread waits for its end.
unsigned __stdcall CSrmSession::Worker(void* self)
{
	CSrmSession& s		= *(CSrmSession*)self;
	s.m_index_result	= SRM_OPEN_IO;
	s.m_overlay_result	= 0;
	s.m_open_result		= s.m_reader->Open(s.m_path);
	if (s.m_open_result == SRM_OPEN_OK)
	{
		// The check first: it says whether the index of the file may be used.
		s.m_reader->Check(&s.m_cancel, &s.m_percent);
		if (!s.m_cancel)
			s.m_index_result = s.m_reader->Index(&s.m_cancel, NULL);
		if (!s.m_cancel && s.m_index_result == SRM_OPEN_OK)
		{
			s.m_timeline.Build(*s.m_reader, &s.m_cancel);
			s.ReadPrompt();
			s.m_overlay_result = s.m_reader->OverlayBuild(&s.m_cancel);
		}
	}
	return 0;
}

void CSrmSession::OnFrame()
{
	using namespace session_detail;
	if (m_phase == eReading)
	{
		const long percent = m_percent;
		if (percent >= m_told + 25 && percent < 100)
		{
			m_told = percent;
			Msg("%s '%s': checked %d %%", c_log, m_name, percent);
		}
		if (WaitForSingleObject(m_thread, 0) == WAIT_OBJECT_0)
		{
			CloseHandle(m_thread);
			m_thread = NULL;
			Read();
		}
	}
	// A game that is being loaded gets there first: its loading cannot be broken off.
	else if (m_phase == eWaiting && g_loading_events.empty() && !Device.dwPrecacheFrame && (!g_pGameLevel || g_pGameLevel->bReady))
		Begin();
}

void CSrmSession::Read()
{
	using namespace session_detail;
	LPCSTR problem = NULL;
	if (m_open_result != SRM_OPEN_OK)
		problem = m_open_result == SRM_OPEN_IO ? "the file cannot be read" : m_open_result == SRM_OPEN_VERSION ?
			"a newer version of the game recorded it" : "it is not a demo";
	else if (m_index_result != SRM_OPEN_OK)
		problem = m_index_result == SRM_OPEN_LIMIT ? "it needs more memory than a reader may take" : "its time line cannot be read";
	if (problem)
	{
		Finish(problem);
		return;
	}
	m_reader->Info(m_info);
	if (!m_info.playable)			// E.11; the open result tells it of HEAD only
		problem = "a newer version of the game recorded it";
	else if (!m_reader->SegmentCount())
		problem = "nothing is recorded in it";
	if (problem)
	{
		Finish(problem);
		return;
	}

	// Levels that are not installed are told once each. With at least one of the others the demo plays; the segments of a
	// missing level then show their 2D list only.
	u32 installed = 0, missing = 0;
	xr_vector<shared_str> told;
	for (u32 i = 0, n = m_reader->SegmentCount(); i < n; ++i)
	{
		SSrmSegment s;
		m_reader->Segment(i, s);
		if (s.kind != srmd::SEG_LEVEL)
			continue;
		if (level_installed(s.level))
		{
			++installed;
			continue;
		}
		++missing;
		const shared_str name(s.level);
		if (told.size() < c_names_told && std::find(told.begin(), told.end(), name) == told.end())
		{
			told.push_back(name);
			Msg("! %s the level '%s' is not installed", c_log, s.level);
		}
	}
	Msg("%s '%s': %s, %u.%03u s, %u segments", c_log, m_name, status(m_info), u32(m_info.length_us / 1000000),
		u32(m_info.length_us / 1000 % 1000), m_reader->SegmentCount());
	// Told here, on the main thread, once per open: the reader's worker must not touch the engine's log.
	if (m_info.pace_dropped)
		Msg("! %s the pace map of this lockstep take does not fit the reader's memory; it plays in real time", c_log);
	// Not a reason to refuse the demo: the overlays then show the recorded texts, n/a and 0 (D25).
	if (m_overlay_result)
		Msg("! %s the overlays of this take cannot be worked out from its records (%u)", c_log, m_overlay_result);
	if (missing && !installed)
	{
		Finish("none of its levels is installed");
		return;
	}
	m_phase = eWaiting;
}

// The file is good: the game ends for it.
void CSrmSession::Begin()
{
	using namespace session_detail;
	if (g_srm_frame_host || !SRMDemoExclusiveSet(c_owner))
	{
		string256 why;
		LPCSTR const owner = SRMDemoExclusiveOwner();
		_snprintf_s(why, _TRUNCATE, "%s holds the game", owner ? owner : "a frame host");
		Finish(why);
		return;
	}
	if (m_editor)
		ed::SessionBegins	();				// the browser closes; the owner is ours already
	SRMSoftMissingSet		(TRUE);
	SRMDraw2DPlaySource		(this);
	m_t_us		= m_shown_t_us = m_picture_us = 0;
	m_first_list.assign(m_reader->SegmentCount(), c_list_unknown);
	// The marks that bound the runs, for the true RTA of the panel; a take without lockstep shows the RTA as recorded. The
	// RTA a run ends with was taken at the last list before its finish or reset that shows the panel (SrmTrueRta.h).
	m_run_marks.clear();
	m_overlay.Take();
	m_true_rta	= (m_info.features & (u64(1) << SRMD_FEATURE_LOCKSTEP)) != 0;
	for (u32 i = 0, n = m_true_rta ? m_reader->MarkCount() : 0; i < n; ++i)
	{
		SSrmMark mark;
		m_reader->Mark(i, mark);
		if (mark.kind != srmd::MARK_RUN_START && mark.kind != srmd::MARK_FINISH && mark.kind != srmd::MARK_TIMER_RESET)
			continue;
		SSrm2DList list;
		const bool ends	= mark.kind != srmd::MARK_RUN_START;
		u64 taken		= ends ? srmd::RtaTakenUs(*m_reader, mark.t_us, list) : mark.t_us;
		// No list with the timer's panel: the timer's own record says where that RTA was taken (D13).
		if (ends && taken == mark.t_us && (!m_reader->List2D(mark.t_us, list) || !srmd::ShowsRta(list)))
		{
			const u64 told	= m_reader->OverlayTakenUs(mark.t_us);
			if (told < mark.t_us)
				taken		= told;
		}
		const srmd::SRunMark r = { mark.t_us, mark.kind, taken };
		m_run_marks.push_back(r);
	}
	SetSpeed	(1.f);
	m_view		= eViewRecorded;
	m_free_set	= m_cam_valid = m_in_segment = m_world = m_picture_held = m_hud_set = m_hud_placed = m_closing = m_played = false;
	m_hud_model	= true;
	m_asked		= 0;
	ZeroMemory(&m_shown_camera, sizeof(m_shown_camera));

	// The first level comes right away, also when the demo begins in the menu: it is needed anyway, and a demo that plays
	// from its start then does not stop for it.
	SSrmSegment s;
	s.level[0]	= 0;
	for (u32 i = 0, n = m_reader->SegmentCount(); i < n; ++i)
	{
		m_reader->Segment(i, s);
		if (s.kind == srmd::SEG_LEVEL && level_installed(s.level))
			break;
		s.level[0] = 0;
	}
	RequestLevel(s.level);
}

void CSrmSession::RequestLevel(LPCSTR level)
{
	if (m_closing)
		return;							// its KERNEL:disconnect is the last word
	m_phase			= eLoading;
	m_switch		= true;
	m_request_us	= session_detail::now_us();
	if (g_pGameLevel)
		Engine.Event.Defer("KERNEL:disconnect");
	Engine.Event.Defer("KERNEL:srm_demo", u64(size_t(xr_strdup(level))));
}

void CSrmSession::OnEvent(EVENT E, u64 P1, u64)
{
	if (E == m_event_open)
	{
		LPSTR level			= LPSTR(size_t(P1));
		const bool wanted	= m_switch && m_phase == eLoading;		// else it was closed in the meantime
		m_switch			= false;
		if (wanted)
		{
			if (g_pGameLevel || Engine.Event.Peek("KERNEL:quit") || Engine.Event.Peek("KERNEL:start"))
				Finish		("something else was started");
			else
				LoadLevel	(level ? level : "");
		}
		xr_free				(level);
	}
	else if (E == m_event_disconnect && Owns() && !m_switch)
		Finish				(m_why[0] ? m_why : "the game was disconnected");
}

void CSrmSession::LoadLevel(LPCSTR level)
{
	// The host first: the main menu closes inside it, and no frame of the game comes before the level is gone again.
	SRMFrameHostSet			(Host());
	Console->Execute		("main_menu off");
	Console->Hide			();
	// The ended game may have been paused. No key of a demo takes that back, and the demo time would stand.
	if (Device.Paused())
		Device.Pause		(FALSE, TRUE, TRUE, "srm_demo");
	m_missing_visuals		= m_missing_effects = m_refused_names = 0;
	m_preload				= u32(-1);
	if (!level[0])
	{
		session_detail::s_stage.Start();
		m_stage				= true;
		LevelReady			();
		return;
	}
	strcpy_s				(m_level_name, level);
	m_level					= xr_new<CSrmDemoLevel>();		// sets g_pGameLevel
	pApp->LoadBegin			();
	m_level->net_Start		(level, "srm_demo");
	pApp->LoadEnd			();
}

void CSrmSession::Close(LPCSTR why)
{
	if (!Owns())
	{
		Finish(why);
		return;
	}
	strcpy_s(m_why, why);					// Finish says it
	m_switch = false;
	if (!m_closing)
		Engine.Event.Defer("KERNEL:disconnect");
	m_closing = true;
}

void CSrmSession::Finish(LPCSTR why)
{
	if (!Active())
		return;
	const bool owned	= Owns();
	ISrmFrameHost* const editor	= m_editor;
	if (m_thread)
	{
		// The reader looks at the flag before every read. Without a limit: the thread runs code of this library.
		InterlockedExchange(&m_cancel, 1);
		WaitForSingleObject(m_thread, INFINITE);
		CloseHandle(m_thread);
		m_thread = NULL;
	}
	if (owned)
	{
		RenderSessionGoes	();
		if (editor)
			ed::SessionEnds	();				// while the reader is there: its model goes by it
		ReleaseScene		();
		if (m_stage)
			session_detail::s_stage.Stop();
		m_stage				= false;
		if (g_srm_frame_host == Host())
			SRMFrameHostSet	(NULL);
		m_front				= NULL;
		m_editor			= NULL;
		SRMDraw2DPlaySource	(NULL);
		SRMSoftMissingSet	(FALSE);
	}
	m_reader->Release		();
	m_reader				= NULL;
	m_first_list.clear		();
	m_run_marks.clear		();
	m_true_rta				= false;
	m_phase					= eClosed;
	m_editor				= NULL;
	m_switch				= m_closing = false;
	m_world					= false;
	m_level					= NULL;
	m_level_name[0]			= 0;
	Device.seqFrame.Remove	(this);
	Device.seqAppEnd.Remove	(this);
	Msg						("%s '%s' closed: %s", session_detail::c_log, m_name, why);
	if (why != m_ended)
		strncpy_s			(m_ended, why, _TRUNCATE);
	m_why[0]				= 0;
	if (!owned)
		return;
	SRMDemoExclusiveSet		(NULL);
	string_path next;
	strcpy_s				(next, m_next);
	m_next[0]				= 0;
	if (g_pGameLevel || Engine.Event.Peek("KERNEL:quit") || Engine.Event.Peek("KERNEL:start"))
		return;
	// The disconnect handler opens the menu only when it took a level away.
	if (MainMenu() && !MainMenu()->IsActive())
		Console->Execute	("main_menu on");
	if (next[0])
		OpenPath			(m_next_path, next);
	else if (editor && !m_quits)
		ed::SessionOver		(m_name, m_ended);		// the browser again
}

// The process ends without the events of a quit: the device goes next.
void CSrmSession::OnAppEnd()
{
	m_next[0] = 0;
	m_quits = true;
	Finish("the game ends");
}

// ---------------------------------------------------------------------------------------------
// The level
// ---------------------------------------------------------------------------------------------

bool CSrmSession::VisualExists(LPCSTR name)
{
	if (!name || !name[0] || xr_strlen(name) > 200)
		return false;
	string_path file, found;
	strcpy_s(file, name);
	if (strext(file))
		*strext(file) = 0;				// as CModelPool::Create
	strcat_s(file, ".ogf");
	return FS.exist(found, "$level$", file) || FS.exist(found, "$game_meshes$", file);
}

bool CSrmSession::EffectExists(LPCSTR name)
{
	return !!::Render->srm_particle_exists(name);
}

// The names of the segment that the level is loaded for, from the demo time on. They come from its intervals, not from the
// dictionary, which holds those of every level. An interval of 4 s takes a millisecond or two; what comes later than
// c_ahead_us is loaded when it appears.
void CSrmSession::CollectNames()
{
	using namespace session_detail;
	m_visuals.clear();
	m_effects.clear();
	m_light_textures.clear();
	SSrmSegment s;
	ZeroMemory(&s, sizeof(s));
	bool found = false;
	const u64 shown = PictureAt(m_t_us);
	for (u32 i = 0, n = m_reader->SegmentCount(); i < n && !found; ++i)
	{
		m_reader->Segment(i, s);
		found = s.kind == srmd::SEG_LEVEL && !_stricmp(s.level, m_level_name) && s.t1_us > shown;
	}
	xr_vector<u8> seen;
	const u64 from = _max(s.t0_us, shown), to = _min(s.t1_us, from + c_ahead_us);
	for (u64 t = from; found && t < to;)
	{
		if (m_visuals.size() + m_effects.size() >= c_names_ahead)
		{
			Msg("! %s more than %u models and effects are named: the others are loaded when they appear", c_log, c_names_ahead);
			m_visuals.resize(_min(u32(m_visuals.size()), c_names_ahead));
			m_effects.resize(_min(u32(m_effects.size()), u32(c_names_ahead - m_visuals.size())));
			break;
		}
		const SSrmInterval* iv = NULL;
		m_reader->Interval(t, &iv);
		if (!iv)
		{
			t += c_key_us;			// no key group yet
			continue;
		}
		if (iv->epoch == s.epoch)
		{
			if (!m_timeline.RecordedActorPp(s.epoch))
				m_actor_pp.PrepareZones();
			for (u32 i = 0; i < iv->puppets; ++i)
				add_name(m_visuals, seen, iv->puppet[i].visual);
			for (u32 i = 0; i < iv->visuals; ++i)
				add_name(m_visuals, seen, iv->visual[i]);
			for (u32 i = 0; i < iv->hud_sets; ++i)
				add_name(m_visuals, seen, iv->hud_set[i].visual);
			for (u32 i = 0; i < iv->effects; ++i)
				add_name(m_effects, seen, iv->effect[i].effect);
			for (u32 i = 0; i < iv->light_samples && m_light_textures.size() < c_light_textures; ++i)
				add_name(m_light_textures, seen, iv->light_sample[i].texture);
		}
		if (iv->t1_us <= t)
			break;
		t = iv->t1_us;
	}
}

bool CSrmSession::LevelPreload()
{
	using namespace session_detail;
	const u64 t0 = now_us();
	if (m_preload == u32(-1))
	{
		m_preload = 0;
		CollectNames();
	}
	for (; m_preload < m_visuals.size() + m_effects.size(); ++m_preload)
	{
		if (now_us() - t0 >= c_preload_us)
			return false;
		const bool visual	= m_preload < m_visuals.size();
		u32 kind			= 0;
		LPCSTR name			= m_reader->DictString(visual ? m_visuals[m_preload] : m_effects[m_preload - m_visuals.size()], &kind);
		if (kind != u32(visual ? srmd::DK_VISUAL : srmd::DK_PARTICLE))
			name = NULL;
		if (visual ? VisualExists(name) : EffectExists(name))
		{
			// A model goes back to the pool, which keeps it and its textures. An effect has no pool.
			IRender_Visual* V = visual ? ::Render->model_Create(name) : ::Render->model_CreateParticles(name);
			if (visual)
				::Render->model_Delete(V);
			else
				m_held.push_back(V);
			continue;
		}
		u32& missing = visual ? m_missing_visuals : m_missing_effects;
		++missing;
		if (!name)
		{
			// DictString gives nothing for a name outside the character set of E.12.
			if (++m_refused_names == 1)
				Msg("! %s a name of a model or an effect that no file may have: it counts as missing, as every further one", c_log);
		}
		else if (missing <= c_names_told)
			Msg("! %s the %s '%s' is not installed: %s%s", c_log, visual ? "model" : "effect", name,
				visual ? "a grey box stands for it" : "it is left out", missing == c_names_told ? " (further ones are only counted)" : "");
	}
	for (; m_light_textures.size(); m_light_textures.pop_back())
		Effects().Preload(m_reader->DictString(m_light_textures.back(), NULL));
	return true;
}

void CSrmSession::LevelReady()
{
	using namespace session_detail;
	m_phase				= eShowing;
	m_real_us			= m_ready_us = now_us();
	m_engine_rest_us	= 0;
	m_shown_t_us		= PictureAt(m_t_us);
	m_actor_pp.SetLevel(m_stage ? NULL : m_level_name);
	if (m_stage)
		Msg("%s ready without a level", c_log);
	else
		Msg("%s level %s ready in %u ms: %u models and %u effects named, %u and %u of them missing", c_log, m_level_name,
			u32((now_us() - m_request_us) / 1000), u32(m_visuals.size()), u32(m_effects.size()), m_missing_visuals, m_missing_effects);
}

void CSrmSession::LevelGoes()
{
	ReleaseScene();
	m_level				= NULL;
	m_level_name[0]		= 0;
	m_world				= false;
	ZeroMemory(&m_shown_camera, sizeof(m_shown_camera));		// of the level that goes
	if (Owns())
		m_phase			= eLoading;			// nothing is shown until the next level is ready
	if (g_srm_frame_host == Host())
		SRMFrameHostSet(NULL);
}

void CSrmSession::ReleaseScene()
{
	m_blink.Clear();
	m_actor_pp.Clear();
	xr_delete(m_change_box);
	for (u32 i = 0; i < m_held.size(); ++i)
		::Render->model_Delete(m_held[i]);
	m_held.clear();
	Puppets().Clear();
	Effects().Clear();
	Shots().Clear();
	GiveFilmsBack();
}

void CSrmSession::ShowShots()
{
	Shots().Draw(Interval(), m_picture_us);
}

void CSrmSession::ShowScene()
{
	// A render job shows its own camera over the recorded view: the player's eyes are his only where the camera stands in them.
	const bool recorded = m_view == eViewRecorded && m_cam_valid && Device.vCameraPosition.distance_to(m_cam.pos) < 0.02f;
	Effects().Show(Interval(), m_picture_us);			// first: the puppets take the light of the lamps
	Puppets().Show(Interval(), m_picture_us, m_global_us, recorded ? &m_cam.pos : NULL, recorded ? &m_cam.hud : NULL);
}

// ---------------------------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------------------------

// The segment that holds t, by binary search: segments rise and do not overlap.
u32 CSrmSession::SegmentIndex(u64 t_us) const
{
	const u32 count = m_reader->SegmentCount();
	u32 lo = 0, hi = count;
	SSrmSegment s;
	while (lo < hi)
	{
		const u32 mid = lo + (hi - lo) / 2;
		m_reader->Segment(mid, s);
		if (s.t0_us <= t_us)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (!lo)
		return session_detail::c_no_segment;
	m_reader->Segment(lo - 1, s);
	// The end of the demo belongs to its last segment.
	return t_us < s.t1_us || (lo == count && t_us >= m_info.length_us) ? lo - 1 : session_detail::c_no_segment;
}

bool CSrmSession::SegmentAt(u64 t_us, SSrmSegment& out) const
{
	const u32 i = SegmentIndex(t_us);
	if (i == session_detail::c_no_segment)
		return false;
	m_reader->Segment(i, out);
	return true;
}

u64 CSrmSession::FirstList(u32 index, const SSrmSegment& s) const
{
	using namespace session_detail;
	if (index >= m_first_list.size())
		return m_reader->FirstList(s.t0_us, s.t1_us, ~c_groups_overlay);
	if (m_first_list[index] == c_list_unknown)
		m_first_list[index] = m_reader->FirstList(s.t0_us, s.t1_us, ~c_groups_overlay);
	return m_first_list[index];
}

// The screen of the game keeps its last picture until it presents the next one. After a change of the level is confirmed
// the old level goes and the new one starts before the first loading screen is drawn, and a game started from the main menu
// keeps the menu that long: both are menu or loading segments in which the recorded game drew nothing of its own yet,
// at most the overlays over a back buffer that it did not clear. Such a segment shows the end of the segment before it (a
// level's world with its last 2D list, or a list on black), as a capture of the screen would, instead of black.
// A quickload has the same gap before its first presentation, even though its new segment is already a level.
u64 CSrmSession::PictureAt(u64 t_us) const
{
	using namespace session_detail;
	u32 i = SegmentIndex(t_us);
	SSrmSegment s, before;
	for (u32 n = 0; i != c_no_segment && i > 0 && n < c_held_segments; ++n, --i)
	{
		m_reader->Segment(i, s);
		m_reader->Segment(i - 1, before);
		if (before.kind == srmd::SEG_GAP || before.t1_us != s.t0_us || before.t1_us <= before.t0_us)
			break;
		if (s.kind == srmd::SEG_LEVEL)
		{
			// QUICKLOAD starts a level epoch before it presents anything. In particular, a TAS reload can
			// interrupt the arrival's loading screen before there has been a camera in either epoch.
			if (!s.level[0] || s.epoch <= before.epoch || s.epoch - before.epoch != 1 ||
				(before.kind != srmd::SEG_LOADING && _stricmp(s.level, before.level)))
				break;
			SSrmCamSample camera;
			if (t_us >= FirstList(i, s) || m_reader->Camera(t_us, camera))
				break;

			const u64 last = before.t1_us - 1;
			if (m_reader->Camera(last, camera))
				return last;

			// The short arrival before a reload may still show the last list from its loading segment.
			u64 from = before.t0_us;
			if (before.kind == srmd::SEG_LEVEL && i > 1)
			{
				SSrmSegment loading;
				m_reader->Segment(i - 2, loading);
				if (loading.kind == srmd::SEG_LOADING && loading.epoch == before.epoch &&
					loading.t1_us == from && loading.t0_us < from)
					from = loading.t0_us;
			}
			SSrm2DList list;
			if (m_reader->List2D(last, list) && m_reader->List2DTime() >= from)
			{
				for (u32 k = 0; k < list.count; ++k)
					if (list.cmd[k].group == 14)
						return last;
			}
			break;
		}
		if ((s.kind != srmd::SEG_MENU && s.kind != srmd::SEG_LOADING) || t_us >= FirstList(i, s))
			break;
		t_us = before.t1_us - 1;
	}
	return t_us;
}

void CSrmSession::Seek(u64 t_us)
{
	m_t_us		= _min(t_us, m_info.length_us);
	m_asked		= 0;
	m_played	= false;
}

void CSrmSession::Play(u64 t_us)
{
	if (!m_played)
		m_play_from	= m_t_us;
	m_played	= true;
	m_t_us		= _min(t_us, m_info.length_us);
}

void CSrmSession::SetSpeed(float speed)
{
	m_speed		= clampr(speed, -100.f, 100.f);
	m_until_us	= 0;
}

void CSrmSession::PlayTo(u64 t_us, float speed)
{
	SetSpeed	(_max(speed, 0.f));
	m_until_us	= t_us;
}

void CSrmSession::SetView(int view)
{
	m_view = view == eViewFree ? eViewFree : eViewRecorded;
	if (m_view == eViewFree && !m_free_set)
	{
		// Where the recorded camera stands.
		SFreeCamera c;
		float yaw, pitch;
		m_shown_camera.direction.getHP(yaw, pitch);
		c.position	= m_shown_camera.position;
		c.yaw		= rad2deg(yaw);
		c.pitch		= rad2deg(pitch);
		c.fov		= 75.f;
		SetFree(c);
	}
}

void CSrmSession::SetHud(u32 group_mask)
{
	m_hud		= group_mask;
	m_hud_set	= true;
}

void CSrmSession::SetHudPlace(const SHudPlace place[3])
{
	m_hud_placed	= false;
	for (u32 i = 0; place && i < 3; ++i)
	{
		m_hud_place[i]	= place[i];
		m_hud_placed	|= (place[i].scale != 0.f && place[i].scale != 1.f) || place[i].x != 0.f || place[i].y != 0.f;
	}
}

void CSrmSession::SetFront(ISrmFrameHost* outer)
{
	const bool set	= g_srm_frame_host && g_srm_frame_host == Host();
	m_front			= outer;
	if (set)
		SRMFrameHostSet(Host());
}

void CSrmSession::ResetForJob(u64)
{
	// Built again from nothing in the next PlanFrame: effects, lights, and the light on the puppets.
	Effects().Reset();
	Shots().Reset();
	Puppets().Clear();
}

void CSrmSession::SetFree(const SFreeCamera& camera)
{
	m_free		= camera;
	m_free.fov	= clampr(camera.fov, 1.f, 170.f);
	m_free_set	= true;
}

void CSrmSession::Advance(s64 real_us)
{
	const s64 step	= real_us * s64(iFloor(m_speed * 1000.f + 0.5f)) / 1000;
	if (!step)
		return;
	const s64 t		= s64(m_t_us) + step, end = s64(m_info.length_us);
	m_t_us			= t < 0 ? 0 : t > end ? m_info.length_us : u64(t);
	if (m_until_us && m_t_us >= m_until_us)
	{
		m_t_us		= m_until_us;
		SetSpeed	(0.f);
		return;
	}
	SSrmSegment s;
	if (SegmentAt(m_t_us, s) && s.kind == srmd::SEG_GAP)		// the machine slept: nothing was recorded
		m_t_us		= step > 0 ? _min(s.t1_us, m_info.length_us) : s.t0_us ? s.t0_us - 1 : 0;
	if (step > 0 ? m_t_us >= m_info.length_us : !m_t_us)
	{
		m_speed		= 0.f;
		Msg("%s %s of the demo", session_detail::c_log, step > 0 ? "end" : "start");
	}
}

// A sequence over a level ("game over", a tutorial) is drawn over its pictures, as in the game. One that began while the
// level loaded has no camera up to the first picture.
bool CSrmSession::OnLevel(const SSrmSegment& s, u64 t_us) const
{
	SSrmCamSample camera;
	return s.kind == srmd::SEG_LEVEL || (s.kind == srmd::SEG_SEQUENCE && s.level[0] && m_reader->Camera(t_us, camera));
}

bool CSrmSession::Elsewhere(u64 t_us) const
{
	const u64 shown = PictureAt(t_us);
	SSrmSegment s;
	return SegmentAt(shown, s) && OnLevel(s, shown) && session_detail::level_installed(s.level) &&
		!(m_level && !_stricmp(s.level, m_level_name));
}

// Functions of m_t_us, the view and the loaded level alone: nothing of an earlier picture.
void CSrmSession::Look()
{
	m_in_segment	= SegmentAt(m_t_us, m_segment);
	m_picture_us	= m_in_segment ? PictureAt(m_t_us) : m_t_us;
	m_picture_held	= m_picture_us != m_t_us;
	m_world_segment	= m_segment;
	const bool in	= m_picture_held ? SegmentAt(m_picture_us, m_world_segment) : m_in_segment;
	m_world			= Showing() && !m_closing && m_level && in && OnLevel(m_world_segment, m_picture_us) &&
					  !_stricmp(m_world_segment.level, m_level_name);
	m_cam_valid		= m_world && m_reader->Camera(m_picture_us, m_cam);	// FALSE before the first sample of the segment
	if (m_view == eViewRecorded && !m_cam_valid)
		m_world		= false;
}

// Runs before the frame phase: the event queue of this very iteration then runs what is asked for here.
void CSrmSession::PlanFrame(SSrmFramePlan& plan)
{
	using namespace session_detail;
	const u64 now		= now_us();
	const u32 real_us	= u32(_min(now - m_real_us, u64(c_step_us)));
	m_real_us			= now;
	m_engine_rest_us	+= real_us;
	plan.engine_dt_ms	= m_engine_rest_us / 1000;
	m_engine_rest_us	%= 1000;

	const bool menu		= MainMenu()->IsActive();
	const bool runs		= Showing() && !m_closing && !menu;
	const u64 before	= m_played ? m_play_from : m_t_us;
	m_played			= false;
	if (menu)
		GiveFilmsBack	();
	else if (runs && !Device.Paused())
		Advance			(real_us);

	if (runs && Elsewhere(m_t_us))
	{
		// A file may change its level faster than a level loads, and no key is read between a load and the frame that asks for
		// the next one. Play that asks within c_stay_us stops where it was. A seek may always ask, and so may the first
		// request after a seek or after the demo was opened: the player chose that place.
		const bool played	= !Elsewhere(before);		// after a seek the time is there before play moves it
		if (played && m_asked && now - m_ready_us < c_stay_us)
		{
			m_t_us		= before;
			m_speed		= 0.f;
			Msg			("! %s play stops at %u.%03u s: the next level comes too soon", c_log, u32(m_t_us / 1000000), u32(m_t_us / 1000 % 1000));
		}
		else
		{
			SSrmSegment	s;
			SegmentAt	(PictureAt(m_t_us), s);
			Msg			("%s %u.%03u s is on level %s", c_log, u32(m_t_us / 1000000), u32(m_t_us / 1000 % 1000), s.level);
			++m_asked;
			RequestLevel(s.level);
		}
	}
	// The world, its clocks and its random numbers are those of the picture: a held picture stands.
	Look				();
	m_global_us			= m_reader->GlobalUs(m_picture_us, &m_frame_dt);
	Puppets().Sync		(m_world ? Interval() : NULL, m_picture_us);
	Shots().Sync		(m_world ? Interval() : NULL, m_picture_us);
	Effects().Sync		(m_world ? Interval() : NULL, m_picture_us, m_global_us);
	if (!m_hud_model)
		g_srm_hud_draw	= NULL;

	// The shown clocks. Under the main menu continual and dt are the engine's: its films and fades run on them. The global
	// time stays the demo's.
	const u64 moved		= m_picture_us > m_shown_t_us ? m_picture_us - m_shown_t_us : m_shown_t_us - m_picture_us;
	m_shown_t_us		= m_picture_us;
	plan.show_global_us		= m_global_us;
	plan.show_continual_ms	= menu ? Device.dwTimeContinual : u32(m_picture_us / 1000);
	plan.show_dt			= float(menu ? real_us : u32(_min(moved, u64(c_step_us)))) * 0.000001f;
	plan.post_dt			= float(real_us) * 0.000001f;
	plan.flags				= SRM_FRAME_PRESENT | SRM_FRAME_SEED_RANDOM | SRM_FRAME_NO_OVERLAYS | (m_world && !menu ? SRM_FRAME_WORLD : 0);
	plan.random_seed		= ShowSeed(m_info.take_id, m_picture_us, 0);
}

BOOL CSrmSession::BeginShow(SSrmRenderCamera& camera)
{
	return BeginShow(camera, m_view == eViewRecorded);
}

BOOL CSrmSession::BeginShow(SSrmRenderCamera& camera, bool first_person)
{
	// Between two levels, and while one is loading, the last picture stays.
	if (!Showing() || m_closing || !g_loading_events.empty() || (g_pGameLevel && !g_pGameLevel->bReady))
		return FALSE;
	// A command of the frame phase may have moved the time or changed the view. A world that the plan does not have waits for
	// the next picture, as the environment is not updated for it.
	const bool planned = m_world;
	Look();
	m_world = m_world && planned;
	if (m_world && !MainMenu()->IsActive())
	{
		PlaceCamera(camera);
		const s64 elapsed = m_timeline.BlinkUs(m_picture_us, m_global_us);
		m_blink.Show(elapsed >= 0 ? Interval() : NULL, m_picture_us, elapsed);
		if (first_person && m_cam_valid && !m_timeline.ActorDead(m_picture_us, m_world_segment.epoch))
		{
			const SActorPp pp = m_timeline.ActorPp(m_picture_us, m_global_us, m_world_segment.epoch, m_frame_dt);
			m_actor_pp.Show(Interval(), m_picture_us, pp, m_frame_dt, *m_reader);
		}
		else
			m_actor_pp.Clear();
	}
	else
	{
		m_blink.Clear();
		m_actor_pp.Clear();
	}
	return TRUE;							// an aspect of 0 keeps the camera of the device
}

void CSrmSession::PlaceCamera(SSrmRenderCamera& camera)
{
	camera.far_plane	= m_cam_valid ? m_cam.zfar * FarScale() : 0.f;
	if (m_view == eViewFree)
	{
		const float yaw	= deg2rad(m_free.yaw);
		camera.position	= m_free.position;
		camera.direction.setHP		(yaw, deg2rad(m_free.pitch));
		camera.right.setHP			(yaw - PI_DIV_2, 0.f);		// setHP turns against the clock: a quarter less is the right hand
		camera.top.crossproduct		(camera.direction, camera.right);
		camera.fov_deg	= m_free.fov;
	}
	else									// Look has found a camera, else there is no world
	{
		// The recorder made the quaternion from right, top and direction as the rows of a matrix.
		Fmatrix m;
		m.rotation		(m_cam.rot);
		camera.position	= m_cam.pos;
		camera.right	= m.i;
		camera.top		= m.j;
		camera.direction= m.k;
		camera.fov_deg	= m_cam.fov;
		camera.fov_y_deg= m_cam.fov * m_cam.aspect;		// the recorded vertical angle, whatever the shape of this window
	}
	camera.aspect		= Device.fHeight_2 / Device.fWidth_2;
	m_shown_camera		= camera;
}

// The recorded far plane holds the rs_vis_distance of the recording: the present one takes its place.
float CSrmSession::FarScale()
{
	char text[32];
	if (!m_reader->CvarAt(m_picture_us, "rs_vis_distance", text, sizeof(text)))
		return 1.f;
	const float recorded = float(atof(text));
	return recorded >= 0.1f && recorded <= 10.f ? psVisDistance / recorded : 1.f;
}

const SSrmInterval* CSrmSession::Interval()
{
	const SSrmInterval* iv = NULL;
	if (m_reader)
		m_reader->Interval(m_picture_us, &iv);
	return iv;
}

// ---------------------------------------------------------------------------------------------
// The recorded 2D list
// ---------------------------------------------------------------------------------------------

const float* CSrmSession::Font(u32 dict_font) const
{
	if (dict_font >= srmd::kLiveIds)
		return m_overlay.Font(dict_font);
	return m_reader->FontTable(dict_font);
}

const char* CSrmSession::TextureName(u32 dict_texture) const
{
	if (dict_texture >= srmd::kLiveIds)
		return m_overlay.TextureName(dict_texture);
	u32 kind			= 0;
	LPCSTR const name	= m_reader->DictString(dict_texture, &kind);
	return kind == srmd::DK_TEXTURE ? name : NULL;
}

// The account and the computer that the recorder left out (F.9) are those of this machine: "Game saved: <account>_quicksave"
// reads as the game wrote it on this machine.
const char* CSrmSession::Shown(const srmd::S2DCmd& cmd, char* work, size_t cap) const
{
	if (!memchr(cmd.text, '%', strnlen(cmd.text, sizeof(cmd.text))))
		return cmd.text;
	srmd::FillNames(cmd.text, Core.UserName, Core.CompName, work, cap);
	return work;
}

// The films of the list show the frame that the recorded game showed. A film starts here at the film time 0, and a time
// behind its end is taken round: the decoder never comes back from one (CTheoraStream::Decode). It decodes forward only,
// so a time that goes back starts the film again.
void CSrmSession::SyncFilms()
{
	SSrmVideo video[8];
	const u32 n = m_reader->Videos(video);
	for (u32 i = 0; i < n; ++i)
	{
		LPCSTR const name = TextureName(video[i].texture);
		string_path found;
		if (!name || !FS.exist(found, "$game_textures$", name, ".ogm"))
			continue;
		ref_texture T;
		T.create(name);
		if (!T->flags.bLoaded)
			T->Load();
		const u32 length = T->pTheora ? T->pTheora->Length() : 0;
		if (!length)
			continue;
		u32 k = 0;
		while (k < m_films.size() && !(m_films[k].texture == T))
			++k;
		const bool fresh = k == m_films.size();
		if (fresh)
		{
			m_films.push_back(SFilm());
			m_films[k].texture = T;
		}
		const u32 time = video[i].time_ms % length;
		if (fresh || time < m_films[k].time_ms)
		{
			T->video_Stop	();
			T->video_Play	(TRUE, 0);
		}
		m_films[k].time_ms	= time;
		T->video_Sync		(time);
	}
}

// The main menu shows some of the same films: they follow the clock of the engine again, from their start.
void CSrmSession::GiveFilmsBack()
{
	for (u32 i = 0; i < m_films.size(); ++i)
	{
		m_films[i].texture->video_Stop	();
		m_films[i].texture->video_Play	(TRUE, Device.dwTimeContinual);
		m_films[i].texture->video_Sync	(u32(-1));
	}
	m_films.clear();
}

void CSrmSession::ReadPrompt()
{
	m_prompt = {};
	m_prompt_cmd.clear();
	m_prompt_vertices.clear();
	const u64 t = m_timeline.PromptExample(*m_reader, &m_cancel);
	SSrm2DList list;
	if (t == u64(-1) || m_cancel || !m_reader->List2D(t, list))
		return;

	// List2D is borrowed. Keep just the dialog, never another map's timer,
	// position, cursor or weapon. A stock message box is only a few quads.
	for (u32 k = 0; k < list.count; ++k)
	{
		S2DCmd cmd = list.cmd[k];
		if (cmd.group != CSceneTimeline::DialogGroup)
			continue;
		if (m_prompt_cmd.size() >= 64 || cmd.vertex_count > 1024 - m_prompt_vertices.size() ||
			u64(cmd.first_vertex) + cmd.vertex_count > list.vertex_total)
			return;
		const S2DVertex* v = list.vtx + cmd.first_vertex;
		cmd.first_vertex = u32(m_prompt_vertices.size());
		m_prompt_vertices.insert(m_prompt_vertices.end(), v, v + cmd.vertex_count);
		m_prompt_cmd.push_back(cmd);
	}
	if (!m_prompt_cmd.empty() && !m_prompt_vertices.empty())
	{
		m_prompt = list;
		m_prompt.cmd = &m_prompt_cmd[0];
		m_prompt.count = u32(m_prompt_cmd.size());
		m_prompt.vtx = &m_prompt_vertices[0];
		m_prompt.vertex_total = u32(m_prompt_vertices.size());
	}
}

void CSrmSession::DrawPrompt()
{
	if (m_prompt.count)
	{
		SRMDraw2DPlay(m_prompt, Device.dwWidth, Device.dwHeight, 1u << CSceneTimeline::DialogGroup, NULL);
		return;
	}
	// No example in the take: draw the game's localized box without opening a
	// dialog, taking input or pausing the engine.
	if (!m_change_box)
	{
		m_change_box = xr_new<CUIMessageBox>();
		m_change_box->Init("message_box_change_level");
		m_change_box->Update();		// the buttons take their enabled text colour
	}
	m_change_box->Draw();
}

// The recorded list without the timer, the speedometer and the position, which are drawn from the recorded state with
// the variables of now; the crosshair stands for the recorded one at its place in the list (D1).
void CSrmSession::DrawLists()
{
	using namespace session_detail;
	m_list_commands = 0;
	SSrm2DList list;
	// The list of the picture: a held one is drawn with its own list (a render job draws it at the time of its frame).
	if (!Showing())
		return;
	const u64 picture = PictureAt(m_t_us);
	u32 groups = !m_world ? c_groups_all : m_hud_set ? m_hud : m_view == eViewRecorded ? c_groups_first : c_groups_timer;
	// The editor has its own pointer. A film started there still needs the recorded one.
	if (m_editor && !RenderRunning())
		groups &= ~(1u << 10);
	const bool prompt = (groups & (1u << CSceneTimeline::DialogGroup)) && m_timeline.Prompt(picture);
	const bool recorded = !!m_reader->List2D(picture, list);
	u32 k = 0;
	while (recorded && k < list.count && list.cmd[k].group != CSceneTimeline::DialogGroup) ++k;
	if (prompt && (!recorded || k == list.count))
	{
		// A one-tick prompt can fall entirely between UI samples in older takes.
		// Preserve the original window when present; otherwise keep only its overlays.
		DrawPrompt();
		groups &= c_groups_overlay;
	}

	CLiveOverlay::SPicture live;
	ZeroMemory(&live, sizeof(live));
	if (recorded)
	{
		m_list_commands	= list.count;
		// Recorded statistics are never drawn: rs_stats of now draws its own, and a film has none.
		const u32 kept = srmd::CopyWithoutStatistics(list, NULL);
		if (kept != list.count)
		{
			m_kept_cmd.resize(kept);
			if (kept)
				srmd::CopyWithoutStatistics(list, &m_kept_cmd[0]);
			list.cmd	= kept ? &m_kept_cmd[0] : NULL;
			list.count	= kept;
		}
		SyncFilms		();
		live.list		= &list;
		live.width		= list.width;
		live.height		= list.height;
		live.t_us		= m_reader->List2DTime();
	}
	else
	{
		m_reader->OverlaySize(live.width, live.height);
		live.t_us		= picture;
	}
	live.groups			= groups;
	live.world			= m_world;
	live.marks			= m_run_marks.empty() ? NULL : &m_run_marks[0];
	live.mark_count		= u32(m_run_marks.size());
	live.true_rta		= m_true_rta;
	m_overlay.Build		(*m_reader, live);

	const u32 w = Device.dwWidth, h = Device.dwHeight;
	const SSrm2DList cross = m_overlay.Cross();
	if (recorded)
	{
		srmd::STimerLook timer;
		SRMOverlayTimerLook(timer);
		u32 as_recorded = groups & ~c_groups_live;
		if (groups & (1u << c_crosshair))
			as_recorded &= ~(1u << c_crosshair);
		if (!timer.on)
			as_recorded &= ~(1u << c_chain_code);
		const bool menu = !m_world && !MainMenu()->IsActive();
		if (!cross.count)
			SRMDraw2DPlay(list, w, h, as_recorded, NULL, menu);
		else
		{
			u32 at = 0;
			while (at < list.count && list.cmd[at].group != c_crosshair) ++at;
			if (at == list.count)
				for (at = 0; at < list.count && list.cmd[at].group < 32 && (c_groups_under & (1u << list.cmd[at].group)); ++at) {}
			SSrm2DList part = list;
			part.count	= at;
			SRMDraw2DPlay(part, w, h, as_recorded, NULL, menu);
			SRMDraw2DPlay(cross, w, h, 1u << c_crosshair, NULL, false, true);
			part.cmd	= list.cmd + at;
			part.count	= list.count - at;
			SRMDraw2DPlay(part, w, h, as_recorded, NULL, menu, true);
		}
	}
	else
		SRMDraw2DPlay(cross, w, h, 1u << c_crosshair, NULL);

	const SSrm2DList over = m_overlay.Overlays();
	SSrm2DGroupXf xf[32];
	if (m_hud_placed)
	{
		for (u32 g = 0; g < 32; ++g)
		{
			xf[g].scale	= 1.f;
			xf[g].dx	= xf[g].dy = 0.f;
		}
		for (u32 i = 0; i < 3; ++i)
			SRMDraw2DPlace	(over, 11 + i, m_hud_place[i].scale, m_hud_place[i].x, m_hud_place[i].y, xf[11 + i]);
	}
	SRMDraw2DPlay(over, w, h, groups & c_groups_live, m_hud_placed ? xf : NULL, false, true);
}

// ---------------------------------------------------------------------------------------------
// Keys, report
// ---------------------------------------------------------------------------------------------

void CSrmSession::Key(int dik)
{
	if (RenderKey(dik))
		return;
	switch (get_binded_action(dik))
	{
	case kCONSOLE:	Console->Show();						break;
	case kQUIT:		Console->Execute("main_menu on");		break;
	}
}

void CSrmSession::OverlaySummary() const
{
	static LPCSTR const crosshairs[] = { "-", "rec", "live" };
	// Not "srm_demos_test: ": the scenarios merge the values of those lines by name, and t and speed mean something else there.
	Msg("srm_demos_test_overlay: overlays t=%u commands=%u timer=%d speed=%d position=%d crosshair=%s font=%s", u32(m_overlay.Time() / 1000),
		m_overlay.Cross().count + m_overlay.Overlays().count, (m_overlay.Drawn() >> 11) & 1, (m_overlay.Drawn() >> 12) & 1,
		(m_overlay.Drawn() >> 13) & 1, crosshairs[m_overlay.Crosshair()], m_overlay.RecordedFont() ? "take" : "engine");
}

void CSrmSession::ReportOverlay() const
{
	const SSrm2DList lists[2] = { m_overlay.Cross(), m_overlay.Overlays() };
	for (u32 n = 0; n < 2; ++n)
		for (u32 i = 0; i < lists[n].count; ++i)
		{
			const SSrm2DCmd& c		= lists[n].cmd[i];
			const SSrm2DVertex& v	= lists[n].vtx[c.first_vertex];
			Msg("srm_demos_test_overlay: overlay group=%u x=%.2f y=%.2f h=%.2f s=%.3f c=%08X text=%s", c.group, v.x, v.y, c.text_height,
				c.text_scale, c.colour, c.text);
		}
	OverlaySummary();
}

void CSrmSession::Report() const
{
	static LPCSTR const phases[] = { "closed", "reading", "waiting", "loading", "showing" };
	if (m_phase < eWaiting)
	{
		LPCSTR const owner = SRMDemoExclusiveOwner();
		Msg("srm_demos_test: phase=%s owner=%s", phases[m_phase], owner ? owner : "free");
		return;
	}
	const SSrmInterval* iv = NULL;
	m_reader->Interval(m_picture_us, &iv);
	SSrmRenderCamera c;				// without a world none: the last one would tell where the demo stood before
	ZeroMemory(&c, sizeof(c));
	if (m_world)
		c = m_shown_camera;
	Msg("srm_demos_test: phase=%s t=%u length=%u segment=%s level=%s loaded=%s world=%d view=%d speed=%.2f list=%u left_out=%u "
		"pos=%.2f,%.2f,%.2f dir=%.3f,%.3f,%.3f fov=%.2f fov_y=%.2f far=%.1f global=%u", phases[m_phase], u32(m_t_us / 1000),
		u32(m_info.length_us / 1000), m_in_segment ? session_detail::kind_name(m_segment.kind) : "-",
		m_in_segment && m_segment.level[0] ? m_segment.level : "-", m_level_name[0] ? m_level_name : "-", m_world ? 1 : 0, m_view, m_speed,
		m_list_commands, SRMDraw2DPlayLeftOut(), VPUSH(c.position), VPUSH(c.direction), c.fov_deg, c.fov_y_deg, c.far_plane,
		u32(m_global_us / 1000));
	Msg("srm_demos_test: puppets=%u effects=%u lights=%u missing models=%u effects=%u inside models=%u,%u,%u state=%s",
		iv ? iv->puppets : 0, iv ? iv->effects : 0, iv ? iv->lights : 0, m_missing_visuals, m_missing_effects,
		SRMMissingCount(SRM_MISSING_MODEL), SRMMissingCount(SRM_MISSING_TEXTURE), SRMMissingCount(SRM_MISSING_MOTIONS),
		session_detail::status(m_info));
	Msg("srm_demos_test: fx drawn=%u steps=%u steps_us=%u parts=%u lamps=%u cycle=%s sky=%u wind=%.3f rain=%.3f", Effects().Drawn(), Effects().Steps(),
		Effects().Steps_us(), Effects().Parts(), Effects().Lights(), g_pGamePersistent->Environment().CurrentCycleName.c_str(), Effects().Sky(),
		g_pGamePersistent->Environment().wind_strength_factor, g_pGamePersistent->Environment().CurrentEnv.rain_density);
	float yaw, pitch;
	Fvector().mul(g_pGamePersistent->Environment().CurrentEnv.sun_dir, -1.f).getHP(yaw, pitch);
	Msg("srm_demos_test: shots marks=%u marks_us=%u tracers=%u sun=%.1f,%.1f", Shots().Marks(), Shots().Marks_us(), Shots().Tracers(), rad2deg(yaw), rad2deg(pitch));
	OverlaySummary();
	Msg("srm_demos_test: shown=%u hud=%d hud_model=%d pose_us=%u light_us=%u dropped=%u fps=%.0f", Puppets().Shown(), Puppets().HudShown() ? 1 : 0, m_hud_model ? 1 : 0,
		Puppets().Pose_us(), Puppets().Light_us(), CPuppetSkeleton::Dropped(), Device.Statistic ? Device.Statistic->fFPS : 0.f);
}

}}
