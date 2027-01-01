// Standalone test of the demo editor's shell (xrGame/srm_demo/ed/SrmEdShell, SrmEdCommands, SrmEdKeys, SrmEdPanels,
// SrmEdRenderDlg, SrmEdCheck; spec H.5, H.10): scripted input against the fake model. Every command of EEdCmd, every row
// of H.5 and H.10.4, the undo of every edit, drag cancel and the rules of text focus. From Git Bash at the root:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_shell_test"
//   intermediate/srm_tests_bin/srm_shell_test/srm_shell_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".
#define _CRT_SECURE_NO_WARNINGS
#include <float.h>
#include <set>
#include "xrGame/srm_ui/SrmUiDraw.inl"
#include "xrGame/srm_ui/SrmUiContext.inl"
#include "xrGame/srm_ui/SrmUiWidgets.inl"
#include "xrGame/srm_ui/SrmUiTimelineMath.inl"
#include "xrGame/srm_ui/SrmUiGeometry.inl"
#include "xrGame/srm_ui/SrmUiWorldDraw.inl"
#include "xrGame/srm_ui/SrmUiKeys.inl"
#include "xrGame/srm_ui/SrmSpeedMap.inl"
#include "xrGame/srm_ui/SrmCamPath.inl"
#include "xrGame/srm_demo/ed/SrmEdTimeline.cpp"
#include "xrGame/srm_demo/ed/SrmEdProject.cpp"
#include "xrGame/srm_demo/ed/SrmEdCamera.cpp"
#include "xrGame/srm_demo/ed/SrmEdPathEdit.cpp"
#include "xrGame/srm_demo/ed/SrmEdGizmo.cpp"
#include "xrGame/srm_demo/ed/SrmEdKeys.cpp"
#include "xrGame/srm_demo/ed/SrmEdCommands.cpp"
#include "xrGame/srm_demo/ed/SrmEdPanels.cpp"
#include "xrGame/srm_demo/ed/SrmEdRenderDlg.cpp"
#include "xrGame/srm_demo/ed/SrmEdCheck.cpp"
#include "xrGame/srm_demo/ed/SrmEdPlugin.cpp"
#include "xrGame/srm_demo/ed/SrmEdShell.cpp"
#include "srm_ui_test_util.h"
#include "srm_ed_fake_model.h"

using namespace srmd::ed;
using namespace srmui::ui;
using namespace srm_test;

static const int64_t kMs = 1000, kSecond = 1000000;
static SAtlas g_atlas;

// ---------------------------------------------------------------------------------------------
// The driver: frames of input into a shell over the fake model
// ---------------------------------------------------------------------------------------------
struct SDrive
{
	CFakeModel m;
	CEdShell sh;
	SEdFrameIn in;
	SEdFrameOut out;
	double time;
	float x, y; bool valid;
	std::vector<std::string> names;
	std::vector<const char*> pointers;
	SDrawLog log, overlay;

	explicit SDrive(int64_t t0 = 100 * kSecond, bool open = true) : time(10), x(-1), y(-1), valid(false)
	{
		memset(&out, 0, sizeof(out));
		m.Show(t0); while (m.Busy(0)) {}
		m.log.clear();
		sh.SetAtlas(&g_atlas);
		if (open) { sh.Open(m); Frame(); }
	}
	SEdState& s() { return sh.State(); }
	SEdProject& p() { return sh.Project(); }
	void Blank()
	{
		memset(&in, 0, sizeof(in));
		in.ui = MakeInput(x, y, time);
		in.ui.mouse_valid = valid;
		in.width = 1920; in.height = 1080; in.ui_scale = 1; in.render_aspect = 16.f / 9; in.real_dt = 1.f / 60;
	}
	// One frame with what the caller put into in after Blank().
	void Go()
	{
		time += 1.0 / 60;
		in.ui.time = time;
		pointers.clear();
		for (size_t i = 0; i < names.size(); ++i) pointers.push_back(names[i].c_str());
		in.key_down = pointers.empty() ? 0 : &pointers[0];
		in.key_count = (int)pointers.size();
		sh.Ui().Draw().SetLog(&log);
		sh.Ui().Overlay().SetLog(&overlay);
		sh.Frame(in, out);
		names.clear();
	}
	void Frame() { Blank(); Go(); }
	void Frames(int n) { for (int i = 0; i < n; ++i) Frame(); }
	void Key(const char* name, bool ctrl = false, bool shift = false, bool alt = false)
	{
		Blank();
		names.push_back(name);
		in.held.ctrl = in.ui.ctrl = ctrl; in.held.shift = in.ui.shift = shift; in.held.alt = in.ui.alt = alt;
		Go();
	}
	void UiKey(EKey key) { Blank(); ::srm_test::Key(in.ui, key); Go(); }
	void Type(const char* text) { Blank(); ::srm_test::Type(in.ui, text); Go(); }
	void Move(float px, float py) { x = px; y = py; valid = true; Frame(); }
	void Button(float px, float py, int button, bool down, bool pressed, bool released, bool alt = false, bool shift = false, bool ctrl = false)
	{
		x = px; y = py; valid = true;
		Blank();
		in.ui.down[button] = down; in.ui.pressed[button] = pressed; in.ui.released[button] = released;
		in.held.alt = in.ui.alt = alt; in.held.shift = in.ui.shift = shift; in.held.ctrl = in.ui.ctrl = ctrl;
		in.held.look = button == 1 && down;
		Go();
	}
	void Click(float px, float py, int button = 0, bool shift = false)
	{
		Move(px, py);
		Button(px, py, button, true, true, false, false, shift);
		Button(px, py, button, false, false, true, false, shift);
		Frame();
	}
	void DoubleClick(float px, float py)
	{
		Move(px, py);
		Button(px, py, 0, true, true, false); Button(px, py, 0, false, false, true);
		Blank(); in.ui.down[0] = in.ui.pressed[0] = in.ui.double_click = true; Go();
		Button(px, py, 0, false, false, true);
		Frame();
	}
	void Held(const SEdHeld& h, int frames, float dt = 1.f / 60, float wheel = 0)
	{
		for (int i = 0; i < frames; ++i) { Blank(); in.held = h; in.ui.alt = h.alt; in.ui.shift = h.shift; in.ui.ctrl = h.ctrl; in.real_dt = dt; in.ui.wheel = wheel; Go(); }
	}
	// A command straight into the shell's runner, as a panel would emit it.
	bool Cmd(EEdCmd id, int i = 0, int64_t t = 0, float f0 = 0, const char* text = 0)
	{
		SEdCmd c = EdCmd(id, i, t, f0);
		if (text) snprintf(c.text, sizeof(c.text), "%s", text);
		return EdRunWith(c, sh.State(), sh.Project(), sh.Undo(), m, sh.Ctx());
	}
	std::string ProjectText() { std::string t; EdProjectWrite(p(), t); return t; }
	bool Logged(const char* prefix) const { for (size_t i = 0; i < m.log.size(); ++i) if (!m.log[i].compare(0, strlen(prefix), prefix)) return true; return false; }
	bool Ran(EEdCmd id) const { const std::vector<SEdCmd>& r = sh.LastCommands(); for (size_t i = 0; i < r.size(); ++i) if (r[i].id == id) return true; return false; }
	const STextRun* LastText(const char* t) const { const STextRun* r = 0; for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text == t) r = &log.texts[i]; return r; }
	const STextRun* Text(const char* t) const { const STextRun* r = FindText(log, t); return r ? r : FindText(overlay, t); }
	SEdViewProj Vp() const { SEdViewProj vp; EdViewProjOf(out.camera, 1920, 1080, kEdNear, kEdFar, vp); return vp; }
	// The place of the screen where the world's hit test gives kind (and the key or axis), near (cx, cy).
	bool FindHit(int kind, int key, int axis, float cx, float cy, float& hx, float& hy)
	{
		const SEdViewProj vp = Vp();
		std::vector<SEdShotShown> shown;
		EdShotsShown(p(), s().sel, m, s().play.t_us, shown);
		for (float r = 0; r < 260; r += 2)
			for (float a = 0; a < 6.2832f; a += r > 0 ? 2.f / r : 7)
			{
				const float px = cx + r * cosf(a), py = cy + r * sinf(a);
				SEdHit hit;
				EdGizmoHit(p(), s().sel, vp, px, py, 1, shown, hit);
				if (hit.kind == kind && (key < 0 || hit.key == key) && (axis < 0 || hit.axis == axis)) { hx = px; hy = py; return true; }
			}
		return false;
	}
	bool KeyPlace(int shot, int key, float& kx, float& ky)
	{
		std::vector<SEdShotShown> shown;
		EdShotsShown(p(), s().sel, m, s().play.t_us, shown);
		std::vector<SEdKeyPlace> places;
		EdKeyPlaces(p(), s().sel, Vp(), shown, places);
		for (size_t i = 0; i < places.size(); ++i) if (places[i].shot == shot && places[i].key == key) { kx = places[i].x; ky = places[i].y; return true; }
		return false;
	}
};

// A path shot with three keys in front of the actor, made with T in the free view.
static void ThreeKeys(SDrive& d)
{
	d.Key("k1");
	SEdState& s = d.s();
	s.view.free_pos[0] = 0; s.view.free_pos[1] = 3; s.view.free_pos[2] = -12; s.view.free_yaw = 0; s.view.free_pitch = 10;
	d.Key("kT");
	d.Cmd(CMD_SEEK, 0, 102 * kSecond); d.Frame();
	s.view.free_pos[0] = 4;
	d.Key("kT");
	d.Cmd(CMD_SEEK, 0, 104 * kSecond); d.Frame();
	s.view.free_pos[0] = 8; s.view.free_yaw = -20;
	d.Key("kT");
}

// ---------------------------------------------------------------------------------------------
// The key table (H.5)
// ---------------------------------------------------------------------------------------------
static void key_table()
{
	const srmui::SActionTable& t = EdActions();
	CHECK(t.count == eActCount);
	std::set<std::string> ids;
	for (int a = 0; a < t.count; ++a) ids.insert(t.actions[a].id);
	CHECK((int)ids.size() == t.count);
	srmui::SKeyTable keys;
	DefaultKeys(t, keys);
	struct SRow { const char* key; bool ctrl; EEdCmd id; int i; };
	const SRow rows[] = {
		{ "kX", false, CMD_ROLL_LEVEL, 0 }, { "k1", false, CMD_VIEW, 1 }, { "k5", false, CMD_VIEW, 5 }, { "kR", false, CMD_PATH_VIEW, 0 }, { "kSPACE", false, CMD_PLAY, 0 },
		{ "kRIGHT", false, CMD_STEP, 1 }, { "kLEFT", false, CMD_STEP, -1 }, { "kUP", false, CMD_STEP, 10 }, { "kDOWN", false, CMD_STEP, -10 }, { "kSUBTRACT", false, CMD_SPEED_STEP, -1 },
		{ "kADD", false, CMD_SPEED_STEP, 1 }, { "kHOME", false, CMD_HOME, 0 }, { "kEND", false, CMD_END, 0 }, { "kBACK", false, CMD_STOP_RETURN, 0 }, { "kPRIOR", false, CMD_KEY_PREV, 0 },
		{ "kNEXT", false, CMD_KEY_NEXT, 0 }, { "kLEFT", true, CMD_EVENT_PREV, 0 }, { "kRIGHT", true, CMD_EVENT_NEXT, 0 }, { "kT", false, CMD_KEY_SET, 0 }, { "kY", false, CMD_SPEED_KEY_SET, 0 },
		{ "kV", false, CMD_LOOK_TARGET, 0 }, { "kB", false, CMD_BOOKMARK_ADD, 0 }, { "kN", false, CMD_BOOKMARK_NEXT, 0 }, { "kLBRACKET", false, CMD_RANGE_IN, -1 }, { "kRBRACKET", false, CMD_RANGE_OUT, -1 },
		{ "kCOMMA", false, CMD_KEY_NUDGE, -1 }, { "kPERIOD", false, CMD_KEY_NUDGE, 1 }, { "kRETURN", false, CMD_SHOT_PLAY, 0 }, { "kL", false, CMD_LOOP, 0 }, { "kF", false, CMD_FRAME_SELECTION, 0 },
		{ "kG", false, CMD_GRID, 0 }, { "kH", false, CMD_HUD, 0 }, { "kO", false, CMD_PANEL, 0 }, { "kI", false, CMD_PANEL, 1 }, { "kTAB", false, CMD_PANEL, 2 }, { "kF1", false, CMD_CAM_GO, 0 },
		{ "kF4", false, CMD_CAM_GO, 3 }, { "kF1", true, CMD_CAM_STORE, 0 }, { "kF4", true, CMD_CAM_STORE, 3 }, { "kF5", false, CMD_RENDER_DIALOG, 0 }, { "kF6", false, CMD_CHECK, 0 },
		{ "kDELETE", false, CMD_DELETE, 0 }, { "kZ", true, CMD_UNDO, 0 }, { "kY", true, CMD_REDO, 0 }, { "kS", true, CMD_SAVE, 0 }, { "kC", true, CMD_COPY, 0 }, { "kV", true, CMD_PASTE, 0 },
		{ "kD", true, CMD_DUPLICATE, 0 }, { "kA", true, CMD_SELECT_ALL, 0 }, { "kP", false, CMD_TRAIL, 0 }, { "kF7", false, CMD_EFFECTS, 0 }, { "kF8", false, CMD_PLUGIN, 0 } };
	for (size_t r = 0; r < sizeof(rows) / sizeof(rows[0]); ++r)
	{
		const int a = srmui::ActionForKey(t, keys, rows[r].key, rows[r].ctrl);
		const SEdKeyCommand& c = EdActionCommand(a);
		if (c.id != rows[r].id || c.i != rows[r].i) printf("  key %s ctrl %d: action %d\n", rows[r].key, (int)rows[r].ctrl, a);
		CHECK(c.id == rows[r].id && c.i == rows[r].i);
	}
	// Held: fly, roll and look are states. Ctrl suppresses the plain ones; roll is on Z and C and never on a mouse button.
	const char* down[] = { "kW", "kZ", "mouse2", "kLSHIFT" };
	SEdHeld h;
	EdHeldFromKeys(keys, down, 4, false, false, true, h);
	CHECK(h.forward && h.roll_left && h.look && h.fast && !h.roll_right && !h.back);
	EdHeldFromKeys(keys, down, 4, false, true, false, h);
	CHECK(!h.forward && !h.roll_left && h.look && h.ctrl);
	for (int a = 0; a < t.count; ++a)
		for (int slot = 0; slot < 2; ++slot) CHECK(keys.key[a][slot].compare(0, 5, "mouse") != 0 || a == eActLook);
	srmui::BindKey(t, keys, eActRollLeft, 0, "mouse2");
	CHECK(keys.key[eActRollLeft][0] == "kZ");
	// Rebinding through the key file of the model.
	SDrive d(100 * kSecond, false);
	d.m.files[std::make_pair((int)eFolderKeys, std::string(kEdKeysFile))] = "key_set kK\n";
	d.sh.Open(d.m); d.Frame();
	const size_t shots = d.p().shots.size();
	d.Key("kT"); CHECK(d.p().shots.size() == shots);
	d.Key("kK"); CHECK(d.p().shots.size() == shots + 1);
	char text[64];
	EdKeyTitle("kLBRACKET", text, sizeof(text)); CHECK(!strcmp(text, "["));
	EdActionKeys(keys, eActUndo, text, sizeof(text)); CHECK(!strcmp(text, "Ctrl+Z"));
	EdActionKeys(keys, eActLook, text, sizeof(text)); CHECK(!strcmp(text, "Right mouse"));
}

// ---------------------------------------------------------------------------------------------
// Clock and transport (H.5 rows Space, Shift+Space, arrows, Numpad, Home, End, Backspace, L; CMD_SEEK)
// ---------------------------------------------------------------------------------------------
static void transport()
{
	SDrive d;
	SEdState& s = d.s();
	const int64_t t0 = s.play.t_us;
	CHECK(t0 == 100 * kSecond && !s.play.playing);
	d.Key("kSPACE"); CHECK(s.play.playing && s.play.direction == 1 && s.play.return_us == t0);
	d.Frames(30);
	CHECK(s.play.t_us > t0 + 400 * kMs && s.play.t_us < t0 + 600 * kMs);
	CHECK(d.Logged("SetSound 1"));
	d.Key("kSPACE"); CHECK(!s.play.playing);
	CHECK(d.Logged("SetSound 0"));
	const int64_t t1 = s.play.t_us;
	d.Key("kSPACE", false, true); CHECK(s.play.playing && s.play.direction == -1);
	d.Frames(6); CHECK(s.play.t_us < t1);
	d.Key("kSPACE", false, true); CHECK(!s.play.playing);
	d.Key("kBACK"); CHECK(s.play.t_us == t1);                     // back to where the last play began
	d.Cmd(CMD_SEEK, 0, t0);
	const int64_t frame = (int64_t)(d.m.info.frame_us + 0.5f);
	d.Key("kRIGHT"); CHECK(s.play.t_us == t0 + frame);
	d.Key("kLEFT"); CHECK(s.play.t_us == t0);
	d.Key("kUP"); CHECK(s.play.t_us == t0 + 10 * frame);
	d.Key("kDOWN"); CHECK(s.play.t_us == t0);
	d.Key("kADD"); CHECK(s.play.speed == 2);
	d.Key("kSUBTRACT"); d.Key("kSUBTRACT"); CHECK(s.play.speed == 0.5f);
	for (int i = 0; i < 9; ++i) d.Key("kSUBTRACT");
	CHECK(s.play.speed == 0.1f);
	for (int i = 0; i < 9; ++i) d.Key("kADD");
	CHECK(s.play.speed == 8);
	d.Key("kSUBTRACT"); d.Key("kSUBTRACT"); d.Key("kSUBTRACT");
	CHECK(s.play.speed == 1);
	d.Key("kEND"); CHECK(s.play.t_us == d.m.info.length_us);
	d.Key("kHOME"); CHECK(s.play.t_us == 0);
	// A seek into the gap lands at its end; stepping back out of it at its start.
	d.Cmd(CMD_SEEK, 0, 1500 * kSecond); CHECK(s.play.t_us == 1700 * kSecond);
	d.Cmd(CMD_SEEK, 0, 1400 * kSecond - 1); CHECK(s.play.t_us == 1400 * kSecond - 1);
	// Play stops at the end of the take; playing at the end starts at the beginning.
	d.Cmd(CMD_SEEK, 0, d.m.info.length_us - 50 * kMs);
	while (d.m.Busy(0)) {}
	d.Key("kSPACE"); d.Frames(10);
	CHECK(!s.play.playing && s.play.t_us == d.m.info.length_us);
	d.Key("kSPACE"); CHECK(s.play.playing && s.play.t_us < 100 * kMs);
	d.Key("kSPACE");
	// While the model loads a level the clock stands.
	d.m.busy_calls = 1000;
	d.Cmd(CMD_SEEK, 0, 900 * kSecond);
	CHECK(d.m.Busy(0));
	d.Key("kSPACE");
	const int64_t loading = s.play.t_us;
	d.Frame(); CHECK(s.play.t_us == loading);
	while (d.m.Busy(0)) {}
	d.Frames(10); CHECK(s.play.t_us > loading);
	d.Key("kSPACE");
	// L loops the active range.
	SEdRange r = {};
	strcpy(r.name, "r1"); strcpy(r.preset, "1080p60"); r.t_in = 900 * kSecond; r.t_out = 900 * kSecond + 100 * kMs; r.fallback_view = eViewFirst;
	d.p().ranges.push_back(r);
	d.Cmd(CMD_SEEK, 0, 900 * kSecond + 50 * kMs);
	d.Key("kL"); CHECK(s.play.loop && s.play.loop_range == 0);
	d.Key("kSPACE"); d.Frames(9);
	CHECK(s.play.playing && s.play.t_us >= r.t_in && s.play.t_us <= r.t_out);
	d.Key("kL"); CHECK(!s.play.loop);
	d.Key("kSPACE");
	// The transport bar's buttons are the same commands.
	d.Frame();
	const STextRun* in_button = d.Text("In");
	CHECK(in_button != 0);
	if (in_button)
	{
		d.Cmd(CMD_SEEK, 0, 900 * kSecond + 20 * kMs); d.Frame();
		d.Click(in_button->x + 4, in_button->y + 5);
		CHECK(d.p().ranges.size() == 1 && d.p().ranges[0].t_in == s.play.t_us && s.play.t_us == 900 * kSecond + 20 * kMs);
	}
}

// ---------------------------------------------------------------------------------------------
// Views (H.4, H.5 rows 1 to 5, R, F; H.10.4 right held, wheel, Alt + wheel)
// ---------------------------------------------------------------------------------------------
static void views()
{
	SDrive d;
	SEdState& s = d.s();
	CHECK(s.view.active == eViewFirst);
	const SEdCamOut first = d.out.camera;
	CHECK(first.pose.mask != 0);
	// 1: the free view starts where the picture was.
	d.Key("k1");
	CHECK(s.view.active == eViewFree && s.view.last_view == eViewFirst);
	CHECK(close_to(s.view.free_pos[0], first.pose.pos[0], 1e-3f) && close_to(s.view.free_pos[2], first.pose.pos[2], 1e-3f));
	CHECK(close_to(d.out.camera.pose.dir[0], first.pose.dir[0], 1e-3f) && close_to(d.out.camera.pose.dir[1], first.pose.dir[1], 1e-3f));
	// 2: the follow view takes the actor's yaw at its first use.
	SEdActor actor;
	d.m.Actor(s.play.t_us, actor);
	d.Key("k2"); CHECK(s.view.active == eViewFollow && close_to(s.view.follow_yaw, actor.yaw, 1e-3f));
	d.Key("k3"); CHECK(s.view.active == eViewFirst);
	d.Key("k4"); CHECK(s.view.active == eViewThird);
	d.Key("k5"); CHECK(s.view.active == eViewPath && s.view.last_view == eViewThird);
	d.Key("kR"); CHECK(s.view.active == eViewThird);
	d.Key("kR"); CHECK(s.view.active == eViewPath);
	d.Key("k3");
	// Right held: in the first person view the first move switches to free; then it looks. Roll stays: it is not on a mouse button.
	d.Move(960, 540);
	d.Button(960, 540, 1, true, true, false);
	CHECK(d.out.capture_mouse);
	d.Blank(); d.in.ui.down[1] = true; d.in.held.look = true; d.in.raw_dx = 40; d.in.raw_dy = -20; d.Go();
	CHECK(s.view.active == eViewFree);
	const float yaw = s.view.free_yaw, roll = s.view.free_roll;
	d.Blank(); d.in.ui.down[1] = true; d.in.held.look = true; d.in.raw_dx = 100; d.Go();
	CHECK(close_to(s.view.free_yaw, yaw + 100 * kEdLookDegPerUnit, 1e-3f) && s.view.free_roll == roll);
	d.Button(960, 540, 1, false, false, true);
	CHECK(!d.out.capture_mouse);
	// W flies forward at the fly speed, Left Shift four times as fast, Q and E down and up.
	SEdHeld h = {};
	const float z0 = s.view.free_pos[2], y0 = s.view.free_pos[1];
	s.view.free_yaw = 0; s.view.free_pitch = 0;
	h.forward = true;
	d.Held(h, 10, 0.1f);
	CHECK(close_to(s.view.free_pos[2], z0 + 10, 1e-2f));
	h.fast = true;
	d.Held(h, 10, 0.1f);
	CHECK(close_to(s.view.free_pos[2], z0 + 50, 5e-2f));
	h = SEdHeld(); h.up = true; d.Held(h, 10, 0.1f); CHECK(close_to(s.view.free_pos[1], y0 + 10, 1e-2f));
	h = SEdHeld(); h.down = true; d.Held(h, 10, 0.1f); CHECK(close_to(s.view.free_pos[1], y0, 1e-2f));
	h = SEdHeld(); h.left = true; const float x0 = s.view.free_pos[0]; d.Held(h, 10, 0.1f); CHECK(close_to(s.view.free_pos[0], x0 - 10, 1e-2f));
	h = SEdHeld(); h.right = true; d.Held(h, 10, 0.1f); CHECK(close_to(s.view.free_pos[0], x0, 1e-2f));
	h = SEdHeld(); h.back = true; d.Held(h, 10, 0.1f); CHECK(close_to(s.view.free_pos[2], z0 + 40, 5e-2f));
	// Wheel over the world: fly speed x1.25 per notch; over a panel it does not.
	h = SEdHeld();
	d.Move(960, 540);
	const float speed = s.view.fly_speed;
	d.Blank(); d.in.ui.wheel = 1; d.Go(); CHECK(close_to(s.view.fly_speed, speed * 1.25f, 1e-3f));
	d.Move(100, 300);
	d.Blank(); d.in.ui.wheel = 1; d.Go(); CHECK(close_to(s.view.fly_speed, speed * 1.25f, 1e-3f));
	// Alt + wheel: the fov, 1 degree a notch.
	d.Move(960, 540);
	const float fov = s.view.free_fov;
	d.Blank(); d.in.ui.wheel = 2; d.in.ui.alt = d.in.held.alt = true; d.Go(); CHECK(close_to(s.view.free_fov, fov - 2, 1e-3f));
	// Follow: the wheel is the distance, the right drag orbits.
	d.Key("k2");
	const float dist = s.view.follow_dist, orbit = s.view.follow_yaw;
	d.Blank(); d.in.ui.wheel = 1; d.Go(); CHECK(close_to(s.view.follow_dist, dist / 1.25f, 1e-3f));
	d.Button(960, 540, 1, true, true, false);
	d.Blank(); d.in.ui.down[1] = true; d.in.held.look = true; d.in.raw_dx = 50; d.Go();
	CHECK(s.view.active == eViewFollow && close_to(s.view.follow_yaw, orbit + 50 * kEdLookDegPerUnit, 1e-3f));
	d.Button(960, 540, 1, false, false, true);
	// F frames the actor from the present direction.
	d.Key("k1");
	d.Key("kF");
	d.m.Actor(s.play.t_us, actor);
	float to_actor = 0;
	for (int a = 0; a < 3; ++a) { const float v = s.view.free_pos[a] - actor.pos[a] - (a == 1 ? 1.f : 0.f); to_actor += v * v; }
	CHECK(s.view.active == eViewFree && close_to(sqrtf(to_actor), kEdFrameDistance, 1e-2f));
	// The fov double click resets to the recorded fov.
	s.view.free_fov = 40;
	CHECK(d.Cmd(CMD_FOV_RESET) && s.view.free_fov == 90);
}

