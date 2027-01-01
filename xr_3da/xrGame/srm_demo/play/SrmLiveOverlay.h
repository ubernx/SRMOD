#pragma once

// What a demo draws with the console variables of now, not with those of the recording: timer, speedometer, position and
// crosshair (design 6.9 with D1, D6, D12, D13, D16, D17). The
// recorded commands of groups 11, 12, 13 are never drawn; the lists built here stand in for them. Include it after the
// engine's stdafx.h. Main thread only, inside a scene.

#include "../../../srm_demo/SRMDemoReader.h"
#include "../../../srm_demo/dev/SrmTrueRta.h"
#include "../../../srm_demo/dev/SRMOverlay.h"
#include "../../../srm_demo/overlay/SrmPanelText.h"

namespace srmd { namespace play {

class CSrmPuppet;

// The ray test of the demo's world, for the editor's Pick and the crosshair. The distance to the static geometry, at
// most max_dist; skip_passable: as the game's crosshair sees it.
float RayWorld(const Fvector& origin, const Fvector& dir, float max_dist, bool skip_passable);
// The distance to the sphere of a shown puppet that hangs on nobody, below 0: not hit.
float RayPuppet(const CSrmPuppet& p, const Fvector& origin, const Fvector& dir);

// The lists of one picture, and the fonts and textures that only they name. About 400 KiB.
class CLiveOverlay
{
public:
	struct SPicture
	{
		const srmd::S2DList* list;		// the recorded list of the picture; NULL: none
		u32 width, height;				// of the recorded picture
		u64 t_us;						// the time of everything that is shown (D12)
		u32 groups;						// of the view (bit n: group n)
		bool world;
		const srmd::SRunMark* marks;	// of a lockstep take (SrmTrueRta.h)
		u32 mark_count;
		bool true_rta;
	};
	enum ECrosshair { eCrossNone, eCrossRecorded, eCrossLive };

	CLiveOverlay();

	void			Take		();										// another demo
	void			Build		(ISrmDemoReader& reader, const SPicture& picture);

	// The crosshair stands for every recorded command of group 3 (D1); the overlays are drawn over everything.
	srmd::S2DList	Cross		() const;
	srmd::S2DList	Overlays	() const		{ return m_list.List(); }

	// NULL: not an id of the lists above that the take's dictionary lacks.
	const float*	Font		(u32 id) const;
	const char*		TextureName	(u32 id) const;

	// Of the last Build, for Report and the test command.
	u32				Drawn		() const		{ return m_drawn; }		// bit n: group n has a live overlay
	ECrosshair		Crosshair	() const		{ return m_cross_kind; }
	bool			RecordedFont() const		{ return m_font_state == eFontTake; }
	u64				Time		() const		{ return m_t_us; }

private:
	enum EFont { eFontUnknown, eFontTake, eFontEngine };
	enum { kCrossCmd = 16, kCrossVtx = 128, kNames = 16 };

	bool	Recorded	(ISrmDemoReader& r, u64 t_us, const char* name, bool fallback) const;
	u32		Name		(const char* texture);					// the id of a texture that the take may lack; 0: none
	bool	Font		(ISrmDemoReader& r, const SPicture& p, bool timer, float (&table)[srmd::kFontTableFloats], u32& texture, float& height);
	void	Cross		(ISrmDemoReader& r, const SPicture& p, const srmd::SOverlayState& s);
	bool	Append		(const srmd::S2DCmd& cmd, const srmd::S2DVertex* v);
	void	Panel		(ISrmDemoReader& r, const SPicture& p, const srmd::SOverlayState& s, const srmd::STimerLook& look);
	void	Speed		(ISrmDemoReader& r, const SPicture& p, const srmd::SOverlayState& s, const srmd::SSpeedLook& look);
	void	Position	(ISrmDemoReader& r, const SPicture& p, const srmd::SOverlayState& s, const srmd::SPositionLook& look);

	srmd::SLiveList		m_list;
	srmd::S2DCmd		m_cross_cmd[kCrossCmd];
	srmd::S2DVertex		m_cross_vtx[kCrossVtx];
	u32					m_cross_count, m_cross_vtx_count;
	float				m_cross_table[srmd::kFontTableFloats];	// of a distance text that was not recorded
	bool				m_cross_table_set;
	ECrosshair			m_cross_kind;
	u32					m_drawn;
	u64					m_t_us;

	EFont				m_font_state;							// decided once per take (D6)
	u32					m_take_font, m_take_texture;

	char				m_names[kNames][128];					// only grows: an id never gets another name (D17)
	u32					m_name_count;
};

}}
