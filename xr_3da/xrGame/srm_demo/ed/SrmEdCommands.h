#pragma once

// The commands of the demo editor (spec H.5, H.10.2 step 4): one function runs each EEdCmd. Every handler changes the
// state and the project and may call the model; one that edits the project gives the project as it was to the undo
// list first (while a drag is open it sets drag.changed instead: the drag is one step). Pure.
//
// EdRun (SrmEdTypes.h) cannot carry what lies outside the state and the project: the clipboard, the render parameters
// of the dialog, the messages to the user, the aspect of the picture. Those live in SEdRunCtx; the shell owns one and
// calls EdRunWith. EdRun runs with a context of its own (one per program, for the editor's thread only).

#include <string>
#include <vector>
#include "SrmEdTypes.h"
#include "SrmEdState.h"
#include "SrmEdProject.h"

namespace srmd { namespace ed {

// Fields of CMD_KEY_FIELD beside EEdField (SrmEdPathEdit.h): the name, the range's choices, the ends of a shot and the
// project's preset. The text of a name is SEdCmd::text (EdNameText).
// eFieldName           of the selected shot, range or bookmark
// eFieldRangePreset    text; SEdCmd::t names the range as its index + 1, 0 the selected range. It drops what the render
//                      dialog changed for that range (SEdRunCtx::render_custom)
// eFieldRangeView      f[0] the view where no shot is
// eFieldShotIn, Out    SEdCmd::t the new demo time of the selected shot's begin or end; the keys of a path shot stay inside
// eFieldProjectPreset  text: the preset of the project, which new ranges take
// eFieldThird*         f[0]: the third person view's yaw and pitch offsets, distance, height and lag. The view is no part
//                      of the project: no undo step (a third person shot has the eFieldView* fields)
// eFieldHud*           f[0]: scale, x or y of SEdProject::hud_xf[t] (extra K.4)
enum EEdFieldMore { eFieldName = 100, eFieldRangePreset, eFieldRangeView, eFieldShotIn, eFieldShotOut, eFieldProjectPreset,
                    eFieldThirdYaw, eFieldThirdPitch, eFieldThirdDist, eFieldThirdHeight, eFieldThirdLag, eFieldHudScale, eFieldHudX, eFieldHudY };
// CMD_HUD_GROUP i: 1 to 17 the groups of the 2D list (E.6a); 0 the weapon model.
// CMD_PANEL i: 0 outline, 1 inspector, 2 all panels.
// CMD_PATH_TOOL: eToolMoveHere takes the present camera, whatever f says. eToolShift and eToolScale take SEdCmd::t in
// microseconds when it is not 0 (f[0] in seconds is cut to milliseconds).
// CMD_SPEED_KEY_SET: a key at t replaces one within a millisecond of it.
// The items of CMD_MENU, in the order of the editor menu:
// eMenuForeign opens the project file of this name that belongs to another take (H.8: "asks first").
// eMenuCloseDemo with unsaved changes asks first (eDialogCloseAsk); its answers are the items after eMenuCount.
enum EEdMenu { eMenuResume = 0, eMenuSave, eMenuKeys, eMenuHelp, eMenuRecovery, eMenuForeign, eMenuCloseDemo, eMenuCount,
               eMenuSaveAndClose = eMenuCount, eMenuCloseNoSave };
// Dialogs of the shell beside EEdDialog (SrmEdState.h).
enum EEdDialogMore { eDialogPathSave = eDialogHelp + 1, eDialogPathLoad, eDialogCloseAsk };

const int64_t kEdNewShotUs = 5000000;                       // a new shot without keys is this long
const int64_t kEdNewRangeUs = 10000000;                     // a range made by [ or ] alone
const int64_t kEdSpeedKeyNear = 1000;                       // a speed key this near to another replaces it
const float   kEdFrameDistance = 6;                         // F frames the actor from this far, a single key from this far
const char* const kEdPresetsFile = "render_presets";        // in eFolderPresets: the presets of the user (I.1)

// A message for the user, shown as a toast.
struct SEdMessage { std::string text; int kind; };          // 0 information, 1 error

// Parameters that the render dialog changed for one range, by its name, for as long as the demo is open.
struct SEdRenderCustom { char range[kEdNameSize]; SEdRenderParams r; };

struct SEdRunCtx
{
	float aspect;                    // width / height of the picture that is rendered: the views of T and of a switch
	SEdPick pick; bool pick_valid;   // what lies under the pointer, for CMD_LOOK_TARGET (the shell asks the model)
	std::string clip;                // the clipboard of keys and shots
	std::vector<SEdRenderCustom> render_custom;   // the dialog's changes; EdRenderParamsFor reads them
	std::string presets_text;        // the file kEdPresetsFile as Open found it, empty without one
	std::vector<std::string> render_next;   // names of the ranges that "Render all" starts when the running job has ended; a
	                                        // name no longer there is skipped (ranges can be edited while a job runs)
	int render_range;                // the range of the running job, -1 none
	bool merge_undo;                 // a gesture is open (roll or fov of a key): no undo step of its own
	bool dirty;                      // the project changed since it was saved
	unsigned changes, copied;        // counts the changes, also a drag that goes back; changes as the last recovery copy holds them
	bool panels_hidden;              // Tab: every panel but the top bar
	bool close;                      // the user closed the demo
	bool follow_set;                 // follow_yaw was taken from the actor
	bool checking;                   // CMD_CHECK ran and the text is not there yet
	std::string check_text;
	int help_page;                   // 0 keys, 1 mouse and views
	char project_name[64];           // without folder and extension: <take id, 8 hex>_<name>
	bool recovery;                   // a recovery copy was found at the open and not opened yet
	char recovery_name[64];          // its name: not project_name when the demo was renamed since, or when it was moved aside
	bool unread;                     // the project file is there and could not be read at the open: the first save moves it aside
	bool foreign;                    // the project file of this name belongs to another take: eMenuForeign opens it
	std::vector<SEdMessage> messages;   // new messages; the shell takes them
};

// A context as Open finds it: aspect 16:9, no clipboard, no changes of the render dialog.
void EdRunCtxReset(SEdRunCtx& ctx, const SEdProject& p, const IEdModel& m);

// The one rule of the render parameters (H.8, I.1): a range renders with what the render dialog changed for it while the
// demo is open, else with its preset; range -1 (none) with the project's preset. A preset is one of the five built in or
// one of the file kEdPresetsFile; a name that is neither falls back to the project's preset, then to 1080p60.
// preset receives the name, "custom" for changed parameters.
void EdRenderParamsFor(const SEdProject& p, int range, const SEdRunCtx& ctx, SEdRenderParams& out, char (&preset)[32]);
bool EdPresetFind(const char* name, const std::string& presets_text, SEdRenderParams& out);
// The range the render dialog opens on: the active one (EdActiveRange), else the first; -1 without ranges.
int  EdRenderRangeAtOpen(const SEdState& s, const SEdProject& p);
// A range that can be rendered: inside [0, length_us], its begin before its end.
bool EdRangeInTake(const SEdRange& range, int64_t length_us);
// What a project holds outside the take (from a longer take, or a hostile file), as one message; false when nothing.
bool EdOutsideTakeText(const SEdProject& p, int64_t length_us, std::string& out);
// Writes the recovery copy of the project under its present name. One that was offered and not opened is moved aside first.
// quiet: no line in the log.
bool EdWriteRecovery(const SEdProject& p, IEdModel& m, SEdRunCtx& ctx, bool quiet = false);
// The file of this take in a folder of projects (eFolderProjects, eFolderRecovery): the one of the present name, else, as a
// demo may have been renamed since, the newest of another name that holds the same whole take id (without those moved aside).
// p of eFoundOwn is in demo time (EdProjectToDemo); every file this module writes is in file time.
enum EEdFound { eFoundNothing, eFoundOwn, eFoundForeign, eFoundBad, eFoundUnread };   // foreign: of another take; bad: no project (error); unread: there, but it cannot be read
EEdFound EdFindProject(IEdModel& m, int folder, const char* present, const uint8_t (&take_id)[16], char (&name)[64], SEdProject& p, srmui::SCamFileError& error);
bool EdRunWith(const SEdCmd& c, SEdState& s, SEdProject& p, CEdUndo& undo, IEdModel& m, SEdRunCtx& ctx);

// Helpers that the shell and the panels share.
SEdCmd  EdCmd(EEdCmd id, int i = 0, int64_t t = 0, float f0 = 0);       // a command with the rest 0
// Whether roll and fov go to the selected key (H.10.4): exactly one key selected, the playhead on it, the path view.
bool    EdKeyEditsAngles(const SEdState& s, const SEdProject& p);
int64_t EdKeyTime(const SEdProject& p, int shot, int key);              // demo time of a key, -1: none
// Demo time held to the take, and out of a gap: forward to its end, backward to its start.
int64_t EdHoldTime(const IEdModel& m, int64_t t_us, int direction);
void    EdSelectionFix(SEdSelection& sel, const SEdProject& p);         // after undo: drops what is no longer there
// The project's file name: the first four bytes of the take id as 8 hex digits, then the reduced take name.
void    EdProjectName(const SEdProject& p, char* out, size_t cap);
// The range that [ ] L and the render act on: the selected one, else the one under t. -1: none (L then loops the whole take, [ and ] make a range).
int     EdActiveRange(const SEdState& s, const SEdProject& p);
// The HUD groups that the model is told for the view at t: the project's groups in first person, timer,
// speedometer and position only in the other views; nothing while H hides the HUD.
void    EdHudFor(const SEdState& s, const SEdProject& p, uint32_t& mask, bool& model);

}}
