#include "stdafx.h"
#include "grenade.h"
#include "PhysicsShell.h"
#include "WeaponHUD.h"
#include "entity.h"
#include "ParticlesObject.h"
#include "actor.h"
#include "inventory.h"
#include "level.h"
#include "xrmessages.h"
#include "xr_level_controller.h"
#include "game_cl_base.h"
#include "../TASEditorHost.h"
#include "tas_editor/TasEdWorld.h"
#include "TasFrozenWindows.h"

int		TasEdSessionRunTick			();		// tas_editor/TasEdSession.cpp: the run's cursor (-1 without a session)

namespace
{
	// TAS editor, frozen world: set while CGrenade::Deactivate throws a primed grenade, for CGrenade::Throw.
	// Only the frozen path reads it; it lives within that one call and is no state of the game.
	bool	s_tas_deactivate_throw	= false;
}

#define GRENADE_REMOVE_TIME		30000
const float default_grenade_detonation_threshold_hit=100;
CGrenade::CGrenade(void) 
{

	m_eSoundCheckout = ESoundTypes(SOUND_TYPE_WEAPON_RECHARGING);
}

CGrenade::~CGrenade(void) 
{
	HUD_SOUND::DestroySound(sndCheckout);
}

void CGrenade::Load(LPCSTR section) 
{
	inherited::Load(section);
	CExplosive::Load(section);

	HUD_SOUND::LoadSound(section,"snd_checkout",sndCheckout,m_eSoundCheckout);

	//////////////////////////////////////
	//время убирания оружия с уровня
	if(pSettings->line_exist(section,"grenade_remove_time"))
		m_dwGrenadeRemoveTime = pSettings->r_u32(section,"grenade_remove_time");
	else
		m_dwGrenadeRemoveTime = GRENADE_REMOVE_TIME;
	m_grenade_detonation_threshold_hit=READ_IF_EXISTS(pSettings,r_float,section,"detonation_threshold_hit",default_grenade_detonation_threshold_hit);
}

void CGrenade::Hit					(SHit* pHDS)
{
	if( ALife::eHitTypeExplosion==pHDS->hit_type && m_grenade_detonation_threshold_hit<pHDS->damage()&&CExplosive::Initiator()==u16(-1)) 
	{
		CExplosive::SetCurrentParentID(pHDS->who->ID());
		Destroy();
	}
	inherited::Hit(pHDS);
}

BOOL CGrenade::net_Spawn(CSE_Abstract* DC) 
{
	m_dwGrenadeIndependencyTime			= 0;
	BOOL ret= inherited::net_Spawn		(DC);
	Fvector box;BoundingBox().getsize	(box);
	float max_size						=max(max(box.x,box.y),box.z);
	box.set								(max_size,max_size,max_size);
	box.mul								(3.f);
	CExplosive::SetExplosionSize		(box);
	m_thrown							= false;
	return								ret;
}

void CGrenade::net_Destroy() 
{
	inherited::net_Destroy				();
	CExplosive::net_Destroy				();
}

void CGrenade::OnH_B_Independent(bool just_before_destroy) 
{
	// TAS editor, frozen world with tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N3): the reject
	// CGrenade::State (MS_HIDDEN) sends for a thrown grenade in place of live's destroy carries the destroy's byte
	// (just_before_destroy), and the actor's reject runs it with TasFrozenDropRejecting set for its id. The grenade is then
	// used up: hidden and ready to destroy as live's destroyed object, so CPhysicItem makes no shell and the actor's reject
	// raises no "fall" notice. Only all three together: every predicted drop is rejecting, and a grenade dropped without
	// a throw (no byte) keeps its shell, its activation and its notice.
	if (just_before_destroy && g_tas_world_frozen && TasFrozenGrenadesActive() && TasFrozenDropRejecting(ID()))
	{
		setVisible					(FALSE);
		setEnabled					(FALSE);
		m_ready_to_destroy			= true;
	}
	inherited::OnH_B_Independent(just_before_destroy);
}

void CGrenade::OnH_A_Independent() 
{
	m_dwGrenadeIndependencyTime			= Level().timeServer();
	inherited::OnH_A_Independent		();	
}

void CGrenade::OnH_A_Chield()
{
	m_dwGrenadeIndependencyTime			= 0;
	m_dwDestroyTime						= 0xffffffff;
	inherited::OnH_A_Chield				();
}

