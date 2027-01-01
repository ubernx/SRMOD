// Standalone test of the panel of a plug-in in the demo editor (srm_demo/SRMEditorPlugin.h, ed/SrmEdPlugin, ed/SrmEdShell):
// the sample plug-in of plugin_sample/, compiled as C, in the shell over the fake model. From Git Bash at the root:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_plugin_test plugin_sample/plugin_sample.c"
//   intermediate/srm_tests_bin/srm_plugin_test/srm_plugin_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <float.h>
#include <xmmintrin.h>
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
#include "xrGame/srm_ui/SrmUiAtlas.inl"
#include "xrGame/srm_ui/SrmUiGdiFont.inl"          // behind the code of the editor: it brings <windows.h> and its macros
#include "srm_ui_test_util.h"
#include "srm_ui_real_atlas.h"
#include "srm_ed_fake_model.h"

using namespace srmd::ed;
using namespace srmui::ui;
using namespace srm_test;

extern "C" const SrmPluginPanel* SRM_PLUGIN_CALL srm_editor_plugin(uint32_t host_version);

// The numbers of a second compiler are the same (Win32, pack 8).
static_assert(sizeof(SrmPluginRect) == 16 && sizeof(SrmPluginFrame) == 64 && sizeof(SrmPluginDemo) == 40 && sizeof(SrmPluginHost) == 92 && sizeof(SrmPluginPanel) == 28, "layout of version 1");
static_assert(offsetof(SrmPluginFrame, real_time) == 24 && offsetof(SrmPluginFrame, mouse_x) == 48 && offsetof(SrmPluginDemo, length_us) == 32 && offsetof(SrmPluginHost, seek) == 76, "layout of version 1");

static const int64_t kSecond = 1000000;
static SAtlas g_atlas;
static std::vector<std::string> g_logged;
static std::string g_copied;
static void Logged(const char* text) { g_logged.push_back(text); }
static void Copied(const char* text) { g_copied = text; }
static void AreaCopied(const std::string& text) { g_copied = text; }
static const SEdPluginSystem kSystem = { Logged, Copied };

// File time runs twice as fast as demo time, as in a lockstep take of 120 pictures.
struct CPacedModel : CFakeModel
{
	int64_t DemoOfFile(int64_t file_us) const override { return file_us / 2; }
	int64_t FileOfDemo(int64_t demo_us) const override { return demo_us * 2; }
};

// A panel that writes down what the host tells it. In every call it changes the precision and the rounding of the x87 unit and
// of SSE; what the host has to give back is compared by the caller.
static SrmPluginFrame g_seen;
static const char* g_button = "stop";                            // the id of its button
static int g_frames, g_paused, g_resumed, g_closed, g_clicks, g_changes, g_tab, g_turn;
static bool g_cut_text;                                          // also draws a text that has no room
static const char* const kCutText = "a long line of text without any room in its place";
static void Careless() { _control87(_PC_53 | _RC_DOWN, _MCW_PC | _MCW_RC); _mm_setcsr(_mm_getcsr() | 0x8000 | 0x2000); }
static void* SRM_PLUGIN_CALL NotesOpen(const SrmPluginHost*, const SrmPluginDemo*) { Careless(); return &g_seen; }
static void SRM_PLUGIN_CALL NotesFrame(void*, const SrmPluginHost* h, const SrmPluginFrame* f)
{
	Careless();
	g_seen = *f;
	++g_frames;
	// Labels that change in every frame, as a count does while something works.
	char label[32], first[32], second[32];
	sprintf(label, "Stop %d %%", ++g_turn % 100);
	sprintf(first, "Findings %d", g_turn % 10);
	sprintf(second, "Files %d", g_turn % 10);
	const char* const labels[2] = { first, second };
	SrmPluginRect r = { f->panel.x0, f->panel.y0, f->panel.x0 + 120, f->panel.y0 + 32 };
	if (h->button(h->ctx, g_button, &r, label, 1)) ++g_clicks;
	r.y0 += 50; r.y1 += 50; r.x1 = f->panel.x1;
	if (h->tabs(h->ctx, "pages", &r, labels, 2, &g_tab)) ++g_changes;
	r.y0 += 50; r.y1 += 50; r.x1 = r.x0 + 60;
	if (g_cut_text) h->text(h->ctx, SRM_PLUGIN_FONT_SMALL, &r, -1, SRM_PLUGIN_TEXT, kCutText);
}
static void SRM_PLUGIN_CALL NotesPause(void*, int on) { Careless(); ++(on ? g_paused : g_resumed); }
static void SRM_PLUGIN_CALL NotesClose(void*) { Careless(); ++g_closed; }
static const SrmPluginPanel kNotes = { sizeof(SrmPluginPanel), SRM_PLUGIN_VERSION, "Notes", NotesOpen, NotesFrame, NotesPause, NotesClose };

