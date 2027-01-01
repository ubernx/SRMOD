#pragma once

// The session of an open demo (design G.1 to G.4, G.7): the reader, the
// demo time, the level that the time needs, the camera and the recorded 2D list. One per process; it lives in the module
// and not in the level, because a demo goes through several levels. Include it after the engine's stdafx.h. Main thread
// only, but for the worker that reads the file before anything else begins.
//
// Life: Open reads the file on a worker while the game goes on. Then the owner "srm_demos_editor" is taken (a running take
// ends), the game ends (KERNEL:disconnect) and KERNEL:srm_demo loads a CSrmDemoLevel. The session is the frame host from
// there until the level goes (its net_Stop), so no iteration of Run reaches FrameMove while a demo level exists. A level
// segment of another level repeats the two events; the session stays. KERNEL:disconnect without KERNEL:srm_demo behind it,
// whoever sent it, closes the session: the owner is free again.
// A demo without a level segment (a take of the menu) has no level; CSrmDemoStage draws it and takes its keys.

#include "../../../srm_demo/SRMDemoReader.h"
#include "../../../srm_demo/SRMFrameHost.h"
#include "../../../srm_demo/dev/SrmDraw2DExpand.h"
#include "../../../srm_demo/dev/SrmReaderInterval.h"
#include "../../../srm_demo/dev/SrmTrueRta.h"
#include "SrmSceneTimeline.h"
#include "SrmBlink.h"
#include "SrmActorPp.h"
#include "SrmLiveOverlay.h"

class CSrmDemoLevel;
class CUIMessageBox;

namespace srmd { namespace play {

// Views, with the numbers of H.4. Follow, third person and path are the editor's (P26b2).
enum { eViewFree = 1, eViewRecorded = 3 };

struct SFreeCamera
{
	Fvector		position;
	float		yaw, pitch;		// degrees, as Fvector::setHP
	float		fov;			// degrees, as the engine's camera fov
};

// The seed of a picture (G.3): the first four bytes of the SHA-256 of the take id, floor(t / 33 333 us) as 8 bytes and the
// number of the sub-frame as 4 bytes, low byte first. One rule for the player and the render job.
u32 ShowSeed(const u8 take_id[16], u64 t_us, u32 sub_frame);

class CSrmSession : public ISrmFrameHost, public srmd::I2DPlaySource, public pureFrame, public pureAppEnd, public IEventReceiver
{
public:
	CSrmSession();

	// name: a file of demos\ without its extension, or _unsaved\<name> (J). An open demo is closed first. Every refusal
	// is a line in the log.
	void			Open			(LPCSTR name);
	// The same for any file; shown_name is what the log calls it.
	void			OpenPath		(const wchar_t* path, LPCSTR shown_name)	{ OpenFile(path, shown_name, NULL, NULL); }
	// The same for the demo editor: its host stands in front of the session from the first level to the close, and is told of
	// both (ed/SrmEdHost.h, SessionBegins and SessionEnds). giver: the exclusive owner that hands the game over (the browser).
	// False: refused, Why says it.
	bool			OpenForEditor	(const wchar_t* path, LPCSTR shown_name, ISrmFrameHost* editor, LPCSTR giver);
	bool			Reading			(u32& percent) const;				// the file is read, or a game has to be loaded first
	LPCSTR			Why				() const	{ return m_ended; }		// of the last refusal or close
	LPCSTR			Name			() const	{ return m_name; }
	const wchar_t*	Path			() const	{ return m_path; }		// of the file that is open
	LPCSTR			LevelName		() const	{ return m_level_name; }	// that is loaded, "" without one
	// Ends the session: once the game has ended for it through KERNEL:disconnect, which the event queue runs next.
	void			Close			(LPCSTR why);
	bool			Active			() const	{ return m_phase != eClosed; }		// from Open on
	bool			Owns			() const	{ return m_phase >= eLoading; }		// the game has ended for this demo
	bool			Showing			() const	{ return m_phase == eShowing; }

