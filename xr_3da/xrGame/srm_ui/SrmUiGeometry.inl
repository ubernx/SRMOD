// Definitions of SrmUiGeometry.h. Compiled once per program: by the game module through
// SrmUiUnit.cpp, by a standalone tool through its only source file.

#include <math.h>
#include <float.h>
#include "SrmUiGeometry.h"

namespace srmui {

namespace geometry_detail {

const double kPi = 3.14159265358979323846;
const float kTiny = 1e-6f;          // a sine or a cosine below this is zero: the directions are parallel or square

inline SVec Make(float x, float y, float z) { SVec v = { x, y, z }; return v; }

// A column of a view matrix's rotation: one of the camera's axes in the world.
inline SVec Column(const SMat4& m, int column) { return Make(m.m[column], m.m[4 + column], m.m[8 + column]); }

}   // namespace geometry_detail

// ---------------------------------------------------------------------------------------------
// Vectors
// ---------------------------------------------------------------------------------------------
SVec Add(const SVec& a, const SVec& b) { return geometry_detail::Make(a.x + b.x, a.y + b.y, a.z + b.z); }
SVec Sub(const SVec& a, const SVec& b) { return geometry_detail::Make(a.x - b.x, a.y - b.y, a.z - b.z); }
SVec Scale(const SVec& a, float s) { return geometry_detail::Make(a.x * s, a.y * s, a.z * s); }
float Dot(const SVec& a, const SVec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
SVec Cross(const SVec& a, const SVec& b) { return geometry_detail::Make(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
float Length(const SVec& a) { return sqrtf(Dot(a, a)); }
SVec Lerp(const SVec& a, const SVec& b, float t) { return Add(a, Scale(Sub(b, a), t)); }

SVec Normalize(const SVec& a)
{
	float length = Length(a);
	return length > 0 ? Scale(a, 1 / length) : geometry_detail::Make(0, 0, 0);
}

// ---------------------------------------------------------------------------------------------
// Matrices
// ---------------------------------------------------------------------------------------------
SMat4 Identity()
{
	SMat4 r = { { 1, 0, 0, 0,   0, 1, 0, 0,   0, 0, 1, 0,   0, 0, 0, 1 } };
	return r;
}

SMat4 Mul(const SMat4& a, const SMat4& b)
{
	SMat4 r;
	for (int row = 0; row < 4; ++row)
		for (int column = 0; column < 4; ++column)
			r.m[row * 4 + column] = a.m[row * 4] * b.m[column] + a.m[row * 4 + 1] * b.m[4 + column] + a.m[row * 4 + 2] * b.m[8 + column] + a.m[row * 4 + 3] * b.m[12 + column];
	return r;
}

SMat4 LookTo(const SVec& eye, const SVec& dir, const SVec& up)
{
	using namespace geometry_detail;
	SVec z = Normalize(dir);
	if (Length(z) == 0) z = Make(0, 0, 1);
	SVec x = Cross(up, z);
	if (Length(x) <= kTiny * Length(up))             // up is along the view, or is no direction at all
	{
		x = Cross(Make(0, 1, 0), z);
		if (Length(x) <= kTiny) x = Cross(Make(0, 0, 1), z);
	}
	x = Normalize(x);
	const SVec y = Cross(z, x);
	SMat4 r = { { x.x, y.x, z.x, 0,   x.y, y.y, z.y, 0,   x.z, y.z, z.z, 0,   -Dot(x, eye), -Dot(y, eye), -Dot(z, eye), 1 } };
	return r;
}

SMat4 Perspective(float fov_y_deg, float aspect_w_over_h, float z_near, float z_far)
{
	const float y_scale = 1 / tanf(fov_y_deg * (float)(geometry_detail::kPi / 360));
	const float depth_scale = z_far / (z_far - z_near);
	SMat4 r = { { y_scale / aspect_w_over_h, 0, 0, 0,   0, y_scale, 0, 0,   0, 0, depth_scale, 1,   0, 0, -z_near * depth_scale, 0 } };
	return r;
}

float VerticalFovDeg(float engine_fov_deg, float aspect_w_over_h)
{
	return aspect_w_over_h > 0 ? engine_fov_deg / aspect_w_over_h : engine_fov_deg;
}

bool Project(const SMat4& view_proj, const SVec& p, float screen_w, float screen_h, float& out_x, float& out_y, float& out_depth)
{
	const float* m = view_proj.m;
	const float w = p.x * m[3] + p.y * m[7] + p.z * m[11] + m[15];           // the distance in front of the eye
	if (w < geometry_detail::kTiny) return false;
	const float x = p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12];
	const float y = p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13];
	const float z = p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14];
	out_x = (0.5f + 0.5f * x / w) * screen_w;
	out_y = (0.5f - 0.5f * y / w) * screen_h;
	out_depth = z / w;
	return true;
}

void ScreenRay(const SMat4& view, const SMat4& proj, float screen_w, float screen_h, float x, float y, SVec& out_origin, SVec& out_dir)
{
	using namespace geometry_detail;
	// In the camera's space the ray leaves the eye through the point of the plane z = 1 that
	// projects to the pixel.
	const float side = (2 * x / screen_w - 1 - proj.m[8]) / proj.m[0];
	const float rise = (1 - 2 * y / screen_h - proj.m[9]) / proj.m[5];
	// The view matrix turns the world into the camera's space and then moves it: its columns are
	// the camera's axes in the world, and undoing the move gives the eye.
	const SVec right = Column(view, 0), up = Column(view, 1), forward = Column(view, 2);
	out_dir = Normalize(Add(Add(Scale(right, side), Scale(up, rise)), forward));
	out_origin = Scale(Add(Add(Scale(right, view.m[12]), Scale(up, view.m[13])), Scale(forward, view.m[14])), -1);
}

// ---------------------------------------------------------------------------------------------
// Rays
// ---------------------------------------------------------------------------------------------
bool RayBox(const SVec& origin, const SVec& dir, const SBox& box, float& out_t, int& out_face)
{
	using namespace geometry_detail;
	const float speed = Length(dir);
	if (speed == 0) return false;
	const SVec from_center = Sub(origin, box.center);
	float t_in = -FLT_MAX, t_out = FLT_MAX;
	int face_in = -1, face_out = -1;
	for (int axis = 0; axis < 3; ++axis)
	{
		// The slab between the two faces across this axis: its direction and its half thickness.
		float half = Length(box.half_axis[axis]);
		SVec unit;
		if (half > 0) unit = Scale(box.half_axis[axis], 1 / half);
		else
		{
			unit = Cross(box.half_axis[(axis + 1) % 3], box.half_axis[(axis + 2) % 3]);
			const float area = Length(unit);
			if (area == 0) return false;                         // a second axis without length: a line or a point
			unit = Scale(unit, 1 / area);
		}
		const float offset = Dot(from_center, unit), along = Dot(dir, unit);
		if (fabsf(along) <= kTiny * speed)                       // the ray runs along the slab: it is inside it all the way, or never
		{
			if (half == 0 || fabsf(offset) > half) return false;
			continue;
		}
		float t_first = (-half - offset) / along, t_second = (half - offset) / along;
		int face_first = axis * 2, face_second = axis * 2 + 1;
		if (along < 0)                                           // travelling against the axis the plus face comes first
		{
			float t = t_first; t_first = t_second; t_second = t;
			face_first = axis * 2 + 1; face_second = axis * 2;
		}
		if (t_first > t_in) { t_in = t_first; face_in = face_first; }
		if (t_second < t_out) { t_out = t_second; face_out = face_second; }
		if (t_in > t_out) return false;
	}
	if (t_out < 0 || face_out < 0) return false;                 // the box is behind the ray
	if (t_in >= 0) { out_t = t_in; out_face = face_in; }
	else { out_t = t_out; out_face = face_out; }                 // the ray starts inside
	return true;
}

float RayPointDistance(const SVec& origin, const SVec& dir, const SVec& p, float& out_t)
{
	const SVec to_point = Sub(p, origin);
	const float length2 = Dot(dir, dir);
	float t = length2 > 0 ? Dot(to_point, dir) / length2 : 0;
	if (t < 0) t = 0;                                            // behind the ray its origin is the nearest point
	out_t = t;
	return Length(Sub(to_point, Scale(dir, t)));
}

bool RayPlane(const SVec& origin, const SVec& dir, const SVec& plane_point, const SVec& plane_normal, float& out_t)
{
	const float along = Dot(dir, plane_normal);
	if (fabsf(along) <= geometry_detail::kTiny * Length(dir) * Length(plane_normal)) return false;
	const float t = Dot(Sub(plane_point, origin), plane_normal) / along;
	if (t < 0) return false;
	out_t = t;
	return true;
}

// ---------------------------------------------------------------------------------------------
// Snapping and angles
// ---------------------------------------------------------------------------------------------
float SnapValue(float v, float step)
{
	if (!(step > 0)) return v;
	return floorf(v / step + 0.5f) * step;                       // halves go up
}

float WrapDegrees(float deg)
{
	float r = fmodf(deg, 360.f);
	if (r > 180) r -= 360;
	else if (r <= -180) r += 360;
	return r;
}

// The arithmetic is done in double precision, so that the four quarter turns come out as exact
// as a float can hold them: yaw(180) is (0, -1) with an x of 1e-16, and reads back as 180.
float YawFromDirection(float dx, float dz)
{
	if (dx == 0 && dz == 0) return 0;
	return WrapDegrees((float)(atan2((double)dx, (double)dz) * (180 / geometry_detail::kPi)));
}

void DirectionFromYaw(float yaw_deg, float& out_dx, float& out_dz)
{
	const double yaw = (double)yaw_deg * (geometry_detail::kPi / 180);
	out_dx = (float)sin(yaw);
	out_dz = (float)cos(yaw);
}

}
