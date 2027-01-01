#pragma once

// The per-frame context of the demo editor's immediate-mode toolkit: the input of the frame, ids,
// which widget is hot, active and focused, animations and tooltips, and the two draw lists of a
// frame. The widgets of SrmUiWidgets.h are free functions that take the context first.
// Definitions are in SrmUiContext.inl.
//
// Rules:
// - One widget is hot (under the pointer: the last one that asks in a frame) and at most one is
//   active (pressed and not yet released). A press goes to the widget that is hot in the frame of
//   the press; it is resolved at the end of that frame, so the widget is active from the next
//   frame on (Pressed() is TRUE in that frame) and keeps the press until the release, wherever the
//   pointer goes. A press released in its own frame is a click that its widget reports on the next
//   frame. A press that starts on nothing
//   belongs to the world, and no widget reacts to it.
// - SetFocus takes effect at the end of the frame: the field that loses focus still sees itself
//   focused in that frame and commits, whatever the order the fields are drawn in.
// - A focused text or number field receives SInput::text and the editing keys. KeysTaken() is
//   TRUE while a field has focus and for the rest of a frame in which a field used a key, so the
//   game side asks it after the interface's frame to know whether the keys of the frame are left
//   for the editor's own bindings.
// - Animations run on SInput::time, the real-time clock; key repeat is the caller's job.

#include <string>
#include <vector>
#include <map>
#include "SrmUiDraw.h"

namespace srmui { namespace ui {

enum EKey { eKeyNone = 0, eKeyLeft, eKeyRight, eKeyUp, eKeyDown, eKeyHome, eKeyEnd, eKeyBackspace, eKeyDelete, eKeyEnter, eKeyEscape, eKeyTab,
             eKeyPageUp, eKeyPageDown, eKeySelectAll, eKeyCopy, eKeyCut, eKeyPaste, eKeyUndo, eKeyRedo, eKeySave, eKeyCount };      // the last nine: the multi-line text area's (the Ctrl shortcuts are keys, not text)
struct SInput {
	float mouse_x, mouse_y; bool mouse_valid;
	bool down[3]; bool pressed[3]; bool released[3]; bool double_click;        // left, right, middle
	float wheel;                                                                // notches, positive away from the user
	bool ctrl, shift, alt;
	int keys[8]; int key_count;                                                 // EKey values pressed this frame, with repeats
	int key_text_at[8];                                                         // how many characters of text were typed before each of keys, so a text area can replay both in the order they came
	char text[32];                                                              // characters typed this frame, Windows-1251, zero-terminated
	double time;                                                                // real-time seconds
	float screen_w, screen_h, scale;
};
typedef unsigned Id;

// What the widgets keep between frames. It belongs to the toolkit: only SrmUiWidgets.inl uses it.
// Limit: it is public (through CContext::Toolkit) because the widgets are free functions; tests
// read the edit text through it. Panel code must not change it.
struct SToolkitState {
	// The field that has focus: its text while it is edited, the caret, whether everything is
	// selected, and when the caret last moved (it blinks from then on).
	std::string edit_text; int edit_caret; bool edit_all; bool edit_fresh; double edit_since; float edit_scroll;
	// The text the field began its focus with: a number field commits only a text that differs from it.
	std::string edit_begun;
	// The drag of the active widget: the pointer of the last frame and the dragged value, unrounded.
	float drag_x, drag_y; double drag_value; bool drag_moved;
	float drag_cx, drag_cy;             // the dial: its centre at the press (the content around it may move while it is dragged)
	// Open scroll regions, and the offset of every region seen.
	struct SScroll { Id id; SRect r; float content_height; };
	std::vector<SScroll> scrolls; std::map<Id, float> scroll_y;
	std::vector<SRect> scroll_views;     // every scroll region of the frame so far, in the order begun (for tests and tools)
	bool wheel_used;                    // a widget used the wheel of this frame
	bool overlay_layer;                 // widgets of a popup are running: Behave ignores Block rectangles of popups
	std::vector<SRect> clips;           // what the widgets may be hit in (scroll regions)
	std::string scratch;                // fitted text
};

class CContext {
public:
	CContext();
	void BeginFrame(const SInput& input, const SAtlas* atlas);
	void EndFrame();
	const SInput& Input() const; float Scale() const; float Px(float reference_pixels) const;   // scaled and snapped
	CDrawList& Draw();            // panels and widgets
	CDrawList& Overlay();         // tooltips, menus, drags: drawn after Draw()
	Id   MakeId(const char* label, int index = 0);
	void PushId(const char* scope, int index = 0); void PopId();
	bool Hot(Id id) const; bool Active(Id id) const; bool Focused(Id id) const;
	void SetFocus(Id id); void ClearFocus();
	void ClearAnimations();                                                     // before SInput::time starts again
	bool Behave(Id id, const SRect& r, bool& out_hovered, bool& out_held);       // button behaviour: TRUE on release inside
	void BlockMouse(const SRect& r);                                             // a panel: the world below does not get the pointer there
	bool MouseTaken() const;      // pointer is over a panel or a widget is active
	bool PointerOverPanel() const;   // pointer is over a panel (BlockMouse of this frame or the last), whatever widget is active: where a dragged payload lands
	bool KeysTaken() const;       // a text field has focus
	// Both are valid after EndFrame of the frame: the owner of a press is decided there.
	float Animate(Id id, float target, float seconds);                           // eased value in 0..1 kept per id, driven by SInput::time
	void RequestTooltip(const char* text);