	void			Seek			(u64 t_us);
	// The same as the next moment of play: it stops where the level would change again too soon (G.7), and Time() then is
	// not t_us. The editor plays with it, because its clock is its own.
	void			Play			(u64 t_us);
	void			SetSpeed		(float speed);			// 1: as recorded, 0: stands, below 0: backwards
	void			PlayTo			(u64 t_us, float speed);	// forward play that stands exactly at t_us
	void			SetView			(int view);
	void			SetFree			(const SFreeCamera& camera);
	SFreeCamera		Free			() const	{ return m_free; }
	u64				Time			() const	{ return m_t_us; }
	u64				Length			() const	{ return m_info.length_us; }
	SMixScene		SoundScene		(u64 t_us, u64& until_us) const { return m_timeline.SoundScene(t_us, until_us); }
	u64				PauseFromUs		() const	{ return m_timeline.PauseFromUs(); }
	// The groups of the 2D list over the world of the demo (bit n: group n, E.6a) instead of those of the view, until the demo
	// closes. Segments without a world always show every group.
	void			SetHud			(u32 group_mask);
	// Where the timer, the speedometer and the position (groups 11, 12, 13) are drawn: scale (0: 1) at their own place, x, y in
	// pixels of a 1080p picture. Holds for every segment, until the demo closes. NULL: as recorded.
	struct SHudPlace { float scale, x, y; };
	void			SetHudPlace		(const SHudPlace place[3]);
	void			SetHudModel		(bool on)			{ m_hud_model = on; }	// the first person model
	bool			HudModel		() const			{ return m_hud_model; }
	// A host in front of the session: it takes the session's place in the device, also after a change of the level, and calls
	// PlanFrame, BeginShow and AfterRender of the session inside its own, changing plan and camera after them. NULL: none.
	// Closing the demo takes it away.
	void			SetFront		(ISrmFrameHost* outer);
	// A render job begins its range at t_us: whatever keeps state from picture to picture starts again. Nothing of the
	// session does; weather and effects come with P24.
	void			ResetForJob		(u64 t_us);
	void			Report			() const;				// one line with everything above, for the harness

	// What the scene of the player needs (P23c, P24), in the show window and after it: the world is shown at PictureTime(),
	// with the engine time GlobalUs(). Not shown: the recorded view before the first camera of a level segment, which comes
	// up to seconds after its start. Interval: NULL without a key group at or before the picture's time.
	bool			WorldShown		() const	{ return m_world; }
	ISrmDemoReader&	Reader			()			{ return *m_reader; }
	s64				GlobalUs		() const	{ return m_global_us; }
	const SSrmInterval*	Interval	();
	bool			LevelSegment	(SSrmSegment& out) const	{ out = m_world_segment; return m_world; }	// that holds PictureTime()
	// The time whose picture is shown at Time(): Time() itself, or, where the recorded game had not presented a picture of its
	// own yet, the end of the segment before (PictureAt, G.7). PictureHeld: the two differ. Both as the last PlanFrame or
	// BeginShow found them.
	u64				PictureTime		() const	{ return m_picture_us; }
	bool			PictureHeld		() const	{ return m_picture_held; }
	u64				PictureAt		(u64 t_us) const;		// whose picture is on the screen at t (PictureTime)
	// Existence checks (G.5): a name of the demo is created only when these say so.
	static bool		VisualExists	(LPCSTR name);
	static bool		EffectExists	(LPCSTR name);

	// From the level.
	bool			LevelPreload	();						// models and effects of the segment; false: call again
	void			LevelReady		();
	void			LevelGoes		();						// in its net_Stop, before anything of it goes
	void			ShowScene		();						// the puppets, in the show window before the world is drawn
	void			ShowShots		();						// the tracers, behind the world and inside the scene
	void			DrawLists		();						// the recorded 2D list with the live overlays, inside the scene
	void			ReportOverlay	() const;				// one line per live command of the last picture, for the harness
	void			Key				(int dik);				// console and main menu

	// ISrmFrameHost
	virtual void	PlanFrame		(SSrmFramePlan& plan);
	virtual BOOL	BeginShow		(SSrmRenderCamera& camera);
	BOOL			BeginShow		(SSrmRenderCamera& camera, bool first_person);
	virtual void	AfterRender		() {}
	// I2DPlaySource
	virtual const float*	Font		(u32 dict_font) const;
	virtual const char*		TextureName	(u32 dict_texture) const;
	virtual const char*		Shown		(const srmd::S2DCmd& cmd, char* work, size_t cap) const;
	// Frames of the engine and its events
	virtual void	OnFrame			();
	virtual void	OnAppEnd		();
	virtual void	OnEvent			(EVENT E, u64 P1, u64 P2);

private:
	enum EPhase { eClosed, eReading, eWaiting, eLoading, eShowing };
	struct SFilm { ref_texture texture; u32 time_ms; };

	bool			Find			(LPCSTR name, wchar_t (&path)[512]) const;
	bool			OpenFile		(const wchar_t* path, LPCSTR name, ISrmFrameHost* editor, LPCSTR giver);
	bool			Refuse			(LPCSTR why);
	ISrmFrameHost*	Host			()					{ return m_front ? m_front : m_editor ? m_editor : this; }
	void			Read			();						// the worker is done
	void			Begin			();						// takes the game over
	void			Finish			(LPCSTR why);			// everything is given back
	void			RequestLevel	(LPCSTR level);			// "": none
	void			LoadLevel		(LPCSTR level);
	u32				SegmentIndex	(u64 t_us) const;		// of the segment that holds t; c_no_segment: none
	bool			SegmentAt		(u64 t_us, SSrmSegment& out) const;
	u64				FirstList		(u32 index, const SSrmSegment& s) const;	// the segment's first list with more than the overlays, kept
	bool			OnLevel			(const SSrmSegment& s, u64 t_us) const;	// the pictures of a level are drawn in it
	bool			Elsewhere		(u64 t_us) const;		// the picture is of an installed level that is not loaded
	void			Look			();						// segment, picture, camera and world of m_t_us
	void			CollectNames	();
	void			Advance			(s64 real_us);
	void			PlaceCamera		(SSrmRenderCamera& camera);
	void			SyncFilms		();
	void			ReadPrompt		();				// worker: the dialog alone, in the recording's language and font
	void			DrawPrompt		();
	float			FarScale		();						// rs_vis_distance of now over that of the recording
	void			OverlaySummary	() const;
	void			GiveFilmsBack	();
	void			ReleaseScene	();
	static unsigned __stdcall	Worker	(void* self);

