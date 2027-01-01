#pragma once

// The frozen world of the TAS editor (spec 7.3, 14, amendments W1 to W4, K8). While g_tas_world_frozen
// is set, a tick simulates the actor and the objects it owns and nothing else; the gates sit in the
// engine's scheduler and object list, in CLevel::OnFrame, in the physics step and in the actor's own
// update. What the frozen world notices but does not simulate is gathered here per tick as notices.

enum ETasEdNotice {
	eNoticeShellContact     = 1 << 0,   // contact with a moving physics shell
	eNoticeCharacterContact = 1 << 1,
	eNoticeBreakable        = 1 << 2,   // contact with a breakable static shell
	eNoticeAnomaly          = 1 << 3,   // the actor's feet point is inside a custom zone (the game's membership gate, CActor::feel_touch_on_contact)
	eNoticeLevelChanger     = 1 << 4,
	eNoticeScriptZone       = 1 << 5,   // script zone with a callback, or a restrictor with script logic that is not dead (TasEdWorld.cpp restrictor_logic_dead)
	eNoticeTutorial         = 1 << 6,   // a latching condition callback was suppressed
	eNoticeCapture          = 1 << 7,   // the actor holds a physics capture
	eNoticeNearCharacter    = 1 << 8,   // a living character's physics body is within 2 m of the actor's in the plane (the skipped resize block's reach) and 2 m in height (positions only)
	eNoticeForeignEvent     = 1 << 9,   // an event addressed to another object was dropped; ends trust in the prediction (an item taken from a container never reaches the actor)
	eNoticeDeath            = 1 << 10,  // a hit would have killed the actor; the kill was not executed
	eNoticeBeyondOnline     = 1 << 11,  // the actor is farther from the place where the world was frozen than ALife's online switch distance (spec W9)
	eNoticeLevelChangeApproved = 1 << 12, // the change-level box was answered Yes (frozen world: the geometric changer contact stands for it, approximate; a waiting levelchange(1) gate is not resolved by it); a point notice
	eNoticeLevelChangeRejected = 1 << 13, // the change-level box was answered No; a point notice, the run goes on
	eNoticeLevelChangeExact    = 1 << 14, // with the approved bit: the game's own (exact) contact test found the Yes, so its words drop "(approximate)"
	eNoticeLevelChangeStays    = 1 << 15, // with the rejected bit: the changer has no reject point, the actor is not warped
	eNoticeItemNotRun          = 1 << 16, // a pulse of the script was left out of the frozen run and the live game would do something with it (design 2026-11-25-tas-pulses-keep-prediction, 3); unvouches; the sample's item names the pulse
	eNoticeItemNoEffect        = 1 << 17, // a pulse was left out and the live game does not move the actor with it; a point notice
	// The weapon actions of a frozen run (design 2026-11-27-tas-fire-zoom-prediction, 2 and 6): fire and zoom run, and
	// only what reaches outside the actor and its own items is left out and noticed.
	eNoticeShot                = 1 << 18, // a bullet or knife strike of the actor was not added (the frozen world flies no bullet); a point notice, no mark
	eNoticeReload              = 1 << 19, // the weapon would reload by itself live; the reload was not run; unvouches
	eNoticeLauncher            = 1 << 20, // a launcher round, rocket or artefact activation was not fired; unvouches
	eNoticeGrenade             = 1 << 21, // a grenade was thrown: its flight is the editor's, the explosion is not simulated; unvouches
	eNoticeBolt                = 1 << 22, // a bolt was thrown: its flight is the editor's; a point notice
	// A joined physics object the frozen world simulates as live moved more than 1 cm or 0.5 degrees from its baseline
	// (design 2026-11-27-tas-physics-prediction, 4.1 and 6.3); once per object per run, named; a point notice, a mark
	eNoticeObjectMoved         = 1 << 23,
	// A simulated object (the actor, a ghost projectile, an influenced joined object) touched a joined dead body that was
	// still settling by itself (design 2026-12-01-tas-corpse-ragdoll-prediction, 6): live it may lie a little elsewhere;
	// once per object per run, named; a point notice, a mark
	eNoticeSettlingContact     = 1 << 24,
	// An operation the frozen world refuses and the live game runs (plan 2026-12-03-tas-loot-live-vs-true, A5; with
	// tas_editor_predict_loot 1): eat, drop, attach/detach, artefact activation, unload magazine, an actor key the
	// inventory window forwards, a corpse's info portions, the loot of a dead stalker whose death drop is not in the save,
	// firing a weapon whose condition is random per run. Unvouching, named "<kind>|<name>" (TasEdWorldNotPredicted)
	eNoticeNotPredicted        = 1 << 25,
	// tas_replayer_ui_isolation 0 (plan 2026-12-03-tas-loot-live-vs-true, D; with tas_editor_predict_loot 1): a window click
	// before any cursorX/cursorY of the program (the live and true runs use the leftover cursor); a point notice, a mark
	eNoticeUiLeftover          = 1 << 26,
	// ... and a double click of the program, two presses on one cell 1 to 10 ticks apart (a warning: a point notice and a
	// mark) or 11 to 125 ticks apart (unvouching), decided by real time live and in the true run; named "dbclick|<K>"
	// (TasEdWorldUiDoubleClick, core/TasEdPath.h UiDoubleClickNotice)
	eNoticeUiDoubleClick       = 1 << 27,
	eNoticeUiDoubleClickRealTime = 1 << 28,
	// A predicted zone (an electra, design 2026-12-06-tas-electra-prediction, E5, E6) strikes in the frozen world: a point
	// notice and a mark, named by the sample's notice object (moved_name): "<zone>" a strike on the actor, "<zone>|edge" one near
	// its cut-off that live may not deliver (the path is the same either way), "<zone>|nostrike" a strike near its cut-off
	// that the prediction did not deliver and live may, "<zone>:<object>" a strike on another object (not delivered). The
	// cut-off, gate, victim and projectile cases that decide the path are bit 25 kinds (zonecut, zonegate, zonehit, zonebolt,
	// zonetaint).
	eNoticeZoneStrike          = 1 << 29,
	// A grenade of the prediction (design 2026-12-08-tas-grenade-prediction, N12; with tas_editor_predict_grenades 1): a point
	// notice and a mark, named "<section>|throw" (a frozen throw), "<section>|boom|<chars>|<objects>|<frag>|<before>|<after>"
	// (its explosion: the characters and objects in its blast, the fragment class, the fuse window) or, with tas_grenade_stable
	// 1, "<section>|stable|<e>|<h>|<letters>" (the exact blast hit on the actor, design 2026-12-09-tas-grenade-stable, S9; no
	// bit 31 then); never unvouching
	eNoticeBlast               = 1 << 30,
	// The blast of a predicted grenade lands on the actor (N8, N12): a point notice and a mark, never unvouching (user ruling
	// Q2: the path after the hit stays vouched, approximate), named "<section>|hit|<e>|<lo>|<hi>|<h>|<hlo>|<hhi>|<letters>". Bit
	// 31, written as the int value because 1 << 31 overflows int; the judge and the Verify tolerance read the bit itself
	eNoticeBlastHit            = (int)0x80000000
};
enum ETasEdContact { eContactGround = 1 << 0, eContactWall = 1 << 1, eContactAny = 1 << 2 };
// The Lua gates of the frozen world, one counter each (an item taken, dropped or used counts as items).
enum ETasEdLuaGate { eTasLuaBinder = 0, eTasLuaTasks, eTasLuaConditions, eTasLuaBorders, eTasLuaEffectors, eTasLuaItems, eTasLuaUse, eTasLuaGateCount };
// A throw of a grenade or a bolt by the actor (design 2026-11-27-tas-fire-zoom-prediction, 3.3 and 5.1): the
// parameters the game's own CMissile::Throw computed, and the ghost that flies it in a frozen world (core/TasEdProjectile.h
// BuildFlight reads its track). Recorded in a frozen world (where nothing is thrown) and in a live one while an editor session is active.
enum ETasEdThrowKind { eTasEdThrowGrenade = 1, eTasEdThrowBolt = 2 };
// What a weapon action of a frozen run left out (TasEdWorldWeaponNotRun).
enum ETasEdNotRun { eTasEdNotRunReload = 1, eTasEdNotRunLauncher = 2 };
// The seed streams of TasEdWorldFrozenSeed: the actor's shot and zoom seeds (CActor::SetShotRndSeed, SetZoomRndSeed).
enum ETasEdSeedStream { eTasEdSeedShot = 0, eTasEdSeedZoom = 1 };
struct STasEdThrow {
	u32		kind;					// ETasEdThrowKind
	char	section[32];			// the item's section, NUL-terminated ("grenade_f1", "grenade_rgd5", "bolt")
	float	pos[3];					// start point (m_throw_matrix.c)
	float	dir[3];					// m_throw_direction, normalised
	float	force;					// the throw force used
	float	vel[3];					// initial linear velocity: dir * force + thrower velocity
	float	gravity;				// ph_world->Gravity() (19.62)
	float	air_k;					// linear air resistance of the shell: 0 grenade, 0.0001 bolt (Bolt.cpp:83-87)
	float	mass, radius;			// of the item's root bone shape, 0 when unknown (the flight then uses defaults)
	float	bounce, bounce_vel, friction; u32 bounceable;	// the shape's game material, 0 when unknown
	u32		fuse_ms;				// grenade: destroy_time (2500); bolt: its lifetime (3000 / phTimefactor)
	float	blast_r, frags_r;		// CExplosive radii of a grenade, 0 for a bolt
	u32		live;					// 1 when the world was live (the real projectile flies too)
	u16		object_id;				// live: the fake's id (the flying object), else 0xffff
	u32		ghost;					// the serial of the frozen world's ghost that flies it (design 2026-11-27-tas-physics-prediction, 4.3), 0 for none
};
// The ghost projectiles of a frozen world (design 2026-11-27-tas-physics-prediction, 4.3 and 6.1): at most this many fly
// at once, and each tick latches one sample per ghost: its serial, position and flags.
const u32 c_tas_ghosts_max = 16;
// fuse_edge (design 2026-12-08-tas-grenade-prediction, N4, N5): with eTasGhostEnded on a grenade ghost's explosion sample, its fuse
// was uncertain (live can explode a few ticks earlier or later; core/TasEdProjectile.h kTrackFuseEdge).
enum ETasEdGhostFlag { eTasGhostActive = 1, eTasGhostContact = 2, eTasGhostAsleep = 4, eTasGhostEnded = 8, eTasGhostFuseEdge = 16 };	// contact: in this tick
struct STasEdGhostSample { u32 ghost; float pos[3]; u32 flags; };
// The throws one tick can latch; a third throw in one tick is dropped and logged.
const u32 c_tas_throws_per_tick = 2;
// ph_skipped: every object of the physics step's collide, tune, step and update loops that was skipped,
// and every skipped update object. lua_suppressed is the sum of lua_gate. throws: the throws of the tick
// (throw_count of them); stop_reason: a request of the frozen world to end the run at an item horizon on
// the next sample (TasEdWorldStopRun), empty for none. ghosts: one sample per flying ghost projectile (ghost_count of
// them, design 2026-11-27-tas-physics-prediction, 6.1). moved_name: the first object the tick's moved notice (bit 23)
// or settling-contact notice (bit 24) names, apart from object_name, which the first named notice of any bit takes (a script zone may come first; design
// 6.3); without them "zone|<name>", the scripted zone of the tick (bit 5, design 2026-12-05-tas-editor-hardreload-boot, H5). All are latched like a notice, so they are taken with the tick and drained with it.
struct STasEdTickWorld { u32 notices; u32 contact; u32 lua_suppressed; u32 events_dropped; char object_name[64]; u32 ph_skipped; u32 lua_gate[eTasLuaGateCount];
						 u32 throw_count; STasEdThrow throws[c_tas_throws_per_tick]; char stop_reason[96];
						 u32 ghost_count; STasEdGhostSample ghosts[c_tas_ghosts_max]; char moved_name[64]; };