// ---------------------------------------------------------------------------------------------
// Roll (H.5 Z, C, X, Alt + left drag; H.10.4 who gets roll and fov)
// ---------------------------------------------------------------------------------------------
static void roll()
{
	SDrive d;
	SEdState& s = d.s();
	SEdHeld h = {};
	h.roll_right = true;
	d.Held(h, 100, 0.01f);                                       // 1 s: eased over 0.15 s, so a little less than 45
	CHECK(s.view.active == eViewFree);                           // the first roll leaves the first person view
	CHECK(s.view.free_roll > 39 && s.view.free_roll < 45);
	h.fast = true;
	const float r1 = s.view.free_roll;
	d.Held(h, 100, 0.01f);
	CHECK(s.view.free_roll - r1 > 170 && s.view.free_roll - r1 < 181);
	h = SEdHeld(); d.Held(h, 60, 0.01f);
	h.roll_left = true;
	const float r2 = s.view.free_roll;
	d.Held(h, 50, 0.01f);
	CHECK(s.view.free_roll < r2);
	h = SEdHeld(); d.Held(h, 60, 0.01f);
	d.Key("kX"); CHECK(s.view.free_roll == 0);
	// Alt + left drag, horizontal: 0.1 degree per pixel, and Alt at button-down wins over a handle.
	d.Button(900, 500, 0, true, true, false, true);
	d.Button(950, 520, 0, true, false, false, true);
	CHECK(close_to(s.view.free_roll, 5, 1e-3f));
	d.Button(950, 520, 0, false, false, true, true);
	// On a single key at the playhead in the path view, roll and fov go to the key, one undo step per gesture.
	d.Key("kX");
	ThreeKeys(d);
	d.Cmd(CMD_SEEK, 0, 102 * kSecond); d.Frame();
	d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1);
	d.Key("k5");
	CHECK(EdKeyEditsAngles(s, d.p()));
	const size_t undo = d.sh.Undo().UndoCount();
	const float free_roll = s.view.free_roll;
	h = SEdHeld(); h.roll_left = true;
	d.Held(h, 30, 0.01f);
	const float key_roll = d.p().shots[0].path.key[1].roll;
	CHECK(key_roll < -5 && s.view.free_roll == free_roll);
	h = SEdHeld(); d.Held(h, 40, 0.01f);                          // eases out, then 0.3 s quiet closes the gesture
	CHECK(d.sh.Undo().UndoCount() == undo + 1);
	d.Key("kX"); CHECK(d.p().shots[0].path.key[1].roll == 0 && d.sh.Undo().UndoCount() == undo + 2);
	d.Key("kZ", true); CHECK(d.p().shots[0].path.key[1].roll < -5);
	d.Move(960, 540);
	const float key_fov = d.p().shots[0].path.key[1].fov;
	d.Blank(); d.in.ui.wheel = 3; d.in.ui.alt = d.in.held.alt = true; d.Go();
	CHECK(close_to(d.p().shots[0].path.key[1].fov, key_fov - 3, 1e-3f));
	// Alt + drag rolls the key too.
	const float before = d.p().shots[0].path.key[1].roll;
	d.Button(800, 400, 0, true, true, false, true);
	d.Button(780, 400, 0, true, false, false, true);
	d.Button(780, 400, 0, false, false, true, true);
	CHECK(close_to(d.p().shots[0].path.key[1].roll, before - 2, 1e-3f));
}

// ---------------------------------------------------------------------------------------------
// Keys and shots (H.5 T, Page Up/Down, comma, period, Delete, Ctrl + C V D A, Enter, V; CMD_KEY_*; CMD_SHOT_*)
// ---------------------------------------------------------------------------------------------
static void keys_and_shots()
{
	SDrive d;
	SEdState& s = d.s();
	ThreeKeys(d);
	SEdProject& p = d.p();
	CHECK(p.shots.size() == 1 && p.shots[0].path.key.size() == 3 && p.shots[0].t_in == 100 * kSecond && p.shots[0].t_out == 104 * kSecond);
	CHECK(s.sel.kind == eSelKeys && s.sel.keys.size() == 1 && s.sel.keys[0] == 2);
	// T at a key's time overwrites it.
	s.view.free_pos[1] = 7;
	d.Key("kT"); CHECK(p.shots[0].path.key.size() == 3 && p.shots[0].path.key[2].pos[1] == 7);
	// Page Up and Page Down go from key to key and select it.
	d.Key("kPRIOR"); CHECK(s.play.t_us == 102 * kSecond && s.sel.keys[0] == 1);
	d.Key("kPRIOR"); CHECK(s.play.t_us == 100 * kSecond && s.sel.keys[0] == 0);
	d.Key("kPRIOR"); CHECK(s.play.t_us == 100 * kSecond);
	d.Key("kNEXT"); CHECK(s.play.t_us == 102 * kSecond && s.sel.keys[0] == 1);
	// Comma and period move the selected key by a frame.
	const int64_t frame = (int64_t)(d.m.info.frame_us + 0.5f);
	d.Key("kPERIOD"); CHECK(p.shots[0].path.key[1].t_us == 2 * kSecond + frame);
	d.Key("kCOMMA"); CHECK(p.shots[0].path.key[1].t_us == 2 * kSecond);
	// Additive selection, select all, the fields and channels of the inspector.
	CHECK(d.Cmd(CMD_KEY_SELECT, 0, 0, 1) && s.sel.keys.size() == 2 && s.sel.keys[0] == 0);
	CHECK(!d.Cmd(CMD_KEY_SELECT, 0, 0, 1));
	d.Key("kA", true); CHECK(s.sel.keys.size() == 3);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldFov, 0, 60) && p.shots[0].path.key[0].fov == 60 && p.shots[0].path.key[2].fov == 60);
	CHECK(d.Cmd(CMD_KEY_CHANNEL, srmui::eCamPos | srmui::eCamDir) && p.shots[0].path.key[1].mask == (srmui::eCamPos | srmui::eCamDir));
	CHECK(!d.Cmd(CMD_KEY_CHANNEL, 0));
	CHECK(d.Cmd(CMD_KEY_CHANNEL, srmui::eCamAll));
	// Copy and paste at the playhead; duplicate; delete.
	d.Key("kC", true); CHECK(!d.sh.Ctx().clip.empty());
	d.Cmd(CMD_SEEK, 0, 200 * kSecond); d.Frame();
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	d.Key("kV", true); CHECK(p.shots.size() == 2 && p.shots[1].path.key.size() == 3 && p.shots[1].t_in == 200 * kSecond);
	d.Cmd(CMD_SHOT_SELECT, 1);
	d.Key("kD", true); CHECK(p.shots.size() == 3 && p.shots[2].t_in == p.shots[1].t_out);
	d.Key("kDELETE"); CHECK(p.shots.size() == 2 && s.sel.kind == eSelNone);
	d.Cmd(CMD_SHOT_SELECT, 1); d.Cmd(CMD_KEY_SELECT, 0);
	d.Key("kD", true); CHECK(p.shots[1].path.key.size() == 4);
	d.Cmd(CMD_SHOT_SELECT, 1); d.Cmd(CMD_KEY_SELECT, 3);
	d.Key("kDELETE"); CHECK(p.shots[1].path.key.size() == 3 && s.sel.kind == eSelShot);
	// Enter plays the shot from its first key in the path view.
	d.Cmd(CMD_SHOT_SELECT, 0);
	d.Key("kRETURN"); CHECK(s.play.playing && s.view.active == eViewPath && s.play.t_us >= 100 * kSecond && s.play.t_us < 101 * kSecond);
	d.Key("kSPACE");
	d.Key("k1");
	// V: look at what is under the pointer; nothing there clears it.
	d.Cmd(CMD_SEEK, 0, 102 * kSecond); d.Frame();
	d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1);
	SEdActor actor;
	d.m.Actor(s.play.t_us, actor);
	s.view.free_pos[0] = actor.pos[0]; s.view.free_pos[1] = actor.pos[1] + 1; s.view.free_pos[2] = actor.pos[2] - 6; s.view.free_yaw = 0; s.view.free_pitch = 0; s.view.free_roll = 0; s.view.free_fov = 90;
	d.Frame();
	d.Move(960, 540);
	d.Key("kV"); CHECK(p.shots[0].path.key[1].look_kind == srmui::eLookActor && p.shots[0].path.key[1].look_weight == 1);
	s.view.free_pitch = -80; d.Frame();                           // the sky
	d.Key("kV"); CHECK(p.shots[0].path.key[1].look_kind == srmui::eLookNone);
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	d.Key("kV"); CHECK(!d.sh.Toasts().empty());
	// New shots of every kind, selection of a shot.
	for (int k = 0; k < srmui::eShotCount; ++k)
	{
		const size_t n = p.shots.size();
		CHECK(d.Cmd(CMD_SHOT_ADD, k) && p.shots.size() == n + 1 && p.shots.back().kind == k && s.sel.kind == eSelShot && s.sel.shot == (int)n);
	}
	CHECK(!d.Cmd(CMD_SHOT_ADD, 9));
	CHECK(d.Cmd(CMD_SHOT_SELECT, 0) && s.sel.shot == 0);
	CHECK(!d.Cmd(CMD_SHOT_SELECT, 99));
}

// ---------------------------------------------------------------------------------------------
// Path tools and files (CMD_PATH_TOOL, CMD_PATH_SAVE, CMD_PATH_LOAD)
// ---------------------------------------------------------------------------------------------
static void path_tools_and_files()
{
	SDrive d;
	SEdState& s = d.s();
	ThreeKeys(d);
	SEdProject& p = d.p();
	d.Cmd(CMD_SHOT_SELECT, 0);
	const std::string start = d.ProjectText();
	CHECK(d.Cmd(CMD_PATH_TOOL, eToolEvenSpeed));
	CHECK(d.Cmd(CMD_PATH_TOOL, eToolShift, 0, 1) && p.shots[0].t_in == 101 * kSecond);
	CHECK(d.Cmd(CMD_PATH_TOOL, eToolScale, 0, 8) && p.shots[0].path.key.back().t_us == 8 * kSecond);
	CHECK(d.Cmd(CMD_PATH_TOOL, eToolRotate, 0, 90));
	CHECK(d.Cmd(CMD_PATH_TOOL, eToolReverse));
	s.view.free_pos[0] = 30; s.view.free_pos[1] = 5; s.view.free_pos[2] = 30;
	CHECK(d.Cmd(CMD_PATH_TOOL, eToolMoveHere) && close_to(p.shots[0].path.key[0].pos[0], 30, 1e-3f) && close_to(p.shots[0].path.key[0].pos[2], 30, 1e-3f));
	CHECK(!d.Cmd(CMD_PATH_TOOL, 77));
	for (int i = 0; i < 6; ++i) d.Key("kZ", true);
	CHECK(d.ProjectText() == start);
	// Save as a path file, load it in place and relative to the actor; on another level in place is refused.
	CHECK(d.Cmd(CMD_PATH_SAVE, 0, 0, 0, "Fly Over"));
	CHECK(d.m.files.count(std::make_pair((int)eFolderCampaths, std::string("fly_over"))) == 1);
	CHECK(d.m.files[std::make_pair((int)eFolderCampaths, std::string("fly_over"))].find("level l01_escape") != std::string::npos);
	d.Cmd(CMD_SEEK, 0, 300 * kSecond); d.Frame();
	CHECK(d.Cmd(CMD_PATH_LOAD, eLoadInPlace, 0, 0, "fly_over") && p.shots.size() == 2 && p.shots[1].t_in == 300 * kSecond);
	CHECK(close_to(p.shots[1].path.key[0].pos[0], p.shots[0].path.key[0].pos[0], 1e-4f));
	CHECK(d.Cmd(CMD_PATH_LOAD, eLoadAtActor, 0, 0, "fly_over") && p.shots.size() == 3);
	CHECK(!d.Cmd(CMD_PATH_LOAD, 0, 0, 0, "missing"));
	d.Cmd(CMD_SEEK, 0, 1000 * kSecond); while (d.m.Busy(0)) {} d.Frame();
	CHECK(!d.Cmd(CMD_PATH_LOAD, eLoadInPlace, 0, 0, "fly_over") && p.shots.size() == 3);
	CHECK(d.Cmd(CMD_PATH_LOAD, eLoadAtActor, 0, 0, "fly_over") && p.shots.size() == 4);
	CHECK(!d.Cmd(CMD_PATH_SAVE, 0, 0, 0, ""));
	// The outline's shot menu opens with a right click and runs a tool.
	d.Frame();
	const STextRun* row = d.Text("shot1");
	CHECK(row != 0);
	if (row)
	{
		d.Click(row->x + 10, row->y + 6, 1);
		CHECK(d.sh.Panels().shot_menu_open);
		const STextRun* item = d.Text("Reverse");
		CHECK(item != 0);
		const SCamKey first = p.shots[0].path.key[0];
		if (item) d.Click(item->x + 4, item->y + 6);
		CHECK(!d.sh.Panels().shot_menu_open && p.shots[0].path.key[0].pos[0] != first.pos[0]);
	}
}

// ---------------------------------------------------------------------------------------------
// Speed keys, bookmarks, ranges, events, selection (H.5 Y, B, N, [, ], Ctrl + Left/Right; CMD_SELECT)
// ---------------------------------------------------------------------------------------------
static void marks_and_ranges()
{
	SDrive d;
	SEdState& s = d.s();
	SEdProject& p = d.p();
	d.Key("kY"); CHECK(p.speed.size() == 1 && p.speed[0].t_us == 100 * kSecond && p.speed[0].v == 1 && s.sel.kind == eSelSpeed);
	CHECK(d.Cmd(CMD_SPEED_KEY_SET, 0, 100 * kSecond + 500, 0.25f) && p.speed.size() == 1 && p.speed[0].v == 0.25f);
	CHECK(d.Cmd(CMD_SPEED_KEY_SET, 0, 110 * kSecond, 4) && p.speed.size() == 2 && s.sel.index == 1);
	CHECK(!d.Cmd(CMD_SPEED_KEY_SET, 0, 110 * kSecond, 4));
	d.Key("kB"); CHECK(p.bookmarks.size() == 1 && !strcmp(p.bookmarks[0].name, "b1") && s.sel.kind == eSelBookmark);
	d.Cmd(CMD_SEEK, 0, 50 * kSecond); d.Frame();
	d.Key("kB"); CHECK(p.bookmarks.size() == 2 && p.bookmarks[0].t_us == 50 * kSecond && !strcmp(p.bookmarks[0].name, "b2"));
	d.Key("kN"); CHECK(s.play.t_us == 100 * kSecond && s.sel.index == 1);
	d.Key("kN"); CHECK(s.play.t_us == 50 * kSecond && s.sel.index == 0);
	// [ and ] make a range and move its edges.
	d.Cmd(CMD_SEEK, 0, 120 * kSecond); d.Frame();
	d.Key("kLBRACKET"); CHECK(p.ranges.size() == 1 && p.ranges[0].t_in == 120 * kSecond && p.ranges[0].t_out == 130 * kSecond && s.sel.kind == eSelRange);
	d.Cmd(CMD_SEEK, 0, 140 * kSecond); d.Frame();
	d.Key("kRBRACKET"); CHECK(p.ranges[0].t_out == 140 * kSecond);
	d.Cmd(CMD_SEEK, 0, 150 * kSecond); d.Frame();
	d.Key("kLBRACKET"); CHECK(p.ranges[0].t_in == 120 * kSecond && !d.sh.Toasts().empty());
	CHECK(d.Cmd(CMD_RANGE_IN, 0, 125 * kSecond) && p.ranges[0].t_in == 125 * kSecond);
	CHECK(d.Cmd(CMD_RANGE_OUT, 0, 135 * kSecond) && p.ranges[0].t_out == 135 * kSecond);
	CHECK(!d.Cmd(CMD_RANGE_OUT, 3, 135 * kSecond));
	// Ctrl + Right, Ctrl + Left: the marks; one in a gap is at its end.
	d.Cmd(CMD_SEEK, 0, 400 * kSecond); d.Frame();
	d.Key("kRIGHT", true); CHECK(s.play.t_us == 402300 * kMs);
	d.Key("kRIGHT", true); CHECK(s.play.t_us == 455 * kSecond);
	d.Key("kLEFT", true); CHECK(s.play.t_us == 402300 * kMs);
	d.Cmd(CMD_SEEK, 0, 1500 * kSecond - 400 * kSecond); while (d.m.Busy(0)) {}
	d.Key("kRIGHT", true); d.Key("kRIGHT", true);
	CHECK(s.play.t_us == 1700 * kSecond);
	// CMD_SELECT of each kind, and nothing.
	CHECK(d.Cmd(CMD_SELECT, 0, 0, (float)eSelSpeed) && s.sel.kind == eSelSpeed);
	CHECK(d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange) && s.sel.kind == eSelRange);
	CHECK(d.Cmd(CMD_SELECT, 1, 0, (float)eSelBookmark) && s.sel.kind == eSelBookmark && s.sel.index == 1);
	CHECK(!d.Cmd(CMD_SELECT, 5, 0, (float)eSelBookmark));
	CHECK(d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone) && s.sel.kind == eSelNone);
	// Names, the range's preset and fallback view through CMD_KEY_FIELD.
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldName, 0, 0, " Teaser \t1 \xD4%") && !strcmp(p.ranges[0].name, "Teaser 1 \xD4%"));   // as typed (H.8)
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldRangePreset, 0, 0, "2160p60") && !strcmp(p.ranges[0].preset, "2160p60"));
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldRangeView, 0, (float)eViewFollow) && p.ranges[0].fallback_view == eViewFollow);
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelBookmark);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldName, 0, 0, "start") && !strcmp(p.bookmarks[0].name, "start"));
	// The bookmark's nudge.
	CHECK(d.Cmd(CMD_KEY_NUDGE, 0, kSecond) && p.bookmarks[0].t_us == 51 * kSecond);
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelSpeed);
	CHECK(d.Cmd(CMD_KEY_NUDGE, 0, kSecond) && p.speed[0].t_us == 101 * kSecond);
}

// ---------------------------------------------------------------------------------------------
// The project, the HUD, panels, camera bookmarks, files, menu, close (H.5 H, G, O, I, Tab, F1 to F4, Ctrl + S, Esc)
// ---------------------------------------------------------------------------------------------
static void project_and_panels()
{
	SDrive d;
	SEdState& s = d.s();
	SEdProject& p = d.p();
	CHECK(d.Logged("SetHud 7ffe 1"));
	d.m.log.clear();
	d.Key("kH"); CHECK(!s.hud && d.Logged("SetHud 0 0"));
	d.Key("kH"); CHECK(s.hud && d.Logged("SetHud 7ffe 1"));
	d.Key("k1"); CHECK(d.Logged("SetHud 3800 0"));                // other views: timer, speedometer, position
	d.Key("k3");
	CHECK(d.Cmd(CMD_HUD_GROUP, 11) && !(p.hud_groups & (1u << 11)));
	CHECK(d.Cmd(CMD_HUD_GROUP, 0) && !p.hud_model);
	CHECK(!d.Cmd(CMD_HUD_GROUP, 18));
	d.Frame(); CHECK(d.Logged("SetHud 77fe 0"));
	CHECK(d.Cmd(CMD_HUD_GROUP, 10) && !(p.hud_groups & (1u << 10)));
	d.Frame(); CHECK(d.Logged("SetHud 73fe 0"));
	d.Key("kG"); CHECK(s.grid);
	d.Key("kG"); CHECK(!s.grid);
	CHECK(!s.trail); d.Key("kP"); CHECK(s.trail);
	d.Key("kP"); CHECK(!s.trail);
	d.Key("kO"); d.Frame(); CHECK(!s.show_outline && Width(d.sh.Rects().outline) == 0);
	d.Key("kO"); CHECK(s.show_outline);
	d.Key("kI"); CHECK(!s.show_inspector);
	d.Key("kI"); CHECK(s.show_inspector);
	d.Key("kTAB"); d.Frame(); CHECK(d.sh.Ctx().panels_hidden && Width(d.sh.Rects().timeline) == 0 && Width(d.sh.Rects().top) > 0);
	d.Key("kTAB"); CHECK(!d.sh.Ctx().panels_hidden);
	// Camera bookmarks: Ctrl + F2 stores the picture, F2 goes there in the free view.
	d.Key("kF2"); CHECK(!d.sh.Toasts().empty() && s.view.active == eViewFirst);
	const SEdCamOut cam = d.out.camera;
	d.Key("kF2", true); CHECK(p.cam[1].set && close_to(p.cam[1].pos[0], cam.pose.pos[0], 1e-4f));
	d.Cmd(CMD_SEEK, 0, 200 * kSecond); d.Frame();
	d.Key("kF2"); CHECK(s.view.active == eViewFree && close_to(d.out.camera.pose.pos[0], cam.pose.pos[0], 1e-3f) && close_to(d.out.camera.pose.dir[2], cam.pose.dir[2], 1e-3f));
	// Ctrl + S writes the project under the take's id; the next open reads it.
	d.Key("kS", true);
	const std::string name = d.sh.Ctx().project_name;
	CHECK(name == "a0a1a2a3_pb_agroprom" && d.m.files.count(std::make_pair((int)eFolderProjects, name)) == 1 && !d.sh.Ctx().dirty);
	d.sh.Close();
	d.sh.Open(d.m); d.Frame();
	CHECK(d.p().cam[1].set && !(d.p().hud_groups & (1u << 11)));
	// Esc opens the editor menu, Esc closes it; its items.
	d.Key("kESCAPE"); CHECK(s.dialog == eDialogMenu);
	d.Key("kESCAPE"); CHECK(s.dialog == eDialogNone);
	d.Key("kESCAPE");
	d.Key("kT"); CHECK(d.p().shots.empty());                      // the menu takes no other key
	const STextRun* keys_item = d.Text("Keys");
	CHECK(keys_item != 0);
	if (keys_item) d.Click(keys_item->x + 4, keys_item->y + 6);
	CHECK(s.dialog == eDialogHelp && d.sh.Ctx().help_page == 0);
	d.Frame(); CHECK(d.Text("Ctrl+Z") && d.Text("Undo") && d.Text("Z") && d.Text("Roll left"));
	d.Key("kSPACE"); CHECK(!s.play.playing);                      // a modal page takes no other key
	d.Key("kESCAPE"); CHECK(s.dialog == eDialogNone);
	CHECK(d.Cmd(CMD_MENU, eMenuHelp) && s.dialog == eDialogHelp && d.sh.Ctx().help_page == 1);
	CHECK(d.Cmd(CMD_MENU, eMenuResume) && s.dialog == eDialogNone);
	d.p().bookmarks.clear();
	d.Key("kB");
	CHECK(d.Cmd(CMD_MENU, eMenuSave) && !d.sh.Ctx().dirty);
	// Close: a recovery copy when there are changes; the next open offers it.
	d.Key("kB");
	// With changes "Close demo" asks first (P26c); "Close without saving" leaves the recovery copy.
	CHECK(d.Cmd(CMD_MENU, eMenuCloseDemo) && s.dialog == eDialogCloseAsk && !d.Logged("CloseDemo"));
	CHECK(d.Cmd(CMD_MENU, eMenuCloseNoSave) && d.Logged("CloseDemo") && d.m.files.count(std::make_pair((int)eFolderRecovery, name)) == 1);
	d.Frame(); CHECK(d.out.close || d.sh.Ctx().close == false);
	d.sh.Open(d.m); d.Frame();
	CHECK(d.sh.Ctx().recovery && d.p().bookmarks.size() == 1);
	CHECK(d.Cmd(CMD_MENU, eMenuRecovery) && d.p().bookmarks.size() == 2 && !d.sh.Ctx().recovery);
	CHECK(d.Cmd(CMD_CLOSE_DEMO) && d.sh.Ctx().close);
	// Autosave: a recovery copy every 30 s while dirty.
	SDrive e;
	e.Key("kB");
	e.m.files.clear();
	e.time += 31; e.Frame(); e.Frame();
	CHECK(e.m.files.count(std::make_pair((int)eFolderRecovery, std::string("a0a1a2a3_pb_agroprom"))) == 1);
}

// ---------------------------------------------------------------------------------------------
// Render dialog and check panel (F5, F6; CMD_RENDER_*, CMD_CHECK)
// ---------------------------------------------------------------------------------------------
static void render_and_check()
{
	SDrive d;
	SEdState& s = d.s();
	d.Key("kF5"); CHECK(s.dialog == eDialogRender);
	d.Frame();
	CHECK(d.Text("No range yet: [ and ] at the playhead make one") != 0);
	CHECK(!d.Cmd(CMD_RENDER_START, 0));
	d.Key("kF5"); CHECK(s.dialog == eDialogNone);
	d.Key("kLBRACKET");
	d.Cmd(CMD_SEEK, 0, 102 * kSecond); d.Frame();
	d.Key("kLBRACKET");
	d.Key("kRBRACKET");
	d.Cmd(CMD_SEEK, 0, 300 * kSecond); d.Frame();
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	d.Key("kLBRACKET");
	CHECK(d.p().ranges.size() == 2);
	d.Key("kF5");
	d.Frame();
	const STextRun* go = d.LastText("Render");
	CHECK(go != 0 && d.Text("1080p60") && d.Text("Frame rate"));
	// Frames of the range at 60 per second: 0.5 s of the range at 102 s is about 30 frames.
	SEdRenderParams params;
	char preset[32];
	EdRenderParamsFor(d.p(), 0, d.sh.Ctx(), params, preset);
	CHECK(EdRenderFrames(d.p(), 0, params) > 0 && !strcmp(preset, "1080p60"));
	// A bad width cannot start.
	SEdRenderCustom bad = {};
	strcpy(bad.range, d.p().ranges[0].name); bad.r = params; bad.r.width = 1001;
	d.sh.Ctx().render_custom.push_back(bad);
	CHECK(!d.Cmd(CMD_RENDER_START, 0) && !d.Logged("StartRender"));
	d.sh.Ctx().render_custom.clear();
	if (go) d.Click(go->x + 4, go->y + 6);
	CHECK(d.Logged("StartRender") && d.m.job.running);
	d.Frame(); CHECK(d.Text("Cancel the job") != 0);
	CHECK(d.Cmd(CMD_RENDER_CANCEL) && d.Logged("CancelRender") && !d.m.job.running);
	CHECK(!d.Cmd(CMD_RENDER_CANCEL));
	// Render all: the next range starts when the first has ended.
	d.m.log.clear();
	CHECK(d.Cmd(CMD_RENDER_START, -1) && d.sh.Ctx().render_next.size() == 1);
	d.Frame();
	d.m.job.running = false; d.m.job.frame = d.m.job.frames;
	d.Frame();
	CHECK(d.Logged("StartRender 1") && d.sh.Ctx().render_next.empty());
	CHECK(!d.Cmd(CMD_RENDER_START, 0));                           // one is running
	d.m.job.running = false;
	d.Key("kESCAPE"); CHECK(s.dialog == eDialogNone);
	// F6: the check runs on the model's worker; the panel shows the report when it is there.
	d.Key("kF6"); CHECK(s.dialog == eDialogCheck && d.Logged("StartCheck") && d.sh.Ctx().checking);
	d.Frame(); CHECK(d.Text("Checking the file: chain, seals, index and the findings of the verifier") != 0);
	d.Frames(4); CHECK(!d.sh.Ctx().checking);
	d.Frame(); CHECK(FindTextContaining(d.log, "X6 position step of 41.3 m at 00:02:11.2") != 0 && d.Text("Findings"));
	CHECK(EdCheckLineColour("Findings 1", 10) == kWarning && EdCheckLineColour("Listed 1", 8) == kCatLook);
	const STextRun* again = d.Text("Check again");
	if (again) d.Click(again->x + 4, again->y + 6);
	CHECK(d.sh.Ctx().checking);
	d.Key("kESCAPE"); CHECK(s.dialog == eDialogNone);
	// The estimate.
	SEdRenderParams r;
	EdPresetBuiltIn(0, r);
	double bytes, seconds;
	EdRenderEstimate(r, 3600, bytes, seconds);
	CHECK(bytes > 1e7 && bytes < 1e9 && seconds > 1 && seconds < 600);
}

