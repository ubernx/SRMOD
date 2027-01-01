# TAS lockstep mode

## Overview

Lockstep mode makes a TAS script replay the same way every time. Without it, the game advances by however much wall-clock time the last frame took. Physics step counts, scheduler slices and script waits then depend on frame rate, vsync and background load, and two runs of the same script from the same save drift apart.

In lockstep the engine advances in fixed logical ticks. Each tick runs a fixed number of physics steps and a fixed amount of game time, no matter how long the frame took to render. Script waits are measured in ticks, steps and logical milliseconds instead of real time.

The goal of lockstep mode is that the actor's movement is bit-identical between runs. The NPCs and the ALife world are not guaranteed to repeat.

## Quick start

1. Load the save the script starts from.
2. Press F5 (`tas_replayer_run`) to start the script, or let a level script autostart after the load. F4 (`tas_replayer_stop`) stops it.
3. With the defaults (`tas_lockstep_auto 1`), lockstep turns on by itself: when the loading screen appears with `tas_replayer` on (at the first loading title), so every frame after the load and the wait before an autostart are already tick-timed, or when you press F5. Stopping the script restores `tas_lockstep 0`. Real keyboard and mouse input is ignored while the script runs; the console still works.

To check that a route is deterministic, record a trace of each run and compare them (see "Trace and compare").

## Console commands

| Command | Values | Default | Meaning |
|---|---|---|---|
| `tas_lockstep <n>` | 0..4 | 0 | Physics steps per logical tick. 0 = lockstep off. 1 = one step per tick, a 10 ms tick with the default `ph_frequency` 100. N > 1 gives an N x 10 ms tick. The tick must be a whole number of ms; the command warns if it is not (see "Known limits"). |
| `tas_lockstep_auto <0\|1>` | 0, 1 | 1 | When 1 and `tas_lockstep` is 0, lockstep is set to 1 when the loading screen appears with `tas_replayer` on (at the first loading title) and when a script starts; stopping the script, or an autostart that finds no script, restores 0. If you set `tas_lockstep` yourself, it is left alone. |
| `tas_stamina_mapswitch <0\|1>` | 0, 1 | 1 | When 1, a level change credits the actor the stamina it regains standing still in the new level's fixed load time (a table measured on the developer's PC, in `xr_3da/TASStaminaMapswitch.h`), turned into game time at the game's time factor: about 0.05 of the bar per second of fixed load time at the time factor 10, capped at the full bar, applied when the actor appears on the new level. It applies only when lockstep runs at the spawn (`tas_lockstep` 1..4; with `tas_replayer` and `tas_lockstep_auto` on the replayer switches lockstep on at the load; with `tas_lockstep` 0, `tas_lockstep_auto` 0 and `tas_replayer` on there is no credit, since about 5 s of the load still becomes game time after the arrival) and the level was loaded from the level change's autosave while that autosave is still the last save this game process wrote and is unchanged on disk. The log prints `[tas] map switch: stamina <old> -> <new> ...` for each credit, and `[tas] load: <ms> ms ...` with the real length of every full load while it is 1 (for comparison only; it never changes the credit). When 0, nothing is credited and nothing of this runs (the behaviour before this setting). See "A load costs no game time" below. |
| `tas_stamina_art_regen_true <0\|1>` | 0, 1 | 0 | When 1, belt artefacts restore at their full rate per game second: every actor update's game time counts on the 0.1 s belt clock. When 0 (vanilla) the update that applies the clock drops its own time, so an artefact gives half its rate in lockstep 1 and k/(k+1) of it at a free frame rate. Stamina, health, bleeding and radiation restores share the clock. See `docs/general-purpose-manual.md`, the switch table entry. |
| `tas_zone_crows <0\|1>` | 0, 1 | 1 | When 1, lockstep updates an anomaly (every anomaly class, radiation fields included) only when normal play would: after its scheduled update, at the end of its own update while the camera is within 30 m of its origin, and when it appears or wakes (switches to fast mode when the camera comes within 50 m of its bounding sphere). Drawing never decides it. Normal play updates a far anomaly once per scheduled update, so a big radiation field ticks slowly when the actor is at its edge. Lockstep used to update every anomaly every tick, so such a field hit about ten times as often (`mil_zone_radioactive_average_0002` on `l07_military`: about 11 hits in 2 s instead of 0 or 1). Other objects are still updated every tick. When 0, every anomaly is updated every tick (the behaviour before this setting); use it to replay scripts verified before. It does nothing outside lockstep or in multiplayer. See "How lockstep changes the game". |
| `tas_lockstep_realtime <0\|1>` | 0, 1 | 0 | When 1, frames are paced to wall-clock time. When 0, the game runs as fast as it renders: a fast PC plays the route faster than real time, a slow one slower, with the same result. |
| `tas_block_real_input <0\|1>` | 0, 1 | 1 | When 1, real keyboard and mouse input to the game is dropped while a script runs. These keys still pass through: `` ` `` (console), F4 (stop), Alt (left and right), Esc. While the console is open it receives every key, so commands can be typed during a replay. The value is applied when the next script starts and, with `tas_replayer_level_scripts_early` on, when the loading screen appears; the block then lasts until the autostart starts a script or gives up. Changing it during a running script has no effect on that script. |
| `tas_replayer_ui_isolation <0\|1>` | 0, 1 | 0 | When 1, while a program runs in lockstep, the game's windows depend on the script only: the double click is decided by the tick clock, the cursor and the windows' input state are reset before the program's first window or cursor input, and, with `tas_block_real_input` 1, game code reads held real keys and mouse buttons as up. See "What the loot prediction changes in a replay". |
| `tas_trace <name>` | name, max 63 chars, no `\` `/` `:` `..` | - | Arm a trace: `tas_trace_<name>.txt` in the `$logs$` folder is opened on the first tick of the next script and closed when that script stops. If a script is already running, recording starts at once. One trace per `tas_trace` (see "Trace and compare"). |
| `tas_trace_stop` | - | - | Close the trace now and disarm a pending one. The log prints the record count and a hash. |

Compare tool (run from the repository root):

```
python tools/tas_trace_compare.py a.txt b.txt
```

| Exit code | Output starts with | Meaning |
|---|---|---|
| 0 | `identical: N records` | Same header, same records. |
| 1 | `first divergence at record R (line L), field F: x vs y` | Records differ; the first differing field is named. |
| 2 | `header mismatch: key: ...` | Run conditions differ (lockstep value, `ph_iterations`, key bindings, FPU state...). Also returned for wrong usage. |
| 3 | `record count differs: A vs B (first K identical)` | One trace is a prefix of the other. |
| 3 | `unterminated: record count differs: ...` or `unterminated trace: <file>` | A trace has no `# end` line: the game did not close it (crash, or the trace is still open). |