struct SDrive
{
	CPacedModel m;
	CEdShell sh;
	SEdFrameIn in;
	SEdFrameOut out;
	double time;
	float x, y, width, height;
	SDrawLog log, overlay;

	SDrive(float w = 1920, float h = 1080) : time(10), x(-1), y(-1), width(w), height(h)
	{
		m.Show(20 * kSecond); while (m.Busy(0)) {}
		sh.SetAtlas(&g_atlas);
		sh.Open(m);
		Frame();
	}
	bool Load(const wchar_t* path = L"C:\\demos\\a.srdm")
	{
		SrmPluginDemo demo = {};
		demo.size = sizeof(demo);
		demo.path = path; demo.game_folder = L"C:\\game"; demo.policy_folder = L"";
		demo.length_us = 60 * kSecond;
		return sh.PluginOpen(srm_editor_plugin(SRM_PLUGIN_VERSION), demo, kSystem);
	}
	bool LoadNotes()
	{
		g_frames = g_paused = g_resumed = g_closed = g_clicks = g_changes = g_tab = 0;
		SrmPluginDemo demo = {};
		demo.size = sizeof(demo);
		return sh.PluginOpen(&kNotes, demo, kSystem);
	}
	void Blank()
	{
		memset(&in, 0, sizeof(in));
		in.ui = MakeInput(x, y, time);
		in.ui.mouse_valid = x >= 0;
		in.width = width; in.height = height; in.ui_scale = 1; in.render_aspect = 16.f / 9; in.real_dt = 1.f / 60;
	}
	void Go()
	{
		time += 1.0 / 60;
		in.ui.time = time;
		sh.Ui().Draw().SetLog(&log);
		sh.Ui().Overlay().SetLog(&overlay);
		sh.Frame(in, out);
	}
	void Frame() { Blank(); Go(); }
	void Key(const char* name) { Blank(); const char* names[1] = { name }; in.key_down = names; in.key_count = 1; Go(); Frame(); }
	void UiKey(EKey key) { Blank(); ::srm_test::Key(in.ui, key); Go(); }
	void Click(float px, float py)
	{
		x = px; y = py;
		Frame();
		Blank(); in.ui.down[0] = in.ui.pressed[0] = true; Go();
		Blank(); in.ui.released[0] = true; Go();
		Frame();
	}
	const STextRun* Text(const char* t) const { const STextRun* r = FindText(log, t); return r ? r : FindText(overlay, t); }
	bool Click(const char* t) { const STextRun* r = Text(t); if (!r) return false; Click(r->x + r->w * 0.5f, r->y + r->h * 0.5f); return true; }
	SEdState& s() { return sh.State(); }
};

