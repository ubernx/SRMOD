#pragma once

#include "space_restrictor.h"
#include "../feel_touch.h"

class CActor;
class CLAItem;
class CArtefact;
class CParticlesObject;
class CZoneEffector;

#define SMALL_OBJECT_RADIUS 0.6f

namespace tased { struct SStateAccess; }

//информация о объекте, находящемся в зоне
struct SZoneObjectInfo
{
	SZoneObjectInfo():object(NULL),zone_ignore(false),time_in_zone(0),hit_num(0),total_damage(0),small_object(false),nonalive_object(false),tas_ghost(0) {}
	CGameObject*			object; 
	bool					small_object;
	bool					nonalive_object;
	//игнорирование объекта в зоне
	bool					zone_ignore;
	//присоединенные партиклы
	xr_vector<CParticlesObject*>	particles_vector;
	//время прибывания в зоне
	u32						time_in_zone;
	//количество раз, сколько зона воздействовала на объект
	u32						hit_num;
	//количество повреждений нанесенных зоной
	float					total_damage;
	// TAS editor (design 2026-12-07-tas-electra-bolt, B2): in the editor's frozen world only, a member without an object
	// that stands for a thrown bolt of the prediction (the serial of its ghost); 0 for every real member, always 0 live.
	u32						tas_ghost;

	bool operator == (const CGameObject* O) const {return object==O;}
};


