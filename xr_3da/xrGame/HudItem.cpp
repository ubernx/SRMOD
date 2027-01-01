//////////////////////////////////////////////////////////////////////
// HudItem.cpp: класс родитель для всех предметов имеющих
//				собственный HUD (CWeapon, CMissile etc)
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "HudItem.h"
#include "physic_item.h"
#include "WeaponHUD.h"
#include "actor.h"
#include "actoreffector.h"
#include "Missile.h"
#include "xrmessages.h"
#include "level.h"
#include "inventory.h"
#include "../CameraBase.h"
#include "../Strafebot.h"
#include "../srm_demo/SRMDemo.h"


CHudItem::CHudItem(void)
{
	m_pHUD				= NULL;
	SetHUDmode			(FALSE);
	m_dwStateTime		= 0;
	m_bRenderHud		= true;

	m_bInertionEnable	= true;
	m_bInertionAllow	= true;
}

// tas_strafebot_smoothcam: the origin shift the inertion put into the HUD transform on the last update, and the
// shift a second inertion state fed with the smooth view direction gives (UpdateHudInertion), for the item that
// ran that update last (like m_last_dir, the state is one for the whole game, not per item; only the active item
// is in HUD mode). A swapped render of that item puts the second shift in place of the first (renderable_Render).
// They live here and not in CHudItem so that the class layout, which the editor savestate checks, stays as it is.
static const CHudItem*	s_smoothcam_shift_owner	= NULL;
static Fvector			s_smoothcam_shift_game	= {0,0,0};
static Fvector			s_smoothcam_shift_view	= {0,0,0};

CHudItem::~CHudItem(void)
{
	xr_delete			(m_pHUD);
}

DLL_Pure *CHudItem::_construct	()
{
	m_object			= smart_cast<CPhysicItem*>(this);
	VERIFY				(m_object);

	m_item				= smart_cast<CInventoryItem*>(this);
	VERIFY				(m_item);

	return				(m_object);
}

void CHudItem::Load(LPCSTR section)
{
	//загрузить hud, если он нужен
	if(pSettings->line_exist(section,"hud"))
		hud_sect		= pSettings->r_string		(section,"hud");

	if(*hud_sect){
		m_pHUD			= xr_new<CWeaponHUD> (this);
		m_pHUD->Load	(*hud_sect);
		if(pSettings->line_exist(*hud_sect, "allow_inertion")) 
			m_bInertionAllow = !!pSettings->r_bool(*hud_sect, "allow_inertion");
	}else{
		m_pHUD = NULL;
		//если hud не задан, но задан слот, то ошибка
		R_ASSERT2(item().GetSlot() == NO_ACTIVE_SLOT, "active slot is set, but hud for food item is not available");
	}

	m_animation_slot	= pSettings->r_u32(section,"animation_slot");
}

void CHudItem::net_Destroy()
{
	if(m_pHUD)
		m_pHUD->net_DestroyHud	();

	SetHUDmode			(FALSE);
	m_dwStateTime		= 0;
}

void CHudItem::PlaySound	(HUD_SOUND& hud_snd, const Fvector& position)
{
	HUD_SOUND::PlaySound	(hud_snd, position, object().H_Root(), !!GetHUDmode());
}

BOOL  CHudItem::net_Spawn	(CSE_Abstract* DC) 
{
	return TRUE;
}

void CHudItem::renderable_Render()
{
	UpdateXForm	();
	BOOL _hud_render			= ::Render->get_HUD() && GetHUDmode();
	if(_hud_render && !m_pHUD->IsHidden() && !item().IsHidden()){ 
		// HUD render
		if(m_bRenderHud){
			// tas_strafebot_smoothcam: during a swapped render the view is turned about the camera position, and
			// the HUD model, placed from the gameplay camera, is turned with it for the render only (the fire point
			// and the shell point read m_pHUD->Transform(), which stays as it is). Both renderers copy the matrix
			// when the visual is added (r__dsgraph_build.cpp), so one static matrix serves every call and the
			// renderer's pointer to it never dangles.
			static Fmatrix	smoothcam_xform;
			Fmatrix			smoothcam_turn;
			if (StrafebotSmoothCamRenderXform(smoothcam_turn)){
				smoothcam_xform.mul_43		(smoothcam_turn, m_pHUD->Transform());
				// The inertion sway: the turned transform carries the turned shift of the gameplay direction's
				// lag, which would swing the weapon with the bot's steps while the view stays still. It is taken
				// out and the shift of the smooth direction's lag put in (UpdateHudInertion).
				if (s_smoothcam_shift_owner==this){
					Fvector		turned_shift;
					smoothcam_turn.transform_dir(turned_shift, s_smoothcam_shift_game);
					smoothcam_xform.c.sub		(turned_shift);
					smoothcam_xform.c.add		(s_smoothcam_shift_view);
				}
				::Render->set_Transform		(&smoothcam_xform);
			}else
				::Render->set_Transform		(&m_pHUD->Transform());
			::Render->add_Visual		(m_pHUD->Visual());
		}
	}
	else {
		if (!object().H_Parent() || (!_hud_render && m_pHUD && !m_pHUD->IsHidden() && !item().IsHidden()))
			on_renderable_Render		();
		else
			if (object().H_Parent()) {
				CInventoryOwner	*owner = smart_cast<CInventoryOwner*>(object().H_Parent());
				VERIFY			(owner);
				CInventoryItem	*self = smart_cast<CInventoryItem*>(this);
				if (owner->attached(self))
					on_renderable_Render();
			}
	}
}

