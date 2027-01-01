#pragma once

// TAS trace: one exact record per game tick, written to $logs$\tas_trace_<name>.txt.
// Observes only; compare two traces offline with tools/tas_trace_compare.py.
// Lifecycle is bound to the replayer script: tas_trace <name> arms, the replayer begins the
// armed trace on the first advancing tick of the script and ends it when the script stops.
// Records are relative to the trace start (tick, steps and time are 0 in record 1).
class CGameFont;

// One record of the trace with absolute values; a trace file stores tick, steps and time
// relative to its first record.
struct STASTraceRecord
{
	u64 tick; u64 steps; u32 time_ms;
	float pos[3]; float vel[3]; float yaw; float pitch;
	u32 mstate; u32 mstate_wishful; int airborne;
};

// What the header of a trace file states about the build and the settings of the run.
struct STASTraceHeader { char build[64]; u32 fixed_step_bits; int ph_iterations; int lockstep; int mt_physics, mt_network, crows_disabled; u32 fpu, sse, bindings; };

ENGINE_API BOOL		TASTraceBuildRecord(STASTraceRecord& out);		// FALSE when there is no actor or the tick did not advance
ENGINE_API void		TASTraceSnapshotHeader(STASTraceHeader& out);
ENGINE_API BOOL		TASTraceWriteFile(LPCSTR name, const STASTraceHeader& header, const STASTraceRecord* records, u32 count);	// same bytes as a recorded trace

ENGINE_API void		TASTraceArm(LPCSTR name);		// stores the name; begins at once if a script is running
ENGINE_API void		TASTraceBeginArmed();			// begins the armed trace and clears the arm (one trace per arm)
ENGINE_API BOOL		TASTraceArmed();
ENGINE_API void		TASTraceDisarm();
ENGINE_API void		TASTraceBegin(LPCSTR name);		// internal: opens $logs$\tas_trace_<name>.txt, writes header, resets hash
ENGINE_API void		TASTraceEnd();					// writes "# end records=<n> hash=<hex>", closes
ENGINE_API BOOL		TASTraceActive();
ENGINE_API u32		TASTraceHash();					// running FNV-1a over every record line
ENGINE_API void		TASTraceOnFrame();				// samples one record when a tick was taken this frame
ENGINE_API void		TASTraceRender(CGameFont& F);	// one HUD line

// The run check (plan 2026-12-03-tas-loot-live-vs-true, R): while armed by the replayer, every record TASTraceOnFrame takes
// is hashed in memory as a trace file would hash it (tick, steps and time relative to the first record; no file, tas_trace
// may be off), with the running hash after every block records, and the actor's E1 fields after each record
// (IGame_Level::tas_run_extra_read). Read-only.
// limit (0 = none): the hasher takes at most limit records; a record beyond it sets over and is not hashed, so the state
// stays that of records [0, limit) (the stored finish).
struct STASRunHashState { u32 records; u32 hash; BOOL extra_valid; float weight; u32 items, belt, inv_hash, bag; BOOL over; };
ENGINE_API void		TASRunHashBegin(u32 block, u32 limit);	// starts hashing from the next record on
ENGINE_API BOOL		TASRunHashOver();				// a record beyond the limit came
ENGINE_API void		TASRunHashEnd();
ENGINE_API BOOL		TASRunHashActive();
ENGINE_API void		TASRunHashRead(STASRunHashState& out, std::vector<unsigned>& prefix);
