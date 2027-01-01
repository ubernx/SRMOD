#pragma once

// Tracers and wallmarks of an open demo (design G.6). Both are functions of the
// demo time. Part of SrmGameUnitPlay.cpp; main thread only.

#include "../../../srm_demo/dev/SrmReaderInterval.h"

namespace srmd { namespace play {

class CShots
{
public:
	CShots();
	// In PlanFrame: the static wallmarks of the renderer become those of t_us. iv NULL: no world is shown, all of them go.
	void			Sync		(const SSrmInterval* iv, u64 t_us);
	// Behind the world and before the 2D lists, as the bullet manager of the game does it.
	void			Draw		(const SSrmInterval* iv, u64 t_us);
	// The next picture builds the marks from nothing.
	void			Reset		()	{ m_built = false; }
	// Nothing is left in the renderer.
	void			Clear		();

	u32				Marks		() const	{ return m_marks; }		// asked for since the list was built
	u32				Marks_us	() const	{ return m_marks_us; }	// the last building
	u32				Tracers		() const	{ return m_tracers; }	// of the last picture

private:
	struct SMarkShader { u32 texture; bool good; ref_shader shader; };

	void			Wipe		();
	void			Mark		(const SSrmWallmark& mark);

	xr_vector<SMarkShader>	m_shader;				// one for each texture of the file that was asked for
	class CDemoTracer*		m_tracer;				// made with the first bullet
	bool			m_built, m_told;
	u32				m_epoch, m_marks, m_large, m_marks_us, m_tracers;
	u64				m_base_us;						// the list was built for this time
	u64				m_until_us, m_newest_us;		// the marks up to here are in it; the time of the last one
};

CShots& Shots();

}}