class CCustomZone :
	public CSpaceRestrictor,
	public Feel::Touch
{
private:
    typedef	CSpaceRestrictor inherited;
	friend struct tased::SStateAccess;

public:
	CZoneEffector*		m_effector;

public:

						CCustomZone						(void);
	virtual				~CCustomZone					();

	virtual		BOOL	net_Spawn						(CSE_Abstract* DC);
	virtual		void	net_Import						(NET_Packet& P);
	virtual		void	net_Export						(NET_Packet& P);
	virtual		void	Load							(LPCSTR section);
	virtual		void	net_Destroy						();
	
	virtual		void	UpdateCL						();
	// tas_zone_crows (xr_object.h): in lockstep the zone gets UpdateCL, where it runs its state machine in fast mode,
	// only when vanilla crow mode would give it.
	virtual		bool	TASCrowGated					() const					{return true;}
	virtual		void	UpdateWorkload					(u32	dt	);				// related to fast-mode optimizations
	virtual		void	shedule_Update					(u32	dt	);
	virtual		void	enter_Zone						(SZoneObjectInfo& io)		{}
	virtual		void	exit_Zone						(SZoneObjectInfo& io);
	virtual		void	feel_touch_new					(CObject* O	);
	virtual		void	feel_touch_delete				(CObject* O	);
	virtual		BOOL	feel_touch_contact				(CObject* O	);
	virtual		BOOL	feel_touch_on_contact			(CObject* O );
	virtual		float	effective_radius				();
	virtual		float	distance_to_center				(CObject* O	);			
	virtual		void	Postprocess						(float val)					{}
	virtual		void	net_Relcase						(CObject* O	);
	virtual		void	OnEvent							(NET_Packet& P, u16 type);
				void	OnOwnershipTake					(u16 id);

				float	GetMaxPower						()							{return m_fMaxPower;}
				void	SetMaxPower						(float p)					{m_fMaxPower = p;}

	//вычисление силы хита в зависимости от расстояния до центра зоны
	//относительный размер силы (от 0 до 1)
	virtual		float	RelativePower					(float dist);
	//абсолютный размер
				float	Power							(float dist);

	virtual CCustomZone	*cast_custom_zone				()							{return this;}

	//различные состояния в которых может находиться зона
	typedef enum {
		eZoneStateIdle = 0,		//состояние зоны, когда внутри нее нет активных объектов
		eZoneStateAwaking,		//пробуждение зоны (объект попал в зону)
		eZoneStateBlowout,		//выброс
        eZoneStateAccumulate,	//накапливание энергии, после выброса
		eZoneStateDisabled,
		eZoneStateMax
	} EZoneState;

protected:
	enum EZoneFlags{
		eIgnoreNonAlive			=(1<<0),
		eIgnoreSmall			=(1<<1),
		eIgnoreArtefact			=(1<<2),
		eVisibleByDetector		=(1<<3),
		eBlowoutWind			=(1<<4),
		eBlowoutLight			=(1<<5),
		eIdleLight				=(1<<6),
		eSpawnBlowoutArtefacts	=(1<<7),
		eUseOnOffTime			=(1<<8),
	};
	u32					m_owner_id;		//if created from artefact
	u32					m_ttl;
	Flags32				m_zone_flags;
	//список объетков, находящихся в зоне
	CActor*				m_pLocalActor;

	//максимальная сила заряда зоны
	float				m_fMaxPower;

	//линейный коэффициент затухания в зависимости от расстояния
	float				m_fAttenuation;
	//процент удара зоны, который пойдет на физический импульс	
	float				m_fHitImpulseScale;
	//размер радиуса в процентах от оригинального, 
	//где действует зона
	float				m_fEffectiveRadius;

	//тип наносимого хита
	ALife::EHitType		m_eHitTypeBlowout;

	

	EZoneState			m_eZoneState;


	//текущее время пребывания зоны в определенном состоянии 
	int					m_iStateTime;
	int					m_iPreviousStateTime;
	
	u32					m_TimeToDisable;
	u32					m_TimeToEnable;
	u32					m_TimeShift;
	u32					m_StartTime;

	//массив с временами, сколько каждое состояние должно 
	//длиться (если 0, то мгновенно -1 - бесконечность, 
	//-2 - вообще не должно вызываться)
	typedef	svector<int, eZoneStateMax>					StateTimeSVec;
	StateTimeSVec		m_StateTime;

	virtual		void		SwitchZoneState				(EZoneState new_state);
	virtual		void		OnStateSwitch				(EZoneState new_state);
	virtual		void		CheckForAwaking				();
	//обработка зоны в различных состояниях
	virtual		bool		IdleState					();
	virtual		bool		AwakingState				();
	virtual		bool		BlowoutState				();
	virtual		bool		AccumulateState				();

				bool		Enable						();
				bool		Disable						();
				void		UpdateOnOffState			();
				void		GoEnabledState				();
				void		GoDisabledState				();
public:
				bool		IsEnabled					()	{return m_eZoneState != eZoneStateDisabled; };
				void		ZoneEnable					();	
				void		ZoneDisable					();
	EZoneState				ZoneState					() {return m_eZoneState;}
protected:


	//воздействие зоной на объект
	virtual		void		Affect						(SZoneObjectInfo* O)  {}

	//воздействовать на все объекты в зоне
	virtual		void		AffectObjects				();
	// TAS editor (design 2026-12-07-tas-electra-bolt, B3): Affect for a ghost bolt member (frozen world only); none here.
	virtual		void		TasAffectGhost				(SZoneObjectInfo* O)  {}

	u32						m_dwAffectFrameNum;	

	u32						m_dwDeltaTime;
	u32						m_dwPeriod;
//	bool					m_bZoneReady;
	//если в зоне есть не disabled объекты
	bool					m_bZoneActive;


	//параметры для выброса, с какой задержкой 
	//включать эффекты и логику
	u32						m_dwBlowoutParticlesTime;
	u32						m_dwBlowoutLightTime;
	u32						m_dwBlowoutSoundTime;
	u32						m_dwBlowoutExplosionTime;
	void					UpdateBlowout				();
	
	//ветер
	bool					m_bBlowoutWindActive;
	u32						m_dwBlowoutWindTimeStart;
	u32						m_dwBlowoutWindTimePeak;
	u32						m_dwBlowoutWindTimeEnd;
	//сила ветра (увеличение текущего) (0,1) когда в аномалию попадает актер
	float					m_fBlowoutWindPowerMax;
	float					m_fStoreWindPower;
				
	void					StartWind					();
	void					StopWind					();
	void					UpdateWind					();


	//время, через которое, зона перестает реагировать 
	//на объект мертвый объект (-1 если не указано)
	int						m_iDisableHitTime;
	//тоже самое но для маленьких объектов
	int						m_iDisableHitTimeSmall;
	int						m_iDisableIdleTime;

	////////////////////////////////
	// имена партиклов зоны

	//обычное состояние зоны
	shared_str				m_sIdleParticles;
	//выброс зоны
	shared_str				m_sBlowoutParticles;
	shared_str				m_sAccumParticles;
	shared_str				m_sAwakingParticles;


	//появление большого и мальнекого объекта в зоне
	shared_str				m_sEntranceParticlesSmall;
	shared_str				m_sEntranceParticlesBig;
	//поражение большого и мальнекого объекта в зоне
	shared_str				m_sHitParticlesSmall;
	shared_str				m_sHitParticlesBig;
	//нахождение большого и мальнекого объекта в зоне
	shared_str				m_sIdleObjectParticlesSmall;
	shared_str				m_sIdleObjectParticlesBig;
	BOOL					m_bIdleObjectParticlesDontStop;

	ref_sound				m_idle_sound;
	ref_sound				m_awaking_sound;
	ref_sound				m_accum_sound;
	ref_sound				m_blowout_sound;
	ref_sound				m_hit_sound;
	ref_sound				m_entrance_sound;

	//объект партиклов обычного состояния зоны
	CParticlesObject*		m_pIdleParticles;

	//////////////////////////////
	//подсветка аномалии

	//подсветка idle состояния
	ref_light				m_pIdleLight;
	Fcolor					m_IdleLightColor;
	float					m_fIdleLightRange;
	float					m_fIdleLightHeight;
	float					m_fIdleLightRangeDelta;
	CLAItem*				m_pIdleLAnim;

	void					StartIdleLight				();
	void					StopIdleLight				();
	void					UpdateIdleLight				();


	//подсветка выброса
	ref_light				m_pLight;
	float					m_fLightRange;
	Fcolor					m_LightColor;
	float					m_fLightTime;
	float					m_fLightTimeLeft;
	float					m_fLightHeight;



	void					StartBlowoutLight			();
	void					StopBlowoutLight			();
	void					UpdateBlowoutLight			();

	//список партиклов для объетов внутри зоны
//	DEFINE_MAP (CObject*, SZoneObjectInfo, OBJECT_INFO_MAP, OBJECT_INFO_MAP_IT);
	DEFINE_VECTOR(SZoneObjectInfo,OBJECT_INFO_VEC,OBJECT_INFO_VEC_IT);
	OBJECT_INFO_VEC			m_ObjectInfoMap;

	void					CreateHit					(	u16 id_to, 
															u16 id_from, 
															const Fvector& hit_dir, 
															float hit_power, 
															s16 bone_id, 
															const Fvector& pos_in_bone, 
															float hit_impulse, 
															ALife::EHitType hit_type);
		

	virtual	void	Hit					(SHit* pHDS);


	//для визуализации зоны
				void		PlayIdleParticles			();
				void		StopIdleParticles			();
				void		PlayAccumParticles			();
				void		PlayAwakingParticles		();
				void		PlayBlowoutParticles		();
				void		PlayEntranceParticles		(CGameObject* pObject);
				void		PlayBulletParticles			(Fvector& pos );

				void		PlayHitParticles			(CGameObject* pObject);

				void		PlayObjectIdleParticles		(CGameObject* pObject);
				void		StopObjectIdleParticles		(CGameObject* pObject);

	virtual		bool		EnableEffector				() {return false;}

	virtual		bool		IsVisibleForZones			() { return false;}

	//обновление, если зона передвигается
	virtual		void		OnMove						();
	Fvector					m_vPrevPos;
	u32						m_dwLastTimeMoved;

	//видимость зоны детектором
public:
	bool		VisibleByDetector			() {return !!m_zone_flags.test(eVisibleByDetector);}

	//////////////////////////////////////////////////////////////////////////
	// список артефактов
protected:
	virtual			void	SpawnArtefact				();

	//рождение артефакта в зоне, во время ее срабатывания
	//и присоединение его к зоне
					void	BornArtefact				();
	//выброс артефактов из зоны
					void	ThrowOutArtefact			(CArtefact* pArtefact);
	
					void	PrefetchArtefacts			();

protected:
	DEFINE_VECTOR(CArtefact*, ARTEFACT_VECTOR, ARTEFACT_VECTOR_IT);
	ARTEFACT_VECTOR			m_SpawnedArtefacts;

	//есть ли вообще функция выбрасывания артефактов во время срабатывания
//	bool					m_bSpawnBlowoutArtefacts;
	//вероятность того, что артефакт засповниться при единичном 
	//срабатывании аномалии
	float					m_fArtefactSpawnProbability;
	//величина импульса выкидывания артефакта из зоны
	float					 m_fThrowOutPower;
	//высота над центром зоны, где будет появляться артефакт
	float					m_fArtefactSpawnHeight;

	//имя партиклов, которые проигрываются во время и на месте рождения артефакта
	shared_str				m_sArtefactSpawnParticles;
	//звук рождения артефакта
	ref_sound				m_ArtefactBornSound;

	struct ARTEFACT_SPAWN
	{
		shared_str	section;
		float		probability;
	};

	DEFINE_VECTOR(ARTEFACT_SPAWN, ARTEFACT_SPAWN_VECTOR, ARTEFACT_SPAWN_IT);
	ARTEFACT_SPAWN_VECTOR	m_ArtefactSpawn;

	//расстояние от зоны до текущего актера
	float					m_fDistanceToCurEntity;

protected:
	u32						m_ef_anomaly_type;
	u32						m_ef_weapon_type;

public:
	virtual u32				ef_anomaly_type				() const;
	virtual u32				ef_weapon_type				() const;
	virtual	bool			register_schedule			() const {return true;}

	// optimization FAST/SLOW mode
public:						
	BOOL					o_fastmode;		
	IC void					o_switch_2_fast				()	{
		if (o_fastmode)		return	;
		o_fastmode			= TRUE	;
		processing_activate			();
	}
	IC void					o_switch_2_slow				()	{
		if (!o_fastmode)	return	;
		o_fastmode			= FALSE	;
		processing_deactivate		();
	}

	// TAS editor, electra prediction (design 2026-12-06-tas-electra-prediction, E1, E2). A predicted zone (TasPredicted: an
	// online shock CMosquitoBald, the electras of every size, without an owner, a script binder, ignore_small or blowout
	// artefacts, while the switch tas_editor_predict_zones latched at the freeze is on) runs in the editor's frozen world as it
	// runs live: its scheduled update opts in to the frozen scheduler pass, and the frozen object list lets its UpdateCL
	// through with the live crow due rule (xr_object_list.cpp). Nothing of it acts outside a frozen world.
public:
	virtual		BOOL		shedule_TasFrozenRun		();
				bool		TasPredicted				();
	// The class part of TasPredicted without the latch: the electras whose members and states the event log writes in live
	// runs too (design 2026-12-07-tas-electra-bolt, B8).
				bool		TasPredictable				();
	// The frozen world's own record of a predicted zone (TasEdWorld.cpp; captured with the checkpoints): the strike band of its
	// last Affect on the actor (feet distance and the powers at the band's radii), a strike at the cut-off that the prediction
	// did not deliver and whose landing tick is still to come (pending: 1 in the Affect's tick, 2 after that tick's world
	// checks, resolved on the next), and whether a member other than the actor gave it a phase live may not have (tainted).
	// woken: the serials of the ghost bolts whose first membership has made its mark (design 2026-12-07-tas-electra-bolt, B4).
	struct STasFrozen { u32 tainted; u32 pending; float feet; float p_lo, p_mid, p_hi; u32 woken[8]; };
	STasFrozen				m_tas;
private:
	// The thrown bolts of the prediction as members (design 2026-12-07-tas-electra-bolt, B2), frozen world only: TasGhostTouch
	// (P, R: the query sphere of feel_touch_update) joins and leaves them as feel_touch_update does a real object,
	// TasGhostEntrance is PlayEntranceParticles for one, TasGhostMember is the member loop's step for one; TasDeferLeave holds
	// a leave line of feel_touch_update for TasFlushLeaves (B8: live's order).
	void					TasGhostTouch				(const Fvector& P, float R);
	void					TasGhostEntrance			(const SZoneObjectInfo& info, const struct STasEdGhostBody& body);
	bool					TasGhostMember				(SZoneObjectInfo& info, u32 dt);
	bool					TasDeferLeave				(CObject* O, bool small_object, bool ignore);
	void					TasFlushLeaves				();
	s32						m_tas_class;	// -1 not decided yet, 0 another class or hit type, 1 a shock CMosquitoBald
};

// A predicted zone (CCustomZone::TasPredicted) for the frozen world's event filter (xrServer_process_event.cpp).
bool	TasZonePredicted	(CObject* object);
