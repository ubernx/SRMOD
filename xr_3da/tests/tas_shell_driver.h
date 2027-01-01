// Drives the editor shell (ui/TasEdShell.h) one frame at a time over the fake model, for the shell's
// unit test (tas_shell_test.cpp) and the preview tool's session pages: synthetic SShellInput frames
// on a 60 Hz clock, clicks and drags of the pointer, keys by their bind names, and the ideal
// session of the brief of Task 9 as a sequence of steps. Include the front end's .inl files and
// tas_fake_model.h first.
#pragma once

#include <math.h>
#include <string.h>
#include <string>
#include <vector>
#include "ui/TasEdShell.h"

namespace tas_shell {

using namespace tased;
using namespace tased::ui;

struct SDriver {
	CEditorShell shell; CFakeModel* model; CFakeWorld world; SKeyTable keys; const SAtlas* atlas;
	float w, h, scale; double time; SShellOutput out; SDrawLog log, overlay_log; bool logging;
	float mx, my;                       // where the pointer was left
	SDriver(CFakeModel* m, const SAtlas* a, float width = 1920, float height = 1080) : model(m), atlas(a), w(width), h(height), scale(DrawScale(height, 1)), time(1), logging(true), mx(width * 0.5f), my(height * 0.5f)
	{
		DefaultKeys(keys);
		shell.Attach(model, &world, &keys);
		memset(&out, 0, sizeof(out));
	}
	SShellInput Input(float x, float y) const
	{
		SShellInput in;
		memset(&in, 0, sizeof(in));
		in.ui.mouse_x = x; in.ui.mouse_y = y; in.ui.mouse_valid = x >= 0 && y >= 0;
		in.ui.screen_w = w; in.ui.screen_h = h; in.ui.scale = scale;
		return in;
	}
	void Frame(SShellInput in)
	{
		model->FrameTick();                 // the session's timing of the fake model (a seek lands, a live run goes on); nothing while it is off
		in.ui.time = time; time += 1.0 / 60;
		in.ui.screen_w = w; in.ui.screen_h = h; in.ui.scale = scale;
		if (logging) { shell.Context().Draw().SetLog(&log); shell.Context().Overlay().SetLog(&overlay_log); }
		float actor[3] = { 0, 0, 0 }; float yaw = 0, pitch = 0;
		if (model->SampleCount())
		{
			const size_t t = model->Playhead() < model->SampleCount() ? model->Playhead() : model->SampleCount() - 1;
			const SSample& s = model->Sample(t);
			for (int k = 0; k < 3; ++k) actor[k] = s.pos[k];
			yaw = s.yaw; pitch = s.pitch;
		}
		shell.Frame(in, atlas, actor, yaw, pitch, out);
	}
	void Idle(int frames = 1) { for (int i = 0; i < frames; ++i) Frame(Input(mx, my)); }
	void MoveTo(float x, float y) { mx = x; my = y; Frame(Input(x, y)); }
	void Click(float x, float y, bool shift = false)
	{
		mx = x; my = y;
		SShellInput in = Input(x, y); in.ui.shift = shift; Frame(in);
		in = Input(x, y); in.ui.shift = shift; in.ui.down[0] = in.ui.pressed[0] = true; Frame(in);
		in = Input(x, y); in.ui.shift = shift; in.ui.released[0] = true; Frame(in);
		in = Input(x, y); Frame(in);
	}
	void Click(const SRect& r) { Click(floorf((r.x0 + r.x1) * 0.5f), floorf((r.y0 + r.y1) * 0.5f)); }
	// Press at (x0, y0), move to (x1, y1) in steps, hold there a frame, release.
	void Drag(float x0, float y0, float x1, float y1, int steps = 8, bool shift = false)
	{
		Frame(Input(x0, y0));
		for (int k = 0; k <= steps + 2; ++k)
		{
			const float t = k == 0 ? 0.f : k > steps ? 1.f : (float)k / steps;
			SShellInput in = Input(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t);
			in.ui.shift = shift;
			if (k == 0) { in.ui.down[0] = in.ui.pressed[0] = true; }
			else if (k <= steps + 1) in.ui.down[0] = true;
			else in.ui.released[0] = true;
			Frame(in);
		}
		mx = x1; my = y1;
		Frame(Input(x1, y1));
	}
	// A key pressed this frame (and held), with its toolkit key when it has one.
	void Key(const char* name, bool ctrl = false, EKey ui_key = eKeyNone, const char* text = 0)
	{
		SShellInput in = Input(mx, my);
		in.keys_pressed[0] = name; in.keys_pressed_count = 1;
		in.keys_held[0] = name; in.keys_held_count = 1;
		in.ui.ctrl = ctrl;
		if (ui_key != eKeyNone) { in.ui.keys[0] = ui_key; in.ui.key_count = 1; }
		if (text) { strncpy(in.ui.text, text, sizeof(in.ui.text) - 1); }
		Frame(in);
		Frame(Input(mx, my));
	}
	void Escape() { Key("kESCAPE", false, eKeyEscape); }

