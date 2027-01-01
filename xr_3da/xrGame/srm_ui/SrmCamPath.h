#pragma once

// Camera paths of the demo editor (spec H.6, H.8): the data of shots, paths and keys, the curve, the
// editing maths and the path file. Definitions are in SrmCamPath.inl. Pure: no engine, no clock, no state
// outside the objects.
//
// Angles are in degrees with the signs of the engine's camera: the view direction is (sin yaw cos pitch,
// -sin pitch, cos yaw cos pitch), so positive yaw turns right and positive pitch looks down. Positive roll
// turns the camera's right side up. No angle is wrapped: yaw 0 to 720 is two turns.
//
// Times are whole microseconds. A key's time counts from the first key; the demo time of the first key is
// SCamShot::t_first. A difference of times becomes a float only after it was formed.

#include <stdint.h>
#include <string>
#include <vector>
#include "SrmSpeedMap.h"

namespace srmui {

enum ECamChannel { eCamPos = 1, eCamDir = 2, eCamRoll = 4, eCamFov = 8, eCamAll = 15 };    // dir: yaw and pitch
enum ECamLook    { eLookNone = 0, eLookActor, eLookPuppet, eLookPoint, eLookCount };
enum ECamCurve   { eCurveSmooth = 0, eCurveLinear, eCurveCount };
enum ECamShot    { eShotPath = 0, eShotFirst, eShotThird, eShotFollow, eShotFreeze, eShotCount };

const int kCamMaxKeys = 4096;
const int kCamNameSize = 64;                      // with the zero; path and level names: a-z 0-9 _ -
const int kCamLookNameSize = 128;                 // puppet names (visual, section): letters, digits and _ - . \ / : $
const size_t kCamMaxFile = 4 * 1024 * 1024;
const int64_t kCamKeyGap = 1000;                  // the editing functions keep keys 1 ms apart

struct SCamKey {
	int64_t  t_us;
	uint32_t mask;                                // ECamChannel bits that this key carries, at least one
	float    pos[3];
	float    yaw, pitch, roll;
	float    fov;                                 // the engine's camera fov (SCameraPose::fov_deg), 1 to 170
	// Look-at, part of the direction channel: yaw and pitch stay the direction where the weight is 0.
	int      look_kind;                           // ECamLook
	char     look_name[kCamLookNameSize];         // puppet: what names it in the take
	int      look_ordinal;                        // puppet: its number among those of that name
	float    look_point[3];                       // point: world position
	float    look_offset[3];                      // added to the target, world axes
	float    look_weight;                         // 0 to 1
};
struct SCamAnchor { float pos[3]; float yaw; };   // the actor when the path was made
struct SCamPath {
	char name[kCamNameSize], level[kCamNameSize];
	SCamAnchor anchor;
	int  curve;                                   // ECamCurve
	bool ease_ends;                               // every channel starts and ends at rest
	std::vector<SCamKey> key;                     // strictly ascending times
};
struct SCamView { float yaw, pitch, distance, height, lag; bool chase; };   // of the first, third and follow shots (H.4); degrees, metres, seconds
struct SCamShot {
	char     name[kCamNameSize];
	int      kind;                                // ECamShot
	int64_t  t_in, t_out;                         // demo time
	int64_t  t_first;                             // demo time of the path's first key; a freeze shot: film time after t_in
	SCamView view;
	SCamPath path;
};
struct SCamPose {
	float pos[3], dir[3], top[3], right[3];       // unit vectors, right angles between them
	float yaw_deg, pitch_deg, roll_deg, fov_deg;
	uint32_t mask;                                // channels with at least one key; the others hold the anchor's position and yaw, pitch 0, roll 0, fov 90
	bool  target_missing;                         // a look-at target could not be resolved: that share uses yaw and pitch
};

// Where a target of kind eLookActor or eLookPuppet is. t_us is the time given to Eval, or up to 0.52 s
// beside it. False: not known then. Must give the same answer for the same arguments.
struct ICamTarget { virtual bool At(int kind, const char* name, int ordinal, int64_t t_us, float out[3]) const = 0; protected: ~ICamTarget() {} };

SCamKey  CamDefaultKey();                         // all channels, fov 90, no look-at
SCamPath CamDefaultPath();                        // smooth, no name, no keys
bool     CamNameValid(const char* name);          // 1 to 63 of a-z 0-9 _ -
// Finite numbers inside the limits, keys in order, names clean (path and level name may be empty).
bool     CamPathValid(const SCamPath& path, const char** why = 0);

// The tables of a path: built once per edit. Everything else is const and a pure function.
class CCamPath {
public:
	CCamPath();
	bool  Build(const SCamPath& path);            // false if CamPathValid says no; the object is then a path without keys
	void  Eval(int64_t t_us, const ICamTarget* targets, SCamPose& out) const;
	void  Position(int64_t t_us, float out[3]) const;              // the cheap part, for drawing the line
	float Length() const { return m_length; }                      // metres
	float DistanceAt(int64_t t_us) const;                          // along the curve, never falls

private:
	struct SChannel {                                              // monotone cubic through (t, v)
		std::vector<int64_t> t; std::vector<float> v, slope;       // slope per second
		void  Build(bool ease_ends);
		float At(int64_t t_us) const;
	};
	struct SSegment {                                              // between two position keys
		float p[3], a[3], b[3], c[3];                              // the curve: p + a u + b u^2 + c u^3
		float length, seconds, v0, v1;                             // the distance over time, speeds at its ends
		float base;                                                // distance before it
		int   table;                                               // first entry in m_table, -1: straight
	};
	struct SEntry { float s, speed; };                             // distance and |d curve / du| at u = k / 128
	struct SLook  { int kind; std::string name; int ordinal; float point[3], offset[3]; };
	int   SegmentAt(int64_t t_us, float& s) const;
	bool  Target(const SLook& look, int64_t t_us, const ICamTarget* targets, float out[3]) const;
	// The direction after the look-at blend. False: yaw and pitch apply as they are.
	bool  Direction(int64_t t_us, const float pos[3], const ICamTarget* targets, float dir[3], bool& missing) const;
	float YawBeside(int64_t t_us, const ICamTarget* targets, bool& pole) const;
	bool  PoleYaw(int64_t t_us, const ICamTarget* targets, bool inside, float& yaw_out) const;

