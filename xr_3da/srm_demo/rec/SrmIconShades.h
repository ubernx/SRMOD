#pragma once

// The shades of the motion icon over time: a cell goes from its old to its new shade in equal steps of the vertex colour
// within half a second. The map of the cells follows the movement state at once.
//
// Pure: no engine header, whole numbers only.

#include "../SrmHudTint.h"

namespace srmd
{

class CIconShades
{
public:
	enum { kFadeMs = 500 };

	CIconShades() : m_cell(), m_colours(), m_t(), m_state(-1), m_rest(false), m_drawn(0), m_made(0) {}

	// The vertex colours of all tiles, NULL for a state that does not exist. now_ms: any clock that goes on by itself.
	const uint32_t* Colours(int state, const SHudTint& t, uint64_t now_ms)
	{
		if (!HudTintMap(state))
			return nullptr;
		// Nobody saw the old shades when the icon was not drawn for so long.
		const bool jump = !m_made || now_ms < m_drawn || now_ms - m_drawn > kFadeMs;
		if (m_rest && !jump && state == m_state && t.first == m_t.first && t.second == m_t.second && t.second_on == m_t.second_on)
		{
			m_drawn = now_ms;
			return m_colours;
		}
		bool changed = state != m_state;
		m_rest = true;
		m_t = t;
		m_state = state;
		m_drawn = now_ms;
		for (int i = 0; i < kHudTintCells; i++)
		{
			SCell& c = m_cell[i];
			const int to = HudTintShade(t, i) * kHudTintStep;
			if (to != c.to)
			{
				c.from = c.shown;
				c.to = to;
				c.start = now_ms;
			}
			const int shown = jump ? c.to : c.At(now_ms);
			if (jump)
				c.from = c.to;
			changed |= shown != c.shown;
			c.shown = shown;
			m_rest &= shown == c.to;
		}
		if (changed || !m_made)
			Make();
		return m_colours;
	}

	uint32_t Made() const { return m_made; }		// how often the table was made

private:
	struct SCell
	{
		int			from, to, shown;		// steps of the vertex colour from the middle shade
		uint64_t	start;

		int At(uint64_t now) const
		{
			const int way = to > from ? to - from : from - to;
			if (!way || now - start >= kFadeMs)
				return to;
			const int done = 1 + int(uint32_t(now - start) * uint32_t(way) / kFadeMs);
			return to > from ? from + done : from - done;
		}
	};

	void Make()
	{
		for (int i = 0; i < kHudTintTiles; i++)
		{
			const int cell = HudTintCell(m_state, i % kHudTintCols, i / kHudTintCols);
			m_colours[i] = HudTintStepColour(cell < 0 ? 0 : m_cell[cell].shown);
		}
		m_made++;
	}

	SCell		m_cell[kHudTintCells];
	uint32_t	m_colours[kHudTintTiles];
	SHudTint	m_t;						// of the last call, with m_state
	int			m_state;
	bool		m_rest;						// every cell has come to its shade
	uint64_t	m_drawn;					// when Colours was called last
	uint32_t	m_made;
};

} // namespace srmd
