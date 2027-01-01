#pragma once

// The views of the demo editor (spec H.4, H.5, H.6): first person, third person, follow, free, and the camera of a
// shot. Pure, and every view is a function of demo time, the parameters and the model's facts: the same time gives the
// same camera in whatever order times are asked, so the preview and a render at any frame rate agree. Only
// EdFreeCamStep runs on real time; it changes the numbers of a view, it is not one.
//
// SEdCamOut: pose.mask is 0 where the model knows no actor or camera (another level; a menu or loading that holds no
// picture): the pose is then level at the origin and the caller keeps its picture. pose.fov_deg is the engine's nominal
// fov for the aspect of the picture, so that a key set from any view (CMD_KEY_SET) shows that view. Functions without an
// aspect take 16:9 for fov_y_deg; EdCamera sets it for its aspect. cut is true at the very time a shot begins or ends;
// for the frames between which a cut lies compare shot.

#include "SrmEdTypes.h"
#include "SrmEdState.h"

namespace srmd { namespace ed {

// Mouse and keys (H.5). The values of the TAS editor's camera, where it has them.
const float kEdLookDegPerUnit = 0.0025f * 57.2957795f;           // per raw mouse unit
const float kEdMaxPitch = 89, kEdFollowMinPitch = -10;           // the orbit looks up at the actor at most this much: it stays above the ground
const float kEdFlySpeed = 10, kEdFlySpeedMin = 2, kEdFlySpeedMax = 200, kEdWheelFactor = 1.25f, kEdFlyFast = 4;
const float kEdRollSpeed = 45, kEdRollFast = 4, kEdRollEase = 0.15f;    // degrees per second; seconds until 95 % of it
const float kEdRollDegPerPixel = 0.1f;                           // Alt + left drag, for the shell
const float kEdFovMin = 5, kEdFovMax = 170, kEdFovStep = 1;      // Alt + wheel: away from the user is narrower
const float kEdFollowMin = 0.5f, kEdFollowMax = 30;            // also the distance of the third person view (H.4)
const float kEdSmoothMax = 0.3f;                                 // seconds: the widest kernel of a smooth first person shot (extra K.1)
const float kEdMaxFrameTime = 0.25f;                             // a longer frame flies as this one does
const float kEdCameraFov = 90;                                   // of follow and third person
const float kEdWallGap = 0.2f;                                   // third person stays this far in front of a wall
const float kEdDefaultAspect = 16.f / 9;

// Free view at the origin, fov 90; orbit 6 m away and 3 m up, at yaw 0: this function does not know the actor. The shell
// sets follow_yaw to the actor's yaw when the follow view is used for the first time, or it may look into his face.
void             EdViewDefaults(SEdView& out);
srmui::SCamView  EdFollowView(const SEdView& v);                 // the parameters of EdCamFollow from the editor's state
srmui::SCamView  EdThirdView();                                  // 2.5 m behind, 1.5 m up, lag 0.15 s
srmui::SCamView  EdThirdViewOf(const SEdView& v);                // the third person view as the wheel and the right drag left it

// yaw, pitch, roll as in SrmCamPath.h. The unit vectors are those that CCamPath::Eval makes of the same angles.
void  EdPoseFromAngles (const float pos[3], float yaw, float pitch, float roll, float fov, srmui::SCamPose& out);
void  EdPoseFromVectors(const float pos[3], const float dir[3], const float top[3], float fov, srmui::SCamPose& out);
float EdFovOfY         (float fov_y_deg, float aspect);          // the inverse of EdFovY, 1 to 170

// The first person view with its rotation low-passed by a centred kernel of smooth_s seconds over demo time (extra
// K.1; 0 to kEdSmoothMax): the mouse jitter of run footage goes, and it is still a pure function of t. The position is
// the recorded one. EdCamShot uses it for a first person shot with view.lag as smooth_s.
void  EdCamFirstSmooth (const IEdModel& m, int64_t t_us, float aspect, float smooth_s, SEdCamOut& out);
// Speed of a path's camera at demo time t_us in metres per second, 0 outside the path or without a position channel.
float EdPathSpeed      (const srmui::SCamShot& shot, int64_t t_us);
// The time the world stands at (extra K.2): the begin of a freeze shot that holds t_us, -1 where none does. The
// render takes it for every frame; the editor in the path view only (EdWorldTime).
int64_t EdFrozenAt     (const SEdProject& p, int64_t t_us);
int64_t EdWorldTime    (const SEdState& s, const SEdProject& p, int64_t t_us);
// Tells the model the world's time for the playhead. seek: the playhead moved; it is shown unless a freeze shot holds the
// world at the time shown already. Without seek only a freeze that begins, ends or moves is shown (a switch of the
// view, an edit of the shot). Keeps SEdPlay::frozen up to date.
void    EdShowWorld    (SEdState& s, const SEdProject& p, IEdModel& m, bool seek);

inline bool EdIsPath(const srmui::SCamShot& s) { return s.kind == srmui::eShotPath || s.kind == srmui::eShotFreeze; }       // it has keys
// The shot that the path view shows at t (the ends belong to it; of several the one that begins last), -1: none.
int   EdShotAt(const SEdProject& p, int64_t t_us);
// Effective eShot kind before checking pose availability. In path view pass EdShotAt at t (or SEdCamOut::shot).
int   EdCameraKind(int view, const SEdProject& p, int64_t t_us, int shot);
// Demo time of path time 0: t_first, and for a freeze shot t_in + t_first, because its world stands at t_in while the
// path goes on (K.2).
int64_t EdPathStart(const srmui::SCamShot& shot);
// EdCamShot for a shot with keys whose tables the caller has already (EdBuiltPath): for many times of one path.
void    EdCamPath(const srmui::SCamShot& shot, const srmui::CCamPath& built, const IEdModel& m, int64_t t_us, SEdCamOut& out);
// Whether a time belongs to a segment. Its end belongs to the next one; the end of the take to the last one.
inline bool EdInSegment(const SEdSegment& s, bool last, int64_t t_us) { return t_us >= s.t0_us && (t_us < s.t1_us || (last && t_us == s.t1_us)); }
// A tutorial or other sequence over a level can have a recorded world camera too.
inline bool EdRecordedCameraSegment(const SEdSegment& s) { return s.kind == eSegLevel || (s.kind == eSegSequence && s.level[0]); }
// The tables of a path from a small cache, because the panel, the hit test and the drawing need them every frame.
// Valid until the next call. For the thread of the editor only. An invalid path gives a path without keys.
const srmui::CCamPath& EdBuiltPath(const srmui::SCamPath& path);

}}
