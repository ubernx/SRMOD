// Definitions of TasEdCamera.h. Compiled once per program: by the game module through
// TasEdFrontendUnit.cpp, by a standalone tool through its only source file.

#include <math.h>
#include "TasEdCamera.h"

namespace tased {

namespace camera_detail {

const float kPiF = 3.14159265358979f;

inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float Smooth(float t) { t = Clamp(t, 0, 1); return t * t * (3 - 2 * t); }   // starts and ends gently
inline float LerpF(float a, float b, float t) { return a + (b - a) * t; }

// An angle in radians into (-pi, pi].
inline float WrapRadians(float a)
{
	float r = fmodf(a, 2 * kPiF);
	if (r > kPiF) r -= 2 * kPiF;
	else if (r <= -kPiF) r += 2 * kPiF;
	return r;
}

// The camera's three vectors for a yaw and a pitch, as CCameraFirstEye::Update builds them.
inline void Axes(float yaw, float pitch, SVec& out_dir, SVec& out_up, SVec& out_right)
{
	const float sy = sinf(yaw), cy = cosf(yaw), sp = sinf(pitch), cp = cosf(pitch);
	const SVec dir = { sy * cp, -sp, cy * cp };
	const SVec up = { sy * sp, cp, cy * sp };
	const SVec right = { cy, 0, -sy };                                   // up x dir
	out_dir = dir; out_up = up; out_right = right;
}

inline SVec Direction(float yaw, float pitch)
{
	SVec dir, up, right;
	Axes(yaw, pitch, dir, up, right);
	return dir;
}

// The distance from which a sphere of this radius takes kFocusFill of the view's height, or of its
// width when the view is narrower than high.
inline float FramingDistance(float radius, float engine_fov_deg, float aspect)
{
	const float half_v = tanf(VerticalFovDeg(engine_fov_deg, aspect) * kPiF / 360);
	const float half_h = half_v * aspect;
	const float half = half_h < half_v ? half_h : half_v;
	return half > 0 ? radius / (kFocusFill * half) : radius;
}

}   // namespace camera_detail

void CEditorCamera::ResetOrbit()
{
	using namespace camera_detail;
	m_orbit_pitch = atan2f(kFollowUp, kFollowBack);
	m_orbit_distance = sqrtf(kFollowBack * kFollowBack + kFollowUp * kFollowUp);
	m_top_height = kTopDefault;
}

CEditorCamera::CEditorCamera()
{
	using namespace camera_detail;
	const SCameraPose start = { { 0, 0, 0 }, 0, 0, kDefaultFov };
	m_pose = m_base = m_glide_from = start;
	m_speed = kSpeedDefault;
	m_aspect = kDefaultAspect;
	m_orbit_yaw = 0;
	ResetOrbit();
	m_focus_pending = m_focusing = false;
	m_focus_center = start.position; m_focus_radius = 0; m_focus_elapsed = 0;
	m_focus_from_position = m_focus_to_position = start.position;
	m_focus_from_value = m_focus_to_value = 0;
	m_focus_mode = eCameraFree;
	m_gliding = false; m_glide_elapsed = m_glide_total = 0;
}

void CEditorCamera::Reset(const SVec& actor_position, float actor_yaw)
{
	using namespace camera_detail;
	m_orbit_yaw = actor_yaw;
	ResetOrbit();
	m_base.position = Sub(actor_position, Scale(Direction(m_orbit_yaw, m_orbit_pitch), m_orbit_distance));
	m_base.yaw = m_orbit_yaw;
	m_base.pitch = m_orbit_pitch;
	m_pose = m_base;
	m_focus_pending = m_focusing = false;
	m_gliding = false;
}

void CEditorCamera::SetOrbit(float yaw, float pitch, float distance)
{
	using namespace camera_detail;
	m_orbit_yaw = WrapRadians(yaw);
	m_orbit_pitch = Clamp(pitch, kFollowMinPitch, kMaxPitch);
	m_orbit_distance = Clamp(distance, kFollowMin, kFollowMax);
}

void CEditorCamera::Update(ECameraMode mode, const SCameraInput& in, const SVec& actor_position, float actor_yaw, float actor_pitch, const SVec& focus)
{
	using namespace camera_detail;
	const float dt = in.dt > 0 ? in.dt : 0;                          // the eases run on the whole frame time
	const float fly_dt = dt < kMaxFrameTime ? dt : kMaxFrameTime;
	const float wheel_factor = in.wheel != 0 ? powf(kWheelFactor, in.wheel) : 1;
	const bool look = in.look_dx != 0 || in.look_dy != 0;

	if (mode == eCameraFirstPerson)
	{
		// The actor's own view, unchanged and at once: no glide, nothing to frame.
		m_base.position = actor_position;
		m_base.yaw = actor_yaw;
		m_base.pitch = actor_pitch;
		m_pose = m_base;
		m_gliding = false;
		m_focus_pending = m_focusing = false;
		return;
	}
	if (m_focusing && m_focus_mode != mode) m_focusing = false;

	// A pending Focus takes its target in the mode it is first updated in.
	if (m_focus_pending)
	{
		m_focus_pending = false;
		m_focusing = true;
		m_focus_elapsed = 0;
		m_focus_mode = mode;
		const float distance = FramingDistance(m_focus_radius, m_base.fov_deg, m_aspect);
		if (mode == eCameraFree)
		{
			const float d = distance > kFocusMinDistance ? distance : kFocusMinDistance;
			m_focus_from_position = m_base.position;
			m_focus_to_position = Sub(m_focus_center, Scale(Direction(m_base.yaw, m_base.pitch), d));
		}
		else if (mode == eCameraFollow)
		{
			m_focus_from_value = m_orbit_distance;
			m_focus_to_value = Clamp(distance, kFollowMin, kFollowMax);
		}
		else
		{
			m_focus_from_value = m_top_height;
			m_focus_to_value = Clamp(distance, kTopMin, kTopMax);
		}
	}
	float focus_s = 0;
	if (m_focusing)
	{
		m_focus_elapsed += dt;
		focus_s = Smooth(m_focus_elapsed / kFocusTime);
		if (m_focus_elapsed >= kFocusTime) { focus_s = 1; m_focusing = false; }
	}

	if (mode == eCameraFree)
	{
		if (in.wheel != 0) m_speed = Clamp(m_speed * wheel_factor, kSpeedMin, kSpeedMax);
		const bool fly = in.forward != 0 || in.right != 0 || in.up != 0;
		if (fly || look) { m_focusing = false; focus_s = 0; }         // flying or looking takes over from a focus
		if (look)
		{
			m_base.yaw = WrapRadians(m_base.yaw + in.look_dx * kLookRadiansPerUnit);
			m_base.pitch = Clamp(m_base.pitch + in.look_dy * kLookRadiansPerUnit, -kMaxPitch, kMaxPitch);
		}
		if (focus_s > 0) m_base.position = Lerp(m_focus_from_position, m_focus_to_position, focus_s);
		if (fly && fly_dt > 0)
		{
			SVec dir, up, right;
			Axes(m_base.yaw, m_base.pitch, dir, up, right);
			const SVec world_up = { 0, 1, 0 };
			SVec move = Add(Add(Scale(dir, in.forward), Scale(right, in.right)), Scale(world_up, in.up));
			if (Length(move) > 1) move = Normalize(move);             // two keys at once are not faster than one
			const float speed = m_speed * (in.fast ? kFastFactor : 1);
			m_base.position = Add(m_base.position, Scale(move, speed * fly_dt));
		}
	}
	else if (mode == eCameraFollow)
	{
		if (in.wheel != 0)
		{
			m_focusing = false; focus_s = 0;
			m_orbit_distance = Clamp(m_orbit_distance / wheel_factor, kFollowMin, kFollowMax);
		}
		if (look)
		{
			m_orbit_yaw = WrapRadians(m_orbit_yaw + in.look_dx * kLookRadiansPerUnit);
			m_orbit_pitch = Clamp(m_orbit_pitch + in.look_dy * kLookRadiansPerUnit, kFollowMinPitch, kMaxPitch);
		}
		if (focus_s > 0) m_orbit_distance = LerpF(m_focus_from_value, m_focus_to_value, focus_s);
		m_base.position = Sub(actor_position, Scale(Direction(m_orbit_yaw, m_orbit_pitch), m_orbit_distance));
		m_base.yaw = m_orbit_yaw;
		m_base.pitch = m_orbit_pitch;
	}
	else
	{
		if (in.wheel != 0)
		{
			m_focusing = false; focus_s = 0;
			m_top_height = Clamp(m_top_height / wheel_factor, kTopMin, kTopMax);
		}
		if (focus_s > 0) m_top_height = LerpF(m_focus_from_value, m_focus_to_value, focus_s);
		const SVec above = { 0, m_top_height, 0 };
		m_base.position = Add(focus, above);
		m_base.yaw = 0;
		m_base.pitch = kPiF / 2;                                      // straight down, +z at the top of the picture
	}

	// The glide blends from its start pose to the mode's pose, and ends on it exactly.
	m_pose = m_base;
	if (m_gliding)
	{
		m_glide_elapsed += dt;
		if (m_glide_elapsed >= m_glide_total) m_gliding = false;
		else
		{
			const float s = Smooth(m_glide_elapsed / m_glide_total);
			m_pose.position = Lerp(m_glide_from.position, m_base.position, s);
			m_pose.yaw = m_glide_from.yaw + WrapRadians(m_base.yaw - m_glide_from.yaw) * s;      // the short way round
			m_pose.pitch = LerpF(m_glide_from.pitch, m_base.pitch, s);
			m_pose.fov_deg = LerpF(m_glide_from.fov_deg, m_base.fov_deg, s);
		}
	}
}

void CEditorCamera::Focus(const SVec& center, float radius)
{
	m_focus_pending = true;
	m_focusing = false;
	m_focus_center = center;
	m_focus_radius = radius > 0 ? radius : 0;
}

void CEditorCamera::GlideFrom(const SCameraPose& from, float seconds)
{
	if (!(seconds > 0)) { m_gliding = false; return; }
	m_gliding = true;
	m_glide_elapsed = 0;
	m_glide_total = seconds;
	m_glide_from = from;
	m_pose = from;
}

const SCameraPose& CEditorCamera::Pose() const { return m_pose; }

void CEditorCamera::SetPose(const SCameraPose& pose)
{
	m_pose = m_base = pose;
	m_gliding = false;
	m_focus_pending = m_focusing = false;
}

void CEditorCamera::Vectors(SVec& out_dir, SVec& out_up, SVec& out_right) const
{
	camera_detail::Axes(m_pose.yaw, m_pose.pitch, out_dir, out_up, out_right);
}

float CEditorCamera::FlySpeed() const { return m_speed; }

void CEditorCamera::SetAspect(float aspect_w_over_h)
{
	if (aspect_w_over_h > 0) m_aspect = aspect_w_over_h;
}

}
