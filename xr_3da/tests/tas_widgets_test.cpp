// Standalone unit test of the TAS editor toolkit's context and widgets (not part of any vcxproj).
// Build:
//   build_test.bat tas_widgets_test      (writes intermediate\tas_tests_bin\tas_widgets_test.exe)
// Every test drives a context with synthetic input, frame by frame, over the fake atlas of
// tas_test_util.h. The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "ui/TasUiDraw.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "ui/TasUiAtlas.inl"
#include "ui/TasUiGdiFont.inl"          // last of the toolkit: it brings <windows.h> and its macros
#include <map>
#include "tas_test_util.h"
#include "tas_real_atlas.h"          // RealAtlas: the preview tool's atlas through GDI

using namespace tased::ui;
using namespace tas_test;

static SAtlas g_atlas;

// One frame of a button at (100, 100, 120 by 32); returns what the button returned.
static bool ButtonFrame(CContext& c, const SInput& in)
{
	c.BeginFrame(in, &g_atlas);
	bool fired = Button(c, MakeRect(100, 100, 120, 32), "Save");
	c.EndFrame();
	return fired;
}

static void button_fires_once_on_release_inside()
{
	CContext c;
	SInput in = MakeInput(150, 110, 0);
	CHECK(!ButtonFrame(c, in));                                        // hover
	in = MakeInput(150, 110, 0.1); Press(in);
	CHECK(!ButtonFrame(c, in));                                        // the press does not fire
	CHECK(c.Active(c.MakeId("Save")));
	in = MakeInput(160, 112, 0.2); Hold(in);
	CHECK(!ButtonFrame(c, in));                                        // nor does holding it
	in = MakeInput(160, 112, 0.3); Release(in);
	CHECK(ButtonFrame(c, in));                                         // the release inside does
	CHECK(!c.Active(c.MakeId("Save")));
	in = MakeInput(160, 112, 0.4);
	CHECK(!ButtonFrame(c, in));                                        // once
	in = MakeInput(160, 112, 0.5); Release(in);
	CHECK(!ButtonFrame(c, in));                                        // a release without a press is nothing

	// A press inside and a release outside: nothing.
	in = MakeInput(150, 110, 0.6); Press(in); ButtonFrame(c, in);
	in = MakeInput(400, 400, 0.7); Hold(in); ButtonFrame(c, in);
	in = MakeInput(400, 400, 0.8); Release(in);
	CHECK(!ButtonFrame(c, in));

	// A disabled button never fires.
	for (int frame = 0; frame < 3; ++frame)
	{
		in = MakeInput(150, 110, 1 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Release(in);
		c.BeginFrame(in, &g_atlas);
		CHECK(!Button(c, MakeRect(100, 100, 120, 32), "Off", kWidget, kText, false));
		c.EndFrame();
	}
}

// Widgets inside PushDisabled .. PopDisabled: no click, no focus, no drag; drawn dimmed; the reason
// is the tooltip under the pointer.
static void disabled_scope_takes_nothing()
{
	CContext c;
	float value = 5.f;
	std::string text = "abc";
	unsigned enabled_alpha = 0, disabled_alpha = 0;
	for (int pass = 0; pass < 2; ++pass)
	{
		const bool off = pass == 1;
		bool fired = false;
		for (int frame = 0; frame < 6; ++frame)
		{
			SInput in = MakeInput(150, 110, pass * 10 + frame * 0.1);
			if (frame == 1 || frame == 4) Press(in);
			if (frame == 4) in.double_click = true;
			if (frame == 2 || frame == 5) Release(in);
			c.BeginFrame(in, &g_atlas);
			if (off) c.PushDisabled("the script is read-only");
			const size_t first = c.Draw().Vertices().size();
			fired |= Button(c, MakeRect(100, 100, 120, 32), "Save");
			TextField(c, MakeRect(100, 200, 120, 32), "name", text, 16);
			if (off) c.PopDisabled();
			if (frame == 0) (off ? disabled_alpha : enabled_alpha) = c.Draw().Vertices()[first].color >> 24;
			if (off && frame == 0) CHECK(c.TooltipText() == "the script is read-only");
			c.EndFrame();
		}
		CHECK(fired == !off);
		CHECK(!off || !c.Active(c.MakeId("Save")));
	}
	CHECK(disabled_alpha < enabled_alpha);
	// A field that is disabled takes no focus and no typing.
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(150, 210, 30 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Release(in);
		if (frame == 3) Type(in, "zz");
		c.BeginFrame(in, &g_atlas);
		c.PushDisabled("no");
		NumberField(c, MakeRect(100, 200, 120, 32), "n", value, 1, 0, 100, 0);
		CHECK(!TextField(c, MakeRect(100, 300, 120, 32), "name", text, 16));
		c.PopDisabled();
		c.EndFrame();
		CHECK(!c.KeysTaken());
	}
	CHECK(value == 5.f && text == "abc");
}

static void press_outside_release_inside_does_not_fire()
{
	CContext c;
	SInput in = MakeInput(40, 40, 0); Press(in);
	CHECK(!ButtonFrame(c, in));
	CHECK(!c.MouseTaken());                                            // the press belongs to the world
	in = MakeInput(150, 110, 0.1); Hold(in);
	CHECK(!ButtonFrame(c, in));
	CHECK(!c.Hot(c.MakeId("Save")));                                   // and the button is not hot under a drag of the world
	in = MakeInput(150, 110, 0.2); Release(in);
	CHECK(!ButtonFrame(c, in));
	// After it, the button works again.
	in = MakeInput(150, 110, 0.3); Press(in); ButtonFrame(c, in);
	in = MakeInput(150, 110, 0.4); Release(in);
	CHECK(ButtonFrame(c, in));
}

static bool FieldFrame(CContext& c, const SInput& in, float& value, float per_pixel = 0.1f, int decimals = 2, float lo = -1000, float hi = 1000)
{
	c.BeginFrame(in, &g_atlas);
	bool changed = NumberField(c, MakeRect(100, 100, 120, 30), "x", value, per_pixel, lo, hi, decimals);
	c.EndFrame();
	return changed;
}

static void active_widget_keeps_the_mouse()
{
	CContext c;
	float value = 0;
	SInput in = MakeInput(150, 115, 0); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.1); Press(in); FieldFrame(c, in, value);
	in = MakeInput(160, 115, 0.2); Hold(in);
	CHECK(FieldFrame(c, in, value));
	CHECK(close_to(value, 1));
	CHECK(c.MouseTaken());
	// Far off the field, above another place, the drag goes on.
	in = MakeInput(400, 600, 0.3); Hold(in);
	CHECK(FieldFrame(c, in, value));
	CHECK(close_to(value, 25));
	CHECK(c.MouseTaken());
	CHECK(c.Active(c.MakeId("x")));
	in = MakeInput(500, 600, 0.4); Release(in);
	FieldFrame(c, in, value);
	CHECK(!c.MouseTaken());
	CHECK(!c.Focused(c.MakeId("x")));                                  // a drag does not start typing
	// The range holds.
	in = MakeInput(150, 115, 0.5); Press(in); FieldFrame(c, in, value, 1, 0, -10, 10);
	in = MakeInput(1000, 115, 0.6); Hold(in); FieldFrame(c, in, value, 1, 0, -10, 10);
	CHECK(value == 10);
	in = MakeInput(1000, 115, 0.7); Release(in); FieldFrame(c, in, value, 1, 0, -10, 10);
}

// A move and the release in one frame: the field takes the move first.
static void number_field_release_frame_keeps_its_move()
{
	CContext c;
	float value = 0;
	SInput in = MakeInput(150, 115, 0); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.1); Press(in); FieldFrame(c, in, value);
	in = MakeInput(160, 115, 0.2); Hold(in); FieldFrame(c, in, value);
	CHECK(close_to(value, 1));
	in = MakeInput(180, 115, 0.3); Release(in);
	CHECK(FieldFrame(c, in, value));
	CHECK(close_to(value, 3));
	CHECK(!c.Active(c.MakeId("x")));
	in = MakeInput(250, 115, 0.4);
	CHECK(!FieldFrame(c, in, value));
	CHECK(close_to(value, 3));
}

static void number_field_drag_and_ctrl()
{
	for (int ctrl = 0; ctrl < 2; ++ctrl)
	{
		CContext c;
		float value = 0;
		SInput in = MakeInput(150, 115, 0); FieldFrame(c, in, value);
		in = MakeInput(150, 115, 0.1); Press(in); in.ctrl = ctrl != 0; FieldFrame(c, in, value);
		for (int step = 1; step <= 3; ++step)
		{
			in = MakeInput(150 + step * 10.f, 115, 0.1 + step * 0.1); Hold(in); in.ctrl = ctrl != 0;
			CHECK(FieldFrame(c, in, value));
		}
		CHECK(close_to(value, ctrl ? 0.3f : 3.0f));
		in = MakeInput(180, 115, 1); Release(in); in.ctrl = ctrl != 0;
		CHECK(!FieldFrame(c, in, value));
		CHECK(close_to(value, ctrl ? 0.3f : 3.0f));
	}
	// The wheel over the field changes it by one step of its last decimal.
	CContext c;
	float value = 2;
	SInput in = MakeInput(150, 115, 0); in.wheel = 1;
	CHECK(FieldFrame(c, in, value, 0.1f, 1));
	CHECK(close_to(value, 2.1f));
	in = MakeInput(150, 115, 0.1); in.wheel = -3;
	CHECK(FieldFrame(c, in, value, 0.1f, 1));
	CHECK(close_to(value, 1.8f));
	in = MakeInput(400, 400, 0.2); in.wheel = 1;
	CHECK(!FieldFrame(c, in, value, 0.1f, 1));                         // not over the field
}

static void number_field_types()
{
	CContext c;
	float value = 4;
	const Id id = c.MakeId("x");
	SInput in = MakeInput(150, 115, 0); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.10); Press(in); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.15); Release(in); FieldFrame(c, in, value);
	CHECK(c.Focused(id));                                              // one click puts the caret in (plan 2 Task 16, the play test's P8)
	CHECK(c.KeysTaken());
	in = MakeInput(150, 115, 0.27); FieldFrame(c, in, value);
	CHECK(c.Toolkit().edit_all && c.Toolkit().edit_text == "4.00");   // everything is selected
	in = MakeInput(150, 115, 0.28); Press(in); in.double_click = true; FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.29); Release(in); FieldFrame(c, in, value);
	CHECK(c.Focused(id) && c.Toolkit().edit_all);                    // the second click of a double click keeps it selected
	in = MakeInput(150, 115, 0.30); Type(in, "-12.5");
	CHECK(!FieldFrame(c, in, value));                                  // typing is no change yet
	CHECK(value == 4);
	CHECK(c.Toolkit().edit_text == "-12.5");
	in = MakeInput(150, 115, 0.35); Key(in, eKeyEnter);
	CHECK(FieldFrame(c, in, value));
	CHECK(close_to(value, -12.5f));
	CHECK(!c.Focused(id));

	// Letters are refused; Enter then keeps the old value.
	in = MakeInput(150, 115, 0.38); Key(in, eKeyEnter); FieldFrame(c, in, value);
	CHECK(!c.Focused(id) && !c.KeysTaken());                           // Enter on a field that is only hovered is the editor's (spec X12)
	in = MakeInput(150, 115, 0.39); Press(in); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.40); Release(in); FieldFrame(c, in, value);
	CHECK(c.Focused(id));
	in = MakeInput(150, 115, 0.45); Type(in, "abc"); FieldFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "-12.50");
	in = MakeInput(150, 115, 0.50); Key(in, eKeyBackspace); FieldFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "");                                // Backspace removes the selection
	in = MakeInput(150, 115, 0.52); Type(in, "a1b"); FieldFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "1");
	in = MakeInput(150, 115, 0.55); Type(in, "+.5.5-"); FieldFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "1.55");                            // no sign after the start, one point
	in = MakeInput(150, 115, 0.60); Key(in, eKeyHome); Type(in, "-"); FieldFrame(c, in, value);         // keys come before the text of a frame
	CHECK(c.Toolkit().edit_text == "-1.55");
	in = MakeInput(150, 115, 0.65); Key(in, eKeyEscape);
	CHECK(!FieldFrame(c, in, value));                                  // Esc cancels
	CHECK(close_to(value, -12.5f));
	CHECK(!c.Focused(id));

	// Not a number: the old value stays.
	in = MakeInput(150, 115, 0.69); Press(in); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.70); Release(in); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.75); Type(in, "-"); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.80); Key(in, eKeyEnter);
	CHECK(!FieldFrame(c, in, value));
	CHECK(close_to(value, -12.5f));

	// A comma is a decimal point (the main block of a German or Russian keyboard), and only one counts.
	in = MakeInput(150, 115, 0.84); Press(in); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.85); Release(in); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.90); Type(in, "2,5,1"); FieldFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "2.51");
	in = MakeInput(150, 115, 0.95); Key(in, eKeyEnter);
	CHECK(FieldFrame(c, in, value));
	CHECK(close_to(value, 2.51f));
}

