// Preview pages of the demo editor's whole screen (spec H.2, H.10.7), the shell over the fake take, frames of synthetic
// input, the world as plain boxes over a grey sky:
//   ed_shell                 every panel; a key selected (channels, look-at on the actor), the pointer on its X arrow; chips
//                            "TAS used" and "not checked"; a Cyrillic demo name
//   ed_shell_no_outline      outline off; a shot selected (its inspector); the check says "altered"
//   ed_shell_no_inspector    inspector off, playing at 0.5x in the path view
//   ed_shell_hidden          all panels off (Tab); a level is loading
//   ed_shell_not_installed   the playhead in a level that is not installed
//   ed_shell_missing         a key whose look-at target is not there; its fov field has the focus
//   ed_shell_speed, ed_shell_range, ed_shell_bookmark, ed_shell_multi   the inspector of each selection
//   ed_shell_shot_third      a third person shot: its in and out fields, its offsets
//   ed_shell_third           the third person view moved by wheel and right drag; its values in the inspector (P26c)
//   ed_shell_hud             the HUD section unfolded: chips and where a render puts timer, speedometer, position (K.4)
//   ed_shell_hover           the pointer on the path: demo time, film time, speed; tick labels; a centred toast; "unsaved"
//   ed_shell_first           a first person shot smoothed over 0.2 s (K.1)
// ed_dialogs.cpp draws its pages with EdShellPage of this file.
#define _CRT_SECURE_NO_WARNINGS
#include <string.h>
#include "../srm_ui_preview.h"
#include "../srm_ui_soft.h"
#include "ed_marks.h"
#include "../srm_ed_fake_model.h"
#include "xrGame/srm_ui/SrmUiWidgets.h"
#include "xrGame/srm_demo/ed/SrmEdShell.h"
#include "xrGame/srm_demo/ed/SrmEdCamera.h"
#include "xrGame/srm_demo/ed/SrmEdGizmo.h"
#include "xrGame/srm_demo/ed/SrmEdPathEdit.h"
#include "xrGame/srm_demo/ed/SrmEdTimeline.h"

using namespace srm_preview;
using namespace srmd::ed;

enum EEdShellPage { ePageAll, ePageNoOutline, ePageNoInspector, ePageHidden, ePageNotInstalled, ePageMissing, ePageSpeed, ePageRange, ePageBookmark, ePageMulti,
                    ePageRender, ePageRenderEncoder, ePageRenderMemory, ePageRenderProgress, ePageCheck, ePageMenu, ePageHelp, ePageHelpMouse,
                    ePageRenderRanges, ePageRenderAll, ePageRenderCancel, ePageShotThird, ePagePathSaveAsk, ePagePathLoad,
                    ePageRenderPending, ePagePresetAsk, ePageCloseAsk, ePageThird, ePageHud, ePageHover, ePageFirst, ePageRenderAllRefused };
void EdShellPage(SCanvas& c, int page);