static void opens_and_closes()
{
	g_logged.clear();
	SDrive d;
	CHECK(!d.Text("Sample"));
	CHECK(d.Load() && d.sh.Plugin().Loaded() && !d.sh.Plugin().Refused());
	CHECK(g_logged.size() == 1 && g_logged[0] == "the sample is open");
	d.Frame();
	CHECK(d.Text("Sample") && d.Text("Rows") && d.Text("Row 2") && d.Text("Wide"));
	const SEdPanelRects r = d.sh.Rects();
	CHECK(Width(r.plugin) == 420 && r.plugin.x1 == 1920 - 12 && r.world.x1 == r.plugin.x0 && Width(r.inspector) == 0);
	d.Key("kF8");
	CHECK(!d.s().plugin_open && !d.Text("Row 2") && d.Text("Sample") && Width(d.sh.Rects().plugin) == 0);        // the chip in the top bar stays
	CHECK(d.Click("Sample") && d.s().plugin_open && d.Text("Row 2"));
	d.Key("kTAB");
	CHECK(!d.Text("Row 2"));
	d.Key("kF8");
	CHECK(d.s().plugin_open && d.Text("Row 2") && !d.sh.Ctx().panels_hidden);
	CHECK(d.Click("Wide"));
	CHECK(d.s().plugin_wide && Width(d.sh.Rects().plugin) == 900 && d.Text("Narrow"));
	d.Key("kF7");                                                    // one of the two at a time
	CHECK(d.s().effects_open && !d.s().plugin_open && d.Text("WORLD EFFECTS"));
	d.Key("kF8");
	CHECK(!d.s().effects_open && d.s().plugin_open && !d.Text("WORLD EFFECTS"));
	d.Key("kI");
	CHECK(!d.s().plugin_open && d.s().show_inspector);
	d.sh.Close();
	d.sh.PluginClose();
	CHECK(!d.sh.Plugin().Loaded() && !d.s().plugin);
}

static void refuses()
{
	g_logged.clear();
	SDrive d;
	CHECK(d.Load(L"C:\\demos\\refuse.srdm") && d.sh.Plugin().Refused());
	d.Frame(); d.Frame();
	CHECK(d.Text("Sample") && d.Text("This demo cannot be shown here.") && !d.Text("Rows"));
	CHECK(g_logged.size() == 1);
	d.sh.PluginClose();
	SrmPluginPanel other = *srm_editor_plugin(SRM_PLUGIN_VERSION);
	SrmPluginDemo demo = {};
	other.version = 2;
	CHECK(!d.sh.PluginOpen(&other, demo, kSystem) && !d.s().plugin);
	other.version = 1; other.size = 8;
	CHECK(!d.sh.PluginOpen(&other, demo, kSystem) && !d.sh.PluginOpen(0, demo, kSystem));
	CHECK(!srm_editor_plugin(99));
}

static void rows_seek()
{
	SDrive d;
	d.Load(); d.Frame();
	CHECK(d.Click("Row 5"));
	CHECK(d.s().play.t_us == 2 * kSecond);                          // four seconds of file time
	for (int i = 0; i < 60; ++i) d.Frame();
	CHECK(d.Text("Go there"));                                       // the tooltip of the row
	// The wheel over the list moves it, and what is cut away cannot be clicked.
	const SRect panel = d.sh.Rects().plugin;
	d.x = panel.x0 + 60; d.y = panel.y0 + 300;
	const float before = d.Text("Row 7")->y;
	d.Blank(); d.in.ui.wheel = -1; d.Go(); d.Frame();
	CHECK(d.Text("Row 7") && d.Text("Row 7")->y < before);
	d.sh.PluginClose();
}

static void text_is_copied()
{
	SetClipboardHooks(0, AreaCopied);
	SDrive d;
	d.Load(); d.Frame();
	CHECK(d.Click("Text"));
	CHECK(d.Text("setting_001 0") && !d.Text("setting_120 3"));
	CHECK(d.Click("Show line 120"));
	d.Frame();
	const STextRun* line = d.Text("setting_120 3");
	CHECK(line);
	g_copied.clear();
	if (line) d.Click(line->x + 20, line->y + 4);
	CHECK(d.sh.Ui().KeysTaken());
	const int64_t at = d.s().play.t_us;
	d.Blank(); { const char* key = "kSPACE"; d.in.key_down = &key; d.in.key_count = 1; d.Go(); }
	CHECK(d.s().play.t_us == at && !d.s().play.playing);            // the keys belong to the area
	d.UiKey(eKeySelectAll); d.UiKey(eKeyCopy);
	CHECK(g_copied.size() > 2000 && !g_copied.compare(0, 14, "setting_001 0\n"));
	d.Blank(); { const char* key = "kESCAPE"; d.in.key_down = &key; d.in.key_count = 1; ::srm_test::Key(d.in.ui, eKeyEscape); d.Go(); }
	d.Frame();
	CHECK(!d.sh.Ui().KeysTaken() && d.s().dialog == eDialogNone);    // that Esc opened no menu
	d.Key("kSPACE");
	CHECK(d.s().play.playing);
	d.sh.PluginClose();
	SetClipboardHooks(0, 0);
}

