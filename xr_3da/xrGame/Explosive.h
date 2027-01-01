// Explosive.h: интерфейс для взврывающихся объектов
//
//////////////////////////////////////////////////////////////////////

#pragma once

#define SND_RIC_COUNT 5

#include "../Render.h"
#include "../feel_touch.h"
#include "inventory_item.h"
#include "ai_sounds.h"
#include "script_export_space.h"
#include "DamageSource.h"
#include "wallmark_manager.h"
#include "ParticlesObject.h"
class IRender_Light;
class CActor;
DEFINE_VECTOR(CPhysicsShellHolder*,BLASTED_OBJECTS_V,BLASTED_OBJECTS_I);
class CExplosive : 
	public IDamageSource
{
private:
	collide::rq_results			rq_storage;

public:
								CExplosive(void);
	virtual						~CExplosive(void);

	virtual void 				Load(LPCSTR section);
	virtual void				Load(CInifile *ini,LPCSTR section);

	virtual void 				net_Destroy		();
	virtual void				net_Relcase		(CObject* O);
	virtual void 				UpdateCL();

private:
	virtual void 				Explode();
public:
	virtual void 				ExplodeParams	(const Fvector& pos, const Fvector& dir);

	static float 				ExplosionEffect	(collide::rq_results& storage,CExplosive*exp_obj,CPhysicsShellHolder*blasted_obj,  const Fvector &expl_centre, const float expl_radius);


	virtual void 				OnEvent (NET_Packet& P, u16 type) ;//{inherited::OnEvent( P, type);}
	virtual void				OnAfterExplosion();
	virtual void				OnBeforeExplosion();
	virtual void 				SetCurrentParentID	(u16 parent_id) {m_iCurrentParentID = parent_id; }
	IC		u16 				CurrentParentID		() const {return m_iCurrentParentID;}

	virtual	void				SetInitiator(u16 id){SetCurrentParentID(id);}
	virtual	u16					Initiator();

	virtual void				UpdateExplosionPos(){}
	virtual void				GetExplVelocity(Fvector	&v);
	virtual void				GetExplPosition(Fvector &p) ;
	virtual void				GetExplDirection(Fvector &d);
	virtual void 				GenExplodeEvent (const Fvector& pos, const Fvector& normal);
	virtual void 				FindNormal(Fvector& normal);
	virtual CGameObject			*cast_game_object()=0;
	virtual CExplosive*			cast_explosive(){return this;}
	virtual IDamageSource*		cast_IDamageSource()	{return this;}
	virtual void				GetRayExplosionSourcePos(Fvector &pos);
	virtual	void				GetExplosionBox			(Fvector &size);
	virtual void				ActivateExplosionBox	(const Fvector &size,Fvector &in_out_pos);
			void				SetExplosionSize		(const Fvector &new_size);
	virtual bool				Useful					();
	// TAS editor, frozen world (design 2026-12-08-tas-grenade-prediction, N4, N7, N8): a grenade ghost's explosion runs the
	// vanilla steps below on this item's section values. The item lends its CExplosive part and never explodes itself (no
	// flag, no hide, no light, no sound, no particles, no wallmarks, no fragments). Each entry point sets m_vExplodePos,
	// m_vExplodeSize and m_vExplodeDir for the call and puts them back. Called only by tas_editor/TasEdBlast.cpp.
	struct STasBlastBegin	{ Fvector pos_before, pos_after, size; bool effector; };
	// ExplodeParams' position rule (pos + 0.1 up), the blasted list as Explode builds it (every CPhysicsShellHolder the
	// query returns but this item), ActivateExplosionBox and the camera effector as Explode adds it.
			void				TasBlastBegin			(const Fvector& pos, BLASTED_OBJECTS_V& list, STasBlastBegin& out);
	// The unchanged static ExplosionEffect for obj, with obj's visual box (what BoundingBox() returns) set to box for the call.
			float				TasBlastEffect			(CPhysicsShellHolder* obj, const Fvector& pos, const Fvector& size, const Fbox& box);
	// A copy of ExplodeWaveProcessObject's tail for the actor with the caller's centre and effect: who = the actor, weapon =
	// this item. Sent only when vanilla's threshold holds (TRUE then); power, impulse and dir are the hit's.
			bool				TasBlastHit				(CPhysicsShellHolder* actor, const Fvector& pos, const Fvector& centre, float effect, float& power, float& impulse, Fvector& dir);
	// Exploding or exploded (a live throw's track ends there, N4), and the section's blast values as Load read them.
			bool				TasExploding			() const	{return !!(m_explosion_flags.test(flExploding) || m_explosion_flags.test(flExploded));}
			float				TasBlastRadius			() const	{return m_fBlastRadius;}
			float				TasBlastPower			() const	{return m_fBlastHit;}
			float				TasBlastImpulse			() const	{return m_fBlastHitImpulse;}
	// TAS, tas_grenade_stable (design 2026-12-09-tas-grenade-stable, S4 to S7): the stable blast of the actor's own explosive
	// on the actor. One core (TasStableCore) for the live game and the frozen world, so that both get the same bits (xrGame is
	// built /fp:fast). It reads the explosion's place and box size, m_fBlastRadius, the actor's XFORM, its stance and hands,
	// the stand-in box and centre band of tas_editor/core/TasEdBlastBand.h and static geometry: no visual box, no Center(), no
	// ::Random, no dynamic object.
	// crouch, empty: the stance (S5); inside: the explosion's place lies in the stance's inner box, effect 1 (round 2 ruling
	// 1); local: that place in the actor's frame; box: the stand-in mean box the rays use (actor's frame); raw: the effect
	// before rounding; in_hash: crc32 over the actor's XFORM, m_vExplodePos, m_vExplodeSize and the two stance flags.
	struct STasStableInfo	{ bool crouch, empty, inside; Fvector local; Fbox box; float raw; u32 in_hash; };
	// Live (ExplodeWaveProcessObject, with the switch on): false and nothing changed unless obj is the living actor, the
	// level's current entity and this explosive's initiator (S2); else centre and effect are the stable ones.
			bool				TasStableBlast			(CPhysicsShellHolder* obj, Fvector& centre, float& effect, STasStableInfo& info);
	// Frozen (tas_editor/TasEdBlast.cpp): the same core with m_vExplodePos and m_vExplodeSize set to pos and size for the
	// call and put back (no initiator test: the lending item has none). False when actor is no CActor.
			bool				TasStableBlastAt		(CPhysicsShellHolder* actor, const Fvector& pos, const Fvector& size, Fvector& centre, float& effect, STasStableInfo& info);
protected:
			bool				IsSoundPlaying			(){return !!sndExplode._feedback();}
			bool				IsExploded				(){return !!m_explosion_flags.test(flExploded);}
private:
			void				PositionUpdate			();
static		void				GetRaySourcePos			(CExplosive	*exp_obj,const Fvector &expl_centre,Fvector	&p);

			void				ExplodeWaveProcessObject(collide::rq_results& storage,CPhysicsShellHolder*sh);
			void				ExplodeWaveProcess		();
static		float				TestPassEffect			(const	Fvector	&source_p,	const	Fvector	&dir,float range,float ef_radius,collide::rq_results& storage, CObject* blasted_obj);
			// tas_grenade_stable (S6): the one core of TasStableBlast and TasStableBlastAt, and TestPassEffect's body for
			// static geometry only (collide::rqtStatic), on rq_storage. noinline (S4): one compiled copy serves the live game
			// and the frozen world, so that /GL and /fp:fast cannot inline two copies that round differently.
__declspec(noinline)	void				TasStableCore			(CActor* actor, Fvector& centre, float& effect, STasStableInfo& info);
__declspec(noinline)	float				TasStablePassEffect		(const Fvector& source_p, const Fvector& dir, float range, float ef_radius, CObject* blasted_obj);
			void				LightCreate				();
			void				LightDestroy			();
protected:

	CWalmarkManager				m_wallmark_manager;
	//ID персонажа который иницировал действие
	u16							m_iCurrentParentID;
	
	//bool						m_bReadyToExplode;
	Fvector						m_vExplodePos;
	Fvector 					m_vExplodeSize;
	Fvector 					m_vExplodeDir;

	//параметры взрыва
	float 						m_fBlastHit;
	float 						m_fBlastHitImpulse;
	float 						m_fBlastRadius;
	
	//параметры и количество осколков
	float 						m_fFragsRadius; 
	float 						m_fFragHit;
	float 						m_fFragHitImpulse;
	int	  						m_iFragsNum;

	//типы наносимых хитов
	ALife::EHitType 			m_eHitTypeBlast;
	ALife::EHitType 			m_eHitTypeFrag;

	//фактор подпроса предмета вверх взрывной волной 
	float						m_fUpThrowFactor;

	//список пораженных объектов
	BLASTED_OBJECTS_V			m_blasted_objects;

	//текущая продолжительность взрыва
	float						m_fExplodeDuration;
	//общее время взрыва
	float						m_fExplodeDurationMax;
	//Время, через которое надо сделать взрывчатку невиимой, если она не становится невидимой во время взрыва
	float						m_fExplodeHideDurationMax;
	//флаг состояния взрыва
	enum{
		flExploding				=1<<0	,
		flExplodEventSent		=1<<1	,
		flReadyToExplode		=1<<2	,
		flExploded				=1<<3	
	};
	Flags8						m_explosion_flags;
	///////////////////////////////////////////////
	//Должен ли объект быть скрыт после взрыва: true - для всех кроме дымовой гранаты
	BOOL						m_bHideInExplosion;
	bool						m_bAlreadyHidden;
	virtual void				HideExplosive	();
	//bool						m_bExploding;
	//bool						m_bExplodeEventSent;

	//////////////////////////////////////////////
	//для разлета осколков
	float						m_fFragmentSpeed;
	
	//звуки
	ref_sound					sndExplode;
	ESoundTypes					m_eSoundExplode;

	//размер отметки на стенах
	float						fWallmarkSize;
	
	//эффекты и подсветка
	shared_str					m_sExplodeParticles;
	
	//подсветка взрыва
	ref_light					m_pLight;
	Fcolor						m_LightColor;
	float						m_fLightRange;
	float						m_fLightTime;
	
	virtual	void				StartLight	();
	virtual	void				StopLight	();

	BOOL						m_bDynamicParticles;
	CParticlesObject*			m_pExpParticle;
	virtual void				UpdateExplosionParticles ();	

	// эффектор
	struct {
/*		float 					time;
		float 					amplitude;	
		float 					period_number;
		shared_str				file_name;*/
		shared_str				effect_sect_name;
	} effector;
	DECLARE_SCRIPT_REGISTER_FUNCTION
};

add_to_type_list(CExplosive)
#undef script_type_list
#define script_type_list save_type_list(CExplosive)

IC void random_point_in_object_box(Fvector &out_pos,CObject* obj)
{
	const Fbox &l_b1 = obj->BoundingBox();
	Fvector l_c, l_d;l_b1.get_CD(l_c,l_d);
	out_pos.random_point(l_d);
	obj->XFORM().transform_tiny(out_pos);
	out_pos.add(l_c);
}