namespace {

const int64_t kMs = 1000, kSecond = 1000000;
const Color kSkyTop = 0xFF6F7C89, kGround = 0xFF4B5245, kGrid = 0xFF555D4F, kWall = 0xFF59626C, kWallSide = 0xFF4A525B, kBody = 0xFF7A858F;

srmui::SVec V(float x, float y, float z) { const srmui::SVec v = { x, y, z }; return v; }

void Box(srmui::CWorldDrawList& out, const srmui::SVec& lo, const srmui::SVec& hi, Color top, Color side)
{
	const srmui::SVec k[8] = { V(lo.x, lo.y, lo.z), V(hi.x, lo.y, lo.z), V(hi.x, hi.y, lo.z), V(lo.x, hi.y, lo.z), V(lo.x, lo.y, hi.z), V(hi.x, lo.y, hi.z), V(hi.x, hi.y, hi.z), V(lo.x, hi.y, hi.z) };
	out.Quad(false, k[0], k[1], k[2], k[3], side); out.Quad(false, k[4], k[5], k[6], k[7], side);
	out.Quad(false, k[0], k[4], k[7], k[3], Mix(side, kOnAccent, 0.2f)); out.Quad(false, k[1], k[5], k[6], k[2], Mix(side, kOnAccent, 0.2f));
	out.Quad(false, k[3], k[2], k[6], k[7], top);
}

// The fake level: ground with a grid, the wall, the actor and the puppets as plain bodies.
void Level(srmui::CWorldDrawList& out, const CFakeModel& m, int64_t now)
{
	const float tile = 2, line = 0.04f;
	for (float x = -60; x < 60; x += tile)
		for (float z = -50; z < 70; z += tile)
		{
			out.Quad(false, V(x, 0, z), V(x + tile, 0, z), V(x + tile, 0, z + tile), V(x, 0, z + tile), kGround);
			if (fmodf(x + 60, 4) == 0) out.Quad(false, V(x, 0.001f, z), V(x + line, 0.001f, z), V(x + line, 0.001f, z + tile), V(x, 0.001f, z + tile), kGrid);
			if (fmodf(z + 50, 4) == 0) out.Quad(false, V(x, 0.001f, z), V(x + tile, 0.001f, z), V(x + tile, 0.001f, z + line), V(x, 0.001f, z + line), kGrid);
		}
	for (float x = kFakeWallMin[0]; x < kFakeWallMax[0]; x += 2) Box(out, V(x, 0, kFakeWallMin[2]), V(x + 2, kFakeWallMax[1], kFakeWallMax[2]), kWall, kWallSide);
	float p[3];
	const auto Body = [&out](const float feet[3], Color c)
	{
		Box(out, V(feet[0] - 0.22f, 0, feet[2] - 0.16f), V(feet[0] + 0.22f, 1.45f, feet[2] + 0.16f), c, Mix(c, kOnAccent, 0.3f));
		Box(out, V(feet[0] - 0.13f, 1.5f, feet[2] - 0.13f), V(feet[0] + 0.13f, 1.8f, feet[2] + 0.13f), c, Mix(c, kOnAccent, 0.2f));
	};
	if (m.Target(srmui::eLookActor, "", 0, now, p)) { p[1] -= 1; Body(p, 0xFF9AA6B2); }
	for (size_t i = 0; i < m.puppets.size(); ++i) if (m.Target(srmui::eLookPuppet, m.puppets[i].name, m.puppets[i].ordinal, now, p)) { p[1] -= 1; Body(p, kBody); }
}

struct SStage
{
	SCanvas& c;
	CFakeModel m;
	CEdShell sh;
	SEdFrameIn in;
	SEdFrameOut out;
	double time;
	float mx, my; bool valid;
	std::vector<const char*> keys;