static void widgets()
{
	SDrive d;
	d.Load(); d.Frame();
	CHECK(d.Click("Widgets"));
	char times[64];
	SEdInfo info = {};
	d.m.Info(info);
	sprintf(times, "%d of %d ms", int(d.s().play.t_us / 500), int(info.length_us / 500));      // file time: twice as fast
	CHECK(d.s().play.t_us > 0 && d.Text(times) && d.Text("Type here"));
	g_copied.clear();
	CHECK(d.Click("Copy") && g_copied == "copied by the sample\nin two lines");
	CHECK(d.Click("Message"));
	d.Frame();
	CHECK(d.sh.Toasts().size() == 1 && d.sh.Toasts()[0].text == "A message of the sample" && d.sh.Toasts()[0].kind == 0);
	CHECK(d.Click("Type here"));
	d.Blank(); ::srm_test::Type(d.in.ui, "abc"); d.Go();
	d.UiKey(eKeyEnter); d.Frame();
	CHECK(d.Text("abc"));
	// The clip that the sample leaves open does not reach the rest of the editor.
	CHECK(d.sh.Ui().Toolkit().clips.empty());
	d.Key("kF8");
	CHECK(d.Text("Effects"));
	d.sh.PluginClose();
}

static unsigned short ControlWord() { unsigned short w; __asm fnstcw w
	return w; }

static void calls_and_words()
{
	// The precision of the game, which is not the one of the plug-in, whatever this test is built with.
	const unsigned was = _control87(0, 0);
	_control87(_PC_24 | _RC_NEAR, _MCW_PC | _MCW_RC);
	const unsigned sse = _mm_getcsr() & ~0x3Fu;                      // without the marks of past calculations
	const unsigned short x87 = ControlWord();
	const auto kept = [&] { return ControlWord() == x87 && (_mm_getcsr() & ~0x3Fu) == sse; };
	{
		SDrive d;
		CHECK(d.LoadNotes()); CHECK(kept());
		d.Frame(); CHECK(g_frames == 1); CHECK(kept());
		CHECK(g_seen.file_us == d.s().play.t_us * 2 && g_seen.file_us > 0);
		SEdInfo info = {};
		d.m.Info(info);
		CHECK(g_seen.length_us == info.length_us * 2);
		CHECK(!g_seen.mouse_in_panel);
		d.x = g_seen.panel.x0 + 50; d.y = g_seen.panel.y0 + 200; d.Frame();
		CHECK(g_seen.mouse_in_panel == 1 && g_seen.mouse_x == d.x && g_seen.mouse_y == d.y);
		d.x = g_seen.panel.x0 - 50; d.Frame();
		CHECK(!g_seen.mouse_in_panel);
		d.x = g_seen.panel.x0 + 50;
		d.s().dialog = eDialogRender; d.Frame(); d.Frame();
		CHECK(!g_seen.mouse_in_panel);
		d.s().dialog = eDialogNone; d.Frame();
		d.sh.Plugin().Pause(false);
		CHECK(!g_paused && !g_resumed);
		d.sh.Plugin().Pause(true); CHECK(kept()); d.sh.Plugin().Pause(true);                      // a render job
		CHECK(g_paused == 1 && !g_resumed);
		d.sh.Plugin().Pause(false); d.sh.Plugin().Pause(false);
		CHECK(g_paused == 1 && g_resumed == 1);
		CHECK(!g_closed);
		d.sh.PluginClose(); CHECK(g_closed == 1); CHECK(kept());
		d.sh.PluginClose(); CHECK(g_closed == 1);
	}
	_control87(was, _MCW_PC | _MCW_RC);
}

// A label may change between the press and the release: the id is what counts.
static void labels_change()
{
	SDrive d;
	d.LoadNotes(); d.Frame();
	const float x = g_seen.panel.x0, y = g_seen.panel.y0;
	for (int i = 0; i < 10; ++i) d.Click(x + 40, y + 16);
	CHECK(g_clicks == 10);
	const STextRun* files = 0;
	for (size_t i = 0; i < d.log.texts.size(); ++i) if (!d.log.texts[i].text.compare(0, 6, "Files ")) files = &d.log.texts[i];
	CHECK(files);
	if (files) d.Click(files->x + 5, files->y + 5);
	CHECK(g_tab == 1 && g_changes == 1);
	d.sh.PluginClose();
}

