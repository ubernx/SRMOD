#pragma once

// The level mesh collider's edge and vertex flags in lockstep (console "tas_editor_dev triflags <0|1>").
//
// dcTriListCollider (tri-colliderknoopc) keeps one flag byte per slot of the colliding geom's triangle
// cache: "this edge or vertex was already used by an earlier triangle of this collision". There is one
// collider for the level mesh, so every object shares the vector, and the engine only resizes it
// before a collision: the slots below its old size keep what earlier collisions, of any object and of
// an earlier load, left there, and a set flag skips an edge or vertex contact of the sphere and the
// cylinder. In lockstep that makes the actor's contacts depend on other objects and on earlier loads.
//
//	0	the engine as it is: resize
//	1	every collision with the level mesh starts with clear flags (assign), for every object
//
// Mode 1 acts only while TASLockstepActive(); with lockstep off the collider is the engine's in both
// modes. (A second mode, a vector of the local actor's own, was removed in bar hunt 3: it recognised
// the actor by the geoms' physics object, which the character switches off during crouch activation.)
//
// The proof switch "tas_editor_dev triflags_poison <0|1>": while 1 and lockstep is active, after every
// level mesh collision of a geom that is not the local actor's, the shared vector is grown to at least
// c_tas_triflags_poison_slots slots and every slot gets every edge and vertex flag: the worst neighbour.
// It exists only for the scenario mesh_flags.

struct dxGeomUserData;

extern int					g_tas_triflags;				// 0 or 1, above; the default is 1
extern BOOL					g_tas_triflags_poison;		// the proof switch

const u32 c_tas_triflags_poison_slots = 64;

// The geom's user data names the local actor's character as its physics object. A few pointer reads,
// independent of the contact dump.
bool	TasEdMeshFlagsActorGeom		(dxGeomUserData* data);
