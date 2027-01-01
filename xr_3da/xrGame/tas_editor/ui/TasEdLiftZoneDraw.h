#pragma once

// The elevator zone's part of the world draw list (spec 12): the zone mesh of one floor triangle as
// a translucent fill and an outline, within a budget of vertices. Definitions are in
// TasEdLiftZoneDraw.inl.

#include "../core/TasEdLiftZone.h"
#include "TasEdWorldDraw.h"

namespace tased {

struct SLiftZoneBudget { size_t tri_vertices, line_vertices; };      // what is still free

// Adds the whole mesh or nothing; false when the budget does not hold it (the outline's vertices
// count twice with see_through_outline). The fill and the outline go into the depth-tested pass; with
// see_through_outline the outline also goes, fainter, into the see-through pass (the editor).
bool AppendLiftZone(CWorldDrawList& list, const liftzone::SZoneMesh& mesh, bool see_through_outline, SLiftZoneBudget& budget);

}
