#include "StdAfx.h"
#include "PHDynamicData.h"
#include "Physics.h"
#include "tri-colliderknoopc/dTriList.h"
#include "PHContactBodyEffector.h"
#include "gamemtllib.h"
#include "gameobject.h"
#include "PhysicsShellHolder.h"
#include "PHCollideValidator.h"
#ifdef DEBUG
#include "PHDebug.h"
#endif
///////////////////////////////////////////////////////////////
#pragma warning(disable:4995)
#pragma warning(disable:4267)
#include "../ode/src/collision_kernel.h"
#include <../ode/src/joint.h>
#include <../ode/src/objects.h>
#pragma warning(default:4267)
#pragma warning(default:4995)

extern CPHWorld *ph_world;
///////////////////////////////////////////////////////////////////

#include "ExtendedGeom.h"
#include "PHStaticGeomShell.h"
#include "clsid_game.h"
#include "../TASEditorHost.h"
#include "../SrmPure.h"
#include "tas_editor/TasEdWorld.h"
#include "PHCharacter.h"
#include "PHShell.h"
#include "tas_editor/TasEdContactDump.h"
#include "tas_editor/TasEdPhysics.h"
#include "../TASLockstep.h"
#include "inventory_item.h"
#include "Actor.h"
#include "TasFrozenWindows.h"

// TAS editor, frozen world (spec 7.3, W1; design 2026-11-27-tas-physics-prediction, 4.2): the kind of the
// other object while a simulated object (the actor's character, a ghost projectile or a joined shell)
// collides with one that is not simulated and does not join in a frozen tick, else eTasForeignNone. A
// moving shell or a character is collided with as if it were level geometry: the contacts are attached
// to the simulated object's bodies alone and the other's callbacks are not called. A static shell keeps
// its callbacks (ladders).
enum ETasForeign { eTasForeignNone = 0, eTasForeignShell, eTasForeignCharacter, eTasForeignStatic };
static int			s_tas_foreign	= eTasForeignNone;
// The simulated object while s_tas_foreign is set. dCollide does not keep the order of the two spaces
// (the geom of the larger space comes first), so a contact's geom is the simulated object's by
// ownership, never by its position. Its user data names it as its physics object where that field is set:
// every geom of the actor's character and its restrictors (PHSimpleCharacter.cpp, PHActorCharacter.cpp)
// and the traced geoms of a shell (set_ph_object is called only from AddTracedGeom/SetAllGeomTraced,
// PHShell.cpp; a ghost's geoms are all traced). Otherwise it names the simulated object's reference object:
// for the actor's character in the side steps of a box change, where SwitchOFFInitContact has cleared the
// physics object on the wheel, the shell and the hat (SetPhysicsRefObject sets the reference object on
// all seven geoms and nothing clears it), and for a joined shell, whose untraced geoms carry only the
// reference object (set_PhysicsRefObject). A ghost's reference object is NULL and its geoms match by the
// physics object.
static CPHObject*			s_tas_actor		= 0;
static CPhysicsShellHolder*	s_tas_actor_ref	= 0;
static bool tas_geom_is_actor(dxGeomUserData* data)
{
	if(!data || !s_tas_actor)	return false;
	if(data->ph_object==s_tas_actor)	return true;
	return s_tas_actor_ref && data->ph_ref_object==s_tas_actor_ref;
}
// The reference object a simulated object's geoms carry (see above): the character's, or a shell's root
// element's (NULL for a ghost).
static CPhysicsShellHolder* tas_owner_ref(CPHObject* obj)
{
	if(obj->CastType()==CPHObject::tpCharacter)	return static_cast<CPHCharacter*>(obj)->PhysicsRefObject();
	CPHShell* shell	=	dynamic_cast<CPHShell*>(obj);
	CPhysicsElement* root	=	shell && shell->get_ElementsNumber() ? shell->get_ElementByStoreOrder(0) : 0;
	return root ? root->PhysicsRefObject() : 0;
}
// The contacts dCollide found in the last CollideIntoGroup (frozen join rule, design 4.2: a joinable shell
// whose collision met contact geometry joins even when no contact joint was made, because InitContact
// and the callbacks may have written it).
static int			s_tas_collide_n	= 0;
//union dInfBytes dInfinityValue = {{0,0,0x80,0x7f}};
PhysicsStepTimeCallback		*physics_step_time_callback				= 0;

const dReal 		default_w_limit									= 9.8174770f;//(M_PI/16.f/(fixed_step=0.02f));
const dReal 		default_l_limit									= 150.f;//(3.f/fixed_step=0.02f);
const dReal 		default_l_scale									= 1.01f;
const dReal 		default_w_scale									= 1.01f;
const dReal			default_k_l										= 0.0002f;//square resistance !!
const dReal			default_k_w										= 0.05f;

