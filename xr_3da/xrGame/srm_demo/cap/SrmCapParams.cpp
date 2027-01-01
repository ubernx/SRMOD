// The values that the running game computes with (SRMDemoGame.h, ISrmParamSource), read by the recorder in every frame of a
// take. Reads of members and globals only: no configuration, nothing that computes. A value has the name of its key in the
// configuration, when it has one.

#include "stdafx.h"
#include "SrmCapWorld.h"

#include "../../Level.h"
#include "../../Actor.h"
#include "../../ActorCondition.h"
#include "../../Actor_Flags.h"
#include "../../Level_Bullet_Manager.h"
#include "../../Inventory.h"
#include "../../CustomOutfit.h"
#include "../../Artifact.h"
#include "../../CharacterPhysicsSupport.h"
#include "../../PHMovementControl.h"
#include "../../PHActorCharacter.h"
#include "../../PHWorld.h"
#include "../../game_cl_single.h"

namespace srmd {

namespace cap_params {

// As cap::SRob: the function that it defines has to lie in the namespace of the tags.
template <class Tag, typename Tag::type M> struct SRob { friend typename Tag::type Rob(Tag) { return M; } };

#define SRMD_FLOATS(X) \
	X(RWalkAccel, CActor, m_fWalkAccel, "actor.walk_accel") \
	X(RJumpSpeed, CActor, m_fJumpSpeed, "actor.jump_speed") \
	X(RRun, CActor, m_fRunFactor, "actor.run_coef") \
	X(RRunBack, CActor, m_fRunBackFactor, "actor.run_back_coef") \
	X(RWalkBack, CActor, m_fWalkBackFactor, "actor.walk_back_coef") \
	X(RCrouch, CActor, m_fCrouchFactor, "actor.crouch_coef") \
	X(RClimb, CActor, m_fClimbFactor, "actor.climb_coef") \
	X(RSprint, CActor, m_fSprintFactor, "actor.sprint_koef") \
	X(RWalkStrafe, CActor, m_fWalk_StrafeFactor, "actor.walk_strafe_coef") \
	X(RRunStrafe, CActor, m_fRun_StrafeFactor, "actor.run_strafe_coef")
#define SRMD_CONDITION_FLOATS(X) \
	X(RJumpPower, CActorCondition, m_fJumpPower, "actor.jump_power") \
	X(RStandPower, CActorCondition, m_fStandPower, "actor.stand_power") \
	X(RWalkPower, CActorCondition, m_fWalkPower, "actor.walk_power") \
	X(RJumpWeight, CActorCondition, m_fJumpWeightPower, "actor.jump_weight_power") \
	X(RWalkWeight, CActorCondition, m_fWalkWeightPower, "actor.walk_weight_power") \
	X(ROverWalk, CActorCondition, m_fOverweightWalkK, "actor.overweight_walk_k") \
	X(ROverJump, CActorCondition, m_fOverweightJumpK, "actor.overweight_jump_k") \
	X(RAccelK, CActorCondition, m_fAccelK, "actor.accel_k") \
	X(RSprintK, CActorCondition, m_fSprintK, "actor.sprint_k") \
	X(RLeak, CActorCondition, m_fPowerLeakSpeed, "actor.max_power_leak_speed") \
	X(RMaxWalk, CActorCondition, m_MaxWalkWeight, "actor.max_walk_weight") \
	X(RLimpPowerBegin, CActorCondition, m_fLimpingPowerBegin, "actor.limping_power_begin") \
	X(RLimpPowerEnd, CActorCondition, m_fLimpingPowerEnd, "actor.limping_power_end") \
	X(RLimpHealthBegin, CActorCondition, m_fLimpingHealthBegin, "actor.limping_health_begin") \
	X(RLimpHealthEnd, CActorCondition, m_fLimpingHealthEnd, "actor.limping_health_end") \
	X(RNoWalkBegin, CActorCondition, m_fCantWalkPowerBegin, "actor.cant_walk_power_begin") \
	X(RNoWalkEnd, CActorCondition, m_fCantWalkPowerEnd, "actor.cant_walk_power_end") \
	X(RNoSprintBegin, CActorCondition, m_fCantSprintPowerBegin, "actor.cant_sprint_power_begin") \
	X(RNoSprintEnd, CActorCondition, m_fCantSprintPowerEnd, "actor.cant_sprint_power_end") \
	X(RSatiety, CActorCondition, m_fV_Satiety, "actor.satiety_v") \
	X(RSatietyPower, CActorCondition, m_fV_SatietyPower, "actor.satiety_power_v") \
	X(RSatietyHealth, CActorCondition, m_fV_SatietyHealth, "actor.satiety_health_v") \
	X(RPowerMax, CEntityCondition, m_fPowerMax, "actor.max_power") \
	X(RHealthPart, CEntityCondition, m_fHealthHitPart, "actor.health_hit_part") \
	X(RPowerPart, CEntityCondition, m_fPowerHitPart, "actor.power_hit_part")

#define SRMD_ROB(tag, cls, member, name) SRMD_CAP_ROB(tag, cls, float, member)
SRMD_FLOATS(SRMD_ROB)
SRMD_CONDITION_FLOATS(SRMD_ROB)
SRMD_CAP_ROB(RJumpUp, CPHSimpleCharacter, dReal, jump_up_velocity)
SRMD_CAP_ROB(RImmunity, CHitImmunity, HitImmunity::HitTypeSVec, m_HitTypeK)
#undef SRMD_ROB

// CEntityCondition::m_change_v is a protected structure of a protected type.
struct SChange : public CEntityCondition
{
	typedef SConditionChangeV TChange;
	static const TChange& Of(const CEntityCondition& c) { return c.*(&SChange::m_change_v); }
};

// In the order of ALife::EHitType.
const LPCSTR kImmunity[] = { "actor.burn_immunity", "actor.shock_immunity", "actor.strike_immunity", "actor.wound_immunity",
	"actor.radiation_immunity", "actor.telepatic_immunity", "actor.chemical_burn_immunity", "actor.explosion_immunity",
	"actor.fire_wound_immunity", "actor.wound_2_immunity" };
static_assert(sizeof(kImmunity) / sizeof(kImmunity[0]) == ALife::eHitTypeMax, "a name for every kind of hit");

// smart_cast walks through the classes of an item, too slow for every frame. An item of the same section at the same address has the
// same class, so the answer stays right.
template <class T> struct SCast
{
	PIItem item;
	LPCSTR section;
	T* to;
	T* Of(PIItem from)
	{
		if (!from)
			return 0;
		LPCSTR const name = from->object().cNameSect().c_str();
		if (from != item || name != section) {
			item = from;
			section = name;
			to = smart_cast<T*>(from);
		}
		return to;
	}
};

class CParamSource : public ISrmParamSource
{
public:
	virtual u32 Values(SSrmParam* out, u32 cap)
	{
		m_out = out;
		m_cap = cap;
		m_n = 0;
		// Without these there is no actor either, and no value below one of the three.
		CLevel* const level = g_pGameLevel && g_pGameLevel->bReady ? static_cast<CLevel*>(g_pGameLevel) : 0;
		CActor* const a = level ? CurrentActor() : 0;

		if (!a) {				// what a new level brings may lie where the old one had something else
			m_outfit.item = 0;
			for (u32 i = 0; i < kPlaces; ++i)
				m_artefact[i].item = 0;
		}

		Add("ph_step", fixed_step);
		Add("ph_iterations", float(phIterations));
		Add("jump_increase_velocity_rate", CPHActorCharacter::JumpIncreaseVelocityRate());
		Add("difficulty", float(u32(g_SingleGameDifficulty)));
		Add("engine.god", psActorFlags.test(AF_GODMODE) ? 1.f : 0.f);
		Add("engine.endless_ammo", psActorFlags.test(AF_UNLIMITEDAMMO) ? 1.f : 0.f);
		Add("engine.no_hit", CBulletManager::ActorNotHit() ? 1.f : 0.f);
		Add("world", ph_world ? 1.f : 0.f);
		Add("world.gravity", ph_world ? ph_world->Gravity() : 0.f);
		const bool game = level && level->game;
		Add("game", game ? 1.f : 0.f);
		Add("game.time_factor", game ? level->game->GetGameTimeFactor() : 0.f);

		Add("actor", a ? 1.f : 0.f);
#define SRMD_ADD(tag, cls, member, name) Add(name, a ? static_cast<const cls*>(a)->*Rob(tag()) : 0.f);
		SRMD_FLOATS(SRMD_ADD)
#undef SRMD_ADD
		const CActorCondition* const c = a ? &a->conditions() : 0;
#define SRMD_ADD(tag, cls, member, name) Add(name, c ? static_cast<const cls*>(c)->*Rob(tag()) : 0.f);
		SRMD_CONDITION_FLOATS(SRMD_ADD)
#undef SRMD_ADD
		static const SChange::TChange none = {};
		const SChange::TChange& v = c ? SChange::Of(*c) : none;
		Add("actor.radiation_v", v.m_fV_Radiation);
		Add("actor.radiation_health_v", v.m_fV_RadiationHealth);
		Add("actor.psy_health_v", v.m_fV_PsyHealth);
		Add("actor.bleeding_v", v.m_fV_Bleeding);
		Add("actor.wound_incarnation_v", v.m_fV_WoundIncarnation);
		Add("actor.health_restore_v", v.m_fV_HealthRestore);
		for (u32 i = 0; i < ALife::eHitTypeMax; ++i)
			Add(kImmunity[i], c ? (c->*Rob(RImmunity()))[i] : 0.f);
		Add("actor.inv_max_weight", a ? a->inventory().GetMaxWeight() : 0.f);

		// The character that moves the actor. The object stays while he sits in a vehicle or lies dead, and so do its values.
		CCharacterPhysicsSupport* const support = a ? a->character_physics_support() : 0;
		CPHCharacter* const any = support && support->movement() ? support->movement()->PHCharacter() : 0;
		CPHActorCharacter* const body = any ? any->CastActorCharacter() : 0;
		Add("body", body ? 1.f : 0.f);
		Add("body.jump_up_velocity", body ? float(static_cast<const CPHSimpleCharacter*>(body)->*Rob(RJumpUp())) : 0.f);
		Add("body.air_control_param", body ? body->AirControlFactor() : 0.f);

		// What the belt adds to the power in a second of game time, all of it together.
		float power = 0.f;
		if (a) {
			const TIItemContainer& belt = a->inventory().m_belt;
			u32 place = 0;
			for (TIItemContainer::const_iterator it = belt.begin(); it != belt.end(); ++it, ++place) {
				const CArtefact* const artefact = m_artefact[place % kPlaces].Of(*it);
				if (artefact)
					power += artefact->m_fPowerRestoreSpeed;
			}
		}
		Add("actor.belt_power_restore_speed", power);
		CCustomOutfit* const outfit = a ? m_outfit.Of(a->inventory().ItemFromSlot(OUTFIT_SLOT)) : 0;
		Add("outfit", outfit ? 1.f : 0.f);
		Add("outfit.power_loss", outfit ? outfit->GetPowerLoss() : 0.f);		// 1 for one that is worn out
		// What it adds to max_walk_weight, and to inv_max_weight.
		Add("outfit.additional_inventory_weight", outfit ? outfit->m_additional_weight : 0.f);
		Add("outfit.additional_inventory_weight2", outfit ? outfit->m_additional_weight2 : 0.f);
		return m_n;
	}

