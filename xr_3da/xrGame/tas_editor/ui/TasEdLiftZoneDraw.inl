// Definitions of TasEdLiftZoneDraw.h. Compiled once per program: by the game module through
// TasEdFrontendUnit.cpp, by a standalone tool through its source file.

#include "TasEdLiftZoneDraw.h"

namespace tased {

bool AppendLiftZone(CWorldDrawList& list, const liftzone::SZoneMesh& mesh, bool see_through_outline, SLiftZoneBudget& budget)
{
	const size_t tri_vertices = mesh.tris.size(), line_vertices = mesh.lines.size() * (see_through_outline ? 2 : 1);
	if (tri_vertices > budget.tri_vertices || line_vertices > budget.line_vertices) return false;
	const ui::Color fill = ui::WithAlpha(ui::kWorldLiftZone, ui::kWorldLiftZoneFill), edge = ui::WithAlpha(ui::kWorldLiftZone, ui::kWorldLiftZoneEdge),
		faint = ui::WithAlpha(ui::kWorldLiftZone, ui::kWorldLiftZoneSeeThrough);
	for (size_t i = 0; i + 2 < mesh.tris.size(); i += 3)
	{
		const SVec a = { mesh.tris[i].x, mesh.y, mesh.tris[i].z }, b = { mesh.tris[i + 1].x, mesh.y, mesh.tris[i + 1].z }, c = { mesh.tris[i + 2].x, mesh.y, mesh.tris[i + 2].z };
		list.Tri(false, a, b, c, fill);
	}
	for (size_t i = 0; i + 1 < mesh.lines.size(); i += 2)
	{
		const SVec a = { mesh.lines[i].x, mesh.y, mesh.lines[i].z }, b = { mesh.lines[i + 1].x, mesh.y, mesh.lines[i + 1].z };
		list.Line(false, a, b, edge);
		if (see_through_outline) list.Line(true, a, b, faint);
	}
	budget.tri_vertices -= tri_vertices; budget.line_vertices -= line_vertices;
	return true;
}

}