	uint32_t m_mask;
	SCamAnchor m_anchor;
	float m_length;
	std::vector<int64_t> m_pos_t; std::vector<float> m_pos;        // the position keys, one position per knot
	std::vector<SSegment> m_segment;
	std::vector<SEntry> m_table;
	SChannel m_yaw, m_pitch, m_roll, m_fov, m_weight;
	std::vector<SLook> m_look;                                     // of the direction keys
};

// Editing. They keep the order of the keys and kCamKeyGap between them. first and last are indices.

// Makes the first key's time 0 again and returns what was taken off: add it to SCamShot::t_first.
int64_t CamRebase(SCamPath& path);
// A key at t_us with the channels of mask from pose. A key closer than kCamKeyGap is overwritten (its other
// channels stay). Yaw is turned by whole turns: the shorter way from the key before, and later keys follow by
// whole turns so that the way to them is the shorter one too. Where the keys around t_us are more than half
// a turn apart (a typed turn), the turn is kept and the new yaw is the one nearest to the path there. A new
// key between keys that look at one target looks at it too. An overwritten key keeps its look-at, so where
// the weight is above 0 it does not show the yaw and pitch of pose until the look-at is taken off.
// Returns the index, -1: no room, or a bad pose.
// A key before the first one has a negative time: call CamRebase.
int     CamSetKey(SCamPath& path, int64_t t_us, const SCamPose& pose, uint32_t mask);
int64_t CamShiftKeys(SCamPath& path, int first, int last, int64_t delta_us);      // stops at the neighbours; returns the shift made
bool    CamScaleDuration(SCamPath& path, int64_t duration_us);                    // first to last key
bool    CamEvenSpeed(SCamPath& path, int first, int last);                        // equal speed between the first and last position key of the range; holds keep their time
void    CamReverse(SCamPath& path);
// Turns about the vertical axis and moves, so that what was at from is at to. Points looked at move along.
void    CamTransform(SCamPath& path, const SCamAnchor& from, const SCamAnchor& to);
void    CamMoveToAnchor(SCamPath& path, const SCamAnchor& anchor);                // "relative to the actor": CamTransform from the path's anchor, which becomes the new one
void    CamRotate(SCamPath& path, const float center[3], float yaw_deg);

// The path file, .srcam: text, one value or key per line, "srcam 1" first and "end" last. Numbers are written
// in the C locale and come back bit for bit. Look-at fields of a key of kind none are not written.
struct SCamFileError { int line; char text[96]; };
bool    CamWritePath(const SCamPath& path, std::string& out);                     // false: CamPathValid says no, or the first key is not at 0
bool    CamParsePath(const char* text, size_t length, SCamPath& out, SCamFileError& error);   // out is changed on success only

}