	SStage(SCanvas& canvas, int64_t t0) : c(canvas), time(20), mx(-1), my(-1), valid(false)
	{
		memset(&out, 0, sizeof(out));
		strcpy(m.info.name, "\xEF\xE1_\xE0\xE3\xF0\xEE\xEF\xF0\xEE\xEC");      // a Cyrillic name, Windows-1251
		m.info.tas = eTasUsed;
		m.Show(t0); while (m.Busy(0)) {}
		sh.SetAtlas(c.atlas);
		sh.Open(m);
		Frame();
	}
	SEdState& s() { return sh.State(); }
	SEdProject& p() { return sh.Project(); }
	void Blank()
	{
		memset(&in, 0, sizeof(in));
		in.ui.mouse_x = mx; in.ui.mouse_y = my; in.ui.mouse_valid = valid;
		in.width = (float)c.width; in.height = (float)c.height; in.ui_scale = 1; in.render_aspect = 16.f / 9; in.real_dt = 1.f / 60;
	}
	void Go()
	{
		time += 1.0 / 60;
		in.ui.time = time;
		in.key_down = keys.empty() ? 0 : &keys[0];
		in.key_count = (int)keys.size();
		sh.Frame(in, out);
		keys.clear();
	}
	void Frame() { Blank(); Go(); }
	void Frames(int n) { for (int i = 0; i < n; ++i) Frame(); }
	void Key(const char* name, bool ctrl = false) { Blank(); keys.push_back(name); in.held.ctrl = in.ui.ctrl = ctrl; Go(); }
	bool Cmd(EEdCmd id, int i = 0, int64_t t = 0, float f0 = 0) { return EdRunWith(EdCmd(id, i, t, f0), sh.State(), sh.Project(), sh.Undo(), m, sh.Ctx()); }
	void Click(float x, float y)
	{
		mx = x; my = y; valid = true;
		Frame();
		Blank(); in.ui.down[0] = in.ui.pressed[0] = true; Go();
		Blank(); in.ui.released[0] = true; Go();
		Frame();
	}
	void Point(float x, float y) { mx = x; my = y; valid = true; Frame(); Frame(); }
	// A click into the field under the caption text in the inspector.
	void ClickField(const char* caption)
	{
		SDrawLog log;
		sh.Ui().Draw().SetLog(&log);
		Frame();
		sh.Ui().Draw().SetLog(0);
		const SRect r = sh.Rects().inspector;
		for (size_t i = 0; i < log.texts.size(); ++i)
		{
			const STextRun& t = log.texts[i];
			if (t.text != caption || !Contains(r, t.x + 1, t.y + 1)) continue;
			Click(t.x + c.P(30), t.y + t.h + c.P(14));
			return;
		}
	}

	// The project of the pictures: a path of five keys made with T, shots of the other kinds, speed keys, ranges, bookmarks.
	void Project()
	{
		Key("k1");
		const float place[5][5] = { { -9, 3.2f, -6, 35, 12 }, { -3.5f, 4, -8, 15, 18 }, { 2.5f, 3.4f, -7, -5, 14 }, { 8, 2.6f, -4, -30, 10 }, { 11, 2.2f, 2, -60, 6 } };
		for (int i = 0; i < 5; ++i)
		{
			Cmd(CMD_SEEK, 0, 100 * kSecond + i * 1500 * kMs); Frame();
			s().view.free_pos[0] = place[i][0]; s().view.free_pos[1] = place[i][1]; s().view.free_pos[2] = place[i][2];
			s().view.free_yaw = place[i][3]; s().view.free_pitch = place[i][4]; s().view.free_roll = i == 3 ? 8.f : 0.f; s().view.free_fov = i == 2 ? 70.f : 90.f;
			Key("kT");
		}
		strcpy(p().shots[0].name, "fly_over");
		Cmd(CMD_SEEK, 0, 112 * kSecond); Cmd(CMD_SHOT_ADD, srmui::eShotThird); strcpy(p().shots.back().name, "behind");
		Cmd(CMD_SEEK, 0, 840 * kSecond); Cmd(CMD_SHOT_ADD, srmui::eShotFollow); strcpy(p().shots.back().name, "chase_garbage");
		Cmd(CMD_SEEK, 0, 1830 * kSecond); Cmd(CMD_SHOT_ADD, srmui::eShotFirst); strcpy(p().shots.back().name, "as_recorded");
		Cmd(CMD_SPEED_KEY_SET, 0, 104 * kSecond, 1); Cmd(CMD_SPEED_KEY_SET, 0, 105 * kSecond, 0.25f); Cmd(CMD_SPEED_KEY_SET, 0, 107 * kSecond, 0.25f); Cmd(CMD_SPEED_KEY_SET, 0, 108 * kSecond, 1);
		Cmd(CMD_RANGE_IN, -1, 99 * kSecond); Cmd(CMD_RANGE_OUT, 0, 118 * kSecond); strcpy(p().ranges[0].name, "intro");
		Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
		Cmd(CMD_SEEK, 0, 1830 * kSecond); Cmd(CMD_RANGE_IN, -1, 1830 * kSecond); Cmd(CMD_RANGE_OUT, 1, 1900 * kSecond);
		Cmd(CMD_SEEK, 0, 402300 * kMs); Cmd(CMD_BOOKMARK_ADD); strcpy(p().bookmarks.back().name, "fox_split");
		Cmd(CMD_SEEK, 0, 1004 * kSecond); Cmd(CMD_BOOKMARK_ADD); strcpy(p().bookmarks.back().name, "death");
		Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
		Cmd(CMD_SEEK, 0, 103 * kSecond); while (m.Busy(0)) {}
		// A view of the path from above and behind.
		s().view.free_pos[0] = 1; s().view.free_pos[1] = 9.5f; s().view.free_pos[2] = -24; s().view.free_yaw = 2; s().view.free_pitch = 17; s().view.free_roll = 0; s().view.free_fov = 90;
		EdTimelineShow(s(), CEdTimeAxis(m), 60 * kSecond, 160 * kSecond);
		Frame(); Frame();
	}
	void Select(int shot, int key) { Cmd(CMD_SHOT_SELECT, shot); if (key >= 0) Cmd(CMD_KEY_SELECT, key); Frame(); Frame(); }
	// The place where the hit test of the world gives kind (and axis) near a key.
	bool Near(int kind, int axis, int key, float& x, float& y)
	{
		SEdViewProj vp;
		EdViewProjOf(out.camera, (float)c.width, (float)c.height, kEdNear, kEdFar, vp);
		std::vector<SEdShotShown> shown;
		EdShotsShown(p(), s().sel, m, s().play.t_us, shown);
		std::vector<SEdKeyPlace> places;
		EdKeyPlaces(p(), s().sel, vp, shown, places);
		float cx = -1, cy = -1;
		for (size_t i = 0; i < places.size(); ++i) if (places[i].shot == 0 && places[i].key == key) { cx = places[i].x; cy = places[i].y; }
		if (cx < 0) return false;
		for (float r = 0; r < 300; r += 2)
			for (float a = 0; a < 6.2832f; a += r > 0 ? 2.f / r : 7)
			{
				SEdHit hit;
				EdGizmoHit(p(), s().sel, vp, cx + r * cosf(a), cy + r * sinf(a), 1, shown, hit);
				if (hit.kind == kind && (axis < 0 || hit.axis == axis)) { x = cx + r * cosf(a); y = cy + r * sinf(a); return true; }
			}
		return false;
	}

