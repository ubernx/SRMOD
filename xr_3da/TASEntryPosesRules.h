#pragma once
// The pure rules of the entry-pose keeper of level_hardreload (plan 2026-12-05 level_hardreload keeps the entry save's poses,
// 3.2): which ALife entities keep the pose fields the level's load had when the replayer's in-place hard reload (or a hard
// editor job) writes its dead quicksave, which field groups they keep, the write-in and put-back around that one save, the
// counts and the log texts. No includes and no C library calls (xrCore marks them deprecated: C4995), so that the unit test
// builds them alone (xr_3da/tests/tas_entry_poses_test.cpp). The engine side is xrGame/TasEntryPoses.h/.cpp.

namespace tasentry
{
	// The pose field groups of one entity.
	enum EGroup
	{
		eGroupBase       = 1 << 0,   // o_Position, o_Angle: every eligible entity, inventory children included
		eGroupCreature   = 1 << 1,   // CSE_ALifeCreatureAbstract: o_model, o_torso
		eGroupSkeleton   = 1 << 2,   // CSE_PHSkeleton: _flags, source_id, saved_bones
		eGroupGroundItem = 1 << 3,   // CSE_ALifeInventoryItem with ID_Parent 0xffff in the record and now: m_u16NumItems, State, client_data
		eGroupItemState  = 1 << 4    // stash and put-back only: m_u16NumItems and State of an entity with an inventory-item part
	};

	const unsigned short c_no_parent = 0xffff;

	// What the keeper knows of one entity of the registry at the save.
	struct SEntityFacts
	{
		bool           has_record;       // the load's capture has a record with this ID
		bool           same_section;     // the record's section name equals the entity's
		unsigned short record_parent;    // ID_Parent in the record
		unsigned short parent_now;       // ID_Parent now
		bool           client_object;    // a client object with this ID exists now (Level().Objects.net_Find)
		bool           creature;         // the entity is a CSE_ALifeCreatureAbstract
		bool           skeleton;         // the entity is a CSE_PHSkeleton
		bool           item;             // the entity is a CSE_ALifeInventoryItem
	};

	// The groups written in from the record; 0 = the entity is not eligible and is saved as it is.
	inline unsigned GroupMask(const SEntityFacts& f)
	{
		if (!f.has_record || !f.same_section || f.record_parent != f.parent_now || !f.client_object)
			return 0;
		unsigned mask = eGroupBase;
		if (f.creature)
			mask |= eGroupCreature;
		if (f.skeleton)
			mask |= eGroupSkeleton;
		if (f.item && f.record_parent == c_no_parent && f.parent_now == c_no_parent)
			mask |= eGroupGroundItem;
		return mask;
	}

	// The groups stashed before the write-in and put back after the save: the written groups, and for an entity with an
	// inventory-item part always its State and m_u16NumItems (CSE_ALifeInventoryItem::STATE_Write sets State.position from
	// o_Position during the save, UPDATE_Write sets o_Position from State.position). 0 when nothing is written.
	inline unsigned StashMask(unsigned group_mask, bool item)
	{
		if (!group_mask)
			return 0;
		return item ? (group_mask | eGroupItemState) : group_mask;
	}

	// Write-in and put-back over a fields type. Access is a policy with
	//   static void Read (const Entity& e, Fields& out, unsigned mask);   copies the groups of mask from e into out
	//   static void Write(Entity& e, const Fields& in, unsigned mask);    copies the groups of mask from in into e
	// The record is const: it is read, never changed. The stash receives the live values of the stash mask.
	// Returns the stash mask, which PutBack needs.
	template <class Access, class Entity, class Fields>
	inline unsigned WriteIn(Entity& entity, const Fields& record, unsigned group_mask, bool item, Fields& stash)
	{
		const unsigned stash_mask = StashMask(group_mask, item);
		if (!stash_mask)
			return 0;
		Access::Read(entity, stash, stash_mask);
		Access::Write(entity, record, group_mask);
		return stash_mask;
	}

	template <class Access, class Entity, class Fields>
	inline void PutBack(Entity& entity, const Fields& stash, unsigned stash_mask)
	{
		if (stash_mask)
			Access::Write(entity, stash, stash_mask);
	}

	// The counts of one kept save: n eligible entities, of them c / s / i with the creature / skeleton / ground item group.
	struct SCounts
	{
		unsigned objects, creatures, skeletons, ground_items;
	};

	inline void ResetCounts(SCounts& c) { c.objects = 0; c.creatures = 0; c.skeletons = 0; c.ground_items = 0; }

	inline void Count(SCounts& c, unsigned group_mask)
	{
		if (!group_mask)
			return;
		++c.objects;
		if (group_mask & eGroupCreature)
			++c.creatures;
		if (group_mask & eGroupSkeleton)
			++c.skeletons;
		if (group_mask & eGroupGroundItem)
			++c.ground_items;
	}

	// The log texts. The kept line takes the four counts in the order of SCounts (all unsigned).
	inline const char* KeptLineFormat()
	{
		return "[tas] level_hardreload save: entry poses kept, %u objects (%u creatures, %u skeletons, %u ground items)";
	}

	inline const char* NoSnapshotLine()
	{
		return "! [tas] level_hardreload save: no entry snapshot of this world, the save keeps the poses of this tick";
	}
}
