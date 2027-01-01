#pragma once

// Vectors, Direct3D-style matrices and ray tests of the TAS editor's world layer: projecting the
// overlay, picking with the mouse, snapping, and the script's yaw. Definitions are in
// TasEdGeometry.inl.
//
// The conventions are the engine's, so the game's matrices and vectors can be passed in as they are:
// - The world is left-handed: x to the right, y up, z forward, in metres.
// - A matrix is stored row by row, m[row * 4 + column], and vectors are rows: p' = p * M. The
//   translation is m[12], m[13], m[14]. Mul(a, b) is a * b, so a acts first: Mul(view, proj).
// - Screen coordinates are pixels, x to the right and y down, from the top-left corner of the
//   picture. Depth is 0 at the near plane and 1 at the far plane.
// - A ray is the points origin + dir * t with t >= 0. dir need not be a unit vector: t counts in
//   lengths of dir, so it is metres only for a unit dir.
// - A function that returns FALSE leaves its outputs alone.

#include <stddef.h>
#include "TASScriptGrammar.h"

namespace tased {

class IEditorModel;

struct SVec { float x, y, z; };
SVec Add(const SVec& a, const SVec& b); SVec Sub(const SVec& a, const SVec& b); SVec Scale(const SVec& a, float s); float Dot(const SVec& a, const SVec& b);
SVec Cross(const SVec& a, const SVec& b); float Length(const SVec& a); SVec Normalize(const SVec& a); SVec Lerp(const SVec& a, const SVec& b, float t);   // Normalize leaves a vector without length at zero

struct SMat4 { float m[16]; };      // row-major, row vectors, as Direct3D: p' = p * M
SMat4 Identity(); SMat4 Mul(const SMat4& a, const SMat4& b);
// The view matrix of an eye that looks along dir (any length). When up is along dir or has no
// length, the world's +y is taken for it, and for a vertical dir the world's +z: a view straight
// down with the world's up has +x on the right and +z at the top, as a map has.
SMat4 LookTo(const SVec& eye, const SVec& dir, const SVec& up);                     // left-handed, as D3DXMatrixLookAtLH
// fov_y_deg is the vertical angle, from the bottom to the top of the view, between 0 and 180;
// 0 < z_near < z_far. It is not the engine's camera fov (SCameraPose::fov_deg): convert that with
// VerticalFovDeg.
SMat4 Perspective(float fov_y_deg, float aspect_w_over_h, float z_near, float z_far);   // left-handed, as D3DXMatrixPerspectiveFovLH
// The vertical angle of the engine's camera fov: CCameraManager builds the projection from
// fov * height / width (CameraManager.cpp, fFov * fAspect), so the game's 90 is 50.625 degrees
// vertically at 16:9 and 67.5 at 4:3.
float VerticalFovDeg(float engine_fov_deg, float aspect_w_over_h);
// A point that is in front of the eye but nearer than the near plane still projects; its depth is below 0.
bool  Project(const SMat4& view_proj, const SVec& p, float screen_w, float screen_h, float& out_x, float& out_y, float& out_depth);   // FALSE behind the camera
// The ray from the eye through a pixel; out_dir is a unit vector. view is a rotation with a
// translation, as LookTo and the engine build it; proj is a perspective matrix, as Perspective
// and the engine build it.
void  ScreenRay(const SMat4& view, const SMat4& proj, float screen_w, float screen_h, float x, float y, SVec& out_origin, SVec& out_dir);

struct SBox { SVec center; SVec half_axis[3]; };                                     // an oriented box: centre and three half-axis vectors
// The first point of the box's surface that the ray meets, and the face it lies on. A ray that
// starts inside meets the face it leaves through. A box without thickness along one axis is a
// rectangle with two sides; its normal is the cross product of the other two axes in turn
// (a1 x a2, a2 x a0, a0 x a1), and a ray that travels along that normal meets the minus face. A
// ray inside the rectangle's plane does not hit it. Two axes without length leave nothing to hit.
bool  RayBox(const SVec& origin, const SVec& dir, const SBox& box, float& out_t, int& out_face);   // face: 0..5 = -a0, +a0, -a1, +a1, -a2, +a2; a zero-length axis makes a plane
// The distance from p to the nearest point of the ray, and that point's t (0 when p is behind the origin).
float RayPointDistance(const SVec& origin, const SVec& dir, const SVec& p, float& out_t);
// Either side of the plane is hit; the normal may have any length. FALSE when the ray is parallel to the plane or points away from it.
bool  RayPlane(const SVec& origin, const SVec& dir, const SVec& plane_point, const SVec& plane_normal, float& out_t);

// The box of a replayer zone: its half-axes are the zone's axes (length, height, width) times its
// extents, as tasg::ZoneSegmentIntersects measures them.
SBox  BoxFromZone(const tasg::SZone& zone);

// The sample of the model's predicted path that is drawn nearest to the pointer: the pointer is
// where origin + dir projects; samples behind the eye are skipped. The nearest on screen within
// max_pixels wins, the nearer to the eye of two at the same distance. -1 when there is none.
int   ClosestSample(const IEditorModel& model, const SVec& origin, const SVec& dir, float max_pixels, const SMat4& view_proj, float w, float h);
// The direction of travel at a tick in the ground plane, as the script measures yaw (0 along +z,
// positive towards +x): from the samples around it that are apart, else from the velocity, else
// the look of the sample. 0 for a path without samples.
void  PathTangentYaw(const IEditorModel& model, size_t tick, float& out_yaw_deg);

float SnapValue(float v, float step);                                                // step <= 0 returns v
float WrapDegrees(float deg);                                                        // into (-180, 180]

// The yaw of the replay script, yaw(d), in degrees, and the horizontal direction the actor then
// looks along.
//
// How the game reads yaw(d): the replayer writes it to the first-person camera with only the
// unit changed, set_camera_yaw(angle_normalize_signed(d * PI / 180)) (opYawAbsolute in
// xr_3da/TASReplayer.cpp), which stores it in CCameraBase::yaw of the active camera
// (xrGame/ActorCameras.cpp). CCameraFirstEye::Update (xrGame/CameraFirstEye.cpp) turns yaw and
// pitch into the view direction with Q.rotationYawPitchRoll(roll, yaw, pitch), mR.rotation(Q),
// mR.transpose() and vDirection = mR.k, which works out as
//     direction = (sin(yaw) * cos(pitch), -sin(pitch), cos(yaw) * cos(pitch)).
// That is Fvector::setHP(-yaw, -pitch) (xrCore/_vector3d.h): the camera's yaw has the opposite
// sign of the engine's heading, which is why GetWorldYaw() returns -yaw and the actor's model yaw
// is minus the camera yaw. CCameraFirstEye::Move adds to yaw for kRIGHT and to pitch for a mouse
// that moves down.
//
// So: yaw(0) looks along +z (forward) and yaw(90) along +x (to the right); yaw(-90) is -x and
// yaw(180) is -z. Positive yaw turns to the right, clockwise when seen from above.
// DirectionFromYaw(90, dx, dz) gives dx = 1, dz = 0. YawFromDirection takes a direction of any
// length, answers within (-180, 180], and gives 0 for no direction at all.
float YawFromDirection(float dx, float dz);                                          // degrees, as the script's yaw(): the inverse of DirectionFromYaw
void  DirectionFromYaw(float yaw_deg, float& out_dx, float& out_dz);

}