void CGrenade::State(u32 state) 
{
	bool	tas_redraw	= false;	// TAS editor, frozen world: the stand-in shows again after this hide (see MS_HIDDEN)
	switch (state)
	{
	case MS_THREATEN:
		{
			Fvector						C;
			Center						(C);
			PlaySound					(sndCheckout,C);
		}break;
	case MS_HIDDEN:
		{
			// TAS editor, frozen world with tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N3): the
			// stand-in model below is not used; a thrown grenade is used up as live (the block after it).
			const bool	tas_nade	= g_tas_world_frozen && TasFrozenGrenadesActive();
			// TAS editor, frozen world (design 2026-11-27-tas-fire-zoom-prediction, 3.3): a grenade thrown by the
			// frozen world is not used up; the same object stands in for the next one of its section, so nothing
			// moves between ruck and slot and nothing is destroyed (a hide in MS_END after a throw comes here).
			// When it was the last one and live would slot no other grenade (TasEdWorldGrenadeSpent), live's
			// PutNextToSlot empties the hands: its Ruck calls Activate(NO_ACTIVE_SLOT) while the grenade slot is
			// the active one, which leaves the next slot at none (also over a switch to another slot asked for
			// in the throw's end), and the inventory's next Update makes the active slot none as well. The
			// frozen world sets both at once: live's ActiveItem() is already NULL here, its slot being empty.
			// The spent grenade stays in its slot, hidden; nothing moves to the ruck and no item is processed
			// or deactivated, and the pulse of its slot is left out from now on (TasEdWorldGrenadeSlotSpent).
			// Live uses the grenade up only here, at the end of its hide motion, so only here is the slot marked
			// empty (TasEdWorldGrenadeEmptied): a press of the slot's key inside the hide motion still finds the
			// grenade, whose re-activation drops the hide's callback, and a later fire throws it again, a vanilla
			// quirk the frozen world reproduces. When the hide was asked to switch back to the grenade slot from
			// another slot (a press of the slot's key inside the hide motion while another item was in hand),
			// live's next inventory Update makes the now empty slot the active one, which the frozen world, whose
			// spent object is still in that slot, cannot show: the run ends there at the item horizon.
			if(m_thrown && g_tas_world_frozen && !tas_nade)
			{
				m_thrown				= false;
				if (m_pInventory && TasEdWorldGrenadeSpent(this))
				{
					TasEdWorldGrenadeEmptied	(this);
					if (m_pInventory->GetActiveSlot() == GetSlot())
						m_pInventory->SetActiveSlot	(NO_ACTIVE_SLOT);
					else if (m_pInventory->GetNextActiveSlot() == GetSlot())
					{
						string128		reason;
						sprintf_s		(reason, "the last %s is used up as its slot is drawn: the live game changes the item in hand", *cNameSect());
						TasEdWorldStopRun	(reason);
					}
				}
				else if (m_pInventory)
				{
					// Not spent: another grenade of the section remains, and the same object stands in for it.
					// Live's PutNextToSlot leaves the inventory in one end state whatever was asked during the
					// hide (a switch to another slot during MS_END, or the Deactivate that threw it primed), a
					// vanilla quirk the frozen world reproduces: its Ruck calls Activate(NO_ACTIVE_SLOT) only while
					// the grenade slot is the active one; its Slot of the next grenade then calls Activate of the
					// grenade slot, which, with that slot still active, calls Activate() of the next grenade and so
					// draws it; last SetActiveSlot(GetSlot()) makes the grenade slot both the active and the next
					// one. A script's slot pulse switches the active slot already on the hide's first frame
					// (CMissile::OnHiddenItem sets MS_HIDDEN at once, and the inventory's update runs before the
					// hide's event), so here another slot (or none, after a 'nade') is active: nothing is
					// activated or deactivated, the item switched to stays drawn (or the hands stay empty), no
					// longer the active slot, and the next grenade stays hidden in the active grenade slot, so a
					// fire does nothing until a slot key is pressed. The frozen world writes the same slots
					// and, where live draws the next grenade, draws the stand-in after this hide (below).
					tas_redraw				= (m_pInventory->GetActiveSlot() == GetSlot());
					m_pInventory->SetActiveSlot	(GetSlot());
				}
			}
			if(m_thrown && tas_nade)
			{
				// Design 2026-12-08-tas-grenade-prediction, N3: live's block, and in place of DestroyObject the grenade
				// becomes a used-up predicted drop. PutNextToSlot runs as live (the Ruck of this grenade, the Slot of the
				// next one of its section or of the slot's other section, SetActiveSlot; two epoch operations, counted
				// before it). Then the reject live's destroy sends to the owner (xrServer_process_event_destroy.cpp: the id
				// and the byte 1), which the actor's reject takes on the next frame, as live's destroy pack lands: it
				// leaves the inventory there and is parked, hidden and without a shell (OnH_B_Independent). The frozen
				// world destroys nothing: the object and its id stay.
				CObject*	tas_owner	= H_Parent();
				if (m_pInventory && tas_owner && tas_owner == g_actor)
				{
					if (m_pPhysicsShell)	m_pPhysicsShell->Deactivate();
					xr_delete				(m_pPhysicsShell);
					m_dwDestroyTime			= 0xffffffff;
					TasFrozenPlaceOp		();		// the Ruck
					TasFrozenPlaceOp		();		// the Slot
					const u16	tas_owner_id	= tas_owner->ID();
					CInventory*	tas_inv			= m_pInventory;
					PutNextToSlot			();
					PIItem		tas_next		= tas_inv->m_slots[GetSlot()].m_pIItem;
					Msg						("[tas_editor] grenade used tick=%d %s id=%u next=%s id=%u", TasEdSessionRunTick(), *cNameSect(),
											 (u32)ID(), tas_next ? *tas_next->object().cNameSect() : "-",
											 tas_next ? (u32)tas_next->object().ID() : 65535u);
					NET_Packet				P;
					u_EventGen				(P, GE_OWNERSHIP_REJECT, tas_owner_id);
					P.w_u16					(ID());
					P.w_u8					(1);
					u_EventSend				(P);
					TasFrozenDropRequestUsedUp	(this);
				}
				else
				{
					// Never expected (a thrown grenade's drop is refused, TasFrozenDropRefuse): live's block without the
					// destroy, no reject and no request; the grenade is hidden and the prediction says it is not predicted.
					if (m_pPhysicsShell)	m_pPhysicsShell->Deactivate();
					xr_delete				(m_pPhysicsShell);
					m_dwDestroyTime			= 0xffffffff;
					PutNextToSlot			();
					setVisible				(FALSE);
					setEnabled				(FALSE);
					Msg						("[tas_editor] grenade used tick=%d %s id=%u without its owner (inventory=%d parent=%s): not predicted",
											 TasEdSessionRunTick(), *cNameSect(), (u32)ID(), m_pInventory ? 1 : 0,
											 H_Parent() ? *H_Parent()->cName() : "-");
					TasEdWorldNotPredicted	("drop", *cNameSect());
				}
			}
			else if(m_thrown)
			{
				if (m_pPhysicsShell)	m_pPhysicsShell->Deactivate();
				xr_delete				(m_pPhysicsShell);
				m_dwDestroyTime			= 0xffffffff;
				PutNextToSlot			();
				if (Local())			DestroyObject		();
				
			};
		}break;
	};
	inherited::State(state);
	// Live draws the next grenade, a separate object, while the thrown one hides; the stand-in is both, so it is
	// drawn only after its own hide above is done, or the hide would undo the draw.
	if (tas_redraw)
		Activate		();
}
/*
bool CGrenade::Activate() 
{
	Show								();
	return								true;
}

void CGrenade::Deactivate() 
{
	Hide								();
}
*/
void CGrenade::Throw() 
{
	// TAS editor, frozen world (design 2026-11-27-tas-fire-zoom-prediction, 3.3): the frozen CMissile::Throw
	// records the throw; the grenade counts as thrown, and the frozen world counts its use (TasEdWorldGrenadeUsed:
	// the last one of its section empties the hands at the throw's end, or ends the run there when live would
	// slot a grenade of another section).
	// A grenade re-drawn inside its own hide motion after a throw (CGrenade::State, MS_HIDDEN) still has m_thrown
	// set: live uses it up once, at the one MS_HIDDEN that follows, however often it is thrown before, so a throw
	// of it is recorded but not counted a second time. A Deactivate while primed throws as the hands change to
	// what the switch asked for, so the use is told not to log that the hands are empty (s_tas_deactivate_throw).
	// With tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N3) the throw is recorded and the grenade
	// counts as thrown, nothing more: it is used up at its MS_HIDDEN as live (CGrenade::State).
	if (g_tas_world_frozen && TasFrozenGrenadesActive())
	{
		inherited::Throw		();
		m_thrown				= true;
		return;
	}
	if (g_tas_world_frozen)
	{
		const bool again		= m_thrown;
		inherited::Throw		();
		m_thrown				= true;
		if (!again)
			TasEdWorldGrenadeUsed	(this, !s_tas_deactivate_throw);
		return;
	}
	if (!m_fake_missile)
		return;

	CGrenade					*pGrenade = smart_cast<CGrenade*>(m_fake_missile);
	VERIFY						(pGrenade);
	
	if (pGrenade) {
		pGrenade->set_destroy_time(m_dwDestroyTimeMax);
		//установить ID того кто кинул гранату
		pGrenade->SetInitiator( H_Parent()->ID() );
	}
	inherited::Throw			();
	m_fake_missile->processing_activate();//@sliph
	m_thrown = true;
}



