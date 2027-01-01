// Unit test of the pure rules of the entry-pose keeper of level_hardreload (TASEntryPosesRules.h; plan 2026-12-05, 3.2 and 5.1).
// Build: xr_3da\tests\build_test.bat tas_entry_poses_test, run intermediate/tas_tests_bin/tas_entry_poses_test.exe
#include "../TASEntryPosesRules.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace tasentry;

namespace
{
	int g_failures = 0;

	void check(bool ok, const char* name)
	{
		if (!ok) {
			std::printf("FAIL %s\n", name);
			++g_failures;
		}
	}

	// A fake entity: the pose fields of every group, plus a field the keeper must never touch.
	struct SFake
	{
		float pos[3], angle[3];                 // base
		float model, torso[3];                  // creature
		unsigned char flags; unsigned short source_id; std::vector<int> bones;   // skeleton
		unsigned short num_items; float state[4]; std::vector<unsigned char> client_data;   // ground item (state = State)
		float health;                           // not a pose field
	};

	bool equal(const SFake& a, const SFake& b)
	{
		return std::memcmp(a.pos, b.pos, sizeof(a.pos)) == 0 && std::memcmp(a.angle, b.angle, sizeof(a.angle)) == 0
			&& a.model == b.model && std::memcmp(a.torso, b.torso, sizeof(a.torso)) == 0
			&& a.flags == b.flags && a.source_id == b.source_id && a.bones == b.bones
			&& a.num_items == b.num_items && std::memcmp(a.state, b.state, sizeof(a.state)) == 0
			&& a.client_data == b.client_data && a.health == b.health;
	}

	struct SAccess
	{
		static void Copy(SFake& dst, const SFake& src, unsigned mask)
		{
			if (mask & eGroupBase) {
				std::memcpy(dst.pos, src.pos, sizeof(dst.pos));
				std::memcpy(dst.angle, src.angle, sizeof(dst.angle));
			}
			if (mask & eGroupCreature) {
				dst.model = src.model;
				std::memcpy(dst.torso, src.torso, sizeof(dst.torso));
			}
			if (mask & eGroupSkeleton) {
				dst.flags = src.flags;
				dst.source_id = src.source_id;
				dst.bones = src.bones;
			}
			if (mask & (eGroupGroundItem | eGroupItemState)) {
				dst.num_items = src.num_items;
				std::memcpy(dst.state, src.state, sizeof(dst.state));
			}
			if (mask & eGroupGroundItem)
				dst.client_data = src.client_data;
		}
		static void Read(const SFake& e, SFake& out, unsigned mask) { Copy(out, e, mask); }
		static void Write(SFake& e, const SFake& in, unsigned mask) { Copy(e, in, mask); }
	};

	SFake make(float base)
	{
		SFake f;
		for (int i = 0; i < 3; ++i) {
			f.pos[i] = base + i;
			f.angle[i] = base + 10 + i;
			f.torso[i] = base + 20 + i;
		}
		f.model = base + 30;
		f.flags = (unsigned char)(base);
		f.source_id = (unsigned short)(base + 1);
		f.bones.assign(3, (int)base);
		f.num_items = (unsigned short)(base + 2);
		for (int i = 0; i < 4; ++i)
			f.state[i] = base + 40 + i;
		f.client_data.assign(2, (unsigned char)(base + 3));
		f.health = base + 50;
		return f;
	}

	// The engine's save: CSE_ALifeInventoryItem::STATE_Write sets State.position (here state[0..2]) from o_Position, and
	// UPDATE_Write sets o_Position from State.position.
	void fake_save(SFake& e, bool item)
	{
		if (!item)
			return;
		std::memcpy(e.state, e.pos, sizeof(e.pos));
		std::memcpy(e.pos, e.state, sizeof(e.pos));
	}

	SEntityFacts facts(bool rec, bool sec, unsigned short rp, unsigned short pn, bool cl, bool cr, bool sk, bool it)
	{
		SEntityFacts f;
		f.has_record = rec;
		f.same_section = sec;
		f.record_parent = rp;
		f.parent_now = pn;
		f.client_object = cl;
		f.creature = cr;
		f.skeleton = sk;
		f.item = it;
		return f;
	}

	void test_eligibility()
	{
		check(GroupMask(facts(false, true, c_no_parent, c_no_parent, true, true, true, false)) == 0, "no record: no group");
		check(GroupMask(facts(true, false, c_no_parent, c_no_parent, true, true, true, false)) == 0, "other section: no group");
		check(GroupMask(facts(true, true, 5, 7, true, false, false, true)) == 0, "other parent: no group");
		check(GroupMask(facts(true, true, c_no_parent, 7, true, false, false, true)) == 0, "picked up since the load: no group");
		check(GroupMask(facts(true, true, 7, c_no_parent, true, false, false, true)) == 0, "dropped since the load: no group");
		check(GroupMask(facts(true, true, c_no_parent, c_no_parent, false, true, true, false)) == 0, "no client object: no group");
		check(GroupMask(facts(true, true, c_no_parent, c_no_parent, true, false, false, false)) == eGroupBase, "plain entity: base");
	}

