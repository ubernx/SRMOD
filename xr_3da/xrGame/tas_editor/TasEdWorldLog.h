#pragma once

// The world around the actor, per tick, for the tests (plan 3 Task 19). The trace holds the actor only;
// this log shows whether the monsters and stalkers of a level repeat between two replays.
//
// Two console values, both off by default and never written to user.ltx (their Save is empty):
//	tas_test_world_log <0|1|2>
//		1: on every advancing lockstep tick, one line
//			[tas_test] world tick=<g_tas_tick> n=<creatures> hash=<8 hex> live=<8 hex> rnd=<8 hex>
//		   hash is FNV-1a over every online creature (CCustomMonster: the monsters and the stalkers, the
//		   actor not counted), in the order of the level's object list: its ID, its position and its view
//		   direction (XFORM's k row) as float bits, its health, whether it is alive, the ID of the enemy its
//		   memory has selected (0xFFFF for none), for a monster the type of its current state (else -1), and
//		   the velocity of its physics character (0 without one). live is the same hash over the living
//		   creatures only (corpses left out). rnd is the word of the global generator ::Random at the start
//		   of this tick's FrameMove, before the tick's seed (TASLoadClockRandomWord, TASLoadClock.h): it holds
//		   every draw of the previous tick's update and of the previous frame's render. (Read after the seed,
//		   as the first statement of CGamePersistent::OnFrame is, it would be the seed and could not differ.)
//		   On the first advancing tick of a replay (the replayer began to run on that frame or on a frame
//		   since that wrote nothing), the start lines below.
//		2: as 1, and on each of the first 300 ticks of a replay one line per creature
//			[tas_test] world obj tick=<t> id=<id> name=<name> hash=<8 hex> pos=<x> <y> <z> enemy=<id> state=<n>
//				vel=<x> <y> <z> dir=<x> <y> <z> health=<h>
//		   (the floats as float bits; vel is the velocity of its physics character), to find the creature that
//		   parts first.
//	tas_test_world_object <name>
//		with tas_test_world_log on, on every such tick one line
//			[tas_test] world object tick=<t> name=<name> pos=<x> <y> <z>
//		   (float bits), or "absent" when no object of that name is in the level. An empty name ("") is off.
//
// Start lines (Step 2 of the task: the state a replay begins in):
//	[tas_test] world start tick=<t> rnd=<8 hex> frame=<dwFrame> tglobal=<dwTimeGlobal> tserver=<timeServer>
//		gtime=<level game time> envtime=<environment game time> alife=<ALife game time> steps=<scheduled steps>
//		step=<dwTimeGlobal less that of the previous frame> frame_ms=<dwTimeContinual less that of the previous frame>
//		tick_ms=<TASLockstepTickMs()>
//		(step, frame_ms and tick_ms show the clock's step at the replay's first tick: after a script started in a
//		live world, the step at the lockstep entry)
//	[tas_test] world start objects=<n> order=<8 hex> creatures=<n> creature_order=<8 hex>
//	[tas_test] world start sched items=<n> rt=<n> names=<8 hex> times=<8 hex>
//		names hashes the scheduler's queue (the heap array, in its order) by the items' names; times hashes
//		each item's due time and time of last execution relative to dwTimeGlobal
//	[tas_test] world start rng random=<8 hex> random32=<8 hex> alife=<8 hex> spawns=<8 hex> switch=<8 hex>
//		server_objects=<n> server_rng=<8 hex> players=<n> player_rng=<8 hex> collections=<n> collection_rng=<8 hex>
//		the generators of xrGame the AI draws from whose state can be read without a draw:
//		random		::Random (xrCore), one per process, seeded from the processor's clock at the process's start
//					(FPU::initialize, xrCore/_math.cpp); with the replayer on seeded at a load's start and on every
//					tick from the tick counted from the load (TASLoadClock.h); the word logged is the one before
//					this tick's seed, as rnd;
//		random32	::Random32 (random32.cpp), one per process, starts at 0, drawn by the stalkers' actions;
//		alife		the ALife simulator's CRandom32, seeded from the real-time counter when the simulator is made;
//		spawns		the spawn registry's CRandom, seeded from the real-time counter when it is made;
//		switch		the switch manager's CRandom, seeded from the real-time counter when it is made (no draw from
//					it was found in this build; logged so that its absence is visible);
//		server_rng	a hash over the ID and the CRandom of every ALife server object (CSE_ALifeObject), each seeded
//					from the real-time counter when the object is made;
//		player_rng	a hash over the ID and the CRandom32 of every creature's sound player (CSoundPlayer), seeded
//					from the real-time counter when the creature is made;
//		collection_rng	a hash over the type and the CRandom32 of every sound collection of those players; a
//					collection is made once per process (sound_collection_storage.cpp) from the real-time counter
//					and shared by every player with the same parameters, so its state runs on across loads.
//		With the replayer on (plan 3 Task 20, TASLoadClock.h) random32, alife, spawns, server_rng, player_rng and
//		collection_rng take seeds that repeat in every load; switch keeps its seed from the real-time counter (no draw
//		from it was found).
//		Generators whose state cannot be read without changing the game are not in the line: the stalkers'
//		look-out actions (CRandom32 members of their planners' actions, seeded from the real-time counter) and
//		the C runtime's rand(). That is the scripts' generator: Lua's math.random calls it (xrLua/src/lmathlib.c),
//		and more than fifty of the game's scripts draw from it (the stalkers' movement and animation managers
//		among them), as does WeaponFire.cpp; it is seeded in single play by the main menu's script from the
//		game's clock (math.randomseed(time_global()), ui_main_menu.script), by perlin.cpp and by the particles'
//		noise (srand(1)). Its state is per thread and cannot be read without a draw (it can be set with srand).
//	with tas_test_world_log 2, one line per scheduler item:
//	[tas_test] world sched <index> <rt|q> <name> due=<due - tglobal> last=<last - tglobal>
//
// The lines are written only while tas_test_world_log is not 0, only in lockstep (TASLockstepActive) and
// only on frames on which a tick advanced; they change nothing in the game. Called from
// TasTestDriverOnFrame, the first statement of CGamePersistent::OnFrame: the state is the one the previous
// tick left, as in the trace.

extern int		g_tas_test_world_log;			// 0 off (the default), 1 hash lines, 2 hash and per-creature lines
extern string64	g_tas_test_world_object;		// "" off

void TasEdWorldLogOnFrame();
