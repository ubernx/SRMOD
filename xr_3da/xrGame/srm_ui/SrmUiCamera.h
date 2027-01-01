#pragma once

// The editor's own camera (spec 11.7): free flight, an orbit round the actor, the actor's eyes and
// a view straight down. Definitions are in SrmUiCamera.inl.
//
// The pose's angles are those of the engine's camera (CCameraBase::yaw and pitch, radians): the
// view direction is (sin(yaw) * cos(pitch), -sin(pitch), cos(yaw) * cos(pitch)), so yaw 0 looks
// along +z, positive yaw turns to the right (towards +x) and positive pitch looks down. The up
// vector is (sin(yaw) * sin(pitch), cos(pitch), cos(yaw) * sin(pitch)) and the right vector is
// up x direction, as CCameraFirstEye::Update builds them.
//
// The camera runs on the real-time clock: SCameraInput::dt is the frame's real time in seconds,
// never the simulation's ticks.

#include "SrmUiGeometry.h"

namespace srmui {

namespace camera_detail {
const float kLookRadiansPerUnit = 0.0025f;      // turn per unit of look delta (a pixel of mouse movement)
const float kMaxPitch = 1.5533430f;             // 89 degrees: free and follow stop short of straight up and down
const float kFollowMinPitch = -0.17453293f;     // -10 degrees: the orbit looks up at the actor at most this much, so it stays above the ground
const float kMaxFrameTime = 0.25f;              // free flight: a longer frame (a loading hitch) flies as this one does, so the camera does not jump
const float kDefaultFov = 90.f;                 // the engine's camera fov, as the game's default (see SCameraPose)
const float kDefaultAspect = 16.f / 9;
const float kSpeedDefault = 10, kSpeedMin = 2, kSpeedMax = 200;   // m/s of free flight
const float kWheelFactor = 1.25f;               // one notch of the wheel
const float kFastFactor = 4;                    // fly fast
const float kFollowBack = 6, kFollowUp = 3;     // the default orbit: metres behind and above the actor
const float kFollowMin = 2, kFollowMax = 30;    // the orbit's distance
const float kTopDefault = 25, kTopMin = 5, kTopMax = 200;          // the top view's height above the focus
const float kFocusTime = 0.25f;                 // seconds of Update time that Focus eases over
const float kFocusFill = 0.7f;                  // the part of the view's height (or width, if narrower) a focused sphere takes
const float kFocusMinDistance = 2;              // a point is framed from this far
}

enum ECameraMode { eCameraFree = 0, eCameraFollow, eCameraFirstPerson, eCameraTop };
// fov_deg is the engine's camera fov (the value CCameraBase::f_fov holds, 90 by default in the
// game), not the vertical angle: the vertical angle is VerticalFovDeg(fov_deg, width / height),
// that is fov_deg * height / width, as CCameraManager builds the projection.
struct SCameraPose { SVec position; float yaw, pitch; float fov_deg; };             // radians; yaw 0 looks along +z, positive pitch looks down
// forward, right, up: -1 to 1 from the fly keys; look_dx, look_dy: the look deltas (positive turns
// right and down); wheel: notches, positive away from the user; dt: real seconds of this frame.
struct SCameraInput { float forward, right, up; bool fast; float look_dx, look_dy; float wheel; float dt; };

class CEditorCamera {
public:
	CEditorCamera();
	void Reset(const SVec& actor_position, float actor_yaw);                         // follow pose behind and above the actor
	// Free flies with the fly keys and turns with the look deltas, the wheel changes FlySpeed.
	// Follow orbits actor_position (look deltas turn the orbit, pitch -10 to 89 degrees; the wheel
	// changes its distance). Top looks straight down on focus (the wheel changes the height). First
	// person is the actor's eye pose (actor_position, actor_yaw, actor_pitch) unchanged; it ends a
	// glide and a focus.
	void Update(ECameraMode mode, const SCameraInput& in, const SVec& actor_position, float actor_yaw, float actor_pitch, const SVec& focus);
	// Free moves the camera, keeping its angles, to where the sphere fills the view; flying or
	// looking ends the ease. Follow only changes the orbit's distance: the camera stays on the
	// actor and the centre is not used (the shell decides when to leave follow mode). Top changes
	// the height. The framing uses the view's vertical and horizontal angles (SetAspect).
	void Focus(const SVec& center, float radius);                                    // frames a sphere, eased over 0.25 s of Update time
	// The follow orbit: its yaw and pitch (radians, the pose's angles: the camera looks that way at
	// the actor) and its distance, clamped as the look deltas and the wheel clamp them; the camera
	// goes there at the next Update in follow mode.
	void SetOrbit(float yaw, float pitch, float distance);
	void GlideFrom(const SCameraPose& from, float seconds);                          // eases from that pose to wherever the mode puts the camera (the opening glide of spec X1)
	const SCameraPose& Pose() const; void SetPose(const SCameraPose& pose);
	void Vectors(SVec& out_dir, SVec& out_up, SVec& out_right) const;
	float FlySpeed() const;                                                          // 2 to 200 m/s, changed by the wheel in steps of a factor 1.25; fast multiplies by 4
	void SetAspect(float aspect_w_over_h);                                           // the view's width over its height, 16:9 by default

private:
	void ResetOrbit();
	SCameraPose m_pose;          // what Pose() shows: the mode's pose, or a blend while gliding
	SCameraPose m_base;          // where the mode puts the camera
	float m_speed;
	float m_aspect;
	float m_orbit_yaw, m_orbit_pitch, m_orbit_distance;
	float m_top_height;
	// Focus: free eases the position, follow the distance, top the height.
	bool m_focus_pending;        // Focus was called; the target is taken at the next Update in its mode
	SVec m_focus_center; float m_focus_radius;
	bool m_focusing; float m_focus_elapsed;
	SVec m_focus_from_position, m_focus_to_position;
	float m_focus_from_value, m_focus_to_value;
	ECameraMode m_focus_mode;
	// Glide.
	bool m_gliding; float m_glide_elapsed, m_glide_total;
	SCameraPose m_glide_from;
};

}