// A click into a number field and its end without typing (a click elsewhere, Enter or Tab) changes
// nothing, also when the value has more decimals than the field shows or lies outside its range
// (the whole-branch review's G1a-I1): the value stays bit-equal and no change is reported.
static void number_field_untouched_commits_nothing()
{
	struct SCase { float value; int decimals; float lo, hi; };
	const SCase cases[3] = { { 12.3456f, 3, -1000, 1000 }, { 0.35f, 1, 0, 100 }, { 2000000.f, 0, 0, 1000000 } };
	for (int k = 0; k < 3; ++k)
		for (int end = 0; end < 3; ++end)                                 // a click elsewhere, Enter, Tab
		{
			CContext c;
			const SCase& s = cases[k];
			float value = s.value;
			bool changed = false;
			SInput in = MakeInput(150, 115, 0); changed |= FieldFrame(c, in, value, 0.1f, s.decimals, s.lo, s.hi);
			in = MakeInput(150, 115, 0.1); Press(in); changed |= FieldFrame(c, in, value, 0.1f, s.decimals, s.lo, s.hi);
			in = MakeInput(150, 115, 0.15); Release(in); changed |= FieldFrame(c, in, value, 0.1f, s.decimals, s.lo, s.hi);
			CHECK(c.Focused(c.MakeId("x")));
			in = MakeInput(150, 115, 0.2); changed |= FieldFrame(c, in, value, 0.1f, s.decimals, s.lo, s.hi);
			if (end == 0)
			{
				in = MakeInput(400, 400, 0.3); Press(in); changed |= FieldFrame(c, in, value, 0.1f, s.decimals, s.lo, s.hi);
				in = MakeInput(400, 400, 0.35); Release(in); changed |= FieldFrame(c, in, value, 0.1f, s.decimals, s.lo, s.hi);
			}
			else { in = MakeInput(150, 115, 0.3); Key(in, end == 1 ? eKeyEnter : eKeyTab); changed |= FieldFrame(c, in, value, 0.1f, s.decimals, s.lo, s.hi); }
			CHECK(!c.Focused(c.MakeId("x")));
			CHECK(!changed);
			CHECK(memcmp(&value, &s.value, sizeof(value)) == 0);
			if (g_test_fail) { printf("  case %d end %d: %.9g\n", k, end, value); return; }
		}
	// A changed text still commits, rounded and held to the range.
	CContext c;
	float value = 12.3456f;
	SInput in = MakeInput(150, 115, 0); FieldFrame(c, in, value, 0.1f, 3);
	in = MakeInput(150, 115, 0.1); Press(in); FieldFrame(c, in, value, 0.1f, 3);
	in = MakeInput(150, 115, 0.15); Release(in); FieldFrame(c, in, value, 0.1f, 3);
	in = MakeInput(150, 115, 0.2); Type(in, "2000.12345"); FieldFrame(c, in, value, 0.1f, 3);
	in = MakeInput(150, 115, 0.3); Key(in, eKeyEnter);
	CHECK(FieldFrame(c, in, value, 0.1f, 3));
	CHECK(value == 1000.f);
}

// The caller's value changes while the field has the focus (the inspector's pitch field shows the
// node's own item until the re-simulation reaches the row, then the sampled pitch): the text the field
// began with is still no edit. A click elsewhere, Enter or Tab commits nothing and leaves the new value
// bit-equal (fix round 1 of the review of plan 2 Task 21).
static void number_field_value_changed_under_focus_commits_nothing()
{
	const float first = 0.f, later = -3.4123f;
	for (int end = 0; end < 3; ++end)                                     // a click elsewhere, Enter, Tab
	{
		CContext c;
		float value = first;
		bool changed = false;
		SInput in = MakeInput(150, 115, 0); changed |= FieldFrame(c, in, value, 0.1f, 1);
		in = MakeInput(150, 115, 0.1); Press(in); changed |= FieldFrame(c, in, value, 0.1f, 1);
		in = MakeInput(150, 115, 0.15); Release(in); changed |= FieldFrame(c, in, value, 0.1f, 1);
		in = MakeInput(150, 115, 0.2); changed |= FieldFrame(c, in, value, 0.1f, 1);
		CHECK(c.Focused(c.MakeId("x")));
		value = later;
		in = MakeInput(150, 115, 0.25); changed |= FieldFrame(c, in, value, 0.1f, 1);
		if (end == 0)
		{
			in = MakeInput(400, 400, 0.3); Press(in); changed |= FieldFrame(c, in, value, 0.1f, 1);
			in = MakeInput(400, 400, 0.35); Release(in); changed |= FieldFrame(c, in, value, 0.1f, 1);
		}
		else { in = MakeInput(150, 115, 0.3); Key(in, end == 1 ? eKeyEnter : eKeyTab); changed |= FieldFrame(c, in, value, 0.1f, 1); }
		CHECK(!c.Focused(c.MakeId("x")));
		CHECK(!changed);
		CHECK(memcmp(&value, &later, sizeof(value)) == 0);
		if (g_test_fail) { printf("  end %d: %.9g\n", end, value); return; }
	}
}

// A click during which the pointer moves less than kFieldDragStart is a click: the value stays and
// the field takes the focus (the whole-branch review's G1a-I2: one mouse count is 0.75 px). Beyond it
// the drag counts from the press.
static void number_field_click_that_moves_a_little_focuses()
{
	struct SCase { float per_pixel; int decimals; };
	const SCase cases[3] = { { 0.01f, 3 }, { 0.5f, 1 }, { 0.2f, 0 } };
	for (int k = 0; k < 3; ++k)
		for (int wide = 0; wide < 2; ++wide)
		{
			CContext c;
			float value = 10;
			bool changed = false;
			const float release_x = wide ? 153.5f : 150.75f;
			SInput in = MakeInput(150, 115, 0); changed |= FieldFrame(c, in, value, cases[k].per_pixel, cases[k].decimals);
			in = MakeInput(150, 115, 0.1); Press(in); changed |= FieldFrame(c, in, value, cases[k].per_pixel, cases[k].decimals);
			in = MakeInput(release_x, 115, 0.15); Hold(in); changed |= FieldFrame(c, in, value, cases[k].per_pixel, cases[k].decimals);
			in = MakeInput(release_x, 115, 0.2); Release(in); changed |= FieldFrame(c, in, value, cases[k].per_pixel, cases[k].decimals);
			in = MakeInput(release_x, 115, 0.25); changed |= FieldFrame(c, in, value, cases[k].per_pixel, cases[k].decimals);
			CHECK(!changed && value == 10);
			CHECK(c.Focused(c.MakeId("x")));
			if (g_test_fail) { printf("  case %d wide %d: %.9g\n", k, wide, value); return; }
		}
	// Inside the start distance nothing changes; once it is left the drag counts from the press.
	CContext c;
	float value = 10;
	SInput in = MakeInput(150, 115, 0); FieldFrame(c, in, value, 0.01f, 3);
	in = MakeInput(150, 115, 0.1); Press(in); FieldFrame(c, in, value, 0.01f, 3);
	in = MakeInput(152, 115, 0.15); Hold(in);
	CHECK(!FieldFrame(c, in, value, 0.01f, 3) && value == 10);
	in = MakeInput(160, 115, 0.2); Hold(in);
	CHECK(FieldFrame(c, in, value, 0.01f, 3));
	CHECK(close_to(value, 10.1f));
	in = MakeInput(160, 115, 0.25); Release(in); FieldFrame(c, in, value, 0.01f, 3);
	CHECK(!c.Focused(c.MakeId("x")));
}

static bool TextFrame(CContext& c, const SInput& in, std::string& value)
{
	c.BeginFrame(in, &g_atlas);
	bool committed = TextField(c, MakeRect(100, 100, 200, 30), "name", value, 12, "name");
	c.EndFrame();
	return committed;
}

static void text_focus_takes_keys()
{
	CContext c;
	std::string value = "old";
	const Id id = c.MakeId("name");
	SInput in = MakeInput(150, 115, 0); TextFrame(c, in, value);
	CHECK(!c.KeysTaken());
	in = MakeInput(150, 115, 0.1); Press(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.2); Release(in); TextFrame(c, in, value);
	CHECK(c.Focused(id));                                              // one click focuses a text field
	CHECK(c.KeysTaken());
	in = MakeInput(150, 115, 0.3); Type(in, "new"); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "new" && value == "old");
	in = MakeInput(150, 115, 0.4); Key(in, eKeyEscape);
	CHECK(!TextFrame(c, in, value));
	CHECK(value == "old");                                             // Esc restores the old text
	CHECK(!c.Focused(id));
	CHECK(c.KeysTaken());                                              // the field used this Esc
	in = MakeInput(150, 115, 0.5); Key(in, eKeyEscape); TextFrame(c, in, value);
	CHECK(!c.KeysTaken());                                             // a second Esc is left for the editor

	// Enter commits, also when the text is long: max_chars holds.
	in = MakeInput(150, 115, 0.6); Press(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.7); Release(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.8); Type(in, "bar_route_xb_and_more"); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "bar_route_xb");                   // 12 characters at most
	in = MakeInput(150, 115, 0.85); Key(in, eKeyLeft); Key(in, eKeyBackspace); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.9); Key(in, eKeyEnter);
	CHECK(TextFrame(c, in, value));
	CHECK(value == "bar_route_b");
	CHECK(!c.Focused(id));

	// A press elsewhere commits as well.
	in = MakeInput(150, 115, 1.0); Press(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 1.1); Release(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 1.2); Type(in, "\xC1\xE0\xF0"); TextFrame(c, in, value);      // Windows-1251
	in = MakeInput(700, 500, 1.3); Press(in);
	CHECK(TextFrame(c, in, value));
	CHECK(value == "\xC1\xE0\xF0");
	CHECK(!c.Focused(id) && !c.KeysTaken());
}

static void dial_drag_sets_degrees()
{
	const float pi = 3.14159265f;
	CContext c;
	float degrees = -35;
	bool dragging = false;
	const SRect r = MakeRect(100, 100, 132, 132);                      // centre (166, 166)
	const float a = 45 * pi / 180;
	SInput in = MakeInput(166 + 40 * sinf(a), 166 - 40 * cosf(a), 0); Press(in);
	c.BeginFrame(in, &g_atlas);
	CHECK(!Dial(c, r, "yaw", degrees, kCatLook, 5.f, dragging));            // a press is given at the end of its frame
	c.EndFrame();
	in.pressed[0] = false; in.time = 0.05;
	c.BeginFrame(in, &g_atlas);
	CHECK(Dial(c, r, "yaw", degrees, kCatLook, 5.f, dragging));
	c.EndFrame();
	CHECK(close_to(degrees, 45, 0.5f));
	CHECK(dragging);
	// Down and to the left: -135; the drag goes on outside the dial.
	in = MakeInput(166 - 300, 166 + 300, 0.1); Hold(in);
	c.BeginFrame(in, &g_atlas);
	CHECK(Dial(c, r, "yaw", degrees, kCatLook, 5.f, dragging));
	c.EndFrame();
	CHECK(close_to(degrees, -135, 0.5f));
	in = MakeInput(166 - 300, 166 + 300, 0.2); Release(in);
	c.BeginFrame(in, &g_atlas);
	Dial(c, r, "yaw", degrees, kCatLook, 5.f, dragging);
	c.EndFrame();
	CHECK(!dragging);
	// Shift snaps to the step.
	in = MakeInput(166 + 40 * sinf(0.3f), 166 - 40 * cosf(0.3f), 0.3); Press(in); in.shift = true;
	c.BeginFrame(in, &g_atlas); Dial(c, r, "yaw", degrees, kCatLook, 5.f, dragging); c.EndFrame();
	in.pressed[0] = false; in.time = 0.35;
	c.BeginFrame(in, &g_atlas); Dial(c, r, "yaw", degrees, kCatLook, 5.f, dragging); c.EndFrame();
	CHECK(close_to(degrees, 15, 0.01f));                               // 17.2 degrees to the step of 5
}

// A move and the release in one frame (a slow frame of the game): the dial takes the move first.
static void dial_release_frame_keeps_its_move()
{
	const float pi = 3.14159265f;
	CContext c;
	float degrees = 0;
	bool dragging = false;
	const SRect r = MakeRect(100, 100, 132, 132);                      // centre (166, 166)
	SInput in = MakeInput(166 + 40 * sinf(10 * pi / 180), 166 - 40 * cosf(10 * pi / 180), 0); Press(in);
	c.BeginFrame(in, &g_atlas); Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging); c.EndFrame();
	in.pressed[0] = false; in.time = 0.05;
	c.BeginFrame(in, &g_atlas); Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging); c.EndFrame();
	CHECK(close_to(degrees, 10, 0.5f) && dragging);
	in = MakeInput(166 + 40 * sinf(30 * pi / 180), 166 - 40 * cosf(30 * pi / 180), 0.1); Release(in);
	c.BeginFrame(in, &g_atlas);
	CHECK(Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging));
	c.EndFrame();
	CHECK(close_to(degrees, 30, 0.5f));
	CHECK(!dragging);
	// The frame after the release changes nothing.
	in = MakeInput(166 + 40 * sinf(60 * pi / 180), 166 - 40 * cosf(60 * pi / 180), 0.2);
	c.BeginFrame(in, &g_atlas);
	CHECK(!Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging));
	c.EndFrame();
	CHECK(close_to(degrees, 30, 0.5f));
}

