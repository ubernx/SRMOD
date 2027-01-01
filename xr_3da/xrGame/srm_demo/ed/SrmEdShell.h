#pragma once

// The demo editor as one object (spec H.10.2): CEdShell::Frame is the whole editor. Input, panels, keys to commands,
// commands, clock, camera, drawing, output; in that order, once per host frame. Pure: the engine layer (P26b) gives it a
// model, an atlas and the input of the frame and draws what comes out.
//
// The 2D output is two lists: SEdFrameOut::ui (panels and dialogs) and then OverlayList() (menus, toasts, tooltips).
// SEdFrameOut::camera is the picture of the whole screen: its fov_y_deg is for the screen's aspect, chosen so that the
// frame guide (the render's aspect, EdFrameGuideRect) shows exactly what the render shows. The shell owns the render
// parameters: the aspect is that of EdRenderParamsFor of the range the dialog shows, else of the active range, else of
// the project's preset. SEdFrameIn::render_aspect is used only when those have no size.
// While the model reports a running job (IEdModel::Job) both world lists are empty and no key number is drawn (H.6,
// H.10.5): the engine layer may submit them every frame, nothing of the editor reaches the video.

#include <string>
#include <vector>
#include "SrmEdTypes.h"
#include "SrmEdState.h"
#include "SrmEdProject.h"
#include "SrmEdCommands.h"
#include "SrmEdPanels.h"
#include "SrmEdPlugin.h"
#include "../../srm_ui/SrmUiKeys.h"
#include "../../srm_ui/SrmUiContext.h"
#include "../../srm_ui/SrmUiWorldDraw.h"

namespace srmd { namespace ed {

const double kEdAutosaveSeconds = 30;          // a recovery copy while the project has changes (H.8)
const double kEdGestureSeconds = 0.3;          // roll and fov of a key: one undo step until this long after the last input
const float  kEdNear = 0.1f, kEdFar = 2000;    // the editor's projection planes for its world lists

// The vertical angle of the screen's picture for a camera whose vertical angle is fov_y_render at the render's aspect:
// the render's picture is the frame guide, as large as it fits into the screen.
float EdScreenFovY(float fov_y_render, float render_aspect, float screen_aspect);

class CEdShell
{
public:
	CEdShell();
	void SetAtlas(const srmui::ui::SAtlas* atlas);              // before the first Frame; the engine layer builds it
	void Open(IEdModel& m);                                      // a demo was opened: fresh state, the project file if there is one
	void Frame(const SEdFrameIn& in, SEdFrameOut& out);
	void Close();                                                // writes a recovery copy if the project has changes
	bool IsOpen() const { return m_model != 0; }
	// A plug-in for the open demo (CEdPlugin::Open): its panel is shown at once. PluginClose before the panel's code goes.
	bool PluginOpen(const SrmPluginPanel* panel, const SrmPluginDemo& demo, const SEdPluginSystem& system);
	void PluginClose();
	CEdPlugin& Plugin() { return m_plugin; }

	// For the engine layer and the tests.
	const srmui::ui::CDrawList& OverlayList() const;
	SEdState& State() { return m_s; }
	SEdProject& Project() { return m_p; }
	CEdUndo& Undo() { return m_undo; }
	SEdRunCtx& Ctx() { return m_ctx; }
	SEdPanelState& Panels() { return m_ps; }
	srmui::SKeyTable& Keys() { return m_keys; }
	srmui::ui::CContext& Ui() { return m_ui; }
	const SEdPanelRects& Rects() const { return m_rects; }
	const std::vector<SEdCmd>& LastCommands() const { return m_ran; }   // the commands of the last frame, in the order they ran
	const SEdHit& Hover() const { return m_hover; }
	struct SToast { std::string text; int kind; double start; };
	const std::vector<SToast>& Toasts() const { return m_toasts; }

private:
	void Run(const SEdCmd& c);
	void KeyCommands(const SEdFrameIn& in, std::vector<SEdCmd>& out);
	void WorldMouse(const SEdFrameIn& in, const SEdViewProj& vp, const SEdCamOut& cam, std::vector<SEdCmd>& out);
	void Gesture(int field, float value, double now);           // roll or fov of the key under the playhead
	void EndGesture();                                           // the next roll or fov input starts a new undo step
	float RenderAspect(const SEdFrameIn& in) const;              // width / height of what a render would show now
	void Clock(const SEdFrameIn& in);
	void KeyNumbers(const SEdFrameIn& in);                       // and the labels of every fifth tick
	void PathReadout(const SEdFrameIn& in);
	void Camera(const SEdFrameIn& in, bool world_wheel);
	void Background(double now);                                 // check text, job queue, autosave, HUD, sound, toasts
	bool Pick(const SEdFrameIn& in, const SEdCamOut& cam, SEdPick& out) const;

	IEdModel* m_model;
	const srmui::ui::SAtlas* m_atlas;
	srmui::ui::CContext m_ui;
	SEdState m_s;
	SEdProject m_p;
	CEdUndo m_undo;
	SEdRunCtx m_ctx;
	SEdPanelState m_ps;
	CEdPlugin m_plugin;
	srmui::SKeyTable m_keys;
	SEdPanelRects m_rects;
	std::vector<SEdCmd> m_cmds, m_ran;
	std::vector<SToast> m_toasts;
	srmui::CWorldDrawList m_world_depth, m_world_top;
	SEdCamOut m_cam;                                             // the camera of the last frame (the top bar shows it)
	SEdHit m_hover;
	// The world's own drags.
	bool m_world_down[3];                                        // the button was pressed over the world and is still down
	bool m_handle, m_alt_roll, m_look_moved;
	SEdHit m_hit; SEdViewProj m_hit_vp; float m_handle_pos[3], m_press_x, m_press_y, m_alt_x;
	// Bookkeeping.
	bool m_gesture; double m_gesture_time;
	EEdCmd m_gesture_cmd; int m_gesture_field;                   // what the open gesture edits: the wheel merges only notches of one field
	bool m_job_running; double m_autosave_time;
	uint32_t m_hud_mask; bool m_hud_model, m_hud_known, m_sound;
	int m_focus_index;                                           // the field that had the focus at the start of the frame, -1
	int m_last_dialog;                                           // the dialog of the last frame: the render dialog takes its range when it opens
	double m_now;
};

}}