const dReal			mass_limit										= 10000.f;//some conventional value used as evaluative param (there is no code restriction on mass)
extern const u16	max_joint_allowed_for_exeact_integration		= 30;

//base	params
const dReal base_fixed_step											=	0.02f				;
const dReal base_erp												=	0.54545456f			;
const dReal base_cfm												=	1.1363636e-006f		;
//base params
dReal 			fixed_step											=	0.01f;
dReal 			world_cfm											=	CFM(SPRING_S(base_cfm,base_erp,base_fixed_step),DAMPING(base_cfm,base_erp));
dReal 			world_erp											=	ERP(SPRING_S(base_cfm,base_erp,base_fixed_step),DAMPING(base_cfm,base_erp));
dReal			world_spring										=	1.0f*SPRING	(world_cfm,world_erp);
dReal			world_damping										=	1.0f*DAMPING(world_cfm,world_erp);


const dReal			default_world_gravity							=	2*9.81f;


/////////////////////////////////////////////////////

int			phIterations											= 18;
float		phTimefactor											= 1.f;
float		phBreakCommonFactor										= 0.01f;
float		phRigidBreakWeaponFactor								= 1.f;
Fbox		phBoundaries											= {1000.f,1000.f,-1000.f,-1000.f};
float		ph_tri_query_ex_aabb_rate								= 1.3f;
int			ph_tri_clear_disable_count								= 10;
dWorldID	phWorld;

/////////////////////////////////////
dJointGroupID	ContactGroup;
CBlockAllocator	<dJointFeedback,128>		ContactFeedBacks;
CBlockAllocator	<CPHContactBodyEffector,128> ContactEffectors;
// In lockstep: the bodies that got a slot of ContactEffectors since its last rewind (ContactEffectorsRewind).
static xr_vector<dBodyID>	s_tas_effector_bodies;

///////////////////////////////////////////////////////////
class SApplyBodyEffectorPred
{

public:
	SApplyBodyEffectorPred()
	{
	}

	void	operator	()(CPHContactBodyEffector* pointer) const
	{
		pointer->Apply();
	}
};
/////////////////////////////////////////////////////////////////////////////
IC void add_contact_body_effector(dBodyID body,const dContact& c,SGameMtl* material)
{
	CPHContactBodyEffector* effector=(CPHContactBodyEffector*)dBodyGetData(body);
	if(g_tas_contact_dump) TasEdContactDumpEffector(body,c,material,effector!=0);
	if(effector)
		effector->Merge(c,material);
	else
	{	
		effector=ContactEffectors.add();
		effector->Init(body,c,material);
		dBodySetData(body,(void*)effector);
		if (TASLockstepActive())
			s_tas_effector_bodies.push_back(body);
	}
}

// The rewind of the contact effectors after a step, a touch step or a single object's step. In
// lockstep no body keeps a pointer into a slot past it: a body whose effector was not applied (a
// collision without PhTune: StepTouch, the empty PhTune of an activation shape) would otherwise
// merge its later contacts into the slot the next add() gives another body and drag that body.
// Outside lockstep the rewind is the engine's.
void ContactEffectorsRewind()
{
	if (TASLockstepActive())
		for (u32 i = 0; i < s_tas_effector_bodies.size(); ++i)
			dBodySetData(s_tas_effector_bodies[i], NULL);
	s_tas_effector_bodies.clear();
	ContactEffectors.empty();
}








