#pragma once

// What the TAS side tells the srm demo recorder (design C.3, C.7.6,
// D.2 row 35). The TAS code calls these functions; no srm file looks at TAS state (R1). Engine header: include it
// after the engine's stdafx.h. SRMDemoNoteFeature and SRMDemoExclusiveSet are called without a test of
// g_srm_demo_on (FALSE until the first take): a feature used or a session opened before the first take must count.

enum { SRMD_FLAVOUR_TAS_CAPABLE = 1, SRMD_FLAVOUR_DEBUG_BUILD = 2, SRMD_FLAVOUR_MIXED_BUILD = 4 };	// bits of SRM_DEMO_FLAVOUR
enum
{
	SRMD_FEATURE_REPLAYER = 0, SRMD_FEATURE_LOCKSTEP = 1, SRMD_FEATURE_STRAFEBOT = 2, SRMD_FEATURE_EDITOR_SESSION = 3,
	SRMD_FEATURE_SYNTHETIC_INPUT = 4, SRMD_FEATURE_PREDICTION = 5, SRMD_FEATURE_SAVESTATE = 6, SRMD_FEATURE_OTHER_TOOL = 7,
	SRMD_FEATURE_PLUGIN = 8			// a plug-in of the demo editor was loaded (SRMEditorPlugin.h): this process records no take any more
};
// The features of a demo that say that a tool played. A plug-in of the demo editor shows demos and does not play.
inline u64 SRMDemoToolFeatures(u64 features) { return features & ~(u64(1) << SRMD_FEATURE_PLUGIN); }

// Sticky for the rest of the process: every later take carries the bit (EVT FEATURE, STATE, END). detail: at most
// 63 characters, may be NULL. Main thread.
ENGINE_API void		SRMDemoNoteFeature		(u32 bit, LPCSTR detail);
// One owner at a time may hold the game: the demo editor, its browser or a TAS editor session. A change of the owner
// ends a running take (END reason 4 for the demo editor, "srm_demos_editor", 9 for any other owner); freeing it lets
// auto recording start again. The demo browser, "srm_demos_browser", is neutral: a running take goes on while it is
// set and after it is freed, and it may be changed to "srm_demos_editor" directly, when a demo is opened. FALSE if
// another owner holds the game. Main thread.
ENGINE_API BOOL		SRMDemoExclusiveSet		(LPCSTR owner_or_null);
ENGINE_API LPCSTR	SRMDemoExclusiveOwner	();		// NULL: free

// A turn of the first person view about the world's up axis that a TAS tool draws over the game's camera and that only the
// render sees (the strafebot's smooth camera), so that a demo can show the view either way (E.6a CAM TURN). Radians as
// Fmatrix::rotateY takes them: drawn, the turn that the device camera of the coming render holds already; view, the turn
// of the tool's view at this frame whether it is drawn or not; 0 without one. shift: what the first person model moves by
// when the view is drawn, in metres in the space of the turned camera. Main thread, before the render of each frame: the
// next render camera (hook 5) takes them, a render that was told nothing has no turn. Called after a test of g_srm_demo_on.
ENGINE_API void		SRMDemoNoteViewTurn		(float drawn, float view);
ENGINE_API void		SRMDemoNoteViewHud		(const Fvector& shift);
// The player: where it reads whether the first person view of a demo shows the tool's view (TRUE) or the game's own
// camera (FALSE). Without a source (NULL, the default: a build without the tool) a demo shows the view as it was drawn.
// The BOOL must live as long as the process. Main thread.
ENGINE_API void		SRMDemoViewTurnSource	(const BOOL* tool_view);

// Which random numbers the game uses now, in words: the order in which the physics solver takes its rows, and the seeds of
// the generators. The recorder asks on the main thread. NULL, the default: unknown.
ENGINE_API void		SRMDemoSetRandomSource	(void (*words)(char solver[64], char seeds[128]));

// The word of the present stretch of 4 s of the running take ('slot' counts the stretches from 0); its use is described in
// the maintainers' documents. FALSE without a take, or before its sealed part has begun. Main thread.
ENGINE_API BOOL		SRMDemoTintWord			(u32& slot, u32& bits);

// The shades of the motion icon, described in the maintainers' documents: the vertex colours of its 13 x 15 tiles, row by row
// (SrmHudTint.h), for a state of CUIMotionIcon::EState. The table stays valid, and the next call may change it. Main thread,
// once per frame while the icon is drawn. NULL: draw it as it is.
ENGINE_API const u32*	SRMDemoIconShades	(u32 state);
