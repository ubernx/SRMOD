#pragma once

// The panels of the demo editor (spec H.2, H.10.2 step 2): the layout, the top bar, the outline, the inspector, the editor
// menu, the help page, the path file dialogs, the overlays over the world (frame guide, loading, a level that is not
// installed). Pure. The look is that of the TAS editor: glass panels, captions in small spaced capitals, rows with a
// coloured dot, the toolkit's widgets and the constants of SrmUiTheme.h.
//
// A panel draws and emits commands; it changes nothing of the state or the project. What it keeps between frames (an
// open context menu, the text of a dialog) lives in SEdPanelState, which the shell owns.

#include <string>
#include <vector>
#include "SrmEdTypes.h"
#include "SrmEdState.h"
#include "SrmEdCommands.h"
#include "../../srm_ui/SrmUiKeys.h"
#include "../../srm_ui/SrmUiWidgets.h"

namespace srmd { namespace ed {

// Reference pixels at 1080 (H.2).
const float kEdTopBarH = 36, kEdOutlineW = 260, kEdInspectorW = 300, kEdTransportH = 32, kEdTimelineH = 190, kEdTransportGap = 4;
const float kEdRowH = 40, kEdRowSmallH = 28, kEdFieldH = 28, kEdCaptionH = 24;
const float kEdDialogPad = 20;
extern const srmui::ui::Color kEdShotColour[srmui::eShotCount];        // path, first, third, follow, freeze: those of the time line
extern const char* const kEdShotKind[srmui::eShotCount];               // "path", "first person", ...
extern const char* const kEdViewName[eViewPath + 1];                   // "", "Free", "Follow", "First person", "Third person", "Path"
extern const char* const kEdHudGroupName[18];                          // [0] the weapon model, [1..17] the groups of E.6a

// The rectangles of a frame in device pixels. A panel that is hidden has no width; world is the rest of the screen,
// the part where the pointer belongs to the world. The picture itself fills the whole screen.
// The inspector and the panel of a plug-in share the right column: one of the two at most.
struct SEdPanelRects { srmui::ui::SRect top, outline, inspector, plugin, transport, timeline, world, screen; };
void EdLayout(float width, float height, float scale, const SEdState& s, const SEdRunCtx& ctx, bool inspector_wanted, SEdPanelRects& out);

// The last answer of IEdModel::RenderCheck for one range (-1: the project's parameters) and the values it was asked for.
struct SEdRenderChecked { int range; int64_t t_in, t_out; SEdRenderParams r; SEdRenderCheck answer; };

// A path file of the load list, read once when the dialog opens (H.8): level and key count, so a path made in one demo
// is found again in another.
struct SEdPathFileInfo { std::string name, level; int keys; bool readable; };

// What the panels keep between frames.
struct SEdPanelState
{
	int fx_group;
	bool menu_open;                       // the editor menu
	bool shot_menu_open; int shot_menu_shot; float shot_menu_x, shot_menu_y;   // the context menu of a shot row
	bool add_menu_open; float add_menu_x, add_menu_y;                         // "+" of the shots
	std::string path_name;                // the name in the path dialogs
	int path_mode;                        // EEdPathLoad
	int path_open;                        // the path dialog of the last frame, 0: none. Its name field has the focus when it opens
	bool path_overwrite;                  // Save named an existing file: the dialog asks before it writes
	std::vector<SEdPathFileInfo> path_files;   // the load list's files as read when the dialog opened
	bool path_files_read;                 // path_files belongs to the open load dialog
	std::vector<srmui::ui::Id> fields;    // the number and text fields of this frame, in the order of Tab
	int render_range;                     // the range the render dialog starts, -1 all; the shell sets it when the dialog opens
	bool range_menu_open;                 // the render dialog's list of ranges
	bool cancel_confirm;                  // "Cancel the job" was pressed once: the progress asks (I.10)
	bool fps_custom;                      // the render dialog shows numerator and denominator of the frame rate
	size_t modal_fields;                  // fields[modal_fields..] belong to the pages over the panels: Tab stays among them there
	int want_dialog;                      // a panel asks the shell to open this dialog (EEdDialog, EEdDialogMore), -1 nothing
	float inspector_h;                    // the inspector's content of the last frame, for its scroll region
	std::vector<SEdRenderChecked> checks; // the render dialog's answers of the model; the shell asks (EdRenderCheckUpdate)
	std::string preset_name;              // the name field of "Save preset"
	bool preset_overwrite;                // "Save preset" named a preset of the user: the dialog asks before it writes
	bool preset_delete_ask;               // "Delete preset" was pressed once: the dialog asks
	bool hud_open;                        // the outline's HUD section is unfolded
	SEdPanelState() : fx_group(0), menu_open(false), shot_menu_open(false), shot_menu_shot(-1), shot_menu_x(0), shot_menu_y(0), add_menu_open(false), add_menu_x(0), add_menu_y(0),
	                  path_mode(eLoadInPlace), path_open(0), path_overwrite(false), path_files_read(false), render_range(0), range_menu_open(false), cancel_confirm(false), fps_custom(false), modal_fields(0), want_dialog(-1),
	                  inspector_h(0), preset_overwrite(false), preset_delete_ask(false), hud_open(false) {}
};

// Everything a panel reads, and where its commands go.
struct SEdPanelIn
{
	srmui::ui::CContext& ui; const SEdState& s; const SEdProject& p; const IEdModel& m; const SEdRunCtx& ctx; const srmui::SKeyTable& keys;
	SEdPanelState& ps; std::vector<SEdCmd>& out;
	SEdPanelIn(srmui::ui::CContext& c, const SEdState& state, const SEdProject& project, const IEdModel& model, const SEdRunCtx& context,
	           const srmui::SKeyTable& key_table, SEdPanelState& panel_state, std::vector<SEdCmd>& commands)
		: ui(c), s(state), p(project), m(model), ctx(context), keys(key_table), ps(panel_state), out(commands) {}
	SEdPanelIn& operator=(const SEdPanelIn&) = delete;
};

// The top bar: menu button, Save, undo and redo, demo name with "unsaved" while the project has changes, level, time,
// play speed, view, fov and roll; at the right the chips of the take (R7: "TAS build" or "TAS used") and of the check
// ("not checked", the verifier's status, "altered"), and a running job. undo_n, redo_n: the steps of the undo list.
// plugin: the title of a loaded plug-in, whose chip shows and hides its panel; 0 without one.
void EdTopBar(SEdPanelIn& f, const srmui::ui::SRect& r, const SEdCamOut& camera, size_t undo_n, size_t redo_n, const char* plugin = 0);
// A chip of a choice of several: the chosen one is filled like a chosen segment (parity with the TAS editor).
bool EdChoiceChip(srmui::ui::CContext& c, const srmui::ui::SRect& r, const char* label, bool on);
// Shots, bookmarks, ranges, HUD groups. A shot row's right click opens its path tools.
void EdOutline(SEdPanelIn& f, const srmui::ui::SRect& r);
// What is selected: keys (one or several), a shot, a speed key, a range or a bookmark. Nothing selected: not drawn.
void EdInspector(SEdPanelIn& f, const srmui::ui::SRect& r, int64_t sealed_us);
bool EdInspectorWanted(const SEdState& s, const SEdProject& p);   // something is selected that the inspector shows
// The popups of the outline (the shot's path tools, the kinds of a new shot) and the editor menu: drawn last.
void EdPopups(SEdPanelIn& f, const SEdPanelRects& rects);
// The pages over everything: help (s.dialog eDialogHelp), the path file dialogs.
void EdHelpPage(SEdPanelIn& f, const srmui::ui::SRect& screen);
void EdPathDialog(SEdPanelIn& f, const srmui::ui::SRect& screen);
// "Close demo" with unsaved changes (s.dialog eDialogCloseAsk): "Save and close", "Close without saving", "Back".
void EdCloseAsk(SEdPanelIn& f, const srmui::ui::SRect& screen);
// Over the world: the frame guide of the render's aspect (picture rectangle and thirds), the loading overlay, a level
// that is not installed, a demo time without a picture.
srmui::ui::SRect EdFrameGuideRect(const srmui::ui::SRect& screen, float render_aspect);
void EdWorldOverlays(SEdPanelIn& f, const SEdPanelRects& rects, float render_aspect, bool guide);
// A modal dialog's glass, centred on the screen, with the shade behind it.
srmui::ui::SRect EdDialogFrame(srmui::ui::CContext& c, const srmui::ui::SRect& screen, float w_ref, float h_ref, const char* title);

// "00:12:31.416 / 00:43:12": the playhead and the length of the take.
void EdClockText(int64_t t_us, int64_t length_us, char* out, size_t cap);
// A typed time: "h:mm:ss.ffffff", "m:ss.f" or "s.f", digits only, up to six decimals, at most kCamMaxTime. Exact: no float.
bool EdTimeParse(const char* text, int64_t& out_us);

}}
