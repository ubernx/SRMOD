"""Pripyat and CNPP grenades: the editor's grenade prediction against live runs.

Kept scenario of the spec (section 4: M, G1 to G13, G3b,
G6b; G12 is task T7's). Replaces the scout scenario pri_nade_baseline.py (S4).

Fixtures (only read, copied into the private folders): FIXTURES = save_backups/2026-12-08_nade: pristart.sav (one RGD5 id
6065 in the grenade slot, one F1 id 6370 in the ruck), primain4.ltx (the user's route, level_reload on pristart: nade at line
88, type at 97, +zoom at 101, -zoom at 107) and cnppnadestart.sav (l12_stancia start, one RGD5 id 9367, the AK74, no F1;
sav_probe's level field reads l11_pripyat, which is stale: the load names l12_stancia; cnppstart.sav and cnpp2start.sav carry
no grenade). The scripts are installed as the project <APPDATA>/tas_scripts/tas_test_prinade.ltx (its path cache removed
before every game, design N16) and loaded with tas_editor_load_text; the private quicksave/autosave/all/pristart/
cnppnadestart saves are moved aside and put back; the foreign level scripts of l10_radar, l11_pripyat and l12_stancia are
switched off.

Every game: -tas_test, the user's console values (entry_credit.USER_VALUES: tas_event_log 1, tas_test_nohit 1 (NPC bullets
miss: out of scope), tas_stamina_art_regen_true 1, tas_replayer_level_scripts_early 1), tas_lockstep 0 with
tas_lockstep_auto 1, tas_editor_predict_grenades 1 unless a step says otherwise.

Paces. "pass" is tas_editor_live pass: one tick per rendered frame, the true run's cadence and the prediction's reference
(design N5). "real" is tas_editor_live realtime (the Verify pace), "fast" tas_editor_live fast (several ticks per rendered
frame). Every live run names its pace in its section name (<variant>_<pace><n>).

Ticks. The event lines (tas_event_log) of the frame's early phases (the scheduler pass, ProcessGameEvents: nade take, sched,
fuse, explode, blast, hit, gone and the hit line) carry live the st of the tick before (the replayer counts its tick later in
the frame) and frozen the tick being simulated, which is the path's sample index. The scenario maps both by g= to the cond
line of the same g (canon()): path tick = that cond's st + 1. Frozen lines then keep their st, live lines move by one.

Steps (PRINADE_STEPS, comma list; default m1,m2,g1,g2,g3,g3m,g3b,g4,g5,g6,g6b,g7,g8,g9,g10,g11,g12,g13,g14,g15,spread,st0,st1,st2,st3,st4,b6;
also true, stm, st5, and plan, which runs PRINADE_PLAN, a JSON game of free variants {label, save, overrides, variants: [{name,
pri|cnpp|file|text, runs, fresh, pre, post, after}]}, with no checks). Games are shared: g1, g2, g3m and g4 read the "route" game; a game runs once per
harness invocation; spread reads the games of g5, g6 and g13 from <out> when they did not run in this invocation.
	m1   M, the actor's box: c1 (the RGD5 at 1.53 m, explosion 522, hit 523) with five stances at the explosion (standing;
	     walking +forward 505..540; jumping, jump 512; strafe jumping +moveright 495..545 and jump 512; crouching +crouch
	     440..600) and three items in hand (the F1 the game slots after the throw; empty hands: nade 420 puts the F1 away;
	     the rifle drawn at 420): 15 variants, each predicted fresh (a reset after the load) and run live twice at the pass
	     pace. Notes the box, centre and explosion centre in the actor's frame of each live run (live's nade blast line;
	     the model yaw from the explosion's world and local place) and per stance the inner box (inside every live box,
	     0.03 m in), the outer box (holding every live box, 0.03 m out) and the mean centre; the take's place in the
	     actor's frame; the frozen nade lines against live's by path tick (take, every sched with its interval and hand
	     flag, fuse, explode, blast, hit, gone); the explosion centre in the actor's frame frozen and live (the wave's
	     phase); d of the in-flight sched lines of identical pass runs on shared ticks.
	m2   M, the hand: wind-ups standing at pitch 0 and 21 (pass x2), walking (+forward 140..300) and strafing
	     (+moveright 140..300) at pitch 21 (pass, real, fast x2 each) and primain4 unchanged (pass x3, real, fast): the
	     take's place in the actor's frame at the pass pace (its mean is kNadeHandOffset, the largest deviation + 0.05 m
	     kNadeHandMargin), the render lag of the real and fast paces against the pass-pace model along the actor's
	     velocity in ticks (the largest, rounded up, + 1 is kNadeStaleTicks), and primain4's explosion tick in its three
	     pass runs (the true run's repeatability with a moving wind-up).
	true (not in the default list) M: true runs outside the editor (the script as the active level script, pristart loaded from
	     the menu: no level entry, the cells run without the soft reload) of c1 and of primain4, noted against the pass
	     runs of m1 (m_sg) or the fuse game (c1s), and of the route game or m2 (primain4). See the results: not comparable.
	g1   G1 (route game): primain4's prediction runs type on live's tick: no bit 16 at 4057, the frozen 'grenade type' line
	     at 4057, the place lines and the cond fields items/weight/invhash/bag equal live tick for tick; a type with no
	     other section (the RGD5 thrown by fire, the F1 in hand, type at 360) does nothing frozen and live.
	g2   G2 (route game): the F1 (b1) and RGD5 (b2) fire throws: the throw record (section, index, pos, vel, force)
	     bit-identical in every live run; the live grenade's track (tas_editor_projectile_track of the grenade; primain4
	     throws a bolt first) within 1 mm of the predicted one on every tick before the earlier of the two explosion
	     samples; the rest point compared bit for bit where live explodes on the predicted tick.
	g3   G3, wind-ups standing still ("fuse" game: c1, c5 walking closer after the throw, RGD5 fire throws at 60/80/100, F1
	     fire throws 40/60/80 after type; pass x2, real x2): the frozen explosion tick ('grenade fuse') equals every live one,
	     no fuse flag.
	g3m  G3, wind-ups while moving (route game: b0, b1, b2; pass, real, fast x3 each): the fuse flag with every live tick
	     inside the window, or equal in every run.
	g3b  G3b ("adopt" game): an advance into a standing zoom hold (+zoom 150..350, advance to tick 300): 'grenade fake
	     adopted ... uncertain=0' and the explosion tick equal to live's (pass x2, real x2); an advance into primain4's
	     zoom hold (tick 4400): adopted with uncertain=1, the fuse flag, live's ticks (the route game's b0 runs, else three
	     of its own) inside the window.
	g4   G4 (route game): primain4 predicts to its end; the throw and boom marks; live's explosion ticks inside the boom
	     mark's window; no unvouching grenade notice; after the throw the cond fields and place lines equal every live run;
	     the live runs agree through the detonation (VERIFIED or the first difference at 4977 or later); the prediction's
	     time with the switch 1 and a fresh cache (open to the dumps, harness clock, 0.5 s steps).
	g5   G5 ("blast" game: c1 standing to 900 and crouching 440..700; real x3): the hit on live's tick, the bit 31 mark, no
	     bit 25 notice at the hit, live's health in the mark's band, position within 0.10 m and velocity within 0.5 m/s of
	     every live run over the 60 ticks after the hit.
	g6   G6 ("jump" game: c9, the jump on the hit tick 521, real x3; c8 and c10, the jump one tick early and late, real x3;
	     the F1 jump f1j, real x3): hit tick equal; peak vertical speed within 0.15 m/s of live's mean, rise within 0.05 m,
	     the apex within 0.25 m; bit 31 and no bit 25 at the hit; c8/c10 within 0.3 m/s of their live mean; the predicted
	     and live place and velocity per tick through launch, apex and landing (max and mean); the own-fragment hit lines.
	g6b  G6b ("under" game): the actor walks onto the resting RGD5 (UNDER) with tas_ignore_item_collision 0 and 1 (pass and
	     real, the real run being the Verify): explode tick, pos -> pos, size, the actor's local, inside and effect frozen
	     against live (1 cm), the path sample at the explosion; G7's seek across the explosion in this geometry.
	g7   G7, three sessions (a checkpoint mismatch turns checkpoints off for the rest of a session): "seekc9" seeks on c9
	     (before the throw, in the hand, in flight, the explosion 520, the landing 521, the apex 553, after the removal);
	     "selfc9" the self-test on c9 alone; "seekb0" seeks on primain4 (before type, between type and throw, in the zoom
	     hold, in flight, around the explosion, after the removal), an edit before its throw and the putback: every hash but
	     the edit's equals the prediction's, no checkpoint mismatch, the self-test passes but E1 and an E4 that differs at a
	     blast's hit.
	g8   G8 ("off" game, tas_editor_predict_grenades 0): primain4 notice 0x10000 at 4057 and the item horizon at 4597; b1 and
	     b2 hash 241AAFC8; the prediction's time with the switch 0 and a fresh cache.
	g9   G9 ("two" game): the RGD5 thrown by fire, the F1 slotted, thrown after the RGD5 exploded: both explosions on live's
	     ticks, cond and place lines equal live, no nadeobj; variant: the F1 thrown before the RGD5 explodes: nadeobj|grenade_f1.
	g10  G10 ("queue" game, tas_ignore_item_collision 1): c1 after three drops (the rifle by the drop key, the 5.45 ammo and
	     the medkit from the window): live's actor slot and list size against the frozen line, the hit tick, nadehit with q.
	g11  G11 ("drop1"/"drop0" games): the window drop of the F1 with the switch 1 and 0: path hash, notices, drop parked
	     lines and drop lines equal.
	g12  G12 (T7, spec N18: Verify within blast spread; "verify" game): (a) G6's nade jump c9 (jump on the hit tick 521), real x3
	     with the default limits: each verdict line and tas_editor_dump's verify_blast line; expected a VERIFIED kind with
	     verify_blast=1 and the reason "within blast spread from tick M: ..."; the largest prediction-against-live distances by
	     the judge's rule (per live sample the best predicted sample within the tick slack) are noted against the limits; (b) the
	     same script with tas_editor_verify_blast_pos 0 (real x1): DIFFERS at or after the hit tick with the blast's reason words
	     ("after the grenade blast at tick M"); (c) G2's RGD5 throw b2 (no blast hit), real x2 with the default limits and real x2
	     with the position limit 0: no bit 31 in the prediction, no tolerance line in any run, verify_blast=0, and the verdict and
	     reason lines equal between every pair of runs whose live traces are equal (b2's live runs part from each other from about
	     tick 4984, so two runs need not agree there).
	g13  G13 ("cnpp" game, cnppnadestart.sav): the nade jump at the CNPP start spot (CNPP_WALK, jump on 521; real x3): G6's
	     checks, the per-tick table, the physics dump, the frozen blast list.
	g14  (final review, finding 1) nadeskip of a grenade a live part threw: "skip" game (pristart, c9): advances to 285 (in flight)
	     and 420 (still rolling; the pristart RGD-5 never sleeps before 520): the joined branch ('phys leave ... (its destroy
	     time)'); "skipc" game (cnppnadestart, C_HEAD without a walk, the grenade rests): advances to 500 and 515, the grenade
	     asleep and never touched: the unjoined branch ('phys live grenade ... reaches its destroy time unjoined'). Each: one
	     unvouching nadeskip from the frozen fuse window's start to live's explosion tick, no frozen explosion (unvouched_from
	     is printed only: every advance also gets the scripted-zone notice of its first tick, pri_psy_kill_zone,
	     aes_space_restrictor_task, so it says nothing about the nadeskip). After sk and nr (polish round 1): a seek to 505,
	     then to the end: the nadeskip again, once, on the same tick, and the same path hash.
	g15  (final review, finding 6) "victims" game: ch1..ch3 throw toward pristart's followers (yaw -43.6; ch3 walks 200 ticks
	     first): a frozen blast list with living characters (the held bodies), its chars count, the same path hash after a seek
	     into the ghost's life (no checkpoint there: a re-simulation from tick 0); pu: the rifle dropped in a live part
	     (tas_ignore_item_collision 0, advance 300), the RGD-5 at the feet, then the walk onto the rifle: nadepush on the touch.
	spread  Item 6 of the T5 brief (spec N18): the blast spread live against live and prediction against live of the blast
	     scripts of g5 (c1b), g6 (c9, f1j) and g13 (n9), real pace, 300 ticks from the hit; written to <out>/spread.txt.
	Design 2026-12-09-tas-grenade-stable (spec section 5, task T4; "stable" = the override tas_grenade_stable 1, the harness
	pins 0; every game installs its script afresh, so its path cache is gone):
	stm  (not in the default list) the centre bands of S7 with the switch 0 (the vanilla box is printed only then): the box
	     centre ((min + max) / 2 of box= of the live 'nade blast obj=actor' lines) per stance class as the code decides it
	     (crouch=1 crouching; else item '-' empty hands; else an item in hand) over m1's games (pass x2), the jump game and the
	     CNPP game (real x3), plus the live sections under PRINADE_STM_ROOTS (os.pathsep list; PRINADE_STM_DISK=1 reads the three
	     games from <out>); boxes lower than 0.8 m are left out. The smallest and largest centre per axis are the bands.
	st0  the switch 0 is today's: the predictions of g6, g8, g12 and c9 with tas_editor_predict_grenades 0 ("st0g0") keep the
	     pre-change hashes (ST0_HASHES); c9 keeps bits=c0000000 on tick 520; every nade blast line reads stable=0 and in=00000000,
	     replay=0 in the live runs; G12's verdict kinds; with PRINADE_ST0_BASE the notice lines equal the baseline's.
	st1  exact ("st1": c9, f1j, c8, c10, c7 (the jump at 519, two ticks before the hit), c1s (c1 standing), c1c (c1 crouching),
	     each predicted fresh, live real x3 and pass x2; "st1n": n9 at CNPP; "st1v": c7 with the switch 0, real x3, its
	     baseline): (a) the frozen nade blast line's e=, dirc=, in=, centre=, power=, impulse= and the nade hit's hdir= (round 2
	     ruling 6) against every live one; (b) the traces bit for bit from the start through the predicted landing (n9: the
	     whole trace, design 2026-12-11-tas-cnpp-pipe-climb Part B), live against live too, box_moved of the explode line and the explosion tick's sample; (c)
	     a plain VERIFIED, verify_blast=0, no judge blast line; (d) bit 30 'exact' on the hit tick, no bit 31, no bit 25; (e) the
	     height per timing (the hit's elevation from dir, dirc and hdir decoded, round 2 ruling 8): jump on the hit tick (c9, f1j,
	     n9) at least vanilla's largest peak and rise less 1 mm, late (c10) at least vanilla's largest; early (c8), c7 and c1
	     reported. "u1s" (round 2 ruling 1): the walk onto the resting RGD5 puts the explosion between the inner and the mean box.
	st2  the advance through the blast (A1 to A4): c9 at the four combinations of tas_grenade_stable and tas_editor_predict_
	     grenades, n9 with the switch 0 and 1, and c9 with the first-person camera (round 2 ruling 3): the prediction, a Verify,
	     tas_editor_advance tick 560, Verify x3, a seek to 600, a reset, a seek to 300; no stale or re-run difference (CNPP after
	     hit + 27 reported with the switch 0 only, ruling 4; with the switch 1 the launch counts the actor's own steps, design
	     2026-12-11-tas-cnpp-pipe-climb), one 'live blast ... recorded' line in the advance, every re-run's blast line replay=2 with
	     the advance's e= and dirc=, one 'replayed' line each, 're-run identical' after each return, no spawn box, the advance's
	     box higher than 1.5 m with the switch 0; the verdicts per combination; the seek to 300 leaves the advanced world.
	st3  the switch typed in an open session (S12): in Edit, in an advanced world, during a Verify live run; the saved project's
	     start_env (the game keeps the project as <out>/<label>/project.ltx).
	st4  own fragments: the actor turns away from the resting RGD5 and runs (290..PRINADE_ST4_STOP, default 500) to stand 7 to
	     10 m from it at the explosion; real x10 with the switch 0 (the count) and x10 stable (no 'grenade fragment' hit, the
	     boom mark's 'cannot hit the actor').
	st5  (not in the default list) the true run through a real arrival (pri_reload_boot step c's flow: prepripos on l10_radar,
	     levelchange and @move_to exit_to_pripyat_01, the level_reload script autostarts with the soft reload): "st5a" runs c9
	     stable and keeps the arrival autosave (its actor is not pristart's: 11 items, no F1); "st5e" predicts, verifies and
	     saves c9 stable on that autosave; "st5t0", "st5t1" replay the saved project stable: blast fields, the trace against
	     the prediction, a silent start check, the run check; "st5z" with the switch 0: the start check names the switch.
	b6   (design 2026-12-11-tas-cnpp-pipe-climb, section 6, user input 2026-12-12) the user's finished route primain6 (fixture
	     save_backups/2026-12-12_primain6: primain6.ltx and pristart.sav, read only, md5 checked; nade line 88, type 97, +zoom 101,
	     -zoom 107; its F1 is timed so that the blast kills the Monoliths), run unchanged as m2_b0 runs primain4: a fresh path cache,
	     the prediction to the end, live pass x3, real x1 and one Verify (tas_editor_verify at the real pace, section b6_verify0),
	     with tas_grenade_stable 1 and tas_ghost_bullets 1 (its start_env). Checks: the take (E2's rule, take_place_check) and every
	     take line; E1's rule (the frozen sure=1 'nade item' lines against live's moved, up to the throw; judged on pass runs; on
	     real and Verify runs judged where live's xf class equals the frozen line's, else listed: that tick had no rendered frame); the fuse, explosion and hit ticks frozen against every live run (a fuse flag or an
	     'about' boom mark: live inside the window), with the live spread, and the explosion places (a note); the blast's victims per world (the frozen explode
	     line's list and chars, the live 'nade explode' list, live 'nade blast obj=' lines and the lines whose by= names a victim,
	     classified per NPC: a death is two or more item rejects and a take of death loot by the NPC on one tick, a single weapon
	     reject is a weapon drop of a living NPC; no line names an NPC's death tick); the first differing trace
	     record of each live run with its fields, the NPC fire on the actor before it ('hit', 'ghost', 'nohit' lines) and the
	     verdicts. No true run: st5's arrival actor is not pristart's (no F1), so primain6 is live-proven only.

Take place (design 2026-12-11-tas-cnpp-pipe-climb, A6 and section 6): every game run through cached_game checks the frozen 'grenade
fake take' line of each prediction against its live runs' 'nade take' lines (take_place_check): a place=origin take must be at
live's own actor= place and live's pos= must equal the frozen pos= as printed; a place=hand take with clock=1 must not be at
live's actor= place and must lie within kNadeHandMargin plus two ticks of the actor's speed of the frozen place, that distance
judged at the pass pace only (real runs print it: primain4's real runs take in the hand 1.4681 m from it); the rest is
judged on pass-pace runs and on real-pace and Verify runs with a live trace whose take is not at an older origin (live's take
pos= equal to the live trace's actor place of one of the 4 ticks before the take: that tick ran without a rendered frame,
section 4's real-pace limit; listed as 'at an older origin (tick -k)'); fast runs and hand_alt takes are listed; each check
prints how many live runs it judged ('0 judged' when none). Replayed over the close-out folders: t3/pn 72 of 78 real-pace takes
judged (6 at an older origin, k=1), pt/pn 41 of 42, fix3/pn 16 of 17, primain6's real0 judged. Every origin and hand_alt take is
noted ("TAKE ...") with its fuse flag and the explosion ticks frozen and live. The new event lines ('nade item', 'launch end')
and the frozen 'grenade item ...' lines match no regex of this scenario but EVENT_LINE, whose readers filter by kind and sub.

Environment: TAS_GAME_ROOT, PRINADE_STEPS, PRINADE_OUT (default intermediate/tas_tests/pri_nade: one folder per game with
its log, section files and traces; summary.txt), PRINADE_PLAN, PRINADE_M_REPS (m1/m2 live runs per variant, default 2),
PRINADE_ROUTE_REPS (route game runs per pace, default 3), PRINADE_STM_ROOTS and PRINADE_STM_DISK (stm), PRINADE_ST0_BASE (st0's notice
baseline), PRINADE_ST4_STOP (st4's run end, default 500), PRINADE_PRI_DIR (st5: prepripos.sav, default save_backups/2026-12-06_pri), PRINADE_B6_DISK (b6: 1 reads <out>/b6 of an
earlier invocation).

Measured (T5, 2026-12-09; pristart, the editor's pass pace unless named; the constants of core/TasEdBlastBand.h):
	Frames. In every run of m1 and m2 the frozen take, every sched line (tick, interval, hand flag), fuse, explode, blast, hit
	and gone fall on live's path tick (c1: take 238, first sched 240, explosion 522, hit 523, gone 1024; crouching 520/521/1022):
	kNadeTakeTicks 1, kNadeRegisterTicks 2, kNadeRemoveTicks 2. The take's actor= is the actor's place of the take tick's own
	sample (the frozen stand-in reads the same XFORM). The explosion centre in the actor's frame (nade blast local=) is equal
	frozen and live in all 30 m1 runs, walking and strafe jumping included: kBlastWaveBeforeActor true.
	The actor's box (live nade blast box=, centre from Center() turned into the actor's frame with the model yaw that maps the
	explosion's local place onto its world place). Standing (32 boxes: standing, walking, jumping, strafe jumping with the F1,
	empty hands and the AK74; pitch 0/21/85): inner (-0.2967, 0.0315, -0.3562)..(0.4055, 1.6872, 0.4052), outer (-0.4176,
	-0.0641, -0.7154)..(0.6030, 1.8757, 0.5543), centre (0.0560, 0.8891, -0.0214) (the centres spread 0.07 / 0.06 / 0.19 m:
	empty hands (0.044, 0.862, -0.097), the F1 in hand (0.050, 0.896, 0.005), the AK74 (0.08, 0.877, 0.005)). Crouching (6
	boxes): inner (-0.2091, 0.0281, -0.5213)..(0.5041, 1.1934, 0.5826), outer (-0.2832, -0.0527, -0.6026)..(0.6891, 1.5008,
	0.6641), centre (0.1799, 0.6448, 0.0307). Neither inner box is empty.
	The hand. The take's place in the actor's frame, 41 pass runs: standing pitch 85 (0.5010, 1.3320, 0.1012) x30, pitch 21
	(0.5011, 1.4257, 0.1457) x2, pitch 0 (0.5011, 1.4748, 0.1368) x2, walking (0.44, 1.373, 0.22) x2, strafing into a wall
	(0.2526, 1.0921, 0.3014) x2, primain4's strafe-jump wind-up (0.4941, 0.9587, 0.3191) x2 and (0.2049, 0.9669, 0.5144) x1:
	kNadeHandOffset = their mean (0.4784, 1.3067, 0.1414), kNadeHandMargin = 0.574 (the largest deviation, primain4) + 0.05 =
	0.624. At the real and the fast pace the take's place is often the actor's own position (the item's XFORM is the parent's
	until a render moves it to the hand: local (0.00, 0.00, -0.01..-0.32)), 1.3 to 1.5 m from the hand, standing still too;
	the lag along the actor's velocity against the pass-pace model is at most 12.8 ticks (walking, fast pace; primain4 6.7):
	kNadeStaleTicks 14. The camera distance in the hand stays under 2.06 m while the actor stands, so the in-hand cadence (4
	ticks) does not depend on the place then.
	Flight: identical pass runs print the same d on every shared in-flight sched tick (0.0000): kNadeFlightMargin 0.001, set
	to 0.0002 by fixer round 2 (the printed resolution 0.0001 + 0.0001; dn80/dn100 roll past the step at 2.0615/2.0625).
	Empty hands (fixer round 2): the standing centre with no active item is kBlastEmptyCentre (0.0441, 0.8619, -0.0974).
	primain4 unchanged, three pass runs (m2): explosion on 4835, 4830, 4830. The true run does NOT repeat with this moving
	wind-up: the first run's hand pose at the take differed (0.2049, 0.9669, 0.5144 against 0.4941, 0.9587, 0.3191), the
	fake's in-hand updates took another phase (d grows to 25 m in the hand while the actor runs away from the fixed fake) and
	the explosion moved by 5 ticks. The route game's three pass runs then gave 4830 x3, real 4835/4835/4830, fast 4828 x3,
	all inside the predicted window 4826..4836.
	G10: live's actor slot 3 of 4 entries (the front of the list, processed last) both times: kBlastActorLast true.
	frags=12 on every take line of grenade_rgd5 (and of grenade_f1).

Results of 2026-12-09, T4 of design 2026-12-09-tas-grenade-stable (xrGame f67b301c, R1; the spec's section 10 has the tables):
	stm: 465 rendered live boxes; bands item (0.0254, 0.8385, -0.0998)..(0.1029, 0.9494, 0.1068), empty hands (0.0124, 0.8034,
	   -0.1251)..(0.0460, 0.9014, -0.0750) (the four boxes of twov's throw follow-through left out), crouching (0.1405, 0.6074,
	   0.0307)..(0.2082, 0.7241, 0.0308).
	st0 PASS: every pre-change hash and notice list, c9's bits=c0000000 on 520, stable=0 everywhere, G12's verdict kinds.
	st1 PASS: all eight scripts e=/dirc=/in=/hdir= equal frozen and live (5 runs each), the traces bit-equal over 900 records
	   (n9 to 547: every live run stopped at 548, the NPC impulse stop, and DIFFERED there; since design 2026-12-11-tas-cnpp-
	   pipe-climb Part B the launch counts the actor's own steps with the switch 1 and n9 is judged over the whole trace with a
	   plain VERIFIED), plain VERIFIED, the exact mark, no bit
	   31 or 25. c9 10.592 m/s 2.3575 m (vanilla best 10.556, 2.339), f1j 10.492 2.339 on the ledge, n9 10.387 2.147, c10
	   6.159 1.027 (vanilla best 5.254), c8 6.719 (vanilla 6.97..7.83, the downward push), c7 6.159: the jump at 519 does not
	   take off (mstate 128 on 520 without lift), the hit keeps its direction. u1s: a place between the inner and the mean box
	   takes the grid maximum 1.1602.
	st2 PASS: seven games, no stale or re-run difference, replay=2 with the advance's e and dirc in every re-run, no spawn box;
	   the explosive's id repeated in 26 of 28 replays, the fallback acted once per stable c9 game (17159 for 16899).
	st3 PASS (Edit, advanced world, during a Verify live run, the saved start_env). st4: no own-fragment hit at 8.84 m in 10 + 10
	   runs (the switch 0 too: the rule could not be shown to act); the stable boom mark reads 'cannot hit the actor'.
	st5 PASS: on pristart the arrival's actor differs (11 items, no F1: empty hands); on the arrival's own autosave the two true
	   runs equal the editor's blast fields and path (900 records), the run check reads "equal to the editor's path", and with
	   the switch 0 the start check prints "tas_grenade_stable off, editor on".

Results of 2026-12-12 (T3 of design 2026-12-11-tas-cnpp-pipe-climb; xrGame of e4e0c2d4; PRINADE_STEPS m2, g3, g3m, g3b, g4, g9,
g13, g14, g15, st0, st1, st2, st5): every check passes. The take-place check holds on every script it reads: all takes read
place=hand (item_sched=0) and live took in the hand, except three hand_alt takes, each a take on the item's own update while
standing: cnpp n9 / st1n n9 / skipc nr (CNPP start, tick 238, fuse flag not raised, live in the hand, explosion 520 as frozen)
and two's F1 (tick 568, clock=0 after the first blast; fuse flag as before, window 829..834, live 833 pass and 830 real). No
take reads place=origin. st0's twelve hashes are unchanged. Every st1 and st2 prediction hash equals the 2026-12-09 run's.
st1 n9 and st2n1 (switch 1): the traces equal live over all 900 records and Verify reads a plain VERIFIED: Part B (frozen
launch end world=31, live world=34, both on 551 = hit + 30). G3m windows and live ticks as recorded above.

Results of 2026-12-09 on the final fixer's build (g14, g15 only):
	g14 PASS: nadeskip on 520 (live 520) in all four advances: sk (420) and skf (285) through the joined branch, nr (500) and
	   nr2 (515) at the CNPP start through the unjoined branch (the grenade asleep at the freeze; before this fix no notice).
	g15 PASS: ch3's explosion lists the five followers (chars=5), no crash, hash 1D3102C7 equal after the re-simulation; ch1/ch2
	   land near the actor (chars 0). Not staged: a blast hit on the actor with a character in the list (letter t), and a
	   character the explosion box pushes ('put back'). pu: nadepush of 'wpn_ak745730' on 757, the walk's touch.

Results of 2026-12-09 on 417e307d (fixer round 2; the regressions on 417e307d match the baseline):
	g1, g2, g3 (all 8 standing variants, no flag), g3m, g3b (hold uncertain=0, 637 = live 4 of 4; b0 uncertain=1, inside), g4,
	g6 c9/c8/f1j, g6b, g7 (hashes equal, no checkpoint mismatch, epoch reboots), g8, g9 (second explosion flagged, live inside),
	g10, g11 PASS.
	g5 FAIL then by the same-tick velocity only (3.5 to 3.7 m/s at the landing; landing ticks 1 to 3 apart, live against live
	3.9 m/s): fixer round 3 judges the velocity by the N18 rule (best of i-1..i+1; live against live 0.20 m/s).
	g6 c10 FAIL: peak 5.025 against live 4.642 (S4 live 4.76 to 5.07: the weak launch's own live spread).
	g13 FAIL by the rise (2.280 against 2.130): live's impulse stops 3 steps early at CNPP (an NPC's RPG-7 missile spawn far
	away steps an activation shape 3 times right after the hit and advances ph_world->m_steps_num); launch within 0.06 m up
	to the stop, then up to 0.45 m off. Fixer round 3 judges the rise up to the earlier impulse stop and reports the rest.
	Health bands: 3 of 66 vouched live hits fell below the band's floor (one ray behind an obstacle): fixer round 3 widens the
	floor by one ray's share (kBlastRaysPerCall).

Results of 2026-12-09 (xrGame of 3ebfee48 with the T5 constants; superseded by the block above; details in the T5 report):
	g1 PASS: type on 4057 frozen and live, place lines and items/weight/invhash/bag equal on 5075 ticks; a type with no other
	   section does nothing.
	g2 PASS: the throw records bit-identical in 9 of 9 runs each; the grenade tracks bit-equal on every tick before the
	   explosion (largest 0.000000 m); rest points bit-equal where live explodes on the predicted tick (b1 5 of 9, b2 3 of 9).
	g3 FAIL (flag only): all 32 standing live runs explode on the predicted tick, but dn80 and dn100 carry the fuse flag and raise
	   nadefuse: a slowly rolling grenade passes the 2.0619 m step with d 2.0615 and 2.0625, inside kNadeFlightMargin 0.001
	   (the brief's rule: the measured spread 0.0000 + 0.001).
	g3m PASS: b0 window 4826..4836 (predicted 4830), b1 4558..4576 (4559), b2 4579..4593 (4591); every live tick inside.
	g3b FAIL (hold): the advance leaves the real fake at the item's spawn place (the actor's start, 1.30 m from the hand
	   stand-in): adopted uncertain=1, fuse flag; the predicted tick 637 equals live's in 4 of 4. b0 PASS (uncertain=1, inside).
	g4 PASS: to the end, marks, no unvouching grenade notice, cond and place lines equal in 9 of 9, the runs differ first at
	   4982/4983 (the known live-against-live difference); prediction 13.5 s with the switch 1, 12.5 s with 0.
	g5 FAIL: hit on live's tick 3 of 3 standing and crouching, bit 31, no bit 25; standing: live's health 0.6747 below the band's
	   floor 0.6753 in one run (BlastEffectBand clamps the band at effect 1, live's effect was 1.0046), position within 0.10 m
	   (0.0997, 0.0701, 0.0564), velocity 3.7 to 3.9 m/s off at the landing (the prediction lands 2 to 3 ticks earlier; live
	   against live 3.9 m/s there too); crouching within every limit.
	g6 PASS: c9 hit 521 in 3 of 3, peak 10.479 against live 10.499, rise 2.318 / 2.321, apex 0.07 to 0.21 m; f1j hit 501 in 3 of
	   3, 10.399 / 10.398, 2.305 / 2.304, apex 0.03 to 0.08 m; c8 7.124 against live 7.281/7.115/7.195/7.765 (mean 7.339), c10
	   5.025 against 4.970/4.756/5.067; no own-fragment hit in 16 nade-jump runs (c9, f1j, c8, c10, CNPP).
	g6b PASS: the box resolves bit-equal (0.0000 m) with tas_ignore_item_collision 0 and 1, the grenade at the soles lifts the
	   actor 0.33 m on the explosion tick in both; effect 1 both; inside 1 live, 0 frozen (class edge 'b': 0.013 m above the
	   soles is below the inner box's floor 0.0315). No crate or body within 12 m of the start spot (physics dump count 0).
	g7 FAIL: a restored checkpoint does not reproduce a grenade ghost: selftest E3 "checkpoint 350: tick 375 field
	   world_latch.ghost.pos" (c9), seek 400 "checkpoint mismatch at tick 400 field physics_objects.ghost.xform", seek 519 and
	   primain4's seeks 4834/4840 "mismatch at tick 501 / 4827 field physics_objects.AABB": the save is loaded again and
	   checkpoints are off for the session. The hashes still equal (epoch reboots before type and throw as designed).
	g8 PASS: notice 0x10000 at 4057, item horizon 4597, b1/b2 241AAFC8.
	g9 FAIL: both explosions, items and place lines as live, but the second (F1) explosion 833 frozen against 829 (pass) and 830
	   (real) without a fuse flag: after the first blast launched the actor the camera follows an approximate path and the
	   in-flight d crosses 2.0619 m on other ticks. Variant: nadeobj|grenade_f1 on 431.
	g10 PASS: live slot 3 of 4 as frozen, explosion 734 and hit 735 in both, nadehit with q. (With tas_ignore_item_collision 0
	   the rifle touches the actor at its drop live, the path is unvouched from tick 82 and the explosion moved to 731/734.)
	g11 PASS: switch 0 and 1: path 32797CCF, notices, drop parked and drop lines equal.
	g13 FAIL: hit 521 in 3 of 3, peak 10.440 against 10.314, apex 0.18 to 0.20 m, but rise 2.306 against 2.121: an overhead
	   obstacle stops live 5 ticks earlier; the path is up to 0.46 m off (mean 0.21 m) while live repeats within 0.11 m. Empty
	   hands there (the only grenade is thrown): the stand-in centre (one per stance) lies 0.08 m from live's empty-hands
	   centre, the hit's direction differs (z -0.121 against -0.161) and the launch's horizontal speed is 10% off.
	true: not comparable: pristart loaded from the menu is no level entry, the cells start at the early autostart without the
	   editor's soft reload, and the nade key at tick 0 draws nothing (no grenade thrown, items 16 to the end); primain4's true
	   run stalls (TIMEOUT at @wait_script). The pass pace stands for the true run.

Blast spread (live against live; T5 retest round 3, 2026-12-09, one round of three real-pace runs per script; the Verify defaults of
TasEdConsole.cpp come from its max line: 2 x 0.1370 -> 0.30 m, 2 x 3.7313 -> 7.5 m/s)
	spread c1b pairs=3 pos_same=0.1108 vel_same=3.7329 pos_slack1=0.1370 vel_slack1=3.7313
	spread c9 pairs=3 pos_same=0.0428 vel_same=0.1406 pos_slack1=0.0990 vel_slack1=0.1406
	spread f1j pairs=3 pos_same=0.0865 vel_same=6.4402 pos_slack1=0.0865 vel_slack1=0.2900
	spread n9 pairs=3 pos_same=0.0309 vel_same=0.1109 pos_slack1=0.0909 vel_slack1=0.1109
	predicted c1b pos_slack1=0.0977 vel_slack1=3.3340 (pos_same=0.0768 vel_same=3.7281)
	predicted c9 pos_slack1=0.0908 vel_slack1=0.1782 (pos_same=0.0248 vel_same=0.1782)
	predicted f1j pos_slack1=0.0864 vel_slack1=0.1965 (pos_same=0.0864 vel_same=6.4402)
	predicted n9 pos_slack1=0.3520 vel_slack1=9.4582 (pos_same=0.4372 vel_same=9.4584)
	spread max pos_slack1=0.1370 vel_slack1=3.7313
Earlier rounds spread wider. Round 1: c1b 0.0676 m / 0.1962 m/s, c9 0.2814 / 0.8980, f1j 1.2854 / 9.4242, n9 0.1136 / 0.5810 (max
1.2854 m / 9.4242 m/s; the rule would give 2.6 m and 18.9 m/s). Round 2: c1b 0.1314 / 3.5327, c9 0.1476 / 0.4440, f1j 1.2988 / 9.4237,
n9 0.1341 / 0.3973 (max 1.2988 / 9.4237). f1j's large values come from its landing on a ledge edge: one live run of three misses the
ledge and falls 1.2 m further; up to the first landing round 1 spread at most 0.2814 m / 6.4188 m/s. The velocity numbers include a
landing or a ceiling contact one tick off. So a correct live run can end DIFFERS at the defaults (T7: the CNPP jump 3 of 3 at
0.3002..0.3025 m, the F1, early and late jumps 1 of 3 each); the limits are then raised by hand.
"""
import json
import math
import os
import re
import shutil
import struct
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