void CGrenade::Destroy() 
{
	//Generate Expode event
	Fvector						normal;
	FindNormal					(normal);
	CExplosive::GenExplodeEvent	(Position(), normal);
}



bool CGrenade::Useful()
{
	return (m_dwDestroyTime == 0xffffffff && CExplosive::Useful());
}

void CGrenade::OnEvent(NET_Packet& P, u16 type) 
{
	inherited::OnEvent			(P,type);
	CExplosive::OnEvent			(P,type);
}

void CGrenade::PutNextToSlot()
{
	if (OnClient()) return;
//	Msg ("* PutNextToSlot : %d", ID());	
	VERIFY									(!getDestroy());
	//выкинуть гранату из инвентаря
	NET_Packet						P;
	if (m_pInventory)
	{
		m_pInventory->Ruck					(this);
//.		m_pInventory->SetActiveSlot			(NO_ACTIVE_SLOT);

		this->u_EventGen				(P, GEG_PLAYER_ITEM2RUCK, this->H_Parent()->ID());
		P.w_u16							(this->ID());
		this->u_EventSend				(P);
	}
	else
		Msg ("! PutNextToSlot : m_pInventory = 0");	

	if (smart_cast<CInventoryOwner*>(H_Parent()) && m_pInventory)
	{
		CGrenade *pNext						= smart_cast<CGrenade*>(	m_pInventory->Same(this,true)		);
		if(!pNext) pNext					= smart_cast<CGrenade*>(	m_pInventory->SameSlot(this,true)	);

		VERIFY								(pNext != this);

		if(pNext && m_pInventory->Slot(pNext) ){

			pNext->u_EventGen				(P, GEG_PLAYER_ITEM2SLOT, pNext->H_Parent()->ID());
			P.w_u16							(pNext->ID());
			pNext->u_EventSend				(P);
//			if(IsGameTypeSingle())			
				m_pInventory->SetActiveSlot			(pNext->GetSlot());
		}

		m_thrown				= false;
	}
}

