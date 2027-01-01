////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_simulator_script.cpp
//	Created 	: 25.12.2002
//  Modified 	: 13.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator script export
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "alife_simulator.h"
#include "script_space.h"
#include "ai_space.h"
#include "alife_object_registry.h"
#include "alife_story_registry.h"
#include "script_engine.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "restriction_space.h"
#include "alife_graph_registry.h"
#include "alife_spawn_registry.h"
#include "alife_registry_container.h"
#include "xrServer.h"

#include "level.h"
#include "xrServer_Objects_ALife_Items.h"
#include "TasExoLoot.h"

using namespace luabind;

typedef xr_vector<std::pair<shared_str,int> >	STORY_PAIRS;
typedef STORY_PAIRS								SPAWN_STORY_PAIRS;
LPCSTR											_INVALID_STORY_ID		= "INVALID_STORY_ID";
LPCSTR											_INVALID_SPAWN_STORY_ID	= "INVALID_SPAWN_STORY_ID";
STORY_PAIRS										story_ids;
SPAWN_STORY_PAIRS								spawn_story_ids;

CALifeSimulator *alife				()
{
	return			(const_cast<CALifeSimulator*>(ai().get_alife()));
}

CSE_ALifeDynamicObject *alife_object		(const CALifeSimulator *self, ALife::_OBJECT_ID object_id)
{
	VERIFY			(self);
	return			(self->objects().object(object_id,true));
}

bool valid_object_id						(const CALifeSimulator *self, ALife::_OBJECT_ID object_id)
{
	VERIFY			(self);
	return			(object_id != 0xffff);
}

CSE_ALifeDynamicObject *alife_object		(const CALifeSimulator *self, LPCSTR name)
{
	VERIFY			(self);
	
	for (CALifeObjectRegistry::OBJECT_REGISTRY::const_iterator it = self->objects().objects().begin(); it != self->objects().objects().end(); it++) {
		CSE_ALifeDynamicObject	*obj = it->second;
		if (xr_strcmp(obj->name_replace(),name) == 0)
			return	(it->second);
	}
	
	return			(0);
}


CSE_ALifeDynamicObject *alife_object		(const CALifeSimulator *self, ALife::_OBJECT_ID id, bool no_assert)
{
	VERIFY			(self);
	return			(self->objects().object(id,no_assert));
}

CSE_ALifeDynamicObject *alife_story_object	(const CALifeSimulator *self, ALife::_STORY_ID id)
{
	return			(self->story_objects().object(id,true));
}

template <typename _id_type>
void generate_story_ids		(
	STORY_PAIRS &result,
	_id_type	INVALID_ID,
	LPCSTR		section_name,
	LPCSTR		INVALID_ID_STRING,
	LPCSTR		invalid_id_description,
	LPCSTR		invalid_id_redefinition,
	LPCSTR		duplicated_id_description
)
{
	result.clear			();

    CInifile				*Ini = pGameIni;
    
    LPCSTR					N,V;
	u32 					k;
	shared_str				temp;
    LPCSTR					section = section_name;
    R_ASSERT				(Ini->section_exist(section));

	for (k = 0; Ini->r_line(section,k,&N,&V); ++k) {
		temp				= Ini->r_string_wb(section,N);
		
		R_ASSERT3			(!strchr(*temp,' '),invalid_id_description,*temp);
		R_ASSERT2			(xr_strcmp(*temp,INVALID_ID_STRING),invalid_id_redefinition);
		
		STORY_PAIRS::const_iterator	I = result.begin();
		STORY_PAIRS::const_iterator	E = result.end();
		for ( ; I != E; ++I)
			R_ASSERT3		((*I).first != temp,duplicated_id_description,*temp);
		
		result.push_back	(std::make_pair(*temp,atoi(N)));
	}

	result.push_back		(std::make_pair(INVALID_ID_STRING,INVALID_ID));

}