	// Lookups.
	int RowIndex(int node) const { const std::vector<SNodeView>& r = shell.Rows(); for (size_t i = 0; i < r.size(); ++i) if (r[i].node == node) return (int)i; return -1; }
	const SNodeView* Row(int node) const { const int i = RowIndex(node); return i < 0 ? 0 : &shell.Rows()[i]; }
	int RowNodeWith(const char* title, const char* detail_part = "") const
	{
		const std::vector<SNodeView>& r = shell.Rows();
		for (size_t i = 0; i < r.size(); ++i) if (r[i].title == title && r[i].detail.find(detail_part) != std::string::npos) return r[i].node;
		return -1;
	}
	bool TileRect(int element, SRect& out_r) const
	{
		const SPanelState& s = PanelState();
		for (size_t i = 0; i < s.pal_tile_ids.size(); ++i) if (s.pal_tile_ids[i] == element) { out_r = s.pal_tile_rects[i]; return true; }
		return false;
	}
	bool ScreenOf(const float p[3], float& x, float& y)
	{
		SWorldFrame fr; shell.WorldFrame(fr);
		SVec v = { p[0], p[1], p[2] };
		float d;
		return Project(Mul(fr.view, fr.proj), v, fr.screen_w, fr.screen_h, x, y, d);
	}
	// A text drawn into a rectangle in the last frame (the 2D list or the overlay); its centre.
	bool TextAt(const char* text, const SRect& in_r, float& x, float& y, bool overlay = false) const
	{
		const SDrawLog& l = overlay ? overlay_log : log;
		for (size_t i = 0; i < l.texts.size(); ++i)
		{
			const STextRun& t = l.texts[i];
			if (t.text != text) continue;
			const float cx = (t.ink.x0 + t.ink.x1) * 0.5f, cy = (t.ink.y0 + t.ink.y1) * 0.5f;
			if (cx < in_r.x0 || cx > in_r.x1 || cy < in_r.y0 || cy > in_r.y1) continue;
			x = floorf(cx); y = floorf(cy);
			return true;
		}
		return false;
	}
	unsigned PathHash() const
	{
		unsigned hsh = 2166136261u;
		for (size_t i = 0; i < model->SampleCount(); i += 7)
		{
			const SSample& s = model->Sample(i);
			for (int k = 0; k < 3; ++k) { unsigned b; memcpy(&b, &s.pos[k], 4); hsh = (hsh ^ b) * 16777619u; }
		}
		return hsh ^ (unsigned)model->SampleCount();
	}
};

// The ideal session (brief of Task 9, Step 1), one step per call, 1 to 8:
// 1 the opening (the camera glides from the actor's eyes to the follow camera), 2 the script's nodes
// after the start cleared through Ctrl+A and the menu, 3 a Gate dragged from the palette onto the
// trail in front of the actor, 4 the gate selected by a click on its outline row, 5 Strafe jump
// (side right) dragged from the Macros tab onto that row, 6 Forward and Right set on the key pad
// (a key already held is left alone), 7 the yaw dial turned by 20 degrees, 8 played from the start
// for a second. The tabs and the Macros strip's side are clicked as a user clicks them.
// FALSE when the step could not find what it needs on the screen (why in out_why).
inline bool IdealStep(SDriver& d, int step, std::string& out_why)
{
	switch (step)
	{
	case 1:
		d.mx = d.w * 0.8f; d.my = d.h * 0.62f;                     // the pointer rests on empty ground, off the route
		d.Idle(90);
		return true;
	case 2:
	{
		d.Key("kA", true);
		d.Escape();
		float x, y;
		if (!d.TextAt("Clear script (keep start)", MakeRect(0, 0, d.w, d.h), x, y, true)) { out_why = "no menu item Clear script"; return false; }
		d.Click(x, y);
		d.MoveTo(d.w * 0.5f, d.h * 0.45f);
		d.Idle(10);
		return true;
	}
	case 3:
	{
		float tx, ty;
		if (!d.TextAt("Triggers", d.shell.Rects().palette, tx, ty)) { out_why = "no Triggers tab"; return false; }
		d.Click(tx, ty);
		d.Idle(2);
		SRect tile;
		if (!d.TileRect(eElGate, tile)) { out_why = "no Gate tile"; return false; }
		if (d.model->SampleCount() < 200) { out_why = "no path in front of the actor"; return false; }
		const SSample& s = d.model->Sample(150);
		float x, y;
		if (!d.ScreenOf(s.pos, x, y) || !Contains(d.shell.Rects().world, x, y)) { out_why = "the trail at tick 150 is not in the world view"; return false; }
		d.Drag(floorf((tile.x0 + tile.x1) * 0.5f), floorf((tile.y0 + tile.y1) * 0.5f), floorf(x), floorf(y), 12);
		d.MoveTo(d.w * 0.5f, d.h * 0.3f);
		d.Idle(10);
		return true;
	}
	case 4:
	{
		d.Idle(1);
		float x, y;
		if (!d.TextAt("Gate", d.shell.Rects().outline, x, y)) { out_why = "no Gate row in the outline"; return false; }
		d.Click(x, y);
		d.Idle(5);
		return true;
	}
	case 5:
	{
		float tx, ty;
		if (!d.TextAt("Macros", d.shell.Rects().palette, tx, ty)) { out_why = "no Macros tab"; return false; }
		d.Click(tx, ty);
		d.Idle(2);
		if (!d.TextAt("Right", d.shell.Rects().palette, tx, ty)) { out_why = "no side Right on the Macros strip"; return false; }
		d.Click(tx, ty);
		d.Idle(2);
		if (d.shell.View().jump_side != 2) { out_why = "the strip's Right did not set the side"; return false; }
		SRect tile;
		if (!d.TileRect(eElStrafeJump, tile)) { out_why = "no Strafe jump tile"; return false; }
		float x, y;
		if (!d.TextAt("Gate", d.shell.Rects().outline, x, y)) { out_why = "no Gate row in the outline"; return false; }
		d.Drag(floorf((tile.x0 + tile.x1) * 0.5f), floorf((tile.y0 + tile.y1) * 0.5f), x, y, 12);
		d.MoveTo(d.w * 0.5f, d.h * 0.3f);
		d.Idle(10);
		return true;
	}
	case 6:
	{
		d.Idle(1);
		const std::vector<int>& sel = d.shell.View().selected_nodes;
		if (sel.empty()) { out_why = "nothing selected"; return false; }
		const SNodeView* row = d.Row(sel[0]);
		if (!row) { out_why = "the selection is no row"; return false; }
		// The key pad shows the state in force; a key that is held already stays as it is.
		std::vector<SNode> nodes; std::vector<SNodeState> states;
		BuildNodes(d.model->Document(), nodes); DeriveStates(d.model->Document(), nodes, states);
		const int at = row->is_jump ? row->takeoff_node : row->node;
		const unsigned holds = at >= 0 && at < (int)states.size() ? states[at].holds : 0;
		const SPanelState& s = PanelState();
		if (!(holds & (1u << (tasg::opHoldForward - 1)))) { d.Click(s.ins_keys[0]); d.Idle(3); }
		if (!(holds & (1u << (tasg::opHoldMoveRight - 1)))) { d.Click(PanelState().ins_keys[3]); d.Idle(3); }
		d.MoveTo(d.w * 0.5f, d.h * 0.3f);
		d.Idle(5);
		return true;
	}
	case 7:
	{
		d.Idle(1);
		const SRect dial = PanelState().ins_dial;
		if (Width(dial) <= 0) { out_why = "no dial"; return false; }
		float yaw = 0;
		// The dial shows the yaw in force: read it from what it wrote in its middle.
		const float cx = (dial.x0 + dial.x1) * 0.5f, cy = (dial.y0 + dial.y1) * 0.5f;
		bool found = false;
		for (size_t i = 0; i < d.log.texts.size() && !found; ++i)
		{
			const STextRun& t = d.log.texts[i];
			if (t.ink.x0 >= dial.x0 && t.ink.x1 <= dial.x1 && t.ink.y0 >= dial.y0 && t.ink.y1 <= dial.y1 && fabsf((t.ink.x0 + t.ink.x1) * 0.5f - cx) < Width(dial) * 0.25f) { yaw = (float)atof(t.text.c_str()); found = true; }
		}
		if (!found) { out_why = "no yaw value in the dial"; return false; }
		const float radius = (dial.x1 - dial.x0) * 0.3f, kDeg = 3.14159265f / 180.f;
		const float a0 = yaw * kDeg, a1 = (yaw + 20.f) * kDeg;
		d.Drag(cx + sinf(a0) * radius, cy - cosf(a0) * radius, cx + sinf(a1) * radius, cy - cosf(a1) * radius, 10);
		d.MoveTo(d.w * 0.5f, d.h * 0.3f);
		d.Idle(5);
		return true;
	}
	case 8:
		d.Key("kHOME");
		d.Key("kSPACE");
		for (int i = 0; i < 60; ++i) { d.model->AdvancePlay(2); d.Idle(1); }      // a second of play at 1x, 60 frames
		return true;
	}
	out_why = "no such step";
	return false;
}

}   // namespace tas_shell
