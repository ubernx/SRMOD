#pragma once

// The TAS event log and the harness test tools of the game module (plan 2026-12-03-tas-loot-live-vs-true, part T).
//
// tas_event_log (user cvar, default 0, never written to user.ltx): one line per game event in the same format in the
// editor's frozen ticks, the editor's live run and the true run, so tools/tas_event_compare.py can compare them:
//   [tas_event] st=<script tick> <kind> <fields> | w=<fz|lv|tr|hp> f=<Device.dwFrame> g=<g_tas_tick>
// The part before " | " is the comparable part. st is the script tick (TasEventTick), -1 outside a program.
// Every hook below is called only behind `if (g_tas_event_log)` at its site, except TasEventActorHit (the hit record
// is kept always while a program runs; its log line still needs the cvar) and TasTestNoHit (behind tas_test_nohit,
// which exists only with -tas_test).
//
// This header stays light (forward declarations, xrCore's Fvector from stdafx): vanilla game files include it.

class CObject;
class CActor;
class CDialogHolder;
class CUIDialogWnd;
class CUIWindow;
class CInventory;
class CInventoryOwner;
class CInventoryItem;
struct SHit;

extern int	g_tas_event_log;		// console_commands.cpp: tas_event_log
extern int	g_tas_test_nohit;		// console_commands.cpp: tas_test_nohit (registered only with -tas_test)

// The script tick of the current world: a frozen tick of the editor -> the session's run cursor; otherwise the running
// program's script tick (TASReplayerScriptTick, the trace record index); -1 when neither.
int		TasEventTick				();

// One [tas_event] line with the given body (no-op while tas_event_log is 0). For callers that know their tick (frozen-tick
// code of the editor) TasEventLineAt takes it.
void	TasEventLine				(const char* body);
void	TasEventLineAt				(int st, const char* body);

// The per-tick condition line (the one cheap helper for the editor's frozen-tick code; the true run and the live run get it
// from the engine's per-tick hook while tas_event_log is 1):
//   cond health=<%.7f> power=<%.7f> weight=<%.4f> items=<m_all> belt=<m_belt> invhash=<%08X> bag=<%08X>
void	TasEventCondAt				(int st);
void	TasEventCond				();				// TasEventCondAt(TasEventTick()) when >= 0
unsigned	TasEventInventoryHash	(const CInventory& inv);	// FNV-1a over "<section>:<rounds>;" in m_all order (no conditions)
unsigned	TasEventBagHash			(const CInventory& inv);	// the same over m_ruck sorted as the inventory window sorts its bag
void	TasEventSetLog				(int on);		// console: writes g_tas_event_log and the engine's per-tick hook

// Sites (all behind g_tas_event_log at the caller).
void	TasEventUse					(CObject* usable, CObject* person, CObject* invbox, CObject* ray, bool lshift);	// CActor::ActorUse
void	TasEventDialog				(CDialogHolder* holder, CUIDialogWnd* dlg, bool open);		// CDialogHolder::StartMenu / StopMenu
void	TasEventPress				(CUIDialogWnd* dlg, int dik, bool press, float x, float y, bool took);	// CUIDialogWnd mouse buttons
void	TasEventDbClick				(CUIWindow* w, unsigned last, unsigned now, bool db);		// CUIWindow::OnMouse, LBUTTON_DOWN
void	TasEventTransfer			(unsigned short from_id, unsigned short to_id, unsigned short what_id);	// move_item (loot window)
void	TasEventOwnership			(const char* what, CObject* owner, CObject* item, const char* result);	// GE_OWNERSHIP_TAKE / REJECT processed
void	TasEventItemPlace			(CInventoryOwner* owner, CInventoryItem* item, int from, int to);	// CInventory::Slot / Belt / Ruck
void	TasEventDropBegin			(Fvector& actor_pos);								// before O->H_SetParent(0) of a reject
void	TasEventDropEnd				(CObject* owner, CObject* item, const Fvector& actor_pos_before);	// after it
void	TasEventBag					(const CInventory& inv);									// CUIInventoryWnd::InitInventory after the bag sort

// The grenade evidence lines (design 2026-12-08-tas-grenade-prediction, N15), the same words in a live run (the actor's own
// grenade's fake missile: CMissile::OnEvent, shedule_Update, net_Destroy) and in the frozen world (the virtual fake and the
// grenade ghost, tas_editor/TasEdPhysics.cpp):
//   nade take item=<id> sect=<section> pos=<x y z> actor=<x y z> yaw=<model yaw> vel=<x y z> cam=<x y z> frags=<n>
//     frags_r=<r> blast=<h> blast_r=<r> impulse=<i>      (the fake taken by the item; the section's values as CExplosive reads them)
//   nade sched due=<ms> next=<ms> d=<camera distance> hand=<0|1>   (a scheduled update: the pass's clock, the next due time)
//   nade fuse throw=<st> destroy=<ms> now=<ms>            (the update that finds the destroy time reached)
//   nade gone                                             (the object destroyed / the ghost removed)
void	TasEventNadeTake			(unsigned short item_id, const char* section, const Fvector& pos);
void	TasEventNadeSched			(unsigned due, unsigned next, float d, bool hand);
void	TasEventNadeFuse			(int throw_st, unsigned destroy, unsigned now);
void	TasEventNadeGone			();
// The held grenade item's own scheduled update (design 2026-12-11-tas-cnpp-pipe-climb, A1), live in CMissile::shedule_Update
// for the actor's CGrenade item (not its fake), and the frozen world's model of it (tas_editor/TasEdPhysics.cpp):
//   nade item id=<id> due=<now ms> next=<now + interval> d=<camera distance before> act=<0|1> proc=<0|1> hud=<0|1>
//             xf=<frames since UpdateXForm|-> moved=<0|1|2> pos=<x y z before> -> <x y z after> rec=<x y z of the record before|->
// xf < 0 prints '-'; rec, before or after 0 prints '-' (the frozen model's unknown place); tail (the frozen line's
// ' sure=.. cand=.. clock=..') is appended when given.
void	TasEventNadeItem			(unsigned short item_id, unsigned due, unsigned next, float d, bool act, bool proc, bool hud, int xf, int moved,
									 const Fvector* before, const Fvector* after, const Fvector* rec, const char* tail);