IC static int CollideIntoGroup(dGeomID o1, dGeomID o2,dJointGroupID jointGroup,CPHIsland* world,const int &MAX_CONTACTS)
{
	const int RS= 800+10;
	const int N = RS;
	
	static dContact contacts[RS];
	int	collided_contacts=0;
	// get the contacts up to a maximum of N contacts
	int n;
	
	VERIFY	(o1);
	VERIFY	(o2); 
	VERIFY(&contacts[0].geom);
	if(g_tas_contact_dump) TasEdContactDumpCollideBegin();
	n		= dCollide(o1, o2, N, &contacts[0].geom, sizeof(dContact));	

	if(n>N-1)
		n=N-1;
	s_tas_collide_n	=	n;
	if(g_tas_contact_dump) TasEdContactDumpCollided(contacts,n);
	int i;
	

	for(i = 0; i < n; ++i)
	{
		dContact				&c		=contacts[i];
		dContactGeom			&cgeom	=c.geom;
		dSurfaceParameters		&surface=c.surface;
		dGeomID					g1		=cgeom.g1;
		dGeomID					g2		=cgeom.g2;
		bool pushing_neg=	false;
		bool do_collide	=	true;
		dxGeomUserData* usr_data_1		=NULL;
		dxGeomUserData* usr_data_2		=NULL;
		u16				material_idx_1	=0;
		u16				material_idx_2	=0;

		surface.mu =1.f;// 5000.f;
		surface.soft_erp=1.f;//ERP(world_spring,world_damping);
		surface.soft_cfm=1.f;//CFM(world_spring,world_damping);
		surface.bounce = 0.01f;//0.1f;
		surface.bounce_vel =1.5f;//0.005f;
		usr_data_1 = retrieveGeomUserData(g1);
		usr_data_2 = retrieveGeomUserData(g2);
		///////////////////////////////////////////////////////////////////////////////////////////////////
		if(usr_data_2)	material_idx_2=usr_data_2->material;
		if(usr_data_1)	material_idx_1=usr_data_1->material;
		bool is_tri_1=dTriListClass == dGeomGetClass(g1);
		bool is_tri_2=dTriListClass == dGeomGetClass(g2);
		if(!is_tri_2&&!is_tri_1) surface.mode=0;
		if(is_tri_1) material_idx_1=(u16)surface.mode;
		if(is_tri_2) material_idx_2=(u16)surface.mode;
		SGameMtl* material_1=GMLib.GetMaterialByIdx(material_idx_1);
		SGameMtl* material_2=GMLib.GetMaterialByIdx(material_idx_2);
		////////////////params can be changed in callbacks//////////////////////////////////////////////////////////////////////////
		surface.mode =dContactApprox1|dContactSoftERP|dContactSoftCFM;
		float spring	=material_2->fPHSpring*material_1->fPHSpring*world_spring;
		float damping	=material_2->fPHDamping*material_1->fPHDamping*world_damping;
		surface.soft_erp=ERP(spring,damping);
		surface.soft_cfm=CFM(spring,damping);
		surface.mu=material_2->fPHFriction*material_1->fPHFriction;
		/////////////////////////////////////////////////////////////////////////////////////////////////


		Flags32	&flags_1=material_1->Flags;
		Flags32	&flags_2=material_2->Flags;

		if(is_tri_1)
		{
#pragma warning(push)
#pragma warning(disable:4245)
			if(material_1->Flags.test(SGameMtl::flSlowDown)&&!(usr_data_2->pushing_neg||usr_data_2->pushing_b_neg))
#pragma warning(pop)
			{
				dBodyID body=dGeomGetBody(g2);
				R_ASSERT2(body,"static - static collision !!!");
				if(material_1->Flags.test(SGameMtl::flLiquid))
				{
					add_contact_body_effector(body,c,material_1);
				}
				else
				{
					if(!usr_data_2 || !usr_data_2->ph_object || !usr_data_2->ph_object->IsRayMotion())
					{
						add_contact_body_effector(body,c,material_1);
					}
				}
				
			}
			if(material_1->Flags.test(SGameMtl::flPassable)) 
				do_collide=false;
		//	if(material_2->Flags.is(SGameMtl::flClimable)) 
		//		do_collide=false;
		}
		if(is_tri_2)
		{
#pragma warning(push)
#pragma warning(disable:4245)
			if(material_2->Flags.test(SGameMtl::flSlowDown)&&!(usr_data_1->pushing_neg||usr_data_1->pushing_b_neg))
#pragma warning(pop)
			{

				dBodyID body=dGeomGetBody(g1);
				R_ASSERT2(body,"static - static collision !!!");
				if(material_2->Flags.test(SGameMtl::flLiquid))
				{
					add_contact_body_effector(body,c,material_2);
				}
				else
				{
					if(!usr_data_1 || !usr_data_1->ph_object || !usr_data_1->ph_object->IsRayMotion())
					{
						add_contact_body_effector(body,c,material_2);
					}
				}

			}
			if(material_2->Flags.test(SGameMtl::flPassable)) 
				do_collide=false;

		}
	
		if(flags_1.test(SGameMtl::flBounceable)&&flags_2.test(SGameMtl::flBounceable))
		{
			surface.mode		|=	dContactBounce;
			surface.bounce_vel	=	_max(material_1->fPHBounceStartVelocity,material_2->fPHBounceStartVelocity);
			surface.bounce		=	_min(material_1->fPHBouncing,material_2->fPHBouncing);
		}
		/////////////////////////////////////////////////////////////////////////////////////////////////
		// Frozen world: the side that is not the actor's is skipped, in either order of the geoms. A
		// contact where neither geom is the actor's is not the actor's business: both sides are skipped
		// and no joint is made (never a fallback to the order of the geoms).
		const bool tas_skip_other	=	s_tas_foreign==eTasForeignShell || s_tas_foreign==eTasForeignCharacter;
		const bool tas_actor_1		=	tas_skip_other && tas_geom_is_actor(usr_data_1);
		const bool tas_actor_2		=	tas_skip_other && !tas_actor_1 && tas_geom_is_actor(usr_data_2);
		const bool tas_skip_1		=	tas_skip_other && !tas_actor_1;
		const bool tas_skip_2		=	tas_skip_other && !tas_actor_2;
		if(tas_skip_1 && tas_skip_2)	do_collide	=	false;
		if(usr_data_2&&usr_data_2->object_callbacks&&!tas_skip_2){
			usr_data_2->object_callbacks->Call(do_collide,false,c,material_1,material_2);
		}

		if(usr_data_1&&usr_data_1->object_callbacks&&!tas_skip_1){
			usr_data_1->object_callbacks->Call(do_collide,true,c,material_1,material_2);
		}

		if(usr_data_2&&tas_skip_2){
			// Read only: the other object is not written in a frozen tick.
			pushing_neg=(usr_data_2->pushing_b_neg && !GMLib.GetMaterialByIdx(usr_data_2->b_neg_tri->material)->Flags.test(SGameMtl::flPassable))
				||(usr_data_2->pushing_neg && !GMLib.GetMaterialByIdx(usr_data_2->neg_tri->material)->Flags.test(SGameMtl::flPassable));
		}
		else if(usr_data_2){
			usr_data_2->pushing_b_neg	=	usr_data_2->pushing_b_neg	&& !GMLib.GetMaterialByIdx(usr_data_2->b_neg_tri->material)->Flags.test(SGameMtl::flPassable);
			usr_data_2->pushing_neg		=	usr_data_2->pushing_neg		&& !GMLib.GetMaterialByIdx(usr_data_2->neg_tri->material)->Flags.test(SGameMtl::flPassable);
			pushing_neg=usr_data_2->pushing_b_neg||usr_data_2->pushing_neg;
			if(usr_data_2->ph_object){
				usr_data_2->ph_object->InitContact(&c,do_collide,material_idx_1,material_idx_2);
			}

		}
		///////////////////////////////////////////////////////////////////////////////////////
		if(usr_data_1&&tas_skip_1){
			// Read only: the other object is not written in a frozen tick.
			pushing_neg=(usr_data_1->pushing_b_neg && !GMLib.GetMaterialByIdx(usr_data_1->b_neg_tri->material)->Flags.test(SGameMtl::flPassable))
				||(usr_data_1->pushing_neg && !GMLib.GetMaterialByIdx(usr_data_1->neg_tri->material)->Flags.test(SGameMtl::flPassable));
		}
		else if(usr_data_1){ 
			usr_data_1->pushing_b_neg	=	usr_data_1->pushing_b_neg	&& !GMLib.GetMaterialByIdx(usr_data_1->b_neg_tri->material)->Flags.test(SGameMtl::flPassable);
			usr_data_1->pushing_neg		=	usr_data_1->pushing_neg		&& !GMLib.GetMaterialByIdx(usr_data_1->neg_tri->material)->Flags.test(SGameMtl::flPassable);
			pushing_neg=usr_data_1->pushing_b_neg||usr_data_1->pushing_neg;
			if(usr_data_1->ph_object){
				usr_data_1->ph_object->InitContact(&c,do_collide,material_idx_1,material_idx_2);

			}
		}


		if	(pushing_neg)
			surface.mu=dInfinity;
		if(g_tas_contact_dump) TasEdContactDumpContact(i,c,usr_data_1,usr_data_2,do_collide && collided_contacts<MAX_CONTACTS,do_collide,material_1,material_2);
		if	(do_collide && collided_contacts<MAX_CONTACTS)
		{
			++collided_contacts;
			#ifdef DEBUG
				DBG_DrawContact(c);
			#endif
			dJointID contact_joint	= dJointCreateContact(0, jointGroup, &c);
			world->ConnectJoint(contact_joint);
			dJointAttach			(contact_joint, tas_skip_1 ? 0 : dGeomGetBody(g1), tas_skip_2 ? 0 : dGeomGetBody(g2));
		}
	}
	if(s_tas_foreign!=eTasForeignNone && n>0)
	{
		dxGeomUserData* first	=	retrieveGeomUserData(contacts[0].geom.g1);
		dxGeomUserData* second	=	retrieveGeomUserData(contacts[0].geom.g2);
		dxGeomUserData* other	=	tas_geom_is_actor(first) ? second : (tas_geom_is_actor(second) ? first : 0);
		CPhysicsShellHolder* holder	=	other ? other->ph_ref_object : 0;
		u32 notice				=	0;
		if(s_tas_foreign==eTasForeignShell)			notice	=	eNoticeShellContact;
		else if(s_tas_foreign==eTasForeignCharacter)	notice	=	eNoticeCharacterContact;
		else if(holder && holder->CLS_ID==CLSID_OBJECT_BREAKABLE)	notice	=	eNoticeBreakable;
		// The sample notice only when the simulated side is notice-eligible (a joined dead body settling by itself is not:
		// design 2026-12-01-tas-corpse-ragdoll-prediction, 4.3); the glue logs the contact either way.
		if(notice)	TasEdPhysForeignContact(notice, holder, s_tas_actor);
	}
	return collided_contacts;
}
// TAS, tas_ignore_item_collision (console_commands.cpp): the items that hold the FTasIgnoreActor stamp now
// (inventory_item.cpp). While it is 0 the filter below is one load and one branch, so every pair takes the vanilla
// path bit for bit (the gunjump off a dropped weapon included).
extern int g_tas_ignore_actor_stamped;
// TAS editor, frozen world (design 2026-12-08-tas-grenade-prediction, N7 step 3): the reference object of the explosion box
// a grenade ghost's blast steps (CExplosive::TasBlastBegin sets it to the item that lends its CExplosive part right before
// ActivateExplosionBox and clears it right after). That item is a parked drop by then, and with tas_ignore_item_collision 1
// a stamped one too, so the two reference-keyed vetoes below would make the box collide with nothing but the static mesh
// (live, the box's reference is the fake missile, never parked or stamped). Only the bare geom of that one shape is exempt;
// with the pointer null (always, but inside that call) both filters are the code path of before.
CPhysicsShellHolder* g_tas_blast_box_ref	= 0;
// The reference object of the item side: a shell's root element's (tas_owner_ref), else the reference object on
// the object's own bare geom, which covers the CPHActivationShape that correct_spawn_pos steps at the drop.
// g is the geom NearCallback got for obj (its dSpacedGeom, which is protected; the motion ray only for a shell,
// so the fallback is limited to the not-definite cast type, which the activation shape is).
static CPhysicsShellHolder* tas_ignore_item_ref(CPHObject* obj, dGeomID g)
{
	CPhysicsShellHolder* ref	=	tas_owner_ref(obj);
	if(ref)						return ref;
	if(obj->CastType()!=CPHObject::tpNotDefinite)	return 0;
	if(!g || dGeomIsSpace(g))	return 0;
	dxGeomUserData* data		=	retrieveGeomUserData(g);
	// The grenade blast box of a frozen tick (g_tas_blast_box_ref above): no reference, so neither veto takes it.
	if(g_tas_blast_box_ref && data && data->ph_ref_object==g_tas_blast_box_ref)	return 0;
	return data ? data->ph_ref_object : 0;
}
// True when one object is the local actor's character and the other is an item the actor dropped while
// tas_ignore_item_collision was 1 (stamped). NPC characters, unstamped items and everything else: false.
static bool tas_ignore_item_pair(CPHObject* obj1, CPHObject* obj2, dGeomID o1, dGeomID o2)
{
	if(!g_actor)	return false;
	CPhysicsShellHolder* actor_ref	=	smart_cast<CPhysicsShellHolder*>(g_actor);
	CPHObject* other	=	0;
	dGeomID other_geom	=	0;
	if(obj1->CastType()==CPHObject::tpCharacter && static_cast<CPHCharacter*>(obj1)->PhysicsRefObject()==actor_ref)		{ other = obj2; other_geom = o2; }
	else if(obj2->CastType()==CPHObject::tpCharacter && static_cast<CPHCharacter*>(obj2)->PhysicsRefObject()==actor_ref)	{ other = obj1; other_geom = o1; }
	if(!other)		return false;
	CPhysicsShellHolder* ref	=	tas_ignore_item_ref(other,other_geom);
	if(!ref)		return false;
	CInventoryItem* item		=	smart_cast<CInventoryItem*>(ref);
	return item && item->TasIgnoresActor();
}
// TAS editor: obj (with its geom g, as NearCallback got it) is a parked drop's shell or its bare geom
// (TasFrozenWindows.h TasFrozenIsParkedDrop; the side resolved as for tas_ignore_item_pair).
static bool tas_parked_drop(CPHObject* obj, dGeomID g)
{
	CPhysicsShellHolder* ref	=	tas_ignore_item_ref(obj,g);
	return ref && TasFrozenIsParkedDrop(ref);
}
void NearCallback(CPHObject* obj1,CPHObject* obj2, dGeomID o1, dGeomID o2)
{	
	// TAS, tas_ignore_item_collision: a stamped item and the local actor's character do not collide at all. The very
	// first statement, before the frozen-world branches and the vanilla path: no callbacks, no InitContact on either
	// side, no joint, no merge or wake-up, no damage and no TAS contact lines, so live, true and predicted runs agree.
	// While srm_pure is 1 the stamps have no effect.
	if(g_tas_ignore_actor_stamped && !SrmPureOn() && tas_ignore_item_pair(obj1,obj2,o1,o2))	return;
	// TAS editor, frozen world, tas_editor_predict_drops (design 2026-12-05-tas-drop-prediction, D3): a parked drop (an
	// item the prediction dropped; only its effect on the inventory is predicted) collides with nothing, on either side,
	// in frozen steps and in the activation side steps of a later drop alike. While none is parked the test is one load
	// and one branch, so frozen ticks without a predicted drop stay bit for bit.
	if(g_tas_world_frozen && g_tas_frozen_parked_n && (tas_parked_drop(obj1,o1) || tas_parked_drop(obj2,o2)))	return;

	CPHIsland* island1=obj1->DActiveIsland();
	CPHIsland* island2=obj2->DActiveIsland();
	// TAS editor, frozen world: a ghost torn down without a touch step collides with nothing (design
	// 2026-11-27-tas-physics-prediction, 4.3).
	if(g_tas_world_frozen && TasEdPhysTearingDown(obj1))	return;
	// TAS editor, frozen world (spec 7.3, W1; design 2026-11-27-tas-physics-prediction, 4.2): a simulated
	// object (only simulated objects run Collide in a frozen step) against another one. A simulated other
	// takes its own copy of the vanilla path below, with the contact recorded for the notice rule; the
	// vanilla tail is not reached from this branch. A joinable shell takes it too, its baseline taken first, and joins where
	// the vanilla code merges and enables it, or where dCollide found contact geometry without a contact
	// joint; else its baseline is dropped and nothing was written. Anything else is not merged and not
	// woken (a static shell keeps its callbacks).
	if(g_tas_world_frozen && TasEdPhysSimulates(obj1))
	{
		const int cls	=	TasEdPhysClassify(obj2);
		if(cls==eTasPhysJoinable)
		{
			TasEdPhysTakeBaseline(obj2);
			obj2->near_callback(obj1);
			int MAX_CONTACTS=-1;
			if(!island1->CanMerge(island2,MAX_CONTACTS))	{ TasEdPhysDropBaseline(obj2); return; }
			s_tas_collide_n	=	0;
			// The join takes the joiner's notice flags, and the contact goes through the notice rule (design
			// 2026-12-01-tas-corpse-ragdoll-prediction, 4.3, 6); obj2's activity is read before EnableObject.
			const bool was_active2	=	obj2->is_active();
			if(CollideIntoGroup(o1,o2,ContactGroup,island1,MAX_CONTACTS)!=0)
			{
				obj1->MergeIsland(obj2);
				if(!obj2->is_active())obj2->EnableObject(obj1);
				TasEdPhysJoinByContact(obj1,obj2,was_active2);
			}
			else if(s_tas_collide_n>0)	TasEdPhysJoinByContact(obj1,obj2,was_active2);
			else						TasEdPhysDropBaseline(obj2);
			return;
		}
		if(cls==eTasPhysSimulated)
		{
			// Two simulated objects: the vanilla path below, with the contact recorded for the notice rule before the merge
			// (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.3), and, as in the joinable branch above, also where
			// dCollide found contact geometry without a contact joint.
			obj2->near_callback(obj1);
			int MAX_CONTACTS=-1;
			if(!island1->CanMerge(island2,MAX_CONTACTS)) return;
			s_tas_collide_n	=	0;
			const bool was_active2	=	obj2->is_active();
			if(CollideIntoGroup(o1,o2,ContactGroup,island1,MAX_CONTACTS)!=0)
			{
				TasEdPhysContact(obj1,obj2,was_active2);
				obj1->MergeIsland(obj2);
				if(!obj2->is_active())obj2->EnableObject(obj1);
			}
			else if(s_tas_collide_n>0)	TasEdPhysContact(obj1,obj2,was_active2);
			return;
		}
		// Anything else (a foreign character, shell or static object): not merged and not woken.
		{
			const int kind	=	cls==eTasPhysForeignCharacter ? eTasForeignCharacter :
								(cls==eTasPhysStatic ? eTasForeignStatic : eTasForeignShell);
			if(kind==eTasForeignStatic)	obj2->near_callback(obj1);
			int MAX_CONTACTS=-1;
			if(!island1->CanMerge(island2,MAX_CONTACTS)) return;
			s_tas_foreign	=	kind;
			s_tas_actor		=	obj1;
			s_tas_actor_ref	=	tas_owner_ref(obj1);
			CollideIntoGroup(o1,o2,ContactGroup,island1,MAX_CONTACTS);
			s_tas_foreign	=	eTasForeignNone;
			s_tas_actor		=	0;
			s_tas_actor_ref	=	0;
			return;
		}
	}
	obj2->near_callback(obj1);
	int MAX_CONTACTS=-1;
	if(!island1->CanMerge(island2,MAX_CONTACTS)) return;
	if(CollideIntoGroup(o1,o2,ContactGroup,island1,MAX_CONTACTS)!=0)
	{	
		obj1->MergeIsland(obj2);
		if(!obj2->is_active())obj2->EnableObject(obj1);
	}
}
void CollideStatic(dGeomID o2,CPHObject* obj2)
{
	
	// TAS editor, frozen world: a ghost torn down without a touch step makes no contact (design
	// 2026-11-27-tas-physics-prediction, 4.3).
	if(g_tas_world_frozen && TasEdPhysTearingDown(obj2))	return;
	CPHIsland* island2=obj2->DActiveIsland();
	CollideIntoGroup(ph_world->GetMeshGeom(),o2,ContactGroup,island2,island2->MaxJoints());
}