// R7 of play test 3: after the shell cancels a press (CContext::CancelPress, as Esc does) the toolkit
// commits nothing until every button is up: another button's press and release (the play tester's tool
// sends a key with a middle click), more moves and the left release change no value.
static void a_cancelled_drag_commits_nothing_whatever_button_comes_next()
{
	const float pi = 3.14159265f;
	for (int button = 1; button <= 2; ++button)
		for (int variant = 0; variant < 3; ++variant)        // 0 the other button's click in one frame, 1 press and release in two frames, 2 the click in the frame of the cancel
		{
			{   // the dial
				CContext c;
				float degrees = -35;
				bool dragging = false;
				const SRect r = MakeRect(100, 100, 132, 132);
				SInput in = MakeInput(166 + 40 * sinf(45 * pi / 180), 166 - 40 * cosf(45 * pi / 180), 0); Press(in);
				c.BeginFrame(in, &g_atlas); Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging); c.EndFrame();
				in = MakeInput(166 + 40 * sinf(50 * pi / 180), 166 - 40 * cosf(50 * pi / 180), 0.05); Hold(in);
				c.BeginFrame(in, &g_atlas); Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging); c.EndFrame();
				CHECK(dragging && close_to(degrees, 50, 0.5f));
				const float cancelled = degrees;
				// the cancel, between two frames as the shell does it before its panels run
				in = MakeInput(166 + 40 * sinf(55 * pi / 180), 166 - 40 * cosf(55 * pi / 180), 0.1); Hold(in);
				if (variant == 2) { Press(in, button); Release(in, button); }
				c.BeginFrame(in, &g_atlas); c.CancelPress();
				CHECK(!Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging)); c.EndFrame();
				CHECK(!dragging && degrees == cancelled);
				for (int frame = 0; frame < 5; ++frame)
				{
					in = MakeInput(166 + 40 * sinf((60 + frame * 10) * pi / 180), 166 - 40 * cosf((60 + frame * 10) * pi / 180), 0.15 + frame * 0.05); Hold(in);
					if (variant == 0 && frame == 1) { Press(in, button); Release(in, button); }
					if (variant == 1 && frame == 1) Press(in, button);
					if (variant == 1 && frame == 2) { in.down[button] = true; }
					if (variant == 1 && frame == 3) Release(in, button);
					c.BeginFrame(in, &g_atlas);
					CHECK(!Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging));
					c.EndFrame();
					CHECK(!dragging && degrees == cancelled);
				}
				in = MakeInput(166 + 40 * sinf(100 * pi / 180), 166 - 40 * cosf(100 * pi / 180), 0.5); Release(in);
				c.BeginFrame(in, &g_atlas);
				CHECK(!Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging));
				c.EndFrame();
				CHECK(!dragging && degrees == cancelled);
			}
			{   // a number field
				CContext c;
				float value = 10.f;
				bool changed = false;
				SInput in = MakeInput(150, 115, 0); FieldFrame(c, in, value, 0.1f, 1, 0, 100);
				in = MakeInput(150, 115, 0.05); Press(in); FieldFrame(c, in, value, 0.1f, 1, 0, 100);
				for (int k = 1; k <= 4; ++k) { in = MakeInput(150 + k * 12.f, 115, 0.05 + k * 0.05); Hold(in); changed |= FieldFrame(c, in, value, 0.1f, 1, 0, 100); }
				CHECK(changed && value != 10.f);
				const float cancelled = value;
				in = MakeInput(210, 115, 0.3); Hold(in);
				if (variant == 2) { Press(in, button); Release(in, button); }
				c.BeginFrame(in, &g_atlas); c.CancelPress();
				changed = NumberField(c, MakeRect(100, 100, 120, 30), "x", value, 0.1f, 0, 100, 1); c.EndFrame();
				CHECK(!changed && value == cancelled);
				for (int frame = 0; frame < 5; ++frame)
				{
					in = MakeInput(215 + frame * 9.f, 115, 0.35 + frame * 0.05); Hold(in);
					if (variant == 0 && frame == 1) { Press(in, button); Release(in, button); }
					if (variant == 1 && frame == 1) Press(in, button);
					if (variant == 1 && frame == 2) { in.down[button] = true; }
					if (variant == 1 && frame == 3) Release(in, button);
					changed = FieldFrame(c, in, value, 0.1f, 1, 0, 100);
					CHECK(!changed && value == cancelled);
				}
				in = MakeInput(260, 115, 0.7); Release(in);
				changed = FieldFrame(c, in, value, 0.1f, 1, 0, 100);
				CHECK(!changed && value == cancelled);
			}
		}
}