	void Draw()
	{
		// The world: a grey sky, the level, the editor's two passes; then the 2D lists.
		srmui::CWorldDrawList scene;
		Level(scene, m, s().play.t_us);
		SEdViewProj vp;
		EdViewProjOf(out.camera, (float)c.width, (float)c.height, kEdNear, kEdFar, vp);
		srmui::SMat4 view, proj;
		memcpy(view.m, vp.view, sizeof(view.m)); memcpy(proj.m, vp.proj, sizeof(proj.m));
		const srmui::SMat4 both = srmui::Mul(view, proj);
		SSoftWorld pic;
		SoftWorldBegin(pic, c.width * 2, c.height * 2, kSkyTop);
		SEdActor actor;
		if (out.camera.pose.mask && m.Actor(s().play.t_us, actor))           // no world while a level loads or is not installed
		{
			SoftWorldPass(pic, scene, false, both, true);
			SoftEdMarks(pic, out, sh.Rects().world, both, 2);
		}
		SoftWorldResolve(pic, c.width, c.height, c.pixels);
		SoftDraw(*out.ui, *c.atlas, c.width, c.height, c.pixels);
		SoftDraw(sh.OverlayList(), *c.atlas, c.width, c.height, c.pixels);
	}
};

}   // namespace

void EdShellPage(SCanvas& c, int page)
{
	SStage st(c, 103 * kSecond);
	st.Project();
	SEdState& s = st.s();
	switch (page)
	{
	case ePageAll: {
		st.Select(0, 2);
		st.Cmd(CMD_SEEK, 0, 103 * kSecond);
		srmd::ed::SEdPick actor = {};
		actor.kind = ePickActor;
		st.sh.Ctx().pick = actor; st.sh.Ctx().pick_valid = true;
		st.Cmd(CMD_LOOK_TARGET);
		st.Cmd(CMD_SELECT, 0, 0, (float)eSelNone); st.Select(0, 2);
		st.Frame();
		float x, y;
		if (st.Near(eHitAxis, 0, 2, x, y)) st.Point(x, y);
		break; }
	case ePageNoOutline:
		st.Key("kO");
		st.Select(0, -1);
		st.m.info.state = eFileAltered; st.m.info.checked = 1; st.m.info.tas = eTasBuiltIn;
		break;
	case ePageNoInspector:
		st.Key("kI");
		st.Select(0, 1);
		st.Key("k5");
		st.Cmd(CMD_SPEED_STEP, -1);
		st.Cmd(CMD_SEEK, 0, 100 * kSecond + 2600 * kMs);
		st.Key("kSPACE");
		st.Frames(12);
		st.m.info.checked = 1; st.m.info.state = eFileNotClosed;
		break;
	case ePageHidden:
		st.Key("kTAB");
		st.m.busy_calls = 1000;
		st.Cmd(CMD_SEEK, 0, 880 * kSecond);
		for (int i = 0; i < 300; ++i) st.m.Busy(0);
		break;
	case ePageNotInstalled:
		st.m.segments[5].installed = false;
		st.Cmd(CMD_SEEK, 0, 1000 * kSecond);
		EdTimelineShow(s, CEdTimeAxis(st.m), 700 * kSecond, 1500 * kSecond);
		break;
	case ePageMissing: {
		// The dog lives from 90 to 300 s: a key at 103 s looks at it, the time line stands where it is gone.
		st.Select(0, 2);
		srmd::ed::SEdPick dog = {};
		dog.kind = ePickPuppet; strcpy(dog.name, "monsters\\dog\\dog_blind");
		st.sh.Ctx().pick = dog; st.sh.Ctx().pick_valid = true;
		st.Cmd(CMD_LOOK_TARGET);
		st.p().shots[0].t_first += 250 * kSecond; st.p().shots[0].t_in += 250 * kSecond; st.p().shots[0].t_out += 250 * kSecond;
		st.Cmd(CMD_SEEK, 0, 353 * kSecond);
		EdTimelineShow(s, CEdTimeAxis(st.m), 320 * kSecond, 420 * kSecond);
		s.view.free_pos[2] = -30;
		st.Frame(); st.Frame();
		st.ClickField("fov");
		break; }
	case ePageSpeed: st.Cmd(CMD_SELECT, 1, 0, (float)eSelSpeed); st.Frame(); break;
	case ePageRange: st.Cmd(CMD_SELECT, 0, 0, (float)eSelRange); st.Frame(); break;
	case ePageBookmark: st.Cmd(CMD_SELECT, 0, 0, (float)eSelBookmark); st.Frame(); break;
	case ePageMulti: st.Select(0, 1); st.Cmd(CMD_KEY_SELECT, 2, 0, 1); st.Cmd(CMD_KEY_SELECT, 3, 0, 1); st.Frame(); break;
	case ePageShotThird: st.Select(1, -1); break;
	case ePageThird: {
		st.Key("k4");
		st.Point(c.P(760), c.P(420));
		st.Blank(); st.in.ui.wheel = -3; st.Go();
		st.Blank(); st.in.ui.down[1] = st.in.ui.pressed[1] = true; st.Go();
		st.Blank(); st.in.ui.down[1] = true; st.in.raw_dx = 160; st.in.raw_dy = 60; st.Go();
		st.Blank(); st.in.ui.released[1] = true; st.Go();
		break; }
	case ePageHud:
		st.sh.Panels().hud_open = true;
		st.Cmd(CMD_KEY_FIELD, eFieldHudScale, eHudXfTimer, 2);
		st.Cmd(CMD_KEY_FIELD, eFieldHudX, eHudXfTimer, -120);
		st.Cmd(CMD_KEY_FIELD, eFieldHudY, eHudXfSpeed, 48);
		break;
	case ePageHover: {
		st.Cmd(CMD_SAVE);
		st.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
		// A longer path, so the ticks of 5 and 10 s of film are there; the pointer on the path near key 3.
		for (int k = 0; k < (int)st.p().shots[0].path.key.size(); ++k) st.p().shots[0].path.key[k].t_us *= 3;
		st.p().shots[0].t_out = st.p().shots[0].t_first + st.p().shots[0].path.key.back().t_us;
		st.Cmd(CMD_BOOKMARK_ADD);
		st.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
		st.Frame(); st.Frame();
		float x, y;
		if (st.Near(eHitPath, -1, 2, x, y)) st.Point(x + c.P(30), y);
		break; }
	case ePageFirst:
		st.Cmd(CMD_SEEK, 0, 1835 * kSecond); while (st.m.Busy(0)) {}
		st.Select(3, -1);
		st.Cmd(CMD_KEY_FIELD, eFieldViewLag, 0, 0.2f);
		st.Key("k5");
		break;
	case ePageCloseAsk:
		st.Key("kB");
		st.Cmd(CMD_MENU, eMenuCloseDemo);
		break;
	case ePageRender: case ePageRenderEncoder: case ePageRenderMemory: case ePageRenderProgress: case ePageRenderRanges: case ePageRenderAll: case ePageRenderCancel:
	case ePageRenderPending: case ePagePresetAsk: case ePageRenderAllRefused: {
		if (page == ePageRenderRanges || page == ePageRenderAll || page == ePageRenderAllRefused)
			for (int i = 0; i < 6; ++i)                               // six more ranges, the second one at 2160p60
			{
				st.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
				st.Cmd(CMD_SEEK, 0, (200 + 30 * i) * kSecond); st.Cmd(CMD_RANGE_IN, -1, (200 + 30 * i) * kSecond); st.Cmd(CMD_RANGE_OUT, 2 + i, (212 + 30 * i) * kSecond);
				if (i == 1) { SEdCmd preset = EdCmd(CMD_KEY_FIELD, eFieldRangePreset, 2 + i + 1); strcpy(preset.text, "2160p60"); EdRunWith(preset, st.s(), st.p(), st.sh.Undo(), st.m, st.sh.Ctx()); }
			}
		st.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
		st.Key("kF5");
		SEdRenderCustom custom = {};
		strcpy(custom.range, st.p().ranges[0].name);
		// The probe and the memory check answer through IEdModel::RenderCheck (P26c), not by a refused start.
		if (page == ePageRenderEncoder)
		{
			EdPresetBuiltIn(0, custom.r); custom.r.codec = eCodecHevc; custom.r.encoder = eEncoderHardware;
			st.sh.Ctx().render_custom.push_back(custom);
			st.m.check_answer.encoder = 2;
			strcpy(st.m.check_answer.message, "no HEVC hardware encoder on this PC: choose H.264 or pictures");
		}
		if (page == ePageRenderMemory)
		{
			EdPresetBuiltIn(3, custom.r); custom.r.supersample = 2;
			st.sh.Ctx().render_custom.push_back(custom);
			st.m.check_answer.memory = 2; st.m.check_answer.free_mib = 380; st.m.check_answer.largest_mib = 52;
			strcpy(st.m.check_answer.message, "a smaller size, or restart the game and open the demo first");
		}
		if (page == ePageRenderPending) { st.m.check_pending = 1000; EdPresetBuiltIn(2, custom.r); st.sh.Ctx().render_custom.push_back(custom); }
		if (page == ePagePresetAsk)
		{
			std::string presets;
			SEdRenderParams mine;
			EdPresetBuiltIn(3, mine); mine.subframes = 32;
			EdPresetWrite(mine, "blur_32", presets); EdPresetWrite(mine, "my_4k", presets);
			st.sh.Ctx().presets_text = presets;
			EdPresetBuiltIn(2, custom.r); custom.r.shutter_deg = 270; custom.r.subframes = 8;
			st.sh.Ctx().render_custom.push_back(custom);
			st.sh.Panels().preset_name = "my_4k"; st.sh.Panels().preset_overwrite = true;
		}
		if (page == ePageRenderAllRefused) { st.sh.Panels().render_range = -1; st.m.check_answer.encoder = 2; strcpy(st.m.check_answer.message, "the encoder process did not answer"); }
		if (page == ePageRenderProgress || page == ePageRenderCancel)
		{
			st.Cmd(CMD_RENDER_START, -1);
			st.m.job.frame = 412; st.m.job.fps = 3.2f;
			if (page == ePageRenderCancel) st.sh.Panels().cancel_confirm = true;
		}
		if (page == ePageRenderRanges) { st.sh.Panels().range_menu_open = true; st.Frame(); }
		if (page == ePageRenderAll) st.sh.Panels().render_range = -1;
		break; }
	case ePageCheck: st.Key("kF6"); st.Frames(5); break;
	case ePageMenu: st.Key("kESCAPE"); st.Point(c.P(60), c.P(36 + 6 + 4 + 3 * 30 + 15)); break;
	case ePageHelp: st.Cmd(CMD_MENU, eMenuKeys); break;
	case ePageHelpMouse: st.Cmd(CMD_MENU, eMenuHelp); break;
	case ePagePathSaveAsk: case ePagePathLoad: {
		st.Select(0, -1);
		const char* const files[3] = { "fly_over", "bridge_pan", "x18_door" };
		for (int i = 0; i < 3; ++i) { SEdCmd save = EdCmd(CMD_PATH_SAVE); strcpy(save.text, files[i]); EdRunWith(save, st.s(), st.p(), st.sh.Undo(), st.m, st.sh.Ctx()); }
		st.sh.Ctx().messages.clear();                                  // the page is about the dialog, not the toasts of the saves
		st.sh.Panels().path_name = page == ePagePathLoad ? "bridge_pan" : "fly_over";
		st.sh.Panels().path_overwrite = page == ePagePathSaveAsk;
		s.dialog = page == ePagePathLoad ? eDialogPathLoad : eDialogPathSave;
		break; }
	}
	st.Frame(); st.Frame();
	st.Draw();
}