NAME = "pri_nade"
ORDER = 996

KEY = "tas_test_prinade"
FIXTURES = os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-08_nade")
PRI_SAVE = "pristart"
CNPP_SAVE = "cnppnadestart"
PRI_ZONE = "zone(34.865, -2.266, -290.553 | 0.2, 0.2, 0.2, 0, 0)"
CNPP_ZONE = "zone(919.09, 0.0, -292.6 | 0.2, 0.2, 0.2, 0, 0)"

SEC_LINE = re.compile(r"^\[tas_test\] prinade sec (\S+) (begin|end)")
EVENT_LINE = re.compile(r"\[tas_event\] st=(-?\d+) (\S+) ?(.*?)(?: \| w=(\S+) f=(\d+) g=(-?\d+))?\s*$")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
NOTICE_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=(\S+) unvouching=(\d) reason=(.*)$")
PROJ_LINE = re.compile(r"^\[tas_editor\] projectile (\d+) kind=(\S+) section=(\S+) index=(\d+) pos=(\S+) (\S+) (\S+) vel=(\S+) (\S+) (\S+) "
	r"force=(\S+) fuse_ms=(\d+) live=([01]) impact=(-?\d+) end_index=(\d+) end=(\S+) (\S+) (\S+) cut=([01]) rest=([01])$")
TRACK_LINE = re.compile(r"^\[tas_editor\] track (\d+) (\d+) pos=(\S+) (\S+) (\S+) pred=(?:(\S+) (\S+) (\S+)|-)$")
LIVE_END = re.compile(r"^\[tas_editor\] live ended: (.*) ticks=(\d+) wall_ms=(\d+) paced_ticks=(\d+)")
FIELD = re.compile(r"(\w+)=(.*?)(?=\s+\w+=|$)")
NADE_HIT = re.compile(r"power=(\S+) impulse=(\S+) ground=(\d) health (\S+) -> (\S+) stamina (\S+) -> (\S+)(?: hdir=([0-9A-F]{4}))?")
GLOG = re.compile(r"^\[tas_editor\] grenade (\S+) tick=(-?\d+) ?(.*)$")
# The frozen take line (design 2026-12-11-tas-cnpp-pipe-climb A10: the place the model chose). GLOG never matches it (nor the
# 'grenade item clock/test/key/gone' lines): its second word is not followed by 'tick='.
HAND_MARGIN = 0.624					# kNadeHandMargin (core/TasEdBlastBand.h)
TAKE_LOG = re.compile(r"^\[tas_editor\] grenade fake take tick=(\d+) item=(\d+) pos=(\S+ \S+ \S+) speed=(\S+) margin=(\S+)"
	r"(?: place=(\S+) item_sched=(\d) moved=(\d) cand=(\d+) clock=(\d))?")

NOTICE_ITEM_NOT_RUN = 1 << 16
NOTICE_GRENADE = 1 << 21
NOTICE_NOT_PREDICTED = 1 << 25
NOTICE_BLAST = 1 << 30
NOTICE_BLAST_HIT = 1 << 31

HEAD = ("[script_stats]\nscript_type = level_reload\nlevel_name = %s\nstart_zone = %s\nsave_name = %s\nautostart = on\n\n"
	"[script_event]\n")


def hexf(word):
	try:
		return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]
	except (ValueError, struct.error):
		return None


def pri(cells):
	return HEAD % ("l11_pripyat", PRI_ZONE, PRI_SAVE) + cells.strip() + "\n"


def cnpp(cells):
	return HEAD % ("l12_stancia", CNPP_ZONE, CNPP_SAVE) + cells.strip() + "\n"


def timeline(events, end):
	"""Script cells from [(tick, token)]: the tokens of a tick in their order, waitPH between ticks, a last wait to end."""
	out, now = [], 0
	for t, tok in sorted(events, key=lambda e: e[0]):
		if t > now:
			out.append("waitPH(%d);" % (t - now))
			now = t
		out.append(tok + ";")
	if end > now:
		out.append("waitPH(%d);" % (end - now))
	text, line = [], []
	for w in out:
		line.append(w)
		if w.startswith("waitPH"):
			text.append(" ".join(line))
			line = []
	if line:
		text.append(" ".join(line))
	return "\n".join(text)


# ------------------------------------------------------------------------------------------------------------ parsing
class Event(object):
	def __init__(self, m):
		self.st = int(m.group(1))
		self.kind = m.group(2)
		self.body = m.group(3) or ""
		self.w = m.group(4)
		self.frame = int(m.group(5)) if m.group(5) else None
		self.sub = self.body.split(" ", 1)[0] if self.kind == "nade" else None
		rest = self.body.split(" ", 1)[1] if (self.kind == "nade" and " " in self.body) else self.body
		self.f = dict(FIELD.findall(rest))

	def vec(self, key):
		v = self.f.get(key, "")
		try:
			return [float(x) for x in v.split()[:3]]
		except ValueError:
			return None

	def num(self, key):
		try:
			return float(self.f.get(key, "").split()[0])
		except (ValueError, IndexError):
			return None


def events(lines, w=None, kind=None, sub=None):
	out = []
	for l in lines:
		if "[tas_event] " not in l:
			continue
		m = EVENT_LINE.search(l)
		if not m:
			continue
		e = Event(m)
		if w and e.w != w:
			continue
		if kind and e.kind != kind:
			continue
		if sub and e.sub != sub:
			continue
		out.append(e)
	return out


def first_run(evs):
	"""The events of the first program of a world in a section (st falls back at a new program)."""
	out, prev = [], None
	for e in evs:
		if e.st < 0:
			continue
		if prev is not None and e.st + 50 < prev:
			break
		out.append(e)
		prev = e.st
	return out


class Trace(object):
	"""An exported trace: rows[tick] = dict(pos, vel, yaw, pitch, mstate, wishful, air)."""

	def __init__(self, path):
		self.rows, self.footer, self.path = {}, None, path
		self.exists = bool(path) and os.path.isfile(path)
		if not self.exists:
			return
		with open(path, "r", encoding="ascii", errors="replace") as f:
			for line in f:
				line = line.rstrip("\r\n")
				if line.startswith("#"):
					m = re.match(r"# end records=(\d+)(?: hash=([0-9A-F]{8}))?", line)
					if m:
						self.footer = m.group(2)
					continue
				fs = line.split()
				if len(fs) < 14:
					continue
				self.rows[int(fs[0])] = {"raw": fs, "pos": [hexf(x) for x in fs[3:6]], "vel": [hexf(x) for x in fs[6:9]],
					"yaw": hexf(fs[9]), "pitch": hexf(fs[10]), "mstate": int(fs[11]), "wishful": int(fs[12]), "air": int(fs[13])}

	def pos(self, t):
		r = self.rows.get(t)
		return r["pos"] if r else None

	def vel(self, t):
		r = self.rows.get(t)
		return r["vel"] if r else None


def dist(a, b):
	return math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b)))


class Section(object):
	"""One section of a game: its lines and what the editor dumped in it."""

	def __init__(self, name, lines, trace=None):
		self.name, self.lines = name, lines
		self.trace = Trace(trace) if trace else None
		ps = [m for m in (PATH_LINE.match(l) for l in lines) if m]
		self.path = ps[-1].groups() if ps else None
		hs = [m for m in (HASH_LINE.match(l) for l in lines) if m]
		self.hash = hs[-1].group(2) if hs else None
		vs = [m for m in (VERIFY_LINE.match(l) for l in lines) if m]
		self.verify = vs[-1].groups() if vs else None
		self.notices = [(int(m.group(1)), int(m.group(2), 16), m.group(3) == "1", m.group(4)) for m in (NOTICE_LINE.match(l) for l in lines) if m]
		self.projectiles = []
		for m in (PROJ_LINE.match(l) for l in lines):
			if m:
				g = m.groups()
				self.projectiles.append({"i": int(g[0]), "kind": g[1], "section": g[2], "index": int(g[3]), "pos": g[4:7], "vel": g[7:10],
					"force": g[10], "fuse_ms": int(g[11]), "live": g[12] == "1", "impact": int(g[13]), "end_index": int(g[14]),
					"end": g[15:18], "cut": g[18] == "1", "rest": g[19] == "1"})
		self.tracks = {}
		for m in (TRACK_LINE.match(l) for l in lines):
			if m:
				g = m.groups()
				self.tracks.setdefault(int(g[0]), []).append((int(g[1]), g[2:5], g[5:8] if g[5] else None))
		les = [m for m in (LIVE_END.match(l) for l in lines) if m]
		self.live_end = les[-1].groups() if les else None
		self.glog = [(m.group(1), int(m.group(2)), m.group(3), l) for m, l in ((GLOG.match(l), l) for l in lines) if m]

	def ev(self, w, kind=None, sub=None, first=True):
		e = events(self.lines, w=w, kind=kind)
		if first:
			e = first_run(e)
		return [x for x in e if sub is None or x.sub == sub]

	def nade(self, w, sub=None):
		return self.ev(w, kind="nade", sub=sub)


# ------------------------------------------------------------------------------------------------------------ the runner
PACE_WORD = {"pass": "pass", "real": "realtime", "fast": "fast"}


class Runner(object):
	"""Installs the fixtures and runs editor games; each game is a list of variants (one script each)."""

	def __init__(self, h, out):
		self.h, self.out = h, out
		self.ec = h.scenario_helper("entry_credit")
		self.summary, self.checks = [], []
		self.saves = h.saves_dir()
		self.scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
		self.tests_dir = os.path.join(h.APPDATA, "tas_tests")
		h.make_dirs(self.scripts_dir)
		user = os.environ.get("USERNAME", "").lower()
		self.private = [user + "_quicksave", user + "_autosave", "all", PRI_SAVE, CNPP_SAVE, "tas_sr_" + KEY, "tas_startworld_" + KEY]
		self.aside = tempfile.mkdtemp(prefix="tas_prinade_aside_")
		self.moved = []
		for name in self.private[:5]:
			for ext in (".sav", ".dds"):
				p = os.path.join(self.saves, name + ext)
				if os.path.isfile(p):
					self.moved.append((os.path.join(self.aside, name + ext), p))
					shutil.move(p, os.path.join(self.aside, name + ext))
		for level in ("l10_radar", "l11_pripyat", "l12_stancia"):
			h.hide_level_scripts(level)
		self.installed = []
		self.values = dict(self.ec.USER_VALUES)
		self.values.update({"tas_stamina_art_regen_true": "1", "tas_lockstep": "0", "tas_lockstep_auto": "1",
			"tas_replayer_level_scripts_early": "1", "tas_stamina_mapswitch": "1", "tas_event_log": "1", "tas_test_nohit": "1",
			"tas_editor_predict_grenades": "1"})
		self.games = 0

	def note(self, t):
		self.summary.append("NOTE " + t)
		print("NOTE " + t, flush=True)

	def check(self, ok, text):
		self.checks.append((bool(ok), text))
		self.summary.append(("PASS " if ok else "FAIL ") + text)
		print(("PASS " if ok else "FAIL ") + text, flush=True)
		return ok

	def remove_private(self):
		for name in self.private:
			for ext in (".sav", ".dds"):
				p = os.path.join(self.saves, name + ext)
				if os.path.exists(p):
					os.remove(p)

	def clear(self):
		for p in self.installed:
			if os.path.exists(p):
				os.remove(p)
		del self.installed[:]
		for ext in (".ltx.path", ".path", ".ltx.autosave"):
			p = os.path.join(self.scripts_dir, KEY + ext)
			if os.path.exists(p):
				os.remove(p)

	def install(self, text, save, save_dir=None):
		self.clear()
		self.remove_private()
		self.h.install_appdata_script(KEY + ".ltx", text)
		self.installed.append(os.path.join(self.scripts_dir, KEY + ".ltx"))
		for ext in (".sav", ".dds"):
			s = os.path.join(save_dir or FIXTURES, save + ext)
			if os.path.isfile(s):
				target = os.path.join(self.saves, save + ext)
				shutil.copyfile(s, target)
				if target not in self.h._added_files:
					self.h._added_files.append(target)
				self.installed.append(target)

	def close(self):
		self.clear()
		self.remove_private()
		for target, path in self.moved:
			while path in self.h._added_files:
				self.h._added_files.remove(path)
			if os.path.exists(path):
				os.remove(path)
			shutil.move(target, path)
		shutil.rmtree(self.aside, ignore_errors=True)
		try:
			with open(os.path.join(self.out, "summary.txt"), "a", encoding="utf-8") as f:
				f.write("\n".join(self.summary) + "\n")
		except OSError:
			pass

	@staticmethod
	def sec(n, body):
		return "@log prinade sec %s begin\n@flush\n%s@log prinade sec %s end\n@flush\n" % (n, body, n)

	def game(self, label, variants, overrides=None, save=PRI_SAVE, timeout=3600, times=None, extra=None, save_dir=None):
		"""Runs one editor game; variants: dicts with name, text, runs (list of paces), and optional
		fresh (a reset after the load), pre (commands before the load), post (commands at the end of the prediction's
		section), live_post (commands after each live run's dumps), no_pred (no prediction section of its own).
		Returns {section name: Section}."""
		h = self.h
		self.install(variants[0]["text"], save, save_dir)
		for fname, text in (extra or {}).items():
			h.install_appdata_file(os.path.join(self.tests_dir, fname), text)
			self.installed.append(os.path.join(self.tests_dir, fname))
		names = []
		t = "@log prinade test begin\n@timeout 3300\n@wait_menu\n"
		for i, v in enumerate(variants):
			n = v["name"]
			fname = "prinade_%s_%d.ltx" % (label, i)
			h.install_appdata_file(os.path.join(self.tests_dir, fname), v["text"])
			self.installed.append(os.path.join(self.tests_dir, fname))
			body = v.get("pre", "")
			if i == 0:
				body += "tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\n@wait editor edit\n" % KEY
			else:
				body += "tas_editor_load_text %s\n@wait_frames 3\n@wait editor edit\n@wait_ms 1000\n@wait editor edit\n" % fname
			if v.get("fresh") and i > 0:
				body += "tas_editor_reset\n@wait_frames 3\n@wait editor edit\n@wait_ms 1000\n@wait editor edit\n"
			tr = "%s_%s_pred" % (label, n)
			body += "tas_editor_dump\ntas_editor_hash\ntas_editor_notices\ntas_editor_projectiles\ntas_editor_export_trace %s\n" % tr
			body += v.get("post", "") + "@flush\n"
			t += self.sec(n + "_pred", body)
			names.append((n + "_pred", tr))
			counts = {}
			for pace in v.get("runs", []):
				k = counts.get(pace, 0)
				counts[pace] = k + 1
				sn = "%s_%s%d" % (n, pace, k)
				tr = "%s_%s" % (label, sn)
				# "verify": the live run that verifies (tas_editor_verify at the real pace), as cnpp_climb's Verify runs
				start = "tas_editor_verify_pace real\ntas_editor_verify\n" if pace == "verify" else "tas_editor_live %s\n" % PACE_WORD[pace]
				body = start + "@wait editor live\n@wait editor edit\n@wait_ms 500\n@wait editor edit\ntas_editor_dump\n" \
					"tas_editor_notices\ntas_editor_projectiles live\n"
				for j in range(3):
					body += "tas_editor_projectile_track %d\n" % j
				body += "tas_editor_export_trace %s live\n" % tr + v.get("live_post", "") + "@flush\n"
				t += self.sec(sn, body)
				names.append((sn, tr))
			for suffix, commands in v.get("after", []):
				# a section of its own: the commands (an advance, seeks, an edit), then the dumps of the prediction
				sn = "%s_%s" % (n, suffix)
				tr = "%s_%s" % (label, sn)
				body = commands + "tas_editor_dump\ntas_editor_hash\ntas_editor_notices\ntas_editor_projectiles\n" \
					"tas_editor_export_trace %s\n@flush\n" % tr
				t += self.sec(sn, body)
				names.append((sn, tr))
		t += "tas_editor_close discard\n@wait_menu\n@log prinade test end\n@flush\nquit\n"
		for _, tr in names:
			h.keep_trace(tr, "stale")
		test = "prinade_" + label
		h.install_test(test, t)
		vals = dict(self.values)
		vals.update(overrides or {})
		h.write_config(vals, test)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		on_line = {}
		if times is not None:
			for v in variants:
				for word in ("begin", "end"):
					key = "[tas_test] prinade sec %s_pred %s" % (v["name"], word)
					on_line[key] = (lambda k=key: times.__setitem__(k, time.time()))
		r = h.run_game(timeout_s=timeout, on_line=on_line or None)
		self.games += 1
		gdir = os.path.join(self.out, label)
		os.makedirs(gdir, exist_ok=True)
		if r.log_copy and os.path.isfile(r.log_copy):
			shutil.copyfile(r.log_copy, os.path.join(gdir, "game.log"))
		problem = h.run_problem(r)
		self.note("game %s: %.1f s, problem: %s" % (label, r.seconds, problem or "none"))
		self.check(not problem, "game %s: %s" % (label, problem or "ended normally"))
		raw, cur = {}, None
		for l in r.log_lines:
			m = SEC_LINE.match(l)
			if m:
				cur = m.group(1) if m.group(2) == "begin" else None
				if cur:
					raw[cur] = []
				continue
			if cur:
				raw[cur].append(l)
		out = {}
		for sn, tr in names:
			kept = h.keep_trace(tr, NAME)
			target = None
			if os.path.isfile(kept):
				target = os.path.join(gdir, "trace_" + sn + ".txt")
				shutil.move(kept, target)
			lines = raw.get(sn)
			if lines is None:
				self.note("game %s: section %s missing" % (label, sn))
				continue
			with open(os.path.join(gdir, sn + ".txt"), "w", encoding="utf-8") as f:
				f.write("\n".join(lines) + "\n")
			out[sn] = Section(sn, lines, target)
		out["_log"] = r.log_lines
		# the project as the game left it (st3 reads a saved project's start_env)
		proj = os.path.join(self.scripts_dir, KEY + ".ltx")
		if os.path.isfile(proj):
			shutil.copyfile(proj, os.path.join(gdir, "project.ltx"))
		self.clear()
		self.remove_private()
		return out


# ------------------------------------------------------------------------------------------------------------ scripts
# The pristart start spot (S4, C): "nade; pitch(85); waitPH(150); +zoom; waitPH(2); -zoom" throws the RGD5 at tick 270
# (force 10); it lands about 0.7 m ahead and rests 1.53 m from the actor (33.384 -2.215 -290.171); live explodes on 522 and
# the hit lands on 523. "+forward" 470..500 brings the actor to 0.735 m of it: the explosion moves to 520, the hit to 521.
C_HEAD = [(0, "nade"), (0, "pitch(85)"), (150, "+zoom"), (152, "-zoom")]
C_WALK = [(470, "+forward"), (500, "-forward")]


def c_script(extra, end=900, head=None):
	return pri(timeline((head or C_HEAD) + list(extra), end))


def primain4_text():
	with open(os.path.join(FIXTURES, "primain4.ltx"), "r", encoding="latin-1", newline="") as f:
		return f.read()


B_LINE101 = "+zoom; tas_strafebot_side 2;+jump;airborne();-jump;+moveright;ground();-moveright; yaw(-4.058);waitPH(2);"
B_LINE101_FIRE = "+fire; tas_strafebot_side 2;+jump;airborne();-jump;-fire;+moveright;ground();-moveright; yaw(-4.058);waitPH(2);"
B_LINE107 = "-zoom; tas_strafebot_side 2;+jump;airborne();-jump;+moveright;ground();-moveright; yaw(-18.32);waitPH(2);"
B_TYPE = "yaw(-12.679); type"


def b_text(kind):
	"""primain4 (b0), its F1 fire throw (b1: line 101 +fire/-fire in the jump, line 107 without -zoom) and the RGD5 fire throw
	(b2: b1 without type), S4's variants."""
	t = primain4_text()
	if kind == "b0":
		return t
	assert B_LINE101 in t and B_LINE107 in t and B_TYPE in t, "primain4.ltx is not the fixture this scenario knows"
	t = t.replace(B_LINE101, B_LINE101_FIRE, 1).replace(B_LINE107, B_LINE107[len("-zoom; "):], 1)
	if kind == "b2":
		t = t.replace(B_TYPE, "yaw(-12.679);", 1)
	return t


