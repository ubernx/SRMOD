#include "stdafx.h"
#include "TasEntryPoses.h"
#include "../TASEntryPosesRules.h"
#include "alife_object_registry.h"
#include "xrServer_Objects.h"
#include "xrServer_Objects_ALife.h"
#include "xrServer_Objects_ALife_Items.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "Level.h"

// TasEntryPoses.h. Plan 2026-12-05 (level_hardreload keeps the entry save's poses), 3.2.

namespace
{
	// The pose fields of one entity, for a record (the load's values) and for a stash (the live values of one save).
	struct SPose
	{
		ALife::_OBJECT_ID	id;
		shared_str			section;
		u16					parent;
		bool				creature, skeleton, item;
		// base
		Fvector				position, angle;
		// creature
		float				model;
		SRotation			torso;
		// skeleton
		Flags8				flags;
		u16					source_id;
		SPHBonesData		bones;
		// ground item / item state
		u16					num_items;
		SPHNetState			state;
		xr_vector<u8>		client_data;
	};

	struct SAccess
	{
		static void Read(CSE_Abstract& e, SPose& out, unsigned mask)
		{
			if (mask & tasentry::eGroupBase) {
				out.position			= e.o_Position;
				out.angle				= e.o_Angle;
			}
			if (mask & tasentry::eGroupCreature) {
				CSE_ALifeCreatureAbstract* c = e.cast_creature_abstract();
				out.model				= c->o_model;
				out.torso				= c->o_torso;
			}
			if (mask & tasentry::eGroupSkeleton) {
				CSE_PHSkeleton* s		= smart_cast<CSE_PHSkeleton*>(&e);
				out.flags				= s->_flags;
				out.source_id			= s->source_id;
				out.bones				= s->saved_bones;
			}
			if (mask & (tasentry::eGroupGroundItem | tasentry::eGroupItemState)) {
				CSE_ALifeInventoryItem* i = e.cast_inventory_item();
				out.num_items			= i->m_u16NumItems;
				out.state				= i->State;
			}
			if (mask & tasentry::eGroupGroundItem)
				out.client_data			= e.client_data;
		}

		static void Write(CSE_Abstract& e, const SPose& in, unsigned mask)
		{
			if (mask & tasentry::eGroupBase) {
				e.o_Position			= in.position;
				e.o_Angle				= in.angle;
			}
			if (mask & tasentry::eGroupCreature) {
				CSE_ALifeCreatureAbstract* c = e.cast_creature_abstract();
				c->o_model				= in.model;
				c->o_torso				= in.torso;
			}
			if (mask & tasentry::eGroupSkeleton) {
				CSE_PHSkeleton* s		= smart_cast<CSE_PHSkeleton*>(&e);
				s->_flags				= in.flags;
				s->source_id			= in.source_id;
				s->saved_bones			= in.bones;
			}
			if (mask & (tasentry::eGroupGroundItem | tasentry::eGroupItemState)) {
				CSE_ALifeInventoryItem* i = e.cast_inventory_item();
				i->m_u16NumItems		= in.num_items;
				i->State				= in.state;
			}
			if (mask & tasentry::eGroupGroundItem)
				e.client_data			= in.client_data;
		}
	};

	struct SStashed
	{
		CSE_Abstract*		entity;
		unsigned			mask;
		SPose				live;
	};

	typedef xr_map<ALife::_OBJECT_ID, SPose>	RECORDS;

	RECORDS& records()
	{
		static RECORDS s_records;
		return s_records;
	}

	xr_vector<SStashed>& stash()
	{
		static xr_vector<SStashed> s_stash;
		return s_stash;
	}

	void kinds(CSE_Abstract& e, bool& creature, bool& skeleton, bool& item)
	{
		creature					= e.cast_creature_abstract() != 0;
		skeleton					= smart_cast<CSE_PHSkeleton*>(&e) != 0;
		item						= e.cast_inventory_item() != 0;
	}
}

namespace tas_entry_poses
{
	void Capture(CALifeObjectRegistry& objects)
	{
		RECORDS& r					= records();
		r.clear						();
		stash().clear				();
		CALifeObjectRegistry::OBJECT_REGISTRY::iterator I = objects.objects().begin();
		CALifeObjectRegistry::OBJECT_REGISTRY::iterator E = objects.objects().end();
		for ( ; I != E; ++I) {
			CSE_Abstract* e			= (*I).second;
			if (!e)
				continue;
			SPose& p				= r[e->ID];
			p.id					= e->ID;
			p.section				= e->s_name;
			p.parent				= e->ID_Parent;
			kinds					(*e, p.creature, p.skeleton, p.item);
			unsigned mask			= tasentry::eGroupBase;
			if (p.creature)
				mask				|= tasentry::eGroupCreature;
			if (p.skeleton)
				mask				|= tasentry::eGroupSkeleton;
			if (p.item)
				mask				|= tasentry::eGroupItemState;
			SAccess::Read			(*e, p, mask);
			// The client data of a ground item (ID_Parent 0xffff): the only client data the keeper ever writes.
			if (p.item && p.parent == tasentry::c_no_parent)
				p.client_data		= e->client_data;
		}
	}

	void Clear()
	{
		records().clear				();
		stash().clear				();
	}

	bool HasRecords()
	{
		return						!records().empty();
	}

	void Apply(CALifeObjectRegistry& objects, u32& n, u32& creatures, u32& skeletons, u32& ground_items)
	{
		tasentry::SCounts counts;
		tasentry::ResetCounts		(counts);
		xr_vector<SStashed>& s		= stash();
		s.clear						();
		const RECORDS& r			= records();
		CALifeObjectRegistry::OBJECT_REGISTRY::iterator I = objects.objects().begin();
		CALifeObjectRegistry::OBJECT_REGISTRY::iterator E = objects.objects().end();
		for ( ; I != E; ++I) {
			CSE_Abstract* e			= (*I).second;
			if (!e)
				continue;
			RECORDS::const_iterator R = r.find(e->ID);
			tasentry::SEntityFacts f;
			f.has_record			= R != r.end();
			f.same_section			= f.has_record && (*R).second.section == e->s_name;
			f.record_parent			= f.has_record ? (*R).second.parent : tasentry::c_no_parent;
			f.parent_now			= e->ID_Parent;
			f.client_object			= f.has_record && g_pGameLevel && Level().Objects.net_Find(e->ID) != 0;
			kinds					(*e, f.creature, f.skeleton, f.item);
			// A record of the same section has the same class parts; a mismatch (never expected) is saved as it is.
			if (f.has_record && ((*R).second.creature != f.creature || (*R).second.skeleton != f.skeleton || (*R).second.item != f.item))
				f.same_section		= false;
			const unsigned mask		= tasentry::GroupMask(f);
			if (!mask)
				continue;
			s.push_back				(SStashed());
			SStashed& st			= s.back();
			st.entity				= e;
			st.mask					= tasentry::WriteIn<SAccess>(*e, (*R).second, mask, f.item, st.live);
			tasentry::Count			(counts, mask);
		}
		n							= counts.objects;
		creatures					= counts.creatures;
		skeletons					= counts.skeletons;
		ground_items				= counts.ground_items;
	}

	void Restore()
	{
		xr_vector<SStashed>& s		= stash();
		for (xr_vector<SStashed>::iterator I = s.begin(), E = s.end(); I != E; ++I)
			tasentry::PutBack<SAccess>(*(*I).entity, (*I).live, (*I).mask);
		s.clear						();
	}
}