void kill_entity0			(CALifeSimulator *alife, CSE_ALifeMonsterAbstract *monster, const GameGraph::_GRAPH_ID &game_vertex_id)
{
	alife->kill_entity		(monster,game_vertex_id,0);
}

void kill_entity1			(CALifeSimulator *alife, CSE_ALifeMonsterAbstract *monster)
{
	alife->kill_entity		(monster,monster->m_tGraphID,0);
}

void add_in_restriction		(CALifeSimulator *alife, CSE_ALifeMonsterAbstract *monster, ALife::_OBJECT_ID id)
{
	alife->add_restriction	(monster->ID,id,RestrictionSpace::eRestrictorTypeIn);
}

void add_out_restriction	(CALifeSimulator *alife, CSE_ALifeMonsterAbstract *monster, ALife::_OBJECT_ID id)
{
	alife->add_restriction	(monster->ID,id,RestrictionSpace::eRestrictorTypeOut);
}

void remove_in_restriction	(CALifeSimulator *alife, CSE_ALifeMonsterAbstract *monster, ALife::_OBJECT_ID id)
{
	alife->remove_restriction	(monster->ID,id,RestrictionSpace::eRestrictorTypeIn);
}

void remove_out_restriction	(CALifeSimulator *alife, CSE_ALifeMonsterAbstract *monster, ALife::_OBJECT_ID id)
{
	alife->remove_restriction	(monster->ID,id,RestrictionSpace::eRestrictorTypeOut);
}

u32 get_level_id(CALifeSimulator *self)
{
	return						(self->graph().level().level_id());
}

CSE_ALifeDynamicObject *CALifeSimulator__create	(CALifeSimulator *self, ALife::_SPAWN_ID spawn_id)
{
	const CALifeSpawnRegistry::SPAWN_GRAPH::CVertex	*vertex = ai().alife().spawns().spawns().vertex(spawn_id);
	THROW2								(vertex,"Invalid spawn id!");

	CSE_ALifeDynamicObject				*spawn = smart_cast<CSE_ALifeDynamicObject*>(&vertex->data()->object());
	THROW								(spawn);

	CSE_ALifeDynamicObject				*object;
	self->create						(object,spawn,spawn_id);

	return								(object);
}

CSE_Abstract *CALifeSimulator__spawn_item		(CALifeSimulator *self, LPCSTR section, const Fvector &position, u32 level_vertex_id, GameGraph::_GRAPH_ID game_vertex_id)
{
	THROW								(self);
	return								(self->spawn_item(section,position,level_vertex_id,game_vertex_id,ALife::_OBJECT_ID(-1)));
}

CSE_Abstract *CALifeSimulator__spawn_item2		(CALifeSimulator *self, LPCSTR section, const Fvector &position, u32 level_vertex_id, GameGraph::_GRAPH_ID game_vertex_id, ALife::_OBJECT_ID id_parent)
{
	if (id_parent == ALife::_OBJECT_ID(-1))
		return							(self->spawn_item(section,position,level_vertex_id,game_vertex_id,id_parent));

	CSE_ALifeDynamicObject				*object = ai().alife().objects().object(id_parent,true);
	if (!object) {
		Msg								("! invalid parent id [%d] specified",id_parent);
		return							(0);
	}

	if (!object->m_bOnline)
		return							(self->spawn_item(section,position,level_vertex_id,game_vertex_id,id_parent));

	NET_Packet							packet;
	packet.w_begin						(M_SPAWN);
	packet.w_stringZ					(section);
	
	CSE_Abstract						*item = self->spawn_item(section,position,level_vertex_id,game_vertex_id,id_parent,false);
	item->Spawn_Write					(packet,FALSE);
	self->server().FreeID				(item->ID,0);
	F_entity_Destroy					(item);

	ClientID							clientID;
	clientID.set						(0xffff);

	u16									dummy;
	packet.r_begin						(dummy);
	VERIFY								(dummy == M_SPAWN);
	return								(self->server().Process_spawn(packet,clientID));
}

