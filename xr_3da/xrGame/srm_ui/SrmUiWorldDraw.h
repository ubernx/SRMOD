#pragma once

// The 3D draw list of the demo editor's world layer: triangles and lines in world space with a
// colour per vertex, in two passes. The see-through pass is drawn without a depth test, the other
// with the depth test against the scene (spec 12, U1); neither writes depth. A renderer draws the
// depth-tested pass first, then the see-through pass, then the 2D lists. Definitions are in
// SrmUiWorldDraw.inl.
//
// Coordinates are the engine's world (x right, y up, z forward, metres); colours are 0xAARRGGBB
// with straight alpha, blended with source alpha and one minus source alpha. Triangles are lists of
// three vertices without indices and without a winding: a renderer draws both sides. A renderer
// cuts the lists into batches of at most ui::kMaxCommandVertices vertices (spec U3).

#include <vector>
#include "SrmUiGeometry.h"
#include "SrmUiTheme.h"

namespace srmui {

struct SWorldVertex { float x, y, z; ui::Color color; };
struct SWorldMark { size_t tris[2], lines[2]; };                                    // how far the four lists of one reach
class CWorldDrawList {                                                              // two triangle lists and two line lists, in world space
public:
	void Clear();
	void Tri(bool see_through, const SVec& a, const SVec& b, const SVec& c, ui::Color color);
	void Quad(bool see_through, const SVec& a, const SVec& b, const SVec& c, const SVec& d, ui::Color color);   // a b c d around the edge
	// A quad with a colour per corner (a ribbon whose colour changes along it).
	void QuadColors(bool see_through, const SVec& a, const SVec& b, const SVec& c, const SVec& d, ui::Color ca, ui::Color cb, ui::Color cc, ui::Color cd);
	void Line(bool see_through, const SVec& a, const SVec& b, ui::Color color);
	// For parts that are drawn aside, to see whether they fit and to put them into another order: the mark of now, and
	// what another list got between two of its marks, behind what is here, each into its own pass.
	SWorldMark Mark() const;
	void Append(const CWorldDrawList& other, const SWorldMark& from, const SWorldMark& to);
	const std::vector<SWorldVertex>& Tris(bool see_through) const; const std::vector<SWorldVertex>& Lines(bool see_through) const;
	size_t VertexCount() const;                                                     // of all four lists
	// For tests: vertices of exactly colour c (alpha included) in a pass's triangles and lines;
	// the bounding box of a pass (both lists; empty when it has none: TRUE when it has vertices).
	size_t CountColor(bool see_through, ui::Color c) const;
	bool PassBounds(bool see_through, SVec& out_min, SVec& out_max) const;
private:
	std::vector<SWorldVertex> m_tris[2], m_lines[2];                                // [0] depth-tested, [1] see-through
};

}