// The grenades a frozen world has used since it was frozen, per section (TasEdWorldGrenadeUsed); for the savestate.
// emptied: the section of the spent last grenade whose own hide has used it up (TasEdWorldGrenadeEmptied), where
// live's grenade slot is now empty; empty text for none.
struct STasEdUsedGrenades { u32 count; struct { char section[32]; u32 used; } e[8]; char emptied[32]; };
void TasEdWorldSetFrozen(bool frozen);            // sets g_tas_world_frozen; call only between ticks
bool TasEdWorldFrozen();
void TasEdWorldTakeTick(STasEdTickWorld& out);    // what was accumulated since the last call (frozen or not: contact is always latched); resets it
// The latch between two samples and the place where the world was frozen, for the actor savestate
// (TasEdSavestateWorld.cpp): read and written as they are, nothing is reset.
void TasEdWorldGetLatch(STasEdTickWorld& tick, Fvector& frozen_at, bool& frozen_at_valid);
void TasEdWorldSetLatch(const STasEdTickWorld& tick, const Fvector& frozen_at, bool frozen_at_valid);

// Used by the gates.
class CObject;
class CPHObject;
CPHObject*	TasEdWorldActorObject		();						// the actor's physics character, or NULL
bool		TasEdWorldOwnedByActor		(CObject* object);		// the actor or an object whose root parent is the actor
void		TasEdWorldNotice			(u32 notices, LPCSTR object_name);	// the first named notice of a tick names the object
// Bit 25 (eNoticeNotPredicted) with its notice object "<kind>|<name>" (core/TasEdPath.h NoticeReason); the tick's first one
// names the notice, ahead of a moved or settling name of the same tick (that bit is a point notice, this one unvouches).
void		TasEdWorldNotPredicted		(LPCSTR kind, LPCSTR name);
// CWeaponMagazined::FireStart in a frozen tick (with tas_editor_predict_loot 1): a weapon whose condition is random per
// run (the tas_radar_exo_loot set, TasExoRandomConditionWeapon) raises bit 25 "fire|<section>".
void		TasEdWorldFire				(u16 weapon_id, LPCSTR section);
// The switch-0 notices of part D (TasFrozenWindowPress): bit 26, and bit 27 or 28 by the gap (UiDoubleClickNotice; nothing
// for a gap without a notice). The double click names the tick "dbclick|<gap>" unless bit 25 has named it. Each logs
// "[tas_editor] real time ui tick=<run cursor>: <the notice's words>".
void		TasEdWorldUiLeftover		();
void		TasEdWorldUiDoubleClick		(unsigned gap);
void		TasEdWorldCountLua			(u32 gate);				// a call into Lua was suppressed by that gate (ETasEdLuaGate)
void		TasEdWorldCountEvent		();						// an event addressed to another object was dropped
void		TasEdWorldCountPhSkipped	();						// a physics object was skipped in one loop of a step
void		TasEdWorldLatchContact		(u32 contact);			// ETasEdContact bits of the actor's character, before they are cleared
void		TasEdWorldTestShapes		();						// once per frozen tick: the zone, changer, near character and distance notices
void		TasEdWorldLogChangerContact	();						// a level changer met the actor: a log line with the actor's sphere of the game's test against the frozen test's radius