// ---------------------------------------------------------------------------------------------
// Undo of every edit (CMD_UNDO, CMD_REDO)
// ---------------------------------------------------------------------------------------------
static void undo_of_each_edit()
{
	struct SEdit { EEdCmd id; int i; int64_t t; float f0; const char* text; int select; };     // select: before the edit, 0 nothing, 1 key 1, 2 shot, 3 range, 4 bookmark, 5 speed key
	const SEdit edits[] = {
		{ CMD_KEY_SET, 0, 0, 0, 0, 0 }, { CMD_KEY_NUDGE, 1, 0, 0, 0, 1 }, { CMD_KEY_FIELD, eFieldRoll, 0, 12, 0, 1 }, { CMD_KEY_CHANNEL, srmui::eCamPos, 0, 0, 0, 1 },
		{ CMD_LOOK_TARGET, 0, 0, 0, 0, 1 }, { CMD_SPEED_KEY_SET, 0, 101 * kSecond, 2, 0, 0 }, { CMD_BOOKMARK_ADD, 0, 0, 0, 0, 0 }, { CMD_RANGE_IN, -1, 101 * kSecond, 0, 0, 0 },
		{ CMD_RANGE_OUT, 0, 103 * kSecond, 0, 0, 0 }, { CMD_SHOT_ADD, srmui::eShotThird, 0, 0, 0, 0 }, { CMD_PATH_TOOL, eToolReverse, 0, 0, 0, 2 }, { CMD_PATH_LOAD, eLoadInPlace, 0, 0, "kept", 0 },
		{ CMD_HUD_GROUP, 3, 0, 0, 0, 0 }, { CMD_CAM_STORE, 2, 0, 0, 0, 0 }, { CMD_ROLL_LEVEL, 0, 0, 0, 0, 1 }, { CMD_FOV_RESET, 0, 0, 0, 0, 1 }, { CMD_PASTE, 0, 0, 0, 0, 0 },
		{ CMD_DUPLICATE, 0, 0, 0, 0, 2 }, { CMD_DELETE, 0, 0, 0, 0, 1 }, { CMD_DELETE, 0, 0, 0, 0, 3 }, { CMD_DELETE, 0, 0, 0, 0, 4 }, { CMD_DELETE, 0, 0, 0, 0, 5 },
		{ CMD_KEY_FIELD, eFieldName, 0, 0, "renamed", 2 }, { CMD_MENU, eMenuRecovery, 0, 0, 0, 0 } };
	for (size_t e = 0; e < sizeof(edits) / sizeof(edits[0]); ++e)
	{
		SDrive d;
		ThreeKeys(d);
		SEdState& s = d.s();
		d.Key("k5");
		d.Cmd(CMD_SEEK, 0, 102 * kSecond); d.Frame();
		d.Cmd(CMD_SHOT_SELECT, 0); d.Key("kC", true);
		d.Cmd(CMD_SPEED_KEY_SET, 0, 100 * kSecond, 0.5f);
		d.Key("kB");
		d.Cmd(CMD_RANGE_IN, -1, 100 * kSecond);
		d.Cmd(CMD_SHOT_SELECT, 0);
		d.Cmd(CMD_PATH_SAVE, 0, 0, 0, "kept");
		std::string recovery;
		{
			SEdProject other = d.p();
			other.bookmarks.clear();
			EdProjectWrite(other, recovery);
			d.m.files[std::make_pair((int)eFolderRecovery, d.sh.Ctx().project_name)] = recovery;
			d.sh.Ctx().recovery = true;
		}
		switch (edits[e].select)
		{
		case 1: d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1); break;
		case 2: d.Cmd(CMD_SHOT_SELECT, 0); break;
		case 3: d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange); break;
		case 4: d.Cmd(CMD_SELECT, 0, 0, (float)eSelBookmark); break;
		case 5: d.Cmd(CMD_SELECT, 0, 0, (float)eSelSpeed); break;
		default: d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone); break;
		}
		if (edits[e].id == CMD_LOOK_TARGET) { d.sh.Ctx().pick.kind = ePickActor; d.sh.Ctx().pick_valid = true; }
		if (edits[e].id == CMD_KEY_SET) { s.view.active = eViewFree; s.view.free_pos[0] = 3; }
		if (edits[e].id == CMD_ROLL_LEVEL) d.p().shots[0].path.key[1].roll = 9;
		if (edits[e].id == CMD_FOV_RESET) d.p().shots[0].path.key[1].fov = 50;
		if (edits[e].id == CMD_PASTE) d.Cmd(CMD_SEEK, 0, 300 * kSecond);
		const std::string before = d.ProjectText();
		const size_t steps = d.sh.Undo().UndoCount();
		const bool ran = d.Cmd(edits[e].id, edits[e].i, edits[e].t, edits[e].f0, edits[e].text);
		const std::string after = d.ProjectText();
		if (!ran || after == before || d.sh.Undo().UndoCount() != steps + 1) printf("  edit %d (command %d) ran %d\n", (int)e, (int)edits[e].id, (int)ran);
		CHECK(ran && after != before && d.sh.Undo().UndoCount() == steps + 1);
		d.Key("kZ", true); CHECK(d.ProjectText() == before);
		d.Key("kY", true); CHECK(d.ProjectText() == after);
		CHECK(!d.Cmd(CMD_REDO));
	}
	// What is no edit leaves no undo step.
	SDrive d;
	const size_t steps = d.sh.Undo().UndoCount();
	const EEdCmd plain[] = { CMD_PLAY, CMD_PLAY, CMD_STEP, CMD_SEEK, CMD_HOME, CMD_END, CMD_SPEED_STEP, CMD_VIEW, CMD_PATH_VIEW, CMD_KEY_NEXT, CMD_KEY_PREV, CMD_BOOKMARK_NEXT,
		CMD_LOOP, CMD_EVENT_NEXT, CMD_EVENT_PREV, CMD_SHOT_PLAY, CMD_FRAME_SELECTION, CMD_GRID, CMD_HUD, CMD_PANEL, CMD_CAM_GO, CMD_RENDER_DIALOG, CMD_RENDER_DIALOG, CMD_CHECK,
		CMD_ESCAPE, CMD_COPY, CMD_SELECT_ALL, CMD_SAVE, CMD_SELECT, CMD_STOP_RETURN, CMD_PLAY_BACK };
	for (size_t i = 0; i < sizeof(plain) / sizeof(plain[0]); ++i) d.Cmd(plain[i], plain[i] == CMD_VIEW ? 1 : plain[i] == CMD_STEP ? 1 : 0, 0);
	CHECK(d.sh.Undo().UndoCount() == steps);
	CHECK(!d.Cmd(CMD_UNDO) && !d.Cmd(CMD_NONE) && !d.Cmd(CMD_COUNT));
}

// ---------------------------------------------------------------------------------------------
// The world under the pointer (H.10.4 left click, left drag, Shift; H.10.5) and drag cancel
// ---------------------------------------------------------------------------------------------
static void world_mouse_and_drags()
{
	SDrive d;
	SEdState& s = d.s();
	ThreeKeys(d);
	SEdProject& p = d.p();
	// Look at the path from above and behind.
	s.view.free_pos[0] = 4; s.view.free_pos[1] = 12; s.view.free_pos[2] = -26; s.view.free_yaw = 0; s.view.free_pitch = 25; s.view.free_roll = 0; s.view.free_fov = 90;
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	d.Frame(); d.Frame();
	float kx, ky;
	CHECK(d.KeyPlace(0, 0, kx, ky));
	// Left click on a key dot selects it; Shift + click adds; a click on nothing changes nothing.
	d.Click(kx, ky);
	CHECK(s.sel.kind == eSelKeys && s.sel.shot == 0 && s.sel.keys.size() == 1 && s.sel.keys[0] == 0);
	float k2x, k2y;
	CHECK(d.KeyPlace(0, 2, k2x, k2y));
	d.Click(k2x, k2y, 0, true);
	CHECK(s.sel.keys.size() == 2 && s.sel.keys[1] == 2);
	d.Click(1900, 120);
	CHECK(s.sel.keys.size() == 2);
	// On the path line between two keys: its shot.
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone); d.Frame();
	float lx, ly;
	CHECK(d.FindHit(eHitPath, -1, -1, (kx + k2x) * 0.5f, (ky + k2y) * 0.5f, lx, ly));
	d.Click(lx, ly);
	CHECK(s.sel.kind == eSelShot && s.sel.shot == 0);
	// A drag of the X arrow moves the key along x only; it is one undo step.
	d.Cmd(CMD_KEY_SELECT, 1); d.Frame(); d.Frame();
	float bx, by;
	CHECK(d.KeyPlace(0, 1, bx, by));
	float ax, ay;
	const bool found = d.FindHit(eHitAxis, -1, 0, bx, by, ax, ay);
	CHECK(found);
	const SCamKey was = p.shots[0].path.key[1];
	const size_t steps = d.sh.Undo().UndoCount();
	if (found)
	{
		d.Move(ax, ay);
		d.Button(ax, ay, 0, true, true, false);
		CHECK(s.drag.kind == eDragHandle);
		d.Button(ax + 60, ay, 0, true, false, false);
		CHECK(p.shots[0].path.key[1].pos[0] != was.pos[0] && p.shots[0].path.key[1].pos[1] == was.pos[1] && p.shots[0].path.key[1].pos[2] == was.pos[2]);
		// During the drag play and pause work, other keys and buttons do not.
		d.Blank(); d.in.ui.down[0] = true; d.names.push_back("kT"); d.Go();
		CHECK(p.shots[0].path.key.size() == 3);
		d.Blank(); d.in.ui.down[0] = true; d.names.push_back("kSPACE"); d.Go();
		CHECK(s.play.playing);
		d.Blank(); d.in.ui.down[0] = true; d.names.push_back("kSPACE"); d.Go();
		d.Blank(); d.in.ui.down[0] = true; d.in.ui.pressed[1] = d.in.ui.down[1] = true; d.Go();
		CHECK(!d.out.capture_mouse);
		d.Button(ax + 60, ay, 0, false, false, true);
		CHECK(s.drag.kind == eDragNone && d.sh.Undo().UndoCount() == steps + 1);
		d.Key("kZ", true);
		CHECK(p.shots[0].path.key[1].pos[0] == was.pos[0]);
		// Esc during the drag puts the key back and leaves no undo step.
		d.Frame(); d.Frame();
		d.Move(ax, ay);
		d.Button(ax, ay, 0, true, true, false);
		d.Button(ax + 80, ay + 10, 0, true, false, false);
		CHECK(p.shots[0].path.key[1].pos[0] != was.pos[0]);
		d.Blank(); d.in.ui.down[0] = true; d.names.push_back("kESCAPE"); d.Go();
		CHECK(s.drag.kind == eDragNone && p.shots[0].path.key[1].pos[0] == was.pos[0]);
		d.Button(ax + 80, ay + 10, 0, false, false, true);
		CHECK(d.sh.Undo().UndoCount() == steps);
		CHECK(s.dialog == eDialogNone);
		// Left Ctrl: ten times finer.
		d.Frame(); d.Frame();
		d.Button(ax, ay, 0, true, true, false);
		d.Button(ax + 60, ay, 0, true, false, false);
		const float coarse = p.shots[0].path.key[1].pos[0] - was.pos[0];
		d.Button(ax + 60, ay, 0, false, false, true);
		d.Key("kZ", true); d.Frame(); d.Frame();
		d.Button(ax, ay, 0, true, true, false, false, false, true);
		d.Button(ax + 60, ay, 0, true, false, false, false, false, true);
		const float fine = p.shots[0].path.key[1].pos[0] - was.pos[0];
		d.Button(ax + 60, ay, 0, false, false, true);
		CHECK(close_to(fine, coarse * 0.1f, fabsf(coarse) * 0.02f + 1e-3f));
		d.Key("kZ", true);
		// Alt at button-down wins over the handle: no move, no selection change, a roll.
		d.Frame(); d.Frame();
		d.Button(ax, ay, 0, true, true, false, true);
		d.Button(ax + 40, ay, 0, true, false, false, true);
		d.Button(ax + 40, ay, 0, false, false, true, true);
		CHECK(p.shots[0].path.key[1].pos[0] == was.pos[0] && s.sel.keys.size() == 1 && s.view.free_roll == 4);
	}
	// A key drag on the time line: one undo step at the release, Esc during it puts it back.
	SDrive e;
	ThreeKeys(e);
	e.Cmd(CMD_SHOT_SELECT, 0); e.Cmd(CMD_KEY_SELECT, 1);
	EdTimelineShow(e.s(), CEdTimeAxis(e.m), 99 * kSecond, 106 * kSecond);
	e.Frame(); e.Frame();
	const float kx2 = EdTimelineX(e.s(), CEdTimeAxis(e.m), 102 * kSecond), ky2 = e.sh.Rects().timeline.y0 + 5 + 22 + 3 + 24 + 3 + 26;
	const size_t before = e.sh.Undo().UndoCount();
	e.Move(kx2, ky2);
	e.Button(kx2, ky2, 0, true, true, false);
	e.Button(kx2, ky2, 0, true, false, false);
	e.Button(kx2 + 100, ky2, 0, true, false, false);
	e.Button(kx2 + 100, ky2, 0, true, false, false);
	CHECK(e.s().drag.kind == eDragKeys && e.p().shots[0].path.key[1].t_us > 2 * kSecond);
	e.Blank(); e.in.ui.down[0] = true; e.names.push_back("kESCAPE"); e.Go();
	CHECK(e.p().shots[0].path.key[1].t_us == 2 * kSecond && e.s().drag.kind == eDragNone);
	e.Button(kx2 + 100, ky2, 0, false, false, true);
	CHECK(e.sh.Undo().UndoCount() == before && e.s().dialog == eDialogNone);
	e.Frame();
	e.Move(kx2, ky2);
	e.Button(kx2, ky2, 0, true, true, false);
	e.Button(kx2, ky2, 0, true, false, false);
	e.Button(kx2 + 100, ky2, 0, true, false, false);
	e.Button(kx2 + 100, ky2, 0, false, false, true);
	CHECK(e.sh.Undo().UndoCount() == before + 1 && e.p().shots[0].path.key[1].t_us > 2 * kSecond);
}

// ---------------------------------------------------------------------------------------------
// Text focus (H.10.4: a field takes every key but Esc, Enter and Tab; a click outside commits; right button drops it)
// ---------------------------------------------------------------------------------------------
static void text_focus()
{
	SDrive d;
	SEdState& s = d.s();
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	d.Frame(); d.Frame();
	const STextRun* caption = d.Text("name");
	CHECK(caption != 0);
	if (!caption) return;
	const float fx = caption->x + 30, fy = caption->y + caption->h + 14;
	d.Click(fx, fy);
	CHECK(s.focus_field != 0);
	const size_t shots = d.p().shots.size();
	d.Key("kT"); d.Type("t");
	CHECK(d.p().shots.size() == shots && d.p().shots[0].path.key.size() == 3);
	d.Key("kSPACE"); CHECK(!s.play.playing);
	d.Type("ake2");
	d.UiKey(eKeyEnter);
	d.Frame();
	CHECK(!strcmp(d.p().shots[0].name, "take2") && s.focus_field == 0);
	// Esc cancels the edit and is no command.
	d.Click(fx, fy);
	d.Type("zzz");
	d.Blank(); ::srm_test::Key(d.in.ui, eKeyEscape); d.names.push_back("kESCAPE"); d.Go();
	d.Frame();
	CHECK(!strcmp(d.p().shots[0].name, "take2") && s.dialog == eDialogNone && s.focus_field == 0);
	// A click outside commits.
	d.Click(fx, fy);
	d.Type("x");
	d.Click(960, 500);
	d.Frame();
	CHECK(!strcmp(d.p().shots[0].name, "x"));
	// Right button down drops the focus without a commit.
	d.Click(fx, fy);
	d.Type("y");
	d.Button(960, 500, 1, true, true, false);
	d.Button(960, 500, 1, false, false, true);
	d.Frame();
	CHECK(!strcmp(d.p().shots[0].name, "x") && s.focus_field == 0);
	// Tab goes on to the next field: on a key, from x to y.
	d.Cmd(CMD_KEY_SELECT, 1);
	d.Frame(); d.Frame();
	const STextRun* x_caption = FindTextIn(d.log, "x", d.sh.Rects().inspector);
	CHECK(x_caption != 0);
	if (!x_caption) return;
	const float xx = x_caption->x + 30, xy = x_caption->y + x_caption->h + 14;
	d.Click(xx, xy);
	CHECK(s.focus_field != 0);
	const unsigned first = s.focus_field;
	d.Type("5");
	d.UiKey(eKeyTab);
	d.Frame();
	CHECK(d.p().shots[0].path.key[1].pos[0] == 5 && s.focus_field != 0 && s.focus_field != first);
	d.Type("2");
	d.UiKey(eKeyEnter);
	d.Frame();
	CHECK(d.p().shots[0].path.key[1].pos[1] == 2 && s.focus_field == 0);
	// A dragged number is one undo step.
	const size_t steps = d.sh.Undo().UndoCount();
	d.Move(xx, xy);
	d.Button(xx, xy, 0, true, true, false);
	d.Button(xx + 20, xy, 0, true, false, false);
	d.Button(xx + 40, xy, 0, true, false, false);
	d.Button(xx + 60, xy, 0, true, false, false);
	d.Button(xx + 60, xy, 0, false, false, true);
	CHECK(d.p().shots[0].path.key[1].pos[0] > 5 && d.sh.Undo().UndoCount() == steps + 1);
}

// ---------------------------------------------------------------------------------------------
// Drawing: the top bar's chips, the overlays, nothing clipped at the sizes of H.10.7
// ---------------------------------------------------------------------------------------------
static void drawing()
{
	SDrive d;
	d.m.info.tas = eTasUsed;
	d.Frame();
	CHECK(d.Text("TAS used") && d.Text("not checked") && d.Text("pb_agroprom") && d.Text("3 First person"));
	d.m.info.state = eFileAltered; d.Frame(); CHECK(d.Text("altered") != 0);
	d.m.info.state = eFileClosed; d.m.info.checked = 1; strcpy(d.m.info.status, "consistent, developer build"); d.m.info.tas = eTasBuiltIn; d.Frame();
	CHECK(d.Text("consistent, developer build") && d.Text("TAS build"));
	CHECK(d.Text("Shots") == 0 && FindText(d.log, "H") != 0 && FindText(d.log, "K") != 0);   // captions: capitals drawn one by one
	// Loading overlay while the model is busy; a level that is not installed.
	d.Cmd(CMD_SEEK, 0, 900 * kSecond);
	d.Frame(); CHECK(FindTextContaining(d.log, "Loading l02_garbage") != 0);
	while (d.m.Busy(0)) {}
	d.m.segments[5].installed = false;
	d.Cmd(CMD_SEEK, 0, 1000 * kSecond);
	d.Frame(); CHECK(FindTextContaining(d.log, "is not installed") != 0);
	// No text of the panels leaves its clip at 1280x720 and at 1920x1080.
	for (int size = 0; size < 2; ++size)
	{
		SDrive e;
		ThreeKeys(e);
		e.Cmd(CMD_SHOT_SELECT, 0); e.Cmd(CMD_KEY_SELECT, 1);
		if (size == 1) { e.Blank(); e.in.width = 1280; e.in.height = 720; e.Go(); e.Blank(); e.in.width = 1280; e.in.height = 720; e.Go(); }
		else e.Frames(2);
		int outside = 0;
		for (size_t i = 0; i < e.log.texts.size(); ++i) if (e.log.texts[i].ink.x1 > e.log.texts[i].ink.x0 && !TextUnclipped(e.log.texts[i])) ++outside;
		CHECK(outside == 0);
	}
	CHECK(close_to(EdScreenFovY(50, 16.f / 9, 16.f / 9), 50) && EdScreenFovY(50, 2.39f, 16.f / 9) > 50 && EdScreenFovY(50, 1, 16.f / 9) == 50);
}

// ---------------------------------------------------------------------------------------------
// Review round 1: each block names its finding
// ---------------------------------------------------------------------------------------------

// Ranges of 5 s from 100 s on, one every 20 s, made with [ and ]; nothing selected afterwards.
static void Ranges(SDrive& d, int count)
{
	for (int i = 0; i < count; ++i)
	{
		d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
		d.Cmd(CMD_SEEK, 0, (100 + 20 * i) * kSecond);                 // no range under the playhead: [ makes a new one
		d.Cmd(CMD_RANGE_IN, -1, (100 + 20 * i) * kSecond);
		d.Cmd(CMD_RANGE_OUT, i, (105 + 20 * i) * kSecond);
	}
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	d.Cmd(CMD_SEEK, 0, 99 * kSecond);
	d.Frame();
}

// Finding 1 and 12: the dialog renders the range the user chose, with that range's preset.
static void render_range_and_preset()
{
	{
		// F5 with range 2 selected: the dialog shows range 2 and "Render" starts it.
		SDrive d;
		Ranges(d, 3);
		d.Cmd(CMD_SELECT, 1, 0, (float)eSelRange);
		d.Key("kF5"); d.Frame();
		CHECK(d.sh.Panels().render_range == 1);
		const STextRun* go = d.LastText("Render");
		CHECK(go != 0);
		if (go) d.Click(go->x + 4, go->y + 6);
		CHECK(d.Logged("StartRender 1 ") && !d.Logged("StartRender 0 "));
		d.m.job.running = false;
		d.Key("kF5"); CHECK(d.s().dialog == eDialogNone);
		// The inspector's "Render..." of a range opens on that range too.
		d.Cmd(CMD_SELECT, 2, 0, (float)eSelRange); d.Frame();
		const STextRun* open = d.Text("Render... (F5)");
		CHECK(open != 0);
		if (open) d.Click(open->x + 4, open->y + 6);
		CHECK(d.s().dialog == eDialogRender && d.sh.Panels().render_range == 2);
		// No selection: the range under the playhead.
		d.Key("kESCAPE");
		d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone); d.Cmd(CMD_SEEK, 0, 121 * kSecond);
		d.Key("kF5"); CHECK(d.sh.Panels().render_range == 1);
	}
	{
		// Six ranges at 1080: "All ranges" is there, and every range can be chosen.
		SDrive d;
		Ranges(d, 6);
		d.Key("kF5"); d.Frame();
		CHECK(d.Text("All ranges") != 0);
		const STextRun* pick = FindTextContaining(d.log, "r1  ");
		CHECK(pick != 0);
		if (pick) d.Click(pick->x + 4, pick->y + 6);                 // the range opens its list
		const STextRun* item = FindTextContaining(d.overlay, "r6  ");
		CHECK(item != 0);
		if (item) d.Click(item->x + 4, item->y + 6);
		CHECK(d.sh.Panels().render_range == 5);
		const STextRun* all = d.Text("All ranges");
		if (all) d.Click(all->x + 4, all->y + 6);
		CHECK(d.sh.Panels().render_range == -1 && d.LastText("Render all") != 0);
		// The arrows step through every range.
		d.sh.Panels().render_range = 4; d.Frame();
		const STextRun* next = d.LastText(">");
		CHECK(next != 0);
		if (next) d.Click(next->x + 2, next->y + 6);
		CHECK(d.sh.Panels().render_range == 5);
	}
	{
		// "Render all" renders each range with its own preset.
		SDrive d;
		Ranges(d, 2);
		d.Cmd(CMD_SELECT, 1, 0, (float)eSelRange);
		CHECK(d.Cmd(CMD_KEY_FIELD, eFieldRangePreset, 0, 0, "2160p60") && !strcmp(d.p().ranges[1].preset, "2160p60"));
		d.m.log.clear();
		CHECK(d.Cmd(CMD_RENDER_START, -1));
		CHECK(d.Logged("StartRender 0 1920x1080"));
		d.Frame();
		d.m.job.running = false; d.m.job.frame = d.m.job.frames;
		d.Frame();
		CHECK(d.Logged("StartRender 1 3840x2160"));
		d.m.job.running = false;
	}
	{
		// A preset chosen in the dialog is the range's preset: one undo step, written with the project.
		SDrive d;
		Ranges(d, 2);
		d.Cmd(CMD_SELECT, 1, 0, (float)eSelRange);
		d.Key("kF5"); d.Frame();
		const size_t steps = d.sh.Undo().UndoCount();
		const STextRun* chip = d.LastText("1440p60");
		CHECK(chip != 0);
		if (chip) d.Click(chip->x + 4, chip->y + 6);
		CHECK(!strcmp(d.p().ranges[1].preset, "1440p60") && !strcmp(d.p().ranges[0].preset, "1080p60") && d.sh.Undo().UndoCount() == steps + 1);
		d.m.log.clear();
		const STextRun* go = d.LastText("Render");
		if (go) d.Click(go->x + 4, go->y + 6);
		CHECK(d.Logged("StartRender 1 2560x1440"));
		d.m.job.running = false;
		CHECK(d.Cmd(CMD_UNDO) && !strcmp(d.p().ranges[1].preset, "1080p60"));
		// Without a range the dialog's preset is the project's: new ranges take it.
		SDrive e;
		e.Key("kF5"); e.Frame();
		const STextRun* chip2 = e.LastText("2160p60");
		if (chip2) e.Click(chip2->x + 4, chip2->y + 6);
		CHECK(!strcmp(e.p().preset, "2160p60"));
		e.Key("kF5");
		e.Key("kLBRACKET"); CHECK(e.p().ranges.size() == 1 && !strcmp(e.p().ranges[0].preset, "2160p60"));
	}
	{
		// A parameter changed in the dialog holds for that range only; the frame guide has the aspect of what is rendered.
		SDrive d;
		Ranges(d, 2);
		d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
		d.Key("kF5"); d.Frame();
		const STextRun* portrait = d.LastText("portrait");
		CHECK(portrait != 0);
		if (portrait) d.Click(portrait->x + 4, portrait->y + 6);
		SEdRenderParams r0, r1;
		char n0[32], n1[32];
		EdRenderParamsFor(d.p(), 0, d.sh.Ctx(), r0, n0);
		EdRenderParamsFor(d.p(), 1, d.sh.Ctx(), r1, n1);
		CHECK(r0.width == 1080 && r0.height == 1920 && !strcmp(n0, "custom") && r1.width == 1920 && !strcmp(n1, "1080p60"));
		d.Frame();
		CHECK(close_to(d.sh.Ctx().aspect, 1080.f / 1920, 1e-4f));
		d.m.log.clear();
		CHECK(d.Cmd(CMD_RENDER_START, -1) && d.Logged("StartRender 0 1080x1920"));
		d.Frame();
		d.m.job.running = false; d.m.job.frame = d.m.job.frames; d.Frame();
		CHECK(d.Logged("StartRender 1 1920x1080"));
		d.m.job.running = false;
		// Choosing a preset drops the changes.
		const STextRun* chip = d.LastText("1080p60");
		if (chip) d.Click(chip->x + 4, chip->y + 6);
		EdRenderParamsFor(d.p(), 0, d.sh.Ctx(), r0, n0);
		CHECK(r0.width == 1920 && !strcmp(n0, "1080p60"));
	}
	{
		// I.1: a container choice, a custom frame rate. I.10: the cancel asks first.
		SDrive d;
		Ranges(d, 1);
		d.Key("kF5"); d.Frame();
		CHECK(d.LastText("fragmented") != 0 && d.LastText("custom") != 0);
		const STextRun* frag = d.LastText("fragmented");
		if (frag) d.Click(frag->x + 4, frag->y + 6);
		SEdRenderParams r;
		char n[32];
		EdRenderParamsFor(d.p(), 0, d.sh.Ctx(), r, n);
		CHECK(r.container == eContainerFragmented);
		const STextRun* custom = d.LastText("custom");
		if (custom) d.Click(custom->x + 4, custom->y + 6);
		d.Frame();
		CHECK(d.LastText("num") != 0 && d.LastText("den") != 0);
		const STextRun* go = d.LastText("Render");
		if (go) d.Click(go->x + 4, go->y + 6);
		CHECK(d.m.job.running);
		d.Frame();
		const STextRun* cancel = d.LastText("Cancel the job");
		CHECK(cancel != 0);
		if (cancel) d.Click(cancel->x + 4, cancel->y + 6);
		CHECK(!d.Logged("CancelRender") && d.m.job.running);
		const STextRun* yes = d.LastText("Yes, cancel");
		CHECK(yes != 0);
		if (yes) d.Click(yes->x + 4, yes->y + 6);
		CHECK(d.Logged("CancelRender"));
	}
}