static void scroll_wheel_moves_content()
{
	CContext c;
	const SRect r = MakeRect(100, 100, 200, 300);
	float y = -1;
	for (int frame = 0; frame < 6; ++frame)
	{
		SInput in = MakeInput(150, 200, frame * 0.1);
		if (frame == 1) in.wheel = -1;              // towards the user: the content moves up
		if (frame == 3) in.wheel = 5;               // past the top
		if (frame == 4) in.wheel = -100;            // past the end
		c.BeginFrame(in, &g_atlas);
		CHECK(BeginScroll(c, r, "list", 1000, y));
		EndScroll(c);
		c.EndFrame();
		if (frame == 0) CHECK(y == 0);
		if (frame == 2) CHECK(y == 48);
		if (frame == 4) CHECK(y == 0);
		if (frame == 5) CHECK(y == 700);
	}
	// Not over the region: nothing moves.
	SInput in = MakeInput(500, 200, 1); in.wheel = 1;
	c.BeginFrame(in, &g_atlas); BeginScroll(c, r, "list", 1000, y); EndScroll(c); c.EndFrame();
	c.BeginFrame(in, &g_atlas); BeginScroll(c, r, "list", 1000, y); EndScroll(c); c.EndFrame();
	CHECK(y == 700);
	// A widget inside the region is clipped to it: a button scrolled out of view is not hit.
	bool hit = false;
	for (int frame = 0; frame < 3; ++frame)
	{
		in = MakeInput(150, 90, 2 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Release(in);
		c.BeginFrame(in, &g_atlas);
		BeginScroll(c, r, "list", 1000, y);
		hit = Button(c, MakeRect(110, 80, 100, 30), "above") || hit;    // above the region
		EndScroll(c);
		c.EndFrame();
	}
	CHECK(!hit);
}

// A scroll view fades out at an edge where more content waits: kScrollFadeSteps bands of the
// panel's colour in the last kScrollFadePx at that edge, none at an edge where nothing waits.
static int FadeBands(const SDrawLog& log, const SRect& band)
{
	int n = 0;
	for (size_t i = 0; i < log.fills.size(); ++i)
		if ((log.fills[i].color & 0xFFFFFF) == (kPanelFill & 0xFFFFFF) && BoxInside(log.fills[i].bounds, band)) ++n;
	return n;
}

static void scroll_fades_where_more_waits()
{
	CContext c;
	const SRect r = MakeRect(100, 100, 200, 300);
	const SRect top = MakeRect(r.x0, r.y0, Width(r), kScrollFadePx), bottom = MakeRect(r.x0, r.y1 - kScrollFadePx, Width(r), kScrollFadePx);
	SDrawLog log;
	c.Draw().SetLog(&log);
	const float wheels[3] = { 0, -6, -100 };            // at the top, in the middle, at the end
	for (int k = 0; k < 3; ++k)
	{
		float y = 0;
		SInput in = MakeInput(150, 200, k * 0.2); in.wheel = wheels[k];
		c.BeginFrame(in, &g_atlas); BeginScroll(c, r, "list", 1000, y); EndScroll(c); c.EndFrame();
		log.texts.clear(); log.fills.clear();
		in = MakeInput(150, 200, k * 0.2 + 0.1);
		c.BeginFrame(in, &g_atlas); BeginScroll(c, r, "list", 1000, y); EndScroll(c); c.EndFrame();
		CHECK(FadeBands(log, bottom) == (k < 2 ? kScrollFadeSteps : 0));
		CHECK(FadeBands(log, top) == (k > 0 ? kScrollFadeSteps : 0));
		if (g_test_fail) printf("  ... case %d, scrolled to %g\n", k, y);
	}
	c.Draw().SetLog(0);
}

static void panel_blocks_mouse()
{
	CContext c;
	const SRect r = MakeRect(12, 56, 260, 782);
	SInput in = MakeInput(100, 300, 0);
	c.BeginFrame(in, &g_atlas); Panel(c, r);
	CHECK(c.MouseTaken());
	c.EndFrame();
	CHECK(c.MouseTaken());
	in = MakeInput(600, 300, 0.1);
	c.BeginFrame(in, &g_atlas); Panel(c, r);
	CHECK(!c.MouseTaken());
	c.EndFrame();
	CHECK(!c.MouseTaken());
	// Without a valid pointer nothing is taken.
	in = MakeInput(100, 300, 0.2); in.mouse_valid = false;
	c.BeginFrame(in, &g_atlas); Panel(c, r); c.EndFrame();
	CHECK(!c.MouseTaken());
	// The panel draws glass: something in the list.
	CHECK(!c.Draw().Vertices().empty());
}

static void animate_reaches_target_after_duration()
{
	CContext c;
	const Id id = c.MakeId("fade");
	SInput in = MakeInput(0, 0, 10);
	c.BeginFrame(in, &g_atlas); CHECK(c.Animate(id, 0, kHoverSeconds) == 0); c.EndFrame();
	c.BeginFrame(in, &g_atlas); CHECK(c.Animate(id, 1, kHoverSeconds) == 0); c.EndFrame();
	in.time = 10 + kHoverSeconds * 0.5;
	c.BeginFrame(in, &g_atlas);
	float half = c.Animate(id, 1, kHoverSeconds);
	CHECK(half > 0.5f && half < 1);                                    // eased out: more than half way at half the time
	c.EndFrame();
	in.time = 10 + kHoverSeconds;
	c.BeginFrame(in, &g_atlas); CHECK(c.Animate(id, 1, kHoverSeconds) == 1); c.EndFrame();
	in.time = 11;
	c.BeginFrame(in, &g_atlas); CHECK(c.Animate(id, 1, kHoverSeconds) == 1); c.EndFrame();
	// Back again, from where it is.
	c.BeginFrame(in, &g_atlas); CHECK(c.Animate(id, 0, kHoverSeconds) == 1); c.EndFrame();
	in.time = 11 + kHoverSeconds;
	c.BeginFrame(in, &g_atlas); CHECK(c.Animate(id, 0, kHoverSeconds) == 0); c.EndFrame();
	// A value first asked for starts at its target.
	c.BeginFrame(in, &g_atlas); CHECK(c.Animate(c.MakeId("other"), 1, kHoverSeconds) == 1); c.EndFrame();
}

static int MenuFrame(CContext& c, const SInput& in, bool& open)
{
	static const char* const items[3] = { "Copy", "Paste", "Delete" };
	c.BeginFrame(in, &g_atlas);
	int chosen = Menu(c, "node menu", 200, 200, items, 3, open);
	c.EndFrame();
	return chosen;
}

static void menu_returns_choice_and_closes()
{
	CContext c;
	bool open = true;
	// Items are kMenuRowH high below a padding: item 2 ("Delete") is around y = 200 + 4 + 75.
	const float x = 240, y = 200 + c.Px(4) + c.Px(kMenuRowH) * 2.5f;
	SInput in = MakeInput(x, y, 0);
	CHECK(MenuFrame(c, in, open) == -1 && open);
	CHECK(!c.Overlay().Vertices().empty());                            // a popup draws over everything
	CHECK(c.Draw().Vertices().empty());
	in = MakeInput(x, y, 0.1); Press(in);
	CHECK(MenuFrame(c, in, open) == -1 && open);
	in = MakeInput(x, y, 0.2); Release(in);
	CHECK(MenuFrame(c, in, open) == 2);
	CHECK(!open);
	in = MakeInput(x, y, 0.3);
	CHECK(MenuFrame(c, in, open) == -1 && !open);
	CHECK(c.Overlay().Vertices().empty());

	// A press outside closes it without a choice, and so does Esc.
	open = true;
	in = MakeInput(x, y, 0.4); MenuFrame(c, in, open);
	in = MakeInput(900, 900, 0.5); Press(in);
	CHECK(MenuFrame(c, in, open) == -1 && !open);
	open = true;
	in = MakeInput(x, y, 0.6); Key(in, eKeyEscape);
	CHECK(MenuFrame(c, in, open) == -1 && !open);
	CHECK(c.KeysTaken());

	// While it is open, a button under it does not get the pointer.
	open = true;
	bool fired = false;
	for (int frame = 0; frame < 4; ++frame)
	{
		in = MakeInput(x, y, 1 + frame * 0.1);
		if (frame == 2) Press(in);
		if (frame == 3) Release(in);
		c.BeginFrame(in, &g_atlas);
		fired = Button(c, MakeRect(200, 200, 200, 200), "under") || fired;
		static const char* const items[3] = { "Copy", "Paste", "Delete" };
		Menu(c, "node menu", 200, 200, items, 3, open);
		c.EndFrame();
	}
	CHECK(!fired);
}

// Two fields, a at y 100 and b at y 200; b_first draws b before a. b is a text field, or a number
// field when number is set.
struct STwoFields { std::string a, b; float number; bool committed_a, committed_b; };

static void TwoFieldsFrame(CContext& c, const SInput& in, STwoFields& f, bool b_first, bool number)
{
	c.BeginFrame(in, &g_atlas);
	f.committed_a = f.committed_b = false;
	for (int k = 0; k < 2; ++k)
	{
		const bool draw_b = (k == 0) == b_first;
		if (!draw_b) f.committed_a = TextField(c, MakeRect(100, 100, 200, 30), "a", f.a, 40) || f.committed_a;
		else if (number) f.committed_b = NumberField(c, MakeRect(100, 200, 200, 30), "b", f.number, 0.1f, -1000, 1000, 1) || f.committed_b;
		else f.committed_b = TextField(c, MakeRect(100, 200, 200, 30), "b", f.b, 40) || f.committed_b;
	}
	c.EndFrame();
}

// Focus moves from b to a by a press on a, in both draw orders: b's edit is committed, a gets the keys.
static void focus_moves_between_fields()
{
	for (int variant = 0; variant < 4; ++variant)
	{
		const bool b_first = (variant & 1) != 0, number = (variant & 2) != 0;
		CContext c;
		STwoFields f = { "old_a", "old_b", 7, false, false };
		double t = 0;
		SInput in = MakeInput(150, 215, t); TwoFieldsFrame(c, in, f, b_first, number);
		// Focus b by a click (a number field too, since plan 2 Task 16: the play test's P8).
		in = MakeInput(150, 215, t += 0.1); Press(in); TwoFieldsFrame(c, in, f, b_first, number);
		in = MakeInput(150, 215, t += 0.1); Release(in); TwoFieldsFrame(c, in, f, b_first, number);
		in = MakeInput(150, 215, t += 0.1); TwoFieldsFrame(c, in, f, b_first, number);
		CHECK(c.Focused(c.MakeId("b")));
		in = MakeInput(150, 215, t += 0.1); Type(in, "42"); TwoFieldsFrame(c, in, f, b_first, number);
		// The press on a.
		bool committed = false;
		in = MakeInput(150, 115, t += 0.1); Press(in); TwoFieldsFrame(c, in, f, b_first, number); committed = f.committed_b;
		in = MakeInput(150, 115, t += 0.1); Release(in); TwoFieldsFrame(c, in, f, b_first, number); committed = committed || f.committed_b;
		in = MakeInput(150, 115, t += 0.1); TwoFieldsFrame(c, in, f, b_first, number);
		if (number) CHECK(close_to(f.number, 42));
		else CHECK(f.b == "42");
		CHECK(committed);
		CHECK(c.Focused(c.MakeId("a")));
		CHECK(f.a == "old_a");
		in = MakeInput(150, 115, t += 0.1); Type(in, "new"); Key(in, eKeyEnter); TwoFieldsFrame(c, in, f, b_first, number);
		CHECK(f.a == "new" && f.committed_a);                         // the text of the frame is typed before Enter commits
		if (g_test_fail) { printf("  in variant b_first %d, number %d\n", (int)b_first, (int)number); return; }
	}
}

// The press goes to the widget that is hot: a scroll thumb over full-width rows, and the later of
// two rows whose hit rectangles overlap.
static void press_goes_to_the_hot_widget()
{
	CContext c;
	const SRect r = MakeRect(100, 100, 200, 300);
	float y = 0;
	int clicked = -1;
	for (int frame = 0; frame < 5; ++frame)
	{
		// The thumb lies along the right edge, from the top: press it at (295, 120) and drag 90 px down.
		SInput in = MakeInput(295, frame < 2 ? 120.f : 210.f, frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2 || frame == 3) Hold(in);
		if (frame == 4) Release(in);
		c.BeginFrame(in, &g_atlas);
		BeginScroll(c, r, "rows", 25 * 44.f, y);
		for (int i = 0; i < 25; ++i)
		{
			bool twice = false;
			if (ListRow(c, MakeRect(r.x0, r.y0 + i * 44 - y, Width(r), 44), c.MakeId("row", i), false, twice)) clicked = i;
		}
		EndScroll(c);
		c.EndFrame();
	}
	CHECK(y > 200);                                                    // 90 px of 296 - thumb of track move 800 of content
	CHECK(clicked == -1);

	// Rows of 20 px: their hit rectangles of 28 overlap by 8. The later one is hot and gets the click.
	int hot_row = -1;
	clicked = -1;
	for (int frame = 0; frame < 3; ++frame)
	{
		SInput in = MakeInput(150, 118, 1 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Release(in);
		c.BeginFrame(in, &g_atlas);
		for (int i = 0; i < 2; ++i)
		{
			bool twice = false;
			const Id id = c.MakeId("short", i);
			if (ListRow(c, MakeRect(100, 100 + i * 20.f, 200, 20), id, false, twice)) clicked = i;
			if (c.Hot(id)) hot_row = i;
		}
		c.EndFrame();
	}
	CHECK(hot_row == 1);
	CHECK(clicked == 1);

	// A double click there: only the hot row reports it, in the frame after the press.
	int doubled[2] = { 0, 0 };
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(150, 118, 2 + frame * 0.1);
		if (frame == 1) { Press(in); in.double_click = true; }
		if (frame == 2) Release(in);
		c.BeginFrame(in, &g_atlas);
		for (int i = 0; i < 2; ++i)
		{
			bool twice = false;
			ListRow(c, MakeRect(100, 100 + i * 20.f, 200, 20), c.MakeId("short", i), false, twice);
			if (twice) ++doubled[i];
		}
		c.EndFrame();
	}
	CHECK(doubled[0] == 0 && doubled[1] == 1);
}

// A press and its release in one long frame: the click is reported on the next frame, and a
// text field is focused by it.
static void press_and_release_in_one_frame_still_clicks()
{
	CContext c;
	SInput in = MakeInput(150, 110, 0); Press(in); in.down[0] = false; in.released[0] = true;
	CHECK(!ButtonFrame(c, in));
	CHECK(!c.Active(c.MakeId("Save")));          // released: nothing is held
	CHECK(c.MouseTaken());                        // but the click was consumed: the world does not get it
	in = MakeInput(150, 110, 0.1);
	CHECK(ButtonFrame(c, in));
	in = MakeInput(150, 110, 0.2);
	CHECK(!ButtonFrame(c, in));

	std::string value = "old";
	in = MakeInput(150, 115, 1); Press(in); in.down[0] = false; in.released[0] = true; TextFrame(c, in, value);
	in = MakeInput(150, 115, 1.1); TextFrame(c, in, value);
	in = MakeInput(150, 115, 1.2); TextFrame(c, in, value);
	CHECK(c.Focused(c.MakeId("name")));

	// A number field and the dial take such a click as well (G1a-M2): the field the focus, the dial
	// points at the pointer.
	CContext c2;
	float number = 4;
	in = MakeInput(150, 115, 2); Press(in); in.down[0] = false; in.released[0] = true;
	CHECK(!FieldFrame(c2, in, number));
	in = MakeInput(150, 115, 2.1); CHECK(!FieldFrame(c2, in, number));
	in = MakeInput(150, 115, 2.2); FieldFrame(c2, in, number);
	CHECK(c2.Focused(c2.MakeId("x")) && number == 4);
	CContext c3;
	float degrees = 0;
	bool dragging = false;
	for (int frame = 0; frame < 3; ++frame)
	{
		in = MakeInput(260, 200, 3 + frame * 0.1);                        // right of the centre: 90 degrees
		if (frame == 0) { Press(in); in.down[0] = false; in.released[0] = true; }
		c3.BeginFrame(in, &g_atlas);
		Dial(c3, MakeRect(100, 100, 200, 200), "yaw", degrees, kAccent, 5, dragging);
		c3.EndFrame();
	}
	CHECK(close_to(degrees, 90) && !dragging);
	if (g_test_fail) printf("  dial %.3f\n", degrees);
}

// A press in the margin that the hit box adds around a low field (kHitMinH) is a press on the field,
// not elsewhere: it neither commits nor ends the focus (G1a-M3).
static void press_in_the_hit_margin_keeps_the_focus()
{
	CContext c;
	float value = 4;
	const SRect box = MakeRect(100, 100, 120, 16);                          // lower than kHitMinH
	for (int frame = 0; frame < 6; ++frame)
	{
		SInput in = MakeInput(150, 108, frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Release(in);
		if (frame == 3) Type(in, "7");
		if (frame == 4) { in = MakeInput(150, 119, frame * 0.1); Press(in); }  // below the box, inside the hit box
		if (frame == 5) { in = MakeInput(150, 119, frame * 0.1); Release(in); }
		c.BeginFrame(in, &g_atlas);
		CHECK(!NumberField(c, box, "n", value, 1, -100, 100, 0));
		c.EndFrame();
		if (frame >= 2) CHECK(c.Focused(c.MakeId("n")));
	}
	CHECK(value == 4 && c.Toolkit().edit_text.find('7') != std::string::npos);
}

// The wheel over a number field inside a scroll region that scrolls moves the region, not the value;
// where the region cannot scroll the field takes it (G1a-M1). A region that cannot scroll leaves the
// wheel to a region around it (G1a-M7).
static void wheel_goes_to_the_region_that_scrolls()
{
	for (int scrolls = 0; scrolls < 2; ++scrolls)
	{
		CContext c;
		float value = 2, y = 0;
		const float content = scrolls ? 1000.f : 100.f;
		for (int frame = 0; frame < 3; ++frame)
		{
			SInput in = MakeInput(150, 115, frame * 0.1);
			if (frame == 1) in.wheel = -1;
			c.BeginFrame(in, &g_atlas);
			BeginScroll(c, MakeRect(90, 90, 200, 300), "list", content, y);
			NumberField(c, MakeRect(100, 100, 120, 30), "x", value, 0.1f, -100, 100, 1);
			EndScroll(c);
			c.EndFrame();
		}
		if (scrolls) CHECK(value == 2 && y == 48);
		else CHECK(close_to(value, 1.9f) && y == 0);
		if (g_test_fail) { printf("  scrolls %d: value %.3f y %.1f\n", scrolls, value, y); return; }
	}
	CContext c;
	float outer = 0, inner = 0;
	for (int frame = 0; frame < 3; ++frame)
	{
		SInput in = MakeInput(150, 150, frame * 0.1);
		if (frame == 1) in.wheel = -1;
		c.BeginFrame(in, &g_atlas);
		BeginScroll(c, MakeRect(50, 50, 300, 300), "outer", 1000, outer);
		BeginScroll(c, MakeRect(100, 100, 100, 100), "inner", 50, inner);    // its content fits
		EndScroll(c);
		EndScroll(c);
		c.EndFrame();
	}
	CHECK(inner == 0 && outer == 48);
}

// SetFocus on the field that has the focus keeps its open edit.
static void set_focus_again_keeps_the_edit()
{
	CContext c;
	std::string value = "old";
	const Id id = c.MakeId("name");
	SInput in = MakeInput(150, 115, 0); Press(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.1); Release(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.2); Type(in, "abc"); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "abc");
	in = MakeInput(150, 115, 0.3);
	c.BeginFrame(in, &g_atlas); TextField(c, MakeRect(100, 100, 200, 30), "name", value, 12); c.SetFocus(id); c.EndFrame();
	in = MakeInput(150, 115, 0.4); TextFrame(c, in, value);
	CHECK(c.Focused(id));
	CHECK(c.Toolkit().edit_text == "abc");
}

// A quick click on two overlapping buttons: the one drawn later takes it, the other does not fire.
static void quick_click_goes_to_the_later_of_two_overlapping_buttons()
{
	CContext c;
	int fired[2] = { 0, 0 };
	for (int frame = 0; frame < 3; ++frame)
	{
		SInput in = MakeInput(150, 110, frame * 0.1);
		if (frame == 0) { Press(in); in.down[0] = false; in.released[0] = true; }
		c.BeginFrame(in, &g_atlas);
		if (Button(c, MakeRect(100, 100, 120, 32), "under")) ++fired[0];
		if (Button(c, MakeRect(120, 100, 120, 32), "over")) ++fired[1];
		c.EndFrame();
		if (frame == 0) CHECK(c.MouseTaken());
	}
	CHECK(fired[0] == 0 && fired[1] == 1);
}

// SetFocus on another field and then back on the focused one in one frame: the focus does not
// change, so the open edit stays.
static void set_focus_away_and_back_keeps_the_edit()
{
	CContext c;
	std::string value = "old";
	const Id id = c.MakeId("name"), other = c.MakeId("other");
	SInput in = MakeInput(150, 115, 0); Press(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.1); Release(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.2); Type(in, "abc"); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "abc");
	in = MakeInput(150, 115, 0.3);
	c.BeginFrame(in, &g_atlas); TextField(c, MakeRect(100, 100, 200, 30), "name", value, 12); c.SetFocus(other); c.SetFocus(id); c.EndFrame();
	in = MakeInput(150, 115, 0.4); TextFrame(c, in, value);
	CHECK(c.Focused(id));
	CHECK(c.Toolkit().edit_text == "abc");
}