	EPhase			m_phase;
	string_path		m_name;				// as typed
	string_path		m_next;				// to open when this one is closed, and its file
	wchar_t			m_next_path[512];
	bool			m_quits;			// the process ends: no browser again
	bool			m_closing;			// a Close waits for the event queue: no level is asked for, nothing is shown
	string256		m_why;				// of that Close
	string256		m_ended;			// Why
	wchar_t			m_path[512];
	ISrmDemoReader*	m_reader;
	HANDLE			m_thread;
	volatile long	m_cancel, m_percent;
	long			m_told;				// percent in the log
	u32				m_open_result, m_index_result, m_overlay_result;
	SSrmDemoInfo	m_info;
	CSceneTimeline	m_timeline;
	CBlink			m_blink;
	CActorPp		m_actor_pp;
	SSrm2DList		m_prompt = {};
	xr_vector<srmd::S2DCmd> m_prompt_cmd;
	xr_vector<srmd::S2DCmd> m_kept_cmd;		// of a recorded list that has statistics: the others
	xr_vector<srmd::S2DVertex> m_prompt_vertices;
	CUIMessageBox*	m_change_box = NULL;	// visual only: never registered for input or shown as a dialog
	EVENT			m_event_open, m_event_disconnect;
	bool			m_switch;			// KERNEL:srm_demo is under way

	CSrmDemoLevel*	m_level;			// ours; NULL while none is loaded
	string64		m_level_name;
	u64				m_request_us;
	bool			m_stage;			// CSrmDemoStage runs
	ISrmFrameHost*	m_front;
	ISrmFrameHost*	m_editor;			// NULL: the demo was not opened for the editor
	u64				m_ready_us;			// real time when the level was ready
	u32				m_asked;			// levels asked for since the last seek
	u64				m_play_from;		// Play: the time before it
	bool			m_played;

	u64				m_t_us, m_shown_t_us;
	s64				m_global_us;
	float			m_frame_dt = 0.f;	// recorded frame step at m_picture_us
	float			m_speed;
	u64				m_until_us;			// PlayTo; 0: none
	u64				m_real_us;			// of the last PlanFrame
	u32				m_engine_rest_us;
	SSrmSegment		m_segment;			// that holds m_t_us
	u64				m_picture_us;		// PictureTime
	bool			m_picture_held;		// it is not m_t_us
	SSrmSegment		m_world_segment;	// that holds m_picture_us
	bool			m_in_segment, m_world;
	mutable xr_vector<u64>	m_first_list;	// FirstList per segment of the demo; c_list_unknown: not asked yet
	u32				m_list_commands;	// of the last list drawn
	bool			m_true_rta;			// a lockstep take: the panel shows the true RTA
	xr_vector<srmd::SRunMark>	m_run_marks;	// RUN_START, FINISH and TIMER_RESET of a lockstep take
	CLiveOverlay	m_overlay;			// timer, speedometer, position and crosshair with the variables of now

	int				m_view;
	SFreeCamera		m_free;
	bool			m_free_set;
	SSrmCamSample	m_cam;				// the recorded camera of this picture
	bool			m_cam_valid;		// there is one: never that of an earlier picture
	bool			m_hud_set;
	u32				m_hud;				// SetHud
	SHudPlace		m_hud_place[3];		// SetHudPlace
	bool			m_hud_placed;		// one of them is not as recorded
	bool			m_hud_model;
	SSrmRenderCamera	m_shown_camera;

	xr_vector<u32>	m_visuals, m_effects, m_light_textures;	// dictionary ids of the level segment that is loaded
	u32				m_preload;
	u32				m_missing_visuals, m_missing_effects, m_refused_names;
	xr_vector<IRender_Visual*>	m_held;	// effects made ahead: they keep their textures loaded
	xr_vector<SFilm>	m_films;
};

CSrmSession& Session();

void PlayRegisterCommands();			// SrmPlayConsole.cpp
// Puts the guards before start, load, save and quicksave. Every way to open a demo calls it first; once is enough.
void GuardCommands();
void TestBonesCommand(LPCSTR args);		// SrmTestBones.cpp

}}
