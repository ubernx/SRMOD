#pragma once

// The widget set of the demo editor's toolkit. Every widget takes the context first; rectangles
// are in device pixels (the caller scales reference sizes with CContext::Px). Widgets draw into
// CContext::Draw(), popups, toasts and tooltips into CContext::Overlay(). Definitions are in
// SrmUiWidgets.inl.
//
// Common behaviour:
// - Ids: a widget with a label takes its id from the label in the current id scope
//   (CContext::PushId); two widgets with the same label in one scope need a scope of their own.
// - Rows and buttons are hit over at least kHitMinH reference pixels of height, centred on r.
// - Hover, press and selection fade over kHoverSeconds. A disabled widget is drawn faded and
//   returns FALSE.
// - Text that does not fit its box is left-aligned and cut with an ellipsis.
// - A widget that holds text is never lower than its text: a box lower than TextRowHeight of its
//   font is grown about its middle to that height (menu rows, toast pills and tooltips likewise);
//   a button, whose text is inset by half kPadX on every side, to at least its line plus kPadX.
// - A focused field selects everything on focus, shows a caret that blinks on the real-time
//   clock, takes typed text and Left, Right, Home, End, Backspace and Delete, commits with Enter
//   or by losing focus (a press anywhere else) and cancels with Esc.

#include <string>
#include <vector>
#include "SrmUiContext.h"

