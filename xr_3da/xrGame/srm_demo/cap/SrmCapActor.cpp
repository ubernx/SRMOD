// The actor sample and the physics step count of the game capture (SrmCapWorld.h; spec C.7.8, D.4, E.6a ACTOR).

#include "stdafx.h"
#include "SrmCapWorld.h"

#include "../../Level.h"
#include "../../Actor.h"
#include "../../ActorCondition.h"
#include "../../Inventory.h"
#include "../../inventory_item.h"
#include "../../inventory_space.h"
#include "../../Weapon.h"
#include "../../WeaponMagazined.h"
#include "../../WeaponAmmo.h"
#include "../../CharacterPhysicsSupport.h"
#include "../../PHMovementControl.h"
#include "../../PHWorld.h"
#include "../../HUDManager.h"
#include "../../UI.h"
#include "../../ui/UIInventoryWnd.h"
#include "../../ui/UIPdaWnd.h"
#include "../../ui/UITalkWnd.h"
#include "../../ui/UITradeWnd.h"
#include "../../ui/UICarBodyWnd.h"
#include "../../../CameraBase.h"

namespace srmd {

namespace cap_actor {		// helpers of this file (C.1: one unit, a namespace per file)

// The kind of the open dialog (ACTOR SLOW): 0 none, 1 inventory, 2 PDA, 3 talk, 4 trade, 5 loot, 6 another one.
u32 DialogKind()
{
	CUIDialogWnd* d = HUD().GetUI() ? HUD().GetUI()->MainInputReceiver() : 0;
	if (!d)
		return 0;
	if (smart_cast<CUIInventoryWnd*>(d))
		return 1;
	if (smart_cast<CUIPdaWnd*>(d))
		return 2;
	if (smart_cast<CUITalkWnd*>(d))
		return 3;
	if (smart_cast<CUITradeWnd*>(d))
		return 4;
	if (smart_cast<CUICarBodyWnd*>(d))
		return 5;
	return 6;
}

// CWeapon::GetAmmoCurrent counted the same way, without its cache: that getter stores the frame and the count in
// mutable members, and a count at hook 3, before the game's update of the frame, would hide a change of the inventory
// later in the frame from the game's own reads (HUD, scripts) until the next change (review w1-laned-r1 A2, R5).
// The magazine plus the boxes of the weapon's ammunition types on the belt and in the backpack, 10 times a second.
int AmmoTotal(CInventory& inventory, const CWeapon& w)
{
	int n = w.GetAmmoElapsed();
	for (u32 i = 0; i < w.m_ammoTypes.size(); ++i) {
		LPCSTR type = *w.m_ammoTypes[i];
		for (int list = 0; list < 2; ++list) {
			const TIItemContainer& items = list ? inventory.m_ruck : inventory.m_belt;
			for (TIItemContainer::const_iterator it = items.begin(); it != items.end(); ++it) {
				CWeaponAmmo* box = (*it)->cast_weapon_ammo();
				if (box && !xr_strcmp(box->cNameSect(), type))
					n += box->m_boxCurr;
			}
		}
	}
	return n;
}

}	// namespace cap_actor

void CSrmGameCapture::SampleActor(SSrmActorSample& out, BOOL slow)
{
	memset(&out, 0, sizeof(out));
	// The actor when he is the current entity; no cast at 144 Hz.
	CActor* a = g_pGameLevel ? Actor() : 0;
	if (!a || Level().CurrentEntity() != static_cast<CObject*>(a))
		return;
	out.present = 1;
	out.position = a->Position();
	CCharacterPhysicsSupport* support = a->character_physics_support();
	if (support && support->movement())
		support->movement()->GetCharacterVelocity(out.velocity);
	else
		out.velocity.set(0.f, 0.f, 0.f);
	// The angles of the active camera object, not of the device camera (E.6a ACTOR A, words 6 and 7).
	CCameraBase* camera = a->cam_Active();
	if (camera) {
		out.cam_yaw = camera->yaw;
		out.cam_pitch = camera->pitch;
	}
	out.state_real = a->get_mstate();
	out.state_wishful = a->get_mstate_wishful();
	out.flags = (a->g_Alive() ? 2u : 0u) | (a->Holder() ? 4u : 0u) | (camera && camera == a->cam_FirstEye() ? 8u : 0u);
	if (!slow)
		return;

	CActorCondition& c = a->conditions();
	out.health = a->GetfHealth();
	out.power = c.GetPower();
	out.radiation = c.GetRadiation();
	out.psy = c.GetPsyHealth();
	out.bleeding = c.BleedingSpeed();
	out.satiety = c.GetSatiety();
	PIItem outfit = a->inventory().ItemFromSlot(OUTFIT_SLOT);
	out.armour = outfit ? outfit->GetCondition() : 0.f;
	out.slot = a->inventory().GetActiveSlot();
	PIItem active = a->inventory().ActiveItem();
	if (active) {
		out.active_section[cap::CopyName(active->object().cNameSect().c_str(), out.active_section, sizeof(out.active_section) - 1)] = 0;
		CWeapon* w = active->cast_weapon();
		if (w) {
			out.ammo_magazine = (u32)w->GetAmmoElapsed();
			out.ammo_total = (u32)cap_actor::AmmoTotal(a->inventory(), *w);
			out.zoom = w->IsZoomed() ? 1 : 0;
			CWeaponMagazined* m = smart_cast<CWeaponMagazined*>(w);
			const int queue = m ? m->GetQueueSize() : 0;
			out.fire_mode = queue > 0 ? (u32)queue : 0;		// -1: no limit, written as 0
		}
	}
	out.item_count = (u32)a->inventory().m_all.size();
	out.money = a->get_money();
	out.weight = a->inventory().TotalWeight();
	out.dialog_kind = cap_actor::DialogKind();
}

u32 CSrmGameCapture::PhysSteps()
{
	return ph_world ? (u32)ph_world->m_steps_num : 0;
}

}	// namespace srmd