## How lockstep changes the game

While `tas_lockstep` is 1..4:

- Game time advances by a fixed tick each frame instead of by the measured frame time.
- Physics runs exactly N steps per tick (N = `tas_lockstep`), with no catch-up and no skipped steps.
- The object scheduler has no time budget: every active object is updated every tick, so update order does not depend on frame time.
- Crows culling is off: the game no longer skips the per-frame update of objects it has not drawn, so the set of updated objects does not depend on rendering. Anomalies are the exception with `tas_zone_crows 1` (the default): they keep the game's own rule and are updated after their scheduled update, while the camera is within 30 m of their origin, and when they appear or wake (the camera comes within 50 m of their bounding sphere). Without this a big radiation field hit about ten times as often as in normal play. The geiger counter still crackles from much farther than the field hits (it uses the field's bounding sphere; a hit needs the feet inside the field's box), as in normal play.
- Physics, network and sound updates run on the main thread instead of worker threads.
- Engine timers are driven by the logical clock. When lockstep turns on (also after a level load), the logical clock is first resynced to real time, and the tick counter restarts at 0. A load with `tas_replayer` on holds the clock instead (see "A load under the replayer starts on a held clock" below).
- The replayer trail is sampled once per tick.
- `phTimefactor` is ignored.

What does not change:

- With `tas_lockstep 0` the game keeps the old variable-timestep behaviour. The physics solver shuffles its constraint order at random as the unchanged game does, except while `tas_replayer` is on or a TAS editor session is open: then the order is seeded also without lockstep.

## Script semantics in lockstep