void CGrenade::OnAnimationEnd(u32 state) 
{
	// TAS editor, frozen world (design 2026-11-27-tas-fire-zoom-prediction, 3.3): after a frozen throw the grenade
	// shows again, the bolt's way (CMissile::OnAnimationEnd), instead of MS_HIDDEN, where it would be used up and
	// the next one slotted: the same object stands in for the next grenade of its section. A spent grenade (the
	// last one, and live would slot no other: TasEdWorldGrenadeSpent) goes to MS_HIDDEN as live, which empties
	// the hands (CGrenade::State).
	// With tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N3) the throw's end goes to MS_HIDDEN as
	// vanilla, where the grenade is used up (CGrenade::State).
	if (state == MS_END && m_thrown && g_tas_world_frozen && !TasFrozenGrenadesActive() && !TasEdWorldGrenadeSpent(this))
	{
		m_thrown					= false;
		inherited::OnAnimationEnd	(state);
		return;
	}
	switch(state){
	case MS_END: SwitchState(MS_HIDDEN);	break;
//.	case MS_END: SwitchState(MS_RESTORE);	break;
		default : inherited::OnAnimationEnd(state);
	}
}


void CGrenade::UpdateCL() 
{
	inherited::UpdateCL			();
	CExplosive::UpdateCL		();

	if(!IsGameTypeSingle())	make_Interpolation();
}