	// For the widgets of SrmUiWidgets.inl (additions to the plan's interface).
	SToolkitState& Toolkit();
	// The frame after the press of a widget: TRUE for it, with where and whether it was the second
	// press of a double click.
	bool Pressed(Id id) const; float PressX() const; float PressY() const; bool PressDouble() const;
	void UseKeys();                                   // a field used a key of this frame: KeysTaken() stays TRUE until the frame ends
	bool AnyActive() const;                           // a widget holds the press
	// Ends the press of the active widget without a click (Esc during a drag): no widget is active or
	// hot until the button is let go, and the release is no click.
	void CancelPress();
	void BlockOverlay(const SRect& r);                // a popup: widgets below it do not get the pointer there, from the next frame on
	bool PointerIn(const SRect& r) const;             // inside r, inside the widget clip, and not under a popup of another layer
	const std::string& TooltipText() const; double HotSince() const; Id HotId() const;
	// Disabled widgets (an enabled flag for every widget, nested): between PushDisabled and PopDisabled
	// Behave takes no press, gives no hover, drops the focus and the press of a widget it is asked about,
	// and requests reason as the tooltip under the pointer; PopDisabled dims what Draw() received since
	// the matching PushDisabled to kDisabledFade of its opacity.
	void PushDisabled(const char* reason); void PopDisabled(); bool Disabled() const;

private:
	struct SAnimation { float from, to, value; double start; float seconds; unsigned frame; };

	SInput m_input;
	const SAtlas* m_atlas;
	CDrawList m_draw, m_overlay;
	std::vector<Id> m_ids;
	Id m_hot, m_hot_last, m_active, m_focus, m_focus_next, m_press_candidate, m_pressed, m_click;
	bool m_active_seen, m_focus_seen, m_world_press, m_keys_used, m_focus_pending, m_press_double;
	float m_press_x, m_press_y;
	double m_hot_since;
	std::vector<SRect> m_blocks, m_blocks_last, m_overlay_blocks, m_overlay_blocks_last;
	std::map<Id, SAnimation> m_animations;
	unsigned m_frame;
	std::string m_tooltip;
	SToolkitState m_state;
	std::vector<std::string> m_disabled; std::vector<size_t> m_disabled_from;     // open PushDisabled scopes: reason, first vertex of Draw()
};

}}
