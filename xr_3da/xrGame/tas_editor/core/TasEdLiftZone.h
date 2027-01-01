#pragma once

// Triangle measures of the elevator zone (the floor places where the speedrun lift can start):
// the exact flatness test, the tilt, the inradius and incentre, and the distances of a point to a
// triangle's edges, to the triangle and to its plane; the plan polygon tools (convex polygons in
// x and z: clipping, subtraction, segments inside and outside); and the zones: the plane-twin test, the
// footprint of an intruder, the zone of a floor triangle and the point rule. Definitions are in TasEdLiftZone.inl.
//
// A triangle's corners are a, b, c in the order of the level's collision mesh (verts[0..2]). Its
// normal is the engine's: (b - a) x (c - b), as the mesh collider builds it
// (xrGame/CalculateTriangle.h). The world is the engine's: y up, in metres.
//
// The headers of the editor's core use neither FLT_MIN/FLT_MAX (the engine redefines them) nor
// min/max (the game module defines them as macros).

#include <vector>
#include "TasEdGeometry.h"

namespace tased {
namespace liftzone {

struct STri { SVec a, b, c; };

// The three heights are equal as floats (so +0 equals -0) and the engine normal points up (its y,
// computed in float as the collider computes it, is above 0). A triangle without area is not flat.
bool   ExactFlatUp(const STri& t);
// sqrt(nx*nx + nz*nz) / |n| of the engine normal n, every component widened to double before the
// first product: 0 for an exactly flat triangle, the sine of the angle to the vertical otherwise.
// 2.0 for a triangle without area.
double Tilt(const STri& t);
// The unit engine normal's y is above min_ny. FALSE for a triangle without area.
bool   Upward(const STri& t, float min_ny);
// The radius of the inscribed circle (in the triangle's plane); 0 without area.
float  Inradius(const STri& t);
// The centre of the inscribed circle; a for a triangle whose corners are all one point.
SVec   Incenter(const STri& t);
// The smallest distance in x and z (the plan) from p to the three edges.
float  PlanEdgeDistance(const SVec& p, const STri& t);
// The distance from p to the closest point of the triangle (its face, an edge or a corner).
float  PointTriDistance(const SVec& p, const STri& t);
// The signed distance from p to the triangle's plane, positive on the side the engine normal
// points to; 0 for a triangle without area.
float  PlaneSide(const SVec& p, const STri& t);
// t is a copy of floor: the same three corners, equal as floats (so +0 equals -0), in the same order. The
// level's collision mesh holds such copies (a model compiled in twice). The collider gives a copy the
// floor's own face contact, so a copy is the floor, never an intruder (spec 7.1 R3, 8.10). A copy with
// the corners in another cyclic order is not one: it is a plane twin (PlaneTwin).
bool   SameFace(const STri& floor, const STri& t);
// t is a plane twin of floor (spec 7.1, 7.2): t is ExactFlatUp, at floor's height as a float (t.a.y ==
// floor.a.y), not SameFace with floor, and the plan triangles overlap: no edge line of either triangle
// separates them, where a line separates when every corner of the other triangle lies on its outer side or
// less than 1 mm inside it. Side values are taken relative to the edge's first corner. A coplanar
// neighbour that shares an edge, or whose corner pokes less than 1 mm into floor, is no twin; a copy in
// another cyclic order is one; a reversed copy is not (its normal points down). The collider gives a
// twin the floor's own face contact where the wheel centre projects inside it, and an edge contact (a
// seam) beyond its edges.
bool   PlaneTwin(const STri& floor, const STri& t);

// A point of the plan: the world's x and z.
struct SPlan { float x, z; };
// A convex polygon of the plan; counter-clockwise means PolyArea > 0.
typedef std::vector<SPlan> TPoly;

// 0.5 * sum(x[i] * z[i+1] - x[i+1] * z[i]), taken relative to the first corner; 0 for fewer than 3
// corners.
float PolyArea(const TPoly& p);
// Reverses p when its area is below 0.
void  MakeCcw(TPoly& p);
// Absolute coordinates, for tests only: game code must use the relative clip liftzone_detail::ClipRelative, as BuildZone does.
// The part of in with n.x * x + n.z * z <= d. out is cleared first; a result with fewer than 3
// corners or an area below 1e-8 is left empty.
void  ClipHalfPlane(const TPoly& in, const SPlan& n, float d, TPoly& out);
// Appends the convex pieces of p outside q (both counter-clockwise). With the edges of q as the
// half-planes H1..Hk (inside), piece i is p cut to the inside of H1..H(i-1) and to the outside of Hi.
// A q with fewer than 3 corners removes nothing.
void  SubtractConvex(const TPoly& p, const TPoly& q, std::vector<TPoly>& out);
// p is inside the counter-clockwise q by at least margin from every edge (a negative margin widens
// q). False for a q with fewer than 3 corners.
bool  PointInConvex(const TPoly& q, const SPlan& p, float margin);
// The part of a-b inside the counter-clockwise q, in the direction from a to b; false when that part
// is shorter than 1e-5 (or q has fewer than 3 corners).
bool  SegmentInsideConvex(const SPlan& a, const SPlan& b, const TPoly& q, SPlan& out_a, SPlan& out_b);
// Appends the parts of a-b outside the counter-clockwise q as point pairs, in order from a to b;
// parts shorter than 1e-5 are left out.
void  SegmentOutsideConvex(const SPlan& a, const SPlan& b, const TPoly& q, std::vector<SPlan>& out);

// The seam band b in metres: the plan distance from a coplanar edge at which the wheel no longer
// touches it. Round 2 measured 0.08 m (spec 8.9); 0.10 m covers a wheel sunk up to 14.6 mm, as after a
// short drop and a walk; not after a jump landing (spec 7.3).
const float kSeamBand = 0.10f;

// The numbers of the classifier (spec 7.3): the wheel radius r, the seam band b, the smallest piece
// that is kept (m2) and the most pieces one floor triangle may have.
struct SZoneParams { float wheel_radius, seam_band, min_piece_area; unsigned max_pieces; };
// { 0.35, kSeamBand, 0.0025, 512 }.
SZoneParams DefaultZoneParams();
// The sink e = r - sqrt(r*r - b*b): the depth by which the wheel sinks so that it reaches b in plan
// beyond a coplanar edge.
float Sink(const SZoneParams& p);
// The plan polygon (counter-clockwise) that holds every point P of a floor at floor_y whose wheel
// centre P + (0, r - e, 0) comes closer than r to t (spec 7.2, step 3): the part of t between the
// heights floor_y - e and floor_y + 2r - e, its plan hull grown by the reach rho, with edges across
// the corners so that neighbouring edge directions differ by at most 45 degrees, and grown by 1 mm more
// so that the float corners of the result stay outside the true border. False when t cannot touch the
// wheel over that floor.
bool  Footprint(const STri& t, float floor_y, const SZoneParams& p, TPoly& out);

// The zone of one floor triangle: its height, its convex pieces fanned into triangles (3 points per
// triangle) and its outline (2 points per segment). overflow: the triangle had more than max_pieces
// pieces and is dropped (tris and lines are empty). pieces: the number of convex pieces.
struct SZoneMesh { float y; std::vector<SPlan> tris; std::vector<SPlan> lines; unsigned pieces; bool overflow; };
// The zone of floor (spec 7.2): its plan polygon minus the footprints of others. floor must be
// ExactFlatUp; others never holds the floor itself, and a copy of the floor in others (SameFace) is
// skipped. Each intruder counts once: a triangle of others that is SameFace with an earlier one is
// skipped (ruling R12). An intruder is skipped when all three corners of
// the floor, lifted by r - e, are on the negative side of its plane. A floor whose plan polygon is
// smaller than min_piece_area has no zone (no triangles, no lines).
// lower: the number of leading triangles of others whose id is smaller than floor's (the caller hands
// others in ascending id order). The overlap with a plane twin is drawn once, by the triangle with the
// smaller id: a twin among the first lower triangles has its ordinary footprint (its plan grown by b), so
// floor leaves the overlap to it; a later twin has three footprints instead, one per edge u-v: the
// segment grown by b (+1 mm), limited to the edge's outer side less 1 mm (relative to u). So floor keeps
// the overlap and loses only the band outside the twin's edges.
void  BuildZone(const STri& floor, const STri* others, size_t count, size_t lower, const SZoneParams& p, SZoneMesh& out);
// The point rule (spec 7.1, R3) at foot, a point on floor: for C = foot + (0, r - e, 0), every
// triangle of others with C on the non-negative side of its plane is at least r from C. others never
// holds the floor itself, and a copy of the floor in others (SameFace) is skipped. A triangle of others
// that is ExactFlatUp at floor's float height (not a copy) is skipped where foot's plan point lies
// strictly inside its plan triangle (every edge's side value above 0, relative to the edge's first
// corner): the collider gives it the floor's own face contact there. Elsewhere it counts as any other.
// No overlap test and no id order here: this is the physics' point rule.
bool  CleanPoint(const SVec& foot, const STri& floor, const STri* others, size_t count, const SZoneParams& p);

}
}