// Finding 2: a scrub of the shot's duration is one undo step, and Esc takes it back.
static void duration_scrub()
{
	SDrive d;
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	d.Frame(); d.Frame();
	const STextRun* caption = FindTextIn(d.log, "duration, s", d.sh.Rects().inspector);
	CHECK(caption != 0);
	if (!caption) return;
	const float fx = caption->x + 30, fy = caption->y + caption->h + 14;
	const size_t steps = d.sh.Undo().UndoCount();
	const int64_t was = d.p().shots[0].path.key.back().t_us;
	d.Move(fx, fy);
	d.Button(fx, fy, 0, true, true, false);
	for (int i = 1; i <= 10; ++i) d.Button(fx + 10.f * i, fy, 0, true, false, false);
	CHECK(d.s().drag.kind == eDragNumber && d.p().shots[0].path.key.back().t_us > was);
	d.Button(fx + 100, fy, 0, false, false, true);
	d.Frame();
	CHECK(d.sh.Undo().UndoCount() == steps + 1 && d.p().shots[0].path.key.back().t_us > was);
	CHECK(d.Cmd(CMD_UNDO) && d.p().shots[0].path.key.back().t_us == was);
	// Esc during the scrub.
	d.Frame();
	d.Move(fx, fy);
	d.Button(fx, fy, 0, true, true, false);
	for (int i = 1; i <= 5; ++i) d.Button(fx + 10.f * i, fy, 0, true, false, false);
	d.Blank(); d.in.ui.down[0] = true; d.names.push_back("kESCAPE"); d.Go();
	d.Button(fx + 50, fy, 0, false, false, true);
	d.Frame();
	CHECK(d.p().shots[0].path.key.back().t_us == was && d.sh.Undo().UndoCount() == steps && d.s().dialog == eDialogNone);
}

static bool EdTimeParseOk(const char* text, int64_t want) { int64_t t = -1; return EdTimeParse(text, t) && t == want; }

// Finding 3: in and out of a shot.
static void shot_in_out()
{
	SDrive d;
	d.Cmd(CMD_SEEK, 0, 300 * kSecond); d.Frame();
	CHECK(d.Cmd(CMD_SHOT_ADD, srmui::eShotThird));
	SEdProject& p = d.p();
	const size_t steps = d.sh.Undo().UndoCount();
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldShotOut, 330 * kSecond + 7) && p.shots[0].t_out == 330 * kSecond + 7 && d.sh.Undo().UndoCount() == steps + 1);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldShotIn, 290 * kSecond) && p.shots[0].t_in == 290 * kSecond);
	CHECK(!d.Cmd(CMD_KEY_FIELD, eFieldShotIn, 330 * kSecond + 7));         // in before out
	CHECK(!d.Cmd(CMD_KEY_FIELD, eFieldShotOut, 100 * 3600 * kSecond));      // inside the take
	CHECK(d.Cmd(CMD_UNDO) && p.shots[0].t_in == 300 * kSecond);
	CHECK(d.Cmd(CMD_UNDO) && p.shots[0].t_out == 305 * kSecond);
	// A path shot keeps its keys inside.
	SDrive e;
	ThreeKeys(e);
	e.Cmd(CMD_SHOT_SELECT, 0);
	CHECK(!e.Cmd(CMD_KEY_FIELD, eFieldShotIn, 101 * kSecond) && !e.Cmd(CMD_KEY_FIELD, eFieldShotOut, 103 * kSecond));
	CHECK(e.Cmd(CMD_KEY_FIELD, eFieldShotOut, 106 * kSecond) && e.p().shots[0].t_out == 106 * kSecond);
	// The inspector's fields take a typed time.
	d.Cmd(CMD_SHOT_SELECT, 0); d.Frame(); d.Frame();
	const STextRun* out = FindTextIn(d.log, "out", d.sh.Rects().inspector);
	CHECK(out != 0);
	if (!out) return;
	d.Click(out->x + 30, out->y + out->h + 14);
	CHECK(d.s().focus_field != 0);
	d.Blank(); ::srm_test::Key(d.in.ui, eKeyEnd); d.Go();
	for (int i = 0; i < 16; ++i) d.UiKey(eKeyBackspace);
	d.Type("00:05:12.25");
	d.UiKey(eKeyEnter);
	d.Frame();
	CHECK(p.shots[0].t_out == 312250 * kMs);
	CHECK(EdTimeParseOk("1:02:03.5", 3723500000LL) && EdTimeParseOk("12.000001", 12000001) && EdTimeParseOk("2:00", 120 * kSecond));
	int64_t t;
	CHECK(!EdTimeParse("1:2:3:4", t) && !EdTimeParse("x", t) && !EdTimeParse("", t) && !EdTimeParse("99999999999", t));
}

// Finding 4: a double click on the fov number resets it to the recorded fov.
static void fov_double_click()
{
	SDrive d;
	d.Key("k1");
	d.s().view.free_fov = 40;
	d.Frame(); d.Frame();                                         // the top bar shows the camera of the frame before
	const STextRun* fov = FindTextContaining(d.log, "fov 40");
	CHECK(fov != 0);
	if (fov) d.DoubleClick(fov->x + 4, fov->y + 4);
	CHECK(d.s().view.free_fov == 90);
	// The inspector's fov field: the selected keys take the recorded fov at the first of them.
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1);
	d.Cmd(CMD_KEY_FIELD, eFieldFov, 0, 50);
	d.Frame(); d.Frame();
	const STextRun* field = FindTextIn(d.log, "fov", d.sh.Rects().inspector);
	CHECK(field != 0);
	const size_t steps = d.sh.Undo().UndoCount();
	if (field) d.DoubleClick(field->x + 30, field->y + field->h + 14);
	CHECK(d.p().shots[0].path.key[1].fov == 90 && d.sh.Undo().UndoCount() == steps + 1 && d.s().focus_field == 0);
}

// Findings 5, 6, 13 and nit 23: what held keys, the wheel and undo do around pages and gestures.
static void held_keys_and_gestures()
{
	SDrive d;
	d.Key("k1");
	SEdState& s = d.s();
	s.view.free_roll = 0;
	const float z = s.view.free_pos[2];
	SEdHeld h = {};
	h.roll_left = true; h.forward = true;
	d.Key("kF5");
	d.Held(h, 30, 0.01f);
	CHECK(s.view.free_roll == 0 && s.view.free_pos[2] == z);
	d.Key("kF5");
	d.Key("kESCAPE"); CHECK(s.dialog == eDialogMenu);
	d.Held(h, 30, 0.01f);
	CHECK(s.view.free_roll == 0 && s.view.free_pos[2] == z);
	d.Key("kESCAPE");
	// Z under a page in the path view does not roll the key either.
	ThreeKeys(d);
	d.Cmd(CMD_SEEK, 0, 102 * kSecond); d.Frame();
	d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1);
	d.Key("k5");
	const size_t steps = d.sh.Undo().UndoCount();
	d.Key("kF5");
	h = SEdHeld(); h.roll_left = true;
	d.Held(h, 30, 0.01f);
	CHECK(d.p().shots[0].path.key[1].roll == 0 && d.sh.Undo().UndoCount() == steps);
	d.Key("kF5");
	// The time line takes no wheel under a page.
	d.Key("kF5");
	const float ticks = s.map.ticks_visible;
	const SRect tl = d.sh.Rects().timeline;
	d.Move((tl.x0 + tl.x1) * 0.5f, tl.y0 + 60);
	d.Blank(); d.in.ui.wheel = 2; d.Go();
	CHECK(s.map.ticks_visible == ticks);
	d.Key("kF5");
	// Undo inside the ease-out of a roll ends the gesture: the tail does not land on the key, redo keeps the undone roll.
	d.Held(h, 30, 0.01f);
	const float rolled = d.p().shots[0].path.key[1].roll;
	CHECK(rolled < -5);
	d.Key("kZ", true);
	d.Frames(40);
	CHECK(d.p().shots[0].path.key[1].roll == 0 && d.sh.Undo().RedoCount() == 1);
	CHECK(d.Cmd(CMD_REDO) && d.p().shots[0].path.key[1].roll == rolled);
	// Alt + drag on the key is a drag: Esc takes it back.
	d.Move(800, 400);
	const size_t before = d.sh.Undo().UndoCount();
	d.Button(800, 400, 0, true, true, false, true);
	d.Button(760, 400, 0, true, false, false, true);
	CHECK(close_to(d.p().shots[0].path.key[1].roll, rolled - 4, 1e-3f));
	d.Blank(); d.in.ui.down[0] = true; d.in.ui.alt = d.in.held.alt = true; d.names.push_back("kESCAPE"); d.Go();
	d.Button(760, 400, 0, false, false, true, true);
	CHECK(d.p().shots[0].path.key[1].roll == rolled && d.sh.Undo().UndoCount() == before && s.dialog == eDialogNone);
	d.Button(800, 400, 0, true, true, false, true);
	d.Button(780, 400, 0, true, false, false, true);
	d.Button(780, 400, 0, false, false, true, true);
	CHECK(d.sh.Undo().UndoCount() == before + 1);
}

// The world handle drag takes no wheel (nit 23).
static void wheel_during_drag()
{
	SDrive d;
	SEdState& s = d.s();
	ThreeKeys(d);
	s.view.free_pos[0] = 4; s.view.free_pos[1] = 12; s.view.free_pos[2] = -26; s.view.free_yaw = 0; s.view.free_pitch = 25; s.view.free_roll = 0; s.view.free_fov = 90;
	d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1); d.Frame(); d.Frame();
	float bx, by, ax, ay;
	CHECK(d.KeyPlace(0, 1, bx, by));
	if (!d.FindHit(eHitAxis, -1, 0, bx, by, ax, ay)) { CHECK(false); return; }
	const float speed = s.view.fly_speed;
	d.Move(ax, ay);
	d.Button(ax, ay, 0, true, true, false);
	CHECK(s.drag.kind == eDragHandle);
	d.Blank(); d.in.ui.down[0] = true; d.in.ui.wheel = 2; d.Go();
	CHECK(s.view.fly_speed == speed);
	d.Button(ax, ay, 0, false, false, true);
}

// Findings 7 and 8: recovery copies and projects of another take; nit 22: a bad key file is told.
static void project_files()
{
	SDrive d;
	d.Key("kB");
	d.time += 31; d.Frame(); d.Frame();
	const std::string name = d.sh.Ctx().project_name;
	CHECK(!d.m.files[std::make_pair((int)eFolderRecovery, name)].empty());
	d.Key("kS", true);
	d.sh.Close();
	d.sh.Open(d.m); d.Frame();
	CHECK(!d.sh.Ctx().recovery && d.p().bookmarks.size() == 1);
	// The project file names another take: it is not taken without a question.
	{
		std::string& text = d.m.files[std::make_pair((int)eFolderProjects, name)];
		SEdProject other;
		srmui::SCamFileError error = {};
		CHECK(EdProjectParse(text.data(), text.size(), other, error));
		other.take_id[9] ^= 0x55;
		other.bookmarks.clear(); other.bookmarks.resize(3);
		for (int i = 0; i < 3; ++i) { snprintf(other.bookmarks[i].name, sizeof(other.bookmarks[i].name), "o%d", i); other.bookmarks[i].t_us = (i + 1) * kSecond; }
		CHECK(EdProjectWrite(other, text));
	}
	d.sh.Close();
	d.sh.Open(d.m); d.Frame(); d.Frame();
	CHECK(d.p().bookmarks.empty() && d.sh.Ctx().foreign && !d.sh.Toasts().empty());
	CHECK(FindTextContaining(d.overlay, "another take") != 0);
	d.Key("kESCAPE"); d.Frame();
	CHECK(d.Text("Open the project of another take") != 0);
	CHECK(d.Cmd(CMD_MENU, eMenuForeign) && d.p().bookmarks.size() == 3 && !memcmp(d.p().take_id, d.m.info.take_id, 16) && !d.sh.Ctx().foreign);
	CHECK(d.Cmd(CMD_UNDO) && d.p().bookmarks.empty());
	// A recovery copy of another take is offered the same way.
	SDrive e;
	{
		SEdProject other = e.p();
		other.take_id[15] ^= 1;
		other.bookmarks.resize(1); strcpy(other.bookmarks[0].name, "x"); other.bookmarks[0].t_us = kSecond;
		std::string text;
		EdProjectWrite(other, text);
		e.m.files[std::make_pair((int)eFolderRecovery, std::string(e.sh.Ctx().project_name))] = text;
	}
	e.sh.Close(); e.sh.Open(e.m); e.Frame(); e.Frame();
	CHECK(e.sh.Ctx().recovery && FindTextContaining(e.overlay, "another take") != 0);
	CHECK(e.Cmd(CMD_MENU, eMenuRecovery) && e.p().bookmarks.size() == 1 && !memcmp(e.p().take_id, e.m.info.take_id, 16));
	// A key file with errors: one message.
	SDrive k(100 * kSecond, false);
	k.m.files[std::make_pair((int)eFolderKeys, std::string(kEdKeysFile))] = "this is no key file\n\x01\n";
	k.sh.Open(k.m); k.Frame();
	CHECK(k.sh.Toasts().size() == 1 && k.sh.Toasts()[0].kind == 1);
}

// Finding 9: shift and scale in microseconds.
static void exact_times()
{
	SDrive d;
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	const int64_t at = 1234567891;                               // not on a millisecond
	d.Cmd(CMD_SEEK, 0, at); while (d.m.Busy(0)) {} d.Frame();
	CHECK(d.s().play.t_us == at);
	CHECK(d.Cmd(CMD_PATH_TOOL, eToolShift, at - d.p().shots[0].t_in) && d.p().shots[0].t_in == at && d.p().shots[0].t_first == at);
	CHECK(d.Cmd(CMD_PATH_TOOL, eToolScale, 5000001) && d.p().shots[0].path.key.back().t_us == 5000001 && d.p().shots[0].t_out == at + 5000001);
	CHECK(d.Cmd(CMD_UNDO) && d.p().shots[0].path.key.back().t_us == 4 * kSecond);
	// The shot menu's "Start at the playhead".
	d.Cmd(CMD_UNDO);
	CHECK(d.p().shots[0].t_in == 100 * kSecond);
	d.Frame();
	const STextRun* row = d.Text("shot1");
	CHECK(row != 0);
	if (!row) return;
	d.Click(row->x + 10, row->y + 6, 1);
	const STextRun* item = d.Text("Start at the playhead");
	CHECK(item != 0);
	if (item) d.Click(item->x + 4, item->y + 6);
	CHECK(d.p().shots[0].t_in == at);
}

// Finding 10: L without a range loops the whole take.
static void loop_whole_take()
{
	SDrive d;
	SEdState& s = d.s();
	d.Key("kL"); CHECK(s.play.loop && s.play.loop_range == -1);
	d.Cmd(CMD_SEEK, 0, d.m.info.length_us - 50 * kMs); while (d.m.Busy(0)) {}
	d.Key("kSPACE"); d.Frames(10);
	CHECK(s.play.playing && s.play.t_us < kSecond);
	d.Key("kSPACE");
	d.Key("kSPACE", false, true);
	d.Cmd(CMD_SEEK, 0, 30 * kMs);
	d.Frames(10);
	CHECK(s.play.playing && s.play.t_us > d.m.info.length_us - kSecond);
}

// Findings 14, 15, 16, 17 and nits 19, 20: pages and panels.
static void pages_and_panels()
{
	// The check report scrolls, a line with a time seeks there.
	SDrive d;
	std::string text;
	for (int i = 0; i < 30; ++i) { char line[64]; snprintf(line, sizeof(line), "Listed      %d   line number %d\n", i, i); text += line; }
	text += "Findings    1   X6 position step of 41.3 m at 00:02:11.2\n";
	d.m.check_text = text;
	d.Key("kF6"); d.Frames(6);
	CHECK(FindTextContaining(d.log, "line number 0") != 0 && FindTextContaining(d.log, "at 00:02:11.2") == 0);
	const STextRun* first = FindTextContaining(d.log, "line number 0");
	if (first) { d.Move(first->x, first->y + 4); for (int i = 0; i < 40; ++i) { d.Blank(); d.in.ui.wheel = -1; d.Go(); } }
	d.Frame();
	const STextRun* finding = FindTextContaining(d.log, "at 00:02:11.2");
	CHECK(finding != 0);
	if (finding) d.Click(finding->x + 4, finding->y + 6);
	CHECK(d.s().play.t_us == 131200 * kMs && d.s().dialog == eDialogNone);
	// The check text is cut to the buffer even when the model leaves no zero.
	d.m.check_text = std::string(20000, 'a');
	d.Key("kF6"); d.Frames(6);
	CHECK(!d.sh.Ctx().checking && d.sh.Ctx().check_text.size() < 8192);
	d.Key("kESCAPE");
	// Look-at offsets of a key; the speed key's hint is whole at 720.
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1);
	d.sh.Ctx().pick.kind = ePickActor; d.sh.Ctx().pick_valid = true; d.Cmd(CMD_LOOK_TARGET);
	d.Frame(); d.Frame();
	CHECK(FindTextIn(d.log, "offset x", d.sh.Rects().inspector) != 0 && FindTextIn(d.log, "offset z", d.sh.Rects().inspector) != 0);
	CHECK(d.Cmd(CMD_KEY_FIELD, srmd::ed::eFieldLookY, 0, 0.5f) && d.p().shots[0].path.key[1].look_offset[1] == 0.5f);
	d.Key("kY");
	d.Blank(); d.in.width = 1280; d.in.height = 720; d.Go();
	d.Blank(); d.in.width = 1280; d.in.height = 720; d.Go();
	int whole = 0;
	for (size_t i = 0; i < d.log.texts.size(); ++i)
		if ((d.log.texts[i].text == "0.05 to 8: film time" || d.log.texts[i].text == "follows the speed keys") && TextUnclipped(d.log.texts[i])) ++whole;
	CHECK(whole == 2);
	// Tab stays inside a modal page.
	SDrive e;
	Ranges(e, 1);
	e.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);                    // the inspector's name field lies behind the page
	e.Key("kF5"); e.Frame();
	const STextRun* w = e.LastText("W");
	CHECK(w != 0);
	if (!w) return;
	e.Click(w->x + 20, w->y + 4);
	CHECK(e.s().focus_field != 0);
	std::set<unsigned> seen;
	for (int i = 0; i < 12; ++i) { e.UiKey(eKeyTab); e.Frame(); CHECK(e.s().focus_field != 0); seen.insert(e.s().focus_field); }
	CHECK(seen.size() >= 2);
}

// ---------------------------------------------------------------------------------------------
// Review round 2: each block names its finding
// ---------------------------------------------------------------------------------------------

static bool FileIs(SDrive& d, const char* name, const char* text)
{
	const auto f = d.m.files.find(std::make_pair((int)eFolderCampaths, std::string(name)));
	return f != d.m.files.end() && f->second == text;
}

// Finding 1: the path file dialogs submit only by their button or Enter; Save over an existing file asks first.
static void path_dialogs()
{
	SDrive d;
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	CHECK(d.Cmd(CMD_PATH_SAVE, 0, 0, 0, "alpha") && d.Cmd(CMD_PATH_SAVE, 0, 0, 0, "beta"));
	d.m.files[std::make_pair((int)eFolderCampaths, std::string("keepme"))] = "orig";
	// Save: the field focused, then Cancel. Nothing is written.
	d.sh.Panels().path_name = "keepme";
	d.s().dialog = eDialogPathSave;
	d.Frame(); d.Frame();
	const STextRun* field = d.LastText("keepme");
	CHECK(field != 0);
	if (!field) return;
	d.Click(field->x + 4, field->y + 6);
	CHECK(d.s().focus_field != 0);
	const STextRun* cancel = d.LastText("Cancel");
	CHECK(cancel != 0);
	if (cancel) d.Click(cancel->x + 4, cancel->y + 6);
	d.Frame();
	CHECK(FileIs(d, "keepme", "orig") && d.s().dialog == eDialogNone);
	// Save over an existing name asks; "Keep it" writes nothing, "Overwrite" writes.
	d.sh.Panels().path_name = "keepme";
	d.s().dialog = eDialogPathSave;
	d.Frame(); d.Frame();
	const STextRun* save = d.LastText("Save");
	CHECK(save != 0);
	if (save) d.Click(save->x + 4, save->y + 6);
	d.Frame();
	CHECK(FileIs(d, "keepme", "orig") && d.s().dialog == eDialogPathSave && FindTextContaining(d.log, "overwrite") != 0);
	const STextRun* keep = d.LastText("Keep it");
	CHECK(keep != 0);
	if (keep) d.Click(keep->x + 4, keep->y + 6);
	d.Frame();
	CHECK(FileIs(d, "keepme", "orig") && d.s().dialog == eDialogPathSave && FindTextContaining(d.log, "overwrite") == 0);
	save = d.LastText("Save");
	if (save) d.Click(save->x + 4, save->y + 6);
	d.Frame();
	const STextRun* over = d.LastText("Overwrite");
	CHECK(over != 0);
	if (over) d.Click(over->x + 4, over->y + 6);
	d.Frame();
	CHECK(!FileIs(d, "keepme", "orig") && d.s().dialog == eDialogNone);
	// Enter in the field with a new name saves; with an existing name it asks.
	d.sh.Panels().path_name = "";
	d.s().dialog = eDialogPathSave;
	d.Frame(); d.Frame();
	const STextRun* empty = d.LastText("name");
	CHECK(empty != 0);
	if (!empty) return;
	d.Click(empty->x + 4, empty->y + 6);
	d.Type("fresh");
	d.UiKey(eKeyEnter);
	d.Frame();
	CHECK(d.m.files.count(std::make_pair((int)eFolderCampaths, std::string("fresh"))) == 1 && d.s().dialog == eDialogNone);
	d.m.files[std::make_pair((int)eFolderCampaths, std::string("fresh"))] = "orig";
	d.sh.Panels().path_name = "fresh";
	d.s().dialog = eDialogPathSave;
	d.Frame(); d.Frame();
	field = d.LastText("fresh");
	if (field) d.Click(field->x + 4, field->y + 6);
	d.UiKey(eKeyEnter);
	d.Frame();
	CHECK(FileIs(d, "fresh", "orig") && d.s().dialog == eDialogPathSave && FindTextContaining(d.log, "overwrite") != 0);
	d.Key("kESCAPE"); d.Frame();
	CHECK(d.s().dialog == eDialogNone && FileIs(d, "fresh", "orig"));
	// Load: typing, then a click on a row chooses the row and loads nothing.
	const size_t shots = d.p().shots.size();
	d.sh.Panels().path_name = "";
	d.s().dialog = eDialogPathLoad;
	d.Frame(); d.Frame();
	empty = d.LastText("name");
	CHECK(empty != 0);
	if (!empty) return;
	d.Click(empty->x + 4, empty->y + 6);
	d.Type("alpha");
	const STextRun* beta = d.LastText("beta");
	CHECK(beta != 0);
	if (beta) d.Click(beta->x + 4, beta->y + 6);
	d.Frame();
	CHECK(d.p().shots.size() == shots && d.s().dialog == eDialogPathLoad && d.sh.Panels().path_name == "beta");
	// Enter, the field not focused, loads the chosen row.
	d.UiKey(eKeyEnter);
	d.Frame();
	CHECK(d.p().shots.size() == shots + 1 && d.s().dialog == eDialogNone);
}