// The weapon gates of the frozen world (design 2026-11-27-tas-fire-zoom-prediction, 3.5).
void		TasEdWorldShot				();						// frozen: a bullet of the actor was not added -> bit 18
void		TasEdWorldWeaponNotRun		(u32 what);				// frozen: ETasEdNotRun -> bit 19 or 20
void		TasEdWorldThrow				(const STasEdThrow& t);	// frozen or live, only while an editor session is active; frozen raises bit 21 / 22
bool		TasEdWorldGrenadeUsed		(CObject* grenade, bool log_empty_hands = true);	// frozen: counts it; FALSE when it requested the stop: the last of its section, and live would slot a grenade of another section
u32			TasEdWorldGrenadesThrown	(CObject* grenade);		// frozen: the grenades of its section the frozen world has thrown (0 live)
bool		TasEdWorldGrenadeSpent		(CObject* grenade);		// frozen: none of its section remains unused and no other unused grenade could be slotted (live empties the hands)
void		TasEdWorldGrenadeEmptied	(CObject* grenade);		// frozen: the spent grenade's own MS_HIDDEN has used it up: live's grenade slot is empty from now on
bool		TasEdWorldGrenadeSlotSpent	();						// frozen: the grenade slot holds a spent grenade its hide has used up (TasEdWorldGrenadeEmptied): live's slot is empty
void		TasEdWorldStopRun			(LPCSTR reason);		// frozen: ends the run at an item horizon on the next sample (latched like a notice)
void		TasEdWorldLatchGhost		(const STasEdGhostSample& sample);	// frozen: one ghost projectile's sample of the tick (design 2026-11-27-tas-physics-prediction, 6.1)
s32			TasEdWorldFrozenSeed		(u32 stream);			// frozen: the seed of the clock counted from the path origin, for that stream
void		TasEdWorldSetSeedOrigin		();						// at the takeover of a boot: the clock (CLevel::timeServer_Async) now is the path origin of the frozen seeds
void		TasEdWorldFreezeCountThrown	();						// at the freeze of a live world: a grenade in a live throw window is counted as used
bool		TasEdWorldObjectPos			(u16 id, float out_pos[3]);	// live track: the position of a world object, FALSE when it is gone
void		TasEdWorldGetUsedGrenades	(STasEdUsedGrenades& out);	// for the savestate
void		TasEdWorldSetUsedGrenades	(const STasEdUsedGrenades& in);
void		TasEdWorldResetUsedGrenades	();						// when the world is frozen anew (boot, reload, the advance's freeze)