# ------------------------------------------------------------------------------------------------------------ helpers
def canon(sec, w):
	"""The events of a world of a section with their path tick: a line written in the frame's early phases (the scheduler
	pass, ProcessGameEvents: take, sched, fuse, explode, blast, hit, gone) carries live the st of the tick before (the replayer
	counts the tick later in the frame) and frozen the tick being simulated. Both are mapped by g= (g_tas_tick) to the cond line
	of the same g: path tick = that cond's st + 1 when the line follows it in its g, else the line's own st."""
	evs = [e for e in events(sec.lines, w=w) if e.st >= -1]
	cond_g = {}
	for l in sec.lines:
		if " cond " not in l or ("w=%s " % w) not in l:
			continue
		m = EVENT_LINE.search(l)
		if m and m.group(6) is not None and int(m.group(1)) >= 0:
			cond_g.setdefault(int(m.group(6)), int(m.group(1)))
	out = []
	for l in sec.lines:
		if "[tas_event] " not in l or ("w=%s " % w) not in l:
			continue
		m = EVENT_LINE.search(l)
		if not m:
			continue
		e = Event(m)
		g = int(m.group(6)) if m.group(6) is not None else None
		e.g = g
		if e.kind == "cond":
			e.tick = e.st
		elif g is not None and g in cond_g:
			e.tick = cond_g[g] + 1
		elif g is not None and cond_g:
			# past the program's end (the live tail has no cond lines): from the last cond line before it
			g0 = max([x for x in cond_g if x < g] or [min(cond_g)])
			e.tick = cond_g[g0] + (g - g0) + 1
		else:
			e.tick = e.st if e.st >= 0 else None
		out.append(e)
	return out


def nade_lines(sec, w, first=True):
	"""[(path tick, sub, event)] of the nade lines (and the actor's own blast/fragment hit lines) of the first program."""
	out, prev = [], None
	for e in canon(sec, w):
		if e.kind == "cond":
			if first and prev is not None and e.st + 50 < prev:
				break
			prev = e.st
			continue
		if e.kind == "nade" or (e.kind == "hit" and "actor(grenade" in e.body):
			out.append((e.tick, e.sub if e.kind == "nade" else "hitline", e))
	return out


def yaw_rot(v, h):
	"""World offset v into the actor's frame of model yaw h (XFORM i = (cos h, 0, sin h), k = (-sin h, 0, cos h))."""
	c, s = math.cos(h), math.sin(h)
	return [v[0] * c + v[2] * s, v[1], -v[0] * s + v[2] * c]


def yaw_from(world_off, local):
	"""The model yaw that turns local into world_off (both from the actor's position)."""
	return math.atan2(world_off[2], world_off[0]) - math.atan2(local[2], local[0])


def sub(a, b):
	return [x - y for x, y in zip(a, b)]


def mean(xs):
	return sum(xs) / len(xs) if xs else None


def blast_actor(sec, w):
	"""The actor's blast line of a section: dict(tick, box_min, box_max, centre_local, local, crouch, item, effect, explode) and the
	fields of design 2026-12-09-tas-grenade-stable S14 as the line prints them (vanilla, stable, replay, e, dirc, in)."""
	nl = nade_lines(sec, w)
	ex = [e for t, s, e in nl if s == "explode"]
	for t, s, e in nl:
		if s != "blast" or e.f.get("obj") != "actor":
			continue
		box = [float(x) for x in e.f["box"].split()]
		centre, pos, local = e.vec("centre"), e.vec("pos"), e.vec("local")
		after = None
		if ex:
			pv = ex[0].f.get("pos", "").split("->")
			after = [float(x) for x in pv[1].split()[:3]] if len(pv) > 1 else None
		h = yaw_from(sub(after, pos), local) if after else None
		return {"tick": t, "box_min": box[:3], "box_max": box[3:6], "centre": centre, "pos": pos, "local": local,
			"centre_local": yaw_rot(sub(centre, pos), h) if h is not None else None, "yaw": h, "crouch": e.f.get("crouch") == "1",
			"item": e.f.get("item"), "effect": e.num("effect"), "inside": e.f.get("inside"), "explode": after, "slot": e.f.get("slot"),
			"n": e.f.get("n"), "vanilla": e.num("vanilla"), "stable": e.f.get("stable"), "replay": e.f.get("replay"), "e": e.f.get("e"),
			"dirc": e.f.get("dirc"), "in": e.f.get("in")}
	return None


# ------------------------------------------------------------------------------------------------------------ steps
def variant_text(v):
	if "text" in v:
		return v["text"]
	if "pri" in v:
		return pri(v["pri"])
	if "cnpp" in v:
		return cnpp(v["cnpp"])
	if "file" in v:
		with open(v["file"], "r", encoding="latin-1", newline="") as f:
			return f.read()
	raise ValueError("variant %s has no text" % v.get("name"))


def step_plan(R):
	"""PRINADE_PLAN: a JSON file {label, save, overrides, timeout, variants: [{name, pri|cnpp|file|text, runs, fresh, pre, post}]}:
	one game, its sections written to <out>/<label>; no checks but the game's end."""
	path = os.environ.get("PRINADE_PLAN")
	if not path or not os.path.isfile(path):
		R.check(False, "plan: PRINADE_PLAN missing")
		return
	with open(path, "r", encoding="utf-8") as f:
		plan = json.load(f)
	vs = []
	for v in plan["variants"]:
		d = dict(v)
		d["text"] = variant_text(v)
		vs.append(d)
	secs = R.game(plan["label"], vs, plan.get("overrides"), plan.get("save", PRI_SAVE), int(plan.get("timeout", 3600)))
	for n, s in sorted(secs.items()):
		if n.startswith("_"):
			continue
		R.note("%s path=%s verify=%s live_end=%s" % (n, s.path and (s.path[0], s.path[1], s.path[3], s.path[4]), s.verify and s.verify[:2],
			s.live_end and s.live_end[:2]))


# ------------------------------------------------------------------------------------------------------------ M
M_ITEMS = {"g": [], "e": [(420, "nade")], "r": [(420, "rifle")]}
M_STANCES = {"s": [], "w": [(505, "+forward"), (540, "-forward")], "j": [(512, "jump")],
	"x": [(495, "+moveright"), (512, "jump"), (545, "-moveright")], "c": [(440, "+crouch"), (600, "-crouch")]}
M_STANCE_NAMES = {"s": "standing", "w": "walking", "j": "jumping", "x": "strafe jumping", "c": "crouching"}
M_ITEM_NAMES = {"g": "grenade in hand", "e": "empty hands", "r": "rifle in hand"}


def m1_variants(reps):
	out = []
	for st in "swjxc":
		for it in "ger":
			out.append({"name": "m_%s%s" % (st, it), "text": c_script(M_STANCES[st] + M_ITEMS[it], end=830), "runs": ["pass"] * reps,
				"fresh": True})
	return out


def m2_variants(reps):
	def head(pitch):
		return [(0, "nade"), (0, "pitch(%d)" % pitch), (150, "+zoom"), (152, "-zoom")]
	moving = ["pass"] * reps + ["real"] * reps + ["fast"] * reps
	return [
		{"name": "m2_p0", "text": c_script([], end=830, head=head(0)), "runs": ["pass"] * reps, "fresh": True},
		{"name": "m2_p21", "text": c_script([], end=830, head=head(21)), "runs": ["pass"] * reps, "fresh": True},
		{"name": "m2_w", "text": c_script([(140, "+forward"), (300, "-forward")], end=830, head=head(21)), "runs": moving, "fresh": True},
		{"name": "m2_s", "text": c_script([(140, "+moveright"), (300, "-moveright")], end=830, head=head(21)), "runs": moving, "fresh": True},
		{"name": "m2_b0", "text": b_text("b0"), "runs": ["pass", "pass", "pass", "real", "fast"], "fresh": True},
	]


def take_info(sec, w):
	nl = nade_lines(sec, w)
	for t, s_, e in nl:
		if s_ == "take":
			return {"tick": t, "pos": e.vec("pos"), "actor": e.vec("actor"), "yaw": e.num("yaw"), "vel": e.vec("vel"), "frags": e.f.get("frags"),
				"sect": e.f.get("sect"), "local": yaw_rot(sub(e.vec("pos"), e.vec("actor")), e.num("yaw"))}
	return None


def box_stats(boxes, margin=0.03):
	mins = [b["box_min"] for b in boxes]
	maxs = [b["box_max"] for b in boxes]
	inner = ([max(m[k] for m in mins) + margin for k in range(3)], [min(m[k] for m in maxs) - margin for k in range(3)])
	outer = ([min(m[k] for m in mins) - margin for k in range(3)], [max(m[k] for m in maxs) + margin for k in range(3)])
	cl = [b["centre_local"] for b in boxes if b["centre_local"]]
	centre = [mean([c[k] for c in cl]) for k in range(3)] if cl else None
	empty = any(inner[0][k] > inner[1][k] for k in range(3))
	return {"inner": inner, "outer": outer, "centre": centre, "empty": empty, "n": len(boxes),
		"centre_spread": [max(c[k] for c in cl) - min(c[k] for c in cl) for k in range(3)] if cl else None}


def fmt3(v):
	return "(%s)" % ", ".join("%.4f" % x for x in v) if v else "-"


def compare_lines(fz, lv):
	"""Frozen and live nade lines of one variant by path tick: take, sched (tick, interval, hand), fuse, explode, blast, hit, gone.
	Returns (equal, the first difference)."""
	def key(t, s_, e):
		if s_ == "sched":
			return (t, s_, int(e.f.get("next", "0")) - int(e.f.get("due", "0")), e.f.get("hand"))
		return (t, s_)
	a = [key(*x) for x in fz if x[1] in ("take", "sched", "fuse", "explode", "blast", "hit", "gone")]
	b = [key(*x) for x in lv if x[1] in ("take", "sched", "fuse", "explode", "blast", "hit", "gone")]
	for i in range(max(len(a), len(b))):
		x = a[i] if i < len(a) else None
		y = b[i] if i < len(b) else None
		if x != y:
			return False, "line %d: frozen %s live %s" % (i, x, y)
	return True, "%d lines" % len(a)


def analyze_m(R, secs, label):
	res = {}
	lives = [(n, s_) for n, s_ in sorted(secs.items()) if not n.startswith("_") and not n.endswith("_pred")]
	# 1. the actor's box per stance (pass pace)
	boxes = []
	for n, s_ in lives:
		if "_pass" not in n:
			continue
		b = blast_actor(s_, "lv")
		if b:
			b["name"] = n
			boxes.append(b)
			R.note("M box %s crouch=%d item=%s box=%s..%s centre_local=%s local=%s effect=%s" % (n, b["crouch"], b["item"],
				fmt3(b["box_min"]), fmt3(b["box_max"]), fmt3(b["centre_local"]), fmt3(b["local"]), b["effect"]))
	for stance, crouch in (("standing", False), ("crouching", True)):
		bs = [b for b in boxes if b["crouch"] == crouch]
		if bs:
			st = box_stats(bs)
			res[stance] = st
			R.note("M %s boxes=%d inner=%s..%s outer=%s..%s centre=%s centre spread=%s%s" % (stance, st["n"], fmt3(st["inner"][0]),
				fmt3(st["inner"][1]), fmt3(st["outer"][0]), fmt3(st["outer"][1]), fmt3(st["centre"]), fmt3(st["centre_spread"]),
				" INNER BOX EMPTY" if st["empty"] else ""))
	# 2. the take's place in the actor's frame (pass pace)
	takes = []
	for n, s_ in lives:
		t = take_info(s_, "lv")
		if not t:
			continue
		t["name"] = n
		if s_.trace and s_.trace.exists:
			for k in (0, 1, 2, 3):
				p = s_.trace.pos(t["tick"] - k)
				t["local_k%d" % k] = yaw_rot(sub(t["pos"], p), t["yaw"]) if p else None
			p1 = s_.trace.pos(t["tick"] - 1)
			t["actor_vs_trace"] = dist(p1, t["actor"]) if p1 else None
		takes.append(t)
		R.note("M take %s tick=%d sect=%s frags=%s local=%s speed=%.3f actor-trace(T-1)=%s" % (n, t["tick"], t["sect"], t["frags"],
			fmt3(t["local"]), math.sqrt(sum(x * x for x in t["vel"])), t.get("actor_vs_trace")))
	pt = [t for t in takes if "_pass" in t["name"]]
	if pt:
		for k in ("local", "local_k0", "local_k1", "local_k2", "local_k3"):
			ls = [t[k] for t in pt if t.get(k)]
			if not ls:
				continue
			m = [mean([l[i] for l in ls]) for i in range(3)]
			dev = max(dist(l, m) for l in ls)
			R.note("M take offset by %s: mean %s largest deviation %.4f over %d pass runs" % (k, fmt3(m), dev, len(ls)))
			res["take_" + k] = {"mean": m, "dev": dev, "n": len(ls)}
	# 3. the render lag of the real and fast paces (moving wind-ups) against the pass-pace model
	off = res.get("take_local", {}).get("mean")
	lags = []
	for t in takes:
		if "_pass" in t["name"] or off is None:
			continue
		v = t["vel"]
		sp = math.sqrt(v[0] ** 2 + v[1] ** 2 + v[2] ** 2)
		if sp < 0.5:
			continue
		h = t["yaw"]
		c, s2 = math.cos(h), math.sin(h)
		model = [t["actor"][0] + off[0] * c - off[2] * s2, t["actor"][1] + off[1], t["actor"][2] + off[0] * s2 + off[2] * c]
		lag_v = sub(model, t["pos"])
		n_ticks = sum(a * b for a, b in zip(lag_v, v)) / sp / (sp * 0.01)
		lags.append(n_ticks)
		R.note("M lag %s speed=%.3f model-live=%s along v %.4f m = %.2f ticks" % (t["name"], sp, fmt3(lag_v),
			sum(a * b for a, b in zip(lag_v, v)) / sp, n_ticks))
	res["lags"] = lags
	# 4. the camera distance in flight between identical pass runs
	by_var = {}
	for n, s_ in lives:
		if "_pass" in n:
			by_var.setdefault(n.rsplit("_pass", 1)[0], []).append(s_)
	worst = 0.0
	for v, ss in by_var.items():
		# the same in-flight sched line: the same path tick (a run whose cadence took another phase shares few or none)
		ds = [dict((t, float(e.f["d"])) for t, s_, e in nade_lines(x, "lv") if s_ == "sched" and e.f.get("hand") == "0") for x in ss]
		for i in range(len(ds)):
			for j in range(i + 1, len(ds)):
				common = sorted(set(ds[i]) & set(ds[j]))
				if common:
					d = max(abs(ds[i][k] - ds[j][k]) for k in common)
					worst = max(worst, d)
					R.note("M flight d %s runs %d/%d: %d shared in-flight updates (of %d/%d), largest |d diff| %.4f" % (v, i, j, len(common),
						len(ds[i]), len(ds[j]), d))
	res["flight_d"] = worst
	# 5. the frozen lines against live's, per variant and pass run; the explosion tick of each run
	for n, s_ in sorted(secs.items()):
		if not n.endswith("_pred"):
			continue
		v = n[:-5]
		fz = nade_lines(s_, "fz")
		for ln, ls in lives:
			if not ln.startswith(v + "_"):
				continue
			lv = nade_lines(ls, "lv")
			ok, why = compare_lines(fz, lv)
			ex_f = [t for t, s2, e in fz if s2 == "explode"]
			ex_l = [t for t, s2, e in lv if s2 == "explode"]
			R.note("M lines %s vs %s: %s (%s); explode frozen %s live %s" % (n, ln, "equal" if ok else "differ", why, ex_f, ex_l))
			res.setdefault("lines", []).append((n, ln, ok, why, ex_f, ex_l))
		# 6. the wave's phase: the explosion centre in the actor's frame, frozen and live
		bf = blast_actor(s_, "fz")
		for ln, ls in lives:
			if ln.startswith(v + "_"):
				bl = blast_actor(ls, "lv")
				if bf and bl:
					R.note("M wave %s vs %s: local frozen %s live %s (|d| %.4f)" % (n, ln, fmt3(bf["local"]), fmt3(bl["local"]), dist(bf["local"], bl["local"])))
	with open(os.path.join(R.out, "m_%s.json" % label), "w", encoding="utf-8") as f:
		json.dump(res, f, indent=1, default=str)
	return res


def step_m1(R):
	reps = int(os.environ.get("PRINADE_M_REPS", "2"))
	secs = cached_game(R, "m1", m1_variants(reps))
	analyze_m(R, secs, "m1")


def step_m2(R):
	reps = int(os.environ.get("PRINADE_M_REPS", "2"))
	secs = cached_game(R, "m2", m2_variants(reps))
	analyze_m(R, secs, "m2")


def step_m(R):
	step_m1(R)
	step_m2(R)


# Values found by live runs (see the docstring): the F1 nade jump's walk and jump tick on pristart, the CNPP walk and jump tick,
# the inventory window cells of G10 and G11.
# The F1 (type at 60, the zoom tap at 150) is thrown on 249, rests 0.52 m from the actor after the walk 450..480 and explodes on
# 500 (live and frozen); the hit lands on 501 (probe game probe1, f1w).
F1_WALK = [(450, "+forward"), (480, "-forward")]
F1_JUMP_TICK = 501
# CNPP (probe games probe2 and probe4): the zoom tap at pitch 85 rests the RGD5 1.1 m ahead (919.358 0.038 -291.503); the walk
# 470..490 leaves the actor 0.64 m from it; it explodes on 520 and the hit lands on 521. (The walk to 500 brings the actor so close
# that the explosion box lifts it 0.36 m on 520: the jump on 521 then fires in the air, 5.2 m/s.)
CNPP_WALK = [(470, "+forward"), (490, "-forward")]
CNPP_JUMP_TICK = 521
# pristart's bag (inventory_new.xml: dragdrop_bag at 10+22, 243+33, cells of 41): medkit_scientic at UI 52/93,296, medkit 134,296,
# the 5.45 ammo 175/216,296, grenade_f1 257,296, grenade_rgd5 298,296 (probe game probe3). The binoculars cannot be dropped by key.
G10_CELLS = ("inventory; waitPH(1); cursorX(175); cursorY(296); mouse1click; waitPH(1); drop; waitPH(3); inventory; waitPH(40);\n"
	"inventory; waitPH(1); cursorX(134); cursorY(296); mouse1click; waitPH(1); drop; waitPH(3); inventory; waitPH(40);")
G11_CELLS = "cursorX(257); cursorY(296); mouse1click; waitPH(1);"


# ------------------------------------------------------------------------------------------------------------ G helpers
def fuse_logs(sec):
	"""The frozen 'grenade fuse' log lines: [(tick, serial, throw, edge, lo, hi)]."""
	out = []
	for kind, tick, rest, line in sec.glog:
		if kind != "fuse":
			continue
		m = re.search(r"serial=(\d+) throw=(-?\d+) edge=(\d) window=(-?\d+)\.\.(-?\d+)", rest)
		if m:
			out.append((tick, int(m.group(1)), int(m.group(2)), m.group(3) == "1", int(m.group(4)), int(m.group(5))))
	return out


def glog_of(sec, kind):
	return [(tick, rest) for k, tick, rest, line in sec.glog if k == kind]


def explode_ticks(sec, w):
	return [t for t, s_, e in nade_lines(sec, w) if s_ == "explode"]


def hit_ticks(sec, w):
	return [t for t, s_, e in nade_lines(sec, w) if s_ == "hit"]


def nade_hit(sec, w):
	"""[(tick, health before, health after, power)] of the 'nade hit' lines."""
	out = []
	for t, s_, e in nade_lines(sec, w):
		if s_ == "hit":
			m = NADE_HIT.search(e.body)
			if m:
				out.append((t, float(m.group(4)), float(m.group(5)), float(m.group(1))))
	return out


def hit_bands(sec):
	"""The frozen 'grenade hit' lines: [(tick, health, lo, hi, letters, unvouching)]."""
	out = []
	for tick, rest in glog_of(sec, "hit"):
		m = re.search(r"health=(\S+) band=(\S+)\.\.(\S+) stamina=.*letters=(\S+) unvouching=(\d)", rest)
		if m:
			out.append((tick, float(m.group(1)), float(m.group(2)), float(m.group(3)), m.group(4), m.group(5) == "1"))
	return out


def notices_at(sec, tick, bit=None):
	return [n for n in sec.notices if n[0] == tick and (bit is None or n[1] & bit)]


def grenade_unvouching(sec, lo=0, hi=1 << 30):
	"""Unvouching notices a grenade raised (bit 25 with a grenade kind, bit 21, a grenade key) between lo and hi."""
	out = []
	for n in sec.notices:
		if not (lo <= n[0] <= hi) or not n[2]:
			continue
		r = n[3].lower()
		if (n[1] & NOTICE_GRENADE) or ("grenade" in r) or ("nade" in r) or ("rgd5" in r) or ("_f1" in r) or ("explosion" in r):
			out.append(n)
	return out


def cond_rows(sec, w):
	out, prev = {}, None
	for e in events(sec.lines, w=w, kind="cond"):
		if e.st < 0:
			continue
		if prev is not None and e.st + 50 < prev:
			break
		prev = e.st
		out[e.st] = e
	return out


def cond_compare(fz, lv, fields, lo, hi):
	a, b = cond_rows(fz, "fz"), cond_rows(lv, "lv")
	wrong, seen = [], 0
	for t in range(lo, hi + 1):
		x, y = a.get(t), b.get(t)
		if x is None or y is None:
			continue
		seen += 1
		for f in fields:
			if x.f.get(f) != y.f.get(f):
				wrong.append("st=%d %s %s vs %s" % (t, f, x.f.get(f), y.f.get(f)))
	return seen, wrong


def place_lines(sec, w):
	"""The place lines while the program runs (from path tick 2: not the boot's, not the live tail's or the reset's after it)."""
	return [(e.tick, e.body) for e in canon(sec, w) if e.kind == "place" and e.st >= 0 and e.tick is not None and e.tick >= 2]


def trace_dev(a, b, t0, t1, slack=0):
	"""Largest and mean position distance and velocity difference of two traces over t0..t1 (slack: the best of i-slack..i+slack
	in b by velocity)."""
	pos, vel, n = [], [], 0
	for t in range(t0, t1 + 1):
		ra = a.rows.get(t)
		if not ra:
			continue
		best = None
		for k in range(-slack, slack + 1):
			rb = b.rows.get(t + k)
			if not rb:
				continue
			dv = dist(ra["vel"], rb["vel"])
			if best is None or dv < best[1]:
				best = (dist(ra["pos"], rb["pos"]), dv)
		if best:
			pos.append(best[0])
			vel.append(best[1])
	if not pos:
		return None
	return {"pos_max": max(pos), "pos_mean": mean(pos), "vel_max": max(vel), "vel_mean": mean(vel), "n": len(pos)}


def impulse_stop(tr, hit, span=60):
	"""The first tick after the hit whose velocity is exactly zero (CPHSimpleCharacter::PhDataUpdate ends the blast impulse)."""
	if not tr or not tr.exists:
		return None
	return next((t for t in range(hit + 1, hit + span) if t in tr.rows and all(v == 0.0 for v in tr.rows[t]["vel"])), None)


def jump_stats(tr, hit, span=150):
	"""Peak vertical speed, rise and the apex (tick, place) after the hit."""
	if not tr or not tr.exists or (hit - 1) not in tr.rows:
		return None
	ts = [t for t in range(hit - 1, hit + span) if t in tr.rows]
	vy = max(tr.rows[t]["vel"][1] for t in ts)
	y0 = tr.rows[hit - 1]["pos"][1]
	ap = max(ts, key=lambda t: tr.rows[t]["pos"][1])
	land = next((t for t in ts if t > ap and tr.rows[t]["air"] == 0), None)
	return {"vy": vy, "rise": tr.rows[ap]["pos"][1] - y0, "apex": ap, "apex_pos": tr.rows[ap]["pos"], "land": land}


def place_table(R, label, pred, live, hit, ticks):
	"""The predicted and live place per tick (the user weighs the coordinates most)."""
	rows = []
	for t in ticks:
		a, b = pred.rows.get(t), live.rows.get(t)
		if not a or not b:
			continue
		rows.append((t, a["pos"], b["pos"], dist(a["pos"], b["pos"]), a["vel"], b["vel"], dist(a["vel"], b["vel"])))
		R.note("%s tick %d pred %s live %s |dpos| %.4f vel pred %s live %s |dvel| %.4f" % ((label, t, fmt3(a["pos"]), fmt3(b["pos"]),
			dist(a["pos"], b["pos"]), fmt3(a["vel"]), fmt3(b["vel"]), dist(a["vel"], b["vel"]))))
	return rows


def lives_of(secs, v, paces=("pass", "real", "fast")):
	return [(n, s_) for n, s_ in sorted(secs.items()) if not n.startswith("_") and n.startswith(v + "_")
		and any(n == "%s_%s%s" % (v, p, n[len(v) + 1 + len(p):]) and n[len(v) + 1:].startswith(p) and n[len(v) + 1 + len(p):].isdigit()
			for p in paces)]


def cached_game(R, label, variants, overrides=None, save=PRI_SAVE, times=None, extra=None, save_dir=None):
	cache = R.__dict__.setdefault("cache", {})
	if label not in cache:
		cache[label] = R.game(label, variants, overrides, save, times=times, extra=extra, save_dir=save_dir)
		take_place_check(R, label, cache[label])
	return cache[label]


def frozen_takes(sec):
	"""The prediction's 'grenade fake take' lines by (tick, item): the last of each (a loaded variant predicts from a checkpoint
	first and from tick 0 after its reset)."""
	out = {}
	for l in sec.lines:
		m = TAKE_LOG.match(l)
		if m:
			g = m.groups()
			out[(int(g[0]), g[1])] = {"tick": int(g[0]), "item": g[1], "pos": g[2], "speed": float(g[3]), "place": g[5], "item_sched": g[6],
				"moved": g[7], "cand": g[8], "clock": g[9]}
	return [out[k] for k in sorted(out)]


def xf_class(v):
	"""A 'nade item' line's xf= as E1's three classes: '-' (never drawn), '1' (drawn on the update's tick or the one before),
	'>1' (the last draw is two or more ticks old: ticks without a rendered frame)."""
	if v in (None, "", "-"):
		return "-"
	try:
		return "1" if int(v) <= 1 else ">1"
	except ValueError:
		return v


def older_origin(sec, t, pos):
	"""k of 1..4 when a live take on path tick t lies at the live trace's actor place of record t - k (pos as printed, 4 decimals),
	else None: the real pace ran tick t - k without a rendered frame, so the item still held the place UpdateCL gave it then (section
	4's real-pace limit). The evidence is at the take: a run's item lines with xf above 1 elsewhere (ticks without a rendered frame;
	f= less g= cannot show them, every tick of a Ticks batch steps Device.dwFrame and the batch renders once after it) say nothing
	about this take."""
	if not (sec.trace and sec.trace.rows):
		return None
	for k in range(1, 5):
		p = sec.trace.pos(t - k)
		if p and " ".join("%.4f" % x for x in p) == pos:
			return k
	return None


def older_origin_text(k):
	return "at an older origin (tick -%d): the real pace ran that tick without a rendered frame" % k


def take_place_check(R, label, secs):
	"""Design 2026-12-11-tas-cnpp-pipe-climb (A6, section 6): the take's place on every script of a game whose prediction and live
	runs print take lines. A frozen place=origin take must be at live's own actor= place and equal to the frozen place as printed; a
	frozen place=hand take with clock=1 must not be at live's actor= place and must lie within kNadeHandMargin plus two ticks of the
	actor's speed of the frozen place (E2 of cnpp_climb.py; the distance at the pass pace only: primain4's real and fast runs
	also take in the hand 1.4681 m from it, a hand place no pass run showed). Judged on the pass-pace runs and on the real-pace and
	Verify runs that have a live trace and whose take does not lie at an older origin (older_origin: the actor's trace place of
	one of the 4 ticks before the take; that tick ran without a rendered frame, section 4's real-pace limit; such a take is listed
	as 'at an older origin (tick -k)'). Replayed over the close-out run folders: t3/pn 72 of 78 real-pace takes judged (6 at an
	older origin, k=1), pt/pn 41 of 42, fix3/pn 16 of 17, primain6's real0 judged and its Verify run at an older origin (tick -1).
	Fast runs and hand_alt takes are listed. Each check prints how many live runs it judged. Every origin and hand_alt take is
	noted with its fuse flag and the explosion ticks (TAKE lines of the summary)."""
	for n, fz in sorted(secs.items()):
		if n.startswith("_") or not n.endswith("_pred"):
			continue
		v = n[:-5]
		takes = [t for t in frozen_takes(fz) if t["place"]]
		lives = lives_of(secs, v, ("pass", "real", "fast", "verify"))
		if not takes or not lives:
			continue
		fl = fuse_logs(fz)
		ex_f = explode_ticks(fz, "fz")
		for i, ft in enumerate(takes):
			parts, ok, nj = [], True, 0
			for ln, s_ in lives:
				pace = ln[len(v) + 1:].rstrip("0123456789")
				lt = [(t, e) for t, s2, e in nade_lines(s_, "lv") if s2 == "take" and e.f.get("item") == ft["item"]]
				if not lt:
					parts.append("%s no take" % ln)
					ok = False if pace == "pass" else ok
					continue
				t, e = lt[0]
				pos, actor = " ".join(e.f.get("pos", "").split()[:3]), " ".join(e.f.get("actor", "").split()[:3])
				at_origin = pos == actor
				ex_l = explode_ticks(s_, "lv")
				older = older_origin(s_, t, pos) if pace in ("real", "verify") else None
				judged = pace == "pass" or (pace in ("real", "verify") and bool(s_.trace and s_.trace.rows) and older is None)
				lv_p, fz_p = [float(x) for x in pos.split()], [float(x) for x in ft["pos"].split()]
				d = dist(lv_p, fz_p) if len(lv_p) == 3 and len(fz_p) == 3 else None
				limit = HAND_MARGIN + 2 * ft["speed"] * 0.01
				if ft["place"] == "origin":
					good = t == ft["tick"] and at_origin and pos == ft["pos"]
				elif ft["place"] == "hand" and ft["clock"] == "1":
					good = t == ft["tick"] and not at_origin and (pace != "pass" or (d is not None and d <= limit))
				else:
					good, judged = True, False
				if judged:
					ok, nj = ok and good, nj + 1
				where = older_origin_text(older) if older else "at its origin" if at_origin else "in the hand"
				parts.append("%s tick %d %s %.4f m from the frozen place (limit %.4f)%s explode %s" % (ln, t, where,
					d if d is not None else -1, limit, "" if judged else " (not judged%s)" % ("; no live trace" if pace in ("real", "verify") and not (s_.trace and s_.trace.rows) else ""), ex_l[i] if i < len(ex_l) else None))
			fls = [f for k, f in sorted(dict((f[2], f) for f in fl).items())]
			edge = fls[i][3] if i < len(fls) else None
			text = "take place %s %s: frozen tick %d item %s place=%s item_sched=%s moved=%s cand=%s clock=%s pos %s; fuse flag %s, explode %s; %d judged of %d live runs; live: %s" % (
				label, v, ft["tick"], ft["item"], ft["place"], ft["item_sched"], ft["moved"], ft["cand"], ft["clock"], ft["pos"], edge,
				ex_f[i] if i < len(ex_f) else None, nj, len(lives), "; ".join(parts))
			if ft["place"] in ("origin", "hand_alt"):
				R.note("TAKE " + text)
			R.check(ok, text)


