// Definitions of SrmEdShell.h. No precompiled header.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include "SrmEdShell.h"
#include "SrmEdCamera.h"
#include "SrmEdCheck.h"
#include "SrmEdGizmo.h"
#include "SrmEdKeys.h"
#include "SrmEdPathEdit.h"
#include "SrmEdRenderDlg.h"
#include "SrmEdTimeline.h"
#include "../../srm_ui/SrmUiWidgets.h"

namespace srmd { namespace ed {

using namespace srmui;
using namespace srmui::ui;

namespace shell_detail {

const float kRad = 0.0174532925f;
const float kMaxDt = 0.25f;
const size_t kToastsKept = 5;
const size_t kCheckTextCap = 8192;

bool Modal(int dialog) { return dialog == eDialogRender || dialog == eDialogCheck || dialog == eDialogHelp || dialog == eDialogPathSave || dialog == eDialogPathLoad || dialog == eDialogCloseAsk; }

// Keys that work while a modal page is open: Esc closes it, F5 and F6 switch between the render dialog and the check.
bool InModal(EEdCmd id) { return id == CMD_ESCAPE || id == CMD_RENDER_DIALOG || id == CMD_CHECK || id == CMD_SAVE; }

bool HasKey(const SInput& in, EKey key) { for (int i = 0; i < in.key_count; ++i) if (in.keys[i] == key) return true; return false; }

// The lists of two projects change places: no copy.
void SwapLists(SEdProject& a, SEdProject& b) { a.shots.swap(b.shots); a.speed.swap(b.speed); a.bookmarks.swap(b.bookmarks); a.ranges.swap(b.ranges); }

}   // namespace shell_detail

float EdScreenFovY(float fov_y_render, float render_aspect, float screen_aspect)
{
	if (!(render_aspect > 0) || !(screen_aspect > 0) || render_aspect <= screen_aspect) return fov_y_render;
	// The render is wider: the guide spans the screen's width, so the horizontal angles are the same.
	const float half = tanf(fov_y_render * 0.5f * shell_detail::kRad) * render_aspect / screen_aspect;
	return 2 * atanf(half) / shell_detail::kRad;
}

CEdShell::CEdShell() : m_model(0), m_atlas(0), m_s(), m_p(), m_ctx(), m_rects(), m_cam(), m_hover(), m_handle(false), m_alt_roll(false), m_look_moved(false), m_hit(), m_hit_vp(),
	m_press_x(0), m_press_y(0), m_alt_x(0), m_gesture(false), m_gesture_time(0), m_gesture_cmd(CMD_NONE), m_gesture_field(0), m_job_running(false), m_autosave_time(0), m_hud_mask(0), m_hud_model(false), m_hud_known(false),
	m_sound(false), m_focus_index(-1), m_last_dialog(eDialogNone), m_now(0)
{
	m_world_down[0] = m_world_down[1] = m_world_down[2] = false;
	m_handle_pos[0] = m_handle_pos[1] = m_handle_pos[2] = 0;
	DefaultKeys(EdActions(), m_keys);
}

void CEdShell::SetAtlas(const SAtlas* atlas) { m_atlas = atlas; }

float CEdShell::RenderAspect(const SEdFrameIn& in) const
{
	const int range = m_s.dialog == eDialogRender && m_ps.render_range >= 0 ? m_ps.render_range : EdActiveRange(m_s, m_p);
	SEdRenderParams r;
	char preset[32];
	EdRenderParamsFor(m_p, range, m_ctx, r, preset);
	if (r.width > 0 && r.height > 0) return (float)r.width / (float)r.height;
	return in.render_aspect > 0 ? in.render_aspect : kEdDefaultAspect;
}
const CDrawList& CEdShell::OverlayList() const { return const_cast<CContext&>(m_ui).Overlay(); }

void CEdShell::Open(IEdModel& m)
{
	m_model = &m;
	SEdInfo info = {};
	m.Info(info);
	m_s = SEdState();
	EdViewDefaults(m_s.view);
	m_s.play.speed = 1; m_s.play.direction = 1; m_s.play.loop_range = -1;
	m_s.play.t_us = m_s.play.return_us = m.ShownTime();
	m_s.show_outline = m_s.show_inspector = true;
	m_s.hud = true;
	m_s.dialog = eDialogNone;
	m_p = EdProjectDefault();
	memcpy(m_p.take_id, info.take_id, sizeof(m_p.take_id));
	snprintf(m_p.take_name, sizeof(m_p.take_name), "%s", info.name);
	m_undo.Clear();
	m_ps = SEdPanelState();
	m_toasts.clear();
	m_handle = m_alt_roll = m_look_moved = m_gesture = m_job_running = m_hud_known = m_sound = false;
	m_world_down[0] = m_world_down[1] = m_world_down[2] = false;
	m_focus_index = -1;
	memset(&m_cam, 0, sizeof(m_cam)); m_cam.shot = -1;
	memset(&m_hover, 0, sizeof(m_hover));
	m_ui.ClearFocus();
	m_ui.ClearAnimations();                                      // the clock of the interface starts again

	// The keys of the user, else the defaults.
	DefaultKeys(EdActions(), m_keys);
	std::string text;
	bool keys_bad = false;
	if (m.ReadFile(eFolderKeys, kEdKeysFile, text) && !text.empty()) keys_bad = !ParseKeys(EdActions(), text, m_keys);
	EdRunCtxReset(m_ctx, m_p, m);
	if (keys_bad)
	{
		SEdMessage message;
		message.text = "demos\\srm_demos_keys.ltx binds no action: the default keys are used";
		message.kind = 1;
		m_ctx.messages.push_back(message);
	}
	// The project of this take, if it was saved, also under an earlier name of the demo; a recovery copy is offered in the
	// menu. A file of this name that belongs to another take (the name holds 4 of the 16 bytes of its id) is offered too,
	// never taken (H.8).
	const auto Tell = [&](int kind, const std::string& line)
	{
		SEdMessage message;
		message.text = line; message.kind = kind;
		m_ctx.messages.push_back(message);
	};
	const std::string present = m_ctx.project_name;
	char name[64];
	SEdProject loaded;
	SCamFileError error = {};
	switch (EdFindProject(m, eFolderProjects, present.c_str(), m_p.take_id, name, loaded, error))
	{
	case eFoundOwn:
		m_p = loaded;
		snprintf(m_p.take_name, sizeof(m_p.take_name), "%s", info.name);
		if (present != name) Tell(0, "Opened the project " + std::string(name) + " of this take: Save writes " + present);
		break;
	case eFoundForeign:
		m_ctx.foreign = true;
		Tell(1, "The project file " + present + " belongs to another take: Esc, then \"Open the project of another take\"");
		break;
	case eFoundBad: {
		char line[160];
		snprintf(line, sizeof(line), "The project %s cannot be read: line %d, %s", present.c_str(), error.line, error.text);
		Tell(1, line);
		break; }
	case eFoundUnread:
		m_ctx.unread = true;
		Tell(1, "The project " + present + " cannot be opened, another program may hold it: close the demo and open it again. A save keeps that file as _old");
		break;
	default: break;
	}
	const EEdFound copy = EdFindProject(m, eFolderRecovery, present.c_str(), m_p.take_id, name, loaded, error);
	if (copy != eFoundNothing)
	{
		m_ctx.recovery = true;
		snprintf(m_ctx.recovery_name, sizeof(m_ctx.recovery_name), "%s", name);
		Tell(0, copy == eFoundForeign ? "A recovery copy of this name belongs to another take: Esc, then \"Open the recovery copy\" takes it into this one"
		                              : "A recovery copy of this project exists: Esc, then \"Open the recovery copy\"");
	}
	// The user's render presets (I.1), read once.
	text.clear();
	if (m.ReadFile(eFolderPresets, kEdPresetsFile, text)) m_ctx.presets_text.swap(text);
	// A project of a longer take, or a hostile file: one message for what lies outside this take.
	std::string outside;
	if (EdOutsideTakeText(m_p, info.length_us, outside))
	{
		SEdMessage message;
		message.text = outside; message.kind = 1;
		m_ctx.messages.push_back(message);
	}
	m_autosave_time = -1;
	m_last_dialog = eDialogNone;
}

void CEdShell::Close()
{
	if (!m_model) return;
	if (m_ctx.dirty) EdWriteRecovery(m_p, *m_model, m_ctx);
	m_model->SetSound(false);
	m_model = 0;
}

bool CEdShell::PluginOpen(const SrmPluginPanel* panel, const SrmPluginDemo& demo, const SEdPluginSystem& system)
{
	if (!m_model || !m_plugin.Open(panel, demo, system)) return false;
	m_s.plugin = m_s.plugin_open = true;
	return true;
}

void CEdShell::PluginClose()
{
	m_plugin.Close();
	m_s.plugin = m_s.plugin_open = m_s.plugin_wide = false;
}

void CEdShell::Run(const SEdCmd& c)
{
	if (c.id == CMD_ESCAPE && m_s.drag.kind != eDragNone) { m_ui.CancelPress(); m_handle = false; m_alt_roll = false; }
	const SEdSelection sel = m_s.sel;
	const int view = m_s.view.active;
	EdRunWith(c, m_s, m_p, m_undo, *m_model, m_ctx);
	m_ran.push_back(c);
	// Undo, redo, another selection or another view end a roll or fov gesture: its eased tail would land on a key
	// with no undo step of its own.
	const bool same_sel = sel.kind == m_s.sel.kind && sel.shot == m_s.sel.shot && sel.index == m_s.sel.index && sel.keys == m_s.sel.keys;
	if (c.id == CMD_UNDO || c.id == CMD_REDO || !same_sel || view != m_s.view.active) EndGesture();
}

void CEdShell::EndGesture()
{
	if (m_gesture) m_s.view.roll_speed = 0;
	m_gesture = false;
}

// ---------------------------------------------------------------------------------------------
// Keys to commands (H.10.2 step 3)
// ---------------------------------------------------------------------------------------------
void CEdShell::KeyCommands(const SEdFrameIn& in, std::vector<SEdCmd>& out)
{
	using namespace shell_detail;
	if (m_ui.KeysTaken()) return;                               // a text field has them, or a menu used Esc
	for (int k = 0; k < in.key_count && in.key_down; ++k)
	{
		const char* name = in.key_down[k];
		if (!name) continue;
		SEdCmd c;
		if (!_stricmp(name, "kESCAPE"))
		{
			// With Alt it belongs to the roll of Alt + drag (H.10.4): it ends that and nothing else. On a key the roll is a drag,
			// which the command takes back.
			if (m_alt_roll && m_s.drag.kind == eDragNone) { m_alt_roll = false; continue; }
			if ((in.held.alt || in.ui.alt) && m_s.drag.kind == eDragNone) continue;
			c = EdCmd(CMD_ESCAPE);
		}
		else
		{
			const int a = ActionForKey(EdActions(), m_keys, name, in.held.ctrl || in.ui.ctrl);
			const SEdKeyCommand& kc = EdActionCommand(a);
			if (kc.id == CMD_NONE) continue;
			c = EdCmd(kc.id, kc.i);
		}
		// Shift + Space is play backwards; the key table knows Ctrl only.
		if (c.id == CMD_PLAY && (in.held.shift || in.ui.shift)) c.id = CMD_PLAY_BACK;
		if (c.id == CMD_SPEED_KEY_SET || c.id == CMD_RANGE_IN || c.id == CMD_RANGE_OUT) c.t = m_s.play.t_us;
		if (c.id == CMD_LOOK_TARGET) m_ctx.pick_valid = Pick(in, m_cam, m_ctx.pick);
		// During a drag only play, pause and Esc; over a modal page only what closes or switches it.
		if (m_s.drag.kind != eDragNone && c.id != CMD_PLAY && c.id != CMD_PLAY_BACK && c.id != CMD_ESCAPE) continue;
		if (Modal(m_s.dialog) && !InModal(c.id)) continue;
		if (m_s.dialog == eDialogMenu && c.id != CMD_ESCAPE) continue;
		out.push_back(c);
	}
}

bool CEdShell::Pick(const SEdFrameIn& in, const SEdCamOut& cam, SEdPick& out) const
{
	memset(&out, 0, sizeof(out));
	if (!m_model || !cam.pose.mask || !in.ui.mouse_valid || in.width <= 0 || in.height <= 0) return false;
	const float aspect = in.width / in.height, ty = tanf(cam.fov_y_deg * 0.5f * shell_detail::kRad), tx = ty * aspect;
	const float nx = (2 * in.ui.mouse_x / in.width - 1) * tx, ny = (1 - 2 * in.ui.mouse_y / in.height) * ty;
	float dir[3], n = 0;
	for (int a = 0; a < 3; ++a) { dir[a] = cam.pose.dir[a] + cam.pose.right[a] * nx + cam.pose.top[a] * ny; n += dir[a] * dir[a]; }
	n = sqrtf(n);
	if (!(n > 0)) return false;
	for (int a = 0; a < 3; ++a) dir[a] /= n;
	return m_model->Pick(cam.pose.pos, dir, m_s.play.t_us, out) && out.kind != ePickNothing;
}

// ---------------------------------------------------------------------------------------------
// The world under the pointer (H.10.4, H.10.5)
// ---------------------------------------------------------------------------------------------
void CEdShell::Gesture(int field, float value, double now)
{
	SEdCmd c = EdCmd(CMD_KEY_FIELD, field, 0, value);
	m_ctx.merge_undo = m_gesture;                                // the first input of a gesture makes its undo step
	Run(c);
	m_ctx.merge_undo = false;
	m_gesture = true; m_gesture_time = now; m_gesture_cmd = CMD_KEY_FIELD; m_gesture_field = field;
}

void CEdShell::WorldMouse(const SEdFrameIn& in, const SEdViewProj& vp, const SEdCamOut& cam, std::vector<SEdCmd>& out)
{
	const SInput& ui = in.ui;
	const bool popup = m_ps.menu_open || m_ps.add_menu_open || m_ps.shot_menu_open || shell_detail::Modal(m_s.dialog);
	const bool over = ui.mouse_valid && !m_ui.MouseTaken() && !popup && Contains(m_rects.world, ui.mouse_x, ui.mouse_y);
	std::vector<SEdShotShown> shown;
	EdShotsShown(m_p, m_s.sel, *m_model, m_s.play.t_us, shown);
	memset(&m_hover, 0, sizeof(m_hover));
	// While a job runs nothing of the path is drawn (step 7), so nothing of it can be picked; the camera keys stay. The
	// last frame's job counts too: between two jobs of "Render all" this frame runs before Background starts the next
	// one, and the last frame drew nothing to pick (R2-C2). A key selected before the job stays open to the keys and
	// to Alt, as before the job.
	SEdJob job = {};
	m_model->Job(job);
	const bool job_running = job.running || m_job_running;
	if (over && m_s.drag.kind == eDragNone && cam.pose.mask && !job_running)
		EdGizmoHit(m_p, m_s.sel, vp, ui.mouse_x, ui.mouse_y, in.ui_scale > 0 ? in.ui_scale : 1, shown, m_hover);

	// Left: Alt rolls; else a handle drags, a key dot or a path line selects.
	if (ui.pressed[0] && over && m_s.drag.kind == eDragNone)
	{
		m_world_down[0] = true;
		if (in.held.alt || ui.alt)
		{
			m_alt_roll = true; m_alt_x = ui.mouse_x;
			// On a key the roll is a drag: one undo step at the release, Esc puts the key back.
			if (EdKeyEditsAngles(m_s, m_p)) { EndGesture(); m_s.drag = SEdDrag(); m_s.drag.kind = eDragNumber; m_s.drag.before = m_p; }
		}
		else if (m_hover.kind == eHitCentre || m_hover.kind == eHitAxis || m_hover.kind == eHitPlane)
		{
			if (EdGizmoPosition(m_p, m_s.sel, m_handle_pos))
			{
				m_handle = true; m_hit = m_hover; m_hit_vp = vp; m_press_x = ui.mouse_x; m_press_y = ui.mouse_y;
				m_s.drag = SEdDrag();
				m_s.drag.kind = eDragHandle; m_s.drag.index = m_hover.key; m_s.drag.axis = m_hover.axis; m_s.drag.before = m_p;
			}
		}
		else if (m_hover.kind == eHitKey)
		{
			const bool same = (m_s.sel.kind == eSelShot || m_s.sel.kind == eSelKeys) && m_s.sel.shot == m_hover.shot;
			if (!same) out.push_back(EdCmd(CMD_SHOT_SELECT, m_hover.shot));
			out.push_back(EdCmd(CMD_KEY_SELECT, m_hover.key, 0, (in.held.shift || ui.shift) && same ? 1.f : 0.f));
		}
		else if (m_hover.kind == eHitPath) out.push_back(EdCmd(CMD_SHOT_SELECT, m_hover.shot));
	}
	if (m_world_down[0] && ui.down[0])
	{
		if (m_handle && m_s.drag.kind == eDragHandle)
		{
			float delta[3];
			if (EdGizmoDrag(m_hit, m_hit_vp, m_handle_pos, m_press_x, m_press_y, ui.mouse_x, ui.mouse_y, in.held.ctrl || ui.ctrl, m_s.grid, delta))
			{
				SEdProject moved = m_s.drag.before;
				if (EdKeyMove(moved, m_s.sel, delta)) { m_p = moved; m_s.drag.changed = true; m_ctx.dirty = true; ++m_ctx.changes; }
				else if (delta[0] == 0 && delta[1] == 0 && delta[2] == 0) { m_p = m_s.drag.before; m_s.drag.changed = false; ++m_ctx.changes; }
			}
		}
		if (m_alt_roll && ui.mouse_x != m_alt_x)
		{
			const float d = (ui.mouse_x - m_alt_x) * kEdRollDegPerPixel;
			m_alt_x = ui.mouse_x;
			if (m_s.drag.kind == eDragNumber && EdKeyEditsAngles(m_s, m_p)) Run(EdCmd(CMD_KEY_FIELD, eFieldRoll, 0, m_p.shots[m_s.sel.shot].path.key[m_s.sel.keys[0]].roll + d));
			else if (m_s.drag.kind != eDragNone) {}                 // Esc ended the drag on a key: the rest of the press does nothing
			else
			{
				if (m_s.view.active != eViewFree) Run(EdCmd(CMD_VIEW, eViewFree));
				m_s.view.free_roll += d;
			}
		}
	}
	if (!ui.down[0]) { m_world_down[0] = false; m_handle = false; m_alt_roll = false; }

	// Right: look, with the mouse captured. Ignored during a drag.
	if (ui.pressed[1] && over && m_s.drag.kind == eDragNone) { m_world_down[1] = true; m_look_moved = false; }
	if (!ui.down[1]) m_world_down[1] = false;
}

// ---------------------------------------------------------------------------------------------
// Clock (H.10.2 step 5)
// ---------------------------------------------------------------------------------------------
void CEdShell::Clock(const SEdFrameIn& in)
{
	SEdPlay& play = m_s.play;
	if (!play.playing || m_s.drag.kind == eDragPlayhead) return;
	if (m_model->Busy(0)) return;                                // the clock stands while a level loads
	float dt = in.real_dt;
	if (!(dt > 0)) return;
	if (dt > shell_detail::kMaxDt) dt = shell_detail::kMaxDt;
	const int64_t step = (int64_t)(dt * 1e6f * play.speed + 0.5f);
	if (!step) return;
	SEdInfo info = {};
	m_model->Info(info);
	const int64_t length = info.length_us < 0 ? 0 : info.length_us > kCamMaxTime ? kCamMaxTime : info.length_us;
	int64_t t = play.t_us + (play.direction < 0 ? -step : step);
	const int r = play.loop_range;
	if (play.loop && r >= 0 && r < (int)m_p.ranges.size() && m_p.ranges[r].t_out > m_p.ranges[r].t_in)
	{
		if (play.direction > 0 && t > m_p.ranges[r].t_out) t = m_p.ranges[r].t_in;
		if (play.direction < 0 && t < m_p.ranges[r].t_in) t = m_p.ranges[r].t_out;
	}
	// L without a range loops the whole take.
	const bool whole = play.loop && !(r >= 0 && r < (int)m_p.ranges.size());
	if (t >= length) { if (whole && play.direction > 0) t = 0; else { t = length; play.playing = false; } }
	else if (t <= 0) { if (whole && play.direction < 0) t = length; else { t = 0; play.playing = false; } }
	t = EdHoldTime(*m_model, t, play.direction);                 // never into a gap
	if (t == play.t_us) return;
	play.t_us = t;
	EdShowWorld(m_s, m_p, *m_model, true);                       // inside a freeze shot of the path view the world stands (K.2)
}

// ---------------------------------------------------------------------------------------------
// Camera (H.10.2 step 6): flying, looking, rolling on real time
// ---------------------------------------------------------------------------------------------
void CEdShell::Camera(const SEdFrameIn& in, bool world_wheel)
{
	SEdHeld held = in.held;
	// A modal page and the editor menu take the keys (Esc, F5, F6, Ctrl+S only): nothing flies, rolls or zooms under them.
	if (shell_detail::Modal(m_s.dialog) || m_s.dialog == eDialogMenu)
	{
		EndGesture();
		m_s.view.roll_speed = 0;
		return;
	}
	if (m_ui.KeysTaken())                                        // a text field has the keys: nothing flies or rolls
	{
		held.forward = held.back = held.left = held.right = held.up = held.down = held.roll_left = held.roll_right = false;
	}
	float wheel = world_wheel ? in.ui.wheel : 0.f;
	const bool alt = held.alt || in.ui.alt;
	held.alt = alt;
	const bool look = m_world_down[1];
	float dx = look ? in.raw_dx : 0.f, dy = look ? in.raw_dy : 0.f;
	// Free flies, follow orbits, third person sets its offsets (P26c); first person and path go to the free view.
	if (look && (dx != 0 || dy != 0) && m_s.view.active != eViewFree && m_s.view.active != eViewFollow && m_s.view.active != eViewThird) Run(EdCmd(CMD_VIEW, eViewFree));
	if (look && (dx != 0 || dy != 0)) m_look_moved = true;

	// Roll and fov go to the key under the playhead in the path view (H.10.4).
	const bool rolling = held.roll_left || held.roll_right || m_s.view.roll_speed != 0;
	if (EdKeyEditsAngles(m_s, m_p) && (rolling || (alt && wheel != 0)))
	{
		const SCamKey& k = m_p.shots[m_s.sel.shot].path.key[m_s.sel.keys[0]];
		SEdView scratch = m_s.view;
		scratch.active = eViewPath;                              // nothing flies
		scratch.free_roll = k.roll; scratch.free_fov = k.fov;
		EdFreeCamStep(scratch, held, 0, 0, alt ? wheel : 0.f, in.real_dt);
		if (scratch.free_roll != k.roll) Gesture(eFieldRoll, scratch.free_roll, m_now);
		if (scratch.free_fov != k.fov) Gesture(eFieldFov, scratch.free_fov, m_now);
		if (alt) wheel = 0;
		held.roll_left = held.roll_right = false;
		// The free camera does not roll meanwhile; the key's eased speed is kept in the view for the next frame.
		m_s.view.roll_speed = 0;
		EdFreeCamStep(m_s.view, held, dx, dy, wheel, in.real_dt);
		m_s.view.roll_speed = scratch.roll_speed;
		return;
	}
	else if ((held.roll_left || held.roll_right || (alt && wheel != 0)) && m_s.view.active != eViewFree) Run(EdCmd(CMD_VIEW, eViewFree));
	EdFreeCamStep(m_s.view, held, dx, dy, wheel, in.real_dt);
}

// ---------------------------------------------------------------------------------------------
// What runs beside: the check, the jobs, autosave, HUD, sound, messages
// ---------------------------------------------------------------------------------------------
void CEdShell::Background(double now)
{
	IEdModel& m = *m_model;
	if (m_ctx.checking)
	{
		std::vector<char> text(shell_detail::kCheckTextCap);
		if (m.CheckText(&text[0], text.size())) { text.back() = 0; m_ctx.check_text = &text[0]; m_ctx.checking = false; }
	}
	SEdJob job = {};
	m.Job(job);
	if (m_job_running && !job.running)
	{
		SEdMessage message;
		message.kind = job.frames == 0 || job.frame < job.frames ? 1 : 0;
		message.text = job.message;
		if (!message.text.empty()) m_ctx.messages.push_back(message);
		// "Render all": the next range by its name, found anew (ranges may have changed meanwhile). One that fails, was
		// deleted or renamed, or lies outside the take is told and does not stop the rest.
		while (!m_ctx.render_next.empty())
		{
			const std::string name = m_ctx.render_next.front();
			m_ctx.render_next.erase(m_ctx.render_next.begin());
			int range = -1;
			for (size_t i = 0; i < m_p.ranges.size() && range < 0; ++i) if (name == m_p.ranges[i].name) range = (int)i;
			SEdMessage skipped;
			skipped.kind = 1;
			if (range < 0) { skipped.text = "The range " + name + " is no longer there: not rendered"; m_ctx.messages.push_back(skipped); continue; }
			SEdInfo info = {};
			m.Info(info);
			if (!EdRangeInTake(m_p.ranges[range], info.length_us)) { skipped.text = "The range " + name + " does not lie inside the take: not rendered"; m_ctx.messages.push_back(skipped); continue; }
			SEdRenderParams params;
			char preset[32];
			EdRenderParamsFor(m_p, range, m_ctx, params, preset);
			m_ctx.render_range = range;
			m.StartRender(m_p, range, params);
			m.Job(job);
			if (job.running) break;
			// The model refused the start and says why in the job's message.
			skipped.text = "The range " + name + " was not rendered" + (job.message[0] ? std::string(": ") + job.message : std::string());
			m_ctx.messages.push_back(skipped);
		}
	}
	m_job_running = job.running;
	// A recovery copy 30 s after the first change that the last one does not hold. Not while a job renders, whose start has
	// written one, and not while the demo plays: the write waits for the disk, which shows as a hitch.
	if (!m_ctx.dirty || m_ctx.changes == m_ctx.copied || m_autosave_time < 0) m_autosave_time = now;
	else if (!job.running && !m_s.play.playing && now - m_autosave_time >= kEdAutosaveSeconds)
	{
		EdWriteRecovery(m_p, m, m_ctx, true);
		m_autosave_time = now;
	}
	if (m_gesture && now - m_gesture_time > kEdGestureSeconds) m_gesture = false;
	// HUD and sound follow the view and the clock.
	uint32_t mask; bool model;
	EdHudFor(m_s, m_p, mask, model);
	if (!m_hud_known || mask != m_hud_mask || model != m_hud_model) { m.SetHud(mask, model); m_hud_mask = mask; m_hud_model = model; m_hud_known = true; }
	const bool sound = m_s.play.playing && m_s.play.direction > 0 && m_s.play.speed == 1 && m_s.drag.kind != eDragPlayhead && !m.Busy(0);
	if (sound != m_sound) { m.SetSound(sound); m_sound = sound; }
	// Messages become toasts.
	for (size_t i = 0; i < m_ctx.messages.size(); ++i)
	{
		SToast t = { m_ctx.messages[i].text, m_ctx.messages[i].kind, now };
		m_toasts.push_back(t);
	}
	m_ctx.messages.clear();
	while (m_toasts.size() > shell_detail::kToastsKept) m_toasts.erase(m_toasts.begin());
}

// The numbers of the key dots in the world, under the panels; of numbers that would cover each other only the first.
void CEdShell::KeyNumbers(const SEdFrameIn& in)
{
	if (!m_cam.pose.mask || m_s.play.playing) return;
	SEdViewProj vp;
	EdViewProjOf(m_cam, in.width, in.height, kEdNear, kEdFar, vp);
	std::vector<SEdShotShown> shown;
	EdShotsShown(m_p, m_s.sel, *m_model, m_s.play.t_us, shown);
	std::vector<SEdKeyPlace> places;
	EdKeyPlaces(m_p, m_s.sel, vp, shown, places);
	CDrawList& d = m_ui.Draw();
	std::vector<SRect> taken;
	const auto box_of = [this, &d](const SEdKeyPlace& place, char (&number)[16])
	{
		snprintf(number, sizeof(number), "%d", place.key + 1);
		const float w = Snap(d.TextWidth(eFontSmall, number) + m_ui.Px(8)), h = Snap(d.LineHeight(eFontSmall) + m_ui.Px(3));
		return MakeRect(Snap(place.x - w * 0.5f), Snap(place.y + m_ui.Px(10)), w, h);
	};
	const auto inside = [this](const SRect& box) { return Contains(m_rects.world, box.x0, box.y0) && Contains(m_rects.world, box.x1 - 1, box.y1 - 1); };
	// Which numbers are too crowded goes by the order of the keys and never by the playhead, or they would jump while it
	// moves. With srm_demos_shotpath_limit only the drawn keys count, so crowded ones may change when the range moves.
	// Every place is looked at: the limit is on the numbers that stand, not on the keys that ask for one.
	std::vector<size_t> standing;                                // places whose number has room
	for (size_t i = 0; i < places.size(); ++i)
	{
		char number[16];
		const SRect box = box_of(places[i], number);
		bool room = inside(box);
		for (size_t k = 0; k < taken.size() && room; ++k) room = !(box.x0 < taken[k].x1 && taken[k].x0 < box.x1 && box.y0 < taken[k].y1 && taken[k].y0 < box.y1);
		if (!room) continue;
		taken.push_back(box);
		standing.push_back(i);
	}
	const auto chosen = [this](const SEdKeyPlace& place)
	{
		return m_s.sel.kind == eSelKeys && m_s.sel.shot == place.shot && std::find(m_s.sel.keys.begin(), m_s.sel.keys.end(), place.key) != m_s.sel.keys.end();
	};
	// Where more numbers would stand than there may be, those of the keys nearest in time to the playhead stay, not those
	// that come first in the project. The selected shot keeps its own before all others, its selected keys first.
	const size_t kMostNumbers = 512;
	if (standing.size() > kMostNumbers)
	{
		std::vector<std::pair<std::pair<int, int64_t>, size_t> > nearest; // rank and time from the playhead, place
		for (size_t n = 0; n < standing.size(); ++n)
		{
			const SEdKeyPlace& place = places[standing[n]];
			const SCamShot& shot = m_p.shots[place.shot];
			const int64_t apart = EdPathStart(shot) + shot.path.key[place.key].t_us - m_s.play.t_us;
			const bool of_selected = (m_s.sel.kind == eSelShot || m_s.sel.kind == eSelKeys) && m_s.sel.shot == place.shot;
			const int rank = chosen(place) ? 0 : of_selected ? 1 : 2;
			nearest.push_back(std::make_pair(std::make_pair(rank, apart < 0 ? -apart : apart), standing[n]));
		}
		std::nth_element(nearest.begin(), nearest.begin() + kMostNumbers, nearest.end());
		standing.clear();
		for (size_t n = 0; n < kMostNumbers; ++n) standing.push_back(nearest[n].second);
	}
	taken.clear();                                               // the tick labels give way to what is drawn only
	for (size_t n = 0; n < standing.size(); ++n)
	{
		const SEdKeyPlace& place = places[standing[n]];
		char number[16];
		const SRect box = box_of(place, number);
		taken.push_back(box);
		const bool selected = chosen(place);
		d.RoundRect(box, m_ui.Px(4), selected ? WithAlpha(kAccent, 0.9f) : 0xC0141820);
		d.TextIn(eFontSmall, box, 0, 0, selected ? kOnAccent : kText, number);
	}
	// Every fifth tick of film seconds gets its number (parity with the TAS editor), where the key numbers leave room.
	std::vector<SEdTickPlace> ticks;
	EdTickPlaces(m_p, vp, shown, ticks);
	for (size_t i = 0; i < ticks.size() && taken.size() < 1024; ++i)
	{
		char label[16];
		snprintf(label, sizeof(label), "%d s", ticks[i].seconds);
		const float w = Snap(d.TextWidth(eFontSmall, label) + m_ui.Px(8)), h = Snap(d.LineHeight(eFontSmall) + m_ui.Px(3));
		const SRect box = MakeRect(Snap(ticks[i].x - w * 0.5f), Snap(ticks[i].y - h - m_ui.Px(10)), w, h);
		bool room = Contains(m_rects.world, box.x0, box.y0) && Contains(m_rects.world, box.x1 - 1, box.y1 - 1);
		for (size_t k = 0; k < taken.size() && room; ++k) room = !(box.x0 < taken[k].x1 && taken[k].x0 < box.x1 && box.y0 < taken[k].y1 && taken[k].y0 < box.y1);
		if (!room) continue;
		taken.push_back(box);
		d.RoundRect(box, m_ui.Px(4), 0xA0141820);
		d.TextIn(eFontSmall, box, 0, 0, kTextDim, label);
	}
}

// Over a path under the pointer (the hit test of the last frame): its demo time, film time and the camera's speed
// there, as the TAS editor reads out a place of its path.
void CEdShell::PathReadout(const SEdFrameIn& in)
{
	if (m_hover.kind != eHitPath || !in.ui.mouse_valid || m_hover.shot < 0 || m_hover.shot >= (int)m_p.shots.size()) return;
	const SCamShot& shot = m_p.shots[m_hover.shot];
	CSpeedMap film;
	film.Build(m_p.speed.empty() ? 0 : &m_p.speed[0], (int)m_p.speed.size());
	char demo[32], film_text[32], line[128];
	EdTimeText(m_hover.t_us, 3, false, demo, sizeof(demo));
	EdTimeText(film.FilmOfDemo(m_hover.t_us), 3, false, film_text, sizeof(film_text));
	snprintf(line, sizeof(line), "%s \xB7 film %s \xB7 %.2f m/s", demo, film_text, EdPathSpeed(shot, m_hover.t_us));
	CDrawList& o = m_ui.Overlay();
	const float pad = m_ui.Px(10), h = Snap(o.LineHeight(eFontSmall) + m_ui.Px(10)), w = Snap(o.TextWidth(eFontSmall, line) + pad * 2);
	float x = Snap(in.ui.mouse_x + m_ui.Px(16)), y = Snap(in.ui.mouse_y + m_ui.Px(18));
	if (x + w > m_rects.screen.x1) x = Snap(in.ui.mouse_x - m_ui.Px(16) - w);
	if (y + h > m_rects.screen.y1) y = Snap(in.ui.mouse_y - m_ui.Px(18) - h);
	const SRect pill = MakeRect(x, y, w, h);
	o.RoundRect(pill, m_ui.Px(kRadiusField), kMenuFill);
	o.RoundRectLine(pill, m_ui.Px(kRadiusField), 1, kWidget);
	o.TextIn(eFontSmall, MakeRect(pill.x0 + pad, pill.y0, w - pad * 2, h), -1, 0, kText, line);
}

// ---------------------------------------------------------------------------------------------
// One frame
// ---------------------------------------------------------------------------------------------
void CEdShell::Frame(const SEdFrameIn& in, SEdFrameOut& out)
{
	using namespace shell_detail;
	memset(&out, 0, sizeof(out));
	m_ran.clear();
	if (!m_model || !m_atlas) { out.ui = &m_ui.Draw(); out.world_depth = &m_world_depth; out.world_top = &m_world_top; return; }
	IEdModel& m = *m_model;
	m_now = in.ui.time;
	const float render_aspect = RenderAspect(in);
	m_ctx.aspect = render_aspect;

	// 1. Input. Right button down drops the focus of a text field without a commit.
	SInput ui_in = in.ui;
	ui_in.screen_w = in.width; ui_in.screen_h = in.height;
	ui_in.scale = DrawScale(in.height, in.ui_scale > 0 ? in.ui_scale : 1);
	if (ui_in.pressed[1]) m_ui.ClearFocus();
	m_focus_index = -1;
	for (size_t i = 0; i < m_ps.fields.size(); ++i) if (m_ui.Focused(m_ps.fields[i])) m_focus_index = (int)i;

	// 2. Layout and widgets: they emit commands.
	m_ui.BeginFrame(ui_in, m_atlas);
	m_cmds.clear();
	m_ps.fields.clear();
	m_ps.want_dialog = -1;
	EdLayout(in.width, in.height, ui_in.scale, m_s, m_ctx, EdInspectorWanted(m_s, m_p), m_rects);
	SEdPanelIn panels(m_ui, m_s, m_p, m, m_ctx, m_keys, m_ps, m_cmds);
	EdWorldOverlays(panels, m_rects, render_aspect, true);
	// While a render job runs nothing of the editor may reach the world (H.6, H.10.5): the job draws into the same back
	// buffer, so the key numbers, the path, the frusta and the handles would be in every frame of the video.
	SEdJob job = {};
	m.Job(job);
	if (!job.running) KeyNumbers(in);
	const bool modal = Modal(m_s.dialog);
	if (modal) m_ui.PushDisabled(0);
	if (!m_ctx.panels_hidden)
	{
		std::vector<SEdLane> lanes;
		EdTimelineBuild(m_s, m_p, m, lanes);
		char render_key[32], check_key[32];
		EdActionKeys(m_keys, eActRender, render_key, sizeof(render_key));
		EdActionKeys(m_keys, eActCheck, check_key, sizeof(check_key));
		EdTransportBar(m_ui, m_rects.transport, m_s, m_cmds, render_key, check_key);
		if (!modal) EdTimelinePanel(m_ui, m_rects.timeline, lanes, m_p, m, m_s, m_cmds);
		else
		{
			// The time line reads the wheel and the middle button itself: under a page it draws on a copy whose
			// changes and commands are dropped. The copy leaves out the project that an open drag keeps (up to
			// 2 MB, every frame): the time line under a page starts no drag that would need it.
			SEdProject kept;
			SwapLists(kept, m_s.drag.before);
			SEdState scratch = m_s;
			SwapLists(kept, m_s.drag.before);
			std::vector<SEdCmd> dropped;
			EdTimelinePanel(m_ui, m_rects.timeline, lanes, m_p, m, scratch, dropped);
		}
		EdOutline(panels, m_rects.outline);
		SEdInfo info = {};
		m.Info(info);
		EdInspector(panels, m_rects.inspector, info.sealed_us);
		if (m_s.plugin) { m_plugin.Panel(panels, m_rects.plugin); m_plugin.TakeMessages(m_ctx.messages); }
	}
	EdTopBar(panels, m_rects.top, m_cam, m_undo.UndoCount(), m_undo.RedoCount(), m_s.plugin ? m_plugin.Title() : 0);
	// A cut text asks for its tooltip whatever lies over it: under a page nothing shows one.
	if (modal) { m_ui.PopDisabled(); m_ui.RequestTooltip(0); }
	m_ps.modal_fields = m_ps.fields.size();
	EdRenderDialog(panels, m_rects.screen, m_ctx.render_custom);
	EdCheckPanel(panels, m_rects.screen);
	EdHelpPage(panels, m_rects.screen);
	EdPathDialog(panels, m_rects.screen);
	EdCloseAsk(panels, m_rects.screen);
	EdPopups(panels, m_rects);
	if (!job.running && !modal && m_s.drag.kind == eDragNone) PathReadout(in);
	// Tab moves the focus on to the next field (the field itself commits on Tab).
	// Under a modal page Tab stays among its own fields: those behind it are disabled.
	{
		const size_t first = modal ? m_ps.modal_fields : 0, count = m_ps.fields.size() - first;
		if (m_focus_index >= (int)first && HasKey(ui_in, eKeyTab) && count) m_ui.SetFocus(m_ps.fields[first + (m_focus_index - first + 1) % count]);
	}
	{
		std::vector<std::string> texts; std::vector<Color> dots; std::vector<double> started;
		for (size_t i = 0; i < m_toasts.size(); ++i)
		{
			if (m_now - m_toasts[i].start > kSlideSeconds * 2 + kToastSeconds) continue;      // gone (Toasts): it has no say in the place of the others
			texts.push_back(m_toasts[i].text); dots.push_back(m_toasts[i].kind ? kError : kAccent); started.push_back(m_toasts[i].start);
		}
		// Centred pills under the top bar, as the TAS editor has them; no wider than the world between the panels. Beside the
		// panel of a plug-in, which can reach over the middle of the screen, they stand in the middle of the world; a text that
		// would be cut there lies over the panels instead.
		const bool beside = Width(m_rects.plugin) > 0;
		const SRect& middle = beside ? m_rects.world : m_rects.screen;
		float centre = Snap((middle.x0 + middle.x1) * 0.5f);
		float half = std::min(centre - m_rects.world.x0, m_rects.world.x1 - centre) - m_ui.Px(12);
		float widest = 0;
		for (size_t i = 0; beside && i < texts.size(); ++i) widest = std::max(widest, m_ui.Draw().TextWidth(eFontSmall, texts[i].c_str()));
		if (widest + m_ui.Px(kToastPadX) * 2 + m_ui.Px(kToastDot) * 2 + m_ui.Px(kToastDotGap) > half * 2)
		{
			centre = Snap((m_rects.screen.x0 + m_rects.screen.x1) * 0.5f);
			half = Width(m_rects.screen) * 0.5f - m_ui.Px(12);
		}
		const SRect area = MakeRect(centre - half, m_rects.top.y1 + m_ui.Px(12), half * 2, m_ui.Px(200));
		if (!texts.empty()) ::srmui::ui::Toasts(m_ui, area, texts, dots, started);
	}
	Tooltips(m_ui);
	m_ui.EndFrame();
	if (m_ps.want_dialog >= 0) m_s.dialog = m_ps.want_dialog;
	const size_t from_panels = m_cmds.size();
	m_s.focus_field = 0;
	for (size_t i = 0; i < m_ps.fields.size(); ++i) if (m_ui.Focused(m_ps.fields[i])) m_s.focus_field = m_ps.fields[i];

	// The camera of the last state, for the world under the pointer.
	SEdCamOut cam = m_cam;
	SEdViewProj vp;
	EdViewProjOf(cam, in.width, in.height, kEdNear, kEdFar, vp);

	// 3. and 4. Keys to commands, the world's commands; then every command in order.
	KeyCommands(in, m_cmds);
	WorldMouse(in, vp, cam, m_cmds);
	for (size_t i = 0; i < m_cmds.size(); ++i)
	{
		const SEdCmd& c = m_cmds[i];
		// A widget that emits while its press is held (a number scrubbed, whatever its command) is one drag: one undo
		// step, Esc takes it back (H.10.2).
		if (i < from_panels && m_s.drag.kind == eDragNone && ui_in.down[0] && m_ui.AnyActive())
		{
			m_s.drag = SEdDrag();
			m_s.drag.kind = eDragNumber; m_s.drag.before = m_p;
		}
		// The wheel over a panel's number: notches of one field within kEdGestureSeconds are one undo step.
		if (i < from_panels && ui_in.wheel != 0 && !ui_in.down[0] && m_s.drag.kind == eDragNone)
		{
			m_ctx.merge_undo = m_gesture && m_gesture_cmd == c.id && m_gesture_field == c.i;
			Run(c);
			m_ctx.merge_undo = false;
			m_gesture = true; m_gesture_time = m_now; m_gesture_cmd = c.id; m_gesture_field = c.i;
			continue;
		}
		Run(c);
	}
	// The drag ends when the left button is up: its copy becomes one undo step if anything changed.
	if (m_s.drag.kind != eDragNone && !ui_in.down[0])
	{
		if (m_s.drag.kind != eDragPlayhead && m_s.drag.changed) m_undo.Push(m_s.drag.before);
		m_s.drag = SEdDrag();
	}
	if (m_ctx.close) { out.close = true; m_ctx.close = false; }
	// The render dialog opens on the active range (the selected one, else the one under the playhead).
	const bool render_opened = m_s.dialog == eDialogRender && m_last_dialog != eDialogRender;
	if (render_opened) { m_ps.render_range = EdRenderRangeAtOpen(m_s, m_p); m_ps.range_menu_open = false; }
	m_last_dialog = m_s.dialog;
	// The dialog's probe and memory lines (H.10.8): asked when it opens, when what they depend on changed, while pending.
	if (m_s.dialog == eDialogRender)
	{
		SEdJob now = {};
		m.Job(now);
		if (!now.running) EdRenderCheckUpdate(m, m_p, m_ctx, m_ps.render_range, render_opened, m_ps.checks);
	}

	// 5. Clock. 6. Camera.
	Clock(in);
	EdShowWorld(m_s, m_p, m, false);                             // a view switch or an edit begins or ends a freeze
	const bool world_wheel = in.ui.wheel != 0 && in.ui.mouse_valid && !m_ui.MouseTaken() && m_s.drag.kind == eDragNone && !m_world_down[0] &&
	                         Contains(m_rects.world, in.ui.mouse_x, in.ui.mouse_y);
	Camera(in, world_wheel);
	EdCamera(m_s, m_p, m, m_s.play.t_us, render_aspect, m_cam);
	m_cam.fov_y_deg = EdScreenFovY(m_cam.fov_y_deg, render_aspect, in.height > 0 ? in.width / in.height : kEdDefaultAspect);
	Background(m_now);

	// 7. Draw the world lists with this frame's camera.
	m_world_top.Clear(); m_world_depth.Clear();
	m.Job(job);
	if (m_cam.pose.mask && !job.running)
	{
		EdViewProjOf(m_cam, in.width, in.height, kEdNear, kEdFar, vp);
		EdWorldDraw(m_s, m_p, m, vp, m_hover, m_world_depth, m_world_top);
	}

	// 8. Output.
	out.camera = m_cam;
	out.ui = &m_ui.Draw();
	out.world_depth = &m_world_depth;
	out.world_top = &m_world_top;
	out.capture_mouse = m_world_down[1];
}

}}