CSE_Abstract *CALifeSimulator__spawn_ammo		(CALifeSimulator *self, LPCSTR section, const Fvector &position, u32 level_vertex_id, GameGraph::_GRAPH_ID game_vertex_id, ALife::_OBJECT_ID id_parent, int ammo_to_spawn)
{
//	if (id_parent == ALife::_OBJECT_ID(-1))
//		return							(self->spawn_item(section,position,level_vertex_id,game_vertex_id,id_parent));
	CSE_ALifeDynamicObject				*object = 0;
	if (id_parent != ALife::_OBJECT_ID(-1)) {
		object							= ai().alife().objects().object(id_parent,true);
		if (!object) {
			Msg							("! invalid parent id [%d] specified",id_parent);
			return						(0);
		}
	}

	if (!object || !object->m_bOnline) {
		CSE_Abstract					*item = self->spawn_item(section,position,level_vertex_id,game_vertex_id,id_parent);

		CSE_ALifeItemAmmo				*ammo = smart_cast<CSE_ALifeItemAmmo*>(item);
		THROW							(ammo);
		THROW							(ammo->m_boxSize >= ammo_to_spawn);
		ammo->a_elapsed					= (u16)ammo_to_spawn;

		return							(item);
	}

	NET_Packet							packet;
	packet.w_begin						(M_SPAWN);
	packet.w_stringZ					(section);
	
	CSE_Abstract						*item = self->spawn_item(section,position,level_vertex_id,game_vertex_id,id_parent,false);

	CSE_ALifeItemAmmo					*ammo = smart_cast<CSE_ALifeItemAmmo*>(item);
	THROW								(ammo);
	THROW								(ammo->m_boxSize >= ammo_to_spawn);
	ammo->a_elapsed						= (u16)ammo_to_spawn;

	item->Spawn_Write					(packet,FALSE);
	self->server().FreeID				(item->ID,0);
	F_entity_Destroy					(item);

	ClientID							clientID;
	clientID.set						(0xffff);

	u16									dummy;
	packet.r_begin						(dummy);
	VERIFY								(dummy == M_SPAWN);
	return								(self->server().Process_spawn(packet,clientID));
}

ALife::_SPAWN_ID CALifeSimulator__spawn_id		(CALifeSimulator *self, ALife::_SPAWN_STORY_ID spawn_story_id)
{
	return								(((const CALifeSimulator *)self)->spawns().spawn_id(spawn_story_id));
}

void CALifeSimulator__release					(CALifeSimulator *self, CSE_Abstract *object, bool)
{
	VERIFY								(self);
//	self->release						(object,true);

	THROW								(object);
	CSE_ALifeObject						*alife_object = smart_cast<CSE_ALifeObject*>(object);
	THROW								(alife_object);
	if (!alife_object->m_bOnline) {
		self->release					(object,true);
		return;
	}

	// awful hack, for stohe only
	NET_Packet							packet;
	packet.w_begin						(M_EVENT);
	packet.w_u32						(Level().timeServer());
	packet.w_u16						(GE_DESTROY);
	packet.w_u16						(object->ID);
	Level().Send						(packet,net_flags(TRUE,TRUE));
}

// tas_radar_exo_loot (console_commands.cpp). The dead exoskeleton stalker rad_stalker_dead on l10_radar is offline
// in the saves, so it has no client data: at every online its binder's first update runs the vanilla death_manager
// drop again (keep_item releases the non-slot items and randomises the slot weapons, then math.random creates
// random items through alife():create / create_ammo). With the switch on, right after that update the corpse's
// children are all released (the ALife items and the engine's unsaved bolt) and a fixed set is spawned instead,
// so a TAS finds the same loot every time. The vanilla drop still runs first, exactly as with the switch off, so
// its random draws and ids stay the same.
// Everything happens on the server, where the drop's releases and creates are already done (single player: the
// GE_DESTROY of Level().Send and Process_spawn are synchronous); the client objects follow in the queue order.
namespace {
	// Where the forced items are created: the corpse is their parent.
	struct STasExoSpot {
		u16						id;
		Fvector					position;
		u32						level_vertex_id;
		GameGraph::_GRAPH_ID	game_vertex_id;
	};