# ------------------------------------------------------------------------------------------------------------ games
def route_variants():
	reps = int(os.environ.get("PRINADE_ROUTE_REPS", "3"))
	runs = ["pass"] * reps + ["real"] * reps + ["fast"] * reps
	g1n = timeline([(0, "nade"), (0, "pitch(85)"), (60, "+fire"), (62, "-fire"), (360, "type")], 700)
	return [{"name": "b0", "text": b_text("b0"), "runs": runs},
		{"name": "b1", "text": b_text("b1"), "runs": runs, "fresh": True},
		{"name": "b2", "text": b_text("b2"), "runs": runs, "fresh": True},
		{"name": "g1n", "text": pri(g1n), "runs": ["pass"], "fresh": True}]


def route_game(R):
	times = R.__dict__.setdefault("times", {})
	return cached_game(R, "route", route_variants(), times=times)


def fuse_variants():
	runs = ["pass", "pass", "real", "real"]
	def fire(wait, f1=False):
		ev = [(0, "nade"), (0, "pitch(85)")]
		if f1:
			ev.append((150, "type"))
			press = 150 + wait
		else:
			press = wait
		return timeline(ev + [(press, "+fire"), (press + 2, "-fire")], press + 560)
	return [{"name": "c1s", "text": c_script([], end=830), "runs": runs},
		{"name": "c5w", "text": c_script(C_WALK, end=830), "runs": runs, "fresh": True},
		{"name": "dn60", "text": pri(fire(60)), "runs": runs, "fresh": True},
		{"name": "dn80", "text": pri(fire(80)), "runs": runs, "fresh": True},
		{"name": "dn100", "text": pri(fire(100)), "runs": runs, "fresh": True},
		{"name": "dt40", "text": pri(fire(40, True)), "runs": runs, "fresh": True},
		{"name": "dt60", "text": pri(fire(60, True)), "runs": runs, "fresh": True},
		{"name": "dt80", "text": pri(fire(80, True)), "runs": runs, "fresh": True}]


ADVANCE = "tas_editor_advance tick %d\n@wait_frames 3\n@wait editor edit\n@wait_ms 1000\n@wait editor edit\n"
HOLD_TEXT_EVENTS = [(0, "nade"), (0, "pitch(85)"), (150, "+zoom"), (350, "-zoom")]
# Fixer round 3: walk away from the start, stop, then the same hold (the real fake stays at the stale place, about 1.3 m
# from the start: its cadence differs from the hand place's, so the adopted fuse is flagged although the actor stands).
HOLDFAR_TEXT_EVENTS = [(0, "nade"), (0, "pitch(85)"), (10, "+forward"), (80, "-forward"), (220, "+zoom"), (420, "-zoom")]


def fuse_check(R, step, v, fz, lives, moving):
	"""G3/G3b: the predicted explosion tick against every live one; moving wind-ups may carry the fuse flag with live inside."""
	fl = fuse_logs(fz)
	if not fl:
		return R.check(False, "%s %s: no frozen 'grenade fuse' line" % (step, v))
	ok_all, parts = True, []
	for i, (tick, serial, throw, edge, lo, hi) in enumerate(fl):
		live_ticks = []
		for n, s_ in lives:
			ex = explode_ticks(s_, "lv")
			live_ticks.append((n, ex[i] if i < len(ex) else None))
		if edge:
			inside = all(t is not None and lo <= t <= hi for n, t in live_ticks)
			ok = inside and moving
			why = "fuse flag, window %d..%d, predicted %d" % (lo, hi, tick)
		else:
			ok = all(t == tick for n, t in live_ticks)
			why = "no fuse flag, predicted %d" % tick
		ok_all = ok_all and ok
		parts.append("throw %d (%s): %s; live %s" % (throw, "moving" if moving else "standing", why,
			", ".join("%s=%s" % (n, t) for n, t in live_ticks)))
	return R.check(ok_all and lives, "%s %s: %s" % (step, v, "; ".join(parts)))


def step_g1(R):
	secs = route_game(R)
	fz, lv = secs.get("b0_pred"), secs.get("b0_pass0")
	if not fz or not lv:
		return R.check(False, "G1: route sections missing")
	bad = [n for n in fz.notices if n[0] == 4057 and n[1] & NOTICE_ITEM_NOT_RUN]
	types = glog_of(fz, "type")
	R.note("G1 frozen type lines: %s" % types)
	pf, pl = place_lines(fz, "fz"), place_lines(lv, "lv")
	R.note("G1 place lines frozen %s" % pf[:12])
	R.note("G1 place lines live   %s" % pl[:12])
	seen, wrong = cond_compare(fz, lv, ("items", "weight", "invhash", "bag"), 0, 6000)
	R.check(not bad and types and types[0][0] == 4057 and pf == pl and not wrong and seen > 4000,
		"G1 type on primain4: no bit 16 at 4057 (%s), frozen type line %s, place lines equal (%d vs %d), cond items/weight/invhash/bag "
		"equal on %d ticks (%s)" % (bad or "none", types[:1], len(pf), len(pl), seen, wrong[:3] or "none"))
	g, gl = secs.get("g1n_pred"), secs.get("g1n_pass0")
	if g and gl:
		t2 = glog_of(g, "type")
		ns = [n for n in g.notices if 355 <= n[0] <= 365]
		pg = [p for p in place_lines(g, "fz") if 355 <= p[0] <= 370]
		pgl = [p for p in place_lines(gl, "lv") if 355 <= p[0] <= 370]
		R.check(not t2 and not ns and not pg and not pgl, "G1 type with no other section (F1 in hand, the RGD5 thrown): frozen type "
			"lines %s, notices %s, place lines frozen %s live %s" % (t2 or "none", ns or "none", pg or "none", pgl or "none"))


def step_g2(R):
	secs = route_game(R)
	for v in ("b1", "b2"):
		fz = secs.get(v + "_pred")
		if not fz:
			R.check(False, "G2 %s: no prediction" % v)
			continue
		pf = [p for p in fz.projectiles if p["kind"] == "grenade"]
		worst, parts, ok = 0.0, [], bool(pf)
		for n, s_ in lives_of(secs, v):
			# the live run's grenade (primain4 throws a bolt first: its track is number 0)
			gi = [i for i, p in enumerate(s_.projectiles) if p["kind"] == "grenade"]
			pl = s_.projectiles[gi[0]] if gi else None
			same = bool(pf and pl) and all(pf[0][k] == pl[k] for k in ("section", "index", "pos", "vel", "force"))
			tr = s_.tracks.get(gi[0], []) if gi else []
			# every tick before the earlier of the two explosion samples (the Ended sample repeats the last flight point; a live
			# explosion on another tick of the fuse window stops one track while the other still rolls)
			stop = min(pf[0]["end_index"], pl["end_index"]) - pf[0]["index"] if (pf and pl) else 0
			devs = [dist([hexf(x) for x in pos], [hexf(x) for x in pred]) for k, pos, pred in tr if 1 <= k < stop and pred]
			withp = [x for x in tr if x[2]]
			last = withp[-1] if withp else None
			rest_eq = bool(last and pl and pl["end_index"] == pf[0]["end_index"] and tuple(last[1]) == tuple(last[2]))
			m = max(devs) if devs else None
			worst = max(worst, m or 0.0)
			ok = ok and same and devs and m <= 0.001
			parts.append("%s: record %s, %d points before the explosion max %.6f m, explosion live %s pred %s, rest point %s (live %s pred %s)" % (
				n, "bit-identical" if same else "DIFFERS", len(devs), m if m is not None else -1, pl and pl["end_index"], pf[0]["end_index"] if pf else None,
				"bit-equal" if rest_eq else "not compared (other explosion tick)" if (pl and pl["end_index"] != pf[0]["end_index"]) else "differs",
				last and " ".join(last[1]), last and " ".join(last[2])))
		R.check(ok, "G2 %s flight (largest %.6f m): %s" % (v, worst, "; ".join(parts)))


def step_g3(R):
	"""G3, wind-ups standing still (the fuse game)."""
	fuse = cached_game(R, "fuse", fuse_variants())
	for v in ("c1s", "c5w", "dn60", "dn80", "dn100", "dt40", "dt60", "dt80"):
		fz = fuse.get(v + "_pred")
		if fz:
			fuse_check(R, "G3", v, fz, lives_of(fuse, v), False)


def step_g3m(R):
	"""G3, wind-ups while moving (the route game: primain4's strafe-jump throws)."""
	secs = route_game(R)
	for v in ("b0", "b1", "b2"):
		fz = secs.get(v + "_pred")
		if fz:
			fuse_check(R, "G3", v, fz, lives_of(secs, v), True)


def step_g3b(R):
	hold = pri(timeline(HOLD_TEXT_EVENTS, 900))
	secs = cached_game(R, "adopt", [
		{"name": "hold", "text": hold, "runs": ["pass", "pass", "real", "real"], "after": [("adv", ADVANCE % 300)]},
		{"name": "holdfar", "text": pri(timeline(HOLDFAR_TEXT_EVENTS, 970)), "runs": ["pass", "pass", "real", "real"], "fresh": True,
			"after": [("adv", ADVANCE % 370)]},
		{"name": "b0", "text": b_text("b0"), "runs": [] if "route" in R.__dict__.get("cache", {}) else ["pass", "real", "fast"],
			"fresh": True, "after": [("adv", ADVANCE % 4400)]}])
	h = secs.get("hold_adv")
	if h:
		ad = [l for l in h.lines if "grenade fake adopted" in l]
		R.note("G3b hold: %s" % ad)
		fuse_check(R, "G3b", "hold (advance into a standing zoom hold)", h, lives_of(secs, "hold"), False)
		R.check(ad and "uncertain=0" in ad[0], "G3b hold: adopted %s" % (ad[:1] or "none"))
	hf = secs.get("holdfar_adv")
	if hf:
		ad = [l for l in hf.lines if "grenade fake adopted" in l]
		R.note("G3b holdfar: %s" % ad)
		fl = fuse_logs(hf)
		R.check(ad and "uncertain=1" in ad[0] and fl and fl[0][3], "G3b holdfar (walk, stop, hold; the real fake's cadence differs from "
			"the hand's): adopted %s, fuse %s" % (ad[:1] or "none", fl[:1]))
		fuse_check(R, "G3b", "holdfar (advance into a standing hold away from the start)", hf, lives_of(secs, "holdfar"), True)
	b = secs.get("b0_adv")
	if b:
		ad = [l for l in b.lines if "grenade fake adopted" in l]
		R.note("G3b b0: %s" % ad)
		lives = lives_of(secs, "b0") or lives_of(R.cache.get("route", {}), "b0")
		fl = fuse_logs(b)
		R.check(ad and "uncertain=1" in ad[0] and fl and fl[0][3], "G3b b0 advance into the zoom hold: adopted %s, fuse %s" % (ad[:1] or "none", fl[:1]))
		fuse_check(R, "G3b", "b0 (advance tick 4400)", b, lives, True)


def step_g4(R):
	secs = route_game(R)
	fz = secs.get("b0_pred")
	if not fz:
		return R.check(False, "G4: no prediction")
	R.check(fz.path and fz.path[3] == "end", "G4 primain4 predicts to the end: %s" % (fz.path and fz.path[:5],))
	throw = [n for n in fz.notices if n[1] & NOTICE_BLAST and "thrown" in n[3]]
	boom = [n for n in fz.notices if n[1] & NOTICE_BLAST and "explodes" in n[3]]
	R.note("G4 marks: %s %s" % (throw, boom))
	win = re.search(r"between tick (\d+) and (\d+)", boom[0][3]) if boom else None
	lives = lives_of(secs, "b0")
	live_ticks = [(n, explode_ticks(s_, "lv")) for n, s_ in lives]
	inside = win and all(t and int(win.group(1)) <= t[0] <= int(win.group(2)) for n, t in live_ticks)
	R.check(throw and boom and ("about tick" in boom[0][3]) == bool(win) and (inside or (not win and all(t and t[0] == boom[0][0]
		for n, t in live_ticks))), "G4 throw and boom marks %s / %s; live explosion ticks %s" % (throw[:1], boom[:1], live_ticks))
	unv = grenade_unvouching(fz)
	R.check(not unv, "G4 no unvouching grenade notice (%s)" % (unv or "none"))
	thr = [p["index"] for p in fz.projectiles if p["kind"] == "grenade"]
	for n, s_ in lives:
		seen, wrong = cond_compare(fz, s_, ("items", "weight", "invhash", "bag"), thr[0] if thr else 0, 6000)
		R.check(seen > 300 and not wrong, "G4 %s: items/weight/invhash/bag after the throw equal on %d ticks (%s)" % (n, seen, wrong[:3] or "none"))
		pf = [p for p in place_lines(fz, "fz") if thr and p[0] >= thr[0]]
		pl = [p for p in place_lines(s_, "lv") if thr and p[0] >= thr[0]]
		R.check(pf == pl, "G4 %s: place lines after the throw %s vs live %s" % (n, pf, pl))
		if s_.verify:
			ok = s_.verify[0] == "VERIFIED" or int(s_.verify[1]) >= 4977
			R.check(ok, "G4 %s Verify agrees through the detonation: %s" % (n, s_.verify[:2]))
	t = R.__dict__.get("times", {})
	b, e = t.get("[tas_test] prinade sec b0_pred begin"), t.get("[tas_test] prinade sec b0_pred end")
	if b and e:
		R.note("G4 primain4 prediction (switch 1, fresh cache): about %.1f s from the open to the dumps" % (e - b))


def blast_variants():
	runs = ["real", "real", "real"]
	return [{"name": "c1b", "text": c_script([], end=900), "runs": runs},
		{"name": "c1c", "text": c_script([(440, "+crouch"), (700, "-crouch")], end=900), "runs": runs, "fresh": True}]


def blast_check(R, step, v, secs, pos_tol=None, vel_tol=None, span=60):
	fz = secs.get(v + "_pred")
	if not fz:
		return R.check(False, "%s %s: no prediction" % (step, v))
	hb = hit_bands(fz)
	ht = [h[0] for h in hb]
	lives = lives_of(secs, v)
	parts, ok = [], bool(hb)
	for n, s_ in lives:
		lh = nade_hit(s_, "lv")
		lt = [x[0] for x in lh]
		same = lt[:1] == ht[:1]
		in_band = bool(lh and hb) and hb[0][2] - 1e-6 <= lh[0][2] <= hb[0][3] + 1e-6
		# fixer round 3: the place on the same tick over the whole span; the velocity by the N18 rule (the best of ticks i-1, i,
		# i+1) up to the earlier first landing: the landings fall 1 to 3 ticks apart (live against live too), and the velocity
		# around them then differs by the landing's stop (up to 3.9 m/s); the landing ticks are reported
		lp = (jump_stats(fz.trace, ht[0]) or {}).get("land") if ht else None
		ll = (jump_stats(s_.trace, lt[0]) or {}).get("land") if lt else None
		vend = min([x for x in (lp, ll) if x] or [ht[0] + span + 1 if ht else 0]) - 1
		d = trace_dev(fz.trace, s_.trace, ht[0], ht[0] + span) if (ht and fz.trace and s_.trace) else None
		d1 = trace_dev(fz.trace, s_.trace, ht[0], min(vend, ht[0] + span), 1) if (ht and fz.trace and s_.trace) else None
		tol = True
		if pos_tol is not None:
			tol = bool(d and d1) and d["pos_max"] <= pos_tol and d1["vel_max"] <= vel_tol
		ok = ok and same and in_band and tol
		parts.append("%s: hit %s, health %s %s band, over %d ticks pos max %.4f, vel max %.4f to tick %d (best of i-1..i+1; same tick "
			"over the span %.4f), first landing pred %s live %s" % (n, lt[:1], lh[0][2] if lh else None, "in" if in_band else "OUTSIDE", span,
			d["pos_max"] if d else -1, d1["vel_max"] if d1 else -1, vend, d["vel_max"] if d else -1, lp, ll))
	mark = notices_at(fz, ht[0], NOTICE_BLAST_HIT) if ht else []
	b25 = [n for n in fz.notices if ht and n[0] == ht[0] and n[1] & NOTICE_NOT_PREDICTED]
	R.check(ok and lives and mark and not b25, "%s %s: predicted hit %s band %s; bit 31 %s; bit 25 at the hit %s; %s" % (step, v, ht[:1],
		hb[0][1:4] if hb else None, mark[:1], b25 or "none", "; ".join(parts)))


def step_g5(R):
	secs = cached_game(R, "blast", blast_variants())
	blast_check(R, "G5", "c1b", secs, 0.10, 0.5)
	blast_check(R, "G5", "c1c", secs, 0.10, 0.5)


def jump_variants():
	def c9(jump):
		return c_script(C_WALK + [(jump, "jump")], end=900)
	f1_head = [(0, "nade"), (0, "pitch(85)"), (60, "type"), (150, "+zoom"), (152, "-zoom")]
	vs = [{"name": "c9", "text": c9(521), "runs": ["real", "real", "real"]},
		{"name": "c8", "text": c9(520), "runs": ["real", "real", "real"], "fresh": True},
		{"name": "c10", "text": c9(522), "runs": ["real", "real", "real"], "fresh": True}]
	walk, jump = F1_WALK, F1_JUMP_TICK
	vs.append({"name": "f1j", "text": c_script(walk + [(jump, "jump")], end=900, head=f1_head), "runs": ["real", "real", "real"], "fresh": True})
	return vs


def step_g6(R):
	secs = cached_game(R, "jump", jump_variants())
	frag, runs = 0, 0
	for v, ref in (("c9", None), ("f1j", None), ("c8", 7.1), ("c10", 4.9)):
		fz = secs.get(v + "_pred")
		lives = lives_of(secs, v)
		if not fz or not lives:
			R.check(False, "G6 %s: sections missing" % v)
			continue
		ht = [h[0] for h in hit_bands(fz)]
		js_p = jump_stats(fz.trace, ht[0]) if ht else None
		lj = []
		for n, s_ in lives:
			runs += 1
			frag += len([e for t, s2, e in nade_lines(s_, "lv") if s2 == "hitline" and "grenade fragment" in e.body])
			lt = hit_ticks(s_, "lv")
			lj.append((n, lt, jump_stats(s_.trace, lt[0]) if lt else None))
		same = all(x[1][:1] == ht[:1] for x in lj)
		ok_tick = same and ht
		if ref is None:
			mvy = mean([x[2]["vy"] for x in lj if x[2]])
			mrise = mean([x[2]["rise"] for x in lj if x[2]])
			apx = [dist(js_p["apex_pos"], x[2]["apex_pos"]) for x in lj if x[2]] if js_p else []
			ok = ok_tick and js_p and abs(js_p["vy"] - mvy) <= 0.15 and abs(js_p["rise"] - mrise) <= 0.05 and max(apx) <= 0.25
			mark = notices_at(fz, ht[0], NOTICE_BLAST_HIT) if ht else []
			b25 = [n for n in fz.notices if ht and n[0] == ht[0] and n[1] & NOTICE_NOT_PREDICTED]
			R.check(ok and mark and not b25, "G6 %s: hit %s live %s; peak vy pred %.3f live mean %.3f; rise pred %.3f live mean %.3f; apex "
				"distance %s; bit 31 %s; bit 25 at the hit %s" % (v, ht[:1], [x[1][:1] for x in lj], js_p["vy"] if js_p else -1, mvy or -1,
				js_p["rise"] if js_p else -1, mrise or -1, ["%.3f" % a for a in apx], bool(mark), b25 or "none"))
			for n, s_ in lives:
				if ht and fz.trace and s_.trace:
					land = (js_p or {}).get("land") or ht[0] + 70
					rows = place_table(R, "G6 %s %s" % (v, n), fz.trace, s_.trace, ht[0], range(ht[0] - 1, land + 3))
					if rows:
						R.note("G6 %s %s place through launch, apex and landing (ticks %d..%d): max %.4f mean %.4f m; vel max %.4f mean %.4f m/s" % (
							v, n, rows[0][0], rows[-1][0], max(r[3] for r in rows), mean([r[3] for r in rows]), max(r[6] for r in rows),
							mean([r[6] for r in rows])))
		else:
			lvy = mean([x[2]["vy"] for x in lj if x[2]])
			R.check(ok_tick and js_p and abs(js_p["vy"] - lvy) <= 0.3, "G6 %s weak launch: peak vy pred %.3f live %.3f (S4 %.1f)" % (
				v, js_p["vy"] if js_p else -1, lvy or -1, ref))
	R.note("G6 own-fragment hits over %d live nade-jump runs: %d" % (runs, frag))
	R.__dict__["frag_runs"] = R.__dict__.get("frag_runs", 0) + runs
	R.__dict__["frag_hits"] = R.__dict__.get("frag_hits", 0) + frag


def explode_line(sec, w):
	"""(tick, before, after, size, n) of the first nade explode line."""
	for t, s_, e in nade_lines(sec, w):
		if s_ == "explode":
			pv = e.f.get("pos", "").split("->")
			try:
				return (t, [float(x) for x in pv[0].split()[:3]], [float(x) for x in pv[1].split()[:3]], float(e.f.get("size", "nan")),
					e.f.get("n"))
			except (ValueError, IndexError):
				return None
	return None


# The actor walks onto the resting RGD5 (+forward 470..520 with +moveright 470..485, probe game probe5): at the explosion (520) the
# grenade lies 0.22 m ahead of the actor's centre, 0.07 m right, at its soles; the explosion box lifts the actor 0.33 m.
UNDER = [(470, "+forward"), (520, "-forward"), (470, "+moveright"), (485, "-moveright")]


def under_variants():
	cross = os.environ.get("PRINADE_SEEK_EXPLODE", "")
	return [{"name": "u0", "text": c_script(UNDER, end=900), "runs": ["pass", "real"], "pre": "tas_ignore_item_collision 0\n"},
		{"name": "u1", "text": c_script(UNDER, end=901), "runs": ["pass", "real"], "pre": "tas_ignore_item_collision 1\n", "fresh": True,
			"after": [("seek", "tas_editor_seek 515\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n@wait_frames 3\n@wait editor edit\n")]},
		{"name": "u0b", "text": c_script(UNDER, end=902), "runs": [], "pre": "tas_ignore_item_collision 0\n", "fresh": True}]


def step_g6b(R):
	secs = cached_game(R, "under", under_variants())
	for v in ("u0", "u1"):
		fz = secs.get(v + "_pred")
		if not fz:
			R.check(False, "G6b %s: no prediction" % v)
			continue
		ef, bf = explode_line(fz, "fz"), blast_actor(fz, "fz")
		for n, s_ in lives_of(secs, v):
			el, bl = explode_line(s_, "lv"), blast_actor(s_, "lv")
			if not (ef and el and bf and bl):
				R.check(False, "G6b %s %s: explode/blast lines frozen %s/%s live %s/%s" % (v, n, bool(ef), bool(bf), bool(el), bool(bl)))
				continue
			d_before, d_after = dist(ef[1], el[1]), dist(ef[2], el[2])
			dl = dist(bf["local"], bl["local"])
			t = ef[0]
			pp = fz.trace.pos(t) if fz.trace else None
			lp = s_.trace.pos(t) if s_.trace else None
			# live's inside= is the real box's containment, the frozen one the stand-in's inner box (0.03 m inside every live box):
			# a centre between the boxes reads 0 frozen (class edge, letter b) where live reads 1; the effect is then 1 both ways
			# when the mean box holds it, which is what the inside flag decides.
			same_inside = bf["inside"] == bl["inside"] or (bl["inside"] == "1" and bf["effect"] == 1.0 and bl["effect"] == 1.0)
			R.check(el[0] == ef[0] and d_after <= 0.01 and abs(ef[3] - el[3]) < 1e-4 and dl <= 0.01 and same_inside,
				"G6b %s %s: explode tick %d/%d pos %s -> %s size %.4f (frozen) vs %s -> %s size %.4f (live): |d| %.4f / %.4f; local %s vs %s "
				"(|d| %.4f) inside %s/%s effect %s/%s; path sample at the explosion pred %s live %s (|d| %s)" % (v, n, ef[0], el[0], fmt3(ef[1]),
				fmt3(ef[2]), ef[3], fmt3(el[1]), fmt3(el[2]), el[3], d_before, d_after, fmt3(bf["local"]), fmt3(bl["local"]), dl, bf["inside"],
				bl["inside"], bf["effect"], bl["effect"], fmt3(pp), fmt3(lp), "%.5f" % dist(pp, lp) if pp and lp else "-"))
			if s_.verify:
				R.note("G6b %s %s verify: %s" % (v, n, s_.verify))
	sk = secs.get("u1_seek")
	if sk and secs.get("u1_pred"):
		R.check(sk.hash == secs["u1_pred"].hash, "G7 seek across the explosion in the G6b geometry: hash %s vs %s" % (sk.hash, secs["u1_pred"].hash))


SEEKS_B0 = (4000, 4100, 4500, 4700, None, None, 5300)


def seek_cmd(t):
	return "tas_editor_seek %d\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n@wait_frames 3\n@wait editor edit\n" % t


SELFTEST = "tas_editor_selftest quick|@wait_frames 3|@wait editor edit|@wait_ms 2000|@wait editor edit|"
LOAD_TEXT = "tas_editor_load_text %s|@wait_frames 3|@wait editor edit|@wait_ms 1000|@wait editor edit|"


def lines_of(text):
	return text.replace("|", chr(10))


def seek_games():
	"""Three sessions, each with its checkpoints fresh (a checkpoint mismatch turns them off for the rest of a session): c9's seeks,
	c9's self-test alone, primain4's seeks with an edit before the throw and its putback."""
	c9 = c_script(C_WALK + [(521, "jump")], end=1300)
	b0 = b_text("b0")
	edit = b0.replace("yaw(15.99); nade", "yaw(15.98); nade", 1)
	after_c9 = [("s%d" % t, seek_cmd(t)) for t in (250, 300, 400, 519, 520, 521, 553, 1100)]
	after_c9.append(("chk", lines_of("tas_editor_checkpoints|@flush|")))
	after_b0 = [("s%d" % t, seek_cmd(t)) for t in (4000, 4100, 4400, 4700, 4834, 4840, 5200)]
	after_b0 += [("edit", lines_of(LOAD_TEXT % "prinade_seekb0_edit.ltx")), ("back", lines_of(LOAD_TEXT % "prinade_seekb0_0.ltx")),
		("chk", lines_of("tas_editor_checkpoints|@flush|"))]
	return [("seekc9", [{"name": "k9", "text": c9, "runs": [], "after": after_c9}], {}),
		("selfc9", [{"name": "k9", "text": c9, "runs": [], "after": [("self", lines_of(SELFTEST))]}], {}),
		("seekb0", [{"name": "kb0", "text": b0, "runs": [], "after": after_b0}], {"prinade_seekb0_edit.ltx": edit})]


