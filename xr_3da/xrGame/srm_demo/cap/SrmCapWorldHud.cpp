// The HUD model of the game capture (SrmCapWorld.h; spec D.5 "Camera", E.6a CAM HUDSET to HUDT): one WF_HUD fact per
// call, at most 144 per second (the recorder's gate).

#include "stdafx.h"
#include "SrmCapWorld.h"

#include "../../Level.h"
#include "../../Actor.h"
#include "../../Inventory.h"
#include "../../inventory_item.h"
#include "../../HudItem.h"
#include "../../WeaponHUD.h"
#include "../../../CustomHUD.h"

extern ENGINE_API float psHUD_FOV;

namespace srmd {
namespace cap {

SRMD_CAP_ROB(RHudSection, CHudItem, shared_str, hud_sect)

namespace cap_hud {		// helpers of this file (C.1: one unit, a namespace per file)

// The visual of a HUD section, read from the configuration only when the section changes.
const void* s_hud_section = 0;
char s_hud_visual[kWfNameMax];
u8 s_hud_visual_len = 0;

}	// namespace cap_hud
}	// namespace cap

void CSrmGameCapture::SampleHud(ISrmSampleOut& out)
{
	using namespace cap;
	using namespace cap::cap_hud;
	const u32 bytes = sizeof(SWfHud) + kWfMaxBlends * sizeof(SWfBlend);
	u8* const buffer = (u8*)out.Reserve(WF_HUD, bytes);
	if (!buffer)
		return;
	SWfHud& h = *(SWfHud*)buffer;
	memset(&h, 0, sizeof(h));
	h.time_global = Device.dwTimeGlobal;
	h.hud_fov = psHUD_FOV;

	// The actor when he is the current entity; no cast at 144 Hz.
	CActor* actor = g_pGameLevel ? Actor() : 0;
	if (actor && Level().CurrentEntity() != static_cast<CObject*>(actor))
		actor = 0;
	// Outside of the first person the game draws no HUD model (CHUDManager::Render_Last asks HUDview). The item's own flag
	// follows only at the actor's next scheduled update: at his death the camera is metres away in the first frame, and
	// the model still stands at his eye.
	if (actor && !actor->HUDview())
		actor = 0;
	PIItem item = actor ? actor->inventory().ActiveItem() : 0;
	CHudItem* hud = item ? item->cast_hud_item() : 0;
	CWeaponHUD* model = hud && hud->GetHUDmode() ? hud->GetHUD() : 0;
	if (model && model->Visual()) {
		h.flags = WHF_EXISTS;
		if (psHUD_Flags.is(HUD_WEAPON) && !model->IsHidden() && !item->IsHidden())
			h.flags |= WHF_DRAWN;
		const shared_str& section = hud->*Rob(RHudSection());
		h.section_len = CopyName(section.c_str(), h.section, kWfNameMax);
		if (section._get() != s_hud_section) {
			s_hud_section = section._get();
			s_hud_visual_len = 0;
			if (section.size() && pSettings->line_exist(section, "visual"))
				s_hud_visual_len = CopyName(pSettings->r_string(section, "visual"), s_hud_visual, kWfNameMax);
		}
		memcpy(h.visual, s_hud_visual, s_hud_visual_len);
		h.visual_len = s_hud_visual_len;
		// In the space of the device camera of this frame: the HUD position was set from the actor's camera in this
		// frame's update (CHudItem::UpdateCL), before the sample point.
		Fmatrix rel;
		rel.mul_43(Device.mView, model->Transform());
		Rows12(rel, h.rel);
		CKinematics* K = PKinematics(model->Visual());
		h.mask = K ? K->LL_GetBonesVisible() : 0;
		CKinematicsAnimated* A = PKinematicsAnimated(model->Visual());
		if (A && g_world_tick_for_hud) {
			h.flags |= WHF_TICK;
			h.update_time = A->*Rob(RUpdateTime());
			h.count = CopyBlends(A, (SWfBlend*)(buffer + sizeof(SWfHud)));
		}
	}
	g_world_tick_for_hud = false;
	out.Commit(sizeof(SWfHud) + h.count * sizeof(SWfBlend));
}

}	// namespace srmd
