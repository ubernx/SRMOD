#pragma once

// The handle of the selected key, what the pointer hits in the world, and the world drawing of the paths (spec H.6
// "Drawing in the world", H.10.5). Pure: the results are numbers and two draw lists.
//
// Distances in pixels are those of the TAS editor (srm_ui/SrmUiTheme.h: handles and the path within 12 pixels, where
// H.10.5 said 8, 6 and 5); of two things of one kind the nearer to the pointer wins, as there. The planes stand between
// the arrows, closer than that: inside the square of a plane the numbers of H.10.5 hold, or it could not be grabbed.
//
// How the shell uses it: at the press it keeps the hit, the matrices, the position of the handle (EdGizmoPosition) and
// the project. While the drag lasts: EdGizmoDrag with these and the pointer of now, the kept project copied back,
// EdKeyMove with the whole delta. EdGizmoDrag says false where the pointer has no sensible place: the last delta stays.

#include <limits.h>
#include "SrmEdTypes.h"
#include "SrmEdState.h"

namespace srmd { namespace ed {

const float kEdHandleLength = 0.12f;             // of the distance to the eye at the game's fov 90 in 16:9; in any other view the same size on the screen
const float kEdHandlePlane = 0.3f;               // centre of a plane's square, parts of the arrow length along both axes
const float kEdHandlePlaneHalf = 0.075f;
const float kEdHandleCentreInPlane = 8, kEdHandleAxisInPlane = 6;    // pixels, see above
const float kEdHandleDimDeg = 5;                 // an axis nearer to the line of sight, or a plane nearer to its edge, is dim and cannot be grabbed
const float kEdHandleNear = 0.3f;                // metres: nothing is drawn around a key that the camera stands in
const float kEdHandleFar = 1000;                 // metres: a drag that leads farther does nothing
const float kEdGridStep = 0.1f;                  // a tenth of it with Left Ctrl
const size_t kEdWorldVertices = 400000;          // EdWorldDraw stops adding keys here (16 bytes each) and draws paths coarser; the other shots get three quarters of it

// What one part of the world drawing takes at the most, in vertices of all lists. EdWorldDraw counts with these what a shot
// needs before it draws one (of a look-at line only the dashes it gets); each is defined beside the function that draws
// the part, and the test holds them to it.
extern const size_t kEdStepVertices;             // of a path: rim, core and see-through
extern const size_t kEdTickVertices;
extern const size_t kEdFrustumVertices;          // of a key that is not selected
extern const size_t kEdLookVertices;             // the dashes of a key that is not selected
extern const size_t kEdDotVertices, kEdHotDotVertices;    // the second is what the pointer on a key adds

// The matrices of a view, as the renderer builds them. z_near and z_far in metres.
void EdViewProjOf(const SEdCamOut& cam, float width, float height, float z_near, float z_far, SEdViewProj& out);
// Where the handle stands: the first selected key that carries a position. False: there is none.
bool EdGizmoPosition(const SEdProject& p, const SEdSelection& sel, float out[3]);

// Which shots the world shows at t: of the path shots with a key that begin in a level of the name that is shown at t
// (in a tutorial over a level too, and on a held picture that of the level before), all of them, unless they cost too
// much. A shot costs a unit for each 0.1 s of what is drawn of its path, at most 4096, and 4 for each key drawn; the
// limit is 16384. Then these are always there: the shots that hold one of the kEdPointsNear last keys at or before t
// or of as many after t, counted over all of them together, the shot at the playhead (EdShotAt) and the selected one.
// The others follow, the nearest in time first, up to the first that does not fit. Near: 0 from t_in to t_out, else
// the time to the nearer end; of equals the order of EdShotAt. A shot with keys that look at the actor or a puppet is
// left out when such keys of the shots shown would then be more than 200.
// With m.PointLimit() N > 0 only N keys of all these shots are drawn, the N - N / 2 last at or before t and the N / 2
// next after it (a side with fewer leaves the rest to the other). Of each shot they are one run, first to end; its line
// and ticks go from the first to the last of them. Shots without one are not shown, but for the shot at the playhead and
// the selected one. Selected keys are drawn on top of the N.
// EdWorldDraw keeps to it. EdGizmoHit in its short form looks at every path; the form with shown hits only what the user
// sees.
const int kEdPointsNear = 4;
struct SEdShotShown
{
	bool shown; int first, end;                  // the keys [first, end) are drawn; end may lie behind the last one
	SEdShotShown(bool shown_ = false, int first_ = 0, int end_ = INT_MAX) : shown(shown_), first(first_), end(end_) {}
	explicit operator bool() const { return shown; }
};
void EdShotsShown(const SEdProject& p, const SEdSelection& sel, const IEdModel& m, int64_t t_us, std::vector<SEdShotShown>& shown);
void EdGizmoHit  (const SEdProject& p, const SEdSelection& sel, const SEdViewProj& vp, float px, float py, float ui_scale,
                  const std::vector<SEdShotShown>& shown, SEdHit& out);

// Where the dots of the keys stand on the screen, for their numbers in the 2D list: those in front of the camera and
// inside the picture, by shot and key. depth in metres, as SEdHit has it. The numbers may crowd: the caller parts them.
struct SEdKeyPlace { int shot, key; float x, y, depth; };
void EdKeyPlaces (const SEdProject& p, const SEdSelection& sel, const SEdViewProj& vp, const std::vector<SEdShotShown>& shown, std::vector<SEdKeyPlace>& out);
// Where every fifth tick of film seconds of a path stands on the screen (the ticks of EdWorldDraw), for a label in
// the 2D list (parity with the TAS editor): seconds of film from the path's first key.
struct SEdTickPlace { int shot, seconds; float x, y; };
void EdTickPlaces(const SEdProject& p, const SEdViewProj& vp, const std::vector<SEdShotShown>& shown, std::vector<SEdTickPlace>& out);

// EdWorldDraw adds to the two lists. While a shot plays through the path view it adds nothing. The white frustum is the
// camera of the shot at the playhead. Of keys that crowd on the screen only some get a frustum and a look-at line.
// The shots that are not selected share their part of the vertices, drawn the farthest in time first: when what all of
// them need fits, each is drawn whole, else those that need little are whole and the others get equal parts of what these
// leave. A path that does not fit its part is drawn coarser, never cut off. Of keys that do not fit, those farthest from
// the playhead go.

}}