def step_g7(R):
	for label, variants, extra in seek_games():
		secs = cached_game(R, label, variants, extra=extra)
		v = variants[0]["name"]
		base = secs.get(v + "_pred")
		if not base:
			R.check(False, "G7 %s: no prediction" % label)
			continue
		hs = [(n, s_.hash) for n, s_ in sorted(secs.items()) if not n.startswith("_") and n != v + "_pred" and s_.hash]
		wrong = [x for x in hs if x[1] != base.hash and not x[0].endswith("_edit")]
		ed = [x for x in hs if x[0].endswith("_edit")]
		lines = [l for n, s_ in sorted(secs.items()) if not n.startswith("_") for l in s_.lines]
		mism = [l for l in lines if l.startswith("[tas_editor] checkpoint mismatch")]
		reb = [l for l in lines if "epoch rule: reboot" in l]
		rest = [l for l in lines if l.startswith("[tas_editor] checkpoint restored")]
		R.note("G7 %s restores: %s; epoch reboots: %s" % (label, [l[13:] for l in rest], [l[13:90] for l in reb]))
		if len(hs) > 1:
			R.check(not wrong and not mism, "G7 %s: hashes %s keep %s (%s); edit %s; checkpoint mismatches %s; epoch reboots %d" % (label,
				" ".join("%s=%s" % (n[len(v) + 1:], x) for n, x in hs), base.hash, wrong or "all equal", ed, mism[:3] or "none", len(reb)))
		st = [l for l in lines if l.startswith("[tas_editor] selftest E")]
		for l in st:
			R.note("G7 %s %s" % (label, l))
		if st:
			# E1 fails on the Pripyat fixtures with every switch (pri_electra Z2); E4 compares a fast live run exactly, which a blast's
			# approximate launch always ends at the hit (the Verify tolerance of T7 is not the self-test's)
			known = lambda l: l.startswith("[tas_editor] selftest E1") or (l.startswith("[tas_editor] selftest E4") and "blast's launch is approximate" in l)
			fails = [l for l in st if " FAIL" in l and not known(l)]
			R.check(not fails, "G7 %s self-test (E1 and E4 after the blast known): %s" % (label, fails or "pass"))


def off_variants():
	return [{"name": "o0", "text": b_text("b0"), "runs": []},
		{"name": "o1", "text": b_text("b1"), "runs": [], "fresh": True},
		{"name": "o2", "text": b_text("b2"), "runs": [], "fresh": True}]


def step_g8(R):
	times = R.__dict__.setdefault("times0", {})
	secs = cached_game(R, "off", off_variants(), overrides={"tas_editor_predict_grenades": "0"}, times=times)
	o0, o1, o2 = secs.get("o0_pred"), secs.get("o1_pred"), secs.get("o2_pred")
	if o0:
		n16 = [n for n in o0.notices if n[0] == 4057 and n[1] & NOTICE_ITEM_NOT_RUN]
		R.check(n16 and o0.path and o0.path[3] == "item" and o0.path[4] == "4597", "G8 switch 0 primain4: notice %s, path %s" % (n16[:1], o0.path and o0.path[:6]))
	if o1 and o2:
		R.check(o1.path and o2.path and o1.path[1] == o2.path[1] == "241AAFC8", "G8 switch 0 b1/b2 path hashes %s %s (want 241AAFC8)" % (
			o1.path and o1.path[1], o2.path and o2.path[1]))
	b, e = times.get("[tas_test] prinade sec o0_pred begin"), times.get("[tas_test] prinade sec o0_pred end")
	if b and e:
		R.note("G8 primain4 prediction (switch 0, fresh cache): about %.1f s from the open to the dumps" % (e - b))


def step_g9(R):
	main = timeline([(0, "nade"), (0, "pitch(85)"), (60, "+fire"), (62, "-fire"), (480, "+fire"), (482, "-fire")], 1200)
	var = timeline([(0, "nade"), (0, "pitch(85)"), (60, "+fire"), (62, "-fire"), (300, "+fire"), (302, "-fire")], 1100)
	secs = cached_game(R, "two", [{"name": "two", "text": pri(main), "runs": ["pass", "real"]},
		{"name": "twov", "text": pri(var), "runs": ["pass"], "fresh": True}])
	fz = secs.get("two_pred")
	if fz:
		fl = fuse_logs(fz)
		used = glog_of(fz, "used")
		objs = [n for n in fz.notices if n[1] & NOTICE_NOT_PREDICTED and "nadeobj" in n[3].lower() or "push of a grenade" in n[3]]
		for n, s_ in lives_of(secs, "two"):
			ex = explode_ticks(s_, "lv")
			seen, wrong = cond_compare(fz, s_, ("items", "weight", "invhash", "bag"), 0, 1300)
			pf, pl = place_lines(fz, "fz"), place_lines(s_, "lv")
			# Each explosion on live's tick, or (fixer round 2: a fuse after a blast's launch is uncertain) flagged with live's
			# tick inside its window.
			fuse_ok = len(fl) == 2 and len(ex) >= 2 and all(f[0] == t or (f[3] and f[4] <= t <= f[5]) for f, t in zip(fl, ex[:2]))
			R.check(fuse_ok and not objs and not wrong and pf == pl,
				"G9 two grenades %s: frozen explosions %s live %s; used %s; nadeobj %s; cond equal on %d ticks (%s); place lines equal %s" % (
				n, [(f[0], "edge %d..%d" % (f[4], f[5]) if f[3] else "certain") for f in fl], ex, used, objs or "none", seen, wrong[:3] or "none", pf == pl))
	fv = secs.get("twov_pred")
	if fv:
		objs = [n for n in fv.notices if n[1] & NOTICE_NOT_PREDICTED and ("grenade_f1" in n[3])]
		R.check(objs, "G9 variant (the F1 thrown before the RGD5 explodes): %s" % (objs or [n for n in fv.notices if n[1] & NOTICE_NOT_PREDICTED]))


DROPS = "rifle; waitPH(80); drop; waitPH(40);\n%s"


def step_g10(R):
	cells = os.environ.get("PRINADE_G10_CELLS", G10_CELLS)
	text = pri(DROPS % cells + "\n" + timeline(C_HEAD, 900).replace("nade;", "nade;", 1))
	# tas_ignore_item_collision 1: the dropped items cannot touch the actor, so the path stays vouched up to the throw (with 0 the
	# rifle touches the actor live at the drop, the path is unvouched from there and the explosion moved 3 ticks).
	secs = cached_game(R, "queue", [{"name": "q", "text": text, "runs": ["real", "real"], "pre": "tas_ignore_item_collision 1\n"}])
	fz = secs.get("q_pred")
	if not fz:
		return R.check(False, "G10: no prediction")
	bf = blast_actor(fz, "fz")
	bl = glog_of(fz, "blast")
	hits = hit_bands(fz)
	q = [n for n in fz.notices if n[1] & NOTICE_NOT_PREDICTED and "three objects a frame" in n[3]]
	for n, s_ in lives_of(secs, "q"):
		la = blast_actor(s_, "lv")
		R.note("G10 %s live actor slot=%s n=%s tick %s; frozen slot=%s n=%s tick %s; frozen blast %s" % (n, la and la["slot"], la and la["n"],
			la and la["tick"], bf and bf["slot"], bf and bf["n"], bf and bf["tick"], bl[:1]))
		lh = hit_ticks(s_, "lv")
		R.check(la and bf and la["tick"] == bf["tick"] and lh[:1] == [h[0] for h in hits][:1], "G10 %s queue: live slot %s of %s, frozen slot %s of %s; "
			"hit live %s frozen %s" % (n, la and la["slot"], la and la["n"], bf and bf["slot"], bf and bf["n"], lh[:1], [h[0] for h in hits][:1]))
	R.check(bool(q) == (bf is not None and int(bf["n"]) >= 4), "G10 nadehit with q: %s" % (q or "none"))


def step_g11(R):
	cells = os.environ.get("PRINADE_G11_CELLS", G11_CELLS)
	text = pri("inventory; waitPH(1); %s drop; waitPH(3); inventory; waitPH(400);" % cells)
	res = {}
	for sw in ("1", "0"):
		secs = cached_game(R, "drop%s" % sw, [{"name": "d", "text": text, "runs": []}], overrides={"tas_editor_predict_grenades": sw})
		fz = secs.get("d_pred")
		if fz:
			parked = [l for l in fz.lines if l.startswith("[tas_editor] drop parked") or "drop parked" in l]
			drops = [(e.tick, e.body) for e in canon(fz, "fz") if e.kind == "drop"]
			res[sw] = (fz.path and fz.path[1], [(n[0], hex(n[1]), n[2]) for n in fz.notices], parked, drops)
			R.note("G11 switch %s: path %s notices %s parked %s drops %s" % ((sw,) + res[sw]))
	if "0" in res and "1" in res:
		R.check(res["0"][0] == res["1"][0] and res["0"][1] == res["1"][1] and [p.split(" tick")[0] for p in res["0"][2]] == [p.split(" tick")[0] for p in res["1"][2]]
			and res["0"][3] == res["1"][3] and res["1"][3], "G11 window drop of the F1, switch 0 and 1: hash %s/%s, notices equal %s, parked lines %s/%s, drops %s" % (
			res["0"][0], res["1"][0], res["0"][1] == res["1"][1], res["0"][2], res["1"][2], res["1"][3]))


VBLAST_LINE = re.compile(r"^\[tas_editor\] verify_blast=(\d) pos=(\S+) vel=(\S+) tick=(-?\d+) limits=(\S+)$")
JUDGE_BLAST = re.compile(r"^\[tas_editor\] live judge blast spread: (.*)$")


def verify_variants():
	c9 = c_script(C_WALK + [(521, "jump")], end=900)
	b2 = b_text("b2")
	zero = "tas_editor_verify_blast_pos 0\n"
	default = "tas_editor_verify_blast_pos 0.3\n"
	return [{"name": "c9", "text": c9, "runs": ["real", "real", "real"]},
		{"name": "c9z", "text": c9, "runs": ["real"], "fresh": True, "pre": zero},
		{"name": "b2", "text": b2, "runs": ["real", "real"], "fresh": True, "pre": default},
		{"name": "b2z", "text": b2, "runs": ["real", "real"], "fresh": True, "pre": zero}]


def judge_spread(pred, live, t0, t1, ticks, pos_lim):
	"""The judge's rule of spec N18 offline: for each live sample i of t0..t1 the predicted samples j with |j - i| <= ticks; the
	largest over i of the smallest position distance, and of the smallest velocity difference among the j inside the position
	limit (all j when none is). Returns (pos_max, pos_tick, vel_max, vel_tick, n)."""
	pm, pt, vm, vt, n = 0.0, -1, 0.0, -1, 0
	for t in range(t0, t1 + 1):
		rl = live.rows.get(t)
		if not rl:
			continue
		cands = [pred.rows.get(t + k) for k in range(-ticks, ticks + 1)]
		cands = [(dist(c["pos"], rl["pos"]), dist(c["vel"], rl["vel"])) for c in cands if c]
		if not cands:
			continue
		n += 1
		dp = min(c[0] for c in cands)
		inside = [c for c in cands if c[0] <= pos_lim] or cands
		dv = min(c[1] for c in inside)
		if dp > pm:
			pm, pt = dp, t
		if dv > vm:
			vm, vt = dv, t
	return pm, pt, vm, vt, n


def verify_of(s_):
	vb = [m for m in (VBLAST_LINE.match(l) for l in s_.lines) if m]
	jb = [m.group(1) for m in (JUDGE_BLAST.match(l) for l in s_.lines) if m]
	return s_.verify, (vb[-1].groups() if vb else None), jb


def step_g12(R):
	"""G12 (T7): Verify within blast spread (spec N18)."""
	secs = cached_game(R, "verify", verify_variants())
	pos_lim, vel_lim, ticks = 0.30, 7.5, 1
	# (a) the nade jump with the default limits
	fz = secs.get("c9_pred")
	ht = [h[0] for h in hit_bands(fz)] if fz else []
	lives = lives_of(secs, "c9", ("real",))
	if not fz or not ht or not lives:
		R.check(False, "G12 a: sections missing (prediction %s, hit %s, live runs %d)" % (bool(fz), ht[:1], len(lives)))
	else:
		mark = notices_at(fz, ht[0], NOTICE_BLAST_HIT)
		# the tolerance starts at the first bit 31 sample: the landing, or the explosion's tick when the box moved the actor (N7)
		first31 = min([x[0] for x in fz.notices if x[1] & NOTICE_BLAST_HIT] or [ht[0]])
		R.note("G12 a: predicted hit %d, first bit 31 mark %d" % (ht[0], first31))
		for n, s_ in lives:
			v, vb, jb = verify_of(s_)
			ok = bool(v and vb) and v[0].startswith("VERIFIED") and vb[0] == "1" and v[2].startswith("within blast spread from tick %d:" % first31)
			js = judge_spread(fz.trace, s_.trace, first31, max(fz.trace.rows) if fz.trace.rows else first31, ticks, pos_lim) \
				if (fz.trace and s_.trace and fz.trace.exists and s_.trace.exists) else None
			R.check(ok and bool(mark), "G12 a %s: verify=%s tick=%s reason=%s | verify_blast=%s | judge %s | hit %d bit 31 %s" % (n, v and v[0],
				v and v[1], v and v[2], vb and " ".join(vb), "; ".join(jb) or "-", ht[0], bool(mark)))
			if js:
				R.note("G12 a %s prediction against live by the judge's rule from tick %d (%d samples, +-%d ticks): pos max %.4f m at %d "
					"(limit %.2f), vel max %.4f m/s at %d (limit %.1f)" % (n, first31, js[4], ticks, js[0], js[1], pos_lim, js[2], js[3], vel_lim))
	# (b) the same script with the position limit 0
	zl = lives_of(secs, "c9z", ("real",))
	for n, s_ in zl:
		v, vb, jb = verify_of(s_)
		hit = min([x[0] for x in fz.notices if x[1] & NOTICE_BLAST_HIT] or [ht[0]]) if (fz and ht) else 1 << 30
		words = re.search(r"after the grenade blast at tick (\d+): a blast's launch is approximate", v[2]) if v else None
		ok = bool(v and vb and words) and v[0] == "DIFFERS" and int(v[1]) >= hit and hit <= int(words.group(1)) <= int(v[1]) \
			and vb[0] == "0" and all(" used=0 " in j for j in jb)     # the judge's tolerance line says it used nothing (limit 0)
		R.check(ok, "G12 b %s (tas_editor_verify_blast_pos 0): verify=%s tick=%s reason=%s | verify_blast=%s | judge %s" % (n, v and v[0],
			v and v[1], v and v[2], vb and " ".join(vb), "; ".join(jb) or "-"))
	if not zl:
		R.check(False, "G12 b: no live run")
	# (c) a script without a blast hit: the same verdict with the limits at their defaults and at 0
	bp = secs.get("b2_pred")
	runs = [(n, s_, "default") for n, s_ in lives_of(secs, "b2", ("real",))] + [(n, s_, "0") for n, s_ in lives_of(secs, "b2z", ("real",))]
	no31 = bool(bp) and not [x for x in bp.notices if x[1] & NOTICE_BLAST_HIT] and not hit_bands(bp)
	R.check(no31 and len(runs) == 4, "G12 c: b2's prediction has no blast hit (bit 31 marks %s), runs %d" % (
		[x[0] for x in bp.notices if x[1] & NOTICE_BLAST_HIT] if bp else None, len(runs)))
	info = []
	for n, s_, lim in runs:
		v, vb, jb = verify_of(s_)
		info.append((n, lim, v, vb, jb, s_.trace))
		R.check(bool(v and vb) and vb[0] == "0" and not jb and "blast spread" not in (v[2] if v else ""), "G12 c %s (limit %s): verify=%s tick=%s "
			"reason=%s | verify_blast=%s | judge lines %d" % (n, lim, v and v[0], v and v[1], v and v[2], vb and " ".join(vb), len(jb)))
	pairs, same_pairs = 0, 0
	for i in range(len(info)):
		for j in range(i + 1, len(info)):
			a, b = info[i], info[j]
			if a[1] == b[1] or not (a[5] and b[5] and a[5].exists and b[5].exists):
				continue
			pairs += 1
			equal_live = a[5].rows.keys() == b[5].rows.keys() and all(a[5].rows[t]["raw"] == b[5].rows[t]["raw"] for t in a[5].rows)
			if equal_live:
				same_pairs += 1
				R.check(a[2] == b[2], "G12 c %s (limit %s) and %s (limit %s), equal live traces: verdict lines %s" % (a[0], a[1], b[0], b[1],
					"equal" if a[2] == b[2] else "DIFFER (%s / %s)" % (a[2], b[2])))
			else:
				first = min([t for t in a[5].rows if t in b[5].rows and a[5].rows[t]["raw"] != b[5].rows[t]["raw"]] or [-1])
				R.note("G12 c %s (limit %s) and %s (limit %s): the live traces part at tick %d; verdicts %s / %s" % (a[0], a[1], b[0], b[1], first,
					a[2], b[2]))
	R.note("G12 c: %d pairs across the two limits, %d with equal live traces" % (pairs, same_pairs))


def cnpp_variants():
	text = cnpp(timeline(C_HEAD + CNPP_WALK + [(CNPP_JUMP_TICK, "jump")], 900))
	return [{"name": "n9", "text": text, "runs": ["real", "real", "real"],
		"after": [("phys", "tas_editor_seek 0\n@wait_frames 3\n@wait editor edit\ntas_editor_physics_dump 12\n@flush\n")]}]


def step_g13(R):
	secs = cached_game(R, "cnpp", cnpp_variants(), save=CNPP_SAVE)
	log = secs.get("_log", [])
	loads = [l for l in log if l.startswith("Loading saved game") or "level_name" in l and "l12" in l][:4]
	R.note("G13 load lines: %s" % loads)
	fz = secs.get("n9_pred")
	if not fz:
		return R.check(False, "G13: no prediction")
	ex = glog_of(fz, "explode")
	R.note("G13 frozen explode: %s" % ex)
	ht = [h[0] for h in hit_bands(fz)]
	js_p = jump_stats(fz.trace, ht[0]) if ht else None
	lj, frag = [], 0
	for n, s_ in lives_of(secs, "n9"):
		frag += len([e for t, s2, e in nade_lines(s_, "lv") if s2 == "hitline" and "grenade fragment" in e.body])
		lt = hit_ticks(s_, "lv")
		lj.append((n, lt, jump_stats(s_.trace, lt[0]) if lt else None))
	mvy = mean([x[2]["vy"] for x in lj if x[2]])
	mrise = mean([x[2]["rise"] for x in lj if x[2]])
	apx = [dist(js_p["apex_pos"], x[2]["apex_pos"]) for x in lj if x[2]] if js_p else []
	mark = notices_at(fz, ht[0], NOTICE_BLAST_HIT) if ht else []
	b25 = [n for n in fz.notices if ht and n[0] == ht[0] and n[1] & NOTICE_NOT_PREDICTED]
	# Fixer round 3: the rise and the place are compared up to the earlier of the two impulse stops (the tick the character's
	# velocity is zeroed, CPHSimpleCharacter::ApplyImpulse: m_steps_num + 30). At CNPP live stops 3 steps early in every run:
	# an NPC's RPG-7 missile spawns far away (correct_spawn_pos steps an activation shape 3 times) right after the hit and so
	# advances ph_world->m_steps_num; the frozen world has no NPC fire (out of scope, user ruling 2026-12-03). The whole jump's
	# rise and apex are reported, not judged.
	rp = impulse_stop(fz.trace, ht[0]) if ht else None
	early = []
	for n, s_ in lives_of(secs, "n9"):
		lt = hit_ticks(s_, "lv")
		rl = impulse_stop(s_.trace, lt[0]) if lt else None
		stop = min([x for x in (rp, rl) if x] or [ht[0] + 30 if ht else 0]) - 1
		y0p, y0l = (fz.trace.rows.get(ht[0] - 1), s_.trace.rows.get(ht[0] - 1)) if ht else (None, None)
		ap_, al_ = (fz.trace.rows.get(stop), s_.trace.rows.get(stop)) if ht else (None, None)
		d = trace_dev(fz.trace, s_.trace, ht[0] - 1, stop) if ht else None
		rise_p = ap_["pos"][1] - y0p["pos"][1] if (ap_ and y0p) else None
		rise_l = al_["pos"][1] - y0l["pos"][1] if (al_ and y0l) else None
		early.append((n, rl, stop, rise_p, rise_l, d))
	ok_early = bool(early) and all(e[3] is not None and e[4] is not None and abs(e[3] - e[4]) <= 0.05 and e[5] and e[5]["pos_max"] <= 0.10
		for e in early)
	R.note("G13 whole jump (reported, not judged): rise pred %.3f live mean %.3f; apex distance %s; impulse stop pred %s live %s" % (
		js_p["rise"] if js_p else -1, mrise or -1, ["%.3f" % a for a in apx], rp, [e[1] for e in early]))
	ok = ht and all(x[1][:1] == ht[:1] for x in lj) and js_p and mvy is not None and abs(js_p["vy"] - mvy) <= 0.15 and ok_early and mark and not b25
	R.check(ok, "G13 CNPP nade jump: hit %s live %s; peak vy pred %.3f live mean %.3f; up to the earlier impulse stop: %s; bit 31 %s; bit 25 at "
		"the hit %s" % (ht[:1], [x[1][:1] for x in lj], js_p["vy"] if js_p else -1, mvy or -1, "; ".join(
		"%s stop pred %s live %s, rise to %d pred %.3f live %.3f, place max %.4f m" % (e[0], rp, e[1], e[2], e[3] if e[3] is not None else -1,
			e[4] if e[4] is not None else -1, e[5]["pos_max"] if e[5] else -1) for e in early), bool(mark), b25 or "none"))
	for n, s_ in lives_of(secs, "n9"):
		if ht and fz.trace and s_.trace:
			land = (js_p or {}).get("land") or ht[0] + 70
			rows = place_table(R, "G13 %s" % n, fz.trace, s_.trace, ht[0], range(ht[0] - 1, land + 3))
			if rows:
				R.note("G13 %s place through launch, apex and landing: max %.4f mean %.4f m; vel max %.4f mean %.4f m/s" % (n, max(r[3] for r in rows),
					mean([r[3] for r in rows]), max(r[6] for r in rows), mean([r[6] for r in rows])))
	R.note("G13 own-fragment hits over %d live runs: %d" % (len(lj), frag))
	R.__dict__["frag_runs"] = R.__dict__.get("frag_runs", 0) + len(lj)
	R.__dict__["frag_hits"] = R.__dict__.get("frag_hits", 0) + frag


def true_game(R, label, text, timeout=900):
	"""A true run outside the editor: the script as the active level script of l11_pripyat, pristart loaded from the menu (not a
	level entry: the cells run without the soft reload, fail-open)."""
	h = R.h
	R.install(text, PRI_SAVE)
	t = ("@log prinade test begin\n@timeout 600\n@wait_menu\nstart server(%s/single/alife/load) client(localhost)\n@wait_script_start\n"
		"@log prinade sec %s begin\n@wait_script\n@wait_frames 300\n@log prinade sec %s end\n@flush\n@log prinade test end\n@flush\nquit\n" % (PRI_SAVE, label, label))
	test = "prinade_" + label
	h.install_test(test, t)
	h.write_config(dict(R.values), test)
	h.EXTRA_FLAGS[:] = ["-tas_test"]
	r = h.run_game(timeout_s=timeout)
	gdir = os.path.join(R.out, label)
	os.makedirs(gdir, exist_ok=True)
	if r.log_copy and os.path.isfile(r.log_copy):
		shutil.copyfile(r.log_copy, os.path.join(gdir, "game.log"))
	problem = h.run_problem(r)
	R.check(not problem, "game %s: %s" % (label, problem or "ended normally"))
	lines, cur = [], False
	for l in r.log_lines:
		m = SEC_LINE.match(l)
		if m:
			cur = m.group(2) == "begin"
			continue
		if cur:
			lines.append(l)
	with open(os.path.join(gdir, label + ".txt"), "w", encoding="utf-8") as f:
		f.write("\n".join(lines) + "\n")
	R.clear()
	R.remove_private()
	return Section(label, lines), r.log_lines


def take_explode(sec, w):
	nl = nade_lines(sec, w)
	tk = [(t, e.f.get("pos")) for t, s_, e in nl if s_ == "take"]
	ex = [(t, e.f.get("pos")) for t, s_, e in nl if s_ == "explode"]
	return tk, ex


def disk_game(R, label):
	"""The sections a game of this or an earlier invocation wrote to <out>/<label> (the cache first)."""
	cache = R.__dict__.get("cache", {})
	if label in cache:
		return cache[label]
	gdir = os.path.join(R.out, label)
	out = {}
	if os.path.isdir(gdir):
		for name in sorted(os.listdir(gdir)):
			if not name.endswith(".txt") or name.startswith("trace_"):
				continue
			sn = name[:-4]
			with open(os.path.join(gdir, name), "r", encoding="utf-8", errors="replace") as f:
				lines = f.read().splitlines()
			tr = os.path.join(gdir, "trace_" + name)
			out[sn] = Section(sn, lines, tr if os.path.isfile(tr) else None)
	return out


def step_true(R):
	"""M: one true run of the standing (c1) and of the strafe-jump variant (primain4) against the pass pace (the pass runs of m1's
	m_sg or the fuse game's c1s, which are the same script, and of the route game's or m2's primain4)."""
	def ref(choices):
		for label, v in choices:
			g = disk_game(R, label)
			if lives_of(g, v, ("pass",)):
				return g, v
		return {}, "-"
	jobs = [("true_c1", c_script([], end=830), ref((("m1", "m_sg"), ("fuse", "c1s")))),
		("true_b0", b_text("b0"), ref((("route", "b0"), ("m2", "m2_b0"))))]
	for label, text, (secs, v) in jobs:
		sec, log = true_game(R, label, text)
		entry = [l for l in log if "level_reload" in l and "not a level entry" in l]
		R.note("%s: %s" % (label, entry[:1] or "no 'not a level entry' line"))
		tk, ex = take_explode(sec, "tr")
		R.note("%s true run: take %s explode %s" % (label, tk, ex))
		same = []
		for n, s_ in lives_of(secs, v, ("pass",)):
			tk2, ex2 = take_explode(s_, "lv")
			same.append(tk == tk2 and ex == ex2)
			R.note("%s true run vs %s: take %s / %s, explode %s / %s: %s" % (label, n, tk, tk2, ex, ex2, "equal" if same[-1] else "differ"))
		# A wind-up standing still repeats (every pass run equal); primain4's moving wind-up does not repeat at the pass pace
		# itself (m2: 4835, 4830, 4830), so its true run is only noted against them.
		if label == "true_c1":
			R.note("M true run of c1 equals the pass runs: %s (a run without a take line threw nothing: the start is not comparable)" % same)


def spread_pair(a, b, t0, t1):
	"""Live against live (or prediction against live) from t0 to t1: (pos_same, vel_same, pos_slack1, vel_slack1), the largest
	over the samples of a (slack: b's sample among i-1, i, i+1 with the smallest velocity difference)."""
	same = trace_dev(a, b, t0, t1, 0)
	slack = trace_dev(a, b, t0, t1, 1)
	if not same or not slack:
		return None
	return same["pos_max"], same["vel_max"], slack["pos_max"], slack["vel_max"]


def step_spread(R):
	"""Item 6 of T5 (spec N18): the blast spread of the live runs of each blast script, and the prediction against each."""
	out, preds = [], []
	sets = []
	for game, v in (("blast", "c1b"), ("jump", "c9"), ("jump", "f1j"), ("cnpp", "n9")):
		secs = disk_game(R, game)
		if not secs or (v + "_pred") not in secs:
			continue
		fz = secs[v + "_pred"]
		lives = [s_ for n, s_ in lives_of(secs, v, ("real",)) if s_.trace and s_.trace.exists]
		ht = [h[0] for h in hit_bands(fz)]
		if not ht or len(lives) < 2:
			continue
		hit = ht[0]
		pairs = []
		for i in range(len(lives)):
			for j in range(i + 1, len(lives)):
				r1 = spread_pair(lives[i].trace, lives[j].trace, hit, hit + 300)
				r2 = spread_pair(lives[j].trace, lives[i].trace, hit, hit + 300)
				if r1 and r2:
					pairs.append(tuple(max(x, y) for x, y in zip(r1, r2)))
		pred = [spread_pair(fz.trace, l.trace, hit, hit + 300) for l in lives]
		pred = [p for p in pred if p]
		if pairs:
			line = "spread %s pairs=%d pos_same=%.4f vel_same=%.4f pos_slack1=%.4f vel_slack1=%.4f" % (v, len(pairs), max(p[0] for p in pairs),
				max(p[1] for p in pairs), max(p[2] for p in pairs), max(p[3] for p in pairs))
			R.note(line)
			out.append(line)
			sets.append(pairs)
		if pred:
			line = "predicted %s pos_slack1=%.4f vel_slack1=%.4f (pos_same=%.4f vel_same=%.4f)" % (v, max(p[2] for p in pred), max(p[3] for p in pred),
				max(p[0] for p in pred), max(p[1] for p in pred))
			R.note(line)
			preds.append(line)
	out += preds
	if sets:
		allp = [p for s_ in sets for p in s_]
		line = "spread max pos_slack1=%.4f vel_slack1=%.4f" % (max(p[2] for p in allp), max(p[3] for p in allp))
		R.note(line)
		out.append(line)
	with open(os.path.join(R.out, "spread.txt"), "w", encoding="utf-8") as f:
		f.write("\n".join(out) + "\n")


