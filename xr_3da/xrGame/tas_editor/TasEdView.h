#pragma once

// The editor's view of the level (spec 7.4, 11.7, amendments F6, F8, F9, F10): the camera the frame is
// rendered through, the HUD and the actor's body outside first person, the mod's overlays while the
// editor's panels are visible, the master volume while ticks run off real time, a ray against the
// static level geometry and the level changers of the level. Nothing here is visible to the
// simulation: the engine renders through the editor camera only between saving and restoring the
// device camera (CRenderDevice, tas_ed_render), psHUD_Flags is never written, the actor's visibility
// flag is read by rendering only, the volume is the sound device's listener gain, and the ray uses a
// collider of its own.
//
// With no session open nothing here acts: every hook returns at once (the state is set only while a
// session is open and cleared by ViewSessionEnd).
//
// This header names the front end's types without including their headers (core/TasEdModel.h and
// TasEdSession.h define the same enum names), so that the session's and the engine's files can include
// it.

class CObject;
struct SSrmRenderCamera;
typedef SSrmRenderCamera STASEdRenderCamera;	// TASEditorHost.h

namespace tased {

struct SCameraPose;
struct SShellOutput;
struct SLevelChangerView;
class IWorldQuery;

void ViewSetCamera(const SCameraPose* pose);     // NULL: the actor's own view; the session's RenderCamera answers from this
bool ViewHudHidden();                            // read by CHUDManager: weapon and UI render calls return at once while TRUE
bool ViewHudMapHidden();                         // read by CUIMainIngameWnd: its pieces (the minimap under the top bar, the motion icon and the bars at the timeline's edge) are not drawn while TRUE (first person with the panels shown, spec F9)
void ViewApply(const SShellOutput& out);         // camera, HUD and body visibility, overlay flag (the sound mute is ViewFrame's, spec F10)
IWorldQuery& ViewWorldQuery();                   // ray against the static level geometry
void ViewCollectLevelChangers(xr_vector<SLevelChangerView>& out);   // from the client objects of the level, once per boot
const xr_vector<SLevelChangerView>& ViewLevelChangers();          // the same list without a copy (empty without a level)
void ViewDevDumpChangers(const char* prefix);                      // tas_editor_dev changer_shapes: the cached list, and one made now, in the log

// Additions of this task.
bool ViewRenderCamera(STASEdRenderCamera& out);  // the session's RenderCamera: FALSE keeps the game's camera; with an editor camera the actor's post-process effects are reset for the render
void ViewHudBeforeDraw();                        // CHUDManager::RenderUI, when the HUD is drawn: on the first frame back in first person the main in-game window is updated once
void ViewAfterActorUpdate(CObject* actor);       // CActor::shedule_Update after its own setVisible: the body is shown outside first person
// The actor's bones after a tick of a run that records or compares the path (design 2026-12-09-tas-grenade-stable, A4, round
// 2 ruling 3), from the session's AfterTick: in a session, in a live world, on R1, under CHUDManager::Render_First's own
// conditions, CalculateBones(TRUE) on the actor's visual, as R1's first-person frame makes it in Render_First's shadow pass.
// In every view; a first-person frame that renders afterwards makes the same call with the same time stamp (an early out).
void ViewLiveBones();
// Once per frame from the session's PlanFrame while it is not idle: the interim camera of the console
// commands (until the shell is wired in) and the sound mute (off_real_time: ticks run at a pace other
// than real time, spec F10: the master volume is 0 at any pace other than real time).
void ViewFrame(bool off_real_time);
void ViewBootEnd();                              // the session's autostart point of every boot: the changer list is made again
void ViewAppEnd();                               // the application's end: the editor camera and the changer list are freed
void ViewSessionEnd();                           // everything back: the actor's camera, HUD, body, overlays, volume; the console camera to first person
// The console commands (TasEdConsole.cpp): "tas_editor_cam <free|follow|first|top>",
// "tas_editor_cam_set <x,y,z,yaw_deg,pitch_deg>", "tas_editor_cam_bookmark <save|load> <1..4>",
// "tas_editor_view_dump" and "tas_editor_view_hud". Each logs its result or an error line.
void ViewConsoleMode(const char* mode);
void ViewConsoleSet(const char* args);
void ViewConsoleBookmark(const char* args);
void ViewConsoleDump();
void ViewConsoleHud(const char* args);           // "tas_editor_view_hud <auto|show|hide>" (a switch of the tests): the HUD drawn or hidden whatever the view; auto follows the view; back to auto at the session's end
// Addition of plan 2 Task 14: TRUE from the first tas_editor_cam or tas_editor_cam_set of a session
// (a bookmark load included) to its end or to "tas_editor_cam editor". The view is then the
// console's: the editor's frame (TasEdFrame.cpp) neither applies the shell's camera nor draws, and
// the shell gets an empty input frame.
bool ViewConsoleCamera();

}

// Provided by the session's files for the view (TasEdSession.cpp), with plain types only.
bool TasEdSessionOpen();                                            // a session is open (not idle)