// The cursor picture hangs to the bottom right of the tip: the tooltip sits bottom left, or above when the left is short.
static bool TooltipBox(float mx, float my, float scale, float& x0, float& y0, float& x1, float& y1)
{
	CContext c;
	bool found = false;
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(mx, my, 5 + frame * 0.2); in.scale = scale;
		c.BeginFrame(in, &g_atlas);
		IconButton(c, MakeRect(mx - 22, my - 22, 44, 44), eIconUndo, "Undo");
		Tooltips(c);
		if (frame == 3)
		{
			x0 = y0 = 1e9f; x1 = y1 = -1e9f;
			for (const SVertex& v : c.Overlay().Vertices())
				if (v.color == kMenuFill)
				{
					found = true;
					x0 = v.x < x0 ? v.x : x0; x1 = v.x > x1 ? v.x : x1; y0 = v.y < y0 ? v.y : y0; y1 = v.y > y1 ? v.y : y1;
				}
		}
		c.EndFrame();
	}
	return found;
}

static void tooltip_sits_bottom_left_of_pointer()
{
	float x0, y0, x1, y1;
	CHECK(TooltipBox(600, 400, 1, x0, y0, x1, y1));
	CHECK(x1 < 600 && x1 > 0);                                         // right edge left of the tip
	CHECK(y0 > 400);                                                   // below the tip
	CHECK(TooltipBox(20, 400, 1, x0, y0, x1, y1));
	CHECK(x0 >= 0);                                                    // kept on screen
	CHECK(y1 < 400);                                                   // no room on the left: above the tip
	CHECK(TooltipBox(600, 1070, 1, x0, y0, x1, y1));
	CHECK(y1 < 1070 && x1 < 600);                                      // no room below: above the tip, still left of it
	CHECK(TooltipBox(20, 10, 1, x0, y0, x1, y1));
	CHECK(y0 > 10);                                                    // no room above either: stays below, not over the tip
	CHECK(TooltipBox(600, 400, 2, x0, y0, x1, y1));
	CHECK(x1 < 600 && y0 > 400);                                       // the same at scale 2
}

static void tooltip_waits_and_typing_rules()
{
	// A tooltip appears after kTooltipSeconds on the same widget.
	CContext c;
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(122, 122, 5 + frame * 0.2);
		c.BeginFrame(in, &g_atlas);
		IconButton(c, MakeRect(100, 100, 44, 44), eIconUndo, "Undo");
		Tooltips(c);
		const bool shown = !c.Overlay().Vertices().empty();
		c.EndFrame();
		CHECK(shown == (frame * 0.2 >= kTooltipSeconds));
	}
	// A number field: no digit or point in front of a sign.
	float value = 0;
	SInput in = MakeInput(150, 115, 0); Press(in); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.05); Release(in); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.1); Type(in, "-5"); FieldFrame(c, in, value);
	in = MakeInput(150, 115, 0.2); Key(in, eKeyHome); Type(in, "3."); FieldFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "-5");                              // refused: "3-5" is no number
	in = MakeInput(150, 115, 0.3); Type(in, "1"); Key(in, eKeyEnter);
	CHECK(FieldFrame(c, in, value));
	CHECK(close_to(value, -5));                                        // the caret stayed in front of the sign: "1" was refused too
}

// Alt turns the dial by 0.1 degree per pixel, Alt with Left Ctrl by 0.01.
static void dial_alt_and_ctrl()
{
	for (int ctrl = 0; ctrl < 2; ++ctrl)
	{
		CContext c;
		float degrees = 10;
		bool dragging = false;
		const SRect r = MakeRect(100, 100, 132, 132);
		for (int frame = 0; frame < 4; ++frame)
		{
			SInput in = MakeInput(166 + frame * 50.f, 120, frame * 0.1);
			in.alt = true; in.ctrl = ctrl != 0;
			if (frame == 0) Press(in); else if (frame < 3) Hold(in); else Release(in);
			c.BeginFrame(in, &g_atlas);
			Dial(c, r, "yaw", degrees, kCatLook, 5.f, dragging);
			c.EndFrame();
		}
		CHECK(close_to(degrees, ctrl ? 11.5f : 25.f, 0.01f));          // 150 px: two moves while held and the one of the release
	}
}

// The draw scale: height / 1080 times the interface scale, never below 0.5 and never above 3.
static void draw_scale_has_a_floor_and_a_ceiling()
{
	CHECK(close_to(DrawScale(1080, 1), 1));
	CHECK(close_to(DrawScale(720, 1), 720.f / 1080.f));
	CHECK(close_to(DrawScale(1080, 0.5f), 0.5f));
	CHECK(close_to(DrawScale(600, 0.5f), 0.5f));                   // 0.278 raised
	CHECK(close_to(DrawScale(480, 1), 0.5f));                      // 0.444 raised
	CHECK(close_to(DrawScale(1440, 2), 1440.f / 1080.f * 2));
	CHECK(close_to(DrawScale(2160, 2), 3));                        // 4 held
}

// A widget that holds text is never lower than the text: at draw scales down to 0.22 every text of a
// menu, a toast, a button, a toggle button, a chip, a field, tabs and a segmented control is whole
// inside its clip and lies inside a box the widget drew (not its shadow), although the caller gives
// each widget only its scaled metric as height. Measured with the real font where GDI gives one.
static void text_never_leaves_its_widget()
{
	printf("  (measured with the %s font metrics)\n", RealAtlas(1) ? "real (GDI)" : "fake");
	const float scales[6] = { 0.22f, 0.35f, 0.444f, 0.5f, 0.556f, 1 };
	for (int s = 0; s < 6; ++s)
	{
		const SAtlas* atlas = RealAtlas(scales[s]) ? RealAtlas(scales[s]) : &g_atlas;
		CContext c;
		SDrawLog log, overlay;
		c.Draw().SetLog(&log);
		c.Overlay().SetLog(&overlay);
		bool open = true;
		for (int frame = 0; frame < 2; ++frame)
		{
			SInput in = MakeInput(5, 1000, 10 + frame);
			in.scale = scales[s];
			c.BeginFrame(in, atlas);
			const float x = 50, w = 300;
			float y = 20;
			Button(c, MakeRect(x, y, w, c.Px(kButtonH)), "Save the script"); y += 60;
			ToggleButton(c, MakeRect(x, y, w, c.Px(kButtonH)), "Loop, jump", true, kAccent); y += 60;
			Chip(c, MakeRect(x, y, w, c.Px(kChipH)), "+forward", kCatLook); y += 60;
			bool remove = false;
			RemovableChip(c, MakeRect(x, y, w, c.Px(kChipH)), "-jump", kCatLook, remove); y += 60;
			float number = 12.5f;
			NumberField(c, MakeRect(x, y, w, c.Px(kFieldH)), "number", number, 0.1f, -100, 100, 1, "X"); y += 60;
			std::string text = "a label";
			TextField(c, MakeRect(x, y, w, c.Px(kFieldH)), "text", text, 40); y += 60;
			static const char* const tabs[1] = { "Movement" };
			static const Color tab_colors[1] = { kCatLook };
			int tab = 0;
			Tabs(c, MakeRect(x, y, w, c.Px(kTabH)), tabs, tab_colors, 1, tab); y += 60;
			static const char* const segments[3] = { "Path", "Ticks", "Off" };
			int segment = 1;
			Segmented(c, MakeRect(x, y, w, c.Px(kFieldH)), segments, 3, segment, kAccent); y += 60;
			static const char* const items[3] = { "Save", "Exit the editor", "Settings" };
			Menu(c, "menu", 500, 20, items, 3, open);
			std::vector<std::string> texts(1, "Cannot save: read-only");
			std::vector<Color> dots(1, kAccent);
			std::vector<double> started(1, 9.0);
			Toasts(c, MakeRect(900, 20, 1900, 400), texts, dots, started);
			c.EndFrame();
		}
		const SDrawLog* logs[2] = { &log, &overlay };
		int checked = 0;
		for (int l = 0; l < 2; ++l)
			for (size_t i = 0; i < logs[l]->texts.size(); ++i)
			{
				const STextRun& t = logs[l]->texts[i];
				if (!(t.color >> 24) || t.text.empty()) continue;
				++checked;
				bool in_box = false;
				for (size_t k = 0; k < logs[l]->fills.size(); ++k)
				{
					const SFillRun& f = logs[l]->fills[k];
					if ((f.color & 0x00FFFFFF) != (kShadow & 0x00FFFFFF) && BoxInside(t.ink, f.bounds)) in_box = true;
				}
				CHECK(TextUnclipped(t) && in_box);
				if (!TextUnclipped(t) || !in_box) printf("  ... \"%s\" at draw scale %g\n", t.text.c_str(), scales[s]);
			}
		CHECK(checked >= 13);
	}
}

// The dial writes its value with three decimals, in the largest font in which -179.999 fits inside the ring.
static void dial_text_three_decimals()
{
	const float boxes[2] = { 132.f, 88.f }, scales[2] = { 1.f, 0.667f };
	for (int k = 0; k < 2; ++k)
	{
		const SAtlas* atlas = RealAtlas(scales[k]) ? RealAtlas(scales[k]) : &g_atlas;
		const float values[2] = { -179.999f, 12.3456f };
		const char* const want[2] = { "-179.999", "12.346" };
		EFont fonts[2] = { eFontSmall, eFontSmall };
		for (int v = 0; v < 2; ++v)
		{
			CContext c;
			SDrawLog log;
			SInput in = MakeInput(5, 5, 0); in.scale = scales[k];
			c.BeginFrame(in, atlas);
			c.Draw().SetLog(&log);
			float degrees = values[v];
			bool dragging = false;
			const SRect r = MakeRect(100, 100, boxes[k], boxes[k]);
			Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging);
			c.Draw().SetLog(0);
			const float inner = 2 * (Snap(boxes[k] * kDialRadiusRatio) - c.Px(kDialRing) - c.Px(kDialKnob));
			const STextRun* t = 0;
			for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text == want[v]) t = &log.texts[i];
			CHECK(t != 0);
			if (t) { fonts[v] = t->font; if (v == 0) CHECK(t->w <= inner); }
			if (!t) printf("  box %g: no text \"%s\"\n", boxes[k], want[v]);
			c.EndFrame();
		}
		CHECK(fonts[0] == fonts[1]);
	}
}

// The number keeps its font when the drag starts: the knob grows while dragged, the fit is measured without it.
static void dial_font_steady_while_dragged()
{
	int differing_boxes = 0;
	for (int box = 60; box <= 200; ++box)
	{
		EFont font[2] = { eFontSmall, eFontSmall };
		for (int drag = 0; drag < 2; ++drag)
		{
			CContext c;
			SDrawLog log;
			float degrees = 30.f;
			bool dragging = false;
			const SRect r = MakeRect(100, 100, (float)box, (float)box);
			const float x = 100 + box * 0.5f, y = 100 + box * 0.1f;           // above the centre
			for (int frame = 0; frame < 3; ++frame)
			{
				SInput in = MakeInput(x, y, frame * 0.1);
				if (drag && frame == 1) Press(in);
				if (drag && frame == 2) Hold(in);
				c.BeginFrame(in, &g_atlas);
				log.texts.clear();
				c.Draw().SetLog(&log);
				Dial(c, r, "yaw", degrees, kCatLook, 0.f, dragging);
				c.Draw().SetLog(0);
				c.EndFrame();
			}
			CHECK(dragging == (drag != 0));
			CHECK(!log.texts.empty());
			if (!log.texts.empty()) font[drag] = log.texts[0].font;
		}
		CHECK(font[0] == font[1]);
		if (font[0] != font[1]) ++differing_boxes;
	}
	if (differing_boxes) printf("  %d box sizes change font at the press\n", differing_boxes);
}