	virtual void Texts(char outfit[64], char belt[256])
	{
		outfit[0] = belt[0] = 0;
		CActor* const a = g_pGameLevel && g_pGameLevel->bReady ? CurrentActor() : 0;
		if (!a)
			return;
		if (PIItem item = a->inventory().ItemFromSlot(OUTFIT_SLOT))
			outfit[cap::CopyName(item->object().cNameSect().c_str(), outfit, 63)] = 0;
		u32 n = 0;
		const TIItemContainer& items = a->inventory().m_belt;
		for (TIItemContainer::const_iterator it = items.begin(); it != items.end() && n < 255; ++it) {
			if (n)
				belt[n++] = ' ';
			n += cap::CopyName((*it)->object().cNameSect().c_str(), belt + n, 255 - n);
		}
		belt[n] = 0;
	}
	virtual BOOL MasterGold()
	{
#ifdef MASTER_GOLD
		return TRUE;
#else
		return FALSE;
#endif
	}

private:
	static CActor* CurrentActor()
	{
		CActor* const a = Actor();
		return a && Level().CurrentEntity() == static_cast<CObject*>(a) ? a : 0;
	}
	void Add(LPCSTR name, float value)
	{
		if (m_n == m_cap)
			return;
		m_out[m_n].name = name;
		m_out[m_n++].value = value;
	}

	enum { kPlaces = 8 };
	SCast<CCustomOutfit> m_outfit;
	SCast<CArtefact> m_artefact[kPlaces];
	SSrmParam* m_out;
	u32 m_cap, m_n;
};
CParamSource s_source;

}	// namespace cap_params

ISrmParamSource* SRMDemoParamSource() { return &cap_params::s_source; }

}	// namespace srmd