//half square time

/*
void BodyCutForce(dBodyID body)
{
dReal linear_limit=l_limit;
//applyed force
const dReal* force=	dBodyGetForce(body);

//body mass
dMass m;
dBodyGetMass(body,&m);

//accceleration correspondent to the force
dVector3 a={force[0]/m.mass,force[1]/m.mass,force[2]/m.mass};

//current velocity
const dReal* start_vel=dBodyGetLinearVel(body);

//velocity adding during one step
dVector3 add_vel={a[0]*fixed_step,a[1]*fixed_step,a[2]*fixed_step};

//result velocity
dVector3 vel={start_vel[0]+add_vel[0],start_vel[1]+add_vel[1],start_vel[2]+add_vel[2]};

//result velocity magnitude
dReal speed=dSqrt(dDOT(vel,vel));

if(speed>linear_limit) //then we need to cut applied force
{
//solve the triangle - cutted velocity - current veocity - add velocity 
//to find cutted adding velocity

//add_vell magnitude
dReal add_speed=dSqrt(dDOT(add_vel,add_vel));

//current velocity magnitude
dReal start_speed=dSqrt(dDOT(start_vel,start_vel));

//cosinus of the angle between vel ang add_vell
dReal cosinus1=dFabs(dDOT(add_vel,start_vel)/start_speed/add_speed);

dReal cosinus1_2=cosinus1*cosinus1;
if(cosinus1_2>1.f)
cosinus1_2=1.f;
dReal cutted_add_speed;
if(cosinus1_2==1.f)
cutted_add_speed=linear_limit-start_speed;
else
{
//sinus 
dReal sinus1_2=1.f-cosinus1_2;


dReal sinus1=dSqrt(sinus1_2);


//sinus of the angle between cutted velocity and adding velociity (sinus theorem)
dReal sinus2=sinus1/linear_limit*start_speed;
dReal sinus2_2=sinus2*sinus2;
if(sinus2_2>1.f)sinus2_2=1.f;

dReal cosinus2_2=1.f-sinus2_2;
dReal cosinus2=dSqrt(cosinus2_2);

//sinus of 180-ang1-ang2
dReal sinus3=sinus1*cosinus2+cosinus1*sinus2;

//cutted adding velocity magnitude (sinus theorem)

cutted_add_speed=linear_limit/sinus1*sinus3;
}
//substitude force

dBodyAddForce(body,
cutted_add_speed/add_speed/fixed_step*m.mass*add_vel[0]-force[0],
cutted_add_speed/add_speed/fixed_step*m.mass*add_vel[1]-force[1],
cutted_add_speed/add_speed/fixed_step*m.mass*add_vel[2]-force[2]	  
);
}

}
*/
//limit for angular accel
void dBodyAngAccelFromTorqu(const dBodyID body, dReal* ang_accel, const dReal* torque){
	dMass m;
	dMatrix3 invI;
	dBodyGetMass(body,&m);
	dInvertPDMatrix (m.I, invI, 3);
	dMULTIPLY1_333(ang_accel,invI, torque);
}
void FixBody(dBodyID body,float ext_param,float mass_param)
{
	dMass m;
	dMassSetSphere(&m,1.f,ext_param);
	dMassAdjust(&m,mass_param);
	dBodySetMass(body,&m);
	dBodySetGravityMode(body,0);
	dBodySetLinearVel(body,0,0,0);
	dBodySetAngularVel(body,0,0,0);
	dBodySetForce(body,0,0,0);
	dBodySetTorque(body,0,0,0);
}
void FixBody(dBodyID body)
{
	FixBody(body,fix_ext_param,fix_mass_param);
}


