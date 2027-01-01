#pragma once

#include "entity.h"


DEFINE_VECTOR(ref_shader, SHADER_VECTOR, SHADER_VECTOR_IT);
DEFINE_VECTOR(shared_str, STR_VECTOR, STR_VECTOR_IT);


class MONSTER_COMMUNITY;
class CEntityCondition;
class CWound;
class CCharacterPhysicsSupport;
class CMaterialManager;
class CVisualMemoryManager;

namespace tased { struct SStateAccess; }
class CEntityAlive : public CEntity {
	friend struct tased::SStateAccess;
private:
	typedef	CEntity			inherited;			
public:
	virtual CEntityAlive*				cast_entity_alive		()						{return this;}
public:

	bool					m_bMobility;
	float					m_fAccuracy;
	float					m_fIntelligence;
	//m_PhysicMovementControl
	//CPHMovementControl		*m_PhysicMovementControl;

public:
	// General
							CEntityAlive			();
	virtual					~CEntityAlive			();

	// Core events
	virtual DLL_Pure		*_construct				();
	virtual void			Load					(LPCSTR section);
	virtual void			reinit					();
	virtual void			reload					(LPCSTR section);

	//object serialization
	virtual void			save					(NET_Packet &output_packet);
	virtual void			load					(IReader &input_packet);


	virtual BOOL			net_Spawn				(CSE_Abstract* DC);
	virtual void			net_Destroy				();
	virtual	BOOL			net_SaveRelevant		();

	virtual void			shedule_Update			(u32 dt);


	virtual void			HitImpulse				(float amount, Fvector& vWorldDir, Fvector& vLocalDir);
	virtual	void			Hit						(SHit* pHDS);
	virtual void			Die						(CObject* who);
	virtual void			g_WeaponBones			(int &L, int &R1, int &R2)										= 0;
	
//	virtual float			GetfHealth				() const;
//	virtual float			SetfHealth				(float value);

//	virtual float			g_Health				()	const;
//	virtual float			g_MaxHealth				()	const;

	virtual float			g_Radiation				()	const;
	virtual	float			SetfRadiation			(float value);

	virtual float			CalcCondition			(float hit);

	// Visibility related
	virtual	float			ffGetFov				()	const			= 0;	
	virtual	float			ffGetRange				()	const			= 0;	
	
	virtual bool			human_being				() const			{return	(false);}
public:
	//IC	CPHMovementControl*					PMovement					()						{return m_PhysicMovementControl;}

	virtual u16								PHGetSyncItemsNumber		()						;
	virtual CPHSynchronize*					PHGetSyncItem				(u16 item)				;
	virtual void							PHUnFreeze					()						;
	virtual void							PHFreeze					()						;

	virtual void							PHGetLinearVell				(Fvector& velocity)		;
	virtual CPHSoundPlayer*					ph_sound_player				()						;
	virtual SCollisionHitCallback			*get_collision_hit_callback	()						;
	virtual bool							set_collision_hit_callback	(SCollisionHitCallback *cc);
	// Returns the current movement state bitmask (EMoveCommand flags).
	// Overridden by CActor to expose mstate_real without requiring Actor.h.
	virtual u32								get_mstate					() const { return 0; }
	// Returns the wishful (live key-input) movement state вЂ” always reflects
	// currently held keys, even while airborne (unlike mstate_real which
	// freezes its movement bits when not on ground).
	virtual u32								get_mstate_wishful			() const { return 0; }
	// Strafebot: directly write the active camera yaw (radians).
	// Overridden by CActor to write cam_Active()->yaw without xr_3da needing Actor.h.
	virtual void							set_camera_yaw				(float /*yaw*/) {}
	// TAS replayer: directly write the active camera pitch (radians).
	virtual void							set_camera_pitch			(float /*pitch*/) {}
	// Reads the active camera yaw (radians).
	// Overridden by CActor to return cam_Active()->yaw without xr_3da needing Actor.h.
	virtual float							get_camera_yaw				() { return 0.f; }
	// Reads the active camera pitch (radians).
	virtual float							get_camera_pitch			() { return 0.f; }
	// Returns true if the physics says the character is in the air right now.
	// This bypasses the 0.2-second mcFall grace period, giving instant airborne detection.
	virtual bool							get_physics_airborne		() const { return false; }
	// Strafebot: raw physics body position after the last physics step (y minus the capsule radius).
	// Overridden by CActor to read PHCharacter()->GetPosition() without xr_3da needing the physics headers.
	virtual void							get_physics_body_position	(Fvector& /*pos*/) const {}
	// Strafebot: the control vector the physics currently holds (CPHCharacter::ControlAccel), magnitude included.
	virtual void							get_physics_control_accel	(Fvector& /*accel*/) const {}
	// Strafebot: the body position recorded when the current jump started; returns false without a character.
	virtual bool							get_physics_jump_depart		(Fvector& /*pos*/) const { return false; }
	// Strafebot: true while the physics character is enabled and in its jump state (b_jumping or b_jump).
	virtual bool							get_physics_jumping			() const { return false; }
	// Strafebot: mass of the physics character in kilograms; 0 without a character.
	virtual float							get_physics_mass			() const { return 0.f; }
	// Strafebot: the air control factor of the physics character (air_control_param); 0 without a character.
	virtual float							get_physics_air_control		() const { return 0.f; }
	// Strafebot: the model yaw the control vector is rotated by (CActor::r_model_yaw).
	virtual float							get_model_yaw				() const { return 0.f; }
	// Strafebot: the destination of a model yaw turn without a movement bit (CActor::r_model_yaw_dest).
	virtual float							get_model_yaw_dest			() const { return 0.f; }
	// TAS lift primer: the raw jump lockout timer (CActor::m_fJumpTime), seconds.
	virtual float							get_jump_time				() const { return 0.f; }
	// TAS lift primer: true when a term of CanJump other than the timer refuses a jump.
	virtual bool							get_jump_blocked			() const { return false; }
	// Strafebot: the hit slow-motion factor that scales the control vector (CActor::hit_slowmo).
	virtual float							get_hit_slowmo				() const { return 0.f; }
	// TAS lift watch: true while the physics character exists (CPHMovementControl::CharacterExist); a dead actor's
	// character is destroyed.
	virtual bool							get_physics_character_exists	() const { return true; }
	// TAS lift watch: the health (GetfHealth), 0 for an entity without the override.
	virtual float							get_health					() const { return 0.f; }
	// TAS lift watch: the health the last movement update's contact would take (gcontact_HealthLost).
	virtual float							get_contact_health_lost		() const { return 0.f; }
	// TAS lift watch: the speed of the last movement update's contact (CPHMovementControl::GetContactSpeed).
	virtual float							get_contact_speed			() const { return 0.f; }
protected:
	DEFINE_VECTOR				(CWound*, WOUND_VECTOR, WOUND_VECTOR_IT);
	WOUND_VECTOR				m_ParticleWounds;