namespace srmui { namespace ui {

float DrawScale(float screen_height, float interface_scale);                                // the scale of every drawn size: screen_height / kReferenceHeight * interface_scale, at least kMinDrawScale, at most kMaxDrawScale
float TextRowHeightAtLeast(CContext& c, float height, EFont font);                             // height, raised to TextRowHeight of font
float ButtonHeightAtLeast(CContext& c, float height);                                          // height, raised to what Button grows a box to: callers reserve it so that grown buttons do not meet
float TextRowHeight(CContext& c, EFont font);                                                 // the least height of a widget with one line of font: the line plus padding above and below
void Panel(CContext& c, const SRect& r);                                                    // glass fill, line, shadow; blocks the mouse
void Label(CContext& c, const SRect& r, EFont font, Color color, const char* text, int align_x = -1);
void Caption(CContext& c, const SRect& r, const char* text);                                 // small, dim, letter-spaced upper case
void Separator(CContext& c, const SRect& r);
bool Button(CContext& c, const SRect& r, const char* label, Color fill = kWidget, Color text = kText, bool enabled = true);
bool ButtonOf(CContext& c, Id id, const SRect& r, const char* label, Color fill = kWidget, Color text = kText, bool enabled = true);   // the same for a label that may change while the mouse button is down
bool IconButton(CContext& c, const SRect& r, EIcon icon, const char* tooltip, Color color = kText, bool enabled = true, Color fill = 0);
bool Chip(CContext& c, const SRect& r, const char* label, Color tint, bool selected = false, EIcon icon = eIconCount);   // pill; tint at 14 to 20 % as fill
bool RemovableChip(CContext& c, const SRect& r, const char* label, Color tint, bool& out_remove, float fade = 1.f);   // fade < 1: fill and ink keep that much opacity
bool Tabs(CContext& c, const SRect& r, const char* const* labels, const Color* colors, int count, int& selected, bool labels_change = false);   // labels_change: a tab is known by its number alone
bool Segmented(CContext& c, const SRect& r, const char* const* labels, int count, int& selected, Color active_fill);
bool ToggleButton(CContext& c, const SRect& r, const char* label, bool on, Color on_fill);    // returns TRUE when clicked
bool NumberField(CContext& c, const SRect& r, const char* id, float& value, float drag_per_pixel, float lo, float hi, int decimals, const char* caption = 0);
     // horizontal drag changes the value (Left Ctrl: ten times finer), wheel changes it by one step, double click or Enter types; TRUE on every change
bool TextField(CContext& c, const SRect& r, const char* id, std::string& value, int max_chars, const char* placeholder = 0, bool file_name = false);   // TRUE when committed with Enter or by losing focus
     // file_name: takes a-z 0-9 _ - only, capital letters become small ones
     // TextField and NumberField draw over a popup's panel (SToolkitState::overlay_layer set); the other widgets
     // draw into the base list and are not for popups
// The state of a TextArea, kept by the caller: the text (Windows-1251, '\n' line ends), the caret and the
// other end of the selection as byte offsets, how far the view is scrolled, the x the caret keeps while
// Up and Down pass short lines, when the caret last moved (it blinks from then on), whether a mouse
// drag selects, and the undo and redo snapshots. The caller may set text, caret and anchor at any time
// (a new text is no undo step); changes counts every change the widget made to the text.
struct STextArea {
	std::string text; int caret, anchor; float scroll_x, scroll_y; float want_x; double blink_since; bool dragging;
	bool bar_drag; float bar_grab;                              // a drag of the scroll thumb and where on the thumb it was taken
	bool drag_word; int word_lo, word_hi;                       // a drag that began with a double click grows by whole words from that word
	int run;                                                    // the kind of change that made the last undo step while it can still grow (1 typing, 2 Backspace, 3 Delete); 0 otherwise
	unsigned changes;
	struct SSnap { std::string text; int caret, anchor; };
	std::vector<SSnap> undo, redo;
	STextArea() : caret(0), anchor(0), scroll_x(0), scroll_y(0), want_x(-1), blink_since(0), dragging(false), bar_drag(false), bar_grab(0), drag_word(false), word_lo(0), word_hi(0), run(0), changes(0) {}
};
bool TextArea(CContext& c, const SRect& r, const char* id, STextArea& s, bool read_only = false);   // multi-line text box; TRUE when the text changed this frame
     // draws over a popup's panel like TextField
typedef bool (*ClipboardGetFn)(std::string& out_cp1251);                                      // TRUE when the clipboard holds text; '\n' line ends
typedef void (*ClipboardSetFn)(const std::string& cp1251);
void SetClipboardHooks(ClipboardGetFn get, ClipboardSetFn set);                              // the game installs the system clipboard; without hooks the widgets share a string of their own
bool Dial(CContext& c, const SRect& r, const char* id, float& degrees, Color color, float snap_degrees, bool& out_dragging);   // the yaw dial of the mockup
bool ListRow(CContext& c, const SRect& r, Id id, bool selected, bool& out_double_click);
bool BeginScroll(CContext& c, const SRect& r, const char* id, float content_height, float& out_scroll_y); void EndScroll(CContext& c);
int  Menu(CContext& c, const char* id, float x, float y, const char* const* items, int count, bool& open, const bool* enabled = 0);   // popup list; index chosen or -1; an item whose enabled is false is dimmed and cannot be chosen
void Toasts(CContext& c, const SRect& area, const std::vector<std::string>& texts, const std::vector<Color>& dots,
            const std::vector<double>& started, const std::vector<float>* stay_seconds = 0);                                      // pills, newest on top
void Tooltips(CContext& c);                                                                                                       // draws the requested tooltip near the pointer

// Details of the behaviour that the declarations above leave open:
// - Tabs: the tabs are pills laid out from the left of r, each as wide as its label; the
//   selected one is filled with its colour. Segmented: r is split into equal segments.
//   Both return TRUE when the selection changed.
// - NumberField: one step of the wheel is the last decimal shown (1 for no decimals). Only a
//   click or a double click starts typing (Enter on a field that is only hovered is the editor's
//   key, spec X12). Typing accepts a sign at the start, digits and one decimal point; a text that
//   is no number leaves the value as it was. The value stays in lo..hi. A commit whose text is
//   still the one the field began its focus with changes nothing (the value is not rounded to the
//   decimals shown nor held to lo..hi), also when the caller's value changed in the meantime. A
//   press becomes a drag once the pointer has gone more than kFieldDragStart sideways; a release
//   before that is the click that starts typing.
// - Dial: degrees clockwise from up, -180 to 180. A press anywhere on the dial points it at the
//   pointer; Left Ctrl turns it by a tenth of the pointer's turn, Alt by 0.1 degree per pixel of
//   horizontal movement, Shift snaps to snap_degrees (the angle step). The value is written in the middle with 3 decimals, in the largest font in which -179.999 fits inside the ring.
// - TextArea: a press inside takes focus, a press outside gives it up (a caller may SetFocus its id).
//   While focused it keeps the keys taken (UseKeys) every frame and leaves Esc and Save to the caller,
//   who reads SInput::keys itself. Typed text replaces the selection; Enter inserts a line end and Tab
//   a tab character (drawn as far as the next multiple of kTextAreaTabSpaces space widths). Backspace
//   and Delete remove the selection or one character, across line ends. Left, Right (Ctrl: by word),
//   Up, Down (the column's x is kept), Home, End (Ctrl: whole text), PageUp, PageDown (by the lines in
//   view) move the caret; with Shift they extend the selection, without it a selection collapses to
//   its side for Left and Right. SelectAll, Copy, Cut, Paste (without '\r', control characters and
//   0x7F), Undo and Redo work as in any editor; a run of typed characters (or of Backspace, or of
//   Delete) is one undo step, at most kTextAreaUndoMax steps are kept. A press places the caret (with
//   Shift it extends the selection), a drag selects and scrolls when held above or below the box, a
//   double click selects a word; the wheel scrolls when no inner widget used it. The caret is kept in
//   view after every key and drag. A line number gutter, the current line, the selection and a thumb
//   are drawn; only the lines in view are. A read-only area allows everything but changes.
// - ListRow draws only the row's background (hover and selection); the caller draws its content.
//   TRUE on a click; out_double_click on the second press of a double click.
// - BeginScroll clips the widgets and drawing that follow to r until EndScroll and returns FALSE
//   when r is empty (EndScroll is still called). The wheel over r scrolls by kScrollStepPx per
//   notch when no widget inside used it; a thumb at the right can be dragged. out_scroll_y is how
//   far the content is moved up.
// - Toasts: started is each toast's start on SInput::time (an addition to the plan's signature).
//   A toast slides in over kSlideSeconds, stays kToastSeconds (or its own entry of stay_seconds) and fades out over kSlideSeconds.
// - Menu: below and to the right of (x, y), kept on the screen. A click on an item chooses it and
//   closes the menu; a press outside it or Esc closes it.

}}
