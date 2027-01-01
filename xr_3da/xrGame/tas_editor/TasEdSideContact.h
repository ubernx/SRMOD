#pragma once

// What stands next to the local actor, and the actor's friction, in lockstep (bar hunt 3).
//
// The actor's character has a cap sphere above its head and three restrictor cylinders that collide only
// with other physics objects. A contact of either sets b_side_contact on the character without a joint
// (PHSimpleCharacter.cpp TestPathCallback, PHActorCharacter.cpp InitContact). Every mesh contact of the
// same step then counts its friction as 1 instead of the surface's, so m_friction_factor becomes 1.0
// instead of 0.8, and the control force and the side friction of PhTune grow by a quarter. Other
// objects also collide with the actor between its steps (an NPC's TryPosition through step_single,
// StepTouch, activation steps), and what they write into the character reaches its next step.
//
// The lines, always compiled in, written only in lockstep and only for the local actor's character, at
// most c_tas_side_lines of each kind per load (the count restarts when the local actor spawns):
//	[tas_editor] side contact tick=<tick> in_step=<0|1> geom=<cap|restrictor|body> by=<name or class>
//		another object set a side contact on the actor's character: its cap or a restrictor touched the
//		object, or a body geom of the actor touched it (a contact with another object counts friction 1)
//	[tas_editor] friction tick=<tick> factor=<bits>
//		the first step in which the actor's friction factor differs from the value its contacts' surfaces
//		alone give (written again when it differs after a step in which it did not)
// The rule, an option of the dev host, "tas_editor_dev sidecontact <0|1>" (0 the engine as it is, the
// default; 1 the rule; shown in the info line of tas_editor_dev), acts only in lockstep and only on the
// local actor's character:
//	(a) outside a step that steps the actor, a contact that reaches the actor's character (the cap's
//		callback, CPHActorCharacter::InitContact) leaves the character's contact state as it was: the
//		state that PhDataUpdate clears, the ground and wall contact normals and positions, the collision
//		damage and the foot material are saved before and restored after it, and a matching restrictor
//		adds no special joint and does not enable the actor. The other object is handled as before.
//	(b) inside a step that steps the actor, a side contact that only the cap or a restrictor reported
//		does not make the actor's mesh contacts count friction 1: the friction rule of
//		CPHSimpleCharacter::InitContact reads the side contact of the actor's own hat instead. A body
//		contact with another object keeps friction 1, and b_side_contact keeps its other readers.
// With lockstep off, the engine is untouched in both settings.
//
// The lines name the proof switch's contacts "by=poison".
//
// The proof switch "tas_editor_dev sidecontact_poison <from_tick> <to_tick>" (a from_tick below 0 is off):
// on every tick of the range in lockstep, one contact of the local actor's stalker restrictor is handed
// to the restrictor's callbacks and to the character's InitContact the way CollideIntoGroup hands over the
// contact of a dynamic object inside that restrictor (the object's own side is absent): once between
// two ticks (CPHWorld::OnFrame, before the lockstep steps of the frame, where an NPC's TryPosition runs)
// and once inside the tick's first scheduled step, before the collisions. It exists only for the
// scenario side_contact.
//
// in_step is 1 inside a physics step that steps the actor: a scheduled step, or a step while the actor is
// not frozen (its own activation); 0 is everything else (between two ticks, StepTouch, the activation
// step of another object, which freezes the actor).

struct dxGeom;
struct dxGeomUserData;
class CPHObject;

const u32 c_tas_side_lines = 20;

extern int		g_tas_ph_step_depth;		// CPHWorld::Step nesting, kept by CPHWorld::Step

// ch is the local actor's character and lockstep is active. Cheap enough for every contact.
bool	TasEdSideContactActor			(const CPHObject* ch);
// Inside a physics step that steps the local actor (above).
bool	TasEdSideContactInStep			();

enum ETasSideGeom { eTasSideCap = 0, eTasSideRestrictor, eTasSideBody };
// A side contact of the local actor's character by another object (call only when TasEdSideContactActor).
void	TasEdSideContactLine			(int geom, bool in_step, dxGeomUserData* other_data, dxGeom* other_geom);

// The friction line. The surface value is the largest surface friction of the contacts that reached the
// friction rule of CPHSimpleCharacter::InitContact in this step, as if no side contact and no object had
// been there.
void	TasEdSideContactSurface			(float mu);			// a contact of the local actor reached the rule
void	TasEdSideContactCheckFriction	(float factor);		// PhTune of the local actor: the factor it uses
void	TasEdSideContactStepCleared		();					// PhDataUpdate of the local actor cleared the step's state

// The rule (an option, off by default).
extern int		g_tas_sidecontact;				// 0 or 1, above; the default is 0
class CPHSimpleCharacter;
// (a): ch is the local actor's character, the fix is on, lockstep is active and no step steps the actor.
bool	TasEdSideContactGuard			(const CPHObject* ch);
// (b): the same inside a step that steps the actor.
bool	TasEdSideContactOwnOnly			(const CPHObject* ch);
// (a): the character's contact state around one contact (not nested).
void	TasEdSideContactSave			(CPHSimpleCharacter* ch);
void	TasEdSideContactRestore			(CPHSimpleCharacter* ch);
// (b): the local actor's hat reported a side contact in this step; read by the friction rule.
void	TasEdSideContactHat				();
bool	TasEdSideContactHatSide			();

// The proof switch.
extern s64	g_tas_sidecontact_poison_from;		// -1 off
extern s64	g_tas_sidecontact_poison_to;
// CPHWorld: between the steps (in_step false) or in a scheduled step before its collisions (true).
void	TasEdSideContactPoison			(bool in_step);

// CActor::net_Spawn of the local actor: a new load, the line counts restart.
void	TasEdSideContactActorSpawned	();
