#pragma once

// The actor savestate of the TAS editor (spec 7.5, amendments K1 to K6, K8, K9, F13): the state of the
// actor and of everything its run reads, captured at a tick boundary, exact enough that a run continued
// from a restore is bit-identical to the run that was not interrupted. The checkpoints of the session
// are built on it. The field visitor is TasEdStateIO.h; the chunks are described in
// TasEdSavestate.cpp (order, clocks, replayer, strafebot, random, console values, view),
// TasEdSavestatePhysics.cpp (body, character, geoms, movement control), TasEdSavestateActor.cpp
// (actor, cameras, conditions, wounds, inventory, HUD items, material) and TasEdSavestateWorld.cpp
// (physics world counters, scheduler stamp, the frozen world's latch, the client's packet queue and
// game-time anchors, the restore fix-ups).
//
// Tick 0 in the early start mode (tas_replayer_level_scripts_early 1) is a reload-only target: its
// start point lies inside the precache, which counts rendered frames and not ticks, and while the
// level synchronises the client's queue holds the spawn packets, which a restore would deliver a second
// time. StateCanCapture refuses there, so the session reaches tick 0 by a reload; every later tick and
// tick 0 of the other start mode are restore targets.

namespace tased {

struct SStateBlob {
	xr_vector<u8>	bytes;
	u32				tick;					// g_tas_tick of the boundary (the clock as stored)
	bool			first_update_pending;	// the actor's real-time scheduler item was not registered yet (early start point)
	SStateBlob() : tick(0), first_update_pending(false) {}
};

bool StateCanCapture(string128& out_why);                          // FALSE without an actor, with a dead actor, while the server holds delayed events, or while the game is paused
void StateCapture(SStateBlob& out, bool at_start_point);           // at a tick boundary; at_start_point: taken inside the autostart decision point (clocks stored as before that tick advanced)
bool StateRestore(const SStateBlob& in, string128& out_error);     // in PlanFrame only; the next frame must be a tick or a hold
bool StateEqual(const SStateBlob& a, const SStateBlob& b, string128& out_field);   // compares the simulation chunks of two captures of the same tick; names "chunk.field" of the first difference
u32  StateNormalizedHash(const SStateBlob& blob);                  // stamps relative to their clock, a "none" stamp as it is; random state, pointers and cosmetic chunks left out
bool StateNormalizedDiff(const SStateBlob& a, const SStateBlob& b, string128& out_field, string1024* out_all = 0,   // the view of StateNormalizedHash, also for captures of two loads: true when equal, else "chunk.field" of the first difference (and all of them, as many as fit);
                         const char* const* listed = 0, u32 listed_count = 0, string1024* out_listed = 0,   // the listed fields ("chunk.field") do not count: their differences go into out_listed, with by how much b differs from a;
                         const u32* listed_groups = 0);                                                     // their group numbers (0: none): the fields of one group must differ by one amount (else that counts), each group's offset goes into out_listed
void StateNewLoad();                                               // every boot of the session: the blobs of earlier loads are refused by StateRestore from now on
bool StateRestoredSinceLoad();                                     // a restore succeeded since the last StateNewLoad: the world descends from a restore (ruling R1 of Task 12's fix round 2)
void StateFaultInject(LPCSTR field, u32 delay_ticks = 0);          // test switch: the next restore flips the lowest bit of that field after writing it; "" clears; with a delay the
                                                                   // flip comes that many frozen ticks after that restore (StateFaultTick, StateFaultApply): a fault that shows late
bool StateFaultTick();                                             // after every frozen tick: TRUE when a delayed fault is due on this boundary (the batch of ticks should end there)
bool StateFaultApply();                                            // in PlanFrame: a due delayed fault is applied by restoring the state just captured, with the flip; FALSE when none is due
void StateDescribe(const SStateBlob& blob);                        // logs every field of the blob (chunk, name, kind, size, offset)
bool StateFieldOffset(const SStateBlob& blob, LPCSTR field, u32& out_offset, u32& out_size);   // test: where the first field named "chunk.field" lies in the blob
void StateLogWounds();                                             // test: logs the actor's wounds, "[tas_editor] wounds count=<n> <bone>:<size>..." (sizes as the hex words of their bits)

}
