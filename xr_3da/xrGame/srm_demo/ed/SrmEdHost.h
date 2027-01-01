#pragma once

// The engine layer of the demo editor (spec H.10, H.10.6 P26b1): the pure shell (SrmEdShell.h) over the device, the
// input and the frame host. Four parts of SrmGameUnitEd.cpp: SrmEdRender.cpp draws the shell's lists, SrmEdInput.cpp
// gathers its input, SrmEdHost.cpp puts them together and holds the harness command srm_demos_test_shell. Include it
// after the engine's stdafx.h. Main thread only.
//
// Who sets a frame host (the test host here, the player's session later) calls EditorOpen when the demo is there,
// EditorFrame once in every PlanFrame, and EditorClose. EditorFrame runs in PlanFrame because the shell decides the
// demo time that the plan's clocks need; it reads the input of the frame before, as the TAS editor does.

#include "SrmEdShell.h"
#include "../../../srm_demo/SRMFrameHost.h"

namespace srmd { namespace ed {

// ---------------------------------------------------------------------------------------------
// SrmEdHost.cpp
// ---------------------------------------------------------------------------------------------
// The model has to live until EditorClose. The main menu must not be active: it would take the input.
void EditorOpen(IEdModel& m);
void EditorClose();
bool EditorIsOpen();
// One frame of the shell. camera: what BeginShow gives the device; its aspect is 0 where the demo has no picture (the
// game's camera then stays). Anything but eEditorGoesOn: whoever set the host has to end it.
enum EEditorFrame
{
	eEditorGoesOn,
	eEditorClosed,									// by the user: "Close demo" ran
	eEditorNoInterface								// its atlas cannot be built for this size and scale; the log says so
};
EEditorFrame EditorFrame(SSrmRenderCamera& camera);
u32 EditorRealMs();									// real time in ms, also in a job's frame, where Device.dwTimeContinual is the film's
CEdShell& EditorShell();
void TestShell(LPCSTR args);                        // srm_demos_test_shell, harness only

// ---------------------------------------------------------------------------------------------
// SrmEdSessionModel.cpp: the editor over an open demo (the player's session)
// ---------------------------------------------------------------------------------------------
// Reads the file and then ends the game for it. giver: the exclusive owner that hands the game over, or NULL. False: refused,
// play::Session().Why() says it. A file that turns out unplayable later is told the same way (Session().Reading ends).
bool EditorOpenDemo(const wchar_t* path, LPCSTR name, LPCSTR giver);
// From the session, for a demo that was opened so: the game ends for it now; it ends, its reader is still there; it has
// ended and the main menu is open.
void SessionBegins();
void SessionEnds();
void SessionOver(LPCSTR name, LPCSTR why);
void KeysReset();									// srm_demos_keys_reset: the file of the keys anew, with the default keys, to be edited
void EditorJobStarted();							// from the render job: the open editor writes its recovery copy and lets go of the picture and the keys
void PlaceHud(const SEdProject& p);					// the timer, speedometer and position of the session as the project wants them (K.4)
// SrmEdPluginLoad.cpp: the plug-in beside the game (srm_demo/SRMEditorPlugin.h), if there is one, for the demo that EditorOpen
// has opened; and its end, behind EditorClose. After a load this process records no take any more.
void PluginLoad(const wchar_t* demo_path, const IEdModel& m);
void PluginFree();
IEdModel& SessionModel();							// answers "nothing" without a demo; the render job asks it for its cameras

// ---------------------------------------------------------------------------------------------
// SrmEdInput.cpp: a receiver of its own on top of the game's input
// ---------------------------------------------------------------------------------------------
void InputAttach();
void InputDetach();
// Everything that came since the last call. keys: the key table of the shell, for the held keys. drag: the shell has a
// drag open; after a lost focus the frame then carries an Esc, which cancels it. Names in in.key_down are valid until
// the next call.
void InputFrame(const srmui::SKeyTable& keys, bool drag, SEdFrameIn& in);
// What the shell said of the frame: it looks. The pointer then stands still and the mouse turns the view, until the
// button goes up. Esc, the console and a loss of the focus let the mouse go; that Esc does nothing else.
void InputCapture(bool on);
bool InputCaptured();
void InputPointAt(float x, float y);                // puts the pointer there, in pixels
void InputPointerAway(bool away);                   // harness: the pointer is nowhere until it moves

// ---------------------------------------------------------------------------------------------
// SrmEdRender.cpp: draws after the level and before the cursor and the console
// ---------------------------------------------------------------------------------------------
const srmui::ui::SAtlas* RenderAtlas(float ui_scale);   // built for the height of the back buffer; NULL: it cannot be
// What every picture shows until the next call, NULL: nothing. The lists stay the caller's.
// world: the world between the panels (CEdShell::Rects), in pixels; the two world lists are cut to it.
struct SEdLists { const srmui::CWorldDrawList *world_depth, *world_top; const srmui::ui::CDrawList *ui, *overlay; srmui::ui::SRect world; };
void RenderSetLists(const SEdLists* lists);
// A stand-in for the world where no level draws one: the picture is cleared to background and shows scene. NULL: none.
void RenderSetScene(const srmui::CWorldDrawList* scene, u32 background);
// For the harness. hook: frames whose depth-tested list the hook in OnRenderPPUI_main drew, since the start of the game;
// ui and overlay: draw calls, vertices; depth and top: vertices. Empty without lists.
void RenderReport(string256& text);
bool RenderShot(LPCSTR name);						// the last finished frame into $screenshots$\<name>.tga; a window only; name: letters, digits, _ and -

}}

extern float g_srm_demos_editor_ui_scale;           // srm_demos_editor_ui_scale
extern int g_srm_demos_shotpath_limit;              // srm_demos_shotpath_limit
