#pragma once

// The development host of the engine's editor host interface (TASEditorHost.h): it proves that hold
// frames, tick batches and a render camera leave a replayed script alone. It is the only user of the
// host until the editor session exists, and it refuses to start while one is active.
//
// Console: tas_editor_dev <off | ticks <k> | hold <frames> | cam <dx> <dy> <dz> | frozen <0|1> | contacts <0|1>>
//	ticks k		while a replayer program runs and the precache is over, every frame is a batch of exactly k ticks
//	hold n		the next n frames after the precache are hold frames (a hold given during the precache waits for its
//				end); the command prints "[tas_editor] dev hold <n> precache=<frames left>"; then "[tas_editor] dev hold done frames=<n> tick_before=<t> tick_after=<t>"
//	cam d		every render looks from the actor's device camera moved by d in world axes
//	frozen m	from the tick on which a replayer program starts, the world is frozen (1) or live (0); when the
//				program ends: "[tas_editor] dev frozen ticks=<n> lua_suppressed=<n> events_dropped=<n> notices=<hex>
//				sched_skipped=<n> objects_skipped=<n> ph_skipped=<n> others_updated=<n> lua=<binder>/<tasks>/<conditions>/<borders>/
//				<effectors>/<items>/<use>" (scheduler items, object updates and physics objects in the step loops the freeze skipped, scheduler updates of other objects that ran) and
//				the world is live again
//	contacts m	diagnostic (1 on): while a replayer program runs, every tick with a notice or a contact other than
//				the ground prints "[tas_editor] dev contact tick=<n> contact=<hex> notices=<hex> object=<name>";
//				the world is not frozen by it
//	triflags m	the level mesh collider's edge and vertex flags in lockstep (TasEdMeshFlags.h): 0 the engine's,
//				1 cleared for every collision; "off" leaves it as it is
//	triflags_poison m	the proof switch of the scenario mesh_flags (TasEdMeshFlags.h); "off" sets it to 0
//	sidecontact m	what stands next to the local actor in lockstep (TasEdSideContact.h): 0 the engine's (the default),
//				1 the rule; "off" leaves it as it is
//	sidecontact_poison f t	the proof switch of the scenario side_contact (TasEdSideContact.h): a side contact of the
//				local actor on every tick from f to t; a negative f is off, and "off" sets it off
//	off			ends all of them and the session

void TasEdDevHostCommand(LPCSTR args);