// Finding 2: nothing of the editor goes into the world lists while a render job runs.
static void render_hides_world()
{
	SDrive d;
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	d.Cmd(CMD_RANGE_IN, -1, 100 * kSecond);
	d.Cmd(CMD_SHOT_SELECT, 0);
	d.Cmd(CMD_SEEK, 0, 101 * kSecond);
	SEdState& s = d.s();
	s.view.active = eViewFree;
	s.view.free_pos[0] = 4; s.view.free_pos[1] = 12; s.view.free_pos[2] = -26; s.view.free_yaw = 0; s.view.free_pitch = 25; s.view.free_roll = 0; s.view.free_fov = 90;
	d.Frame(); d.Frame();
	CHECK(d.out.world_depth->VertexCount() > 0);
	CHECK(FindTextIn(d.log, "2", d.sh.Rects().world) != 0);
	CHECK(d.Cmd(CMD_RENDER_START, 0) && d.m.job.running);
	d.Frame(); d.Frame();
	CHECK(d.out.world_depth->VertexCount() == 0 && d.out.world_top->VertexCount() == 0);
	CHECK(FindTextIn(d.log, "2", d.sh.Rects().world) == 0);
	d.m.job.running = false;
	d.Frame(); d.Frame();
	CHECK(d.out.world_depth->VertexCount() > 0);
}

// A held picture: the world stands at the end of the level before it, so the camera of every view and the paths do too.
static void held_picture()
{
	SDrive d;
	ThreeKeys(d);
	d.m.held_from = 812 * kSecond; d.m.held_to = 820 * kSecond;
	static const char* const view[4] = { "k2", "k3", "k4", "k5" };
	for (int i = 0; i < 4; ++i)
	{
		d.Cmd(CMD_SEEK, 0, d.m.held_from - 1); d.Key(view[i]); d.Frame();
		const SEdCamOut level = d.out.camera;
		const size_t vertices = d.out.world_depth->VertexCount();
		d.Cmd(CMD_SEEK, 0, 815 * kSecond); d.Frame();
		CHECK(d.s().play.t_us == 815 * kSecond && level.pose.mask != 0);
		CHECK(d.out.camera.pose.mask == level.pose.mask && !memcmp(d.out.camera.pose.pos, level.pose.pos, sizeof(level.pose.pos)));
		CHECK(d.out.world_depth->VertexCount() == vertices && (i == 0 || vertices > 0));         // the follow view looks past the path
	}
	// A new path set with T on the held picture stands there, and in its level.
	d.Key("k1"); d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone); d.Key("kT");
	CHECK(d.p().shots.size() == 2);
	std::vector<SEdShotShown> shown;
	for (int i = 0; i < 2; ++i)
	{
		EdShotsShown(d.p(), d.s().sel, d.m, i ? d.m.held_from - 1 : d.s().play.t_us, shown);
		CHECK(shown.size() == 2 && shown[0] && shown[1]);
	}
}

// srm_demos_shotpath_limit: the numbers on the screen are those of the points nearest to the playhead, and a changed limit
// acts on the next frame.
static void point_limit()
{
	SDrive d;
	ThreeKeys(d);
	SCamShot& shot = d.p().shots[0];
	const SCamKey first = shot.path.key[0];
	shot.path.key.clear();
	for (int k = 0; k < 12; ++k)
	{
		SCamKey key = first;
		key.t_us = k * kSecond; key.pos[0] = -11.f + 2.f * (float)k; key.pos[1] = 1; key.pos[2] = 6;
		shot.path.key.push_back(key);
	}
	shot.t_in = shot.t_first = 100 * kSecond; shot.t_out = 111 * kSecond;
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	const auto numbers = [&d](int64_t t_us)
	{
		d.Cmd(CMD_SEEK, 0, t_us); d.Frame(); d.Frame();
		std::string out;
		for (int k = 1; k <= 12; ++k)
		{
			char n[8];
			sprintf_s(n, "%d", k);
			if (FindTextIn(d.log, n, d.sh.Rects().world)) out += std::string(n) + " ";
		}
		return out;
	};
	const std::string all = "1 2 3 4 5 6 7 8 9 10 11 12 ";
	CHECK(numbers(105500000) == all);
	d.m.point_limit = 8;
	d.Frame();
	CHECK(!FindTextIn(d.log, "1", d.sh.Rects().world) && FindTextIn(d.log, "3", d.sh.Rects().world));
	CHECK(numbers(105500000) == "3 4 5 6 7 8 9 10 ");
	CHECK(numbers(100 * kSecond) == "1 2 3 4 5 6 7 8 ");
	CHECK(numbers(111 * kSecond) == "5 6 7 8 9 10 11 12 ");
	d.m.point_limit = 2;
	d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 10);
	CHECK(numbers(105500000) == "6 7 11 ");                            // a selected point stays
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	d.m.point_limit = 0;
	CHECK(numbers(111 * kSecond) == all);
}

// Finding 3: range names are unique; what the dialog changed follows a rename and goes with a delete.
static void range_names()
{
	SDrive d;
	Ranges(d, 2);
	SEdRunCtx& ctx = d.sh.Ctx();
	SEdRenderCustom custom = {};
	char preset[32];
	EdRenderParamsFor(d.p(), 0, ctx, custom.r, preset);
	strcpy(custom.range, "r1");
	custom.r.width = 3840; custom.r.height = 2160;
	ctx.render_custom.push_back(custom);
	SEdRenderParams r;
	char n[32];
	// A second range of the same name is refused.
	d.Cmd(CMD_SELECT, 1, 0, (float)eSelRange);
	CHECK(!d.Cmd(CMD_KEY_FIELD, eFieldName, 0, 0, "r1") && !strcmp(d.p().ranges[1].name, "r2"));
	// A rename takes the changes along.
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldName, 0, 0, "wide") && !strcmp(d.p().ranges[0].name, "wide"));
	EdRenderParamsFor(d.p(), 0, ctx, r, n);
	CHECK(r.width == 3840 && !strcmp(n, "custom"));
	// A delete drops them: a new range of the old name does not inherit them.
	CHECK(d.Cmd(CMD_DELETE) && d.p().ranges.size() == 1);
	CHECK(ctx.render_custom.empty());
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldName, 0, 0, "wide"));
	EdRenderParamsFor(d.p(), 0, ctx, r, n);
	CHECK(r.width == 1920 && strcmp(n, "custom"));
}

// Finding 4: "Render all" goes by name; a range deleted meanwhile does not make it skip another.
static void render_all_by_name()
{
	SDrive d;
	Ranges(d, 3);
	d.m.log.clear();
	CHECK(d.Cmd(CMD_RENDER_START, -1) && d.Logged("StartRender 0 "));
	d.Frame();
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	CHECK(d.Cmd(CMD_DELETE) && d.p().ranges.size() == 2 && !strcmp(d.p().ranges[0].name, "r2"));
	d.m.log.clear();
	d.m.job.running = false; d.m.job.frame = d.m.job.frames;
	d.Frame();
	CHECK(d.Logged("StartRender 0 ") && !d.Logged("StartRender 1 "));      // r2, now the first
	d.m.log.clear();
	d.m.job.running = false; d.m.job.frame = d.m.job.frames;
	d.Frame();
	CHECK(d.Logged("StartRender 1 "));                                      // then r3
	d.m.job.running = false;
	d.Frame();
	CHECK(d.sh.Ctx().render_next.empty());
	// A queued range deleted meanwhile is told and skipped; the one after it renders.
	SDrive e;
	Ranges(e, 3);
	CHECK(e.Cmd(CMD_RENDER_START, -1));
	e.Frame();
	e.Cmd(CMD_SELECT, 1, 0, (float)eSelRange);
	CHECK(e.Cmd(CMD_DELETE) && !strcmp(e.p().ranges[1].name, "r3"));
	e.m.log.clear();
	e.m.job.running = false; e.m.job.frame = e.m.job.frames;
	e.Frame(); e.Frame();
	CHECK(e.Logged("StartRender 1 ") && !e.Logged("StartRender 0 "));
	int told = 0;
	for (size_t i = 0; i < e.sh.Toasts().size(); ++i) if (e.sh.Toasts()[i].text.find("r2 is no longer there") != std::string::npos) ++told;
	CHECK(told == 1);
	e.m.job.running = false;
}

// Finding 5: a range outside the take is not rendered; Open tells what lies outside.
static void ranges_outside_take()
{
	SDrive d;
	Ranges(d, 1);
	const int64_t length = d.m.info.length_us;
	SEdRange far = d.p().ranges[0];
	strcpy(far.name, "far");
	far.t_in = length - kSecond; far.t_out = length + 5 * kSecond;
	d.p().ranges.push_back(far);
	d.m.log.clear();
	const size_t toasts = d.sh.Ctx().messages.size();
	CHECK(!d.Cmd(CMD_RENDER_START, 1) && !d.Logged("StartRender") && d.sh.Ctx().messages.size() == toasts + 1);
	CHECK(!d.Cmd(CMD_RENDER_START, -1) && !d.Logged("StartRender"));
	CHECK(d.Cmd(CMD_RENDER_START, 0) && d.Logged("StartRender 0 "));
	d.m.job.running = false;
	// The same project opened anew: one toast counts what lies outside.
	srmui::SCamShot shot = {};
	strcpy(shot.name, "late"); shot.kind = srmui::eShotThird; shot.t_in = length - kSecond; shot.t_out = length + kSecond;
	shot.view = EdThirdView(); shot.path = srmui::CamDefaultPath();
	d.p().shots.push_back(shot);
	std::string text;
	CHECK(EdProjectWrite(d.p(), text));
	d.m.files[std::make_pair((int)eFolderProjects, std::string(d.sh.Ctx().project_name))] = text;
	d.sh.Close();
	d.sh.Open(d.m); d.Frame();
	int told = 0;
	for (size_t i = 0; i < d.sh.Toasts().size(); ++i) if (d.sh.Toasts()[i].text.find("1 shot and 1 range lie outside the take") != std::string::npos) ++told;
	CHECK(told == 1);
	// The recovery copy is told the same way.
	d.m.files[std::make_pair((int)eFolderRecovery, std::string(d.sh.Ctx().project_name))] = text;
	d.sh.Ctx().recovery = true;
	const size_t before = d.sh.Ctx().messages.size();
	CHECK(d.Cmd(CMD_MENU, eMenuRecovery));
	int copies = 0;
	for (size_t i = before; i < d.sh.Ctx().messages.size(); ++i) if (d.sh.Ctx().messages[i].text.find("lie outside the take") != std::string::npos) ++copies;
	CHECK(copies == 1);
}

// Finding 6: the render dialog at 1280x720.
static void Frame720(SDrive& d) { d.Blank(); d.in.width = 1280; d.in.height = 720; d.Go(); }

static void render_dialog_720()
{
	SDrive d;
	Ranges(d, 2);
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	d.Key("kF5"); d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	Frame720(d); Frame720(d);
	SEdRenderParams scratch;
	for (int i = 0; ; ++i)
	{
		const char* name = EdPresetBuiltIn(i, scratch);
		if (!name) break;
		const STextRun* chip = d.LastText(name);
		CHECK(chip != 0 && TextUnclipped(*chip));
	}
	const STextRun* custom = d.LastText("custom");
	CHECK(custom != 0 && TextUnclipped(*custom));
	// Every chip of the preset rows can be chosen at 720.
	const STextRun* seq = d.LastText("image_sequence");
	CHECK(seq != 0);
	// All ranges: no values of a preset that may hold for none of them.
	d.sh.Panels().render_range = -1;
	Frame720(d); Frame720(d);
	CHECK(FindTextContaining(d.log, "each range: its own preset") != 0);
	CHECK(d.LastText("1920") == 0 && d.LastText("1080") == 0);
}

// Nits 7, 8, 9: the wheel over a number is one undo step; a one-key path has no duration; Enter plays from the first key.
static void small_nits()
{
	{
		SDrive d;
		ThreeKeys(d);
		d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1);
		d.Frame(); d.Frame();
		const STextRun* caption = FindTextIn(d.log, "x", d.sh.Rects().inspector);
		CHECK(caption != 0);
		if (caption)
		{
			const float fx = caption->x + 30, fy = caption->y + caption->h + 14;
			d.Move(fx, fy);
			const size_t steps = d.sh.Undo().UndoCount();
			const float was = d.p().shots[0].path.key[1].pos[0];
			for (int i = 0; i < 10; ++i) { d.Blank(); d.in.ui.wheel = 1; d.Go(); }
			CHECK(d.p().shots[0].path.key[1].pos[0] > was + 0.009f && d.sh.Undo().UndoCount() == steps + 1);
			d.time += 1; d.Frame();
			for (int i = 0; i < 3; ++i) { d.Blank(); d.in.ui.wheel = 1; d.Go(); }
			CHECK(d.sh.Undo().UndoCount() == steps + 2);
		}
	}
	{
		SDrive d;
		d.Key("k1");
		d.Key("kT");
		d.Cmd(CMD_SHOT_SELECT, 0);
		CHECK(d.p().shots.size() == 1 && d.p().shots[0].path.key.size() == 1);
		d.Frame(); d.Frame();
		const STextRun* caption = FindTextIn(d.log, "duration, s", d.sh.Rects().inspector);
		CHECK(caption != 0);
		if (caption)
		{
			const float fx = caption->x + 30, fy = caption->y + caption->h + 14;
			d.Click(fx, fy);
			CHECK(d.s().focus_field == 0);
		}
	}
	{
		SDrive d;
		ThreeKeys(d);
		d.Cmd(CMD_SHOT_SELECT, 0);
		const int64_t first = EdKeyTime(d.p(), 0, 0);
		CHECK(d.Cmd(CMD_KEY_FIELD, eFieldShotIn, first - 3 * kSecond) && d.p().shots[0].t_in == first - 3 * kSecond);
		CHECK(d.Cmd(CMD_SHOT_PLAY) && d.s().play.t_us == first);
	}
}

// Review close-2026-12-15, C1: with more path files than the dialog lists, Save over one still asks; the load list says
// that it does not show them all.
static void path_dialog_many_files()
{
	SDrive d;
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	char name[16];
	for (int i = 0; i < 300; ++i)
	{
		snprintf(name, sizeof(name), "p%03d", i);
		d.m.files[std::make_pair((int)eFolderCampaths, std::string(name))] = "orig";
	}
	d.sh.Panels().path_name = "p299";
	d.s().dialog = eDialogPathSave;
	d.Frame(); d.Frame();
	const STextRun* save = d.LastText("Save");
	CHECK(save != 0);
	if (save) d.Click(save->x + 4, save->y + 6);
	d.Frame();
	CHECK(FileIs(d, "p299", "orig") && d.s().dialog == eDialogPathSave && FindTextContaining(d.log, "overwrite") != 0);
	d.Key("kESCAPE"); d.Frame();
	// A name that is not there saves at once.
	d.sh.Panels().path_name = "p300";
	d.s().dialog = eDialogPathSave;
	d.Frame(); d.Frame();
	save = d.LastText("Save");
	if (save) d.Click(save->x + 4, save->y + 6);
	d.Frame();
	CHECK(d.m.files.count(std::make_pair((int)eFolderCampaths, std::string("p300"))) == 1 && d.s().dialog == eDialogNone);
	// Load: the first files and a line that there are more.
	d.sh.Panels().path_name = "";
	d.s().dialog = eDialogPathLoad;
	d.Frame(); d.Frame();
	CHECK(FindTextContaining(d.log, "256 files listed; there may be more") != 0);
	d.Key("kESCAPE"); d.Frame();
}

// C2: a double click on Save does not answer the question it raises.
static void path_dialog_double_save()
{
	SDrive d;
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	d.m.files[std::make_pair((int)eFolderCampaths, std::string("keepme"))] = "orig";
	d.sh.Panels().path_name = "keepme";
	d.s().dialog = eDialogPathSave;
	d.Frame(); d.Frame();
	const STextRun* save = d.LastText("Save");
	CHECK(save != 0);
	if (!save) return;
	const float sx = save->x + 4, sy = save->y + 6;
	d.Click(sx, sy);
	CHECK(FindTextContaining(d.log, "overwrite") != 0);
	d.Click(sx, sy);
	d.Frame();
	CHECK(FileIs(d, "keepme", "orig"));
	// Overwrite stands where Cancel stood.
	save = d.LastText("Save");
	if (save) d.Click(save->x + 4, save->y + 6);
	d.Frame();
	const STextRun* over = d.LastText("Overwrite");
	CHECK(over != 0 && over->x > sx + 40);
	if (over) d.Click(over->x + 4, over->y + 6);
	d.Frame();
	CHECK(!FileIs(d, "keepme", "orig") && d.s().dialog == eDialogNone);
}

// C4: undo and redo take nothing of the dialog's changes to a name no range carries.
static void range_custom_undo()
{
	SDrive d;
	Ranges(d, 2);
	SEdRunCtx& ctx = d.sh.Ctx();
	SEdRenderCustom custom = {};
	char preset[32];
	EdRenderParamsFor(d.p(), 0, ctx, custom.r, preset);
	strcpy(custom.range, "r1");
	custom.r.width = 3840; custom.r.height = 2160;
	ctx.render_custom.push_back(custom);
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldName, 0, 0, "wide"));
	CHECK(d.Cmd(CMD_UNDO) && !strcmp(d.p().ranges[0].name, "r1"));
	CHECK(ctx.render_custom.empty());
	SEdRenderParams r;
	char n[32];
	EdRenderParamsFor(d.p(), 0, ctx, r, n);
	CHECK(r.width == 1920 && strcmp(n, "custom"));
	d.Cmd(CMD_SELECT, 1, 0, (float)eSelRange);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldName, 0, 0, "wide"));
	EdRenderParamsFor(d.p(), 1, ctx, r, n);
	CHECK(r.width == 1920 && strcmp(n, "custom"));
	// A queued name that undo took away is dropped too.
	ctx.render_next.push_back("wide");
	ctx.render_next.push_back("r1");
	CHECK(d.Cmd(CMD_UNDO) && !strcmp(d.p().ranges[1].name, "r2"));
	CHECK(ctx.render_next.size() == 1 && ctx.render_next[0] == "r1");
	ctx.render_next.clear();
}

// R2-C1: a queued range that undo takes out of "Render all" is told, as the shell's loop tells a deleted one.
static void render_all_undo_told()
{
	SDrive d;
	Ranges(d, 3);
	CHECK(d.Cmd(CMD_RENDER_START, -1) && d.Logged("StartRender 0 "));
	d.Frame();
	d.Cmd(CMD_SELECT, 1, 0, (float)eSelRange);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldName, 0, 0, "wide"));
	CHECK(d.sh.Ctx().render_next.size() == 2 && d.sh.Ctx().render_next[0] == "wide");
	CHECK(d.Cmd(CMD_UNDO) && !strcmp(d.p().ranges[1].name, "r2"));
	d.m.log.clear();
	d.m.job.running = false; d.m.job.frame = d.m.job.frames;
	d.Frame(); d.Frame();
	CHECK(d.Logged("StartRender 2 ") && !d.Logged("StartRender 1 "));
	int told = 0;
	for (size_t i = 0; i < d.sh.Toasts().size(); ++i) if (d.sh.Toasts()[i].text.find("The range wide is no longer there: not rendered") != std::string::npos) ++told;
	CHECK(told == 1);
	d.m.job.running = false;
}

// C5: a queued range whose start the model refuses is told, and the rest of "Render all" goes on.
static void render_all_refused()
{
	SDrive d;
	Ranges(d, 3);
	d.m.refuse_range = 1;
	d.m.log.clear();
	CHECK(d.Cmd(CMD_RENDER_START, -1) && d.Logged("StartRender 0 "));
	d.Frame();
	d.m.log.clear();
	d.m.job.running = false; d.m.job.frame = d.m.job.frames;
	d.Frame(); d.Frame();
	CHECK(d.Logged("StartRender 1 ") && d.Logged("StartRender 2 ") && d.m.job.running);
	CHECK(d.sh.Ctx().render_next.empty());
	int told = 0;
	for (size_t i = 0; i < d.sh.Toasts().size(); ++i) if (d.sh.Toasts()[i].text.find("the encoder cannot start") != std::string::npos) ++told;
	CHECK(told == 1);
	d.m.job.running = false;
	// The first range refused: told at once, and the next one starts in its place.
	SDrive e;
	Ranges(e, 2);
	e.m.refuse_range = 0;
	e.m.log.clear();
	const size_t said = e.sh.Ctx().messages.size();
	CHECK(e.Cmd(CMD_RENDER_START, -1) && e.Logged("StartRender 0 ") && e.Logged("StartRender 1 ") && e.m.job.running);
	CHECK(e.sh.Ctx().messages.size() == said + 1 && e.sh.Ctx().messages.back().text.find("r1 was not rendered: the encoder cannot start") != std::string::npos);
	CHECK(e.sh.Ctx().render_next.empty());
	e.m.job.running = false;
	// One range alone, refused: told, and the command did nothing.
	CHECK(!e.Cmd(CMD_RENDER_START, 0) && e.sh.Ctx().messages.size() == said + 2);
}

// R2-C2: a job closes picking only. A key selected before the job stays open to the keys and to Alt, as before the
// job: Alt + drag rolls it and leaves the path view as it is. And in the frame in which one job of "Render all" has
// ended and the next has not begun, nothing that the last frame did not draw can be picked.
static void render_keys_during_job()
{
	SDrive d;
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	d.Cmd(CMD_RANGE_IN, -1, 100 * kSecond);
	d.Cmd(CMD_SEEK, 0, 102 * kSecond); d.Frame();
	d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1);
	d.Key("k5");
	SEdState& s = d.s();
	CHECK(EdKeyEditsAngles(s, d.p()));
	CHECK(d.Cmd(CMD_RENDER_START, 0) && d.m.job.running);
	d.Frame();
	const float before = d.p().shots[0].path.key[1].roll;
	d.Button(800, 400, 0, true, true, false, true);
	d.Button(780, 400, 0, true, false, false, true);
	d.Button(780, 400, 0, false, false, true, true);
	CHECK(close_to(d.p().shots[0].path.key[1].roll, before - 2, 1e-3f));
	CHECK(s.view.active == eViewPath);
	d.m.job.running = false;
	// The frame between two jobs.
	SDrive e;
	ThreeKeys(e);
	e.Cmd(CMD_SHOT_SELECT, 0);
	e.Cmd(CMD_RANGE_IN, -1, 100 * kSecond);
	e.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	e.Cmd(CMD_SEEK, 0, 130 * kSecond);
	e.Cmd(CMD_RANGE_IN, -1, 130 * kSecond);
	CHECK(e.p().ranges.size() == 2);
	e.Cmd(CMD_SEEK, 0, 101 * kSecond);
	SEdState& t = e.s();
	t.view.active = eViewFree;
	t.view.free_pos[0] = 4; t.view.free_pos[1] = 12; t.view.free_pos[2] = -26; t.view.free_yaw = 0; t.view.free_pitch = 25; t.view.free_roll = 0; t.view.free_fov = 90;
	e.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	e.Frame(); e.Frame();
	float kx, ky;
	CHECK(e.KeyPlace(0, 2, kx, ky));
	CHECK(e.Cmd(CMD_RENDER_START, -1) && e.m.job.running);
	e.Move(kx, ky);
	e.m.log.clear();
	e.m.job.running = false; e.m.job.frame = e.m.job.frames;
	e.Button(kx, ky, 0, true, true, false);
	e.Button(kx, ky, 0, false, false, true);
	CHECK(e.Logged("StartRender 1 ") && e.m.job.running);
	CHECK(t.sel.kind == eSelNone);
	// After the last job the same click selects.
	e.m.job.running = false;
	e.Frame(); e.Frame();
	e.Click(kx, ky);
	CHECK(t.sel.kind == eSelKeys && t.sel.keys.size() == 1 && t.sel.keys[0] == 2);
}

// C6: while a job runs the handles are not drawn and take no click.
static void render_world_inert()
{
	SDrive d;
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	d.Cmd(CMD_RANGE_IN, -1, 100 * kSecond);
	d.Cmd(CMD_SEEK, 0, 101 * kSecond);
	SEdState& s = d.s();
	s.view.active = eViewFree;
	s.view.free_pos[0] = 4; s.view.free_pos[1] = 12; s.view.free_pos[2] = -26; s.view.free_yaw = 0; s.view.free_pitch = 25; s.view.free_roll = 0; s.view.free_fov = 90;
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	d.Frame(); d.Frame();
	float kx, ky;
	CHECK(d.KeyPlace(0, 2, kx, ky));
	CHECK(d.Cmd(CMD_RENDER_START, 0) && d.m.job.running);
	d.Frame(); d.Frame();
	d.Click(kx, ky);
	CHECK(s.sel.kind == eSelNone);
	d.Key("kDELETE");
	CHECK(d.p().shots.size() == 1 && d.p().shots[0].path.key.size() == 3);
	// After the job the same click selects again.
	d.m.job.running = false;
	d.Frame(); d.Frame();
	d.Click(kx, ky);
	CHECK(s.sel.kind == eSelKeys && s.sel.keys.size() == 1 && s.sel.keys[0] == 2);
}

// C7: at 1280x720 the load dialog shows its modes whole.
static void path_load_720()
{
	SDrive d;
	d.m.files[std::make_pair((int)eFolderCampaths, std::string("alpha"))] = "x";
	d.sh.Panels().path_name = "";
	d.s().dialog = eDialogPathLoad;
	Frame720(d); Frame720(d);
	const STextRun* in_place = d.LastText("In place");
	const STextRun* actor = d.LastText("Relative to the actor");
	CHECK(in_place != 0 && TextUnclipped(*in_place));
	CHECK(actor != 0 && TextUnclipped(*actor));
}

static void ClickRun(SDrive& d, const STextRun* r) { CHECK(r != 0); if (r) d.Click(r->x + 4, r->y + 6); }

