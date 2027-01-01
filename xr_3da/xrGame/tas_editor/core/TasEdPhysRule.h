#pragma once

// The notice rule of the frozen world's joined objects (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.3 and 6): the
// pure part, without the engine, so that the unit tests reach it. The glue (TasEdPhysics.cpp) keeps the flags per joined
// entry and applies these functions.
//
// influenced: the actor or the player's projectiles can have changed the object. legacy: the behaviour of before kept
// for objects that are not corpses (a non-ragdoll joined awake at the freeze, and its contact chain). Notice-eligible =
// influenced || legacy. A dead ragdoll joined at the freeze (awake, or asleep with its last update pending) has neither:
// it settles by itself, as live.

namespace tased {

// How an entry joined the simulated set.
enum EJoinPath {
	eJoinFreeze = 0,        // awake at the freeze (TasEdPhysFreezeBegin step 3)
	eJoinFreezeAsleep,      // a dead ragdoll asleep at the freeze with its last update pending (proc=1)
	eJoinContact,           // met with contacts by a simulated object (the joiner)
	eJoinActivated,         // woken by an engine path other than a contact (TasEdPhysJoinActivated): actor-caused
	eJoinDoor               // the door rule's motor (TasEdPhysDoorTick): actor-caused
};

struct SJoinFlags { bool influenced; bool legacy; };

// The flags at a join. joiner_influenced / joiner_legacy: the joining side's flags (only read for eJoinContact; the
// actor's character and a ghost are influenced). A projectile a live part threw is influenced on every path; a
// ragdoll is never legacy.
inline SJoinFlags JoinFlags(int path, bool joiner_influenced, bool joiner_legacy, bool ragdoll, bool live_projectile)
{
	SJoinFlags f = { false, false };
	switch (path)
	{
	case eJoinFreeze:       f.legacy = !ragdoll; break;
	case eJoinFreezeAsleep: break;
	case eJoinContact:      f.influenced = joiner_influenced; f.legacy = !ragdoll && joiner_legacy; break;
	default:                f.influenced = true; break;    // eJoinActivated, eJoinDoor
	}
	if (live_projectile)
		f.influenced = true;
	return f;
}

// What a contact with another side does to a joined entry (self). Influence passes only from an influenced side, never
// from a legacy-only one, and only to an entry that is not influenced yet. take_touch_xforms: self was not eligible
// before, so the moved test measures from its transforms now. raise_settling: bit 24 (a not-influenced ragdoll that was
// awake before this contact, i.e. still settling). raise_scripted: the held-back scripted bit 0 of a non-ragdoll, at
// the transition to eligible.
struct STouchResult { bool become_influenced; bool take_touch_xforms; bool raise_settling; bool raise_scripted; };
inline STouchResult PhysTouchRule(bool self_ragdoll, bool self_influenced, bool self_legacy, bool self_awake_before, bool self_scripted, bool other_influenced)
{
	STouchResult r = { false, false, false, false };
	if (!other_influenced || self_influenced)
		return r;
	const bool eligible_before = self_legacy;
	r.become_influenced = true;
	r.take_touch_xforms = !eligible_before;
	r.raise_settling = self_ragdoll && self_awake_before;
	r.raise_scripted = !self_ragdoll && self_scripted && !eligible_before;
	return r;
}

// Whether bit 23 "object moved" (and the displacement log) is tested for a joined entry: eligible and not touched while it
// settled (bit 24 already marks such a corpse, which keeps moving by itself).
inline bool MovedEligible(bool influenced, bool legacy, bool touched_settling)
{
	return (influenced || legacy) && !touched_settling;
}

// The sample notice of a foreign contact (a simulated side against a shell or character outside the set): today's notice
// when the simulated side is notice-eligible, else none (the glue logs a "by=settling" line instead).
inline unsigned ForeignNotice(bool eligible, unsigned notice)
{
	return eligible ? notice : 0u;
}

}