// The ids of the plug-in are its own: one that the host uses for its button in the title takes nothing from either.
static void ids_of_the_host()
{
	const char* const ids[2] = { "Wide", "Narrow" };
	for (int wide = 0; wide < 2; ++wide)
	{
		SDrive d;
		g_button = ids[wide];
		d.LoadNotes();
		d.s().plugin_wide = wide != 0;
		d.Frame(); d.Frame();
		for (int i = 0; i < 10; ++i) d.Click(g_seen.panel.x0 + 40, g_seen.panel.y0 + 16);
		CHECK(g_clicks == 10 && d.s().plugin_wide == (wide != 0));
		CHECK(d.Click(ids[wide]) && d.s().plugin_wide == !wide && g_clicks == 10);
		d.sh.PluginClose();
	}
	g_button = "stop";
}

// A message of the editor and one of the plug-in, whole beside the panel in both widths.
static void messages_are_whole()
{
	const char* const own = "Not saved: 01020304_run is there and another program holds it";
	const float sizes[][2] = { { 1920, 1080 }, { 1280, 720 }, { 1024, 768 }, { 2560, 1440 } };
	for (const auto& size : sizes)
		for (int wide = 0; wide < 2; ++wide)
		{
			SDrive d(size[0], size[1]);
			d.Load();
			d.s().plugin_wide = wide != 0;
			d.Frame();
			SEdMessage message;
			message.text = own; message.kind = 1;
			d.sh.Ctx().messages.push_back(message);
			d.Click("Widgets"); d.Click("Message");
			for (int i = 0; i < 30; ++i) d.Frame();
			const STextRun* both[2] = { d.Text(own), d.Text("A message of the sample") };
			// Beside the panels where there is room, over them where there is not.
			const SRect in = size[0] >= 1920 ? d.sh.Rects().world : d.sh.Rects().screen;
			for (int i = 0; i < 2; ++i)
			{
				CHECK(both[i]);
				if (both[i]) CHECK(both[i]->x >= in.x0 && both[i]->x + both[i]->w <= in.x1);
				if (!both[i]) printf("  %.0f x %.0f, wide %d, message %d\n", size[0], size[1], wide, i);
			}
			d.sh.PluginClose();
		}
}

// A message without room in the world stands in the middle of the screen; when it is gone, a short one is in the middle of the world.
static void a_message_that_is_gone_moves_nothing()
{
	const std::string wordy = "The range 01020304_run was not rendered: the folder demos\\renders cannot be written, another program holds it open";
	const char* const brief = "Saved as 01020304_run";
	const float sizes[][2] = { { 1920, 1080 }, { 1280, 720 } };
	for (const auto& size : sizes)
	{
		SDrive d(size[0], size[1]);
		d.Load();
		d.s().plugin_wide = true;
		d.Frame();
		const SRect world = d.sh.Rects().world, screen = d.sh.Rects().screen;
		SEdMessage message;
		message.kind = 0;
		message.text = wordy;
		d.sh.Ctx().messages.push_back(message);
		for (int i = 0; i < 30; ++i) d.Frame();
		const STextRun* t = d.Text(wordy.c_str());
		CHECK(t && fabsf(t->x + t->w * 0.5f - (screen.x0 + screen.x1) * 0.5f) < 12);      // the dot before the text moves it a little
		d.time += 20;
		message.text = brief;
		d.sh.Ctx().messages.push_back(message);
		for (int i = 0; i < 30; ++i) d.Frame();
		t = d.Text(brief);
		CHECK(!d.Text(wordy.c_str()) && t);
		CHECK(t && t->x >= world.x0 && t->x + t->w <= world.x1 && fabsf(t->x + t->w * 0.5f - (world.x0 + world.x1) * 0.5f) < 12);
		d.sh.PluginClose();
	}
}

