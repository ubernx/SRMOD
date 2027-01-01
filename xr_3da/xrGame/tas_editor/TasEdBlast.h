#pragma once

// The blast of a predicted grenade in the TAS editor's frozen world (design 2026-12-08-tas-grenade-prediction, N7 to N11,
// N14). The explosion a grenade ghost's fuse fires runs the game's own steps on the thrown item's CExplosive part (the item
// lends its section values and never explodes itself: CExplosive::TasBlastBegin, TasBlastEffect, TasBlastHit); the wave
// takes three entries a frame from the back of the blasted list as CExplosive::ExplodeWaveProcess does; the actor's entry
// sends the game's own hit, its effect computed with a stand-in for the actor's animated box (core/TasEdBlastBand.h), and
// the landing in CActor::Hit marks it (bit 31) and adds its spread to the strike band. Everything here acts only with
// TasFrozenGrenadesActive(); live, CActor::Hit's pair writes only the evidence line of the actor's own grenade (behind
// tas_event_log).

struct STasEdGhost;
class CActor;
struct SHit;

// TasEdPhysGhostActivatePending, after the activations: a fired grenade ghost explodes (N7, N9, N10, N11). Without its lending
// item (never expected) it raises nadeskip and does nothing else.
void  TasEdBlastExplode        (STasEdGhost& g);
// The wave of every exploded ghost, three entries a frame from the back of its list, from the explosion's frame on, only in a
// frame in which live's objects update. Called at the end of TasEdPhysGhostActivatePending's explosion step (before_actor
// true) and at the start of TasEdPhysRagdollUpdate (false, after every UpdateCL); it runs only where before_actor equals
// tased::kBlastWaveBeforeActor (the phase live's wave has against the actor's own UpdateCL).
void  TasEdBlastWave           (bool before_actor);
u32   TasEdBlastWaveLeft       (u32 serial);           // the entries the ghost's wave has still to process
// The blasted set (N9): the ids of the loose shells a blast found that the run had not joined. TasEdPhysJoin calls this for
// every join: a blasted object that joins raises the unvouching nadepush (live the blast moved it) and leaves the set. At
// most c_tas_blasted_max ids per freeze; a blast that finds the set full raises nadepush at once. Captured, restored and
// hashed with the world chunk (TasEdSavestateWorld.cpp).
const u32 c_tas_blasted_max    = 256;
void  TasEdBlastJoined         (u16 id, LPCSTR name);
xr_vector<u16>& TasEdBlastBlasted();
// A blast hit has landed on the actor in this frozen world (fixer round 2): the actor's path after it is approximate (the
// launch, N8), so the camera distance of a later scheduled update of a virtual fake or a grenade ghost is approximate too and
// its fuse is uncertain (N5). Set at a frozen landing, emptied by TasEdBlastReset, captured, restored and hashed with the
// blasted set (TasEdSavestateWorld.cpp).
bool& TasEdBlastLaunched       ();
// CExplosive::TasBlastBegin, around the explosion box (fixer round 2): Hold, after the list's query, saves the state of every
// listed body the frozen world neither simulates nor joins (a living character's physics character, an artefact, a breakable,
// an explosive or any other foreign shell): the box's side steps take the vanilla NearCallback tail for it and would wake,
// merge and move it, and no checkpoint holds it. Release, after the box's place is read, puts each one back; one that the
// box moved is logged and raises the unvouching nadeobj (its push is not predicted).
class CPhysicsShellHolder;
void  TasEdBlastHoldBodies     (CPhysicsShellHolder* const* list, u32 count);
void  TasEdBlastReleaseBodies  ();
// An explosion whose camera shake has an uncertain start can play now (N11): a grenade ghost with an uncertain fuse whose
// window is open lies within kNadeShakeReach of the actor, or the effExplodeHit effector a frozen explosion of such a ghost
// made is still alive. section: that grenade's.
bool  TasEdBlastShakeUncertain (LPCSTR& section);
// A blast is in progress (a wave has entries left, a hit is under way to the actor) or a camera shake made in a frozen tick is
// alive: StateWorldCanCapture refuses (no checkpoint holds them). why: the refusal's words.
bool  TasEdBlastBusy           (LPSTR why, u32 size);
// After every restore: the wave lists and the pending hits emptied, the shake's state cleared and the actor's effExplodeHit
// effectors removed when a frozen tick made them; the blasted set is left to the world chunk.
void  TasEdBlastRestoreCleanup ();
// The same and the blasted set emptied: TasEdPhysReset (a live run's start, a reboot by the epoch rule, the session's end, the
// level's destruction) and TasEdWorldSetFrozen in both directions.
void  TasEdBlastReset          ();
// CActor::Hit: Begin is true for an explosion hit whose who is the actor, in a frozen tick for a pending blast hit (its weapon
// the record's item), live with tas_event_log for the actor's own explosive (the evidence line); End runs after the hit.
bool  TasEdBlastHitBegin       (CActor* actor, const SHit* hit);
void  TasEdBlastHitEnd         (CActor* actor);