void BodyCutForce(dBodyID body,float l_limit,float w_limit)
{
	const dReal wa_limit=w_limit/fixed_step;
	const dReal* force=	dBodyGetForce(body);
	dReal force_mag=dSqrt(dDOT(force,force));

	//body mass
	dMass m;
	dBodyGetMass(body,&m);

	dReal force_limit =l_limit/fixed_step*m.mass;

	if(force_mag>force_limit)
	{
		dBodySetForce(body,
			force[0]/force_mag*force_limit,
			force[1]/force_mag*force_limit,
			force[2]/force_mag*force_limit
			);
	}


	const dReal* torque=dBodyGetTorque(body);
	dReal torque_mag=dSqrt(dDOT(torque,torque));

	if(torque_mag<0.001f) return;

	dMatrix3 tmp,invI,I;

	// compute inertia tensor in global frame
	dMULTIPLY2_333 (tmp,m.I,body->R);
	dMULTIPLY0_333 (I,body->R,tmp);

	// compute inverse inertia tensor in global frame
	dMULTIPLY2_333 (tmp,body->invI,body->R);
	dMULTIPLY0_333 (invI,body->R,tmp);

	//angular accel
	dVector3 wa;
	dMULTIPLY0_331(wa,invI,torque);
	dReal wa_mag=dSqrt(dDOT(wa,wa));

	if(wa_mag>wa_limit)
	{
		//scale w 
		for(int i=0;i<3;++i)wa[i]*=wa_limit/wa_mag;
		dVector3 new_torqu;

		dMULTIPLY0_331(new_torqu,I,wa);

		dBodySetTorque 
			(
			body,
			new_torqu[0],
			new_torqu[1],
			new_torqu[2]
			);
	}
}