# G14 (final review, finding 1): a grenade a live part threw raises nadeskip on its destroy tick, joined (in flight at the
# freeze) or not (resting at the freeze, never touched). G15 (finding 6): living characters in a frozen blast list (the held
# bodies, chars in the boom mark) and the deferred nadepush of a loose object the run touches after the blast.
# pristart's followers (pri_followers_*, sav_probe: about (19.7..23.1, -2.39, -274.9..-278.0), 17 to 20 m from the start): yaw
# -43.6 faces their middle (yaw() as the script takes it: x = sin, z = cos).
CH_YAW = "yaw(-43.6)"


def skip_variants():
	c9 = c_script(C_WALK + [(521, "jump")], end=900)
	return [{"name": "sk", "text": c9, "runs": ["pass"], "after": [("adv", ADVANCE % 420), ("af", seek_cmd(505))]},
		{"name": "skf", "text": c9, "runs": [], "fresh": True, "after": [("adv", ADVANCE % 285)]}]


def skipc_variants():
	# At the CNPP start the RGD-5 rests before its explosion (rest=1, G13); no walk, so the run never touches it.
	c1 = cnpp(timeline(C_HEAD, 900))
	return [{"name": "nr", "text": c1, "runs": ["pass"], "after": [("adv", ADVANCE % 500), ("af", seek_cmd(505))]},
		{"name": "nr2", "text": c1, "runs": [], "fresh": True, "after": [("adv", ADVANCE % 515)]}]


def skip_notices(sec):
	return [n for n in sec.notices if n[1] & NOTICE_NOT_PREDICTED and "no predicted flight" in n[3]]


def skip_check(R, secs, v, ref, word):
	"""One advance section: one unvouching nadeskip on a tick from the frozen fuse window's start to live's explosion, no frozen
	explosion, and which branch raised it (joined: 'phys leave', resting: 'unjoined'); unvouched_from is printed only."""
	lives = lives_of(secs, ref)
	live_ex = [explode_ticks(s_, "lv")[:1] for n, s_ in lives]
	fz = secs.get(ref + "_pred")
	fl = fuse_logs(fz) if fz else []
	e0 = fl[0][4] if fl else None
	a = secs.get(v + "_adv")
	if not a:
		return R.check(False, "G14 %s: no advance section" % v)
	sk = skip_notices(a)
	joined = [l for l in a.lines if "(its destroy time)" in l]
	resting = [l for l in a.lines if "reaches its destroy time unjoined" in l]
	booms = glog_of(a, "explode")
	unv = int(a.path[6]) if a.path else None
	hi = max([t[0] for t in live_ex if t] or [0])
	other = [(n[0], n[3]) for n in a.notices if n[2] and n not in sk]
	# unvouched_from is printed only: the scripted-zone notice of the advance's first tick unvouches every advance before it.
	ok = (len(sk) == 1 and sk[0][2] and (joined or resting) and not booms
		and (e0 is None or e0 <= sk[0][0]) and (not hi or sk[0][0] <= hi))
	return R.check(ok, "G14 %s, a live-thrown RGD5 %s: nadeskip %s (unvouching, once); branch %s; no frozen explosion %s; unvouched_from %s "
		"(other unvouching notices %s); frozen fuse window start %s, live explosion %s" % (v, word, [(n[0], n[3]) for n in sk] or "none",
		("joined: " + joined[0]) if joined else (("resting: " + resting[0]) if resting else "none"), not booms, unv, other or "none", e0, live_ex))


def skip_after_check(R, secs, v):
	"""After the advance: a seek to 505 (frozen, before the destroy time) and on to the end raise the nadeskip again, once, on the
	same tick, with the same path hash (set), and the seek's lines show the re-simulation (the branch line or the not predicted line)."""
	a, af = secs.get(v + "_adv"), secs.get(v + "_af")
	if not (a and af):
		return R.check(False, "G14 %s after: no advance/seek section (%s / %s)" % (v, bool(a), bool(af)))
	s0, s1 = skip_notices(a), skip_notices(af)
	resim = [l for l in af.lines if "(its destroy time)" in l or "reaches its destroy time unjoined" in l
		or ("not predicted tick=" in l and "nadeskip" in l)]
	R.check(len(s1) == 1 and len(s0) == 1 and s1[0][0] == s0[0][0] and s1[0][2] and af.hash is not None and af.hash == a.hash
		and bool(resim),
		"G14 %s after the seek to 505 and to the end: nadeskip %s (advance %s); hash %s / %s; re-simulation line %s" % (v,
		[(n[0], n[3]) for n in s1] or "none", [n[0] for n in s0] or "none", af.hash, a.hash, resim[0] if resim else "none"))


def step_g14(R):
	secs = cached_game(R, "skip", skip_variants())
	skip_check(R, secs, "sk", "sk", "rolling at the freeze (pristart, advance to 420)")
	skip_check(R, secs, "skf", "sk", "in flight at the freeze (pristart, advance to 285)")
	skip_after_check(R, secs, "sk")
	secs = cached_game(R, "skipc", skipc_variants(), save=CNPP_SAVE)
	skip_after_check(R, secs, "nr")
	for v, t in (("nr", 500), ("nr2", 515)):
		a = secs.get(v + "_adv")
		skip_check(R, secs, v, "nr", "at the CNPP start, advance to %d" % t)
		if a:
			R.note("G14 %s: %s" % (v, [l for l in a.lines if "unjoined" in l or "(its destroy time)" in l or "phys join id" in l][:4]))
	R.check(any(secs.get(v + "_adv") and any("reaches its destroy time unjoined" in l for l in secs[v + "_adv"].lines) for v in ("nr", "nr2")),
		"G14: a live-thrown grenade resting at the freeze and never touched raises nadeskip through the unjoined branch")


def victim_variants():
	def ch(pitch, walk=False):
		ev = [(0, "nade"), (0, CH_YAW), (0, "pitch(%d)" % pitch)]
		press = 60
		if walk:
			ev += [(0, "+forward"), (200, "-forward")]
			press = 260
		return pri(timeline(ev + [(press, "+fire"), (press + 2, "-fire")], press + 640))
	pu = pri(DROPS % "" + "\n" + timeline(C_HEAD + [(560, "+forward"), (660, "-forward")], 900))
	# "rb": a seek into the ghost's life, where no checkpoint is taken (N14), re-simulates from tick 0 (a reboot).
	return [{"name": "ch1", "text": ch(0), "runs": [], "after": [("rb", seek_cmd(460))]},
		{"name": "ch2", "text": ch(-20), "runs": [], "fresh": True, "after": [("rb", seek_cmd(460))]},
		{"name": "ch3", "text": ch(0, True), "runs": [], "fresh": True, "after": [("rb", seek_cmd(660))]},
		{"name": "pu", "text": pu, "runs": [], "fresh": True, "pre": "tas_ignore_item_collision 0\n", "after": [("adv", ADVANCE % 300)]}]


def step_g15(R):
	secs = cached_game(R, "victims", victim_variants())
	any_chars = False
	for v in ("ch1", "ch2", "ch3"):
		fz, rb = secs.get(v + "_pred"), secs.get(v + "_rb")
		if not fz:
			R.check(False, "G15 %s: no prediction" % v)
			continue
		ex = glog_of(fz, "explode")
		chars = [int(m.group(1)) for m in (re.search(r"chars=(\d+)", r_) for t, r_ in ex) if m]
		hits = hit_bands(fz)
		back = [l for l in fz.lines if "put back" in l]
		rex = glog_of(rb, "explode") if rb else []
		R.note("G15 %s: explode %s; hits %s; put back %s; reboot explode %s; hash %s / %s" % (v, ex, hits, back[:2], rex[:1],
			fz.hash, rb and rb.hash))
		if chars and chars[0] >= 1:
			any_chars = True
			R.check(rb and rb.hash == fz.hash and rex,
				"G15 %s: %d living character(s) in the frozen blast list; hash after a reboot %s / %s (re-simulated %s)" % (
				v, chars[0], fz.hash, rb and rb.hash, bool(rex)))
			# letter t is judged only where a hit on the actor was staged; none of ch1..ch3 stages one so far.
			if hits:
				R.check(all("t" in h[4] for h in hits), "G15 %s: hits %s (letter t)" % (v, [(h[0], h[4]) for h in hits]))
			else:
				R.note("G15 %s: no hit staged (letter t not run)" % v)
	R.check(any_chars, "G15: some throw toward pristart's followers puts a living character into a frozen blast list")
	a = secs.get("pu_adv")
	if not a:
		return R.check(False, "G15 pu: no advance section")
	push = [n for n in a.notices if n[1] & NOTICE_NOT_PREDICTED and "before the run touched it" in n[3]]
	others = [(n[0], n[3]) for n in a.notices if n[1] & NOTICE_NOT_PREDICTED]
	R.note("G15 pu: explode %s; bit 25 notices %s" % (glog_of(a, "explode"), others))
	R.check(push and push[0][2], "G15 pu (the rifle dropped in a live part, advance 300, the RGD5 at the feet, then the walk onto the rifle): "
		"nadepush %s" % ([(n[0], n[3]) for n in push] or ("none; bit 25: %s" % (others or "none"))))


# ------------------------------------------------------------------------------------------------------------ tas_grenade_stable
# Design 2026-12-09-tas-grenade-stable (spec section 5, task T4): the steps stm, st0 to st5. "stable" names the override
# tas_grenade_stable 1 (the harness pins 0). Every game installs its script afresh, so its path cache is gone (N16).
STABLE = {"tas_grenade_stable": "1"}
LIVE_BLAST_LINE = re.compile(r"^\[tas_editor\] live blast tick=(\d+) item=(\d+) (recorded|replayed)(?: fallback item=(\d+))? effect=(\S+)(?: -> (\S+))? "
	r"centre=(\S+ \S+ \S+)(?: -> (\S+ \S+ \S+))?$")
STABLE_DIFFERS = "the stable blast differs from the recorded one"
SPAWN_BOX = "-0.1453 -0.2196 -0.4047"
TRACE_COLUMNS = ("tick", "st", "ms", "pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch", "mstate", "wishful", "air")
VERIFY_LIVE = "tas_editor_live realtime\n@wait editor live\n@wait editor edit\n@wait_ms 500\n@wait editor edit\n@wait_ms 1500\n@wait editor edit\n"
SETTLE = "@wait_frames 3\n@wait editor edit\n@wait_ms 1500\n@wait editor edit\n"
# The standing stand-in's inner box and mean box (core/TasEdBlastBand.h, T5): round 2 ruling 1's place between them.
STAND_IN = ((-0.2967, 0.0315, -0.3562), (0.4055, 1.6872, 0.4052))
STAND_OUT = ((-0.4176, -0.0641, -0.7154), (0.6030, 1.8757, 0.5543))
# Vanilla (switch 0) live outcomes (S4 baseline nade2/all_rows2.tsv: 43 c9, 15 f1j, 33 n9 real-pace runs; nade2/strat2/c8c10.py:
# 16 c8 and 15 c10 runs): peak vertical speed (m/s), rise (m), apex x, landing ticks, the hit's elevation (degrees). The timing
# names section 3's three cases: "hit" the jump on the hit tick, "late" the jump after the hit, "early" the jump before it;
# "pre" is c7 (the jump at 519, two ticks before the hit): it does not take off and launches as a late jump (spec 10.8), reported only.
VANILLA = {
	"c9": {"timing": "hit", "vy": (10.4310, 10.5561), "rise": (2.3015, 2.3392), "apex_x": (34.600, 34.870), "land": (602, 602), "elev": (68.06, 72.28)},
	"f1j": {"timing": "hit", "vy": (10.3720, 10.4328), "rise": (2.2926, 2.3132), "apex_x": (34.501, 34.825), "land": (565, 588), "elev": (66.57, 68.54)},
	"n9": {"timing": "hit", "vy": (10.2920, 10.3696), "rise": (2.1120, 2.1359), "rise_stop": (1.9503, 1.9720), "apex_x": (918.776, 918.828),
		"land": (596, 597), "elev": (64.79, 66.37)},
	"c8": {"timing": "early", "vy": (6.9705, 7.8273), "rise": (1.2624, 1.5275), "apex_x": (34.355, 34.455), "land": (589, 592), "elev": (68.31, 72.21)},
	"c10": {"timing": "late", "vy": (3.4304, 5.2540), "rise": (0.3370, 0.7587), "apex_x": (34.221, 34.515), "land": (542, 581), "elev": (68.42, 71.84)},
}
ST_TIMING = {"c9": "hit", "f1j": "hit", "n9": "hit", "c10": "late", "c8": "early", "c7": "pre", "c1s": "none", "c1c": "none"}
# The pre-change predictions (switch 0; S4 and the merged build's runs nade/pm1/out/i2, nade/t5r3/out/off, nade2/out/adv0).
ST0_HASHES = {("jump", "c9"): "81289752", ("jump", "c8"): "42EBED85", ("jump", "c10"): "11E8F656", ("jump", "f1j"): "6E3B0A9D",
	("verify", "c9"): "81289752", ("verify", "c9z"): "81289752", ("verify", "b2"): "5E920BD4", ("verify", "b2z"): "5E920BD4",
	("off", "o0"): "39B38B51", ("off", "o1"): "241AAFC8", ("off", "o2"): "241AAFC8", ("st0g0", "c9g0"): "CA2E1080"}


def decode_dir(word):
	"""pvDecompress of a 16-bit direction (xrCore/_compressed_normal.cpp): (x, y, z), unit."""
	try:
		m = int(word, 16)
	except (TypeError, ValueError):
		return None
	xb, yb = (m & 0x1f80) >> 7, m & 0x7f
	if xb + yb >= 127:
		xb, yb = 127 - xb, 127 - yb
	v = [float(xb), float(yb), float(126 - xb - yb)]
	n = math.sqrt(sum(x * x for x in v)) or 1.0
	v = [x / n for x in v]
	for bit, k in ((0x8000, 0), (0x4000, 1), (0x2000, 2)):
		if m & bit:
			v[k] = -v[k]
	return v


def elev_of(v):
	if not v:
		return None
	n = math.sqrt(sum(x * x for x in v))
	return math.degrees(math.asin(max(-1.0, min(1.0, v[1] / n)))) if n else None


def blast_lines(sec, w):
	"""Every 'nade blast obj=actor' line of a world of a section, in order: dict of its fields (strings) and the path tick."""
	out = []
	for e in canon(sec, w):
		if e.kind != "nade" or e.sub != "blast" or e.f.get("obj") != "actor":
			continue
		d = dict(e.f)
		d["tick"], d["st"], d["frame"] = e.tick, e.st, e.frame
		try:
			box = [float(x) for x in d.get("box", "").split()]
			d["height"] = box[4] - box[1]
		except (ValueError, IndexError):
			d["height"] = None
		out.append(d)
	return out


def hit_lines(sec, w):
	"""Every 'nade hit' line of a world: (path tick, power, impulse, health after, hdir)."""
	out = []
	for e in canon(sec, w):
		if e.kind == "nade" and e.sub == "hit":
			m = NADE_HIT.search(e.body)
			h = re.search(r"hdir=([0-9A-F]{4})", e.body)
			out.append((e.tick, m.group(1) if m else None, m.group(2) if m else None, m.group(5) if m else None, h.group(1) if h else None))
	return out


def launch_ends(sec, w):
	"""The 'launch end' lines of a world (design 2026-12-11-tas-cnpp-pipe-climb B6): [(path tick, own, world, own_steps)]."""
	return [(e.tick, e.f.get("own"), e.f.get("world"), e.f.get("own_steps")) for e in canon(sec, w) if e.kind == "launch"]


def live_blast_logs(sec):
	return [m.groups() for m in (LIVE_BLAST_LINE.match(l) for l in sec.lines) if m]


def explode_box_moved(sec):
	"""(tick, box_moved) of the frozen 'grenade explode' lines."""
	out = []
	for tick, rest in glog_of(sec, "explode"):
		m = re.search(r"box_moved=(\d)", rest)
		out.append((tick, m.group(1) if m else "?"))
	return out


def trace_first_diff(a, b, t0, t1):
	"""Bit for bit over t0..t1: (first differing tick, its fields, rows compared), and the largest position and velocity
	difference over the span (m, m/s)."""
	first, fields, n, pm, vm = None, [], 0, 0.0, 0.0
	if not (a and b and a.exists and b.exists):
		return None
	for t in range(t0, t1 + 1):
		ra, rb = a.rows.get(t), b.rows.get(t)
		if not ra or not rb:
			continue
		n += 1
		pm = max(pm, dist(ra["pos"], rb["pos"]))
		vm = max(vm, dist(ra["vel"], rb["vel"]))
		if first is None and ra["raw"][1:] != rb["raw"][1:]:
			first = t
			fields = [TRACE_COLUMNS[i] if i < len(TRACE_COLUMNS) else "c%d" % i for i in range(1, min(len(ra["raw"]), len(rb["raw"])))
				if ra["raw"][i] != rb["raw"][i]]
	return {"first": first, "fields": fields, "n": n, "pos_max": pm, "vel_max": vm}


def box_class(local):
	"""Where a place in the actor's frame lies against the standing stand-in: 'inner', 'mean' (inside the mean box, outside the
	inner box: round 2 ruling 1's case), 'outer' (inside the outer box only) or 'out'."""
	if not local:
		return "?"
	def inside(lo, hi):
		return all(lo[k] <= local[k] <= hi[k] for k in range(3))
	mean_lo = [(STAND_IN[0][k] + STAND_OUT[0][k]) * 0.5 for k in range(3)]
	mean_hi = [(STAND_IN[1][k] + STAND_OUT[1][k]) * 0.5 for k in range(3)]
	if inside(STAND_IN[0], STAND_IN[1]):
		return "inner"
	if inside(mean_lo, mean_hi):
		return "mean"
	return "outer" if inside(STAND_OUT[0], STAND_OUT[1]) else "out"


def stance_band(R, label, secs, roots):
	"""stm: the centre of every live box per class (crouch=1: crouching; item '-': empty hands; else an item in hand) over the
	live sections of secs and the live section files under roots; boxes lower than 0.8 m left out, identical lines once."""
	rows, seen, low = {"item": [], "empty": [], "crouch": []}, set(), 0
	sources = []
	for n, s_ in sorted(secs.items()):
		if n.startswith("_") or not re.search(r"_(real|pass)\d+$", n):
			continue
		sources.append(("%s/%s" % (label, n), s_.lines))
	for root in roots:
		for dirpath, _, files in os.walk(root):
			for name in sorted(files):
				if name.startswith("trace_") or not re.search(r"_(real|pass)\d+\.txt$", name):
					continue
				p = os.path.join(dirpath, name)
				with open(p, "r", encoding="utf-8", errors="replace") as f:
					sources.append((os.path.relpath(p, root).replace(os.sep, "/"), f.read().splitlines()))
	for src, lines in sources:
		for l in lines:
			if "nade blast obj=actor" not in l or "w=lv" not in l:
				continue
			k = l.strip()
			if k in seen:
				continue
			seen.add(k)
			m = EVENT_LINE.search(l)
			if not m:
				continue
			e = Event(m)
			try:
				box = [float(x) for x in e.f["box"].split()]
			except (KeyError, ValueError):
				continue
			if box[4] - box[1] < 0.8:
				low += 1
				continue
			cls = "crouch" if e.f.get("crouch") == "1" else ("empty" if e.f.get("item") == "-" else "item")
			rows[cls].append(([(box[i] + box[i + 3]) * 0.5 for i in range(3)], src, e.f.get("item")))
	R.note("stm: %d boxes, %d lower than 0.8 m left out" % (sum(len(v) for v in rows.values()), low))
	bands = {}
	for cls in ("item", "empty", "crouch"):
		vs = rows[cls]
		if not vs:
			R.note("stm %s: no box" % cls)
			continue
		lo = [min(v[0][k] for v in vs) for k in range(3)]
		hi = [max(v[0][k] for v in vs) for k in range(3)]
		bands[cls] = (lo, hi)
		for k, ax in enumerate("xyz"):
			a = min(vs, key=lambda v: v[0][k])
			b = max(vs, key=lambda v: v[0][k])
			R.note("stm %s n=%d %s: min %.4f (%s, %s) max %.4f (%s, %s) mean %.4f" % (cls, len(vs), ax, lo[k], a[1], a[2], hi[k], b[1], b[2],
				mean([v[0][k] for v in vs])))
		R.note("stm band %s { { %.4ff, %.4ff, %.4ff }, { %.4ff, %.4ff, %.4ff } }" % ((cls,) + tuple(lo) + tuple(hi)))
	return bands


def step_stm(R):
	"""stm (switch 0; the vanilla box is printed only then): the box centre per stance over m1's variants (pass x2), the jump game
	(c9, c8, c10, f1j real x3) and the CNPP game (n9 real x3), plus the live sections under PRINADE_STM_ROOTS (os.pathsep list:
	the rendered live runs already on disk). The smallest and largest centre per axis and class are the three bands of
	core/TasEdBlastBand.h (kBlastStableBandItem, kBlastStableBandEmpty, kBlastStableBandCrouch; no margin)."""
	roots = [p for p in os.environ.get("PRINADE_STM_ROOTS", "").split(os.pathsep) if p and os.path.isdir(p)]
	reps = int(os.environ.get("PRINADE_M_REPS", "2"))
	disk = os.environ.get("PRINADE_STM_DISK") == "1"
	secs = {}
	for label, fn in (("m1", lambda: cached_game(R, "m1", m1_variants(reps))), ("jump", lambda: cached_game(R, "jump", jump_variants())),
			("cnpp", lambda: cached_game(R, "cnpp", cnpp_variants(), save=CNPP_SAVE))):
		g = disk_game(R, label) if disk else fn()
		for n, s_ in g.items():
			if not n.startswith("_"):
				secs["%s:%s" % (label, n)] = s_
	bands = stance_band(R, "stm", secs, roots)
	R.check(len(bands) == 3, "stm: a band for each stance class (%s)" % ", ".join(sorted(bands)))


# ---------------------------------------------------------------- st0
def st0_off_variants():
	return [{"name": "c9g0", "text": c_script(C_WALK + [(521, "jump")], end=900), "runs": ["real"]}]


def stable_fields_check(R, label, secs):
	"""Every 'nade blast obj=actor' line of a game reads stable=0 (and in=00000000); every live run's line reads replay=0."""
	bad, n = [], 0
	for sn, s_ in sorted(secs.items()):
		if sn.startswith("_"):
			continue
		live = bool(re.search(r"_(real|pass|fast)\d+$", sn))
		for w in ("fz", "lv"):
			for b in blast_lines(s_, w):
				n += 1
				if b.get("stable") != "0" or b.get("in") != "00000000" or (live and w == "lv" and b.get("replay") != "0"):
					bad.append("%s %s tick %s stable=%s replay=%s in=%s" % (sn, w, b["tick"], b.get("stable"), b.get("replay"), b.get("in")))
	# a game without a blast on the actor (off: primain4 with the grenades not predicted) has no line to read
	R.check(not bad, "st0 %s: %d nade blast lines read stable=0 in=00000000 (replay=0 in the live runs): %s" % (label, n, bad[:4] or "all"))


def step_st0(R):
	"""st0: the switch 0 is today's. The predictions of g6 (jump), g8 (off), g12 (verify) and c9 with tas_editor_predict_grenades 0
	keep the pre-change hashes; c9 keeps bit 31 on tick 520 (the explosion box's 'also: grenade hit'); every nade blast line reads
	stable=0 and replay=0 in a Verify run; the Verify verdicts read as before (G12's kinds; c9g0 ends with the prediction at 270).
	PRINADE_ST0_BASE (a folder with the games' sections before this branch, as <out>/<label>/<variant>_pred.txt): the notice
	lines of every prediction equal its baseline's."""
	games = {"jump": cached_game(R, "jump", jump_variants()), "verify": cached_game(R, "verify", verify_variants()),
		"off": cached_game(R, "off", off_variants(), overrides={"tas_editor_predict_grenades": "0"}),
		"st0g0": cached_game(R, "st0g0", st0_off_variants(), overrides={"tas_editor_predict_grenades": "0"})}
	base = os.environ.get("PRINADE_ST0_BASE", "")
	for (label, v), want in sorted(ST0_HASHES.items()):
		fz = games[label].get(v + "_pred")
		got = fz.path[1] if (fz and fz.path) else None
		R.check(got == want, "st0 %s %s: path hash %s (pre-change %s)" % (label, v, got, want))
		if fz and base:
			p = os.path.join(base, label, v + "_pred.txt")
			if os.path.isfile(p):
				with open(p, "r", encoding="utf-8", errors="replace") as f:
					old = [l for l in f.read().splitlines() if NOTICE_LINE.match(l)]
				new = [l for l in fz.lines if NOTICE_LINE.match(l)]
				i = next((k for k in range(max(len(old), len(new))) if (old[k] if k < len(old) else None) != (new[k] if k < len(new) else None)), None)
				R.check(i is None, "st0 %s %s: notices equal the baseline's (%d / %d lines)%s" % (label, v, len(new), len(old), "" if i is None else
					": first difference %s / %s" % (new[i] if i < len(new) else "-", old[i] if i < len(old) else "-")))
	c9 = games["jump"].get("c9_pred")
	n520 = notices_at(c9, 520) if c9 else []
	R.check(any(n[1] == 0xC0000000 and "also: grenade hit" in n[3] for n in n520), "st0 c9 keeps bits=c0000000 on tick 520 (the explosion box): %s" % (
		[(hex(n[1]), n[3]) for n in n520] or "none"))
	for label, secs in sorted(games.items()):
		stable_fields_check(R, label, secs)
	vs = games["verify"]
	kinds = []
	for v, want in (("c9", "VERIFIED within"), ("c9z", "DIFFERS"), ("b2", None), ("b2z", None)):
		for n, s_ in lives_of(vs, v, ("real",)):
			vv, vb, jb = verify_of(s_)
			kind = (vv[0] + (" within" if vv and "within blast spread" in vv[2] else "")) if vv else None
			kinds.append("%s=%s" % (n, kind))
			if want:
				R.check(kind and kind.startswith(want), "st0 verify %s: %s (as before: %s)" % (n, vv, want))
			else:
				R.check(vv and "blast spread" not in vv[2] and vb and vb[0] == "0", "st0 verify %s: %s, verify_blast %s (as before: no blast words)" % (
					n, vv, vb and vb[0]))
	g0 = games["st0g0"]
	for n, s_ in lives_of(g0, "c9g0", ("real",)):
		vv = s_.verify
		R.check(vv and vv[0] == "VERIFIED" and vv[1] == "270", "st0 c9 with tas_editor_predict_grenades 0, %s: %s (as before: VERIFIED 270, the prediction ends "
			"at the item horizon)" % (n, vv))
	R.note("st0 verdict kinds: %s" % ", ".join(kinds))


# ---------------------------------------------------------------- st1
F1_HEAD = [(0, "nade"), (0, "pitch(85)"), (60, "type"), (150, "+zoom"), (152, "-zoom")]
ST1_RUNS = ["real", "real", "real", "pass", "pass"]


def st1_variants():
	def c(jump):
		return c_script(C_WALK + [(jump, "jump")], end=900)
	vs = [{"name": "c9", "text": c(521), "runs": list(ST1_RUNS)},
		{"name": "f1j", "text": c_script(F1_WALK + [(F1_JUMP_TICK, "jump")], end=900, head=F1_HEAD), "runs": list(ST1_RUNS), "fresh": True},
		{"name": "c8", "text": c(520), "runs": list(ST1_RUNS), "fresh": True},
		{"name": "c10", "text": c(522), "runs": list(ST1_RUNS), "fresh": True},
		{"name": "c7", "text": c(519), "runs": list(ST1_RUNS), "fresh": True},
		{"name": "c1s", "text": c_script([], end=900), "runs": list(ST1_RUNS), "fresh": True},
		{"name": "c1c", "text": c_script([(440, "+crouch"), (700, "-crouch")], end=900), "runs": list(ST1_RUNS), "fresh": True},
		# round 2 ruling 1: the walk onto the resting RGD5 puts the explosion between the inner and the mean box (G6b: 0.013 m above
		# the soles, under the inner box's floor)
		{"name": "u1s", "text": c_script(UNDER, end=901), "runs": ["real", "pass"], "pre": "tas_ignore_item_collision 1\n", "fresh": True}]
	return vs


def st1_cnpp_variants():
	return [{"name": "n9", "text": cnpp(timeline(C_HEAD + CNPP_WALK + [(CNPP_JUMP_TICK, "jump")], 900)), "runs": list(ST1_RUNS)}]


def st1_vanilla_variants():
	return [{"name": "c7", "text": c_script(C_WALK + [(519, "jump")], end=900), "runs": ["real", "real", "real"]}]