// Everything that a number field of the render dialog can change.
static std::string Numbers(SDrive& d)
{
	std::string all;
	EdProjectWrite(d.sh.Project(), all);
	const std::vector<SEdRenderCustom>& custom = d.sh.Ctx().render_custom;
	if (!custom.empty()) all.append((const char*)&custom[0], custom.size() * sizeof(custom[0]));
	return all;
}

// The wheel at every place of the render dialog: how often a number changes, and how often the list behind it moves.
static void wheel_under_a_page(bool plugin, float w, float h, std::vector<int>& numbers, int& moved)
{
	SDrive d(w, h);
	SEdRange range = {};
	strcpy(range.name, "one"); range.t_in = 10 * kSecond; range.t_out = 20 * kSecond;
	d.sh.Project().ranges.push_back(range);
	if (plugin) { d.Load(); d.s().plugin_wide = true; d.Frame(); }
	const STextRun* row = d.Text("Row 7");
	const float at = row ? row->y : 0;
	d.Key("kF5");
	moved = 0;
	int place = 0;
	for (d.y = h * 0.2f; d.y < h * 0.8f; d.y += 29)
		for (d.x = w * 0.2f; d.x < w * 0.8f; d.x += 59, ++place)
		{
			d.Frame(); d.Frame();
			const std::string before = Numbers(d);
			d.Blank(); d.in.ui.wheel = -1; d.Go(); d.Frame();
			if (Numbers(d) != before) numbers.push_back(place);
			row = d.Text("Row 7");
			if (plugin && (!row || row->y != at)) { ++moved; d.sh.Ui().Toolkit().scroll_y.clear(); d.Frame(); }
		}
	d.sh.PluginClose();
}

static void the_wheel_belongs_to_the_page()
{
	const float sizes[][2] = { { 1920, 1080 }, { 1280, 720 }, { 1024, 768 } };
	for (const auto& size : sizes)
	{
		std::vector<int> without, with;
		int none = 0, moved = 0;
		wheel_under_a_page(false, size[0], size[1], without, none);
		wheel_under_a_page(true, size[0], size[1], with, moved);
		CHECK(!without.empty() && without == with && !moved);
		printf("  %.0f x %.0f: a number changes at %d places, with the plug-in at %d; the list moves at %d\n", size[0], size[1], (int)without.size(), (int)with.size(), moved);
	}
}

// Every action of the key page has its row, also on a small screen. With the font of the game: the one of the fake atlas is
// lower, and there the rows have room in any case.
static void help_is_whole()
{
	const float sizes[][2] = { { 1920, 1080 }, { 1366, 768 }, { 1280, 720 }, { 1024, 768 }, { 800, 600 } };
	for (const auto& size : sizes)
		for (int plugin = 0; plugin < 2; ++plugin)
		{
			SDrive d(size[0], size[1]);
			const SAtlas* atlas = RealAtlas(DrawScale(size[1], 1));
			CHECK(atlas);
			if (atlas) d.sh.SetAtlas(atlas);
			if (plugin) d.Load();
			d.s().dialog = eDialogHelp; d.Frame(); d.Frame();
			float bottom = 0;
			int rows = 0;
			const STextRun* above = 0;
			for (size_t i = 0; i < d.log.texts.size(); ++i)
				if (!d.log.texts[i].text.compare(0, 13, "Every key but")) bottom = d.log.texts[i].y;
			for (int a = 0; a < (plugin ? eActCount : (int)eActPlugin); ++a)
			{
				if (a == eActCheck && !g_ed_extras) continue;
				const std::string title = EdActions().actions[a].title;
				const STextRun* t = 0;
				for (size_t i = d.log.texts.size(); i-- > 0 && !t;)               // the page is drawn last
				{
					const std::string& s = d.log.texts[i].text;              // whole, or cut with an ellipsis
					if (s == title || (s.size() > 6 && s[s.size() - 1] == widgets_detail::kEllipsis && !title.compare(0, s.size() - 1, s, 0, s.size() - 1))) t = &d.log.texts[i];
				}
				CHECK(t);
				if (!t) { printf("  %.0f x %.0f: no row for %s\n", size[0], size[1], EdActions().actions[a].title); continue; }
				++rows;
				CHECK(t->y + t->h <= bottom + 1);
				if (size[1] >= 720 && above && above != t && above->x == t->x) CHECK(t->y >= above->y + above->h);       // no line over another
				above = t;
			}
			CHECK(rows > 60);
			if (!plugin) CHECK(!d.Text("Panel of the plug-in"));
			if (plugin) d.sh.PluginClose();
		}
}