| Script element | Behaviour in lockstep |
|---|---|
| `waitPH(n)` | Waits n physics steps counted from the tick that executes it. At N = 1 this is n ticks. If n is not a multiple of N, the wait rounds up to the next tick boundary (the log warns once). |
| `waitMS(n)` in a level | Waits n logical ms, rounded to whole ms. Consecutive `waitMS` waits chain exactly: each target is the previous target plus n, so the waits sum exactly. Any other wait kind resets the chain base. The wait resolves at the first tick boundary at or after the target, but never in the tick that created it: `waitMS(0)` and each wait of a chain like `waitMS(5); waitMS(5)` cost at least one tick. |
| `waitMS(n)` while paused or in the main menu | Waits ceil(n / tick ms) frames on the replayer's combined frame counter. This also applies when a pulse earlier in the same tick paused the game or opened the menu. The counter keeps counting after the menu closes, so a wait started in the menu can finish in the level. |
| `airborne()` / `ground()` | Checked at the start of each tick. |
| `velH(...)` / `velV(...)` | Tested at the start of each tick on the state after the previous tick's physics step. A wait set in tick T is first tested in tick T+1. |
| `liftprimer`, `liftbounce`, `liftaccel`, `liftexit` (section 7.11 of the manual) | Their conditions are tested at the start of each tick on the state after the previous tick's step. A wait set in tick T is first tested in tick T+1. What a token does in a tick acts on that tick's physics step. |
| `levelchange(n)` (section 7.12 of the manual) | A changer touch opens the change-level box in tick T (the physics step of the tick still runs; the rest of the frame's updates are skipped by the pause). The replayer answers at the top of the next frame, before that frame's `FrameMove`: Yes changes the level, No closes the box and the game warps the actor to the reject point. Tick T+1 is a normal tick that starts there, and the gate resolves in it. |
| `zone()` | Checked against every per-step actor position of the previous tick, the segments between consecutive positions, and the current position. A fast actor cannot skip through a thin zone. |
| Triggers (pulses: jump, use, drop, clicks...) | Pressed at tick T, released at tick T+1. If the pulse itself pauses or unpauses the game, the release follows the rule of the new domain (cross-domain rule). |
| `yawspeed` / `pitchspeed` | Integrate on logical ms, so the same script turns by the same angle every run. |
| Holds (movement keys, look holds) | Re-applied every tick before the actor update. |

## Migrating existing scripts

- Waits tuned against variable frame timing may land on a different tick now. Retune them once under lockstep; after that they stay fixed.
- `waitMS` in menus is now frame-count based (see the table). Menu waits may need new values.
- Jump, sprint, use and weapon actions now press the key you have bound to them, not a fixed default key. Traces record a hash of the bindings, so compare runs made with the same bindings.
- Real input is blocked during a script. Press F4 to stop it, or open the console: it receives typed keys while input is blocked.

## Deterministic start

When a save loads with the replayer on, `tas_lockstep_auto 1` turns lockstep on when the loading screen appears (at the first loading title), so lockstep is on from the first post-load frame (with `tas_lockstep_auto 0`, set `tas_lockstep 1` yourself before loading). With `tas_replayer_level_scripts_early 0` (default) the replayer waits until precaching has finished and the first physics step has run, then counts the settle period (actor position stable for 2 ticks) in ticks, not frames. The log prints:

```
autostart at tick X step Y
```

With `tas_replayer_level_scripts_early 1` the replayer waits only for the speedrun timer's IGT gate: the first frame on which the timer counts in-game time after the load. In lockstep the start also needs the tick to advance on that frame and at least one physics step to have run; otherwise it waits for the next advancing tick. With the default 10 ms tick the expected log is `autostart (early) at tick 2 step 1`; with `tas_lockstep N` the step reads N.

X counts ticks from the first frame after the load (that frame is tick 1; no tick runs during the loading screen). Y counts physics steps since the last loading title. For the same save X and Y are the same every run, in auto mode too, because the first post-load frame is already a tick. Traces and the solver seed are not affected: both count from the script start.

When a script starts, the physics phase is reset and the ODE solver seed counts physics steps from that moment, so the solver order depends only on the steps since the script start, not on how long the level ran before.

The solver takes this seeded order only while a replay may run: with `tas_replayer` on, `tas_lockstep` above 0 or a TAS editor session open (`TASSolverSeeded`, `xr_3da/TASLoadClock.cpp`). Else it shuffles with the C runtime's `rand()` as the unchanged game does, which also moves the numbers of the scripts' `math.random` on the same thread (with the physics on the second thread, the default, that is the ALife's). When the last of the three goes off, `::Random`, `rand()`, `::Random32` and the sound collections, which a replay left at repeating seeds, are seeded anew from the clock of the PC. The generators inside the AI's objects (the ALife objects, the ALife simulator, the spawn registry, the creatures' sound players and the stalkers' look-out actions) keep their repeating seeds until the next load.

## The speedrun timer in lockstep

In lockstep one tick adds exactly one tick length (10 ms by default) to the timer's IGT and Map, whatever the frame took to render and whatever `tas_lockstep_realtime` is; IGT and Map count it only when the timer's gate is open on the frame that follows it (the tick is credited one frame later, under that frame's conditions). RTA is the raw wall clock in lockstep too: a load, a paused lockstep frame and every frame add their real time to RTA, and a load or a pause adds nothing to IGT or Map. After a load, IGT on tick k reads (k - 1) times the tick length, so at the early autostart (tick 2) it reads one tick. On the same tick IGT equals a trace's `time_ms` plus one tick: the trace starts at the script's first tick, the timer at the first tick after the load. A split from a console cell in a script lands one tick after the zone was crossed. RTA in lockstep is a plain stopwatch on the replay, so a fast-forward replay shows a short RTA. `docs/general-purpose-manual.md` section 5.1 has the full rules.

## What lockstep makes independent of the rest of the world

In lockstep the actor's simulation depends on the save, the script and the number of ticks since the actor appeared, not on what other objects do, on how long the process has run or on how long a load took. These rules hold for every lockstep replay, in and outside the editor:

- **Only the scheduled physics steps count.** The engine sometimes runs a physics step on the side, outside the normal stepping of a tick: when a dropped item, a ragdoll or a newly created character is put into the world, or when a character's collision box is resized. Such a side step no longer advances the replayer's step clock (`waitPH`), the trace's step counter or the cycle in which the physics puts resting bodies to sleep. A dying NPC or an item that falls somewhere on the level therefore no longer shifts the waits and the solver order of a script.
- **The solver order of the actor's steps depends on the step number only.** The ODE solver's constraint order is seeded from the number of scheduled steps since the last physics phase reset. Every island draws its order from a generator of its own, made from that step seed and the island's own size, so the order of every island, the one that holds the actor included, follows from the step number and that island's size only, whatever other islands were solved before it in the same step.
- **The actor's wounds draw from their own random numbers.** The size of a wound of the actor (also from fall damage) is normally drawn from the game's global random generator, which rendering, sounds and every NPC draw from too. In lockstep it is computed from the step number and the wound's order within that step, with the same range (0.5 to 1.5 times the hit) and distribution. Bleeding, health and limping after a fall are then the same every run.
- **The physics phase is reset when the actor spawns.** After a load the actor's start position is corrected by a short solver run. In lockstep the phase (solver seed base and sleep cycle) is reset just before the actor's physics is created, on every kind of load, so the start position depends on the save only, not on how many steps the level ran before.
- **A load costs no game time.** The logical clock jumps by the length of the load when lockstep resumes after a full load (and after a same-level load that switched lockstep on); with `tas_replayer` on the load holds the clock instead (next rule), and the jump at the entry is 0. Game time and the time of day (ALife, the server's and the client's game time and environment time) are moved with the clock, so they continue from the value of the load moment. Before, the actor's first condition update after a load covered the whole load at the game's time factor (stamina drained or recovered for that span), on the second tick of an early start. The client's game time at the first tick is also taken from the server's time of the tick before, so that the first tick after a load from the main menu advances game time by one tick like every other tick: a full load and a quickload of the same save then start the script with the same health and stamina. Exception, a map switch with `tas_stamina_mapswitch 1` (the default): in play without lockstep and without the replayer the load's wall time becomes game time, so the actor regains stamina across a level change (about 0.05 of the bar per second of loading, so it depends on the PC). In lockstep (1..4 at the spawn; with `tas_replayer` and `tas_lockstep_auto` on the replayer switches it on at the load), the actor instead gets the stamina it regains standing still in the new level's fixed load time, turned into game time at the game's time factor, capped at the full bar, when it spawns on the new level. The fixed load times are the medians of 3 real level changes per level by an editor job on the developer's PC, from the Cordon save through a level changer to the level's first arrival point (`tools/tas_scenarios/stamina_levelloads.py`). They live in `xr_3da/TASStaminaMapswitch.h` and run from 2318 ms (`l12u_control_monolith`) to 6172 ms (`l11_pripyat`); a level not in the table uses 3430 ms. At the time factor 10 with the stock `actor.ltx` (standing regen 0.005 plus 0.000055 from satiety per game second) that is +0.117 to +0.312 of the bar; `docs/general-purpose-manual.md` section 8 has the table. With `tas_lockstep` 0, `tas_lockstep_auto` 0 and `tas_replayer` on there is no credit: the held load clock (next rule) keeps the load itself out, but without lockstep the client's game time re-anchors by about 5 s after the arrival, so the actor already regains part of the load as in vanilla. This happens only when the level was loaded from the autosave of the level change and that autosave is still the last save this game process wrote and is unchanged on disk: the arrival through the level changer, a `quickhardload` of that autosave (it credits again from the autosave's stamina, so the result equals the arrival; also the fallback of `level_hardreload`) and a load of that autosave from the menu. A `level_hardreload` in place keeps the arrival's credit: its dead quicksave is written after it. A quicksave and quickload (`level_reload`) does not credit again (the quicksave already holds the credit), nor does a load of any other save (a copied or installed save, a save written by an earlier game process) or a new game. Only stamina changes; health, satiety and radiation do not (vanilla's large update moved those too). Each credit logs `[tas] map switch: stamina <old> -> <new> (<level key>: <ms> ms of load at time factor <f> = <s> s of game time; this load <n> ms; save <name>)` (`<level key>` is the level name in lower-case letters and digits only, for example `l02garbage`; `this load` reads -1 when no full-load measurement belongs to this spawn, for example a same-level load). While the setting is on, the client also logs `[tas] load: <ms> ms from the last frame before the load to the client's game time` at every full load: the real span vanilla turns into game time, for comparison. It never feeds the credit. Scripts and editor projects made before this setting that run across a level change (a chained replay, or a project save built by a start-state job through a level changer) started the next level with less stamina: set `tas_stamina_mapswitch 0` for them, or rebuild the project save. Editor start-state jobs that pass a level changer now build their project save with the credit (a `level_hardreload` job writes its dead quicksave at the arrival's autostart point, as the replay does, so it holds the arrival's credit).
- **`quickhardload` is two loads.** The command (manual section 3.1) is a full load and then a load inside the level two ticks later, both on the held clock of the next rule when `tas_replayer` is on. The frames between them run no script cells; a script's next cell runs on the first tick after the second load.
- **A load under the replayer starts on a held clock.** With `tas_replayer` on (outside an editor session), a load from the main menu (before its level is made) and a load inside the level (before the level's objects are removed) put the logical clock and the global timer on the next whole multiple of 131072 ms (2^17 ms, about 131 s) above the clock and hold them there until the first frame after the load. Every time stamp the load takes is then taken at the same distance from a multiple of that period, and the clock at the first tick after every load stands at one phase on that grid, whatever the clock read before the load (the length of the run before it, how long the process has run). A monster's rest state, which compares the clock with 60 s and 90 s, then chooses the same in every load. From the first frame after the load the clock runs as before: in lockstep by ticks, else in real time from the held value. The lockstep entry after such a load moves the clock by 0 ms; its game-time handlers still run, so that the client's game time is put into its relation to the server's as in the rule above. The jump of a load inside the level moves the game-time anchors of the level that stays, so it adds no game time. The scheduler's first update after the hold (a load inside the level: the rest of its frame; a load from the main menu: its first tick) stamps every item, the survivors of the load and the items the load registered alike, as registered at the held clock and orders them by their names, so that no survivor runs with the jump as its elapsed time; both kinds of load then run their items first on their first tick (before, a load from the main menu ran them one tick later than a load inside the level). A script started in a live world (by key or by `tas_replayer_run`) is no load: its lockstep entry steps the clock by one tick and the real time of the frame before, as before. With `tas_replayer` off nothing of this runs. The cost is a clock that grows faster than in play: each load moves it up by as much as 131 s (65 s on average), where a load in play adds under 2 s, so an attempt of about 16 s with one load adds about 80 s. After about 2^15 s (9.1 hours) of clock in one process, about 400 such attempts, one float step of `fTimeGlobal` is 3.9 ms against a 10 ms tick, and 7.8 ms after about 800 attempts; code that reads differences of `fTimeGlobal` then rounds that coarsely. For a long session, restart the game before that.
- **Luck is counted from the load.** With `tas_replayer` on (outside an editor session), the game's global generator `::Random` and the C runtime's generator (the scripts' `math.random`, which the stalkers' movement and animation scripts draw from) are seeded at a load's start and on every lockstep tick from the tick counted from that load's start, through one mixing function with a stream constant per generator. Every load then draws the same numbers on the same tick, whatever the process drew before; luck is a function of that tick. The editor's frozen world seeds `::Random` with the same function from the tick it stands at (its own tick, counted from the start point, and it never seeds the C runtime's generator). The actor's path of a script that does not fire draws nothing from `::Random`, so its prediction does not depend on the word; a script that fires is not covered: the shot's spread and the actor's camera effectors draw from `::Random`, and no test fires.
- **The AI's own generators repeat.** With `tas_replayer` on (outside an editor session), the generators of the AI that were seeded from the processor's real-time counter whenever they were made take a seed that repeats in every load instead: each creature's sound player (from the creature's ID), the shared sound collections (from their parameters, seeded again at the first use after every load's start, because they live for the whole process), the ALife simulator's and the spawn registry's generators, every ALife server object's (from its count since the load's start), and the stalkers' look-out actions (from the stalker's ID). `::Random32`, which the stalkers' actions draw from and which runs on across loads, is seeded when a load makes its ALife simulator.
- **A corpse settles the same after every load.** A dead creature's ragdoll loosens its joints and its skin friction by timers that count down by the difference of two values of `fTimeGlobal`, whose float rounding depends on the clock's magnitude; each load's held clock stands one grid period higher, so the corpses of two loads settled one ulp apart from their first ticks. With `tas_replayer` on, in lockstep, that difference is taken from the clock's whole milliseconds instead. The same holds inside a TAS editor session in lockstep (its live runs, `tas_editor_verify` and the advance's live part), so that a live run ramps a fresh corpse with the step the editor's frozen-world prediction uses for a joined corpse; play and replays outside a session are unchanged by this.
- **A same-level load hands the actor over like a full load.** `load <save>` on the level that is loaded already does not run the loading frames of a full load. In lockstep the frame that runs it steps no physics afterwards, and its precache count is that of a full load, so the actor spawns on tick 1 and the autostart fires after the same ticks and steps as after a full load: `autostart (early) at tick 2 step 1` or `autostart at tick 31 step 30`. (If lockstep was already on before the load, the tick number continues instead of starting at 1; the steps and the script are the same.) The actor is handed over in the same state, but the world's own clocks are not equal: a same-level load and a load from the main menu differ in the game time (by 100 ms), the environment's time and the client's send phase. No path of the actor depends on them; the editor's self-test leaves these fields out of its comparison (the client's game-time anchor, the condition's last update and the server's game time in its update; the environment's anchor and the environment's time in that update; the client's last send), prints by how much each differs, and fails when the game-time fields or the environment's fields do not differ by one common amount, or when any other field differs. The step sound timer is not compared at all: nothing reads it.
- **A character starts with clean values.** Four members of the actor's physics character that the engine left unset when it was created are set to zero, so that nothing of the memory that happened to be there reaches the first steps. This holds with lockstep off too.
- **A script leaves the strafebot as it found it.** `tas_strafebot`, `tas_strafebot_side`, the two margins and `tas_strafebot_nofrontback` are recorded when a script starts and put back when it stops, however it stops, in every mode (with lockstep on or off). A script that switches the bot on or off, or changes its side, no longer changes the setting for the next script or for `user.ltx`. This holds with lockstep off too: every replay records and restores these values.
- **Every collision with the level mesh starts with clear flags.** The collider of the level mesh marks the edges and corners of triangles it has already used in a collision, so that they are not used twice. The engine kept these marks in one list shared by every object and never cleared it, so other objects and earlier loads decided whether the actor got some edge contacts. On the Bar route that made about 3 loads in 36 differ from the others; with the marks cleared for every collision, none of 252 loads did. This holds for every object in lockstep; with lockstep off the collider is the engine's.
- **The bone hit by a collision does not follow the rendered pose.** When the actor takes collision damage (a hard landing, a wall at speed), the engine chose the hit bone with a ray against the animated skeleton, which follows the rendered frames. In lockstep the bone is the one whose rest-pose position is nearest in height to the contact point. The damage is the same as before (the bones it chose between have the same damage factors); the wound now lands on the same bone every run, so a later hit grows the same wound.

- **A console cell is cut into its command the same way everywhere.** The first word of a console cell of a script ends at a space, a tab or the end of the line, as the console itself cuts it. The replayer's filter for the editor's session, the editor's horizon and the game outside the editor use this one rule, so that `tas_strafebot<TAB>1` is the command `tas_strafebot` with the argument `1` in all three, and a prediction cannot skip a cell that the game runs.
- **The editor shows no loading picture and ends a precache it takes over.** With `tas_replayer_level_scripts_early 1` the autostart point lies inside the load's precache countdown. A session that takes the game over there draws nothing of the loading picture for the whole countdown, ends the precache's light and loading shaders at once and keeps the counter (the precache frames stay Pass frames), puts the actor's camera values back into the device so that a first-person view at tick 0 looks where the actor looks, and ends the precache's loading and light visuals the same way when a checkpoint restore lowers a counting precache to 0 (the camera values are put back only for a held takeover). A device reset inside a session starts no precache. This acts only while an editor session owns the game; plain play and the replay of a script outside the editor are untouched.
- **A session says when the game outside would not run the script in lockstep.** Outside the editor a script runs in lockstep only when `tas_lockstep` is 1 to 4 or `tas_lockstep_auto` is on; with both off the game replays it in legacy frames. The editor always simulates in lockstep, so at its open it notes the user's own values and, when the game outside would not, its verification reads `VERIFIED (lockstep only)` (`VERIFIED (lockstep only, fast pace)` when it ran at the fast pace).

The developer host has one more rule that is off by default: `tas_editor_dev sidecontact 1` keeps a neighbour that only touches the actor from the side from changing the actor's friction, and the log then names a neighbour that makes such a contact (`[tas_editor] side contact ...` and `[tas_editor] friction ...`). In 252 loads of the Bar route after the mesh fix above no neighbour made such a contact, so it is not needed for the replay; `tas_editor_dev triflags 0` switches the mesh rule off for comparison.

With lockstep off nothing of this changes, except the two rules above that say they hold with lockstep off too.

## What repeats under the replayer

The rules above make the actor's own path repeat: under the replayer, in lockstep, the actor moves the same way in every run of a script from the same save, after a load from the main menu and after a load from inside the level alike, and the editor predicts that path.

The world of the other characters (monsters, stalkers, corpses) repeats only for a stretch after a load and then goes its own way. Measured with the scenario `world_repeat` (a standing actor at the Bar's southern start, the user's configuration, three calls of 3000 ticks of 10 ms each):

| two runs | the world stays equal for |
|---|---|
| two loads from inside the level, after runs of the same length | 57 to 67 ticks |
| a load from the main menu and a load from inside the level | 57 to 112 ticks after runs of 3000 ticks; 6 or 7 ticks when the run before the load from inside the level lasted only 300 ticks |
| two loads from the main menu in two game starts | 85 to 117 ticks |

After that a creature that turns or steps a little differently (on the Bar first the dog `bar_m_dog_e_0007`, a turn that starts a few ticks later in one run) makes the rest of the world part as well. Some creatures keep their path much longer: the pseudodog `bar_m_pseudodog_e_0001` kept an equal path over all 3000 ticks in every pair of these calls.

What this means for a route:
- A route that keeps away from monsters and stalkers replays the same in every attempt.
- A route that passes within reach of a monster or a stalker can be touched in one attempt and not in the next, because the character stands elsewhere by then. On the user's Bar route the pseudodog `bar_m_pseudodog_e_0001` reaches the actor, standing after the route's last landing, at about tick 2120 to 2780 in most attempts after a load from inside the level, and in none after a load from the main menu.
- A load from the main menu and a load from inside the level are two different worlds from tick 6 or 7 on when the run before the second load was short. Test a route with the kind of load it will be run with.

When a character touches the actor in lockstep, the game's log names it, with at most 20 such lines per load:

```
[tas_editor] side contact tick=2179 in_step=0 geom=cap by=bar_m_pseudodog_e_0001
```

`tick` is the lockstep tick (it counts on after a load from inside the level when lockstep was already on), `geom` is the part of the actor that was touched (`cap`, `body` or `restrictor`) and `by` is the character's name. From that tick on the actor's path of that attempt can differ from the others and from the editor's prediction.

## What the loot prediction changes in a replay

The TAS editor's loot prediction (manual section 11.6, "The loot in a prediction") runs the game's own windows and transfer inside the editor. A replay outside the editor (the true run) is the reference the editor must match, so it changes only where it is listed here; everything else in a replay is as before.

**With `tas_replayer_ui_isolation 1` only** (default 0; manual section 8). These act only while a program runs in lockstep, in a replay and in the editor's live runs alike, so the two stay one code path:
- **C1 The double click is decided by the tick clock.** The game's window decides a double click by the time between two presses (250 ms). With the switch on that time is the logical clock, so at the 10 ms tick two presses on one item up to 24 ticks apart are a double click and 25 or more are not, at any frame rate.
- **C2 The cursor and the windows' input state are reset before the program's first window or cursor input.** The game cursor goes to the middle of the screen (512, 384 of 1024 by 768, where a fresh game process has it) and every level window forgets the item under the mouse, its press time, its pressed buttons and its mouse capture. The reset is armed when the program starts (and again when a running program crosses a load) and done when the program opens its first level window or writes its first `cursorX` / `cursorY`; when a level window is open at the start it is done at once. A program that uses no window leaves the cursor and the windows as it found them, so hand play after it is unchanged. A fresh game process already has this state.
- **C3 Held real keys and buttons are not read by game code while the real-input block is on** (`tas_block_real_input`). The real-input block drops new key events, but some game code reads the keys' current state: the left Shift of a `use` (which turns a loot into a drag of the body), the camera look keys, the HUD's Shift test, the cell drag button, scroll bars, the map, sliders, and the re-press of held keys when the level gets the input back. With the switch on these read "up" while the program runs. The engine's own key state is not changed.

With the switch 0 a replay is exactly as before. Measured on `radmain2` with the switch 0: the window events of a replay (use, open, close, press, release, double click, transfers, places) equal those of the build before the change except the real-time gap values.

**With `tas_radar_exo_loot 1` only.**
- **X2 The larger of two ammo boxes of one kind is the box with the higher id.** The Radar exo set (manual section 9.2) holds two boxes of 5.45x39 (30 and 3 rounds) and two of 9x19 (20 and 17). Before, which box got which count followed the ids the game gave out, and those depend on how many objects the death drop of that load created and freed; the backpack sorts boxes of one kind by id, so its order and the inventory hash differed between runs. Now the box with the higher id holds the larger count. Sections, rounds, the item count and the weight are unchanged, and so is the actor's path.

**Always, read-only.**
- The start check and the run check (manual section 6.7) print their lines and, on a difference, a red HUD line. They read the save's objects by name, the actor's inventory, console values and the trace's own record text; they draw no random number and change no state. The run check hashes the records in memory and needs no trace file.
- While a program runs, every hit on the actor is recorded with its tick and the hitting object, for the run check's report.
- In an in-place hard reload of a script with stored start keys, the dead quicksave is copied to `tas_startworld_<script>.sav` in the frame between the save and its load (no tick, no IGT). It is deleted again when the start check finds no difference.

Measured: `radmain2`'s replay trace is DC35C5E3 in a world entered through the Military changer and 8F222DF3 from the user's own project save, before and after the change and with every value of `tas_replayer_startcheck`, `tas_replayer_runcheck` and `tas_replayer_ui_isolation` (the traces of the check switches 0 and 1 are byte-equal). Hand play (the replayer off, or on without a program) is unchanged: the hand-play checks of the test harness log the same lines as before the change, up to the exo ammo order of X2.

## Trace and compare

A trace is a text file. Header lines start with `#` and record the build, fixed step, `ph_iterations`, lockstep value, threading flags, FPU/SSE control words, key bindings hash, and the start anchors (`# start_tick ... start_steps ...`, `# start_time ...`). Each following line is one record of actor state, one per tick.

The trace is bound to the script. `tas_trace <name>` only arms it; recording begins on the first advancing tick of the next script, and the trace is closed when the script stops (finished, F4, `tas_replayer_stop`, or a new script). A level load also closes it. Type `tas_trace <name>` before pressing F5, or before loading the save for an autostart.

The first three record fields (tick, physics steps, logical time in ms) are relative to the trace start, so record 1 always reads `0 0 0`. Two runs of the same script therefore line up record for record. The absolute start values are in the header; the compare tool treats them, the build line and the `# end` line as informational.

The `crows_disabled` header flag is 1 whenever lockstep is active at the trace start (lockstep updates every object every tick, except anomalies with `tas_zone_crows 1`). A trace made with lockstep off does not compare with one made in lockstep (exit code 2), which is intended.

## Acceptance protocol

Use the same save S and the same script for every run. Type commands in the console (`` ` ``). A "run" below means: type `tas_trace <name>`, then load S and let the script autostart (or, for an F5 script, load S and press F5 once the level is in). The trace starts with the script and ends when the script stops; no `tas_trace_stop` is needed. Traces land in the `$logs$` folder; run the compare tool on them there.

**(a) Legacy negative test**

1. Type `tas_lockstep 0` and `tas_lockstep_auto 0`.
2. Run, traced as `legacy1`.
3. Run again, traced as `legacy2`.
4. Run `python tools/tas_trace_compare.py tas_trace_legacy1.txt tas_trace_legacy2.txt`. Expected: `diverged` (exit 1); `length` (exit 3) also counts as a pass. The log shows `lockstep off: replay timing is not deterministic`.

**(b) Lockstep repeatability**

1. Type `tas_lockstep 0` and `tas_lockstep_auto 1` (the defaults; lockstep turns on when the loading screen appears, at the first loading title). Repeat the whole test once with `tas_lockstep 1` set by hand before loading.
2. Do three runs, traced as `ls1`, `ls2`, `ls3`.
3. Compare `tas_trace_ls1.txt` with `tas_trace_ls2.txt`, and `tas_trace_ls1.txt` with `tas_trace_ls3.txt`. Expected: `identical` (exit 0) both times.

**(c) Render-speed independence**

1. Keep the lockstep setting from (b).
2. Type `rs_v_sync on`. Run, traced as `vs_on`.
3. Type `rs_v_sync off`. Run, traced as `vs_off`.
4. Force a slow render (highest render settings and resolution, or a CPU-heavy background program). Run, traced as `slow`.
5. Compare `vs_on` with `vs_off`, and `vs_on` with `slow`. Expected: `identical`.

**(d) Reload consistency**

1. Run, traced as `r1`.
2. Run again in the same session, traced as `r2`.
3. Check that both loads logged the same `autostart at tick X step Y` with the same X and Y, in auto mode as well as with `tas_lockstep 1` set by hand before loading (lockstep is on from the first post-load frame in both cases). With `tas_replayer_level_scripts_early 1` the line reads `autostart (early) at tick 2 step 1`.
4. Compare `r1` with `r2`. Expected: `identical`. At minimum record 1 must match: a `diverged` result must not name record 1.

**(e) Frozen steps and UI-frame clock**

1. Use a script that drops an item mid-run (physics steps freeze briefly). Run twice, traced as `drop1` and `drop2`.
2. Use a script that opens the main menu, waits with `waitMS`, and returns to the game. Run twice, traced as `menu1` and `menu2`.
3. Compare each pair. Expected: `identical`.

**(f) NPC-heavy save**

1. Use a save with many NPCs nearby. Run twice, traced as `npc1` and `npc2`.
2. Compare. Expected: the actor trace is `identical`.
3. Write down any visible world differences (NPC positions, combat outcomes). These are expected.

**(g) Early autostart**

1. Type `tas_replayer_level_scripts_early 1`. Keep `tas_lockstep 0` and `tas_lockstep_auto 1`.
2. Run twice, traced as `early1` and `early2`. Both logs must show `autostart (early) at tick 2 step 1`, and the timer's IGT must start moving on the frame the script starts (the loading screen is still up).
3. Compare `early1` with `early2`. Expected: `identical`.
4. Finish a timer run first (load a save right before the final cutscene and let it play until the panel shows `Total`), then run once more with S. Expected: the autostart still fires with the same log line.
5. Type `tas_lockstep_auto 0` and `tas_lockstep 0`. Run once. Expected: the early autostart fires and the log shows `lockstep off: replay timing is not deterministic`.
6. Type `tas_replayer_level_scripts_early 0`, `tas_lockstep_auto 1`. Run twice. Expected: both logs print the same `autostart at tick X step Y`, with the same X and Y.

## Strafebot

The strafebot (`tas_strafebot`, section 10 of `docs/general-purpose-manual.md`) is tick-exact only at `tas_lockstep 1`: it runs once per tick, predicts the one physics step that follows and writes the camera yaw for the step after it. At `tas_lockstep` 2..4 the steps inside a tick hold one direction and the bot steers approximately; with lockstep off it steers from the previous frame's step count. It logs the approximation once per jump. Its summary line `[strafebot] jump: ...` is the determinism check for steered jumps: `mismatch 0/0` means that the control direction the physics held on every tick was the one the bot predicted, and `verr` (expected 1e-4 m/s or less, at most 1e-3) is the largest difference between the velocity the bot predicted and the one the physics produced. A non-zero mismatch count or a larger `verr` means that the model and the engine disagree. Two runs of a steered jump at `tas_lockstep 1` must still give identical traces under "Trace and compare".

## Known limits

- Changing `tas_lockstep` while a script is running is not supported. Set it before pressing F5.
- The strafebot steers exactly at `tas_lockstep 1` only (see "Strafebot").
- The lift tokens (`velH`, `velV`, `liftprimer`, `liftbounce`, `liftaccel`, `liftexit`) assume `tas_lockstep 1`. Above 1 only the last physics step of a tick is seen. With any value other than 1 the log says once `[tas_replayer] lift tokens assume tas_lockstep 1 (now <n>)`. Outside lockstep their timing is not deterministic. The `lead` argument of `liftprimer` assumes lockstep: its look-ahead counts steps of the lockstep tick length also outside it.
- NPC and ALife behaviour repeats only for a stretch after a load (see "What repeats under the replayer").
- `ph_iterations` must match between runs. The trace header records it; a mismatch gives exit code 2.
- In lockstep, UI animations are frozen while the game is paused.
- Audio may drift from the picture unless `tas_lockstep_realtime 1`.
- The tick (`1000 / ph_frequency * tas_lockstep` ms) must be a whole number of milliseconds, e.g. `ph_frequency` 100, 50, 200, 125, 250. Otherwise (e.g. `ph_frequency 60`, a 16.667 ms tick) game time advances by a rounded 17 ms per tick and runs ahead of physics time; `tas_lockstep` prints a warning.
- `phTimefactor` is ignored in lockstep.
- A level load during a script closes the trace; a script that loads mid-run is traced only up to the load.
- A tick inside the timer's hitch window, above 57 ms and below 110 ms (for example `ph_frequency 50` with `tas_lockstep 3` or `4`), or `srm_timer_stutter_threshold_ms` set at or below the tick in milliseconds, keeps the speedrun timer's gate closed on every frame. The early autostart then never fires, the pending autostart stays armed and lockstep stays on until a script starts or `tas_replayer 0`. The timer itself does not count IGT in such a configuration either.
- A lockstep replay's IGT does not count pauses (Esc menu, tutorials, scripted menu waits); RTA counts them in real time.
- `fTimeGlobal` starts from the session clock, so its absolute value differs between sessions. No actor-path code depends on it.