bool CHudItem::Action(s32 cmd, u32 flags) 
{
	return false;
}

void CHudItem::SwitchState(u32 S)
{
	if (OnClient()) return;
	SetNextState( S );	// Very-very important line of code!!! :)

	if (object().Local() && !object().getDestroy())	
	{
		// !!! Just single entry for given state !!!
		NET_Packet		P;
		object().u_EventGen		(P,GE_WPN_STATE_CHANGE,object().ID());
		P.w_u8			(u8(S));
		object().u_EventSend		(P);
	}
}

void CHudItem::OnEvent		(NET_Packet& P, u16 type)
{
	switch (type)
	{
	case GE_WPN_STATE_CHANGE:
		{
			u8				S;
			P.r_u8			(S);
			OnStateSwitch	(u32(S));
		}
		break;
	}
}

void CHudItem::OnStateSwitch	(u32 S)
{
	m_dwStateTime = 0;
	SetState( S );
	if(object().Remote()) SetNextState( S );
}


bool CHudItem::Activate() 
{
	if(m_pHUD) 
		m_pHUD->Init();

	Show();
	OnActiveItem ();
	return true;
}

void CHudItem::Deactivate() 
{
	Hide();
	OnHiddenItem ();
}



void CHudItem::UpdateHudPosition	()
{
	if (m_pHUD && GetHUDmode()){
		if(item().IsHidden()) 
			SetHUDmode(FALSE);

		Fmatrix							trans;

		CActor* pActor = smart_cast<CActor*>(object().H_Parent());
		if(pActor){
			pActor->Cameras().camera_Matrix				(trans);
			UpdateHudInertion							(trans);
			UpdateHudAdditonal							(trans);
			m_pHUD->UpdatePosition						(trans);
		}
	}
}

void CHudItem::UpdateHudAdditonal		(Fmatrix& hud_trans)
{
}

void CHudItem::StartHudInertion()
{
	m_bInertionEnable = true;
}
void CHudItem::StopHudInertion()
{
	m_bInertionEnable = false;
}

static const float PITCH_OFFSET_R	= 0.017f;
static const float PITCH_OFFSET_N	= 0.012f;
static const float PITCH_OFFSET_D	= 0.02f;
static const float ORIGIN_OFFSET	= -0.05f;
static const float TENDTO_SPEED		= 5.f;