// The dial turns about its centre at the press, also when its panel moves it during the drag.
static void dial_keeps_its_centre_while_moved()
{
	CContext c;
	float degrees = 0;
	bool dragging = false;
	for (int frame = 0; frame < 5; ++frame)
	{
		const SRect r = MakeRect(100, 100 + (frame >= 3 ? 40.f : 0.f), 132, 132);      // moved down by 40 px during the drag
		SInput in = frame < 3 ? MakeInput(166, 166 - 50, frame * 0.1) : MakeInput(166 + 50, 166, frame * 0.1);   // above the centre, then right of where it was
		if (frame == 1) Press(in); else if (frame == 2 || frame == 3) Hold(in); else if (frame == 4) Release(in);
		c.BeginFrame(in, &g_atlas);
		Dial(c, r, "yaw", degrees, kCatLook, 5.f, dragging);
		c.EndFrame();
	}
	CHECK(close_to(degrees, 90.f, 0.01f));                                           // right of the centre at the press (about the moved centre: 51)
}

// A segment label cut with an ellipsis shows its full text as the tooltip under the pointer; an
// uncut one requests none.
static void cut_label_has_its_text_as_tooltip()
{
	const char* const labels[2] = { "Ok", "A label far too long for its segment" };
	for (int k = 0; k < 2; ++k)
	{
		CContext c;
		int selected = 0;
		SDrawLog log;
		const float x = k ? 175.f : 125.f;             // over the first or the second segment
		c.BeginFrame(MakeInput(x, 115, 0), &g_atlas);
		c.Draw().SetLog(&log);
		Segmented(c, MakeRect(100, 100, 100, 30), labels, 2, selected, kAccent);
		const std::string tip = c.TooltipText();
		c.Draw().SetLog(0);
		c.EndFrame();
		if (k == 0) CHECK(tip.empty());
		else CHECK(tip == labels[1]);
		if (g_test_fail) printf("  segment %d: tooltip \"%s\"\n", k, tip.c_str());
	}
}

// An empty editable field shows its placeholder in kTextPlaceholder, not in the disabled colour.
static void placeholder_is_not_disabled()
{
	for (int focused = 0; focused < 2; ++focused)
	{
		CContext c;
		std::string value;
		if (focused) c.SetFocus(c.MakeId("name"));
		SDrawLog log;
		c.BeginFrame(MakeInput(5, 5, 0), &g_atlas);
		c.Draw().SetLog(&log);
		TextField(c, MakeRect(100, 100, 200, 30), "name", value, 12, "type a name");
		c.Draw().SetLog(0);
		c.EndFrame();
		const STextRun* t = 0;
		for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text == "type a name") t = &log.texts[i];
		CHECK(t != 0 && t->color == kTextPlaceholder);
	}
}

// ---------------------------------------------------------------------------------------------
// The multi-line text area
// ---------------------------------------------------------------------------------------------
static double g_area_time = 0;
static const SRect kAreaRect = { 100, 100, 500, 300 };

// One frame of the area at kAreaRect, the pointer away from it unless the input says otherwise.
static bool AreaFrame(CContext& c, const SInput& in, STextArea& s, bool read_only = false)
{
	c.BeginFrame(in, &g_atlas);
	const bool changed = TextArea(c, kAreaRect, "area", s, read_only);
	c.EndFrame();
	return changed;
}

static SInput AreaInput() { return MakeInput(20, 20, g_area_time += 0.01); }

// A context whose area has focus (the focus lands at the end of the frame that asked for it).
static void AreaFocus(CContext& c, STextArea& s)
{
	c.SetFocus(c.MakeId("area"));
	AreaFrame(c, AreaInput(), s);
	CHECK(c.Focused(c.MakeId("area")));
}

static bool AreaKey(CContext& c, STextArea& s, EKey key, bool ctrl = false, bool shift = false, bool read_only = false)
{
	SInput in = AreaInput();
	in.ctrl = ctrl; in.shift = shift;
	Key(in, key);
	return AreaFrame(c, in, s, read_only);
}

static bool AreaType(CContext& c, STextArea& s, const char* text, bool read_only = false)
{
	SInput in = AreaInput();
	Type(in, text);
	return AreaFrame(c, in, s, read_only);
}

// The line height, the x where the text begins and the x of the end of text in the first line of
// the box, as the widget lays them out.
static float AreaLineHeight()
{
	CContext c; c.BeginFrame(MakeInput(0, 0, 0), &g_atlas);
	const float h = (float)ceil(c.Draw().LineHeight(kTextAreaFont));
	c.EndFrame();
	return h;
}

static float AreaTextWidth(const char* text)
{
	CContext c; c.BeginFrame(MakeInput(0, 0, 0), &g_atlas);
	const float w = c.Draw().TextWidth(kTextAreaFont, text, text + strlen(text));
	c.EndFrame();
	return w;
}

static float AreaTextX(int digits)
{
	return kAreaRect.x0 + digits * AreaTextWidth("0") + 2 * kTextAreaGutterPad + kTextAreaPadX;
}

static float AreaLineY(int line) { return kAreaRect.y0 + kTextAreaPadY + (line + 0.5f) * AreaLineHeight(); }

// A click: the press, the frame that sees it and the release.
static void AreaClick(CContext& c, STextArea& s, float x, float y, bool shift = false, bool twice = false)
{
	SInput in = MakeInput(x, y, g_area_time += 0.01); AreaFrame(c, in, s);
	in = MakeInput(x, y, g_area_time += 0.01); Press(in); in.shift = shift; in.double_click = twice; AreaFrame(c, in, s);
	in = MakeInput(x, y, g_area_time += 0.01); Hold(in); in.shift = shift; AreaFrame(c, in, s);
	in = MakeInput(x, y, g_area_time += 0.01); Release(in); in.shift = shift; AreaFrame(c, in, s);
}

static void area_types_and_edits_lines()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	CHECK(AreaType(c, s, "ab"));
	CHECK(s.text == "ab" && s.caret == 2 && s.anchor == 2);
	CHECK(!AreaType(c, s, ""));
	CHECK(AreaKey(c, s, eKeyEnter));
	CHECK(AreaType(c, s, "cd"));
	CHECK(s.text == "ab\ncd" && s.caret == 5);
	CHECK(AreaKey(c, s, eKeyTab));
	CHECK(s.text == "ab\ncd\t");
	CHECK(AreaKey(c, s, eKeyBackspace));
	CHECK(s.text == "ab\ncd");
	// Backspace at the start of a line joins it to the one above.
	AreaKey(c, s, eKeyHome);
	CHECK(s.caret == 3);
	CHECK(AreaKey(c, s, eKeyBackspace));
	CHECK(s.text == "abcd" && s.caret == 2);
	// Delete takes the character behind the caret, a line end too; at the end it does nothing.
	CHECK(AreaKey(c, s, eKeyDelete));
	CHECK(s.text == "abd");
	AreaKey(c, s, eKeyEnd);
	CHECK(!AreaKey(c, s, eKeyDelete));
	s.text = "ab\ncd"; s.caret = 2; s.anchor = 2;
	CHECK(AreaKey(c, s, eKeyDelete));
	CHECK(s.text == "abcd");
	// Typed control characters are not text.
	CHECK(!AreaType(c, s, "\x01\x7f"));
	// Esc and Save are the caller's: no change, and the keys stay in the input for it.
	CHECK(!AreaKey(c, s, eKeyEscape));
	CHECK(!AreaKey(c, s, eKeySave, true));
	CHECK(s.text == "abcd");
}

static void area_moves_the_caret()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	s.text = "abcdef\nab\nabcdef"; s.caret = 5; s.anchor = 5;
	AreaKey(c, s, eKeyDown);
	CHECK(s.caret == 9 && s.anchor == 9);                         // the short line: its end
	AreaKey(c, s, eKeyDown);
	CHECK(s.caret == 15);                                         // the column of the first line again
	AreaKey(c, s, eKeyUp); AreaKey(c, s, eKeyUp);
	CHECK(s.caret == 5);
	AreaKey(c, s, eKeyUp);
	CHECK(s.caret == 0);                                          // Up on the first line goes to the start
	AreaKey(c, s, eKeyDown); AreaKey(c, s, eKeyDown); AreaKey(c, s, eKeyDown);
	CHECK(s.caret == 16);                                         // and Down on the last to the end
	AreaKey(c, s, eKeyHome);
	CHECK(s.caret == 10);
	AreaKey(c, s, eKeyEnd);
	CHECK(s.caret == 16);
	AreaKey(c, s, eKeyHome, true);
	CHECK(s.caret == 0 && s.anchor == 0);
	AreaKey(c, s, eKeyEnd, true);
	CHECK(s.caret == 16);
	AreaKey(c, s, eKeyLeft);
	CHECK(s.caret == 15);
	AreaKey(c, s, eKeyRight); AreaKey(c, s, eKeyRight);
	CHECK(s.caret == 16);
	// By word.
	s.text = "foo bar  baz"; s.caret = 0; s.anchor = 0;
	AreaKey(c, s, eKeyRight, true);
	CHECK(s.caret == 4);
	AreaKey(c, s, eKeyRight, true);
	CHECK(s.caret == 9);
	AreaKey(c, s, eKeyLeft, true);
	CHECK(s.caret == 4);
	AreaKey(c, s, eKeyLeft, true);
	CHECK(s.caret == 0);
}

static void area_page_keys_keep_the_caret_in_view()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	for (int i = 0; i < 100; ++i) s.text += "line\n";
	s.caret = s.anchor = 0;
	const float lh = AreaLineHeight();
	const int visible = (int)floorf((Height(kAreaRect) - 2 * kTextAreaPadY) / lh);
	AreaKey(c, s, eKeyPageDown);
	CHECK(s.caret == visible * 5);                                // "line\n" is 5 bytes
	CHECK(s.scroll_y > 0);
	float top = visible * lh;
	CHECK(top >= s.scroll_y - 0.01f && top + lh <= s.scroll_y + Height(kAreaRect) - 2 * kTextAreaPadY + 0.01f);
	AreaKey(c, s, eKeyPageDown);
	CHECK(s.caret == visible * 2 * 5);
	AreaKey(c, s, eKeyPageUp); AreaKey(c, s, eKeyPageUp);
	CHECK(s.caret == 0 && s.scroll_y == 0);
	// Down past the lower edge scrolls too.
	for (int i = 0; i < visible + 5; ++i) AreaKey(c, s, eKeyDown);
	top = (visible + 5) * lh;
	CHECK(s.scroll_y > 0 && top + lh <= s.scroll_y + Height(kAreaRect) - 2 * kTextAreaPadY + 0.01f);
	AreaKey(c, s, eKeyEnd, true);
	CHECK(s.caret == (int)s.text.size());
	CHECK(s.scroll_y > 0);
}

static std::string g_hook_last;
static bool HookGet(std::string& out) { out = "from hook"; return true; }
static void HookSet(const std::string& text) { g_hook_last = text; }

static void area_selection_and_clipboard()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	s.text = "hello"; s.caret = 0; s.anchor = 0;
	AreaKey(c, s, eKeyRight, false, true); AreaKey(c, s, eKeyRight, false, true);
	CHECK(s.anchor == 0 && s.caret == 2);
	CHECK(AreaType(c, s, "X"));
	CHECK(s.text == "Xllo" && s.caret == 1 && s.anchor == 1);
	// Without Shift a selection collapses to its side.
	s.caret = 3; s.anchor = 1;
	AreaKey(c, s, eKeyLeft);
	CHECK(s.caret == 1 && s.anchor == 1);
	s.caret = 3; s.anchor = 1;
	AreaKey(c, s, eKeyRight);
	CHECK(s.caret == 3 && s.anchor == 3);
	// Select all, cut, paste.
	s.text = "abc\ndef"; s.caret = 0; s.anchor = 0;
	AreaKey(c, s, eKeySelectAll, true);
	CHECK(s.anchor == 0 && s.caret == 7);
	CHECK(AreaKey(c, s, eKeyCut, true));
	CHECK(s.text.empty());
	CHECK(AreaKey(c, s, eKeyPaste, true));
	CHECK(s.text == "abc\ndef" && s.caret == 7);
	// Copy leaves the text; paste replaces the selection.
	s.anchor = 1; s.caret = 2;
	CHECK(!AreaKey(c, s, eKeyCopy, true));
	CHECK(widgets_detail::g_clipboard_local == "b");
	s.anchor = 0; s.caret = 3;
	CHECK(AreaKey(c, s, eKeyPaste, true));
	CHECK(s.text == "b\ndef" && s.caret == 1);
	// A paste drops '\r' and the control characters except '\n' and '\t'.
	widgets_detail::ClipboardSet(std::string("a\r\nb\x01" "c\x7f\td\x1b"));
	s.text.clear(); s.caret = s.anchor = 0;
	CHECK(AreaKey(c, s, eKeyPaste, true));
	CHECK(s.text == "a\nbc\td");
	// An empty clipboard pastes nothing.
	widgets_detail::ClipboardSet(std::string());
	CHECK(!AreaKey(c, s, eKeyPaste, true));
	// The hooks replace the local string.
	SetClipboardHooks(HookGet, HookSet);
	s.text.clear(); s.caret = s.anchor = 0;
	CHECK(AreaKey(c, s, eKeyPaste, true));
	CHECK(s.text == "from hook");
	AreaKey(c, s, eKeySelectAll, true); AreaKey(c, s, eKeyCopy, true);
	CHECK(g_hook_last == "from hook");
	SetClipboardHooks(0, 0);
}