	// The forced weapons' condition: a random 0.76-0.90 in steps of 0.01 for each weapon, the range vanilla 1.0000
	// death_manager keep_item gives the kept slot weapons ((math.random(15)+75)/100). Drawn from ::Random, which
	// the replayer reseeds every lockstep tick (TASLoadClock.cpp), so a replayed run repeats it.
	float tas_exo_weapon_condition()
	{
		return							(float(::Random.randI(76,91))/100.f);
	}

	// The weapons of the set whose condition is random per run (TasExoLoot.h TasExoRandomConditionWeapon): the last 8.
	struct STasExoWeapon { u16 id; string32 section; };
	STasExoWeapon						s_tas_exo_weapons[8];
	u32									s_tas_exo_weapon_next = 0;

	// One item with the online corpse as its parent, by the online-parent steps of CALifeSimulator__spawn_item2
	// and __spawn_ammo, in two steps (plan 2026-12-03-tas-loot-live-vs-true, X2): tas_exo_create makes the server
	// entity and its id, tas_exo_finish writes its fields and spawns it. The boxes of one ammo section are all created
	// before the first is finished, so their round counts can follow their ids (TasExoPairCounts).
	// The one-step spawn of before freed the new id with time 0 and Process_spawn took it again before the next item was
	// made. create does the same two steps at once (FreeID(id,0), the id taken again), and finish repeats them around
	// Process_spawn: a free followed by the take of the same id leaves the generator's block list as it was (the freed id
	// is appended and the take finds it at the end) and its block stamped 0, as before. So every item gets the id it got
	// before X2, in the same order.
	CSE_Abstract *tas_exo_create(CALifeSimulator *sim, const STasExoSpot &corpse, LPCSTR section)
	{
		if (!pSettings->section_exist(section)) {
			Msg							("! [tas] radar exo loot: no section [%s], skipped",section);
			return						(0);
		}
		CSE_Abstract					*item = sim->spawn_item(section,corpse.position,corpse.level_vertex_id,corpse.game_vertex_id,corpse.id,false);
		sim->server().FreeID			(item->ID,0);
		sim->server().PerformIDgen		(item->ID);
		return							(item);
	}

	// The fields are set before Spawn_Write: after Process_spawn the M_SPAWN is already sent.
	// rounds > 0: an ammo box with that many rounds. Weapons get an empty magazine (vanilla keep_item unloads
	// them), the first ammo type and a vanilla-range random condition.
	bool tas_exo_finish(CALifeSimulator *sim, CSE_Abstract *item, u16 rounds, bool scope)
	{
		NET_Packet						packet;
		packet.w_begin					(M_SPAWN);
		packet.w_stringZ				(item->s_name);

		if (CSE_ALifeItemWeapon *weapon = smart_cast<CSE_ALifeItemWeapon*>(item)) {
			weapon->a_elapsed			= 0;
			weapon->ammo_type			= 0;
			weapon->m_fCondition		= tas_exo_weapon_condition();
			if (scope)
				weapon->m_addon_flags.set(CSE_ALifeItemWeapon::eWeaponAddonScope,TRUE);
		}
		if (rounds) {
			if (CSE_ALifeItemAmmo *ammo = smart_cast<CSE_ALifeItemAmmo*>(item))
				ammo->a_elapsed			= rounds;
		}

		const u16						id = item->ID;
		const bool						weapon = !!smart_cast<CSE_ALifeItemWeapon*>(item);
		const shared_str				section = item->s_name;
		item->Spawn_Write				(packet,FALSE);
		sim->server().FreeID			(item->ID,0);
		F_entity_Destroy				(item);

		ClientID						clientID;
		clientID.set					(0xffff);

		u16								dummy;
		packet.r_begin					(dummy);
		VERIFY							(dummy == M_SPAWN);
		const bool						spawned = !!sim->server().Process_spawn(packet,clientID);
		if (spawned && weapon) {
			STasExoWeapon				&w = s_tas_exo_weapons[s_tas_exo_weapon_next++ % (sizeof(s_tas_exo_weapons)/sizeof(s_tas_exo_weapons[0]))];
			w.id						= id;
			strncpy_s					(w.section,sizeof(w.section),*section,_TRUNCATE);
		}
		return							(spawned);
	}