def jump_row(s_, w, hit, trace):
	"""The height of one run: the blast line's fields, the hit's elevation (dir, dirc, hdir decoded), peak vy, rise, apex, landing."""
	bl = blast_lines(s_, w)
	b = bl[0] if bl else {}
	hl = hit_lines(s_, w)
	js = jump_stats(trace, hit) if (trace and hit) else None
	try:
		dirv = [float(x) for x in b.get("dir", "").split()[:3]]
	except ValueError:
		dirv = None
	stop = impulse_stop(trace, hit) if (trace and hit) else None
	rise_stop = None
	if stop and trace and (hit - 1) in trace.rows and (stop - 1) in trace.rows:
		rise_stop = trace.rows[stop - 1]["pos"][1] - trace.rows[hit - 1]["pos"][1]
	return {"b": b, "hdir": hl[0][4] if hl else None, "elev": elev_of(dirv), "elev_dirc": elev_of(decode_dir(b.get("dirc"))),
		"elev_hdir": elev_of(decode_dir(hl[0][4])) if hl else None, "js": js, "stop": stop, "rise_stop": rise_stop,
		"v_hit": trace.rows[hit]["vel"] if (trace and trace.exists and hit in trace.rows) else None}


def fmt_range(r, f="%.4f"):
	return (f + ".." + f) % r if r else "-"


def st1_check(R, label, secs, v, vanilla=None):
	"""One script of st1 (stable): (a) the frozen blast line against every live one, hdir first; (b) bit for bit traces; (c) the
	verdicts; (d) the notices; (e) the height against the vanilla range."""
	fz = secs.get(v + "_pred")
	lives = lives_of(secs, v)
	if not fz or not lives:
		return R.check(False, "st1 %s: sections missing (prediction %s, live runs %d)" % (v, bool(fz), len(lives)))
	fb = (blast_lines(fz, "fz") or [{}])[0]
	fh = hit_lines(fz, "fz")
	hb = hit_bands(fz)
	hit = hb[0][0] if hb else (fh[0][0] if fh else None)
	keys = ("e", "dirc", "in", "centre", "power", "impulse")
	# (a)
	diffs, rows = [], []
	for n, s_ in lives:
		lb = (blast_lines(s_, "lv") or [{}])[0]
		lh = hit_lines(s_, "lv")
		d = [k for k in keys if lb.get(k) != fb.get(k)]
		if lb.get("stable") != "1" or fb.get("stable") != "1":
			d.append("stable %s/%s" % (fb.get("stable"), lb.get("stable")))
		if not lh or not fh or lh[0][4] != fh[0][4]:
			d.append("hdir %s/%s" % (fh[0][4] if fh else None, lh[0][4] if lh else None))
		if d:
			diffs.append("%s: %s" % (n, d))
	R.check(fb and not diffs, "st1 %s (a): frozen e=%s dirc=%s in=%s hdir=%s centre=%s power=%s impulse=%s stable=%s; every live line equal (%d runs) %s" % (
		v, fb.get("e"), fb.get("dirc"), fb.get("in"), fh[0][4] if fh else None, fb.get("centre"), fb.get("power"), fb.get("impulse"),
		fb.get("stable"), len(lives), diffs or ""))
	# (b)
	js_p = jump_stats(fz.trace, hit) if hit else None
	end = (js_p or {}).get("land") or (hit + 90 if hit else 0)
	# n9: the whole trace (design 2026-12-11-tas-cnpp-pipe-climb, Part B: with the switch 1 the launch counts the actor's own steps,
	# the NPC RPG-7 spawn's side steps no longer end it at hit + 27)
	t1 = (max(fz.trace.rows) if (fz.trace and fz.trace.rows) else end) if v == "n9" else end
	bm = explode_box_moved(fz)
	ex_t = bm[0][0] if bm else None
	parts, ok_b, ok_ex = [], bool(fz.trace and fz.trace.exists), True
	for n, s_ in lives:
		d = trace_first_diff(fz.trace, s_.trace, 0, t1)
		full = trace_first_diff(fz.trace, s_.trace, 0, max(fz.trace.rows) if fz.trace and fz.trace.rows else 0)
		ex_eq = bool(ex_t is not None and fz.trace and s_.trace and fz.trace.rows.get(ex_t) and s_.trace.rows.get(ex_t)
			and fz.trace.rows[ex_t]["raw"][1:] == s_.trace.rows[ex_t]["raw"][1:])
		ok_ex = ok_ex and ex_eq
		ok_b = ok_b and bool(d) and d["first"] is None
		parts.append("%s: to %d first diff %s %s (max pos %.6f vel %.6f); whole trace first diff %s %s (max pos %.4f vel %.4f); explosion tick %s %s" % (n, t1,
			d and d["first"], d and d["fields"][:4], d["pos_max"] if d else -1, d["vel_max"] if d else -1, full and full["first"], full and full["fields"][:3],
			full["pos_max"] if full else -1, full["vel_max"] if full else -1, ex_t, "bit-equal" if ex_eq else "DIFFERS"))
	# live against live
	ll = []
	for i in range(len(lives)):
		for j in range(i + 1, len(lives)):
			d = trace_first_diff(lives[i][1].trace, lives[j][1].trace, 0, t1)
			ll.append("%s/%s %s" % (lives[i][0][len(v) + 1:], lives[j][0][len(v) + 1:], d and d["first"]))
	R.check(ok_b and ok_ex, "st1 %s (b): box_moved %s; predicted path against every live trace bit for bit to tick %d%s: %s; live against live first diffs %s" % (
		v, bm, t1, " (the whole trace)" if v == "n9" else " (the landing)", "; ".join(parts), ", ".join(ll)))
	# round 2 ruling 6 of design 2026-12-11-tas-cnpp-pipe-climb: the launch end per world (Part B's proof)
	R.note("st1 %s launch end (tick, own, world, own_steps): frozen %s; %s" % (v, launch_ends(fz, "fz"), "; ".join("%s %s" % (n, launch_ends(s_, "lv"))
		for n, s_ in lives)))
	if ex_t is not None and not ok_ex:
		for n, s_ in lives:
			a, b = fz.trace.rows.get(ex_t), s_.trace.rows.get(ex_t) if s_.trace else None
			R.note("st1 %s explosion tick %d sample pred %s live %s %s" % (v, ex_t, a and " ".join(a["raw"]), n, b and " ".join(b["raw"])))
	# (c)
	vparts, ok_c = [], True
	for n, s_ in lives:
		vv, vb, jb = verify_of(s_)
		ok = bool(vv and vb) and vv[0] == "VERIFIED" and "within blast spread" not in vv[2] and vb[0] == "0" and not jb
		ok_c = ok_c and ok
		vparts.append("%s %s %s %s blast=%s judge=%d" % (n, vv and vv[0], vv and vv[1], vv and vv[2][:60], vb and vb[0], len(jb)))
	R.check(ok_c, "st1 %s (c): %s" % (v, "; ".join(vparts)))
	# (d)
	exact = [x for x in notices_at(fz, hit, NOTICE_BLAST) if "exact with tas_grenade_stable 1" in x[3]] if hit else []
	b31 = [(x[0], hex(x[1])) for x in fz.notices if x[1] & NOTICE_BLAST_HIT]
	b25 = [(x[0], x[3][:60]) for x in fz.notices if x[1] & NOTICE_NOT_PREDICTED]
	boom = notices_at(fz, ex_t) if ex_t is not None else []
	R.check(exact and not b31 and not b25, "st1 %s (d): hit %s mark %s; bit 31 %s; bit 25 %s; explosion tick %s %s" % (v, hit, exact[0][3] if exact else "none",
		b31 or "none", b25 or "none", ex_t, [(hex(x[1]), x[3]) for x in boom]))
	# (e)
	van = vanilla or VANILLA.get(v)
	pr = jump_row(fz, "fz", hit, fz.trace)
	R.note("st1 %s prediction: effect %s vanilla %s elev %.2f (dirc %.2f, hdir %.2f) peak %.4f rise %.4f apex %s at %s landing %s" % (v, pr["b"].get("effect"),
		pr["b"].get("vanilla"), pr["elev"] or -1, pr["elev_dirc"] or -1, pr["elev_hdir"] or -1, (pr["js"] or {}).get("vy", -1), (pr["js"] or {}).get("rise", -1),
		fmt3((pr["js"] or {}).get("apex_pos")), (pr["js"] or {}).get("apex"), (pr["js"] or {}).get("land")))
	timing = ST_TIMING.get(v, "none")
	ok_e, rows = True, []
	for n, s_ in lives:
		r = jump_row(s_, "lv", hit, s_.trace)
		js = r["js"] or {}
		rows.append((n, r))
		R.note("st1 %s %s: effect %s vanilla= %s elev %.2f (dirc %.2f, hdir %.2f) peak %.4f rise %.4f%s apex %s at %s landing %s; vanilla range peak %s rise %s "
			"apex x %s landing %s elev %s" % (v, n, r["b"].get("effect"), r["b"].get("vanilla"), r["elev"] or -1, r["elev_dirc"] or -1, r["elev_hdir"] or -1,
			js.get("vy", -1), js.get("rise", -1), (" rise to the impulse stop %d %.4f" % (r["stop"], r["rise_stop"])) if r["rise_stop"] is not None else "",
			fmt3(js.get("apex_pos")), js.get("apex"), js.get("land"), fmt_range(van and van.get("vy")), fmt_range(van and van.get("rise")),
			fmt_range(van and van.get("apex_x"), "%.3f"), fmt_range(van and van.get("land"), "%d"), fmt_range(van and van.get("elev"), "%.2f")))
		if timing == "hit" and van:
			ok_e = ok_e and js.get("vy", -1) >= van["vy"][1] - 0.001 and js.get("rise", -1) >= van["rise"][1] - 0.001
		elif timing == "late" and van:
			ok_e = ok_e and js.get("vy", -1) >= van["vy"][1] and js.get("rise", -1) >= van["rise"][1]
	if timing in ("hit", "late"):
		R.check(ok_e and rows, "st1 %s (e) %s: every live run's peak and rise at least vanilla's largest%s (%s / %s): %s" % (v, "jump on the hit tick" if timing == "hit"
			else "late jump", " less 1 mm" if timing == "hit" else "", van["vy"][1], van["rise"][1], ", ".join("%s %.4f/%.4f" % (n, (r["js"] or {}).get("vy", -1),
			(r["js"] or {}).get("rise", -1)) for n, r in rows)))
	elif timing == "early":
		xz = [(n, r["v_hit"]) for n, r in rows]
		R.note("st1 %s (e) jump before the hit (reported, not judged): peaks %s against vanilla %s; velocity on the hit tick %s (x and z 0 = the downward "
			"direction: %s)" % (v, ["%.4f" % (r["js"] or {}).get("vy", -1) for n, r in rows], fmt_range(van and van.get("vy")),
			[(n, fmt3(x)) for n, x in xz], all(x and abs(x[0]) < 1e-3 and abs(x[2]) < 1e-3 for n, x in xz)))
	elif timing == "pre":
		R.note("st1 %s (e) the jump two ticks before the hit (reported, not judged; it does not take off and launches as a late jump, spec 10.8): "
			"peaks %s against its vanilla runs %s" % (v, ["%.4f" % (r["js"] or {}).get("vy", -1) for n, r in rows], fmt_range(van and van.get("vy"))))
	if v == "f1j":
		lands = [(r["js"] or {}).get("land") for n, r in rows]
		R.note("st1 f1j: landing ticks %s: %s (vanilla 565/566 on the ledge, 581/588 when it misses it)" % (lands,
			"the ledge is reached" if all(x in (565, 566) for x in lands) else "NOT always on the ledge"))
	return rows


def step_st1(R):
	"""st1 (stable): the eight scripts' frozen hit equals every live run's, the paths are bit-equal, Verify is a plain VERIFIED, the
	mark says exact, no bit 31 or 25, the height per timing; c7's vanilla runs (switch 0) as its baseline; u1s: round 2 ruling 1."""
	secs = cached_game(R, "st1", st1_variants(), overrides=STABLE)
	van = cached_game(R, "st1v", st1_vanilla_variants())
	c7 = []
	for n, s_ in lives_of(van, "c7", ("real",)):
		ht = hit_ticks(s_, "lv")
		r = jump_row(s_, "lv", ht[0], s_.trace) if ht else None
		if r and r["js"]:
			c7.append(r)
			R.note("st1 c7 vanilla %s: effect %s elev %.2f peak %.4f rise %.4f apex %s landing %s velocity on the hit tick %s" % (n, r["b"].get("effect"), r["elev"] or -1,
				r["js"]["vy"], r["js"]["rise"], fmt3(r["js"]["apex_pos"]), r["js"]["land"], fmt3(r["v_hit"])))
	c7v = {"timing": "pre", "vy": (min(r["js"]["vy"] for r in c7), max(r["js"]["vy"] for r in c7)),
		"rise": (min(r["js"]["rise"] for r in c7), max(r["js"]["rise"] for r in c7)),
		"apex_x": (min(r["js"]["apex_pos"][0] for r in c7), max(r["js"]["apex_pos"][0] for r in c7)),
		"land": (min(r["js"]["land"] or 0 for r in c7), max(r["js"]["land"] or 0 for r in c7)),
		"elev": (min(r["elev"] for r in c7), max(r["elev"] for r in c7))} if c7 else None
	blast = disk_game(R, "blast")
	c1v = {}
	for v in ("c1b", "c1c"):
		rs = []
		for n, s_ in lives_of(blast, v, ("real",)):
			ht = hit_ticks(s_, "lv")
			js = jump_stats(s_.trace, ht[0]) if ht else None
			if js:
				rs.append(js)
		if rs:
			c1v["c1s" if v == "c1b" else "c1c"] = {"timing": "none", "vy": (min(x["vy"] for x in rs), max(x["vy"] for x in rs)),
				"rise": (min(x["rise"] for x in rs), max(x["rise"] for x in rs)), "apex_x": (min(x["apex_pos"][0] for x in rs), max(x["apex_pos"][0] for x in rs)),
				"land": (min(x["land"] or 0 for x in rs), max(x["land"] or 0 for x in rs))}
	for v in ("c9", "f1j", "c8", "c10", "c7", "c1s", "c1c"):
		st1_check(R, "st1", secs, v, c7v if v == "c7" else c1v.get(v))
	cn = cached_game(R, "st1n", st1_cnpp_variants(), overrides=STABLE, save=CNPP_SAVE)
	st1_check(R, "st1n", cn, "n9")
	# round 2 ruling 1: a place between the inner and the mean box
	fz = secs.get("u1s_pred")
	if fz:
		fb = (blast_lines(fz, "fz") or [{}])[0]
		try:
			local = [float(x) for x in fb.get("local", "").split()[:3]]
		except ValueError:
			local = None
		cls = box_class(local)
		lv = [(n, (blast_lines(s_, "lv") or [{}])[0]) for n, s_ in lives_of(secs, "u1s")]
		eq = all(b.get("e") == fb.get("e") and b.get("dirc") == fb.get("dirc") for n, b in lv)
		eff = hexf(fb.get("e", "0")) if fb.get("e") else None
		R.check(lv and eq and (cls != "mean" or (eff is not None and eff >= 1.0)), "st1 u1s (round 2 ruling 1): explosion local %s (%s box), frozen effect %s e=%s "
			"inside=%s; live %s; %s" % (fmt3(local), cls, fb.get("effect"), fb.get("e"), fb.get("inside"), ["%s e=%s dirc=%s local=%s" % (n, b.get("e"), b.get("dirc"),
			b.get("local")) for n, b in lv], "a place between the inner and the mean box: the grid maximum, at least 1" if cls == "mean" else
			"not between the inner and the mean box"))


# ---------------------------------------------------------------- st2
def st2_after(first_person=False):
	cam = "tas_editor_cam first\n@wait_frames 5\n" if first_person else ""
	return [("v0", VERIFY_LIVE), ("adv", cam + ADVANCE % 560 + "@wait_ms 2000\n@wait editor edit\n"), ("v1", VERIFY_LIVE), ("v2", VERIFY_LIVE), ("v3", VERIFY_LIVE),
		("sk", "tas_editor_seek 600\n" + SETTLE), ("rs", "tas_editor_reset\n" + SETTLE + "@wait_ms 1500\n@wait editor edit\n"),
		("sb", "tas_editor_seek 300\n" + SETTLE + "tas_editor_seek 100000\n" + SETTLE)]


def st2_games():
	c9 = c_script(C_WALK + [(521, "jump")], end=900)
	n9 = cnpp(timeline(C_HEAD + CNPP_WALK + [(CNPP_JUMP_TICK, "jump")], 900))
	return [("st2c00", c9, {"tas_grenade_stable": "0", "tas_editor_predict_grenades": "0"}, PRI_SAVE, False, 0),
		("st2c01", c9, {"tas_grenade_stable": "0", "tas_editor_predict_grenades": "1"}, PRI_SAVE, False, 0),
		("st2c10", c9, {"tas_grenade_stable": "1", "tas_editor_predict_grenades": "0"}, PRI_SAVE, False, 1),
		("st2c11", c9, {"tas_grenade_stable": "1", "tas_editor_predict_grenades": "1"}, PRI_SAVE, False, 1),
		("st2n0", n9, {"tas_grenade_stable": "0", "tas_editor_predict_grenades": "1"}, CNPP_SAVE, False, 0),
		("st2n1", n9, {"tas_grenade_stable": "1", "tas_editor_predict_grenades": "1"}, CNPP_SAVE, False, 1),
		# round 2 ruling 3: an advance with the editor's first-person camera selected
		("st2f01", c9, {"tas_grenade_stable": "0", "tas_editor_predict_grenades": "1"}, PRI_SAVE, True, 0)]


def st2_check(R, label, secs, stable, grenades, cnpp_game):
	v = "a"
	order = ["pred", "v0", "adv", "v1", "v2", "v3", "sk", "rs", "sb"]
	ss = [(k, secs.get("%s_%s" % (v, k))) for k in order]
	missing = [k for k, s_ in ss if s_ is None]
	if missing:
		return R.check(False, "st2 %s: sections missing %s" % (label, missing))
	S = dict(ss)
	allines = [l for k, s_ in ss for l in s_.lines]
	stale = [l for l in allines if "stale:" in l or "re-run differs" in l]
	statuses = sorted(set(s_.path[2] for k, s_ in ss if s_.path))
	paths = [(k, s_.path[1], s_.path[2]) for k, s_ in ss if s_.path]
	hit = 521
	# the advance's own blast line
	ab = [b for b in blast_lines(S["adv"], "lv")]
	adv_rec = [x for x in live_blast_logs(S["adv"]) if x[2] == "recorded"]
	a0 = ab[0] if ab else {}
	# every re-run after the advance
	reruns, verify_lines, replayed, spawn = [], [], [], []
	for k in ("v1", "v2", "v3", "sk", "rs", "sb"):
		for b in blast_lines(S[k], "lv"):
			if b.get("replay") == "0":
				verify_lines.append((k, b))
			else:
				reruns.append((k, b))
		replayed += [(k, x) for x in live_blast_logs(S[k]) if x[2] == "replayed"]
	for k, s_ in ss:
		for b in blast_lines(s_, "lv"):
			if b.get("box", "").startswith(SPAWN_BOX):
				spawn.append((k, b.get("box")))
	bad_rerun = [(k, b.get("replay"), b.get("e"), b.get("dirc")) for k, b in reruns if b.get("replay") != "2" or b.get("e") != a0.get("e") or b.get("dirc") != a0.get("dirc")]
	fallback = [(k, x[3]) for k, x in replayed if x[3]]
	differs_stable = [l for l in allines if STABLE_DIFFERS in l]
	identical = {k: [l for l in S[k].lines if l.startswith("[tas_editor] re-run identical")] for k in ("v1", "v2", "v3")}
	# CNPP (round 2 ruling 4): a re-run difference at or after hit + 27 is reported, not failed; with the switch 0 only (design
	# 2026-12-11-tas-cnpp-pipe-climb, Part B: with the switch 1 the launch counts the actor's own steps)
	late = []
	if cnpp_game and not stable:
		for l in stale:
			m = re.search(r"at tick (\d+)", l)
			if m and int(m.group(1)) >= hit + 27:
				late.append(l)
	hard_stale = [l for l in stale if l not in late]
	ok = (not hard_stale and "STALE" not in statuses and a0 and a0.get("replay") == "1" and len(adv_rec) == 1 and reruns and not bad_rerun
		and len(replayed) == len(reruns) and not spawn and (not stable or not differs_stable) and all(identical[k] for k in identical))
	if not stable:
		ok = ok and (a0.get("height") or 0) > 1.5
	R.check(ok, "st2 %s (stable %d, grenades %d): stale/differs %s%s; statuses %s; advance blast box %s (height %s) replay=%s e=%s dirc=%s, recorded lines %d; "
		"re-runs %d (replay=2 with the advance's e and dirc: %s), replayed lines %d, fallback %s; spawn box %s; stable differs %s; re-run identical %s" % (label, stable,
		grenades, hard_stale[:2] or "none", (" (CNPP after hit + 27, reported: %s)" % late[:2]) if late else "", statuses, a0.get("box"), "%.4f" % a0["height"] if a0.get("height")
		else None, a0.get("replay"), a0.get("e"), a0.get("dirc"), len(adv_rec), len(reruns), bad_rerun or "all", len(replayed), fallback or "none", spawn or "none",
		len(differs_stable), {k: len(x) for k, x in identical.items()}))
	R.note("st2 %s paths %s" % (label, paths))
	for k, b in verify_lines:
		R.note("st2 %s %s Verify live blast: e=%s dirc=%s effect=%s box %s" % (label, k, b.get("e"), b.get("dirc"), b.get("effect"), b.get("box")))
	for l in late:
		R.note("st2 %s CNPP re-run difference after hit + 27 (NPC fire): %s" % (label, l))
	# verdicts of the Verify runs after the advance
	vparts, vok = [], True
	for k in ("v1", "v2", "v3"):
		vv = S[k].verify
		judge = [l for l in S[k].lines if l.startswith("[tas_editor] live judge")]
		if stable:
			good = vv and vv[0] == "VERIFIED" and "within blast spread" not in vv[2]
		elif grenades:
			good = vv and ((vv[0] == "VERIFIED" and "within blast spread" in vv[2]) or vv[0] == "DIFFERS")
		else:
			good = vv and vv[0] == "DIFFERS" and abs(int(vv[1]) - hit) <= 1
		if cnpp_game and not stable and vv and vv[0] == "DIFFERS" and int(vv[1]) >= hit + 27:
			good = True
		vok = vok and bool(good)
		vparts.append("%s %s %s %s" % (k, vv and vv[0], vv and vv[1], vv and vv[2][:110]))
	R.check(vok, "st2 %s verdicts: %s" % (label, "; ".join(vparts)))
	R.note("st2 %s launch end (tick, own, world, own_steps): %s" % (label, "; ".join("%s fz %s lv %s" % (k, launch_ends(S[k], "fz"), launch_ends(S[k], "lv"))
		for k in order)))
	left = [l for l in S["sb"].lines if "the advanced world was left" in l]
	pred_hash = S["pred"].path[1] if S["pred"].path else None
	R.check(left and S["sb"].path and S["sb"].path[1] == pred_hash, "st2 %s seek 300: %s; path %s (the prediction %s)" % (label, left[:1] or "no leave line",
		S["sb"].path and S["sb"].path[1], pred_hash))


def step_st2(R):
	"""st2: the advance through the blast at the four switch combinations (c9) and on CNPP (n9, grenades 1), plus one advance with
	the first-person camera: prediction; a first-person Verify; tas_editor_advance tick 560; Verify x3; seek 600; a reset; then a
	seek to 300 (before the epoch)."""
	for label, text, ov, save, fp, stable in st2_games():
		secs = cached_game(R, label, [{"name": "a", "text": text, "runs": [], "after": st2_after(fp)}], overrides=ov, save=save)
		st2_check(R, label, secs, stable, int(ov.get("tas_editor_predict_grenades", "1")), save == CNPP_SAVE)


# ---------------------------------------------------------------- st3
def st3_after():
	sw = lambda x: "tas_grenade_stable %d\n" % x + SETTLE + "@wait_ms 2000\n@wait editor edit\n"
	return [("on", sw(1)), ("off", sw(0)), ("adv", ADVANCE % 560 + "@wait_ms 2000\n@wait editor edit\n"), ("advon", sw(1)), ("advoff", sw(0)),
		("live", "tas_editor_live realtime\n@wait editor live\n@wait_ms 300\ntas_grenade_stable 1\n@wait editor edit\n@wait_ms 1500\n@wait editor edit\n"
			"@wait_ms 2000\n@wait editor edit\n"),
		("save", "tas_editor_verify_on_save 0\ntas_editor_save\n@wait_frames 5\n@wait editor edit\n@wait_ms 1000\n@wait editor edit\n")]


def step_st3(R):
	"""st3: the switch typed in an open session: (i) in Edit (on, off), (ii) in an advanced world (advon, advoff), (iii) during a Verify
	live run (live), (iv) the saved project's start_env (save; the game keeps the project file as <out>/st3/project.ltx)."""
	c9 = c_script(C_WALK + [(521, "jump")], end=900)
	secs = cached_game(R, "st3", [{"name": "s", "text": c9, "runs": [], "after": st3_after()}])
	S = {k: secs.get("s_" + k) for k in ("pred", "on", "off", "adv", "advon", "advoff", "live", "save")}
	if any(x is None for x in S.values()):
		return R.check(False, "st3: sections missing %s" % [k for k, x in S.items() if x is None])
	h0 = S["pred"].path and S["pred"].path[1]
	def exact(s_):
		return [x[0] for x in s_.notices if x[1] & NOTICE_BLAST and "exact with tas_grenade_stable 1" in x[3]]
	def has(s_, text):
		return [l for l in s_.lines if text in l]
	on, off = S["on"], S["off"]
	R.check(has(on, "[tas_editor] tas_grenade_stable 1: the path is simulated anew from a reload") and has(on, "[tas_editor] grenade stable=1 (tas_grenade_stable)")
		and exact(on) and on.verify and on.verify[0] == "NEVER" and on.path and on.path[1] != h0,
		"st3 (i) typed 1 in Edit: the reload line %s, grenade stable=1 %s, exact mark at %s, verify %s, hash %s (with 0 %s)" % (bool(has(on, "simulated anew")),
		bool(has(on, "grenade stable=1")), exact(on), on.verify and on.verify[0], on.path and on.path[1], h0))
	R.check(has(off, "[tas_editor] tas_grenade_stable 0: the path is simulated anew from a reload") and off.path and off.path[1] == h0,
		"st3 (i) typed 0 again: hash %s (the old %s)" % (off.path and off.path[1], h0))
	ck = [l for l in on.lines if "checkpoint" in l.lower()][:3]
	R.note("st3 (i) checkpoint lines at the switch: %s" % ck)
	a1, a0 = S["advon"], S["advoff"]
	R.check(has(a1, "the advanced world was left: tas_grenade_stable changed") and exact(a1) and a1.path and a1.path[1] == (on.path and on.path[1]),
		"st3 (ii) typed 1 in an advanced world: %s; exact mark %s; hash %s (stable %s)" % (has(a1, "the advanced world was left")[:1], exact(a1), a1.path and a1.path[1],
		on.path and on.path[1]))
	R.note("st3 (ii) typed 0 again: hash %s; %s" % (a0.path and a0.path[1], has(a0, "simulated anew")[:1] or has(a0, "advanced world")[:1]))
	lv = S["live"]
	env = [l for l in lv.lines if l.startswith("[tas_editor] start env:")]
	R.check(has(lv, "[tas_editor] live run not judged: tas_grenade_stable is 1, the path was made with 0")
		and has(lv, "[tas_editor] tas_grenade_stable 1: the path is recorded anew by this reload") and exact(lv) and lv.verify and lv.verify[0] == "NEVER"
		and env and re.search(r"(^| )tas_grenade_stable=on( |$)", env[-1].rstrip()),
		"st3 (iii) typed 1 during a Verify live run: not judged %s; recorded anew %s; exact mark %s; verify %s; start env %s" % (bool(has(lv, "live run not judged")),
		bool(has(lv, "recorded anew by this reload")), exact(lv), lv.verify and lv.verify[0], env[-1][-60:] if env else "none"))
	proj = os.path.join(R.out, "st3", "project.ltx")
	text = ""
	if os.path.isfile(proj):
		with open(proj, "r", encoding="latin-1") as f:
			text = f.read()
	m = re.search(r"^\s*start_env\s*=\s*(.*?)\s*$", text, re.M)
	R.check(m and re.search(r"(^| )tas_grenade_stable=on( |$)", m.group(1)), "st3 (iv) the saved project's start_env: %s" % (m.group(1) if m else "none (project %s)" % (
		"kept" if text else "missing")))


# ---------------------------------------------------------------- st4
# The RGD5 of the zoom tap rests 1.53 m ahead (33.384 -2.215 -290.171); the actor turns away (yaw(104.5): x = sin, z = cos faces from
# the grenade) and runs from 290 to ST4_STOP (about 3.45 m/s): at the explosion (522/523) it stands 7 to 10 m away on open ground,
# the direct band of the RGD5's fragments (6.6 to 15 m). T4's probe (pass pace): stop 340 3.1 m, 380 4.6 m, 420 6.0 m, 460 7.4 m.
ST4_STOP = int(os.environ.get("PRINADE_ST4_STOP", "500"))