// The electra prediction (design 2026-12-06-tas-electra-prediction). The console switch tas_editor_predict_zones (default 1)
// is latched when the world is frozen (TasEdWorldSetFrozen(true): a boot, a reload, an advance's freeze), so a change takes
// effect at the next freeze; 0 is the behaviour before (no zone runs in the frozen world, the anomaly notice at feet entry).
extern int	g_tas_editor_predict_zones;
bool		TasEdWorldZonesLatched		();						// the switch as latched at the last freeze (false while live)
// A test aid (tas_editor_dev zone_radius_offset, not saved): metres added to every stand-in radius, latched at the next freeze.
void		TasEdWorldSetZoneRadiusOffset	(float metres);
float		TasEdWorldZoneRadiusOffset	();						// the value set (the latched one acts)
class CCustomZone;
class CGameObject;
class CActor;
struct SHit;
// CMosquitoBald::Affect of a predicted zone in a frozen tick: for the actor, the distance with the stand-in radius
// (core/TasEdZoneBand.h) and the strike band recorded in the zone; for another member the distance as given.
float		TasEdWorldZoneAffect		(CCustomZone* zone, CGameObject* member, const Fvector& centre, float dist);
// The actor's stand-in radius in the frozen world (the band's middle radius plus the weapon term and the test offset):
// CCustomZone::feel_touch_new takes the actor member's small_object flag from it, not from the stale visual radius.
float		TasEdWorldZoneActorRadius	();
// The live Affect on the actor with tas_event_log: the event line "zone affect" with CActor::Radius and its parts.
void		TasEdWorldZoneAffectLog		(CCustomZone* zone, CGameObject* member, const Fvector& centre);
// A predicted zone's strike on another object than the actor (frozen; the hit is not delivered): named notices (E6, A10).
void		TasEdWorldZoneVictim		(CCustomZone* zone, CGameObject* victim, float power);
// A predicted zone's member pass (frozen, CCustomZone::shedule_Update): a living member other than the actor taints it.
void		TasEdWorldZoneMembers		(CCustomZone* zone);
// CActor::Hit in a frozen tick: Begin is true for a hit by a predicted zone, and then End runs after the hit.
bool		TasEdWorldZoneStrikeBegin	(CActor* actor, const SHit* hit);
void		TasEdWorldZoneStrikeEnd		(CActor* actor);
// The band of the actor's health and stamina over the frozen world's strikes (core/TasEdZoneBand.h SZoneCondBand) and the
// gate notices raised for it; emptied at every freeze, captured with the checkpoints (TasEdSavestateWorld.cpp, chunk zones).
struct STasEdZoneBand { float health_lo, health_hi, stamina_lo, stamina_hi; u32 gates_raised; };
void		TasEdWorldGetZoneBand		(STasEdZoneBand& out);
void		TasEdWorldSetZoneBand		(const STasEdZoneBand& in);
// An eat in a frozen tick (design 2026-12-07-tas-eat-prediction, M4): the band moves with the eat's deterministic deltas
// (core/TasEdZoneBand.h ZoneBandShift); the values are the actor's before the eat and their maxima after UseBy.
void		TasEdWorldZoneBandEat		(float health, float health_delta, float health_max, float stamina, float stamina_delta, float stamina_max);
// The blast of a predicted grenade (design 2026-12-08-tas-grenade-prediction, N8, N10, N12; tas_editor/TasEdBlast.cpp). The
// explosion's mark: bit 30 named "<section>|boom|<chars>|<objects>|<frag>|<before>|<after>" (core/TasEdPath.h BlastBoomObject).
void		TasEdWorldBlastBoom			(LPCSTR section, u32 chars, u32 objects, LPCSTR frag, u32 before, u32 after);
// A blast hit's spread added to the band above (core/TasEdBlastBand.h BlastBandAdd, the zone strikes' band): the prediction
// applied p_mid, live some power between p_lo and p_hi; the costs per power measured at the landing.
void		TasEdWorldBlastBandAdd		(float p_lo, float p_mid, float p_hi, float health_per_power, float stamina_per_power);
// A thrown bolt wakes the predicted electras (design 2026-12-07-tas-electra-bolt). The frozen world's flying bolt ghosts as the
// zones see them: the serial, the visual's sphere in world space (centre and radius, as CObject::Center and Radius give them
// for the live bolt) and its position (Position()) at the transform the live object holds at the zone's scheduled update,
// and the count of its particle bones (CParticlesPlayer::m_Bones, whose size GetRandomBone draws from); pos_prev, the position
// of the tick before (what a zone's UpdateCL reads, as it runs before the bolt's own); tree_centre, the centre of the bolt's
// sphere in the spatial tree (CObject::spatial.sphere.P, which can lag behind centre), where feel_touch_update's search finds it.
struct STasEdGhostBody { u32 serial; Fvector centre; float radius; Fvector pos; u32 particle_bones; Fvector pos_prev; Fvector tree_centre; };
u32			TasEdWorldGhostBolts		(STasEdGhostBody* out, u32 max);	// frozen: the activated bolt ghosts, by serial
bool		TasEdWorldGhostBolt			(u32 serial, STasEdGhostBody& out);	// frozen: one of them, FALSE when it is gone
// A ghost bolt's membership of a predicted zone (CCustomZone::TasGhostTouch): the wake mark at its first membership (bit 29
// "<zone>:@wake", once per ghost and zone) and the event log's member lines; its strike (CMosquitoBald::TasAffectGhost:
// bit 29 "<zone>:@bolt", the hit is not delivered).
void		TasEdWorldZoneGhostEnter	(CCustomZone* zone, u32 ghost, bool small_object, bool ignore, float radius, float lag);
void		TasEdWorldZoneGhostLeave	(CCustomZone* zone, u32 ghost, bool small_object, bool ignore);
void		TasEdWorldZoneGhostStrike	(CCustomZone* zone, u32 ghost, float dist, float power);
// The event log's lines of a predictable electra (CCustomZone::TasPredictable), live and frozen, behind tas_event_log:
// "zone member zone=<name> obj=<name|ghost_<serial>> <enter|leave|ignore> small= ignore= r= lag=" and "zone state zone=<name> state=";
// r= (radius > 0) and lag= (lag >= 0: how far a bolt's sphere in the spatial tree lags behind its centre) on a bolt's entry.
class CObject;
void		TasEdWorldZoneMemberLog		(CCustomZone* zone, CObject* object, u32 ghost, LPCSTR what, bool small_object, bool ignore, float radius,
										 float lag = -1.f);
void		TasEdWorldZoneStateLog		(CCustomZone* zone, u32 state);