	bool tas_exo_spawn(CALifeSimulator *sim, const STasExoSpot &corpse, LPCSTR section, u16 rounds, bool scope)
	{
		CSE_Abstract					*item = tas_exo_create(sim,corpse,section);
		return							(item && tas_exo_finish(sim,item,rounds,scope));
	}

	// Rounds in boxes of the section's box_size, a full box first and the rest last, as vanilla
	// se_respawn.create_ammo splits them (create_ammo itself refuses more than one box). Returns the boxes made.
	// X2 (plan 2026-12-03-tas-loot-live-vs-true, declared change of the true run with tas_radar_exo_loot 1): the boxes
	// are created first, then the counts are handed out by TasExoPairCounts (the larger count to the higher id), then the
	// boxes are spawned in their order. Sections, counts, the box count and every id stay as before; only which box of
	// the section holds which count follows the ids, so the same-section order the windows show (higher id first) is
	// larger box first in every world.
	u32 tas_exo_spawn_ammo(CALifeSimulator *sim, const STasExoSpot &corpse, LPCSTR section, int rounds)
	{
		if (!pSettings->section_exist(section)) {
			Msg							("! [tas] radar exo loot: no section [%s], skipped",section);
			return						(0);
		}
		int								box_size = pSettings->line_exist(section,"box_size") ? pSettings->r_s32(section,"box_size") : rounds;
		if (box_size <= 0)
			box_size					= rounds;
		CSE_Abstract					*items[8];
		u16								ids[8];
		int								counts[8], paired[8];
		u32								n = 0;
		while (rounds > 0 && n < 8) {
			const int					count = rounds > box_size ? box_size : rounds;
			rounds						-= count;
			CSE_Abstract				*item = tas_exo_create(sim,corpse,section);
			if (!item)
				break;
			items[n]					= item;
			ids[n]						= item->ID;
			counts[n]					= count;
			++n;
		}
		TasExoPairCounts				(ids,counts,n,paired);
		u32								boxes = 0;
		for (u32 i = 0; i < n; ++i)
			if (tas_exo_finish(sim,items[i],(u16)paired[i],false))
				++boxes;
		return							(boxes);
	}
}

bool TasExoRandomConditionWeapon(unsigned short id, const char* section)
{
	if (!section)
		return							(false);
	for (u32 i = 0; i < sizeof(s_tas_exo_weapons)/sizeof(s_tas_exo_weapons[0]); ++i)
		if (s_tas_exo_weapons[i].id == id && s_tas_exo_weapons[i].section[0] && !xr_strcmp(s_tas_exo_weapons[i].section,section))
			return						(true);
	return								(false);
}

