// Definitions of SrmUiWorldDraw.h. Compiled once per program: by the game module through
// SrmUiUnit.cpp, by a standalone tool through its only source file.

#include "SrmUiWorldDraw.h"

namespace srmui {

namespace world_draw_detail {
inline SWorldVertex Vertex(const SVec& p, ui::Color c) { SWorldVertex v = { p.x, p.y, p.z, c }; return v; }
}

void CWorldDrawList::Clear()
{
	for (int k = 0; k < 2; ++k) { m_tris[k].clear(); m_lines[k].clear(); }
}

void CWorldDrawList::Tri(bool see_through, const SVec& a, const SVec& b, const SVec& c, ui::Color color)
{
	if ((color >> 24) == 0) return;
	std::vector<SWorldVertex>& t = m_tris[see_through ? 1 : 0];
	t.push_back(world_draw_detail::Vertex(a, color)); t.push_back(world_draw_detail::Vertex(b, color)); t.push_back(world_draw_detail::Vertex(c, color));
}

void CWorldDrawList::Quad(bool see_through, const SVec& a, const SVec& b, const SVec& c, const SVec& d, ui::Color color)
{
	QuadColors(see_through, a, b, c, d, color, color, color, color);
}

void CWorldDrawList::QuadColors(bool see_through, const SVec& a, const SVec& b, const SVec& c, const SVec& d, ui::Color ca, ui::Color cb, ui::Color cc, ui::Color cd)
{
	using world_draw_detail::Vertex;
	if ((ca >> 24) == 0 && (cb >> 24) == 0 && (cc >> 24) == 0 && (cd >> 24) == 0) return;
	std::vector<SWorldVertex>& t = m_tris[see_through ? 1 : 0];
	t.push_back(Vertex(a, ca)); t.push_back(Vertex(b, cb)); t.push_back(Vertex(c, cc));
	t.push_back(Vertex(a, ca)); t.push_back(Vertex(c, cc)); t.push_back(Vertex(d, cd));
}

void CWorldDrawList::Line(bool see_through, const SVec& a, const SVec& b, ui::Color color)
{
	if ((color >> 24) == 0) return;
	std::vector<SWorldVertex>& l = m_lines[see_through ? 1 : 0];
	l.push_back(world_draw_detail::Vertex(a, color)); l.push_back(world_draw_detail::Vertex(b, color));
}

SWorldMark CWorldDrawList::Mark() const
{
	const SWorldMark m = { { m_tris[0].size(), m_tris[1].size() }, { m_lines[0].size(), m_lines[1].size() } };
	return m;
}

void CWorldDrawList::Append(const CWorldDrawList& other, const SWorldMark& from, const SWorldMark& to)
{
	for (int k = 0; k < 2; ++k)
	{
		m_tris[k].insert(m_tris[k].end(), other.m_tris[k].begin() + from.tris[k], other.m_tris[k].begin() + to.tris[k]);
		m_lines[k].insert(m_lines[k].end(), other.m_lines[k].begin() + from.lines[k], other.m_lines[k].begin() + to.lines[k]);
	}
}

const std::vector<SWorldVertex>& CWorldDrawList::Tris(bool see_through) const { return m_tris[see_through ? 1 : 0]; }
const std::vector<SWorldVertex>& CWorldDrawList::Lines(bool see_through) const { return m_lines[see_through ? 1 : 0]; }
size_t CWorldDrawList::VertexCount() const { return m_tris[0].size() + m_tris[1].size() + m_lines[0].size() + m_lines[1].size(); }

size_t CWorldDrawList::CountColor(bool see_through, ui::Color c) const
{
	size_t n = 0;
	const std::vector<SWorldVertex>* lists[2] = { &m_tris[see_through ? 1 : 0], &m_lines[see_through ? 1 : 0] };
	for (int l = 0; l < 2; ++l) for (size_t i = 0; i < lists[l]->size(); ++i) if ((*lists[l])[i].color == c) ++n;
	return n;
}

bool CWorldDrawList::PassBounds(bool see_through, SVec& out_min, SVec& out_max) const
{
	bool any = false;
	const std::vector<SWorldVertex>* lists[2] = { &m_tris[see_through ? 1 : 0], &m_lines[see_through ? 1 : 0] };
	for (int l = 0; l < 2; ++l)
		for (size_t i = 0; i < lists[l]->size(); ++i)
		{
			const SWorldVertex& v = (*lists[l])[i];
			if (!any) { out_min.x = out_max.x = v.x; out_min.y = out_max.y = v.y; out_min.z = out_max.z = v.z; any = true; continue; }
			if (v.x < out_min.x) out_min.x = v.x; if (v.x > out_max.x) out_max.x = v.x;
			if (v.y < out_min.y) out_min.y = v.y; if (v.y > out_max.y) out_max.y = v.y;
			if (v.z < out_min.z) out_min.z = v.z; if (v.z > out_max.z) out_max.z = v.z;
		}
	return any;
}

}