// The explosion, its blast and the hit on the actor (N15), the same words live (the actor's own grenade) and frozen:
//   nade explode pos=<x y z> -> <x y z> size=<s> n=<list size> list=<first names>   (the position before and after the box)
//   nade blast obj=<name|actor> slot=<index from the back> n=<list size> effect=<e>     and for the actor
//     box=<min> <max> centre=<c> local=<explosion centre in the actor's frame> inside=<0|1> crouch=<0|1> item=<section in
//     hand|-> power=<p> impulse=<i> dir=<x y z> vanilla=<e> stable=<0|1> replay=<0|1|2> e=<hex> dirc=<hex> in=<hex>
//     pos=<actor position>
//   nade hit power=<p> impulse=<i> ground=<0|1> health <a> -> <b> stamina <c> -> <d> hdir=<hex>   (the landing in CActor::Hit)
// Design 2026-12-09-tas-grenade-stable, S14 and round 2 ruling 6: vanilla = the effect of the vanilla ExplosionEffect call
// (-1.0000 in the frozen line, which makes none); stable = the stable blast of tas_grenade_stable 1 made the hit (then box=,
// centre=, inside= and the hit's fields are the stable ones); replay = TasEdLiveBlastOutcome's answer (0 in the frozen line);
// e = the bits of the effect the hit uses; dirc = pvCompress of the line's dir; in = the stable inputs' crc32 (00000000 when
// the stable blast did not run); hdir = pvCompress of the received hit's dir.
void	TasEventNadeExplode			(const Fvector& before, const Fvector& after, float size, unsigned n, const char* list);
void	TasEventNadeBlast			(const char* obj, unsigned slot, unsigned n, float effect);
void	TasEventNadeBlastActor		(unsigned slot, unsigned n, float effect, const Fvector& box_min, const Fvector& box_max, const Fvector& centre,
									 const Fvector& local, bool inside, bool crouch, const char* item, float power, float impulse, const Fvector& dir,
									 const Fvector& pos, float vanilla, bool stable, int replay, unsigned in_hash);
void	TasEventNadeHit				(float power, float impulse, bool ground, float health_a, float health_b, float stamina_a, float stamina_b,
									 unsigned short hdir);
// The live sites in the vanilla CExplosive::Explode (Begin after the list is built, End after the explosion box) and
// CExplosive::ExplodeWaveProcessObject (after the effect, power and impulse): pure reads, written only for an explosive
// whose initiator is the actor. remaining: the entries of the list left with this one (slot = the explosion's n - remaining).
class CPhysicsShellHolder;
void	TasEventNadeExplodeBegin	(unsigned short initiator, const Fvector& pos, const xr_vector<CPhysicsShellHolder*>& list);
void	TasEventNadeExplodeEnd		(unsigned short initiator, unsigned short weapon, const Fvector& pos, const Fvector& size);
void	TasEventNadeBlastLive		(unsigned short initiator, unsigned short weapon, CPhysicsShellHolder* obj, const Fvector& centre, const Fvector& expl_pos,
									 float effect, float hit, float impulse, float up_throw, unsigned remaining, float vanilla, bool stable, int replay,
									 const Fbox* stable_box, bool stable_inside, unsigned in_hash);

// Always called by CActor::Hit: keeps the hit record (engine TASHitRecordAdd) for a hit by another object while a program
// runs, and prints the hit line when tas_event_log is 1. A hit by the actor itself is kept only when its weapon is an
// explosive (design 2026-12-08-tas-grenade-prediction, N13): "actor(grenade blast)" for the explosion type,
// "actor(grenade fragment)" for any other; every other hit by the actor (a fall's strike) stays out. The record of such
// an own-explosive hit stores hit->weaponID, not the actor's id, because the engine's run check skips every record whose
// id is the actor's (TASReplayer.cpp FinishRunCheck); the hit line keeps the actor's id.
void	TasEventActorHit			(CActor* actor, const SHit* hit);

// tas_test_nohit 1 (only with -tas_test): CBulletManager::test_callback asks after its own random draw kept the hit;
// TRUE = take the vanilla "don't hit actor" branch (bullets not fired by the actor). Prints [tas_test] nohit.
bool	TasTestNoHit				(CObject* initiator);

// TAS, tas_ghost_bullets (design 2026-12-10-tas-ghost-bullets, D5): CBulletManager::test_callback calls it (behind
// tas_event_log) for a bullet of another sender that the switch ghosted through the actor:
//   ghost by=<sender name|-> id=<the bullet's parent_id>
// The line means this step's ray met the actor's bones; a nearer wall or object may still have stopped the bullet, so
// ghost lines are not hit counts. Runs on the mt_bullets worker: it formats into a local buffer and only reads.
void	TasEventGhost				(unsigned short sender_id, CObject* initiator);