	virtual void				StartFireParticles(CWound* pWound);
	virtual void				UpdateFireParticles();
	virtual void				LoadFireParticles(LPCSTR section);
public:	
	static  void				UnloadFireParticles	();
protected:
	static STR_VECTOR*			m_pFireParticlesVector;
	static u32					m_dwMinBurnTime;
	static float				m_fStartBurnWoundSize;
	static float				m_fStopBurnWoundSize;


	virtual void				BloodyWallmarks			(float P, const Fvector &dir, s16 element, const Fvector& position_in_object_space);
	static  void				LoadBloodyWallmarks		(LPCSTR section);
public:	
	static  void				UnloadBloodyWallmarks	();

	void						ClearBloodWounds		() {m_BloodWounds.clear();};
protected:
	virtual void				PlaceBloodWallmark		(const Fvector& dir, const Fvector& start_pos, 
														float trace_dist, float wallmark_size,
														SHADER_VECTOR& wallmarks_vector);

	//информация о кровавых отметках на стенах, общая для всех CEntityAlive
	static SHADER_VECTOR*		m_pBloodMarksVector;
	static float				m_fBloodMarkSizeMax;
	static float				m_fBloodMarkSizeMin;
	static float				m_fBloodMarkDistance;
	static float				m_fNominalHit;

	//текстурки капель крови
	static SHADER_VECTOR*		m_pBloodDropsVector;
	//список ран с которых капает кровь
	
	DEFINE_VECTOR				(CWound*, WOUND_VECTOR, WOUND_VECTOR_IT);
	WOUND_VECTOR				m_BloodWounds;
	//размер раны, чтоб начала капать кровь
	static float				m_fStartBloodWoundSize;
	//размер раны, чтоб остановить кровь
	static float				m_fStopBloodWoundSize;
	static float				m_fBloodDropSize;

	//обновление ран, и рисование отметок от капающей крови
	virtual void				StartBloodDrops			(CWound* pWound);
	virtual void				UpdateBloodDrops		();


	//отношения между существами и персонажами в зоне
public:
	virtual	ALife::ERelationType tfGetRelationType	(const CEntityAlive *tpEntityAlive) const;
	virtual	bool				 is_relation_enemy	(const CEntityAlive *tpEntityAlive) const;	
public:	
	MONSTER_COMMUNITY*			monster_community;

private:
	CEntityCondition			*m_entity_condition;
	CMaterialManager			*m_material_manager;

protected:
	virtual	CEntityConditionSimple	*create_entity_condition	(CEntityConditionSimple* ec);

public:
	IC		CEntityCondition	&conditions					() const;
	IC		CMaterialManager	&material					() const {VERIFY(m_material_manager); return(*m_material_manager);}


protected:
	u32							m_ef_creature_type;
	u32							m_ef_weapon_type;
	u32							m_ef_detector_type;

public:
	virtual u32					ef_creature_type			() const;
	virtual u32					ef_weapon_type				() const;
	virtual u32					ef_detector_type			() const;

public:
	virtual	void				OnHitHealthLoss				(float NewHealth) {};	//вызывается если entity теряет здоровье
	virtual	void				OnCriticalHitHealthLoss		() {};	//вызывается если entity умрет от хита 
	virtual	void				OnCriticalWoundHealthLoss	() {};	//вызывается если entity умрет от потери крови 
	virtual void				OnCriticalRadiationHealthLoss() {};	//вызывается если entity умрет от радиации 

	virtual	CVisualMemoryManager*visual_memory				() const {return(0);}
	virtual	void				net_Relcase					(CObject *O);
};

#include "entity_alive_inline.h"