void CHudItem::UpdateHudInertion		(Fmatrix& hud_trans)
{
	if (s_smoothcam_shift_owner==this)
		s_smoothcam_shift_owner			= NULL;
	if (m_pHUD && m_bInertionAllow && m_bInertionEnable){
		Fmatrix								xform;//,xform_orig; 
		Fvector& origin						= hud_trans.c; 
		xform								= hud_trans;

		static Fvector						m_last_dir={0,0,0};

		// calc difference
		Fvector								diff_dir;
		diff_dir.sub						(xform.k, m_last_dir);

		// clamp by PI_DIV_2
		Fvector last;						last.normalize_safe(m_last_dir);
		float dot							= last.dotproduct(xform.k);
		if (dot<EPS){
			Fvector v0;
			v0.crossproduct			(m_last_dir,xform.k);
			m_last_dir.crossproduct	(xform.k,v0);
			diff_dir.sub			(xform.k, m_last_dir);
		}

		// tend to forward
		m_last_dir.mad	(diff_dir,TENDTO_SPEED*Device.fTimeDelta);
		origin.mad		(diff_dir,ORIGIN_OFFSET);

		// pitch compensation
		float pitch		= angle_normalize_signed(xform.k.getP());
		origin.mad		(xform.k,	-pitch * PITCH_OFFSET_D);
		origin.mad		(xform.i,	-pitch * PITCH_OFFSET_R);
		origin.mad		(xform.j,	-pitch * PITCH_OFFSET_N);

		// calc moving inertion

		// tas_strafebot_smoothcam: the same inertion run a second time, on its own state, for the smooth view
		// direction (the gameplay direction turned by the render offset about the world up axis; the pitch is
		// the same, so the pitch compensation is too). With the offset 0 (always, while the variable is off) it
		// takes the gameplay state and shift as they are, so a swap starts from the gameplay state, also on the
		// next hop after the offset has gone back to 0 (the turned state would otherwise still carry the old turn).
		// Only a swapped render reads its result; the HUD transform keeps the gameplay shift.
		s_smoothcam_shift_owner			= this;
		s_smoothcam_shift_game.mul		(diff_dir,ORIGIN_OFFSET);
		{
			static Fvector					smooth_last_dir={0,0,0};

			const float						offset		= StrafebotSmoothCamHudOffset();
			if (offset==0.f){
				smooth_last_dir				= m_last_dir;
				s_smoothcam_shift_view		= s_smoothcam_shift_game;
			}else{
				Fvector							smooth_k	= xform.k;
				Fmatrix							turn;
				turn.rotateY					(offset);
				turn.transform_dir				(smooth_k);

				Fvector							smooth_diff;
				smooth_diff.sub					(smooth_k, smooth_last_dir);

				Fvector smooth_last;			smooth_last.normalize_safe(smooth_last_dir);
				float smooth_dot				= smooth_last.dotproduct(smooth_k);
				if (smooth_dot<EPS){
					Fvector v0;
					v0.crossproduct				(smooth_last_dir,smooth_k);
					smooth_last_dir.crossproduct(smooth_k,v0);
					smooth_diff.sub				(smooth_k, smooth_last_dir);
				}

				smooth_last_dir.mad				(smooth_diff,TENDTO_SPEED*Device.fTimeDelta);
				s_smoothcam_shift_view.mul		(smooth_diff,ORIGIN_OFFSET);
			}
		}

		// srm demos: the same once more for the smooth view as it would be with the variable on, which a demo records
		// beside the view drawn (StrafebotSmoothCamDemoOffset). The demo has the HUD model in the space of the game's camera
		// with the gameplay shift; when it shows that view it moves the model by the view's shift in the space of the
		// turned camera, less the gameplay shift in the space of the game's camera (SRMDemoNoteViewHud, the render takes it).
		if (g_srm_demo_on){
			static Fvector					demo_last_dir={0,0,0};

			const float						demo_offset	= StrafebotSmoothCamDemoOffset();
			Fvector							hud_shift;
			hud_shift.set					(0.f,0.f,0.f);
			if (demo_offset==0.f){
				demo_last_dir				= m_last_dir;
			}else{
				Fmatrix							turn;
				turn.rotateY					(demo_offset);
				Fvector							demo_i		= xform.i;
				Fvector							demo_j		= xform.j;
				Fvector							demo_k		= xform.k;
				turn.transform_dir				(demo_i);
				turn.transform_dir				(demo_j);
				turn.transform_dir				(demo_k);

				Fvector							demo_diff;
				demo_diff.sub					(demo_k, demo_last_dir);

				Fvector demo_last;				demo_last.normalize_safe(demo_last_dir);
				if (demo_last.dotproduct(demo_k)<EPS){
					Fvector v0;
					v0.crossproduct				(demo_last_dir,demo_k);
					demo_last_dir.crossproduct	(demo_k,v0);
					demo_diff.sub				(demo_k, demo_last_dir);
				}

				demo_last_dir.mad				(demo_diff,TENDTO_SPEED*Device.fTimeDelta);
				Fvector							demo_shift;
				demo_shift.mul					(demo_diff,ORIGIN_OFFSET);
				hud_shift.set					(demo_shift.dotproduct(demo_i) - s_smoothcam_shift_game.dotproduct(xform.i),
												 demo_shift.dotproduct(demo_j) - s_smoothcam_shift_game.dotproduct(xform.j),
												 demo_shift.dotproduct(demo_k) - s_smoothcam_shift_game.dotproduct(xform.k));
			}
			SRMDemoNoteViewHud				(hud_shift);	// srm demo: the HUD model of the smooth view
		}
	}
}

void CHudItem::UpdateCL()
{
	m_dwStateTime += Device.dwTimeDelta;

	if(m_pHUD) m_pHUD->Update();
	UpdateHudPosition	();
}

void CHudItem::OnH_A_Chield		()
{
	SetHUDmode		(FALSE);

	if (m_pHUD) {
		if(Level().CurrentEntity() == object().H_Parent() && smart_cast<CActor*>(object().H_Parent()))
			m_pHUD->Visible(true);
		else
			m_pHUD->Visible(false);
	}
}

void CHudItem::OnH_B_Chield		()
{
	OnHiddenItem ();
}

void CHudItem::OnH_B_Independent	(bool just_before_destroy)
{
	SetHUDmode				(FALSE);

	if (m_pHUD)
		m_pHUD->Visible		(false);
	
	StopHUDSounds			();

	UpdateXForm				();
}

void CHudItem::OnH_A_Independent	()
{
}
void CHudItem::animGet	(MotionSVec& lst, LPCSTR prefix)
{
	const MotionID		&M = m_pHUD->animGet(prefix);
	if (M)				lst.push_back(M);
	for (int i=0; i<MAX_ANIM_COUNT; ++i)
	{
		string128		sh_anim;
		sprintf			(sh_anim,"%s%d",prefix,i);
		const MotionID	&M = m_pHUD->animGet(sh_anim);
		if (M)			lst.push_back(M);
	}
	R_ASSERT2			(!lst.empty(),prefix);
}