def st4_text(stop):
	return c_script([(285, "yaw(104.5)"), (290, "+forward"), (stop, "-forward")], end=900)


def st4_check(R, label, secs, v, stable):
	fz = secs.get(v + "_pred")
	lives = lives_of(secs, v, ("real",))
	frag, info = 0, []
	for n, s_ in lives:
		ex = explode_line(s_, "lv")
		pos = s_.trace.pos(ex[0]) if (ex and s_.trace) else None
		d = dist(ex[2], pos) if (ex and pos) else None
		hits = [e for t, s2, e in nade_lines(s_, "lv") if s2 == "hitline" and "grenade fragment" in e.body]
		frag += len(hits)
		info.append("%s %s m %d" % (n, "%.2f" % d if d is not None else "?", len(hits)))
	boom = [x for x in fz.notices if x[1] & NOTICE_BLAST and "explodes" in x[3]] if fz else []
	sentence = boom[0][3] if boom else "none"
	if stable:
		R.check(lives and frag == 0 and "cannot hit the actor" in sentence, "st4 %s (stable): own fragment hits %d over %d runs (distance at the explosion, hits: %s); "
			"boom mark: %s" % (label, frag, len(lives), ", ".join(info), sentence))
	else:
		R.note("st4 %s (switch 0): own fragment hits %d over %d runs (%s); boom mark: %s" % (label, frag, len(lives), ", ".join(info), sentence))
	return frag


def step_st4(R):
	"""st4: the actor 7 to 10 m from its exploding RGD5 on open ground, live real x10 with the switch 0 and x10 with 1."""
	text = st4_text(ST4_STOP)
	g0 = cached_game(R, "st4o", [{"name": "f", "text": text, "runs": ["real"] * 10}])
	g1 = cached_game(R, "st4s", [{"name": "f", "text": text, "runs": ["real"] * 10}], overrides=STABLE)
	n0 = st4_check(R, "st4o", g0, "f", False)
	st4_check(R, "st4s", g1, "f", True)
	if not n0:
		R.note("st4: the switch 0 gave no own-fragment hit in 10 runs: the rule could not be shown to act (its fragment lines are above)")


# ---------------------------------------------------------------- st5
# The true run through a real arrival (pri_reload_boot step c): the menu load of prepripos (Radar before the changer to Pripyat),
# regen standing, levelchange and @move_to exit_to_pripyat_01; change_level writes the arrival autosave, Pripyat loads from it and
# the project's level_reload script autostarts certified with the soft reload, as the editor's soft reload boot does. The arrival
# reaches pristart's spot, but not pristart's actor: pristart (the user's) holds 15 items with the F1, the arrival from prepripos 11
# and no F1 (the start check: "start actor differs ... items 11, editor 15"), so the hands are empty at the blast and the stable
# blast takes the empty-hands band. st5 therefore predicts on the arrival's own autosave (kept by a first true run, "st5a").
PRI_DIR = os.environ.get("PRINADE_PRI_DIR", os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri"))
PRI_BASE = "tas_test_pribase"
PRI_ARRIVE = "tas_test_priarrive"
PRI_CHANGER = "382.296 -32.787 162.178"		# exit_to_pripyat_01 on l10_radar (prepripos.sav), half a metre above its point
RUN_CHECK = re.compile(r"^(?:\[tas_replayer\] |! )run check(?! hud)")
START_DIFF = re.compile(r"^! start (world|actor|env) differs")


def true_arrival(R, label, text, overrides=None, regen_ms=30000, keep_autosave=False):
	"""One true run of text through the Radar->Pripyat arrival: (Section of the run's lines, all log lines). keep_autosave: the
	arrival autosave is kept as <out>/<label>/PRI_ARRIVE.sav (+ .dds)."""
	h = R.h
	R.install(text, PRI_SAVE)
	for ext in (".sav", ".dds"):
		src = os.path.join(PRI_DIR, "prepripos" + ext)
		if os.path.isfile(src):
			target = os.path.join(R.saves, PRI_BASE + ext)
			shutil.copyfile(src, target)
			if target not in h._added_files:
				h._added_files.append(target)
			R.installed.append(target)
	n = "prinade_" + label
	h.keep_trace(n, "stale")
	body = ("start server(%s/single/alife/load) client(localhost)\n@wait_level\n@wait_ms 2000\n" % PRI_BASE
		+ "@timeout %d\n@wait_ms %d\n" % (regen_ms // 1000 + 120, regen_ms)
		+ "@timeout 600\ntas_replayer_exec \"levelchange(1);waitPH(30000);\"\n@move_to %s\n@wait_script\n" % PRI_CHANGER
		+ "tas_trace %s\n@wait_script_start\n@timeout 200\n@wait_script_actor\n@wait_frames 10\n" % n)
	t = "@log prinade test begin\n@timeout 600\n@wait_menu\n" + Runner.sec(label, body) + "@log prinade test end\n@flush\nquit\n"
	test = "prinade_" + label
	h.install_test(test, t)
	vals = dict(R.values)
	vals.update(overrides or {})
	h.write_config(vals, test)
	h.EXTRA_FLAGS[:] = ["-tas_test"]
	r = h.run_game(timeout_s=1800)
	R.games += 1
	gdir = os.path.join(R.out, label)
	os.makedirs(gdir, exist_ok=True)
	if r.log_copy and os.path.isfile(r.log_copy):
		shutil.copyfile(r.log_copy, os.path.join(gdir, "game.log"))
	problem = h.run_problem(r)
	R.note("game %s: %.1f s, problem: %s" % (label, r.seconds, problem or "none"))
	R.check(not problem, "game %s: %s" % (label, problem or "ended normally"))
	lines, cur = [], False
	for l in r.log_lines:
		m = SEC_LINE.match(l)
		if m:
			cur = m.group(2) == "begin"
			continue
		if cur:
			lines.append(l)
	with open(os.path.join(gdir, label + ".txt"), "w", encoding="utf-8") as f:
		f.write("\n".join(lines) + "\n")
	kept = h.keep_trace(n, NAME)
	target = None
	if os.path.isfile(kept):
		target = os.path.join(gdir, "trace_" + label + ".txt")
		shutil.move(kept, target)
	if keep_autosave:
		auto = os.environ.get("USERNAME", "").lower() + "_autosave"
		for ext in (".sav", ".dds"):
			p = os.path.join(R.saves, auto + ext)
			if os.path.isfile(p):
				shutil.copyfile(p, os.path.join(gdir, PRI_ARRIVE + ext))
	R.clear()
	R.remove_private()
	return Section(label, lines, target), r.log_lines


def st5_true_check(R, label, sec, log, fz, stable, keys=True):
	"""keys: the project carries the editor's start and run keys (the start check is silent, the run check verified)."""
	fb = (blast_lines(fz, "fz") or [{}])[0]
	fh = hit_lines(fz, "fz")
	tb = (blast_lines(sec, "tr") or [{}])[0]
	th = hit_lines(sec, "tr")
	rc = [l for l in log if RUN_CHECK.match(l)]
	sd = [l for l in log if START_DIFF.match(l)]
	reload_ = [l for l in log if l.startswith("[tas_replayer] level_reload:")]
	d = trace_first_diff(fz.trace, sec.trace, 0, max(fz.trace.rows) if fz.trace and fz.trace.rows else 0) if sec.trace else None
	R.note("st5 %s: soft reload lines %s; start check %s; run check %s; blast item=%s" % (label, reload_[:2], sd[:3] or "none", rc[:2] or "none",
		tb.get("item")))
	if stable:
		same = bool(tb) and all(tb.get(k) == fb.get(k) for k in ("e", "dirc", "in", "centre", "power", "impulse")) and tb.get("stable") == "1" \
			and bool(th and fh) and th[0][4] == fh[0][4]
		return R.check(same and d and d["first"] is None and (not keys or (any("equal to the editor's path" in l for l in rc) and not sd)),
			"st5 %s (switch 1): true blast e=%s dirc=%s in=%s hdir=%s (editor %s %s %s %s); trace against the prediction first diff %s %s over %s rows "
			"(max pos %s); start check %s; run check %s" % (label, tb.get("e"), tb.get("dirc"), tb.get("in"), th[0][4] if th else None, fb.get("e"),
			fb.get("dirc"), fb.get("in"), fh[0][4] if fh else None, d and d["first"], d and d["fields"][:3], d and d["n"], d and "%.4f" % d["pos_max"],
			sd or "none", rc or "none"))
	return R.check(any("tas_grenade_stable off, editor on" in l for l in sd), "st5 %s (switch 0): start check %s" % (label, sd or "none"))


def step_st5(R):
	"""st5 (not in the default list): "st5a" a true arrival of c9 (switch 1) keeps the arrival autosave; "st5e" c9 on that autosave
	(save_name PRI_ARRIVE) predicted, verified and saved with the switch 1; the saved project replayed outside the editor twice
	through the real arrival with the switch 1 ("st5t0", "st5t1"): the nade blast fields equal the editor's, the start check is
	silent, the run check's verified line, the trace equals the prediction; then once with the switch 0 ("st5z"): the start check
	names the switch."""
	cells = timeline(C_HEAD + C_WALK + [(521, "jump")], 900)
	sec_a, log_a = true_arrival(R, "st5a", pri(cells), STABLE, keep_autosave=True)
	arrival = os.path.join(R.out, "st5a")
	if not os.path.isfile(os.path.join(arrival, PRI_ARRIVE + ".sav")):
		return R.check(False, "st5: the arrival left no autosave")
	text = HEAD % ("l11_pripyat", PRI_ZONE, PRI_ARRIVE) + cells.strip() + "\n"
	secs = cached_game(R, "st5e", [{"name": "e", "text": text, "runs": ["real"], "after": [("save", "tas_editor_save\n@wait_frames 5\n@wait editor edit\n"
		"@wait_ms 1000\n@wait editor edit\n")]}], overrides=STABLE, save=PRI_ARRIVE, save_dir=arrival)
	fz, lv = secs.get("e_pred"), secs.get("e_real0")
	proj = os.path.join(R.out, "st5e", "project.ltx")
	if not fz or not os.path.isfile(proj):
		return R.check(False, "st5: the editor game left no prediction or no saved project")
	sr = [l for l in fz.lines + (secs.get("_log") or []) if l.startswith("[tas_editor] soft reload boot: project save")]
	with open(proj, "r", encoding="latin-1", newline="") as f:
		ptext = f.read()
	keys = dict((m.group(1), m.group(2)) for m in re.finditer(r"^\s*(verified_hash|start_env|run_hash)\s*=\s*(.*?)\s*$", ptext, re.M))
	R.note("st5 editor on the arrival autosave: %s; path %s; verify %s; saved keys %s" % (sr[:1] or "no soft reload line", fz.path and fz.path[1],
		lv and lv.verify, keys))
	# the first arrival ran the plain script (no start keys): its blast against the editor's
	st5_true_check(R, "st5a", sec_a, log_a, fz, True, keys=False)
	for label, ov in (("st5t0", STABLE), ("st5t1", STABLE), ("st5z", {"tas_grenade_stable": "0"})):
		sec, log = true_arrival(R, label, ptext, ov)
		st5_true_check(R, label, sec, log, fz, ov is STABLE)


# ------------------------------------------------------------------------------------------------------------ b6 (primain6)
# Design 2026-12-11-tas-cnpp-pipe-climb, section 6 (user input 2026-12-12): the user's finished Pripyat route primain6 on pristart
# (the same save and start hash as primain4; its F1 is timed so that the blast kills the Monoliths). Run unchanged, as m2_b0 runs
# primain4: a fresh path cache, the prediction to the end, live pass x3, real x1 and one Verify (tas_editor_verify at the real pace).
B6_FIXTURES = os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-12_primain6")
B6_MD5 = {"primain6.ltx": "9a4bcc10eb41839d667c8c0ea917370c", "pristart.sav": "2155a35360da6807a56091f8044eaa31"}
B6_LINES = {88: "nade", 97: "type", 101: "+zoom", 107: "-zoom"}
# primain6's start_env holds both switches on; the harness pins them 0 and the editor captures the console's values, so the game
# sets them as the user's console had them.
B6_VALUES = {"tas_grenade_stable": "1", "tas_ghost_bullets": "1"}
NOHIT_LINE = re.compile(r"^\[tas_test\] nohit st=(-?\d+) by=(\S+) id=(\d+)")


def b6_text():
	with open(os.path.join(B6_FIXTURES, "primain6.ltx"), "r", encoding="latin-1", newline="") as f:
		return f.read()


def b6_md5():
	import hashlib
	out = {}
	for name in B6_MD5:
		with open(os.path.join(B6_FIXTURES, name), "rb") as f:
			out[name] = hashlib.md5(f.read()).hexdigest()
	return out


def item_lines(sec, w):
	"""The 'nade item' lines of a world's first program by (path tick, id): the first of each key."""
	out, prev = {}, None
	for e in canon(sec, w):
		if e.kind == "cond":
			if prev is not None and e.st + 50 < prev:
				break
			prev = e.st
			continue
		if e.kind == "nade" and e.sub == "item" and e.tick is not None:
			out.setdefault((e.tick, e.f.get("id")), e)
	return out


def victim_events(sec, w, names, lo):
	"""A world's lines that name one of the blast's objects from path tick lo: the 'nade blast obj=' lines (tick, name, effect),
	and every other event line whose by= is one of them (an NPC's weapon or item drop on its death: 'reject ... by=<npc>')."""
	blast, by = [], []
	for e in canon(sec, w):
		if e.tick is None or e.tick < lo:
			continue
		if e.kind == "nade" and e.sub == "blast" and e.f.get("obj") not in (None, "actor"):
			blast.append((e.tick, e.f.get("obj"), e.f.get("effect"), e.f.get("slot"), e.f.get("n")))
		elif e.kind not in ("nade", "cond") and e.f.get("by") in names:
			by.append((e.tick, e.f.get("by"), e.kind, " ".join(e.body.split()[:3])))
	return blast, by


def victim_fates(by):
	"""victim_events' 'lines by them' per NPC: deaths [(tick, rejects, takes)] (a tick with two or more 'reject' lines and a 'take'
	of death loot by the NPC) and weapon drops [tick] (a single 'reject wpn_...' line on a tick without a death)."""
	per = {}
	for t, name, kind, body in by:
		c = per.setdefault(name, {}).setdefault(t, {"reject": 0, "take": 0, "wpn": 0})
		if kind in ("reject", "take"):
			c[kind] += 1
			if kind == "reject" and body.split()[:1] and body.split()[0].startswith("wpn_"):
				c["wpn"] += 1
	out = {}
	for name, ticks in per.items():
		deaths = [(t, c["reject"], c["take"]) for t, c in sorted(ticks.items()) if c["reject"] >= 2 and c["take"] >= 1]
		drops = [t for t, c in sorted(ticks.items()) if c["reject"] == 1 and c["wpn"] == 1 and c["take"] == 0]
		out[name] = (deaths, drops)
	return out


def npc_fire(sec, w):
	"""NPC fire on the actor in a section: 'hit by=' lines not of the actor's own grenade, 'ghost by=' lines (tas_ghost_bullets)
	and '[tas_test] nohit' lines (tas_test_nohit): [(path tick or st, kind, by)]."""
	out = []
	for e in canon(sec, w):
		if e.kind == "hit" and "actor(grenade" not in e.body:
			out.append((e.tick, "hit", e.f.get("by")))
		elif e.kind == "ghost":
			out.append((e.tick, "ghost", e.f.get("by")))
	for m in (NOHIT_LINE.match(l) for l in sec.lines):
		if m:
			out.append((int(m.group(1)) + 1, "nohit", m.group(2)))
	return out


def step_b6(R):
	"""b6: primain6 unchanged (pass x3, real, Verify): the take, the frozen sure=1 'nade item' lines against live's moved, the fuse,
	explosion and hit ticks, the blast's victims per world, the first differing trace record of each live run and the Verify verdict.
	PRINADE_B6_DISK=1 reads the game written to <out>/b6 by an earlier invocation."""
	md5 = b6_md5()
	R.check(md5 == B6_MD5, "b6 fixture %s md5 %s" % (B6_FIXTURES, md5))
	text = b6_text()
	lines = text.split("\n")
	cells = dict((n, lines[n - 1]) for n in B6_LINES)
	R.check(all(lines[n - 1].lstrip().startswith(w) or (" %s" % w) in lines[n - 1] for n, w in B6_LINES.items()),
		"b6 primain6 cells: %s" % "; ".join("line %d %r" % (n, cells[n].strip()[:60]) for n in sorted(cells)))
	if os.environ.get("PRINADE_B6_DISK") == "1":
		secs = disk_game(R, "b6")
		take_place_check(R, "b6", secs)
	else:
		v = {"name": "b6", "text": text, "runs": ["pass", "pass", "pass", "real", "verify"], "fresh": True}
		secs = cached_game(R, "b6", [v], overrides=B6_VALUES, save=PRI_SAVE, save_dir=B6_FIXTURES)
	fz = secs.get("b6_pred")
	lives = lives_of(secs, "b6", ("pass", "real", "verify"))
	if not fz or len(lives) != 5:
		return R.check(False, "b6: prediction %s, live runs %s (5 expected)" % (bool(fz), [n for n, s_ in lives]))
	R.check(fz.path and fz.path[3] == "end", "b6 primain6 predicts to the end: path %s" % (fz.path and (fz.path[0], fz.path[1], fz.path[2],
		fz.path[3], fz.path[4], fz.path[6]),))
	R.note("b6 notices of the prediction: %s" % [(t, "%08X" % b, u, r[:90]) for t, b, u, r in fz.notices])
	# 1. the take (E2's rule is take_place_check's, run by cached_game); every frozen take line and live's take lines
	fts = frozen_takes(fz)
	R.note("b6 frozen take lines: %s" % ["tick=%d item=%s pos=%s speed=%.4f place=%s item_sched=%s moved=%s cand=%s clock=%s" % (t["tick"], t["item"], t["pos"],
		t["speed"], t["place"], t["item_sched"], t["moved"], t["cand"], t["clock"]) for t in fts])
	for n, s_ in lives:
		lt = [(t, e.f.get("item"), " ".join(e.f.get("pos", "").split()[:3]), " ".join(e.f.get("actor", "").split()[:3])) for t, s2, e in nade_lines(s_, "lv")
			if s2 == "take"]
		def where(t, p, a):
			older = None if n.startswith("b6_pass") else older_origin(s_, t, p)
			return older_origin_text(older) if older else "at its origin" if p == a else "in the hand"
		R.note("b6 %s live take lines (tick, item, pos, place): %s" % (n, [(t, i, p, where(t, p, a)) for t, i, p, a in lt]))
	if not fts:
		R.check(False, "b6: no frozen take line")
	# 2. E1's rule: the frozen sure=1 'nade item' lines against live's moved (up to each grenade's throw)
	thr = [p["index"] for p in fz.projectiles if p["kind"] == "grenade"]
	fi = item_lines(fz, "fz")
	limit = max(thr) if thr else max([k[0] for k in fi] or [0])
	sure = dict((k, e) for k, e in fi.items() if k[0] <= limit and e.f.get("sure") == "1")
	R.note("b6 frozen nade item lines up to the last throw (%s): %d, sure=1 %d %s" % (thr, len([k for k in fi if k[0] <= limit]), len(sure),
		sorted(sure)[:40]))
	# Pass runs: every line. Real and Verify runs: a line whose live xf class differs from the frozen one is listed, not judged (the
	# real pace ran ticks without a rendered frame there, section 4's limit; xf counts ticks since the item's last draw).
	for n, s_ in lives:
		li = item_lines(s_, "lv")
		missing = [k for k in sorted(sure) if k not in li]
		both = [(k, e, li[k]) for k, e in sorted(sure.items()) if k in li]
		if n.startswith("b6_pass"):
			judged, skipped = both, []
		else:
			judged = [(k, e, l) for k, e, l in both if xf_class(l.f.get("xf")) == xf_class(e.f.get("xf"))]
			skipped = [(k, e.f.get("xf"), l.f.get("xf"), e.f.get("moved"), l.f.get("moved")) for k, e, l in both
				if xf_class(l.f.get("xf")) != xf_class(e.f.get("xf"))]
		contra = [(k, e.f.get("moved"), l.f.get("moved")) for k, e, l in judged if l.f.get("moved") != e.f.get("moved")]
		R.check(not contra and not missing, "b6 %s E1 sure=1 nade item lines against live's moved: %d judged, contradictions %s, missing in live %s; "
			"not judged (xf class differs: a tick without a rendered frame; key, xf frozen/live, moved frozen/live) %d %s" % (
			n, len(judged), contra or "none", missing[:6] or "none", len(skipped), skipped[:8] or "none"))
	# 3. the fuse, explosion and hit ticks, frozen against every live run
	fl = fuse_logs(fz)
	boom = [(t, r) for t, b, u, r in fz.notices if b & NOTICE_BLAST and "explodes" in r]
	hitm = [(t, r) for t, b, u, r in fz.notices if b & NOTICE_BLAST and "hits the actor" in r]
	def ticks(s_, w):
		nl = nade_lines(s_, w)
		return dict((k, [t for t, s2, e in nl if s2 == k]) for k in ("fuse", "explode", "hit"))
	ft = ticks(fz, "fz")
	R.note("b6 frozen: fuse lines %s; boom marks %s; hit marks %s; nade fuse/explode/hit ticks %s; launch end %s" % (fl, boom, hitm, ft, launch_ends(fz, "fz")))
	spread = {"fuse": [], "explode": [], "hit": []}
	for n, s_ in lives:
		lt = ticks(s_, "lv")
		for k in spread:
			spread[k].append(lt[k][:2])
		same = all(lt[k] == ft[k] for k in ("fuse", "explode", "hit"))
		inside = all(lo <= x <= hi for (tick, serial, throw, edge, lo, hi), x in zip([f for f in fl if f[3]], lt["explode"]))
		flagged = any(f[3] for f in fl) or any("about tick" in r for t, r in boom)
		# A flagged fuse moves the ticks, not the count: live has as many explosions and blast hits on the actor as the prediction.
		counts = len(lt["explode"]) == len(ft["explode"]) and len(lt["hit"]) == len(ft["hit"])
		R.check(same or (flagged and inside and counts), "b6 %s fuse/explode/hit live %s frozen %s%s; launch end live %s" % (n, lt, ft,
			(" (fuse flag: live inside the window)" if counts else " (fuse flag, but live has %d explosions and %d hits against %d and %d)" % (
				len(lt["explode"]), len(lt["hit"]), len(ft["explode"]), len(ft["hit"]))) if flagged else "", launch_ends(s_, "lv")))
	R.note("b6 live spread of fuse/explode/hit over the five runs: %s" % spread)
	# The explosion's place, frozen against every live run (a note, no check: the flight after the bit-equal throw is unvouched from
	# 1370, and the frozen world holds no Monolith the grenade could stop at).
	def boom_places(s_, w):
		return [" ".join(e.f.get("pos", "").split()[:3]) for t, s2, e in nade_lines(s_, w) if s2 == "explode"]
	fbp = boom_places(fz, "fz")
	def boom_dist(a, b):
		pa, pb = [float(x) for x in a.split()], [float(x) for x in b.split()]
		return "%.4f m" % dist(pa, pb) if len(pa) == 3 and len(pb) == 3 else "-"
	R.note("b6 explosion place: frozen %s; live %s" % (fbp or "none", "; ".join("%s %s (%s from the frozen place)" % (n, lp,
		", ".join(boom_dist(fp, l) for fp, l in zip(fbp, lp)) or "-") for n, lp in ((n, boom_places(s_, "lv")) for n, s_ in lives))))
	# 4. the blast's victims, frozen against every live run
	fex = glog_of(fz, "explode")
	R.note("b6 frozen explode lines: %s" % fex)
	fnames = set()
	for t, rest in fex:
		m = re.search(r"list=(\S+)", rest)
		if m and m.group(1) != "-":
			fnames.update(m.group(1).split(","))
	ghosts = [l[13:] for l in fz.lines if "is in the blast: its push is not simulated" in l]
	waves = [l[13:] for l in fz.lines if "not moved by the prediction" in l]
	ex0 = min(ft["explode"] or [0])
	fb, fby = victim_events(fz, "fz", fnames, ex0)
	R.note("b6 frozen victims: list %s; ghost lines %s; wave lines %s; blast lines %s; lines by them %s" % (sorted(fnames), ghosts[:6], waves[:6], fb[:12], fby[:12]))
	for n, s_ in lives:
		lx = [(t, e.f.get("list"), e.f.get("n")) for t, s2, e in nade_lines(s_, "lv") if s2 == "explode"]
		names = set()
		for t, l, k in lx:
			if l and l != "-":
				names.update(l.split(","))
		lb, lby = victim_events(s_, "lv", names | fnames, min([t for t, l, k in lx] or [ex0]))
		fates = victim_fates(lby)
		R.note("b6 %s live victims: explode %s; dies (items released, death loot taken: path tick, rejects, takes) %s; drops its weapon only "
			"(alive at the run's end: path ticks) %s; blast lines (tick, obj, effect, slot, n) %s; lines by them (tick, by, kind, body) %s" % (n, lx,
			dict((k, d) for k, (d, w_) in sorted(fates.items()) if d) or "none", dict((k, w_) for k, (d, w_) in sorted(fates.items()) if w_ and not d) or "none",
			lb, lby))
	# 5. the first differing trace record of each live run, NPC fire on the actor, and the Verify verdict
	end = max(fz.trace.rows) if fz.trace and fz.trace.rows else 0
	R.note("b6 NPC fire in the prediction: %s" % (npc_fire(fz, "fz")[:8] or "none"))
	for n, s_ in lives:
		d = trace_first_diff(fz.trace, s_.trace, 0, end)
		fire = npc_fire(s_, "lv")
		before = [f for f in fire if d and d["first"] is not None and f[0] is not None and f[0] <= d["first"]]
		R.note("b6 %s trace against the prediction: first diff %s %s over %s rows (max pos %s m, vel %s m/s); records %s/%s; NPC fire %d %s; before the "
			"first diff %s" % (n, d and d["first"], d and d["fields"], d and d["n"], d and "%.4f" % d["pos_max"], d and "%.4f" % d["vel_max"],
			len(fz.trace.rows) if fz.trace else None, len(s_.trace.rows) if s_.trace else None, len(fire), fire[:6], before[:4] or "none"))
		if d and d["first"] is not None:
			ra, rb = fz.trace.rows[d["first"]], s_.trace.rows[d["first"]]
			R.note("b6 %s at %d: pred pos %s vel %s mstate %d air %d; live pos %s vel %s mstate %d air %d" % (n, d["first"], fmt3(ra["pos"]), fmt3(ra["vel"]),
				ra["mstate"], ra["air"], fmt3(rb["pos"]), fmt3(rb["vel"]), rb["mstate"], rb["air"]))
		v, vb, jb = verify_of(s_)
		R.note("b6 %s verdict %s | verify_blast %s | judge %s | live end %s" % (n, v, vb, jb or "-", s_.live_end and s_.live_end[:2]))
	vs = [s_ for n, s_ in lives if n.startswith("b6_verify")]
	if vs:
		v, vb, jb = verify_of(vs[0])
		R.note("b6 Verify verdict: %s %s %s" % (v and v[0], v and v[1], v and v[2]))
		R.check(bool(v), "b6 Verify printed a verdict: %s" % (v,))
	else:
		R.check(False, "b6: no Verify run")


STEPS = {"plan": step_plan, "m": step_m, "m1": step_m1, "m2": step_m2, "g1": step_g1, "g2": step_g2, "g3": step_g3, "g3m": step_g3m, "g3b": step_g3b,
	"g4": step_g4, "g5": step_g5, "g6": step_g6, "g6b": step_g6b, "g7": step_g7, "g8": step_g8, "g9": step_g9, "g10": step_g10,
	"g11": step_g11, "g12": step_g12, "g13": step_g13, "g14": step_g14, "g15": step_g15, "true": step_true, "spread": step_spread,
	"stm": step_stm, "st0": step_st0, "st1": step_st1, "st2": step_st2, "st3": step_st3, "st4": step_st4, "st5": step_st5, "b6": step_b6}
DEFAULT_STEPS = "m1,m2,g1,g2,g3,g3m,g3b,g4,g5,g6,g6b,g7,g8,g9,g10,g11,g12,g13,g14,g15,spread,st0,st1,st2,st3,st4,b6"


def run(h, options):
	out = os.environ.get("PRINADE_OUT") or os.path.join(h.OUT_DIR, NAME)
	os.makedirs(out, exist_ok=True)
	steps = [s.strip() for s in os.environ.get("PRINADE_STEPS", DEFAULT_STEPS).split(",") if s.strip()]
	R = Runner(h, out)
	try:
		for s in steps:
			R.note("step " + s)
			fn = STEPS.get(s)
			if fn is None:
				R.check(False, "pri_nade: unknown step " + s)
				continue
			try:
				fn(R)
			except Exception as error:  # a broken analysis fails its step, the next steps still run
				import traceback
				R.note(traceback.format_exc())
				R.check(False, "pri_nade step %s: %s: %s" % (s, type(error).__name__, error))
	finally:
		R.close()
	return R.checks