// A path of another level: only "Relative to the actor" is offered, and Load loads it (playtest w9-newuser-r1, F3).
static void path_load_other_level()
{
	SDrive d;
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	CHECK(d.Cmd(CMD_PATH_SAVE, 0, 0, 0, "fly"));
	d.sh.Panels().path_name = "";
	d.s().dialog = eDialogPathLoad;
	d.Frame(); d.Frame();
	CHECK(d.LastText("In place") != 0);
	ClickRun(d, d.LastText("fly")); d.Frame();
	CHECK(d.LastText("In place") != 0);                       // its own level
	d.s().dialog = eDialogNone; d.Frame();
	d.Cmd(CMD_SEEK, 0, 1000 * kSecond); while (d.m.Busy(0)) {} d.Frame();
	d.sh.Panels().path_name = "";
	d.s().dialog = eDialogPathLoad;
	d.Frame(); d.Frame();
	CHECK(d.LastText("In place") != 0);                       // nothing is selected
	const size_t shots = d.p().shots.size();
	ClickRun(d, d.LastText("fly")); d.Frame();
	CHECK(d.LastText("In place") == 0);
	CHECK(d.LastText("Relative to the actor") != 0);
	CHECK(d.LastText("Made on l01_escape") != 0);
	const STextRun* load = d.LastText("Load");
	CHECK(load != 0);
	if (load) d.Click(load->x + 4, load->y + 6);
	d.Frame();
	CHECK(d.s().dialog == eDialogNone && d.p().shots.size() == shots + 1);
}

// ---------------------------------------------------------------------------------------------
// P26c: shell round 3 (H.10.8)
// ---------------------------------------------------------------------------------------------
static int Count(const CFakeModel& m, const char* prefix)
{
	int n = 0;
	for (size_t i = 0; i < m.log.size(); ++i) n += !m.log[i].compare(0, strlen(prefix), prefix);
	return n;
}
static void Custom(SDrive& d, int range, void (*change)(SEdRenderParams&))
{
	SEdRenderParams r;
	char preset[32];
	EdRenderParamsFor(d.p(), range, d.sh.Ctx(), r, preset);
	change(r);
	std::vector<SEdRenderCustom>& custom = d.sh.Ctx().render_custom;
	size_t at = 0;
	while (at < custom.size() && strcmp(custom[at].range, d.p().ranges[range].name)) ++at;
	if (at == custom.size()) { custom.push_back(SEdRenderCustom()); strcpy_s(custom[at].range, d.p().ranges[range].name); }
	custom[at].r = r;
}

// IEdModel::RenderCheck: asked when the dialog opens, when a parameter that matters changed, while pending; its lines;
// Start refused while the encoder or the memory says no.
static void render_check()
{
	SDrive d;
	Ranges(d, 2);
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	d.m.log.clear();
	d.Key("kF5"); d.Frames(4);
	CHECK(Count(d.m, "RenderCheck 0 1920x1080 0") == 1 && Count(d.m, "RenderCheck") == 1);
	CHECK(FindTextContaining(d.log, "Media Foundation H.264 encoder") != 0);
	CHECK(FindTextContaining(d.log, "enough: 912 MiB free, largest block 455 MiB, video memory 2870 MiB") != 0);
	// The time is the model's (5 s at 60 fps: 300 frames, 0.02 s each in the fake); the dialog's own guess would be 5 s.
	CHECK(FindTextContaining(d.log, "about 6 s to render") != 0);
	// One sub-frame is shown as "0 (off)" on the motion blur dial.
	CHECK(d.LastText("0 (off)") != 0);
	// A size asks again; the quality does not (it changes neither encoder nor memory).
	Custom(d, 0, [](SEdRenderParams& r) { r.width = 1280; r.height = 720; });
	d.Frames(3);
	CHECK(Count(d.m, "RenderCheck 0 1280x720 0") == 1 && Count(d.m, "RenderCheck") == 2);
	Custom(d, 0, [](SEdRenderParams& r) { r.qp = 30; r.audio_kbps = 128; });
	d.Frames(3);
	CHECK(Count(d.m, "RenderCheck") == 2);
	Custom(d, 0, [](SEdRenderParams& r) { r.width = 1600; }); d.Frame();
	Custom(d, 0, [](SEdRenderParams& r) { r.height = 900; }); d.Frame();
	Custom(d, 0, [](SEdRenderParams& r) { r.output = eOutFfmpeg; }); d.Frame();
	Custom(d, 0, [](SEdRenderParams& r) { r.fps_den = 2; }); d.Frame();
	CHECK(Count(d.m, "RenderCheck 0 1600x720 0") == 1 && Count(d.m, "RenderCheck 0 1600x900 0") == 1 && Count(d.m, "RenderCheck 0 1600x900 1") == 2);
	Custom(d, 0, [](SEdRenderParams& r) { r.width = 1280; r.height = 720; r.output = eOutMp4; r.fps_den = 1; }); d.Frame();
	const int asked = Count(d.m, "RenderCheck");
	Custom(d, 0, [](SEdRenderParams& r) { r.subframes = 4; }); d.Frame();
	Custom(d, 0, [](SEdRenderParams& r) { r.supersample = 2; }); d.Frame();
	Custom(d, 0, [](SEdRenderParams& r) { r.fps_num = 30; }); d.Frame();
	Custom(d, 0, [](SEdRenderParams& r) { r.encoder = eEncoderHardware; }); d.Frame();
	Custom(d, 0, [](SEdRenderParams& r) { r.codec = eCodecHevc; }); d.Frame();
	CHECK(Count(d.m, "RenderCheck") == asked + 5);
	// Pending: "asking", asked again every frame until the answer is there.
	d.m.check_pending = 2;
	Custom(d, 0, [](SEdRenderParams& r) { r.width = 2560; r.height = 1440; });
	d.Frame();                                                        // the shell asks after the panels: the line follows a frame later
	d.Frame();
	CHECK(FindTextContaining(d.log, "asking the encoder...") != 0 && FindTextContaining(d.log, "checking...") != 0);
	d.Frames(3);
	CHECK(Count(d.m, "RenderCheck 0 2560x1440") == 3 && FindTextContaining(d.log, "asking the encoder") == 0);
	// Review C5: the encoder answered, the memory not yet: asked again every frame until the memory is there.
	d.m.check_answer.memory = 0;
	Custom(d, 0, [](SEdRenderParams& r) { r.width = 3200; r.height = 1800; });
	d.Frames(3);
	CHECK(Count(d.m, "RenderCheck 0 3200x1800") == 3 && FindTextContaining(d.log, "checking...") != 0);
	d.m.check_answer.memory = 1;
	d.Frames(3);
	CHECK(Count(d.m, "RenderCheck 0 3200x1800") == 4 && FindTextContaining(d.log, "checking...") == 0);
	// The encoder is not there: said why, and Render does nothing.
	d.m.check_answer.encoder = 2; strcpy_s(d.m.check_answer.message, "no HEVC hardware encoder on this PC");
	Custom(d, 0, [](SEdRenderParams& r) { r.width = 1920; r.height = 1080; r.codec = eCodecHevc; r.encoder = eEncoderHardware; r.subframes = 1; r.supersample = 1; r.fps_num = 60; });
	d.Frames(2);
	CHECK(FindTextContaining(d.log, "not available: no HEVC hardware encoder on this PC") != 0);
	d.m.log.clear();
	ClickRun(d, d.LastText("Render"));
	CHECK(!d.Logged("StartRender"));
	// Pictures need no encoder: asked anew, available, Render starts.
	Custom(d, 0, [](SEdRenderParams& r) { r.output = eOutPng; r.audio = eAudioWav; });
	d.Frames(2);
	CHECK(Count(d.m, "RenderCheck 0 1920x1080 3") == 1 && FindTextContaining(d.log, "image sequence") != 0);
	ClickRun(d, d.LastText("Render"));
	CHECK(d.Logged("StartRender 0 1920x1080"));
	d.m.job.running = false; d.Frame();
	// The memory says no.
	d.m.check_answer.encoder = 1; d.m.check_answer.memory = 2; d.m.check_answer.free_mib = 300; d.m.check_answer.largest_mib = 40;
	strcpy_s(d.m.check_answer.message, "restart the game and open the demo first");
	Custom(d, 0, [](SEdRenderParams& r) { r.output = eOutMp4; r.audio = eAudioAac; r.codec = eCodecH264; r.encoder = eEncoderAuto; r.width = 3840; r.height = 2160; });
	d.Frames(2);
	CHECK(FindTextContaining(d.log, "refused: 300 MiB free, largest block 40 MiB") != 0);
	// Review C4: the reason is not cut in the row: it has the notice box under the summary.
	CHECK(d.Text("Memory: restart the game and open the demo first") != 0);
	d.m.log.clear();
	ClickRun(d, d.LastText("Render"));
	CHECK(!d.Logged("StartRender"));
	// Closed and opened again: asked again.
	d.m.check_answer.memory = 1;
	d.Key("kF5"); d.m.log.clear(); d.Key("kF5"); d.Frame();
	CHECK(Count(d.m, "RenderCheck") == 1);
	// "All ranges": every range is asked; a range that is refused names itself.
	d.sh.Panels().render_range = -1;
	d.m.log.clear();
	d.Frames(2);
	CHECK(Count(d.m, "RenderCheck 1 1920x1080") == 1 && Count(d.m, "RenderCheck 0") == 0);      // range 0 was asked at the open
	CHECK(FindTextContaining(d.log, "available for every range") != 0 && FindTextContaining(d.log, "enough for every range") != 0);
	d.m.check_answer.encoder = 2; strcpy_s(d.m.check_answer.message, "no encoder");
	d.Key("kF5"); d.Key("kF5"); d.sh.Panels().render_range = -1; d.Frames(3);
	CHECK(FindTextContaining(d.log, "r1: not available: no encoder") != 0);
	d.m.check_answer.encoder = 1;
	// No range: the project's parameters, range -1.
	SDrive e;
	e.m.log.clear();
	e.Key("kF5"); e.Frames(2);
	CHECK(Count(e.m, "RenderCheck -1 1920x1080 0") == 1);
}

// Review of the de-stutter branch, finding 1: with motion blur on, the shutter and the jitter have a row of their own
// inside the dialog, also at 1280x720 with every optional row and the notice shown, and nothing runs into the buttons.
static SRect RenderFrame(const SDrive& d, int& layer)
{
	SRect r = { 0, 0, 0, 0 };
	layer = -1;
	for (size_t i = 0; i < d.log.fills.size(); ++i) if (d.log.fills[i].color == 0xF0141820) { r = d.log.fills[i].bounds; layer = d.log.fills[i].layer; }
	return r;
}
// The shape drawn last before a text whose box holds the text: the button or field the text belongs to.
static const SFillRun* UnderText(const SDrawLog& log, const STextRun& t)
{
	const SFillRun* best = 0;
	for (size_t i = 0; i < log.fills.size(); ++i)
		if (log.fills[i].layer < t.layer && BoxInside(t.ink, log.fills[i].bounds) && (!best || log.fills[i].layer > best->layer)) best = &log.fills[i];
	return best;
}
static void Click720(SDrive& d, float px, float py)
{
	d.x = px; d.y = py; d.valid = true;
	Frame720(d);
	d.Blank(); d.in.width = 1280; d.in.height = 720; d.in.ui.down[0] = d.in.ui.pressed[0] = true; d.Go();
	d.Blank(); d.in.width = 1280; d.in.height = 720; d.in.ui.released[0] = true; d.Go();
	Frame720(d);
}
// The three words of the film gamma are whole in every window at every editor scale, with and without the extras.
static void render_gamma_words()
{
	const float scales[5] = { 0.5f, 1.f, 1.5f, 2.f, 3.f };
	const float sizes[2][2] = { { 1280, 720 }, { 1920, 1080 } };
	const bool extras = g_ed_extras;
	for (int e = 0; e < 2; ++e)
		for (int s = 0; s < 2; ++s)
			for (int i = 0; i < 5; ++i)
			{
				g_ed_extras = e != 0;
				// The game builds its letters for the height of the window and the editor scale: so does this.
				const float draw = DrawScale(sizes[s][1], scales[i]);
				static SAtlas atlas;
				MakeFakeAtlas(atlas);
				for (int f = 0; f < eFontCount; ++f)
				{
					SFont& font = atlas.font[f];
					font.size *= draw; font.ascent *= draw; font.descent *= draw; font.line_height *= draw;
					for (int c = 0; c < 256; ++c)
					{
						SGlyph& g = font.glyph[c];
						g.advance *= draw; g.x_offset *= draw; g.y_offset *= draw; g.width *= draw; g.height *= draw;
					}
				}
				SDrive d;
				d.sh.SetAtlas(&atlas);
				Ranges(d, 2);
				d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
				d.Key("kF5"); d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
				for (int f = 0; f < 3; ++f) { d.Blank(); d.in.width = (int)sizes[s][0]; d.in.height = (int)sizes[s][1]; d.in.ui_scale = scales[i]; d.Go(); }
				const char* const words[3] = { "as recorded", "neutral", "as set now" };
				for (int w = 0; w < 3; ++w)
				{
					const STextRun* t = d.LastText(words[w]);
					CHECK(t != 0 && TextUnclipped(*t));
					if (!t || !TextUnclipped(*t)) printf("  gamma word %s: extras %d, %gx%g, scale %g\n", words[w], e, sizes[s][0], sizes[s][1], scales[i]);
				}
			}
	g_ed_extras = extras;
}

static void render_blur_row()
{
	for (int pass = 0; pass < 3; ++pass)              // 1920x1080; 1280x720; 1280x720 with a custom rate and a notice
	{
		SDrive d;
		Ranges(d, 2);
		d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
		d.Key("kF5"); d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
		Custom(d, 0, [](SEdRenderParams& r) { r.subframes = 16; r.shutter_deg = 180; r.jitter = 1; });
		if (pass == 2)
		{
			d.sh.Panels().fps_custom = true;
			d.m.check_answer.memory = 2; d.m.check_answer.free_mib = 300; d.m.check_answer.largest_mib = 40;
			strcpy_s(d.m.check_answer.message, "restart the game and open the demo first");
		}
		for (int i = 0; i < 3; ++i) { if (pass) Frame720(d); else d.Frame(); }
		const float sw = pass ? 1280.f : 1920.f, sh = pass ? 720.f : 1080.f;
		int frame_layer;
		const SRect frame = RenderFrame(d, frame_layer);
		const SRect screen = { 0, 0, sw, sh };
		CHECK(frame_layer >= 0 && Width(frame) > 0 && BoxInside(frame, screen));
		CHECK(d.LastText("Motion blur") != 0 && d.LastText("Shutter") != 0 && d.LastText("Fast motion") != 0);
		const STextRun* blur = d.LastText("Motion blur");
		const STextRun* row = d.LastText("Shutter");
		const STextRun* fast = d.LastText("Fast motion");
		if (blur && row && fast) CHECK(blur->ink.y1 <= row->ink.y0 && row->ink.y1 <= fast->ink.y0);
		const char* parts[3] = { "degrees", "180", "jitter" };
		for (int i = 0; i < 3; ++i)
		{
			const STextRun* t = d.LastText(parts[i]);
			CHECK(t != 0);
			if (!t) continue;
			CHECK(TextInside(*t, frame));
			const SFillRun* box = UnderText(d.log, *t);
			CHECK(box != 0 && box->layer > frame_layer && BoxInside(box->bounds, frame));
			if (row) CHECK(t->ink.y0 < row->ink.y1 && row->ink.y0 < t->ink.y1);     // on the row "Shutter"
		}
		if (pass == 2) CHECK(d.LastText("Custom rate") != 0 && d.Text("Memory: restart the game and open the demo first") != 0);
		// Every text of the dialog is whole and inside it; everything drawn before the buttons lies above them.
		const STextRun* close = d.LastText("Close");
		CHECK(close != 0);
		const SFillRun* close_box = close ? UnderText(d.log, *close) : 0;
		CHECK(close_box != 0 && BoxInside(close_box->bounds, frame));
		int outside = 0, into_buttons = 0;
		for (size_t i = 0; i < d.log.texts.size(); ++i)
		{
			const STextRun& t = d.log.texts[i];
			if (t.layer < frame_layer || t.ink.x1 <= t.ink.x0) continue;
			outside += !TextInside(t, frame);
			if (close_box && t.layer < close_box->layer) into_buttons += t.ink.y1 > close_box->bounds.y0;
		}
		CHECK(outside == 0 && into_buttons == 0);
		// The jitter toggle is in reach: a click turns it off.
		const STextRun* jitter = d.LastText("jitter");
		if (jitter && pass == 1)
		{
			Click720(d, jitter->ink.x0 + 2, (jitter->ink.y0 + jitter->ink.y1) * 0.5f);
			CHECK(!d.sh.Ctx().render_custom.empty() && d.sh.Ctx().render_custom[0].r.jitter == 0);
		}
	}
	// 0 (off): the row is there, drawn disabled, and the dialog keeps its height.
	SDrive d;
	Ranges(d, 2);
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	d.Key("kF5"); d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	Custom(d, 0, [](SEdRenderParams& r) { r.subframes = 16; });
	Frame720(d); Frame720(d);
	int layer;
	const SRect on = RenderFrame(d, layer);
	Custom(d, 0, [](SEdRenderParams& r) { r.subframes = 1; r.jitter = 1; });
	Frame720(d); Frame720(d);
	const SRect off = RenderFrame(d, layer);
	// (The test font cuts "0 (off)" at 720, the game's does not: render_check looks for it at 1080.)
	CHECK(d.LastText("Shutter") != 0 && d.LastText("degrees") != 0);
	CHECK(Height(on) == Height(off) && Width(on) == Width(off));
	const STextRun* jitter = d.LastText("jitter");
	CHECK(jitter != 0);
	if (jitter) Click720(d, jitter->ink.x0 + 2, (jitter->ink.y0 + jitter->ink.y1) * 0.5f);
	CHECK(d.sh.Ctx().render_custom[0].r.jitter == 1);
}

// Review C2 (H.8): the load list shows level and key count of each path file, read once when the dialog opens; a path
// of another level than the one at the playhead in the warning colour.
static void path_load_list_details()
{
	SDrive d;                                                         // 100 s: l01_escape
	ThreeKeys(d);
	d.Cmd(CMD_SHOT_SELECT, 0);
	CHECK(d.Cmd(CMD_PATH_SAVE, 0, 0, 0, "here_path"));
	const auto key = [](const char* name) { return std::make_pair((int)eFolderCampaths, std::string(name)); };
	std::string other = d.m.files[key("here_path")];
	const size_t at = other.find("level l01_escape");
	CHECK(at != std::string::npos);
	if (at == std::string::npos) return;
	other.replace(at, strlen("level l01_escape"), "level l02_garbage");
	d.m.files[key("there_path")] = other;
	d.m.files[key("junk")] = "orig";
	d.m.log.clear();
	d.sh.Panels().path_name = "";
	d.s().dialog = eDialogPathLoad;
	d.Frames(4);
	const STextRun* here = d.Text("l01_escape   3 keys");
	const STextRun* there = d.Text("l02_garbage   3 keys");
	CHECK(here != 0 && there != 0 && d.Text("cannot be read") != 0);
	CHECK(here && here->color == kTextDim);
	CHECK(there && there->color == kWarning);
	CHECK(d.Text("here_path") != 0 && d.Text("there_path") != 0 && d.Text("junk") != 0);
	CHECK(Count(d.m, "ReadFile 1 ") == 3);                            // once per file, not per frame
	// Closed and opened again: read again (another demo may have written a file meanwhile). The name field has the focus; one Esc
	// closes the dialog all the same.
	d.UiKey(eKeyEscape); d.Frame();
	CHECK(d.s().dialog == eDialogNone);
	d.s().dialog = eDialogPathLoad;
	d.Frames(2);
	CHECK(Count(d.m, "ReadFile 1 ") == 6);
}

// Review C1: a presets file that cannot be read is never written over, by Save preset or by Delete preset. One that
// changed since Open (another demo saved a preset) keeps what it holds.
static void presets_file_unreadable()
{
	const auto key = std::make_pair((int)eFolderPresets, std::string(kEdPresetsFile));
	std::string mine;
	SEdRenderParams r;
	EdPresetBuiltIn(0, r);
	EdPresetWrite(r, "mine_a", mine); EdPresetWrite(r, "mine_b", mine); EdPresetWrite(r, "mine_c", mine);
	{
		SDrive d(100 * kSecond, false);
		d.m.files[key] = mine;
		d.m.unreadable = key;
		d.sh.Open(d.m); d.Frame();
		CHECK(d.sh.Ctx().presets_text.empty());
		d.sh.Ctx().messages.clear();
		d.m.log.clear();
		CHECK(!d.Cmd(CMD_PRESET_SAVE, -1, 0, 0, "new_one") && !d.Logged("WriteFile 2") && d.m.files[key] == mine);
		CHECK(!d.sh.Ctx().messages.empty() && d.sh.Ctx().messages.back().text.find("render_presets.ltx cannot be read: it is left as it is") != std::string::npos);
		CHECK(strcmp(d.p().preset, "new_one") != 0);
		d.sh.Ctx().presets_text = mine;                               // as if Open had read it: Delete reads again too
		d.sh.Ctx().messages.clear();
		CHECK(!d.Cmd(CMD_PRESET_DELETE, 0, 0, 0, "mine_b") && !d.Logged("WriteFile 2") && d.m.files[key] == mine);
		CHECK(!d.sh.Ctx().messages.empty() && d.sh.Ctx().messages.back().text.find("cannot be read") != std::string::npos);
		// Readable again: both work and keep the other presets.
		d.m.unreadable = std::make_pair(-1, std::string());
		CHECK(d.Cmd(CMD_PRESET_SAVE, -1, 0, 0, "new_one"));
		CHECK(d.m.files[key].find("mine_a") != std::string::npos && d.m.files[key].find("mine_c") != std::string::npos && d.m.files[key].find("new_one") != std::string::npos);
		CHECK(d.Cmd(CMD_PRESET_DELETE, 0, 0, 0, "mine_b") && d.m.files[key].find("mine_b") == std::string::npos && d.m.files[key].find("mine_a") != std::string::npos);
		CHECK(d.sh.Ctx().presets_text == d.m.files[key]);
	}
	{
		// No file at all: Save writes a new one.
		SDrive d;
		CHECK(d.Cmd(CMD_PRESET_SAVE, -1, 0, 0, "first") && d.m.files[key].find("preset first") != std::string::npos);
	}
	{
		// The file changed since Open: Save adds to what is there now.
		SDrive d;
		d.m.files[key] = mine;
		CHECK(d.sh.Ctx().presets_text.empty() && d.Cmd(CMD_PRESET_SAVE, -1, 0, 0, "new_one"));
		CHECK(d.m.files[key].find("mine_a") != std::string::npos && d.m.files[key].find("new_one") != std::string::npos);
	}
}

// Save preset and Delete preset (H.8): user presets valid for every demo.
static void presets_of_the_user()
{
	SDrive d;
	Ranges(d, 2);
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	d.Key("kF5"); d.Frame();
	Custom(d, 0, [](SEdRenderParams& r) { r.width = 3840; r.height = 2160; r.subframes = 8; });
	d.Frame();
	CHECK(FindTextContaining(d.log, "custom, not saved") != 0);
	const size_t undo = d.sh.Undo().UndoCount();
	d.sh.Panels().preset_name = "My 4K";
	ClickRun(d, d.LastText("Save preset"));
	const auto file = [&d]() { auto f = d.m.files.find(std::make_pair((int)eFolderPresets, std::string(kEdPresetsFile))); return f == d.m.files.end() ? std::string() : f->second; };
	CHECK(file().find("preset my_4k\nwidth 3840\nheight 2160\n") != std::string::npos && file().find("subframes 8") != std::string::npos);
	CHECK(!strcmp(d.p().ranges[0].preset, "my_4k") && d.sh.Ctx().render_custom.empty() && d.sh.Ctx().presets_text == file());
	CHECK(d.sh.Undo().UndoCount() == undo + 1 && d.sh.Ctx().dirty);
	d.Frame();
	const STextRun* chip = d.LastText("my_4k");
	CHECK(chip != 0 && chip->color == kOnAccent);                    // the chosen chip, filled
	CHECK(FindTextContaining(d.log, "custom, not saved") == 0);
	// Undo gives the range its old preset back; the file stays.
	CHECK(d.Cmd(CMD_UNDO) && !strcmp(d.p().ranges[0].preset, "1080p60") && file().find("my_4k") != std::string::npos);
	CHECK(d.Cmd(CMD_REDO) && !strcmp(d.p().ranges[0].preset, "my_4k"));
	// Saving over a preset of the user asks first: "Keep it" writes nothing, "Overwrite" writes.
	Custom(d, 0, [](SEdRenderParams& r) { r.width = 2560; r.height = 1440; });
	d.sh.Panels().preset_name = "my_4k";
	d.Frame();
	d.m.log.clear();
	ClickRun(d, d.LastText("Save preset"));
	CHECK(d.sh.Panels().preset_overwrite && d.Text("my_4k exists: overwrite it?") != 0 && !d.Logged("WriteFile 2"));
	ClickRun(d, d.LastText("Keep it"));
	CHECK(!d.sh.Panels().preset_overwrite && !d.Logged("WriteFile 2") && file().find("width 3840") != std::string::npos);
	ClickRun(d, d.LastText("Save preset"));
	ClickRun(d, d.LastText("Overwrite"));
	CHECK(d.Logged("WriteFile 2 render_presets") && file().find("width 2560") != std::string::npos && file().find("width 3840") == std::string::npos);
	// The five of the game cannot be overwritten; a bad name and a full file are refused.
	d.sh.Ctx().messages.clear();
	CHECK(!d.Cmd(CMD_PRESET_SAVE, 0, 0, 0, "2160p60") && d.sh.Ctx().messages.size() == 1 && d.sh.Ctx().messages[0].text.find("preset of the game") != std::string::npos);
	CHECK(!d.Cmd(CMD_PRESET_SAVE, 0, 0, 0, "") && !d.Cmd(CMD_PRESET_SAVE, 7, 0, 0, "x"));
	{
		SDrive full;
		std::string text;
		SEdRenderParams r;
		EdPresetBuiltIn(0, r);
		for (int i = 0; i < kEdMaxPresets; ++i) { char name[16]; sprintf_s(name, "p%d", i); EdPresetWrite(r, name, text); }
		full.sh.Ctx().presets_text = text;
		full.m.files[std::make_pair((int)eFolderPresets, std::string(kEdPresetsFile))] = text;
		full.sh.Ctx().messages.clear();
		CHECK(!full.Cmd(CMD_PRESET_SAVE, -1, 0, 0, "one_more") && full.sh.Ctx().messages[0].text.find("holds 64 presets") != std::string::npos);
		CHECK(full.Cmd(CMD_PRESET_SAVE, -1, 0, 0, "p3") && !strcmp(full.p().preset, "p3"));     // over one of them: fine
	}
	// Without a range the project takes it.
	{
		SDrive bare;
		bare.Key("kF5"); bare.Frame();
		bare.sh.Panels().preset_name = "plain";
		ClickRun(bare, bare.LastText("Save preset"));
		CHECK(!strcmp(bare.p().preset, "plain") && bare.m.files.count(std::make_pair((int)eFolderPresets, std::string(kEdPresetsFile))) == 1);
	}
	// Delete preset: the chosen one, if it is the user's, after a question.
	d.Frame();
	ClickRun(d, d.LastText("Delete preset"));
	CHECK(d.sh.Panels().preset_delete_ask && d.Text("Delete my_4k? Every demo loses it") != 0);
	ClickRun(d, d.LastText("Keep it"));
	CHECK(file().find("my_4k") != std::string::npos);
	d.sh.Ctx().messages.clear();
	ClickRun(d, d.LastText("Delete preset"));
	ClickRun(d, d.LastText("Delete"));
	CHECK(file().find("my_4k") == std::string::npos && d.sh.Ctx().presets_text == file());
	CHECK(!d.sh.Toasts().empty() && d.sh.Toasts().back().text.find("1 range of this project renders with the project's preset") != std::string::npos);
	SEdRenderParams now;
	char preset[32];
	EdRenderParamsFor(d.p(), 0, d.sh.Ctx(), now, preset);
	CHECK(!strcmp(preset, "1080p60"));
	// A preset of the game has no Delete; a name that is not there is refused.
	d.Frame();
	const STextRun* del = d.LastText("Delete preset");
	CHECK(del != 0);
	d.m.log.clear();
	ClickRun(d, del);
	CHECK(!d.sh.Panels().preset_delete_ask);
	CHECK(!d.Cmd(CMD_PRESET_DELETE, 0, 0, 0, "1080p60") && !d.Cmd(CMD_PRESET_DELETE, 0, 0, 0, "nothing"));
	// Every demo: the next open reads the file.
	CHECK(d.Cmd(CMD_PRESET_SAVE, 1, 0, 0, "kept") && d.Cmd(CMD_SAVE));
	d.sh.Close();
	d.sh.Open(d.m); d.Frame();
	CHECK(d.sh.Ctx().presets_text.find("preset kept") != std::string::npos);
	d.Cmd(CMD_SELECT, 1, 0, (float)eSelRange); d.Frame();
	CHECK(d.Text("kept") != 0);                                       // a chip of the range's inspector
}

