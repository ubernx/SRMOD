#pragma once

// The replay of a recorded live blast on the actor in an editor session (design 2026-12-09-tas-grenade-stable, A1 to A3).
// A3, the hook: one line in CExplosive::ExplodeWaveProcessObject, after the effect is known,
//   if (g_tas_editor_session) l_replay = TasEdLiveBlastOutcome(cast_game_object()->ID(), l_pGO, Initiator(), l_goPos, l_effect);
// Defined in TasEdSession.cpp. Plain types only, so that the game's files of the precompiled-header chain can include it.
//
// Answers 0 and changes nothing unless a session is active, the world is live, the blasted object is the actor, the
// initiator is the actor and the session's state is a run that pushes samples into the path (the first run, a simulation,
// play; never the Verify live run, eStateLive / eStateLiveBoot, which stays an untouched vanilla sample). Else: 1 when the
// outcome (centre, effect) was recorded as this run's for the run's cursor and item_id; 2 when the run compares its samples
// with the recorded path and the recorded outcome of this tick was written into centre and effect (also through the
// fallback of round 2 ruling 5: no record of this item, exactly one record on the tick, not yet used by this run).

class CObject;

int TasEdLiveBlastOutcome(u16 item_id, CObject* blasted, u16 initiator, Fvector& centre, float& effect);