bool CGrenade::Action(s32 cmd, u32 flags) 
{
	if(inherited::Action(cmd, flags)) return true;

	switch(cmd) 
	{
	//переключение типа гранаты
	case kWPN_NEXT:
		{
            if(flags&CMD_START) 
			{
				if(m_pInventory)
				{
					TIItemContainer::iterator it = m_pInventory->m_ruck.begin();
					TIItemContainer::iterator it_e = m_pInventory->m_ruck.end();
					for(;it!=it_e;++it) 
					{
						CGrenade *pGrenade = smart_cast<CGrenade*>(*it);
						if(pGrenade && xr_strcmp(pGrenade->cNameSect(), cNameSect())) 
						{
							// TAS editor, frozen world with tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction,
							// N2): the switch runs as live; its Ruck and Slot are two epoch operations and one log line.
							const bool	tas_nade	= g_tas_world_frozen && TasFrozenGrenadesActive();
							if (tas_nade)
							{
								TasFrozenPlaceOp	();		// the Ruck
								TasFrozenPlaceOp	();		// the Slot
							}
							m_pInventory->Ruck(this);
							m_pInventory->SetActiveSlot(NO_ACTIVE_SLOT);
							m_pInventory->Slot(pGrenade);
							if (tas_nade)
								Msg			("[tas_editor] grenade type tick=%d %s id=%u -> %s id=%u epoch=%u", TasEdSessionRunTick(),
											 *cNameSect(), (u32)ID(), *pGrenade->cNameSect(), (u32)pGrenade->ID(), TasFrozenEpoch());
							return true;
						}
					}
					return true;
				}
			}
			return true;
		};
	}
	return false;
}


bool CGrenade::NeedToDestroyObject()	const
{
	if ( IsGameTypeSingle()			) return false;
	if ( Remote()					) return false;
	if ( TimePassedAfterIndependant() > m_dwGrenadeRemoveTime)
		return true;

	return false;
}

ALife::_TIME_ID	 CGrenade::TimePassedAfterIndependant()	const
{
	if(!H_Parent() && m_dwGrenadeIndependencyTime != 0)
		return Level().timeServer() - m_dwGrenadeIndependencyTime;
	else
		return 0;
}

BOOL CGrenade::UsedAI_Locations		()
{
#pragma todo("Dima to Yura : It crashes, because on net_Spawn object doesn't use AI locations, but on net_Destroy it does use them")
	return TRUE;//m_dwDestroyTime == 0xffffffff;
}

void CGrenade::net_Relcase(CObject* O )
{
	CExplosive::net_Relcase(O);
	inherited::net_Relcase(O);
}

void CGrenade::Deactivate			()
{
	//Drop grenade if primed
	m_pHUD->StopCurrentAnimWithoutCallback();
	// TAS editor, frozen world (design 2026-11-27-tas-fire-zoom-prediction, 3.3): there is no fake to test. Past
	// the pin-pull end (MS_READY, MS_THROW), where live has the fake, the primed grenade is thrown as live; in
	// MS_THREATEN live has no fake yet either and nothing is thrown. m_thrown stays set as live, until the hide
	// that follows reaches MS_HIDDEN: there the frozen world clears it without using the grenade up (the same
	// object stands in for the next one of its section), or, for the spent last one, marks its slot empty as
	// live's PutNextToSlot does (CGrenade::State). Until then a press of the slot's key re-draws the thrown
	// grenade in both worlds, and its next throw is not counted again (CGrenade::Throw).
	if (g_tas_world_frozen)
	{
		if (Local() && (GetState() == MS_READY || GetState() == MS_THROW))
		{
			s_tas_deactivate_throw	= true;
			Throw				();
			s_tas_deactivate_throw	= false;
		}
		inherited::Deactivate	();
		return;
	}
	if (Local() && (GetState() == MS_THREATEN || GetState() == MS_READY || GetState() == MS_THROW))
	{
		if (m_fake_missile)
		{
			CGrenade*		pGrenade	= smart_cast<CGrenade*>(m_fake_missile);
			if (pGrenade)
			{
				if (m_pInventory->GetOwner())
				{
					CActor* pActor = smart_cast<CActor*>(m_pInventory->GetOwner());
					if (pActor)
					{
						if (!pActor->g_Alive())
						{
							m_constpower			= false;
							m_fThrowForce			= 0;
						}
					}
					
				}				
				Throw					();
//				m_dwDestroyTime			= 0xffffffff;
			};
		};
	};

	inherited::Deactivate();
}

void CGrenade::GetBriefInfo(xr_string& str_name, xr_string& icon_sect_name, xr_string& str_count)
{
	str_name				= NameShort();
	u32 ThisGrenadeCount	= m_pInventory->dwfGetSameItemCount(*cNameSect(), true);
	string16				stmp;
	sprintf					(stmp, "%d", ThisGrenadeCount);
	str_count				= stmp;
	icon_sect_name			= *cNameSect();
}