// Third person: the wheel sets the distance, the right drag the offsets, the inspector shows the values.
static void third_person_orbit()
{
	SDrive d;
	SEdState& s = d.s();
	d.Key("k4");
	CHECK(s.view.active == eViewThird && EdInspectorWanted(s, d.p()));
	d.Frame();
	CHECK(d.Text("Third person view") != 0 && d.Text("yaw offset") != 0 && d.Text("distance") != 0 && d.Text("lag, s") != 0);
	d.Move(800, 400);
	d.Blank(); d.in.ui.wheel = 1; d.Go();
	CHECK(close_to(s.view.third_dist, 2.0f, 1e-4f) && s.view.active == eViewThird);
	d.Blank(); d.in.ui.wheel = -50; d.Go();
	CHECK(s.view.third_dist == kEdFollowMax);
	d.Button(800, 400, 1, true, true, false);
	CHECK(d.out.capture_mouse);
	d.Blank(); d.in.ui.down[1] = true; d.in.held.look = true; d.in.raw_dx = 100; d.in.raw_dy = 40; d.Go();
	CHECK(s.view.active == eViewThird && close_to(s.view.third_yaw, 100 * kEdLookDegPerUnit, 1e-3f) && close_to(s.view.third_pitch, 40 * kEdLookDegPerUnit, 1e-3f));
	d.Button(800, 400, 1, false, false, true);
	SEdCamOut want;
	EdCamThird(d.m, s.play.t_us, EdThirdViewOf(s.view), want);
	CHECK(close_to(d.out.camera.pose.yaw_deg, want.pose.yaw_deg, 1e-4f) && close_to(d.out.camera.pose.pos[0], want.pose.pos[0], 1e-4f));
	// The fields: the view, no undo step, no change mark.
	const size_t undo = d.sh.Undo().UndoCount();
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldThirdDist, 0, 7.5f) && s.view.third_dist == 7.5f);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldThirdHeight, 0, 2) && d.Cmd(CMD_KEY_FIELD, eFieldThirdLag, 0, 0.4f) && d.Cmd(CMD_KEY_FIELD, eFieldThirdPitch, 0, -20));
	CHECK(!d.Cmd(CMD_KEY_FIELD, eFieldThirdDist, 0, 40) && !d.Cmd(CMD_KEY_FIELD, eFieldThirdPitch, 0, 95) && !d.Cmd(CMD_KEY_FIELD, eFieldThirdLag, 0, 2));
	CHECK(d.sh.Undo().UndoCount() == undo && !d.sh.Ctx().dirty);
	// A third person shot keeps these values.
	CHECK(d.Cmd(CMD_SHOT_ADD, srmui::eShotThird));
	const SCamView& v = d.p().shots.back().view;
	CHECK(v.distance == 7.5f && v.height == 2 && v.lag == 0.4f && v.pitch == -20 && close_to(v.yaw, s.view.third_yaw, 1e-6f));
	// The shot's inspector shows its offsets.
	d.Frame();
	CHECK(d.Text("yaw offset") != 0 && d.Text("pitch offset") != 0);
	// First person still goes to free at the first move.
	d.Key("k3");
	d.Button(800, 400, 1, true, true, false);
	d.Blank(); d.in.ui.down[1] = true; d.in.held.look = true; d.in.raw_dx = 10; d.Go();
	CHECK(s.view.active == eViewFree);
	d.Button(800, 400, 1, false, false, true);
}

// The parity list of H.10.8: top bar buttons and "unsaved", close question, folded HUD section, toasts, path hover
// and tick labels, the key's nudges, speed and "go to key", chosen chips filled.
static void parity_top_bar()
{
	SDrive d;
	CHECK(d.Text("unsaved") == 0);
	const SRect top = d.sh.Rects().top;
	const float button = Height(top) - 8, mid = (top.y0 + top.y1) * 0.5f;
	const float save_x = 6 + button + 8 + button * 0.5f, undo_x = save_x + button + 2, redo_x = undo_x + button + 2;
	// Nothing to undo: the buttons are off and emit nothing.
	d.Move(undo_x, mid); d.Button(undo_x, mid, 0, true, true, false); d.Button(undo_x, mid, 0, false, false, true);
	CHECK(!d.Ran(CMD_UNDO));
	d.Move(redo_x, mid); d.Button(redo_x, mid, 0, true, true, false); d.Button(redo_x, mid, 0, false, false, true);
	CHECK(!d.Ran(CMD_REDO));
	d.Key("kB");
	d.Frame();
	CHECK(d.sh.Ctx().dirty && d.Text("unsaved") != 0 && d.p().bookmarks.size() == 1);
	d.Move(undo_x, mid); d.Button(undo_x, mid, 0, true, true, false); d.Button(undo_x, mid, 0, false, false, true);
	CHECK(d.Ran(CMD_UNDO) && d.p().bookmarks.empty());
	d.Frame();
	d.Click(redo_x, mid);
	CHECK(d.p().bookmarks.size() == 1);
	d.m.log.clear();
	d.Click(save_x, mid);
	CHECK(d.Logged("WriteFile 0 a0a1a2a3_pb_agroprom") && !d.sh.Ctx().dirty);
	d.Frame();
	CHECK(d.Text("unsaved") == 0);
	// The chip saves too.
	d.Key("kB"); d.Frame();
	const STextRun* unsaved = d.Text("unsaved");
	ClickRun(d, unsaved);
	CHECK(!d.sh.Ctx().dirty);
}

static void parity_close_question()
{
	SDrive d;
	SEdState& s = d.s();
	d.Key("kB");
	CHECK(d.Cmd(CMD_MENU, eMenuCloseDemo) && s.dialog == eDialogCloseAsk && !d.Logged("CloseDemo"));
	d.Frame();
	CHECK(d.Text("Close the demo?") != 0 && d.Text("Save and close") != 0 && d.Text("Close without saving") != 0 && d.Text("Back") != 0);
	d.Key("kT");                                                      // nothing under the question
	CHECK(d.p().shots.empty());
	ClickRun(d, d.Text("Back"));
	CHECK(s.dialog == eDialogNone && !d.Logged("CloseDemo"));
	d.Cmd(CMD_MENU, eMenuCloseDemo); d.Key("kESCAPE");
	CHECK(s.dialog == eDialogNone && !d.Logged("CloseDemo"));
	// From the menu with the mouse: Esc, "Close demo", then "Save and close".
	d.Key("kESCAPE"); d.Frame();
	ClickRun(d, d.Text("Close demo"));
	CHECK(s.dialog == eDialogCloseAsk);
	d.m.log.clear();
	// A save that fails keeps the demo open with its changes (review C3).
	d.m.refuse_write_folder = eFolderProjects;
	ClickRun(d, d.Text("Save and close"));
	CHECK(d.Logged("WriteFile 0 a0a1a2a3_pb_agroprom") && !d.Logged("CloseDemo") && d.sh.Ctx().dirty && s.dialog == eDialogNone);
	CHECK(!d.sh.Toasts().empty() && d.sh.Toasts().back().text.find("could not be saved") != std::string::npos);
	d.m.refuse_write_folder = -1;
	d.Cmd(CMD_MENU, eMenuCloseDemo); d.Frame();
	CHECK(s.dialog == eDialogCloseAsk);
	d.m.log.clear();
	ClickRun(d, d.Text("Save and close"));
	CHECK(d.Logged("WriteFile 0 a0a1a2a3_pb_agroprom") && d.Logged("CloseDemo") && !d.sh.Ctx().dirty);
	// Without changes it closes at once.
	SDrive e;
	CHECK(e.Cmd(CMD_MENU, eMenuCloseDemo) && e.Logged("CloseDemo") && e.s().dialog == eDialogNone);
}

static void parity_outline_and_toasts()
{
	SDrive d;
	d.Frame();
	CHECK(d.Text("15 of 18 shown") != 0 && d.Text("minimap") == 0);
	ClickRun(d, d.Text("15 of 18 shown"));
	d.Frame();
	CHECK(d.sh.Panels().hud_open && d.Text("minimap") != 0 && d.Text("scale, x, y in the film") != 0 && d.Text("speedometer") != 0);
	g_ed_extras = false;                                         // as the game has it
	d.Frame();
	CHECK(d.Text("scale, x, y in the film") != 0);
	g_ed_extras = true;
	d.Frame();
	// K.4: scale and place of the three groups, one undo step each, written in the project.
	const size_t undo = d.sh.Undo().UndoCount();
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldHudScale, eHudXfTimer, 2) && d.p().hud_xf[eHudXfTimer].scale == 2);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldHudX, eHudXfSpeed, 120) && d.Cmd(CMD_KEY_FIELD, eFieldHudY, eHudXfPosition, -40));
	CHECK(d.sh.Undo().UndoCount() == undo + 3 && d.sh.Ctx().dirty);
	CHECK(!d.Cmd(CMD_KEY_FIELD, eFieldHudScale, eHudXfTimer, 5) && !d.Cmd(CMD_KEY_FIELD, eFieldHudX, eHudXfTimer, 2000) && !d.Cmd(CMD_KEY_FIELD, eFieldHudY, 3, 1));
	CHECK(!d.Cmd(CMD_KEY_FIELD, eFieldHudScale, eHudXfSpeed, 1));    // 0 is 1 already: no step
	CHECK(d.ProjectText().find("hudxf group=timer scale=2 x=0 y=0") != std::string::npos && d.ProjectText().find("hudxf group=speedometer scale=1 x=120 y=0") != std::string::npos);
	CHECK(d.Cmd(CMD_UNDO) && d.p().hud_xf[eHudXfPosition].y == 0);
	// The chips of the unfolded section work as before.
	d.Frame();
	ClickRun(d, d.Text("minimap"));
	CHECK((d.p().hud_groups >> 2 & 1) == 0);
	// Fold again.
	d.sh.Panels().hud_open = false; d.Frame();
	CHECK(d.Text("14 of 18 shown") != 0);
	// Toasts: centred pills under the top bar, also with the inspector open.
	d.Key("kB");                                                      // a bookmark selected: the inspector is open
	d.Cmd(CMD_SAVE); d.Frames(30);
	CHECK(Width(d.sh.Rects().inspector) > 0);
	const STextRun* toast = FindTextContaining(d.overlay, "Saved a0a1a2a3_pb_agroprom");
	CHECK(toast != 0);
	if (toast)
	{
		const float centre = toast->x + toast->w * 0.5f, top = d.sh.Rects().top.y1;
		CHECK(fabsf(centre - 960) < 12 && toast->y > top && toast->y < top + 60);
	}
}

static void parity_path_and_keys()
{
	SDrive d;
	SEdState& s = d.s();
	ThreeKeys(d);
	s.view.free_pos[0] = 4; s.view.free_pos[1] = 6; s.view.free_pos[2] = -24; s.view.free_yaw = 0; s.view.free_pitch = 8; s.view.free_roll = 0;
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	d.Cmd(CMD_SEEK, 0, 101 * kSecond); d.Frame(); d.Frame();
	// Hover over the path: demo time, film time and speed.
	float kx, ky, hx, hy;
	CHECK(d.KeyPlace(0, 1, kx, ky));
	const bool found = d.FindHit(eHitPath, -1, -1, kx + 40, ky, hx, hy);
	CHECK(found);
	if (found)
	{
		d.Move(hx, hy); d.Frame();
		CHECK(d.sh.Hover().kind == eHitPath);
		const STextRun* read = FindTextContaining(d.overlay, " film ");
		CHECK(read != 0);
		if (read)
		{
			char demo[32], line[128];
			EdTimeText(d.sh.Hover().t_us, 3, false, demo, sizeof(demo));
			CHECK(read->text.find(demo) == 0 && read->text.find(" m/s") != std::string::npos);
			sprintf_s(line, "%.2f m/s", EdPathSpeed(d.p().shots[0], d.sh.Hover().t_us));
			CHECK(read->text.find(line) != std::string::npos);
		}
	}
	// The key's inspector: nudges of the yaw, speed at the key, go to key.
	d.Cmd(CMD_SHOT_SELECT, 0); d.Cmd(CMD_KEY_SELECT, 1); d.Frame();
	const float yaw = d.p().shots[0].path.key[1].yaw;
	const size_t undo = d.sh.Undo().UndoCount();
	ClickRun(d, d.LastText("+1"));
	CHECK(close_to(d.p().shots[0].path.key[1].yaw, yaw + 1, 1e-4f));
	ClickRun(d, d.LastText("-0.1"));
	CHECK(close_to(d.p().shots[0].path.key[1].yaw, yaw + 0.9f, 1e-4f) && d.sh.Undo().UndoCount() == undo + 2);
	ClickRun(d, d.LastText("+0.1")); ClickRun(d, d.LastText("-1"));
	CHECK(close_to(d.p().shots[0].path.key[1].yaw, yaw, 1e-4f));
	char speed[32];
	sprintf_s(speed, "%.2f m/s", EdPathSpeed(d.p().shots[0], EdKeyTime(d.p(), 0, 1)));
	CHECK(d.Text("speed at the key") != 0 && d.Text(speed) != 0);
	d.m.log.clear();
	ClickRun(d, d.LastText("Go to key"));
	CHECK(s.play.t_us == EdKeyTime(d.p(), 0, 1) && d.Logged("Show 102000000"));
	// Labels of every fifth tick of film: a path of 12 s has two; at half speed it has four.
	SDrive e;
	e.Key("k1");
	SEdState& t = e.s();
	t.view.free_pos[0] = 0; t.view.free_pos[1] = 3; t.view.free_pos[2] = -12; t.view.free_yaw = 0; t.view.free_pitch = 10;
	e.Key("kT");
	e.Cmd(CMD_SEEK, 0, 106 * kSecond); e.Frame(); t.view.free_pos[0] = 4; e.Key("kT");
	e.Cmd(CMD_SEEK, 0, 112 * kSecond); e.Frame(); t.view.free_pos[0] = 8; e.Key("kT");
	t.view.free_pos[0] = 4; t.view.free_pos[1] = 9; t.view.free_pos[2] = -26; t.view.free_pitch = 14;
	e.Cmd(CMD_SELECT, 0, 0, (float)eSelNone);
	e.Frame(); e.Frame();
	std::vector<SEdShotShown> shown;
	EdShotsShown(e.p(), t.sel, e.m, t.play.t_us, shown);
	std::vector<SEdTickPlace> ticks;
	EdTickPlaces(e.p(), e.Vp(), shown, ticks);
	CHECK(ticks.size() == 2 && ticks[0].seconds == 5 && ticks[1].seconds == 10);
	CHECK(e.Text("5 s") != 0 && e.Text("10 s") != 0);
	e.Cmd(CMD_SPEED_KEY_SET, 0, 99 * kSecond, 0.5f);
	EdTickPlaces(e.p(), e.Vp(), shown, ticks);
	CHECK(ticks.size() == 4 && ticks[3].seconds == 20);
	// While playing, no labels (as the key numbers).
	e.Key("kSPACE"); e.Frame();
	CHECK(e.Text("5 s") == 0);
}

// A project that costs too much draws only some shots, so only their keys have numbers; a seek changes which.
static void key_numbers_near_the_playhead()
{
	SDrive d;
	SEdState& s = d.s();
	for (int i = 0; i < 10; ++i)
	{
		SCamShot shot = {};
		shot.kind = eShotPath; shot.view = EdThirdView(); shot.path = CamDefaultPath();
		shot.t_in = shot.t_first = (100 + 20 * i) * kSecond; shot.t_out = shot.t_in + 5 * kSecond;
		SCamKey key = CamDefaultKey();
		key.pos[0] = (float)i * 2 - 9; key.pos[1] = 3; key.pos[2] = 6;
		shot.path.key.push_back(key);
		key.t_us = 200 * kSecond; key.pos[2] = -100;                 // behind the eye; with it eight shots fit the limit
		shot.path.key.push_back(key);
		d.p().shots.push_back(shot);
	}
	s.view.active = eViewFree;
	s.view.free_pos[0] = 0; s.view.free_pos[1] = 3; s.view.free_pos[2] = -12; s.view.free_yaw = 0; s.view.free_pitch = 0;
	const int64_t at[2] = { 100 * kSecond, 280 * kSecond };
	for (int round = 0; round < 2; ++round)
	{
		d.Cmd(CMD_SEEK, 0, at[round]); d.Frame(); d.Frame();
		d.log.texts.clear(); d.Frame();
		std::vector<SEdKeyPlace> places;
		EdKeyPlaces(d.p(), d.s().sel, d.Vp(), std::vector<SEdShotShown>(10, 1), places);
		CHECK(places.size() == 10);
		for (size_t i = 0; i < places.size(); ++i)
		{
			bool number = false;
			for (size_t k = 0; k < d.log.texts.size(); ++k)
			{
				const STextRun& r = d.log.texts[k];
				number = number || (r.text == "1" && fabsf(r.x + r.w * 0.5f - places[i].x) < 12 && r.y > places[i].y && r.y < places[i].y + 30);
			}
			// At 280 s the 4 next points are the far ends of shots 0 to 3, so 4 and 5 go.
			CHECK(number == (round ? places[i].shot < 4 || places[i].shot >= 6 : places[i].shot < 8));
		}
	}
}

// A shot that is not drawn cannot be clicked; once selected it is drawn and has its numbers.
static void unshown_shot_is_not_clicked()
{
	SDrive d;
	SEdState& s = d.s();
	for (int i = 0; i < 10; ++i)
	{
		SCamShot shot = {};
		shot.kind = eShotPath; shot.view = EdThirdView(); shot.path = CamDefaultPath();
		shot.t_in = shot.t_first = (100 + 20 * i) * kSecond; shot.t_out = shot.t_in + 5 * kSecond;
		SCamKey key = CamDefaultKey();
		key.pos[0] = (float)i * 2 - 9; key.pos[1] = 3; key.pos[2] = 6;
		shot.path.key.push_back(key);
		key.t_us = 200 * kSecond; key.pos[2] = -100;                 // behind the eye; with it eight shots fit the limit
		shot.path.key.push_back(key);
		d.p().shots.push_back(shot);
	}
	s.view.active = eViewFree;
	s.view.free_pos[0] = 0; s.view.free_pos[1] = 3; s.view.free_pos[2] = -12; s.view.free_yaw = 0; s.view.free_pitch = 0;
	d.Cmd(CMD_SEEK, 0, 100 * kSecond); d.Frame(); d.Frame();
	std::vector<SEdKeyPlace> places;
	EdKeyPlaces(d.p(), d.s().sel, d.Vp(), std::vector<SEdShotShown>(10, 1), places);
	CHECK(places.size() == 10);
	if (places.size() != 10) return;
	d.Click(places[9].x, places[9].y);
	CHECK(!((s.sel.kind == eSelShot || s.sel.kind == eSelKeys) && s.sel.shot == 9));
	d.Click(places[2].x, places[2].y);                           // a shown one can be
	CHECK(s.sel.kind == eSelKeys && s.sel.shot == 2);
	d.Cmd(CMD_SHOT_SELECT, 9); d.Cmd(CMD_SEEK, 0, 100 * kSecond); d.Frame(); d.Frame();
	s.view.active = eViewFree;
	s.view.free_pos[0] = 0; s.view.free_pos[1] = 3; s.view.free_pos[2] = -12; s.view.free_yaw = 0; s.view.free_pitch = 0;
	d.Frame(); d.log.texts.clear(); d.Frame();
	EdKeyPlaces(d.p(), d.s().sel, d.Vp(), std::vector<SEdShotShown>(10, 1), places);
	bool number = false;
	for (size_t i = 0; i < places.size(); ++i)
		for (size_t k = 0; places[i].shot == 9 && k < d.log.texts.size(); ++k)
		{
			const STextRun& r = d.log.texts[k];
			number = number || (r.text == "1" && fabsf(r.x + r.w * 0.5f - places[i].x) < 12 && r.y > places[i].y && r.y < places[i].y + 30);
		}
	CHECK(s.play.t_us == 100 * kSecond && number);
}

// More keys on the screen than there are numbers: those nearest to the playhead have theirs, not the first of the project.
static void key_numbers_go_to_the_nearest()
{
	SDrive d;
	SEdState& s = d.s();
	for (int i = 0; i < 2; ++i)                                  // a far shot of 616 keys, then one at the playhead of 20
	{
		SCamShot shot = {};
		shot.kind = eShotPath; shot.view = EdThirdView(); shot.path = CamDefaultPath();
		shot.t_in = shot.t_first = (i ? 100 : 300) * kSecond; shot.t_out = shot.t_in + 90 * kSecond;
		for (int k = 0; k < (i ? 20 : 616); ++k)
		{
			SCamKey key = CamDefaultKey();
			key.t_us = k * 100000LL;
			key.pos[0] = (float)((i ? k : k % 28) - 14) * 2.3f;
			key.pos[1] = 3 + (i ? 17.f : (float)(k / 28 - 11) * 1.4f);
			key.pos[2] = 60;
			shot.path.key.push_back(key);
		}
		d.p().shots.push_back(shot);
	}
	CHECK(EdProjectValid(d.p()));
	s.view.active = eViewFree;
	s.view.free_pos[0] = 0; s.view.free_pos[1] = 3; s.view.free_pos[2] = -12; s.view.free_yaw = 0; s.view.free_pitch = 0;
	d.Cmd(CMD_SEEK, 0, 100 * kSecond); d.Frame(); d.Frame();
	d.log.texts.clear(); d.Frame();
	std::vector<SEdKeyPlace> places;
	EdKeyPlaces(d.p(), d.s().sel, d.Vp(), std::vector<SEdShotShown>(2, 1), places);
	int numbered[2] = { 0, 0 };
	for (size_t i = 0; i < places.size(); ++i)
	{
		char text[16];
		sprintf_s(text, "%d", places[i].key + 1);
		for (size_t k = 0; k < d.log.texts.size(); ++k)
		{
			const STextRun& r = d.log.texts[k];
			if (r.text == text && fabsf(r.x + r.w * 0.5f - places[i].x) < 6 && r.y > places[i].y + 5 && r.y < places[i].y + 18) { ++numbered[places[i].shot]; break; }
		}
	}
	printf("  numbers: %d of the far shot, %d of 20 at the playhead\n", numbered[0], numbered[1]);
	CHECK(numbered[1] == 20 && numbered[0] > 400 && numbered[0] + numbered[1] <= 512);
	// The numbers that the limit dropped take no place from the tick labels: those of the far shot's last seconds, where
	// no key has a number, stand.
	std::vector<SEdTickPlace> ticks;
	EdTickPlaces(d.p(), d.Vp(), std::vector<SEdShotShown>(2, 1), ticks);
	int labels = 0;
	for (size_t i = 0; i < ticks.size(); ++i)
	{
		if (ticks[i].shot != 0 || ticks[i].seconds < 55) continue;
		for (size_t k = 0; k < d.log.texts.size(); ++k)
		{
			const STextRun& r = d.log.texts[k];
			char text[16];
			sprintf_s(text, "%d s", ticks[i].seconds);
			if (r.text == text && fabsf(r.x + r.w * 0.5f - ticks[i].x) < 6 && r.y < ticks[i].y && r.y > ticks[i].y - 40) { ++labels; break; }
		}
	}
	printf("  tick labels of the far shot's last seconds: %d\n", labels);
	CHECK(labels == 2);
}