static void area_undo_and_redo()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	AreaType(c, s, "a"); AreaType(c, s, "b"); AreaType(c, s, "c");
	CHECK(s.undo.size() == 1);                                    // one run of typing, one step
	AreaKey(c, s, eKeyEnter);
	AreaType(c, s, "x");
	CHECK(s.text == "abc\nx" && s.undo.size() == 3);
	CHECK(AreaKey(c, s, eKeyUndo, true));
	CHECK(s.text == "abc\n" && s.caret == 4);
	CHECK(AreaKey(c, s, eKeyUndo, true));
	CHECK(s.text == "abc");
	CHECK(AreaKey(c, s, eKeyRedo, true));
	CHECK(s.text == "abc\n");
	CHECK(AreaKey(c, s, eKeyRedo, true));
	CHECK(s.text == "abc\nx");
	CHECK(!AreaKey(c, s, eKeyRedo, true));
	AreaKey(c, s, eKeyUndo, true); AreaKey(c, s, eKeyUndo, true); AreaKey(c, s, eKeyUndo, true);
	CHECK(s.text.empty());
	CHECK(!AreaKey(c, s, eKeyUndo, true));
	// A new change drops the redo steps.
	AreaType(c, s, "q");
	CHECK(s.redo.empty());
	// A move ends the run of typing; Backspace runs are one step too.
	AreaKey(c, s, eKeyLeft);
	AreaType(c, s, "r");
	CHECK(s.text == "rq" && s.undo.size() == 2);
	s.text = "abcdef"; s.caret = s.anchor = 6; s.undo.clear(); s.redo.clear(); s.run = 0;
	AreaKey(c, s, eKeyBackspace); AreaKey(c, s, eKeyBackspace);
	CHECK(s.text == "abcd" && s.undo.size() == 1);
	AreaKey(c, s, eKeyUndo, true);
	CHECK(s.text == "abcdef" && s.caret == 6);
	// The history is capped.
	STextArea t;
	CContext c2; AreaFocus(c2, t);
	for (int i = 0; i < kTextAreaUndoMax + 20; ++i) { AreaKey(c2, t, eKeyEnter); }
	CHECK((int)t.undo.size() == kTextAreaUndoMax);
}

static void area_read_only_refuses_changes()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	s.text = "abc\ndef"; s.caret = s.anchor = 3;
	widgets_detail::ClipboardSet("zzz");
	CHECK(!AreaType(c, s, "x", true));
	const EKey changing[] = { eKeyEnter, eKeyTab, eKeyBackspace, eKeyDelete };
	for (size_t i = 0; i < sizeof(changing) / sizeof(changing[0]); ++i) CHECK(!AreaKey(c, s, changing[i], false, false, true));
	CHECK(!AreaKey(c, s, eKeyPaste, true, false, true));
	CHECK(!AreaKey(c, s, eKeyUndo, true, false, true));
	CHECK(!AreaKey(c, s, eKeyRedo, true, false, true));
	CHECK(s.text == "abc\ndef" && s.undo.empty() && s.changes == 0);
	AreaKey(c, s, eKeySelectAll, true, false, true);
	CHECK(s.anchor == 0 && s.caret == 7);
	CHECK(!AreaKey(c, s, eKeyCut, true, false, true));
	CHECK(s.text == "abc\ndef" && widgets_detail::g_clipboard_local == "abc\ndef");     // cut copies but removes nothing
	widgets_detail::ClipboardSet("zzz");
	AreaKey(c, s, eKeyCopy, true, false, true);
	CHECK(widgets_detail::g_clipboard_local == "abc\ndef");
	AreaKey(c, s, eKeyLeft, false, false, true);
	CHECK(s.caret == 0 && s.anchor == 0);
	AreaKey(c, s, eKeyEnd, false, true, true);
	CHECK(s.caret == 3 && s.anchor == 0);
}

static void area_mouse_places_selects_and_scrolls()
{
	CContext c; STextArea s;
	s.text = "one\ntwo\nthree";
	// A click on the second line, right of its text, puts the caret at its end and takes the focus.
	AreaClick(c, s, 450, AreaLineY(1));
	CHECK(s.caret == 7 && s.anchor == 7);
	AreaFrame(c, AreaInput(), s);
	CHECK(c.Focused(c.MakeId("area")));
	// A click left of the text is at the start of the line.
	AreaClick(c, s, kAreaRect.x0 + 2, AreaLineY(2));
	CHECK(s.caret == 8 && s.anchor == 8);
	// Shift extends.
	AreaClick(c, s, 450, AreaLineY(0), true);
	CHECK(s.caret == 3 && s.anchor == 8);
	// In the middle of a character: the nearer boundary.
	const float x = AreaTextX(1) + AreaTextWidth("t") + AreaTextWidth("w") * 0.7f;
	AreaClick(c, s, x, AreaLineY(1));
	CHECK(s.caret == 6);
	// A drag from the end of the first line to the end of the second selects what lies between.
	SInput in = MakeInput(450, AreaLineY(0), g_area_time += 0.01); AreaFrame(c, in, s);
	in = MakeInput(450, AreaLineY(0), g_area_time += 0.01); Press(in); AreaFrame(c, in, s);
	in = MakeInput(450, AreaLineY(0), g_area_time += 0.01); Hold(in); AreaFrame(c, in, s);
	in = MakeInput(450, AreaLineY(1), g_area_time += 0.01); Hold(in); AreaFrame(c, in, s);
	CHECK(s.anchor == 3 && s.caret == 7);
	in = MakeInput(450, AreaLineY(1), g_area_time += 0.01); Release(in); AreaFrame(c, in, s);
	in = MakeInput(450, AreaLineY(2), g_area_time += 0.01); AreaFrame(c, in, s);
	CHECK(s.anchor == 3 && s.caret == 7);                          // the drag ended with the release
	// A press outside gives the focus up.
	in = MakeInput(20, 20, g_area_time += 0.01); Press(in); AreaFrame(c, in, s);
	CHECK(!c.Focused(c.MakeId("area")));
	in = MakeInput(20, 20, g_area_time += 0.01); Release(in); AreaFrame(c, in, s);
	CHECK(!c.KeysTaken());
}

static void area_double_click_selects_a_word()
{
	CContext c; STextArea s;
	s.text = "foo bar baz";
	const float x = AreaTextX(1) + AreaTextWidth("foo ") + AreaTextWidth("b") * 1.5f;
	AreaClick(c, s, x, AreaLineY(0), false, true);
	CHECK(s.anchor == 4 && s.caret == 7);
	// On a run of blanks: the run.
	s.text = "foo   bar";
	const float xb = AreaTextX(1) + AreaTextWidth("foo") + AreaTextWidth(" ") * 1.5f;
	AreaClick(c, s, xb, AreaLineY(0), false, true);
	CHECK(s.anchor == 3 && s.caret == 6);
}

// A double click that is held on for more frames keeps the word; dragging on grows it by whole words.
static void area_double_click_held_keeps_the_word()
{
	CContext c; STextArea s;
	s.text = "foo bar baz";
	const float x = AreaTextX(1) + AreaTextWidth("foo ") + AreaTextWidth("b") * 1.5f;
	SInput in = MakeInput(x, AreaLineY(0), g_area_time += 0.01); AreaFrame(c, in, s);
	in = MakeInput(x, AreaLineY(0), g_area_time += 0.01); Press(in); in.double_click = true; AreaFrame(c, in, s);
	for (int i = 0; i < 3; ++i) { in = MakeInput(x, AreaLineY(0), g_area_time += 0.01); Hold(in); AreaFrame(c, in, s); }
	CHECK(s.anchor == 4 && s.caret == 7);
	const float xz = AreaTextX(1) + AreaTextWidth("foo bar b") + AreaTextWidth("a") * 0.5f;
	in = MakeInput(xz, AreaLineY(0), g_area_time += 0.01); Hold(in); AreaFrame(c, in, s);
	CHECK(s.anchor == 4 && s.caret == 11);
	in = MakeInput(xz, AreaLineY(0), g_area_time += 0.01); Release(in); AreaFrame(c, in, s);
	CHECK(s.anchor == 4 && s.caret == 11);
}

// The keys and the typed text of one frame are applied in the order they came.
static void area_replays_keys_and_text_in_order()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	SInput in = AreaInput();
	Type(in, "ab"); Key(in, eKeyEnter); Type(in, "c");
	AreaFrame(c, in, s);
	CHECK(s.text == "ab\nc" && s.caret == 4);
	s.text = ""; s.caret = s.anchor = 0; s.undo.clear(); s.redo.clear();
	in = AreaInput();
	Type(in, "xy"); Key(in, eKeyBackspace); Key(in, eKeyLeft); Type(in, "z");
	AreaFrame(c, in, s);
	CHECK(s.text == "zx" && s.caret == 1);
}

// Ctrl+Backspace and Ctrl+Delete delete a word.
static void area_ctrl_backspace_and_delete_take_a_word()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	s.text = "foo bar baz"; s.caret = s.anchor = 7;
	CHECK(AreaKey(c, s, eKeyBackspace, true));
	CHECK(s.text == "foo  baz" && s.caret == 4);
	s.text = "foo bar baz"; s.caret = s.anchor = 4;
	CHECK(AreaKey(c, s, eKeyDelete, true));
	CHECK(s.text == "foo baz" && s.caret == 4);
}

static void area_wheel_scrolls_once()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	for (int i = 0; i < 100; ++i) s.text += "line\n";
	SInput in = MakeInput(200, 200, g_area_time += 0.01); in.wheel = -2;
	AreaFrame(c, in, s);
	const float lh = AreaLineHeight();
	CHECK(fabsf(s.scroll_y - 2 * kTextAreaWheelLines * lh) < 0.01f);
	in = MakeInput(200, 200, g_area_time += 0.01); in.wheel = 1;
	AreaFrame(c, in, s);
	CHECK(fabsf(s.scroll_y - 1 * kTextAreaWheelLines * lh) < 0.01f);
	in = MakeInput(200, 200, g_area_time += 0.01); in.wheel = 50;
	AreaFrame(c, in, s);
	CHECK(s.scroll_y == 0);
	// The pointer away from the box: no scroll.
	in = MakeInput(20, 20, g_area_time += 0.01); in.wheel = -2;
	AreaFrame(c, in, s);
	CHECK(s.scroll_y == 0);
	// Past the last line the view stops with the last line at its bottom.
	in = MakeInput(200, 200, g_area_time += 0.01); in.wheel = -1000;
	AreaFrame(c, in, s);
	CHECK(s.scroll_y > 0 && s.scroll_y <= 101 * lh - (Height(kAreaRect) - 2 * kTextAreaPadY) + 0.01f);
	// A wheel another widget used is not the area's.
	CContext c2; STextArea t; t.text = s.text;
	in = MakeInput(200, 200, g_area_time += 0.01); in.wheel = -2;
	c2.BeginFrame(in, &g_atlas);
	c2.Toolkit().wheel_used = true;
	TextArea(c2, kAreaRect, "area", t);
	c2.EndFrame();
	CHECK(t.scroll_y == 0);
}

static void area_keeps_keys_taken_while_focused()
{
	CContext c; STextArea s;
	AreaFrame(c, AreaInput(), s);
	CHECK(!c.KeysTaken());
	AreaFocus(c, s);
	AreaFrame(c, AreaInput(), s);
	CHECK(c.KeysTaken());
	AreaKey(c, s, eKeyEscape);
	CHECK(c.KeysTaken());                                          // Esc is the caller's to read, but the editor's keys stay off
	// Drawing: only the lines in view are drawn.
	CContext d; STextArea t;
	for (int i = 0; i < 5000; ++i) t.text += "some text on a line\n";
	SDrawLog log;
	d.BeginFrame(AreaInput(), &g_atlas);
	d.Draw().SetLog(&log);
	TextArea(d, kAreaRect, "area", t);
	d.Draw().SetLog(0);
	d.EndFrame();
	CHECK(log.texts.size() < 80);
}