	void test_groups()
	{
		check(GroupMask(facts(true, true, c_no_parent, c_no_parent, true, true, true, false)) == (eGroupBase | eGroupCreature | eGroupSkeleton),
			"corpse / stalker / actor: base + creature + skeleton");
		check(GroupMask(facts(true, true, c_no_parent, c_no_parent, true, true, false, false)) == (eGroupBase | eGroupCreature),
			"monster without skeleton: base + creature");
		check(GroupMask(facts(true, true, c_no_parent, c_no_parent, true, false, true, false)) == (eGroupBase | eGroupSkeleton),
			"physics object: base + skeleton");
		check(GroupMask(facts(true, true, c_no_parent, c_no_parent, true, false, false, true)) == (eGroupBase | eGroupGroundItem),
			"ground item: base + ground item");
		check(GroupMask(facts(true, true, 12, 12, true, false, false, true)) == eGroupBase, "inventory child: base only");
		check(StashMask(eGroupBase, true) == (eGroupBase | eGroupItemState), "item part: stash covers State");
		check(StashMask(eGroupBase, false) == eGroupBase, "no item part: stash = written groups");
		check(StashMask(0, true) == 0, "not eligible: no stash");
	}

	void test_write_in_put_back()
	{
		const SFake record = make(1.f);
		const SFake record_copy = record;
		const unsigned mask = eGroupBase | eGroupCreature | eGroupSkeleton | eGroupGroundItem;
		SFake live = make(100.f);
		const SFake live_before = live;
		SFake stash = make(0.f);
		const unsigned stash_mask = WriteIn<SAccess>(live, record, mask, true, stash);
		check(stash_mask == (mask | eGroupItemState), "stash mask");
		SFake expect = record;
		expect.health = live_before.health;
		check(equal(live, expect), "write-in gives the record's values, other fields stay");
		fake_save(live, true);
		PutBack<SAccess>(live, stash, stash_mask);
		check(equal(live, live_before), "put-back gives the live values back");
		check(equal(record, record_copy), "the record is unchanged");
	}

	void test_records_unchanged_by_saves()
	{
		const SFake record = make(2.f);
		const SFake record_copy = record;
		SFake live = make(200.f);
		const SFake live_before = live;
		for (int i = 0; i < 5; ++i) {
			SFake stash = make(0.f);
			const unsigned sm = WriteIn<SAccess>(live, record, eGroupBase | eGroupGroundItem, true, stash);
			fake_save(live, true);
			PutBack<SAccess>(live, stash, sm);
		}
		check(equal(record, record_copy), "the record is unchanged by 5 saves");
		check(equal(live, live_before), "the live entity is unchanged by 5 saves");
	}

	void test_item_state_put_back_base_only()
	{
		// An inventory child: only the base group is written; the save moves State.position to the written o_Position.
		const SFake record = make(3.f);
		SFake live = make(300.f);
		const SFake live_before = live;
		SFake stash = make(0.f);
		const unsigned sm = WriteIn<SAccess>(live, record, eGroupBase, true, stash);
		check(live.num_items == live_before.num_items && std::memcmp(live.state, live_before.state, sizeof(live.state)) == 0,
			"base only: State not written in");
		check(live.client_data == live_before.client_data, "base only: client data not written in");
		fake_save(live, true);
		check(std::memcmp(live.state, record.pos, sizeof(record.pos)) == 0, "the save moved State.position");
		PutBack<SAccess>(live, stash, sm);
		check(equal(live, live_before), "base only: State put back");
	}

	void test_not_eligible_untouched()
	{
		const SFake record = make(4.f);
		SFake live = make(400.f);
		const SFake live_before = live;
		SFake stash = make(0.f);
		const unsigned sm = WriteIn<SAccess>(live, record, 0, true, stash);
		check(sm == 0, "not eligible: stash mask 0");
		check(equal(live, live_before), "not eligible: nothing written");
		PutBack<SAccess>(live, stash, sm);
		check(equal(live, live_before), "not eligible: nothing put back");
	}

	void test_counts_and_texts()
	{
		SCounts c;
		ResetCounts(c);
		Count(c, eGroupBase | eGroupCreature | eGroupSkeleton);     // corpse
		Count(c, eGroupBase | eGroupCreature | eGroupSkeleton);     // actor
		Count(c, eGroupBase | eGroupSkeleton);                      // physics object
		Count(c, eGroupBase | eGroupGroundItem);                    // medkit
		Count(c, eGroupBase);                                       // inventory child
		Count(c, 0);                                                // not eligible
		check(c.objects == 5 && c.creatures == 2 && c.skeletons == 3 && c.ground_items == 1, "counts");
		char line[256];
		std::snprintf(line, sizeof(line), KeptLineFormat(), c.objects, c.creatures, c.skeletons, c.ground_items);
		check(std::string(line) == "[tas] level_hardreload save: entry poses kept, 5 objects (2 creatures, 3 skeletons, 1 ground items)",
			"kept line text");
		check(std::string(NoSnapshotLine()) == "! [tas] level_hardreload save: no entry snapshot of this world, the save keeps the poses of this tick",
			"no snapshot line text");
	}
}

int main()
{
	test_eligibility();
	test_groups();
	test_write_in_put_back();
	test_records_unchanged_by_saves();
	test_item_state_put_back_base_only();
	test_not_eligible_untouched();
	test_counts_and_texts();
	if (g_failures) {
		std::printf("tas_entry_poses_test: %d failures\n", g_failures);
		return 1;
	}
	std::printf("tas_entry_poses_test: all ok\n");
	return 0;
}