void dMassSub(dMass *a,const dMass *b)
{
	int i;
	VERIFY (a && b);
	dReal denom = dRecip (a->mass-b->mass);
	for (i=0; i<3; ++i) a->c[i] = (a->c[i]*a->mass - b->c[i]*b->mass)*denom;
	a->mass-=b->mass;
	for (i=0; i<12; ++i) a->I[i] -= b->I[i];
}


////Energy of non Elastic collision;
//body - static case
float E_NlS(dBodyID body,const dReal* norm,float norm_sign)//if body c.geom.g1 norm_sign + else -
{													 //norm*norm_sign - to body
	const dReal* vel=dBodyGetLinearVel(body);
	dReal prg=-dDOT(vel,norm)*norm_sign;
	prg=prg<0.f ? prg=0.f : prg;
	dMass mass;
	dBodyGetMass(body,&mass);
	return mass.mass*prg*prg/2;
}

//body - body case
float E_NLD(dBodyID b1,dBodyID b2,const dReal* norm)// norm - from 2 to 1
{
	dMass m1,m2;
	dBodyGetMass(b1,&m1);dBodyGetMass(b2,&m2);
	const dReal* vel1   =dBodyGetLinearVel(b1);
	const dReal* vel2   =dBodyGetLinearVel(b2);

	dReal vel_pr1=dDOT(vel1,norm);
	dReal vel_pr2=dDOT(vel2,norm);

	if(vel_pr1>vel_pr2) return 0.f; //exit if the bodies are departing

	dVector3 impuls1={vel1[0]*m1.mass,vel1[1]*m1.mass,vel1[2]*m1.mass};
	dVector3 impuls2={vel2[0]*m2.mass,vel2[1]*m2.mass,vel2[2]*m2.mass};

	dVector3 c_mas_impuls={impuls1[0]+impuls2[0],impuls1[1]+impuls2[1],impuls1[2]+impuls2[2]};
	dReal cmass=m1.mass+m2.mass;
	dVector3 c_mass_vel={c_mas_impuls[0]/cmass,c_mas_impuls[1]/cmass,c_mas_impuls[2]/cmass};

	dReal c_mass_vel_prg=dDOT(c_mass_vel,norm);

	dReal kin_energy_start=vel_pr1*vel_pr1*m1.mass/2.f+vel_pr2*vel_pr2*m2.mass/2.f;
	dReal kin_energy_end=c_mass_vel_prg*c_mass_vel_prg*cmass/2.f;

	return (kin_energy_start-kin_energy_end);
}
float E_NL(dBodyID b1,dBodyID b2,const dReal* norm)
{
	VERIFY(b1||b2);
	if(b1)
	{
		if(b2)return E_NLD(b1,b2,norm);else return  E_NlS(b1,norm,1);
	}else return E_NlS(b2,norm,-1);
}
void ApplyGravityAccel(dBodyID body,const dReal* accel)
{
	dMass m;
	dBodyGetMass(body,&m);
	dBodyAddForce(body,accel[0]*m.mass,accel[1]*m.mass,accel[2]*m.mass);
}

const dReal* dJointGetPositionContact(dJointID joint)
{
	VERIFY2(dJointGetType(joint)==dJointTypeContact,"not a contact!");
	dxJointContact* c_joint=(dxJointContact*)joint;
	return c_joint->contact.geom.pos;

}