// The keys whose number stands under them.
static std::set<std::pair<int, int> > NumberedKeys(SDrive& d)
{
	d.log.texts.clear(); d.Frame();
	std::vector<SEdKeyPlace> places;
	EdKeyPlaces(d.p(), d.s().sel, d.Vp(), std::vector<SEdShotShown>(d.p().shots.size(), 1), places);
	std::set<std::pair<int, int> > out;
	for (size_t i = 0; i < places.size(); ++i)
	{
		char text[16];
		sprintf_s(text, "%d", places[i].key + 1);
		for (size_t k = 0; k < d.log.texts.size(); ++k)
		{
			const STextRun& r = d.log.texts[k];
			if (r.text == text && fabsf(r.x + r.w * 0.5f - places[i].x) < 6 && r.y > places[i].y + 5 && r.y < places[i].y + 18) { out.insert(std::make_pair(places[i].shot, places[i].key)); break; }
		}
	}
	return out;
}

// More keys on the screen than there may be numbers, but they crowd and fewer numbers than that have room: the limit is
// on the numbers that stand, so none is lost by it and a playhead that moves changes none.
static void crowded_key_numbers_stand_still()
{
	SDrive d;
	SEdState& s = d.s();
	for (int i = 0; i < 4; ++i)
	{
		SCamShot shot = {};
		shot.kind = eShotPath; shot.view = EdThirdView(); shot.path = CamDefaultPath();
		shot.t_in = shot.t_first = 100 * kSecond; shot.t_out = shot.t_in + 20 * kSecond;
		for (int k = 0; k < 200; ++k)
		{
			SCamKey key = CamDefaultKey();
			key.t_us = k * 100000LL;
			const int row = k / 100, col = row % 2 ? 99 - k % 100 : k % 100;
			key.pos[0] = (float)(col - 50) * 0.35f; key.pos[1] = 3 + (float)(row - 1) * 5 + i * 1.1f; key.pos[2] = 60;
			shot.path.key.push_back(key);
		}
		d.p().shots.push_back(shot);
	}
	CHECK(EdProjectValid(d.p()));
	s.view.active = eViewFree;
	s.view.free_pos[0] = 0; s.view.free_pos[1] = 3; s.view.free_pos[2] = -12; s.view.free_yaw = 0; s.view.free_pitch = 0;
	d.Cmd(CMD_SEEK, 0, 110 * kSecond); d.Frame(); d.Frame();
	const std::set<std::pair<int, int> > first = NumberedKeys(d);
	d.Cmd(CMD_SEEK, 0, 114 * kSecond); d.Frame();
	const std::set<std::pair<int, int> > later = NumberedKeys(d);
	printf("  crowded keys: %d numbers, after 4 s %d\n", (int)first.size(), (int)later.size());
	CHECK(first.size() > 100 && first.size() < 512 && first == later);
}

// Of more numbers than there may be, the selected shot keeps its own however far in time, its selected keys first.
static void key_numbers_of_the_selected_shot()
{
	SDrive d;
	SEdState& s = d.s();
	for (int i = 0; i < 2; ++i)                                  // a far shot of 616 keys, then one at the playhead of 20
	{
		SCamShot shot = {};
		shot.kind = eShotPath; shot.view = EdThirdView(); shot.path = CamDefaultPath();
		shot.t_in = shot.t_first = (i ? 100 : 300) * kSecond; shot.t_out = shot.t_in + 90 * kSecond;
		for (int k = 0; k < (i ? 20 : 616); ++k)
		{
			SCamKey key = CamDefaultKey();
			key.t_us = k * 100000LL;
			key.pos[0] = (float)((i ? k : k % 28) - 14) * 2.3f;
			key.pos[1] = 3 + (i ? 17.f : (float)(k / 28 - 11) * 1.4f);
			key.pos[2] = 60;
			shot.path.key.push_back(key);
		}
		d.p().shots.push_back(shot);
	}
	s.view.active = eViewFree;
	s.view.free_pos[0] = 0; s.view.free_pos[1] = 3; s.view.free_pos[2] = -12; s.view.free_yaw = 0; s.view.free_pitch = 0;
	d.Cmd(CMD_SEEK, 0, 100 * kSecond); d.Frame(); d.Frame();
	s.sel.kind = eSelShot; s.sel.shot = 0;
	int of_far = 0;
	std::set<std::pair<int, int> > numbered = NumberedKeys(d);
	for (std::set<std::pair<int, int> >::const_iterator i = numbered.begin(); i != numbered.end(); ++i) of_far += i->first == 0;
	printf("  far shot selected: %d of its numbers, %d in all, its last key %d\n", of_far, (int)numbered.size(), (int)numbered.count(std::make_pair(0, 615)));
	CHECK(of_far == 512 && numbered.size() == 512 && !numbered.count(std::make_pair(0, 615)));
	s.sel.kind = eSelKeys; s.sel.keys.assign(1, 615);
	numbered = NumberedKeys(d);
	CHECK(numbered.size() == 512 && numbered.count(std::make_pair(0, 615)));
}

// Extras K.1, K.2, K.5 as far as they are pure.
// Esc while Alt is held belongs to the roll: it ends it and opens no menu (H.10.4).
static void escape_with_alt()
{
	SDrive d;
	SEdState& s = d.sh.State();
	d.Cmd(CMD_VIEW, eViewFree);
	const float x = 640, y = 300;
	d.Button(x, y, 0, true, true, false, true);
	d.Button(x + 50, y, 0, true, false, false, true);
	const float roll = s.view.free_roll;
	CHECK(roll > 4.9f && roll < 5.1f);
	d.Blank(); d.in.ui.mouse_x = x + 50; d.in.ui.mouse_y = y; d.in.ui.down[0] = true; d.in.ui.alt = d.in.held.alt = true; d.names.push_back("kESCAPE"); d.Go();
	CHECK(s.dialog == eDialogNone && s.view.free_roll == roll);
	d.Button(x + 90, y, 0, true, false, false, true);
	CHECK(s.view.free_roll == roll);                             // the rest of the press does nothing
	d.Button(x + 90, y, 0, false, false, true, true);
	d.Key("kESCAPE", false, false, true);
	CHECK(s.dialog == eDialogNone);
	d.Key("kESCAPE");
	CHECK(s.dialog == eDialogMenu);
}

static void extras_pure()
{
	SDrive d;
	SEdState& s = d.s();
	// K.1: a first person shot starts unsmoothed; its "smooth, s" field; the path view shows the smoothed camera.
	CHECK(d.Cmd(CMD_SHOT_ADD, srmui::eShotFirst) && d.p().shots[0].view.lag == 0);
	d.Frame();
	CHECK(d.Text("smooth, s") != 0 && d.Text("as recorded") != 0);
	CHECK(d.Cmd(CMD_KEY_FIELD, eFieldViewLag, 0, 0.2f) && d.p().shots[0].view.lag == 0.2f);
	d.Key("k5"); d.Frame();
	SEdCamOut want, plain;
	EdCamFirstSmooth(d.m, s.play.t_us, 16.f / 9, 0.2f, want);
	EdCamFirst(d.m, s.play.t_us, 16.f / 9, plain);
	CHECK(close_to(d.out.camera.pose.dir[0], want.pose.dir[0], 1e-6f) && close_to(d.out.camera.pose.dir[2], want.pose.dir[2], 1e-6f));
	CHECK(d.Text("smoothed") != 0);
	// K.2: a freeze shot holds the world in the path view; the model is told only the held time.
	SDrive f;
	f.Cmd(CMD_SEEK, 0, 200 * kSecond);
	CHECK(f.Cmd(CMD_SHOT_ADD, srmui::eShotFreeze));
	f.Frame();
	CHECK(f.Text("the world stands at 00:03:20.000") != 0);
	f.Key("k5");
	f.m.log.clear();
	f.Cmd(CMD_SEEK, 0, 202 * kSecond); f.Frame();
	CHECK(Count(f.m, "Show 200000000") == 1 && !f.Logged("Show 202000000"));
	f.Key("kSPACE"); f.Frames(30);
	CHECK(Count(f.m, "Show") == 1 && f.s().play.t_us > 202 * kSecond);
	f.Key("kSPACE");
	f.Key("k3"); f.Frame();                                            // first person: the world goes on at the playhead
	CHECK(Count(f.m, "Show") == 2 && f.m.log.back().find("Show 20") == 0 && !f.s().play.frozen);
	f.Cmd(CMD_SEEK, 0, 210 * kSecond); CHECK(f.Logged("Show 210000000"));
	// K.5: "Frame" of the render dialog writes one picture at the playhead with the dialog's parameters.
	SDrive g;
	Ranges(g, 1);
	g.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	g.Cmd(CMD_SEEK, 0, 103 * kSecond);
	g.Key("kF5"); g.Frame();
	g.m.log.clear();
	ClickRun(g, g.LastText("Frame"));
	CHECK(g.Logged("StartFrame 0 103000000 1920x1080 3 0"));     // PNG, no sound
	g.m.job.running = false; g.Frames(2);
	CHECK(FindTextContaining(g.overlay, "pb_agroprom_00-01-43.000_1920x1080.png") != 0);
	Custom(g, 0, [](SEdRenderParams& r) { r.output = eOutTga; r.audio = eAudioWav; r.width = 3840; r.height = 2160; });
	g.Frame();
	ClickRun(g, g.LastText("Frame"));
	CHECK(g.Logged("StartFrame 0 103000000 3840x2160 2 0"));
	g.sh.Ctx().messages.clear();
	CHECK(!g.Cmd(CMD_RENDER_FRAME, 0, 103 * kSecond) && g.sh.Ctx().messages[0].text == "A render is running");
	g.m.job.running = false;
	Custom(g, 0, [](SEdRenderParams& r) { r.width = 300; });
	g.sh.Ctx().messages.clear();
	CHECK(!g.Cmd(CMD_RENDER_FRAME, 0, 103 * kSecond) && g.sh.Ctx().messages[0].text.find("Cannot write the picture") == 0);
	CHECK(g.Cmd(CMD_RENDER_FRAME, -1, 50 * kSecond) && g.Logged("StartFrame -1 50000000 1920x1080 3 0"));
	g.m.job.running = false;
	CHECK(!g.Cmd(CMD_RENDER_FRAME, 1, 0));
}

// The parity list's chips: a chosen chip of the render dialog is filled, an unchosen one is not.
static void chosen_chips_filled()
{
	SDrive d;
	Ranges(d, 1);
	d.Cmd(CMD_SELECT, 0, 0, (float)eSelRange);
	d.Key("kF5"); d.Frame();
	const STextRun* on = d.LastText("1080p60");
	const STextRun* off = d.LastText("1440p60");
	const STextRun* size_on = d.LastText("1080p");
	CHECK(on != 0 && on->color == kOnAccent && off != 0 && off->color != kOnAccent && size_on != 0 && size_on->color == kOnAccent);
	if (on)
	{
		SRect around = { on->x - 40, on->y - 10, on->x + on->w + 40, on->y + on->h + 10 };
		CHECK(CountFillsMeeting(d.log, kAccent, around) >= 1);
	}
}

// Review and playtest of P26b2, as the game has it (g_ed_extras off): the recovery copy before a render and what becomes of one
// that was offered; a demo that was renamed; a project that cannot be read at the open.
static std::string Marked(SDrive& d, int bookmarks)              // the text of a project of this take
{
	SEdProject p = d.p();
	p.bookmarks.clear(); p.bookmarks.resize(bookmarks);
	for (int i = 0; i < bookmarks; ++i) { snprintf(p.bookmarks[i].name, sizeof(p.bookmarks[i].name), "b%d", i); p.bookmarks[i].t_us = (i + 1) * kSecond; }
	std::string text;
	CHECK(EdProjectWrite(p, text));
	return text;
}

static void files_are_kept()
{
	g_ed_extras = false;
	typedef std::pair<int, std::string> SFile;
	const std::string name = "a0a1a2a3_pb_agroprom", before = "a0a1a2a3_take_0001";
	const SFile project(eFolderProjects, name), copy(eFolderRecovery, name), old_project(eFolderProjects, before), old_copy(eFolderRecovery, before);
	{
		SDrive d;                                                    // M1
		Ranges(d, 1);
		d.sh.Ctx().dirty = true;
		CHECK(d.Cmd(CMD_RENDER_START, 0) && d.m.files.count(copy) == 1);
		size_t write = 0, start = 0;
		for (size_t i = 0; i < d.m.log.size(); ++i)
			if (!d.m.log[i].compare(0, 11, "WriteFile 4")) write = i; else if (!d.m.log[i].compare(0, 11, "StartRender")) start = i;
		CHECK(write < start);
		d.m.job.running = false;
		CHECK(d.Cmd(CMD_SAVE) && d.m.files.count(copy) == 0);
		CHECK(d.Cmd(CMD_RENDER_START, 0) && d.m.files.count(copy) == 0);   // nothing to lose
		d.m.job.running = false;
		d.Frame();
		d.Key("kB");                                                 // the copy by the clock: not while a job runs
		d.Frame(); d.m.job.running = true;
		d.time += 31; d.Frame(); d.Frame();
		CHECK(d.sh.Ctx().dirty && d.m.files.count(copy) == 0);
		d.m.job.running = false;
		d.Frame(); d.Frame();
		CHECK(d.m.files.count(copy) == 1);
	}
	{
		SDrive d;                                                    // m4 of the final review: by the clock only what is new, not while it plays
		d.Key("kB"); d.Frame();
		d.time += 31; d.Frame(); d.Frame();
		CHECK(d.m.files.count(copy) == 1 && d.Logged("WriteFile 4 a0a1a2a3_pb_agroprom quiet"));
		d.m.log.clear();
		for (int i = 0; i < 3; ++i) { d.time += 31; d.Frame(); d.Frame(); }
		CHECK(d.sh.Ctx().dirty && !d.Logged("WriteFile 4"));          // nothing new since the last copy
		d.Cmd(CMD_SEEK, 0, 120 * kSecond); d.Frame();
		d.Key("kB"); d.Frame();
		d.s().play.playing = true;
		d.time += 31; d.Frame(); d.Frame();
		CHECK(d.s().play.playing && !d.Logged("WriteFile 4"));
		d.s().play.playing = false;
		d.Frame(); d.Frame();
		CHECK(d.Logged("WriteFile 4 a0a1a2a3_pb_agroprom quiet"));
		d.m.log.clear();
		d.Cmd(CMD_UNDO); d.Frame();                                  // an undo is a change too
		d.time += 31; d.Frame(); d.Frame();
		CHECK(d.Logged("WriteFile 4"));
		d.m.log.clear();
		d.sh.Close();                                                // the close always writes, with the line in the log
		CHECK(d.Logged("WriteFile 4 a0a1a2a3_pb_agroprom") && !d.Logged("WriteFile 4 a0a1a2a3_pb_agroprom quiet"));
	}
	{
		SDrive d(100 * kSecond, false);                              // m2: offered, not opened; a render, then a save
		{ SDrive t; d.m.files[copy] = Marked(t, 3); }
		const std::string offered = d.m.files[copy];
		d.sh.Open(d.m); d.Frame();
		CHECK(d.sh.Ctx().recovery);
		Ranges(d, 1);
		d.sh.Ctx().dirty = true;
		CHECK(d.Cmd(CMD_RENDER_START, 0) && d.m.files[copy] != offered && d.m.files[SFile(eFolderRecovery, name + "_old1")] == offered);
		d.m.job.running = false;
		CHECK(d.Cmd(CMD_SAVE) && d.m.files.count(copy) == 0 && d.m.files[SFile(eFolderRecovery, name + "_old1")] == offered);
		CHECK(d.Cmd(CMD_MENU, eMenuRecovery) && d.p().bookmarks.size() == 3);
		d.sh.Close(); d.m.files.erase(copy); d.sh.Open(d.m);
		CHECK(!d.sh.Ctx().recovery);                                 // moved aside: not offered again
	}
	{
		SDrive d(100 * kSecond, false);                              // M4: projects and a copy under earlier names of the demo
		SEdProject other;
		{
			SDrive t;
			d.m.files[old_project] = Marked(t, 2); d.m.times[old_project] = 20;
			d.m.files[SFile(eFolderProjects, "a0a1a2a3_take_0000")] = Marked(t, 1); d.m.times[SFile(eFolderProjects, "a0a1a2a3_take_0000")] = 10;
			d.m.files[SFile(eFolderProjects, "a0a1a2a3_zz_old1")] = Marked(t, 5); d.m.times[SFile(eFolderProjects, "a0a1a2a3_zz_old1")] = 30;
			t.p().take_id[9] ^= 1;
			d.m.files[SFile(eFolderProjects, "a0a1a2a3_other")] = Marked(t, 4); d.m.times[SFile(eFolderProjects, "a0a1a2a3_other")] = 40;
			t.p().take_id[9] ^= 1;
			d.m.files[old_copy] = Marked(t, 6);
		}
		d.sh.Open(d.m); d.Frame(); d.Frame();
		CHECK(d.p().bookmarks.size() == 2 && !strcmp(d.p().take_name, "pb_agroprom") && d.sh.Ctx().project_name == name && !d.sh.Ctx().foreign);
		CHECK(FindTextContaining(d.overlay, "take_0001") != 0 && d.sh.Ctx().recovery && d.sh.Ctx().recovery_name == before);
		CHECK(d.Cmd(CMD_MENU, eMenuRecovery) && d.p().bookmarks.size() == 6);
		CHECK(d.Cmd(CMD_SAVE) && d.m.files.count(project) == 1 && d.m.files.count(old_project) == 1 && d.m.files.count(old_copy) == 0);
		d.sh.Close(); d.sh.Open(d.m);
		CHECK(d.p().bookmarks.size() == 6 && !d.sh.Ctx().recovery);  // the present name comes first
	}
	{
		SDrive d(100 * kSecond, false);                              // m1: another program holds the project
		{ SDrive t; d.m.files[project] = Marked(t, 2); }
		const std::string full = d.m.files[project];
		d.m.unreadable = project;
		d.sh.Open(d.m); d.Frame();
		CHECK(d.p().bookmarks.empty() && !d.sh.Toasts().empty() && d.sh.Toasts()[0].kind == 1);
		CHECK(!d.Cmd(CMD_SAVE) && d.m.files[project] == full);
		d.m.unreadable = SFile(-1, "");
		CHECK(d.Cmd(CMD_SAVE) && d.m.files[project] != full && d.m.files[SFile(eFolderProjects, name + "_old1")] == full);
	}
	{
		SDrive d;                                                    // F3: the clock starts again with the next demo
		const srmui::ui::Id id = 4711;
		CHECK(d.sh.Ui().Animate(id, 0, 0.1f) == 0);
		d.sh.Close(); d.time = 0; d.sh.Open(d.m); d.Frame();
		CHECK(d.sh.Ui().Animate(id, 1, 0.1f) == 1);                  // nothing of the last demo moves on
	}
	{
		SDrive d;                                                    // F4: as CFilm::Build
		Ranges(d, 1);
		SEdRenderParams r = {};
		r.fps_num = 60; r.fps_den = 1;
		d.p().ranges[0].t_in = 10 * kSecond; d.p().ranges[0].t_out = 13 * kSecond;
		CHECK(EdRenderFrames(d.p(), 0, r) == 180);
		d.p().ranges[0].t_out += 1; CHECK(EdRenderFrames(d.p(), 0, r) == 181);
		r.fps_num = 60000; r.fps_den = 1001; CHECK(EdRenderFrames(d.p(), 0, r) == 180);
	}
	g_ed_extras = true;
}

// Without a plug-in (SrmEdPlugin.h) nothing of it is there; srm_plugin_test has the rest.
static void no_plugin()
{
	SDrive d;
	const SEdPanelRects before = d.sh.Rects();
	const size_t texts = d.log.texts.size();
	d.Key("kF8"); d.Frame();
	CHECK(!d.s().plugin && !d.s().plugin_open && !d.Cmd(CMD_PLUGIN) && !d.Cmd(CMD_PLUGIN, 1) && !d.s().plugin_wide);
	CHECK(!memcmp(&before, &d.sh.Rects(), sizeof(before)) && Width(before.plugin) == 0 && d.log.texts.size() == texts);
	d.Cmd(CMD_MENU, eMenuKeys); d.Frame();
	CHECK(d.Text("Effects") && !d.Text("Panel of the plug-in"));
}

static void effects_panel()
{
	using namespace srmd;
	const bool extras = g_ed_extras;
	g_ed_extras = false;
	SDrive d;
	CHECK(d.Text("Effects"));
	d.Key("kF7"); d.Frame();
	CHECK(d.s().effects_open && d.Text("WORLD EFFECTS") && d.Text("Ray backend"));
	const STextRun* gi = d.Text("GI");
	CHECK(gi);
	if (gi) d.Click(gi->x + gi->w * .5f, gi->y + gi->h * .5f);
	CHECK(d.sh.Panels().fx_group == FxBounce && d.Text("Ray traced GI"));
	CHECK(d.Cmd(CMD_FX_SET, giOn, 0, 1));
	CHECK(d.Cmd(CMD_FX_SET, giBounce, 0, 6));
	CHECK(d.p().effectors.v[giOn] == 1 && d.sh.Ctx().dirty);
	CHECK(d.Cmd(CMD_FX_BYPASS) && d.s().effects_bypass && d.p().effectors.v[giOn] == 1);
	CHECK(d.Cmd(CMD_FX_RESET, FxBounce) && d.p().effectors.v[giOn] == 0);
	CHECK(d.Cmd(CMD_UNDO) && d.p().effectors.v[giOn] == 1 && d.p().effectors.v[giBounce] == 6);
	CHECK(!d.Cmd(CMD_FX_SET, giOn, 0, .5f));
	const STextRun* order = d.Text("Order");
	CHECK(order);
	if (order) d.Click(order->x + order->w * .5f, order->y + order->h * .5f);
	CHECK(d.sh.Panels().fx_group == FxGroups && d.Text("First applied to last applied"));
	CHECK(d.Text("Reflections") && d.Text("Earlier"));
	CHECK(FxOrderDefault(d.p().effectors));
	const STextRun* later = d.Text("Later");
	CHECK(later);
	if (later) d.Click(later->x + later->w * .5f, later->y + later->h * .5f);
	CHECK(FxLayerAt(d.p().effectors, 0) == FxLayerReflection);
	CHECK(d.Cmd(CMD_UNDO) && FxOrderDefault(d.p().effectors));
	CHECK(d.Cmd(CMD_FX_MOVE, 4, 0));
	CHECK(FxLayerAt(d.p().effectors, 0) == FxLayerCurves && FxLayerAt(d.p().effectors, 4) == FxLayerHDR);
	CHECK(!d.Cmd(CMD_FX_MOVE, -1, 0) && !d.Cmd(CMD_FX_MOVE, 0, 5) && !d.Cmd(CMD_FX_MOVE, 0, 0));
	CHECK(d.Cmd(CMD_UNDO) && FxOrderDefault(d.p().effectors));
	CHECK(d.Cmd(CMD_REDO) && FxLayerAt(d.p().effectors, 0) == FxLayerCurves);
	CHECK(d.Cmd(CMD_FX_ORDER_RESET) && FxOrderDefault(d.p().effectors));
	CHECK(!d.Cmd(CMD_FX_ORDER_RESET));
	CHECK(d.Cmd(CMD_UNDO) && FxLayerAt(d.p().effectors, 0) == FxLayerCurves);
	CHECK(d.p().effectors.v[giOn] == 1 && d.p().effectors.v[giBounce] == 6);
	d.Key("kF7"); d.Frame();
	CHECK(!d.s().effects_open);
	g_ed_extras = extras;
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);          // the arithmetic of the game
#endif
	setvbuf(stdout, 0, _IONBF, 0);        // a crash keeps what was printed
	MakeFakeAtlas(g_atlas);
	run("effects_panel", effects_panel);
	run("no_plugin", no_plugin);
	run("key_table", key_table);
	run("transport", transport);
	run("views", views);
	run("roll", roll);
	run("keys_and_shots", keys_and_shots);
	run("path_tools_and_files", path_tools_and_files);
	run("marks_and_ranges", marks_and_ranges);
	run("project_and_panels", project_and_panels);
	run("render_and_check", render_and_check);
	run("undo_of_each_edit", undo_of_each_edit);
	run("world_mouse_and_drags", world_mouse_and_drags);
	run("text_focus", text_focus);
	run("drawing", drawing);
	run("render_range_and_preset", render_range_and_preset);
	run("duration_scrub", duration_scrub);
	run("shot_in_out", shot_in_out);
	run("fov_double_click", fov_double_click);
	run("held_keys_and_gestures", held_keys_and_gestures);
	run("wheel_during_drag", wheel_during_drag);
	run("project_files", project_files);
	run("files_are_kept", files_are_kept);
	run("exact_times", exact_times);
	run("loop_whole_take", loop_whole_take);
	run("pages_and_panels", pages_and_panels);
	run("path_dialogs", path_dialogs);
	run("render_hides_world", render_hides_world);
	run("held_picture", held_picture);
	run("point_limit", point_limit);
	run("range_names", range_names);
	run("render_all_by_name", render_all_by_name);
	run("ranges_outside_take", ranges_outside_take);
	run("render_dialog_720", render_dialog_720);
	run("small_nits", small_nits);
	run("path_dialog_many_files", path_dialog_many_files);
	run("path_dialog_double_save", path_dialog_double_save);
	run("range_custom_undo", range_custom_undo);
	run("render_all_refused", render_all_refused);
	run("render_all_undo_told", render_all_undo_told);
	run("render_world_inert", render_world_inert);
	run("render_keys_during_job", render_keys_during_job);
	run("path_load_720", path_load_720);
	run("path_load_other_level", path_load_other_level);
	run("render_check", render_check);
	run("render_blur_row", render_blur_row);
	run("render_gamma_words", render_gamma_words);
	run("presets_of_the_user", presets_of_the_user);
	run("presets_file_unreadable", presets_file_unreadable);
	run("path_load_list_details", path_load_list_details);
	run("third_person_orbit", third_person_orbit);
	run("parity_top_bar", parity_top_bar);
	run("parity_close_question", parity_close_question);
	run("parity_outline_and_toasts", parity_outline_and_toasts);
	run("parity_path_and_keys", parity_path_and_keys);
	run("escape_with_alt", escape_with_alt);
	run("key_numbers_near_the_playhead", key_numbers_near_the_playhead);
	run("unshown_shot_is_not_clicked", unshown_shot_is_not_clicked);
	run("key_numbers_go_to_the_nearest", key_numbers_go_to_the_nearest);
	run("crowded_key_numbers_stand_still", crowded_key_numbers_stand_still);
	run("key_numbers_of_the_selected_shot", key_numbers_of_the_selected_shot);
	run("extras_pure", extras_pure);
	run("chosen_chips_filled", chosen_chips_filled);
	return finish();
}