SRM_PREVIEW_PAGE(ed_shell)               { EdShellPage(c, ePageAll); }
SRM_PREVIEW_PAGE(ed_shell_no_outline)    { EdShellPage(c, ePageNoOutline); }
SRM_PREVIEW_PAGE(ed_shell_no_inspector)  { EdShellPage(c, ePageNoInspector); }
SRM_PREVIEW_PAGE(ed_shell_hidden)        { EdShellPage(c, ePageHidden); }
SRM_PREVIEW_PAGE(ed_shell_not_installed) { EdShellPage(c, ePageNotInstalled); }
SRM_PREVIEW_PAGE(ed_shell_missing)       { EdShellPage(c, ePageMissing); }
SRM_PREVIEW_PAGE(ed_shell_speed)         { EdShellPage(c, ePageSpeed); }
SRM_PREVIEW_PAGE(ed_shell_range)         { EdShellPage(c, ePageRange); }
SRM_PREVIEW_PAGE(ed_shell_bookmark)      { EdShellPage(c, ePageBookmark); }
SRM_PREVIEW_PAGE(ed_shell_multi)         { EdShellPage(c, ePageMulti); }
SRM_PREVIEW_PAGE(ed_shell_shot_third)    { EdShellPage(c, ePageShotThird); }
SRM_PREVIEW_PAGE(ed_shell_third)         { EdShellPage(c, ePageThird); }
SRM_PREVIEW_PAGE(ed_shell_hud)           { EdShellPage(c, ePageHud); }
SRM_PREVIEW_PAGE(ed_shell_hover)         { EdShellPage(c, ePageHover); }
SRM_PREVIEW_PAGE(ed_shell_first)         { EdShellPage(c, ePageFirst); }