// Under a page of the editor the panel is there and takes nothing.
static void under_a_page()
{
	SDrive d;
	d.Load(); d.Frame();
	const STextRun* row = d.Text("Row 5");
	CHECK(row);
	const float x = row ? row->x + 5 : 0, y = row ? row->y + 5 : 0;
	const int64_t at = d.s().play.t_us;
	d.Key("kF5");
	CHECK(d.s().dialog == eDialogRender && d.Text("Row 5"));
	d.Click(x, y);
	CHECK(d.s().play.t_us == at);
	const float list_y = d.Text("Row 5")->y;
	d.Blank(); d.in.ui.wheel = -1; d.Go(); d.Frame();
	CHECK(d.Text("Row 5") && d.Text("Row 5")->y == list_y);
	// What lies under the page shows no tooltip over it: neither a cut text nor a button of the title.
	d.s().dialog = eDialogNone; d.Frame();
	const SRect panel = d.sh.Rects().plugin;
	for (int page = 0; page < 2; ++page)
	{
		d.s().dialog = page ? eDialogHelp : eDialogNone;
		d.x = panel.x1 - 28; d.y = panel.y0 + 28;                    // the close button
		for (int i = 0; i < 60; ++i) d.Frame();
		CHECK((d.Text("Close (F8)") != 0) == !page);
	}
	d.sh.PluginClose();
	{
		SDrive cut;
		cut.LoadNotes();
		g_cut_text = true;
		for (int page = 0; page < 2; ++page)
		{
			cut.s().dialog = page ? eDialogHelp : eDialogNone;
			cut.Frame();
			cut.x = g_seen.panel.x0 + 20; cut.y = g_seen.panel.y0 + 110;
			for (int i = 0; i < 60; ++i) cut.Frame();
			CHECK((FindText(cut.overlay, kCutText) != 0) == !page);
		}
		g_cut_text = false;
		cut.sh.PluginClose();
	}
	// The help names the key only now.
	SDrive e;
	e.Load(); e.Frame();
	e.s().dialog = eDialogHelp; e.Frame();
	CHECK(e.Text("Panel of the plug-in") && e.Text("F8"));
	e.sh.PluginClose();
}

static void small_screens()
{
	const float sizes[][2] = { { 1280, 720 }, { 1024, 768 }, { 800, 600 }, { 2560, 1440 }, { 3440, 1440 } };
	for (const auto& size : sizes)
		for (int wide = 0; wide < 2; ++wide)
		{
			SDrive d(size[0], size[1]);
			d.Load();
			d.s().plugin_wide = wide != 0;
			d.Frame(); d.Frame();
			const SEdPanelRects& r = d.sh.Rects();
			CHECK(r.plugin.x1 <= size[0] && Width(r.plugin) >= 200 * 0.5f && r.world.x1 >= r.world.x0 && r.plugin.x0 >= r.outline.x1);
			CHECK(d.Text("Row 2"));
			for (size_t i = 0; i < d.log.texts.size(); ++i)
				if (!d.log.texts[i].text.compare(0, 4, "Row ")) CHECK(d.log.texts[i].clip.x1 <= r.plugin.x1 && d.log.texts[i].clip.x0 >= r.plugin.x0);
			d.sh.PluginClose();
		}
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	MakeFakeAtlas(g_atlas);
	run("opens_and_closes", opens_and_closes);
	run("refuses", refuses);
	run("rows_seek", rows_seek);
	run("text_is_copied", text_is_copied);
	run("widgets", widgets);
	run("calls_and_words", calls_and_words);
	run("labels_change", labels_change);
	run("ids_of_the_host", ids_of_the_host);
	run("messages_are_whole", messages_are_whole);
	run("a_message_that_is_gone_moves_nothing", a_message_that_is_gone_moves_nothing);
	run("under_a_page", under_a_page);
	run("the_wheel_belongs_to_the_page", the_wheel_belongs_to_the_page);
	run("help_is_whole", help_is_whole);
	run("small_screens", small_screens);
	return finish();
}
