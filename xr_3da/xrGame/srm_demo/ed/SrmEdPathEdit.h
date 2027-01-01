#pragma once

// Edits of the project (spec H.6 "Editing", H.10.3): keys, whole shots, path tools, clipboard, loading a path. Pure.
// Each returns false and changes nothing when it does not apply; a valid project (EdProjectValid) stays valid. None of
// them knows the undo list: the caller copies the project first.
//
// Rules that hold everywhere:
// - A path shot's begin and end that stand on its first and last key follow them. Trimmed ones stay where they are,
//   except that a new key outside the shot widens it. The t_in of a freeze shot is the time its world stands at: no edit of its keys moves it.
// - The selection names keys by index; an edit that changes indices changes the selection with them.
// - A drag passes the copy of the project that it took at its start and the whole way since then, not the step of one
//   frame: then nothing adds up and the way back leads to the start.

#include "SrmEdTypes.h"
#include "SrmEdState.h"

namespace srmd { namespace ed {

// The fields of EdKeyField and CMD_KEY_FIELD. Those of a key go to every selected key, those of a path or a view to the
// selected shot (also while its keys are selected). Times are not here, a float is too coarse for them: EdKeysNudge.
enum EEdField { eFieldPosX = 0, eFieldPosY, eFieldPosZ, eFieldYaw, eFieldPitch, eFieldRoll, eFieldFov,
                eFieldLookWeight, eFieldLookX, eFieldLookY, eFieldLookZ,             // x, y, z: the offset from the target
                eFieldCurve, eFieldEaseEnds,                                         // ECamCurve; 0 or 1
                eFieldViewYaw, eFieldViewPitch, eFieldViewDistance, eFieldViewHeight, eFieldViewLag, eFieldViewChase, eFieldCount };
// arg of EdPathTool:
//   eToolEvenSpeed  -       the selected keys from the first to the last of them, the whole path if fewer than three
//   eToolShift      seconds, of the whole shot
//   eToolScale      the new time from the first to the last key, seconds
//   eToolMoveHere   x, y, z, yaw of the camera: the first key comes to stand there
//   eToolRotate     degrees, about the vertical axis through the first selected key, or the first key
//   eToolReverse    -

// EdKeySet: sel names the shot. Without a path shot in it the one under t_us takes the key, and if there is none a new
// shot is made. Its level and anchor need the model: EdPathAnchor. False for a pose with mask 0: that view shows nothing
// (menu, loading, gap). New keys are refused when the project holds kEdMaxKeys.
// EdKeysPaste turns the pasted directions by whole turns, as T does: the shorter way from the key before and to the key
// after; a typed turn of more than half a circle around them stays.
bool EdKeyChannels(SEdProject& p, const SEdSelection& sel, uint32_t mask);           // ECamChannel, at least one
bool EdKeyLook    (SEdProject& p, const SEdSelection& sel, const SEdPick* target);   // looks at it with weight 1; NULL: no look-at
// Level name and anchor of a path from the actor at its first key. Before a path is written to a file (CMD_PATH_SAVE);
// false when the model does not know the actor then or no segment holds that time, the path is unchanged.
bool EdPathAnchor (srmui::SCamShot& shot, const IEdModel& m);

// Nudge and Delete know every kind of selection: keys, a whole shot, a speed key, a range (only Delete), a bookmark.
// The clipboard is text: a path file for keys, a project file with one shot for a shot.

}}