// A tab advances to the next multiple of kTextAreaTabSpaces space widths.
static void area_tab_stops()
{
	CContext c; STextArea s;
	s.text = "a\tb";
	AreaFocus(c, s);
	SDrawLog log;
	c.BeginFrame(AreaInput(), &g_atlas);
	c.Draw().SetLog(&log);
	TextArea(c, kAreaRect, "area", s);
	c.Draw().SetLog(0);
	c.EndFrame();
	const float stop = kTextAreaTabSpaces * AreaTextWidth(" ");
	const STextRun* b = 0;
	for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text == "b") b = &log.texts[i];
	CHECK(b != 0 && b->ink.x0 >= AreaTextX(1) + stop - 1);
	// A click right of the tab is at the end; the caret column after the tab is the stop.
	AreaClick(c, s, 450, AreaLineY(0));
	CHECK(s.caret == 3);
	AreaClick(c, s, AreaTextX(1) + stop * 0.8f, AreaLineY(0));
	CHECK(s.caret == 2);                                           // nearer the end of the tab than its start
}

// Shift+Delete, Ctrl+Insert and Shift+Insert reach the single-line field as cut, copy and paste.
static void field_cut_copy_paste_and_select_all()
{
	CContext c;
	std::string value = "old";
	const Id id = c.MakeId("name");
	SInput in = MakeInput(150, 115, 0); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.1); Press(in); TextFrame(c, in, value);
	in = MakeInput(150, 115, 0.2); Release(in); TextFrame(c, in, value);
	CHECK(c.Focused(id));
	in = MakeInput(150, 115, 0.3); Type(in, "abcd"); TextFrame(c, in, value);         // all was selected: replaced
	CHECK(c.Toolkit().edit_text == "abcd");
	// Shift+Delete with no selection deletes the character behind the caret.
	in = MakeInput(150, 115, 0.4); Key(in, eKeyHome); Key(in, eKeyCut); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "bcd" && c.Toolkit().edit_caret == 0);
	// Ctrl+A selects all, Ctrl+C copies, typing replaces.
	in = MakeInput(150, 115, 0.5); Key(in, eKeySelectAll); Key(in, eKeyCopy); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_all && c.Toolkit().edit_text == "bcd");
	widgets_detail::ClipboardSet("");
	in = MakeInput(150, 115, 0.55); Key(in, eKeyCopy); TextFrame(c, in, value);
	std::string got; widgets_detail::ClipboardGet(got);
	CHECK(got == "bcd");
	in = MakeInput(150, 115, 0.6); Type(in, "x"); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "x");
	// Ctrl+A then Shift+Delete cuts everything to the clipboard.
	in = MakeInput(150, 115, 0.7); Key(in, eKeySelectAll); Key(in, eKeyCut); TextFrame(c, in, value);
	widgets_detail::ClipboardGet(got);
	CHECK(c.Toolkit().edit_text.empty() && got == "x");
	// Paste inserts the first line only, within max_chars (12).
	widgets_detail::ClipboardSet("hello\nworld");
	in = MakeInput(150, 115, 0.8); Key(in, eKeyPaste); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "hello" && c.Toolkit().edit_caret == 5);
	widgets_detail::ClipboardSet("0123456789");
	in = MakeInput(150, 115, 0.9); Key(in, eKeyPaste); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "hello0123456");
	// Paste with everything selected replaces the text.
	widgets_detail::ClipboardSet("zz");
	in = MakeInput(150, 115, 1.0); Key(in, eKeySelectAll); Key(in, eKeyPaste); TextFrame(c, in, value);
	CHECK(c.Toolkit().edit_text == "zz");
}

// A pasted text goes through the number field's filter.
static void number_field_paste_keeps_only_a_number()
{
	CContext c;
	float value = 5;
	SInput in = MakeInput(150, 115, 0); FieldFrame(c, in, value, 1, 0);
	in = MakeInput(150, 115, 0.1); Press(in); FieldFrame(c, in, value, 1, 0);
	in = MakeInput(150, 115, 0.2); Release(in); FieldFrame(c, in, value, 1, 0);
	CHECK(c.Focused(c.MakeId("x")));
	in = MakeInput(150, 115, 0.25); FieldFrame(c, in, value, 1, 0);   // the edit begins the frame after the focus
	const std::string shown = c.Toolkit().edit_text;
	CHECK(!shown.empty() && c.Toolkit().edit_all);
	widgets_detail::ClipboardSet("abc");
	in = MakeInput(150, 115, 0.3); Key(in, eKeyPaste); FieldFrame(c, in, value, 1, 0);
	CHECK(c.Toolkit().edit_text == shown && c.Toolkit().edit_all);   // nothing accepted: the number and its selection stay
	widgets_detail::ClipboardSet("-12x.5");
	in = MakeInput(150, 115, 0.4); Key(in, eKeyPaste); FieldFrame(c, in, value, 1, 0);
	CHECK(c.Toolkit().edit_text == "-12.5");
}

static void area_clamps_caret_and_anchor_set_by_the_caller()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	s.text = "abcdef"; s.caret = 6; s.anchor = 2;
	AreaFrame(c, AreaInput(), s);
	s.text = "ab"; s.caret = 6; s.anchor = 5; s.word_lo = 3; s.word_hi = 9;
	AreaKey(c, s, eKeyLeft, false, true);                     // Shift+Left from the clamped end
	CHECK(s.caret == 1 && s.anchor == 2 && s.word_hi <= 2 && s.word_lo <= s.word_hi);
	s.text = "x"; s.caret = 40; s.anchor = 40;
	AreaFrame(c, AreaInput(), s);                             // a draw alone is safe too
	CHECK(s.caret == 1 && s.anchor == 1);
	s.text.clear(); s.caret = 3; s.anchor = 1;
	CHECK(!AreaKey(c, s, eKeyDelete));
	CHECK(s.caret == 0 && s.anchor == 0);
}

// A press on the scroll thumb drags the scroll; one on the track pages; neither moves the caret.
static void area_scroll_thumb_drags_and_pages()
{
	CContext c; STextArea s;
	AreaFocus(c, s);
	for (int i = 0; i < 100; ++i) s.text += "line\n";
	s.caret = s.anchor = 7;
	AreaFrame(c, AreaInput(), s);
	const float lh = AreaLineHeight(), view_h = Height(kAreaRect) - 2 * kTextAreaPadY;
	const float x = kAreaRect.x1 - c.Px(kScrollTrackRight) - c.Px(kScrollBarW) * 0.5f;
	const float top = kAreaRect.y0 + kTextAreaPadY;
	SInput in = MakeInput(x, top + 2, g_area_time += 0.01); AreaFrame(c, in, s);
	in = MakeInput(x, top + 2, g_area_time += 0.01); Press(in); AreaFrame(c, in, s);
	in = MakeInput(x, top + 2, g_area_time += 0.01); Hold(in); AreaFrame(c, in, s);
	in = MakeInput(x, top + 42, g_area_time += 0.01); Hold(in); AreaFrame(c, in, s);
	CHECK(s.scroll_y > 0);
	CHECK(s.caret == 7 && s.anchor == 7);
	const float dragged = s.scroll_y;
	in = MakeInput(x, top + 82, g_area_time += 0.01); Hold(in); AreaFrame(c, in, s);
	CHECK(s.scroll_y > dragged);
	in = MakeInput(x, top + 82, g_area_time += 0.01); Release(in); AreaFrame(c, in, s);
	CHECK(s.caret == 7 && s.anchor == 7 && !s.dragging && !s.bar_drag);
	// A press on the track below the thumb pages by one box height.
	s.scroll_y = 0;
	const float below = top + view_h - 4;
	in = MakeInput(x, below, g_area_time += 0.01); AreaFrame(c, in, s);
	in = MakeInput(x, below, g_area_time += 0.01); Press(in); AreaFrame(c, in, s);
	in = MakeInput(x, below, g_area_time += 0.01); Hold(in); AreaFrame(c, in, s);
	in = MakeInput(x, below, g_area_time += 0.01); Release(in); AreaFrame(c, in, s);
	CHECK(fabsf(s.scroll_y - view_h) < lh + 0.01f);
	CHECK(s.caret == 7 && s.anchor == 7);
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("draw_scale_has_a_floor_and_a_ceiling", draw_scale_has_a_floor_and_a_ceiling);
	run("cut_label_has_its_text_as_tooltip", cut_label_has_its_text_as_tooltip);
	run("placeholder_is_not_disabled", placeholder_is_not_disabled);
	run("text_never_leaves_its_widget", text_never_leaves_its_widget);
	run("button_fires_once_on_release_inside", button_fires_once_on_release_inside);
	run("disabled_scope_takes_nothing", disabled_scope_takes_nothing);
	run("press_outside_release_inside_does_not_fire", press_outside_release_inside_does_not_fire);
	run("active_widget_keeps_the_mouse", active_widget_keeps_the_mouse);
	run("number_field_release_frame_keeps_its_move", number_field_release_frame_keeps_its_move);
	run("number_field_drag_and_ctrl", number_field_drag_and_ctrl);
	run("number_field_types", number_field_types);
	run("number_field_untouched_commits_nothing", number_field_untouched_commits_nothing);
	run("number_field_value_changed_under_focus_commits_nothing", number_field_value_changed_under_focus_commits_nothing);
	run("number_field_click_that_moves_a_little_focuses", number_field_click_that_moves_a_little_focuses);
	run("press_in_the_hit_margin_keeps_the_focus", press_in_the_hit_margin_keeps_the_focus);
	run("wheel_goes_to_the_region_that_scrolls", wheel_goes_to_the_region_that_scrolls);
	run("text_focus_takes_keys", text_focus_takes_keys);
	run("dial_drag_sets_degrees", dial_drag_sets_degrees);
	run("dial_release_frame_keeps_its_move", dial_release_frame_keeps_its_move);
	run("a_cancelled_drag_commits_nothing_whatever_button_comes_next", a_cancelled_drag_commits_nothing_whatever_button_comes_next);
	run("scroll_wheel_moves_content", scroll_wheel_moves_content);
	run("scroll_fades_where_more_waits", scroll_fades_where_more_waits);
	run("panel_blocks_mouse", panel_blocks_mouse);
	run("animate_reaches_target_after_duration", animate_reaches_target_after_duration);
	run("menu_returns_choice_and_closes", menu_returns_choice_and_closes);
	run("focus_moves_between_fields", focus_moves_between_fields);
	run("press_goes_to_the_hot_widget", press_goes_to_the_hot_widget);
	run("tooltip_waits_and_typing_rules", tooltip_waits_and_typing_rules);
	run("tooltip_sits_bottom_left_of_pointer", tooltip_sits_bottom_left_of_pointer);
	run("dial_alt_and_ctrl", dial_alt_and_ctrl);
	run("dial_keeps_its_centre_while_moved", dial_keeps_its_centre_while_moved);
	run("dial_text_three_decimals", dial_text_three_decimals);
	run("dial_font_steady_while_dragged", dial_font_steady_while_dragged);
	run("press_and_release_in_one_frame_still_clicks", press_and_release_in_one_frame_still_clicks);
	run("set_focus_again_keeps_the_edit", set_focus_again_keeps_the_edit);
	run("quick_click_goes_to_the_later_of_two_overlapping_buttons", quick_click_goes_to_the_later_of_two_overlapping_buttons);
	run("set_focus_away_and_back_keeps_the_edit", set_focus_away_and_back_keeps_the_edit);
	run("area_types_and_edits_lines", area_types_and_edits_lines);
	run("area_moves_the_caret", area_moves_the_caret);
	run("area_page_keys_keep_the_caret_in_view", area_page_keys_keep_the_caret_in_view);
	run("area_selection_and_clipboard", area_selection_and_clipboard);
	run("area_undo_and_redo", area_undo_and_redo);
	run("area_read_only_refuses_changes", area_read_only_refuses_changes);
	run("area_mouse_places_selects_and_scrolls", area_mouse_places_selects_and_scrolls);
	run("area_double_click_selects_a_word", area_double_click_selects_a_word);
	run("area_double_click_held_keeps_the_word", area_double_click_held_keeps_the_word);
	run("area_replays_keys_and_text_in_order", area_replays_keys_and_text_in_order);
	run("area_ctrl_backspace_and_delete_take_a_word", area_ctrl_backspace_and_delete_take_a_word);
	run("area_wheel_scrolls_once", area_wheel_scrolls_once);
	run("area_keeps_keys_taken_while_focused", area_keeps_keys_taken_while_focused);
	run("field_cut_copy_paste_and_select_all", field_cut_copy_paste_and_select_all);
	run("number_field_paste_keeps_only_a_number", number_field_paste_keeps_only_a_number);
	run("area_clamps_caret_and_anchor_set_by_the_caller", area_clamps_caret_and_anchor_set_by_the_caller);
	run("area_scroll_thumb_drags_and_pages", area_scroll_thumb_drags_and_pages);
	run("area_tab_stops", area_tab_stops);
	return finish();
}