// Called by CAI_Stalker::shedule_Update (ai_stalker.cpp), which checks the switch, the corpse and the frozen world.
void TasRadarExoLootApply(u16 id, const Fvector &position, u32 level_vertex_id, GameGraph::_GRAPH_ID game_vertex_id)
{
	if (!ai().get_alife())
		return;
	CALifeSimulator					*sim = alife();
	const STasExoSpot				corpse = {id,position,level_vertex_id,game_vertex_id};
	CSE_ALifeDynamicObject			*server_corpse = ai().alife().objects().object(id,true);
	if (!server_corpse || !server_corpse->m_bOnline) {
		Msg							("! [tas] radar exo loot: id=%d has no online server object, nothing done",id);
		return;
	}

	// A copy: every release takes the child out of the corpse's children.
	const xr_vector<u16>			children = server_corpse->children;
	u32								released = 0;
	for (u32 i = 0; i < children.size(); ++i) {
		CSE_ALifeDynamicObject		*child = ai().alife().objects().object(children[i],true);
		if (child && !child->m_bOnline)
			sim->release			(child,true);
		else {
			// Not in ALife: the bolt CInventoryOwner::spawn_supplies gives the corpse at every online. It is a
			// server entity owned by the local client but never registered in ALife (CSE_ALifeItemBolt::can_save
			// is false), so it is destroyed by its server entity, the way a thrown bolt is.
			if (!child && !sim->server().ID_to_entity(children[i]))
				continue;
			// As the online branch of CALifeSimulator__release (alife():release in the drop).
			NET_Packet				packet;
			packet.w_begin			(M_EVENT);
			packet.w_u32			(Level().timeServer());
			packet.w_u16			(GE_DESTROY);
			packet.w_u16			(children[i]);
			Level().Send			(packet,net_flags(TRUE,TRUE));
		}
		++released;
	}

	// The fixed order makes the new ids follow one pattern. The total weight (about 8 kg) is far below a
	// stalker's inv_max_weight (1000), so CInventory::CanTakeItem accepts every item on the client.
	u32								spawned = 0;
	spawned							+= tas_exo_spawn(sim,corpse,"wpn_ak74",0,true) ? 1 : 0;
	spawned							+= tas_exo_spawn(sim,corpse,"wpn_walther",0,false) ? 1 : 0;
	spawned							+= tas_exo_spawn_ammo(sim,corpse,"ammo_5.45x39_fmj",33);
	spawned							+= tas_exo_spawn_ammo(sim,corpse,"ammo_9x19_fmj",37);
	static const LPCSTR				singles[] = {"grenade_rgd5","grenade_f1","medkit","medkit_scientic","antirad","af_electra_flash"};
	for (u32 i = 0; i < sizeof(singles)/sizeof(singles[0]); ++i)
		spawned						+= tas_exo_spawn(sim,corpse,singles[i],0,false) ? 1 : 0;

	Msg								("[tas] radar exo loot: id=%d released=%u spawned=%u",id,released,spawned);
}

LPCSTR get_level_name							(const CALifeSimulator *self, int level_id)
{
	LPCSTR								result = *ai().game_graph().header().level((GameGraph::_LEVEL_ID)level_id).name();
	return								(result);
}

CSE_ALifeCreatureActor *get_actor				(const CALifeSimulator *self)
{
	THROW								(self);
	return								(self->graph().actor());
}

KNOWN_INFO_VECTOR *registry						(const CALifeSimulator *self, const ALife::_OBJECT_ID &id)
{
	THROW								(self);
	return								(self->registry(info_portions).object(id, true));
}

class CFindByIDPred
{
public:
	CFindByIDPred(shared_str element_to_find) {element = element_to_find;}
	bool operator () (const INFO_DATA& data) const {return data.info_id == element;}
private:
	shared_str element;
};

bool has_info									(const CALifeSimulator *self, const ALife::_OBJECT_ID &id, LPCSTR info_id)
{
	const KNOWN_INFO_VECTOR				*known_info = registry(self,id);
	if (!known_info)
		return							(false);

	if (std::find_if(known_info->begin(), known_info->end(), CFindByIDPred(info_id)) == known_info->end())
		return							(false);

	return								(true);
}

bool dont_has_info								(const CALifeSimulator *self, const ALife::_OBJECT_ID &id, LPCSTR info_id)
{
	THROW								(self);
	// absurdly, but only because of scriptwriters needs
	return								(!has_info(self,id,info_id));
}

//void disable_info_portion						(const CALifeSimulator *self, const ALife::_OBJECT_ID &id)
//{
//	THROW								(self);
//}

//void give_info_portion							(const CALifeSimulator *self, const ALife::_OBJECT_ID &id)
//{
//	THROW								(self);
//}

