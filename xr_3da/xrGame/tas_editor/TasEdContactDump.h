#pragma once

// TAS editor dev host, diagnostic "contactdump" (console "tas_editor_dev contactdump <0|1> [from_tick to_tick]").
// While it is on and a replayer program runs, every physics step of a tick inside the window writes
// lines into a ring buffer of the last 24000 lines (a whole Bar program needs about 12000): one per contact of the actor's character
// (raw from the collider and as handed to the solver, the other geom's class and owner, the triangle of
// a mesh contact), one per collision of an actor geom with the level mesh (the triangle cache and the
// shared edge and vertex flags of the mesh collider before the collision), one per edge or vertex
// contact that those flags suppressed, and one per step (solver seed, floating-point control words,
// the actor's island and velocity before the solve, after it and after the data update). The ring is
// written to the log when the program ends. Off, every hook is behind the one flag g_tas_contact_dump.
//
// Bar hunt 2 adds, all read only: the other side's material (slowdown, passable, flotation) on every
// contact line; an "eff" line whenever a contact body effector (the slowdown drag) is created on or
// merged into the actor's body, with the collision that did it and the step kind; and on the step line
// the actor body's force accumulator and effector pointer just before the solve and the character's
// control state (is_control, b_lose_control, b_external_impulse, friction factor, acceleration).

struct dxGeom;
struct dContactGeom;
struct dContact;
struct dxGeomUserData;
struct dxBody;
struct SGameMtl;

extern BOOL g_tas_contact_dump;		// the dump is on and a replayer program runs

// The dev host.
void	TasEdContactDumpSet			(BOOL on, u64 from_tick, u64 to_tick);
BOOL	TasEdContactDumpOn			();
void	TasEdContactDumpFrame		(BOOL running);		// once per planned frame: arms the hooks, writes the ring after a program

// CPHWorld::Step, only while g_tas_contact_dump is set.
void	TasEdContactDumpStepBegin	(u64 scheduled_steps, unsigned long seed, bool scheduled);
void	TasEdContactDumpBeforeSolve	();
void	TasEdContactDumpAfterSolve	();
void	TasEdContactDumpStepEnd		();

// CollideIntoGroup (Physics.cpp), only while g_tas_contact_dump is set.
void	TasEdContactDumpCollideBegin();									// before dCollide
void	TasEdContactDumpCollided	(const dContact* contacts, int n);	// after dCollide: the raw contacts
void	TasEdContactDumpContact		(int index, const dContact& c, dxGeomUserData* data_1, dxGeomUserData* data_2, bool joint, bool do_collide,
									 SGameMtl* material_1, SGameMtl* material_2);
// add_contact_body_effector (Physics.cpp), only while g_tas_contact_dump is set: merged is whether the
// body already carried an effector.
void	TasEdContactDumpEffector	(dxBody* body, const dContact& c, SGameMtl* material, bool merged);

// The level mesh collider (tri-colliderknoopc), only while g_tas_contact_dump is set.
void	TasEdContactDumpTriBegin	(dxGeom* primitive, u32 vector_size_before, u32 cache_size, bool requeried, const u8* flags);
void	TasEdContactDumpTriContacts	(dContactGeom* contact, int skip, int first, int end, int tri);
void	TasEdContactDumpSuppressed	(int tri, int slot, u8 mask, bool would_touch);	// an edge or vertex test skipped for a set flag
void	TasEdContactDumpTriEnd		();
