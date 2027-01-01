#pragma once

// The game-side renderers of the TAS editor's draw lists (spec 4.5, 12, amendments U1, U3, U4): the
// 2D lists of the interface toolkit (ui/TasUiDraw.h) in device pixels with a run-time atlas texture,
// and the world lists of the world layer (ui/TasEdWorldDraw.h) in two passes. Everything runs on the
// main thread inside the render phase. Not to be included from a header of xrGame's precompiled-header
// chain: it brings the C++ standard library.
//
// Where the passes are drawn: the depth-tested world pass from the post-process hook
// (CGamePersistent::OnRenderPPUI_main), where scene colour and depth are still bound on both
// renderers; the see-through world pass and the 2D lists at the tail of CLevel::OnRender. Both hooks
// return at once unless the editor gave them a frame (RenderSetFrame) or the demo of the console command
// "tas_editor_ui demo <page>" is on.
//
// Every pass sets its own states at its start (depth test and write, culling off, alpha blending and
// alpha test, the texture stage through its shader, the scissor) and leaves culling, depth test,
// scissor and the back end's caches as the renderer expects them. Nothing is read back from the
// device; only managed resources are created.

#include "ui/TasUiDraw.h"
#include "ui/TasEdWorldDraw.h"
#include "ui/TasEdWorldLayer.h"

namespace tased {

bool RenderInit();                               // creates the atlas texture "$user$tas_editor_atlas" (managed pool) and the shader reference for hud\default
void RenderShutdown();
const ui::SAtlas* RenderAtlas();                 // rebuilt when the back buffer height or tas_editor_ui_scale changed since the last call
void Render2D(const ui::CDrawList& list);        // device pixels, alpha blending, scissor per command, at most 16000 vertices per draw, never an empty lock
void Render3D(const CWorldDrawList& list, bool see_through_pass, const SWorldFrame& frame);
void RenderOnPostProcessHook();                  // from OnRenderPPUI_main: draws the depth-tested 3D pass of the current frame when a session wants it
void RenderOnLevelTail();                        // from the tail of CLevel::OnRender: the depth-tested pass if the hook did not run this frame, the see-through pass, then 2D
void RenderSetFrame(const CWorldDrawList* world, const SWorldFrame* frame, const ui::CDrawList* ui, const ui::CDrawList* overlay);   // what the tail and the hook draw; NULL clears
// Lifetime: the three lists are kept by pointer and read in every later rendered frame, so they must
// live until the caller passes NULL; the session clears them before it frees them (at the session's
// end and in TasEdSessionLevelDestroy). The frame is copied.

// Additions of this task (TasEdRender.cpp, TasEdAtlasTexture.cpp, TasEdRenderDemo.cpp):
// - One part of a world list (its depth-tested or its see-through lists) with or without the depth
//   test. Render3D(list, see_through, frame) is Render3DPart(list, see_through, !see_through, frame).
void Render3DPart(const CWorldDrawList& list, bool see_through_part, bool depth_test, const SWorldFrame& frame);
// - A world list outside an editor session (the elevator zone highlight, spec 12): Render3DPart with a
//   frame of the device's view, projection and eye and no scissor rectangle.
void RenderWorldStandalone(const CWorldDrawList& list, bool see_through_part, bool depth_test);
// - The shader of the atlas (hud\default with "$user$tas_editor_atlas"); NULL before RenderInit.
ref_shader* RenderAtlasShader();
// - The demo of "tas_editor_ui demo <page>" (TasEdRenderDemo.cpp): on while a page is shown. The tail
//   and the menu draw it instead of the frame of RenderSetFrame.
bool DemoStart(const char* page, string256& out_error);      // a preview page by its name (widgets, session_full and the other pages of xr_3da/tests/preview_pages)
void DemoStop();
bool DemoActive();
// - The editor's own lists (world, interface or overlay) are set: the editor draws the marker pills itself.
bool RenderHasEditorLists();
// - The tas_marker_point pills (TasEdMarkerPills.cpp). MarkerPillsAllowed is FALSE while an in-game window has
//   the input; MarkerPillsDraw draws them, clipped to clip when it is not NULL.
bool MarkerPillsAllowed();
void MarkerPillsDraw(const ui::SRect* clip);
void DemoDraw();                                 // rebuilds the page when the atlas changed, then draws it
// - "tas_editor_ui screenshot <name>": the back buffer at the end of the next rendered frame's editor
//   drawing is written to $screenshots$\tas_test_<name>.tga (24 bit, top row first). The engine's own
//   "screenshot" refuses a windowed game, in which the tests run.
void RequestScreenshot(const char* name);

}

// The engine's hooks, declared by their callers (Level.cpp, GamePersistent.cpp), which do not include
// this header because it brings the C++ standard library.
void TasEdRenderPostProcess();       // = tased::RenderOnPostProcessHook
void TasEdRenderLevelTail();         // = tased::RenderOnLevelTail
void TasEdRenderAppEnd();            // = tased::DemoStop and tased::RenderShutdown, before the device goes