#pragma optimize("s",on)
void CALifeSimulator::script_register			(lua_State *L)
{
	module(L)
	[
		class_<CALifeSimulator>("alife_simulator")
			.def("valid_object_id",			&valid_object_id)
			.def("level_id",				&get_level_id)
			.def("level_name",				&get_level_name)
			.def("object",					(CSE_ALifeDynamicObject *(*) (const CALifeSimulator *,ALife::_OBJECT_ID))(alife_object))
			.def("object",					(CSE_ALifeDynamicObject *(*) (const CALifeSimulator *,LPCSTR))(alife_object))
			.def("object",					(CSE_ALifeDynamicObject *(*) (const CALifeSimulator *,ALife::_OBJECT_ID, bool))(alife_object))
			.def("story_object",			(CSE_ALifeDynamicObject *(*) (const CALifeSimulator *,ALife::_STORY_ID))(alife_story_object))
			.def("set_switch_online",		(void (CALifeSimulator::*) (ALife::_OBJECT_ID,bool))(&CALifeSimulator::set_switch_online))
			.def("set_switch_offline",		(void (CALifeSimulator::*) (ALife::_OBJECT_ID,bool))(&CALifeSimulator::set_switch_offline))
			.def("set_interactive",			(void (CALifeSimulator::*) (ALife::_OBJECT_ID,bool))(&CALifeSimulator::set_interactive))
			.def("kill_entity",				&CALifeSimulator::kill_entity)
			.def("kill_entity",				&kill_entity0)
			.def("kill_entity",				&kill_entity1)
			.def("add_in_restriction",		&add_in_restriction)
			.def("add_out_restriction",		&add_out_restriction)
			.def("remove_in_restriction",	&remove_in_restriction)
			.def("remove_out_restriction",	&remove_out_restriction)
			.def("remove_all_restrictions",	&CALifeSimulator::remove_all_restrictions)
			.def("create",					&CALifeSimulator__create)
			.def("create",					&CALifeSimulator__spawn_item2)
			.def("create",					&CALifeSimulator__spawn_item)
			.def("create_ammo",				&CALifeSimulator__spawn_ammo)
			.def("release",					&CALifeSimulator__release)
			.def("spawn_id",				&CALifeSimulator__spawn_id)
			.def("actor",					&get_actor)
			.def("has_info",				&has_info)
			.def("dont_has_info",			&dont_has_info)
			.def("switch_distance",			&CALifeSimulator::switch_distance)
			.def("switch_distance",			&CALifeSimulator::set_switch_distance)

		,def("alife",						&alife)
	];

	{
		if (story_ids.empty())
			generate_story_ids	(
				story_ids,
				INVALID_STORY_ID,
				"story_ids",
				"INVALID_STORY_ID",
				"Invalid story id description (contains spaces)!",
				"INVALID_STORY_ID redifinition!",
				"Duplicated story id description!"
			);

		luabind::class_<class_exporter<CALifeSimulator> >	instance("story_ids");

		STORY_PAIRS::const_iterator	I = story_ids.begin();
		STORY_PAIRS::const_iterator	E = story_ids.end();
		for ( ; I != E; ++I)
			instance.enum_		("_story_ids")[luabind::value(*(*I).first,(*I).second)];

		luabind::module			(L)[instance];
	}

	{
		if (spawn_story_ids.empty())
			generate_story_ids	(
				spawn_story_ids,
				INVALID_SPAWN_STORY_ID,
				"spawn_story_ids",
				"INVALID_SPAWN_STORY_ID",
				"Invalid spawn story id description (contains spaces)!",
				"INVALID_SPAWN_STORY_ID redifinition!",
				"Duplicated spawn story id description!"
			);

		luabind::class_<class_exporter<class_exporter<CALifeSimulator> > >	instance("spawn_story_ids");

		SPAWN_STORY_PAIRS::const_iterator	I = spawn_story_ids.begin();
		SPAWN_STORY_PAIRS::const_iterator	E = spawn_story_ids.end();
		for ( ; I != E; ++I)
			instance.enum_		("_spawn_story_ids")[luabind::value(*(*I).first,(*I).second)];

		luabind::module			(L)[instance];
	}
}
