#pragma once

// The physics of the TAS editor's frozen world (design 2026-11-27-tas-physics-prediction, 4): the simulated set (the
// actor's character, the ghost projectiles of the actor's throws and the shells the run touched, which join it), the
// door rule of the scripted gates, the baselines a moved notice is measured from and the diagnostic dump. The world
// glue (TasEdWorld) owns the latch; this unit owns what the physics step asks while g_tas_world_frozen is set.

class CPHObject;
class CPhysicsShell;
class CPhysicsJoint;
class CKinematics;
class CMissile;
class CGameObject;
class ISpatial;
class CPhysicsShellHolder;
class CCharacterPhysicsSupport;
class CPHShell;

#include "core/TasEdBlastBand.h"

// How a simulated object treats another one it collides with (design 4.1, 4.2).
enum ETasEdPhysClass { eTasPhysSimulated, eTasPhysJoinable, eTasPhysStatic, eTasPhysForeignShell, eTasPhysForeignCharacter };

// The ramp state of a dead ragdoll's CCharacterPhysicsSupport the frozen world's update writes (design
// 2026-12-01-tas-corpse-ragdoll-prediction, 4.2, 5): the remaining times, the skin friction, the two stamps of the last
// update. pred_time is the float stamp m_Pred_Time, pred_ms the clock's ms m_tas_pred_time_ms.
struct STasEdRagdollRamp { float skel_remain; float skin_remain; float skin_remain_wound; float skin_friction; float pred_time; u32 pred_ms; };
// The box the bone refresh derives for a ragdoll's collide form (CCF_Skeleton's bv_box and bv_sphere; design 7): the
// visual's box grown by 0.05 and the visual's sphere. base_pick, the copy taken at the join and kept in the baseline
// pool, is overwritten by the refresh for an active shell, so it is unused there (it stands for a shell a restore
// leaves inactive, whose bones are not refreshed).
struct STasEdPickBox { Fbox bv_box; Fsphere bv_sphere; };
// A shell that joined the simulated set (design 4.1): its baseline is the state section 5 captures, taken before the
// step that met it wrote anything; moved: the moved notice was raised; scripted: its active scheme is not reproduced;
// live_projectile: a real CBolt/CGrenade a live part threw, simulated until destroy_time. woken: it joined awake through
// TasEdPhysJoinActivated with no baseline from before its wake (the fake missile a reject event activated), so an unjoin
// puts it back to sleep after its baseline (Task 2 fix round 1). join_tick: s_tick at the join (with the id and the
// baseline's content the key of the checkpoints' baseline pool, Task 2 fix wave B). base_xforms: the transform of
// every element at the baseline, in store order, which the moved notice is measured from (Task 1: the shell bytes of the
// baseline are Task 2's; an object whose root element is fixed, as the Garbage gate's frame, moves in its other elements).
// The corpse additions (design 2026-12-01-tas-corpse-ragdoll-prediction, 4.1, 4.2, 6): ragdoll: a dead CEntityAlive's
// ragdoll (tas_dead_ragdoll at the join); proc: the glue's processing gate, whether live would run the corpse's UpdateCL
// in the next tick; influenced / legacy: the notice rule's flags (core/TasEdPhysRule.h; eligible = influenced || legacy);
// touched_settling: bit 24 was raised for it; touch_xforms: the element transforms at its first touch by an influenced
// side when it was not eligible before (the moved test's reference then); base_ramp, base_pick: the ramp record and the
// pick box at the join (part of its baseline, kept in the checkpoints' baseline pool).
struct STasEdJoined { u16 id; CPHObject* ph; CPhysicsShell* shell; bool moved; bool scripted; bool live_projectile; bool woken; u32 destroy_time; u32 join_tick; xr_vector<u8> baseline;
					  xr_vector<Fmatrix> base_xforms;
					  bool ragdoll; bool proc; bool influenced; bool legacy; bool touched_settling; xr_vector<Fmatrix> touch_xforms;
					  STasEdRagdollRamp base_ramp; STasEdPickBox base_pick; };
// A ghost projectile (design 4.3): the frozen world's own shell for a throw, which no server object stands behind.
// dir: the throw direction (m_throw_direction, not normalised); pos: the point the live object's Position() holds after
// its UpdateCL in the current tick, which the tick's sample latches (TasEdPhysGhostActivatePending computes it).
struct STasEdGhost  { u32 serial; u32 kind; char section[32]; shared_str visual; Fmatrix matrix; float force; float air_k;
                      u32 throw_tick; u32 activate_tick; u32 end_tick; CPhysicsShell* shell; CKinematics* model; bool contact_tick;
                      Fvector dir; Fvector pos;
                      Fmatrix xform;        // pos's whole transform, the live object's XFORM (design 2026-12-07-tas-electra-bolt, B2)
                      Fmatrix xform_prev;   // xform of the tick before (the XFORM a zone's UpdateCL reads before the bolt's own)
                      Fvector ps_pos;       // CObject::PositionStack.back().vPosition, as the bolt's UpdateCL spatial_update keeps it
                      Fvector sp_centre;    // CObject::spatial.sphere.P, the centre of its sphere in the spatial tree (same rule)
                      u32 sched_due;        // Device.dwTimeGlobal at which the bolt's next scheduled update falls due (its
                                            // CObject::shedule_Update spatial_update(0.05, 0.05)); before its activation: the live fake's due time read at the throw, or 0 when there is none
                                            // (a grenade with TasFrozenGrenadesActive(): the virtual fake's clock from the throw on, 0 without one)
                      // The grenade prediction (design 2026-12-08-tas-grenade-prediction, N5, N6), for a grenade ghost thrown with
                      // TasFrozenGrenadesActive() (all zero otherwise): the thrown item's id (it lends its CExplosive part, N7);
                      // the destroy time (Device.dwTimeGlobal + fuse at the throw, compared with Level().timeServer()); the virtual
                      // fake's place and margin, which the scheduled updates use until the shell is activated; the fuse-uncertain
                      // flag and the fuse window (fuse_first..fuse_last, the frozen ticks of s_tick, 0 while it is not open);
                      // fuse_fired: a scheduled update found the destroy time reached; fuse_notice: the nadefuse notice was
                      // raised; exploded, the explosion's tick and place (the transform of the previous UpdateCL, latched by the
                      // fuse's update); explode_left: the float countdown of explode_duration (CExplosive::UpdateCL); remove_left:
                      // the frames after it until live destroys the object (u32(-1) while the countdown runs); d_last: the camera
                      // distance of the last scheduled update; d_tick: the camera distance at the scheduler phase of the tick before.
                      u16 item_id; u32 destroy_ms; Fvector hand_pos; float hand_margin;
                      bool fuse_edge; u32 fuse_first; u32 fuse_last; bool fuse_fired; bool fuse_notice;
                      bool exploded; u32 explode_tick; Fvector explode_pos; float explode_left; u32 remove_left;
                      float d_last; float d_tick;
                      // The take's second candidate place (design 2026-12-11-tas-cnpp-pipe-climb, A6, A7): a hand_alt take set alt
                      // and alt_pos (the actor's Position() at the take); until the activation each scheduled update also tests the
                      // cadence at alt_pos and marks the fuse uncertain where it differs.
                      bool alt; Fvector alt_pos; };
// A virtual fake (design 2026-12-08-tas-grenade-prediction, N5): the clock of the fake missile live spawns at the end of a
// grenade's MS_THREATEN, which the frozen world does not spawn. spawn_tick: s_tick of the spawn request; placed: the take
// set hand_pos (the fake's Position() while it is a child) and margin; due: Device.dwTimeGlobal of its next scheduled update,
// 0 before the scheduler registers it; uncertain: an update found a cadence step within the margin (or under an uncertain
// camera shake), or it was adopted from a real fake whose place or phase the live part's pace may have moved. alt, alt_pos:
// the take's second candidate place (design 2026-12-11-tas-cnpp-pipe-climb, A6, A7; a hand_alt take: the actor's origin).
struct STasEdNadeFake { u16 item_id; u32 spawn_tick; bool placed; Fvector hand_pos; float margin; u32 due; bool uncertain; bool alt; Fvector alt_pos; };
const u32 c_tas_nade_fakes_max	= 16;
// What the frozen throw of a grenade hands its ghost (TasEdPhysGhostThrow): the virtual fake's clock (clock: false without
// one, the cadence then starts at the activation and the fuse is uncertain), its place, margin and flag, the destroy time and
// the item's id; alt, alt_pos: the take's second candidate place (design 2026-12-11-tas-cnpp-pipe-climb, A7).
struct STasEdNadeClock { bool clock; u32 due; Fvector hand_pos; float hand_margin; bool uncertain; u32 destroy_ms; u16 item_id; bool alt; Fvector alt_pos; };
// The held grenade item of the actor (design 2026-12-11-tas-cnpp-pipe-climb, A3, A4): the frozen world's model of the item's
// own scheduled update, its UpdateCL and its HUD draw, which decide where its fake is taken. Nothing of the real item is
// written. id: the item; due: Device.dwTimeGlobal of its next scheduled update (CSheduler::TASGetItemTimes at the first frozen
// scheduler phase, then the model's), 0 when unknown; certain: the clock and the draw are the true run's (false after an
// advance or the dev host's freeze, for the active item at the freeze, and from an uncertainty of phase S or R on); model:
// the candidate worlds; hand_tick: s_tick of the last draw (u32(-1): none); ran_tick, ran_res: the last scheduled update
// (u32(-1): none) and its answer (0, 1, 2); the settle key of the last tick's end (key_valid; the actor's mstate_real, the
// item's state, the heading of the actor's XFORM, the torso's yaw less the heading and its pitch) and settle_tick, the tick
// it last changed; retired: its fake was thrown (no update, no line). Ticks are s_tick's.
struct STasEdNadeItem { u16 id; u32 due; bool certain; tased::SNadeItemModel model; u32 hand_tick; u32 ran_tick; int ran_res;
                        bool key_valid; u32 key_mstate; u32 key_state; float key_heading; float key_aim[2]; u32 settle_tick; bool retired; };
const u32 c_tas_nade_items_max	= 16;
// A door of the door table (design 4.5): the joint of bone "door" and the door action's state as the freeze read it.
struct STasEdDoor   { u16 id; CPhysicsJoint* joint; float low_limits; bool block; bool no_force; };
// What Lua holds for an object with a script binder (design 4.5): the binder's initialized and loaded, the active
// scheme ("" for none) and, for ph_door, the door action's block and low_limits and the scheme's no_force.
struct STasEdDoorLua { bool binder; bool initialized; bool loaded; char scheme[32]; bool has_action; bool block; float low_limits; bool no_force; };

bool  TasEdPhysSimulates      (CPHObject* obj);                 // frozen: the actor's character, a ghost shell or a joined shell
int   TasEdPhysClassify       (CPHObject* obj);                 // ETasEdPhysClass of an object a simulated one collides with
void  TasEdPhysTakeBaseline   (CPHObject* obj);                 // before CollideIntoGroup with a joinable obj2 (idempotent within a tick)
void  TasEdPhysJoin           (CPHObject* obj);                 // into the set with the baseline taken; makes no spatial query
void  TasEdPhysDropBaseline   (CPHObject* obj);                 // CollideIntoGroup met no contact geometry
void  TasEdPhysSortCollide    (xr_vector<ISpatial*>& results);  // frozen: by the freeze-time key (design 4.2)
bool  TasEdPhysCheckRecentlyDisabled(CPHObject* obj);           // frozen: whether check_recently_deactivated runs for obj
// sched_due: the scheduler's next due time of the live fake missile the throw stands for (a fake left from a live part,
// CSheduler::TASGetItemTimes), 0 when there is none (the frozen world spawned no fake: the bolt's cadence starts at its activation).
// nade: a grenade thrown with TasFrozenGrenadesActive() (design 2026-12-08-tas-grenade-prediction, N5): its ghost takes the
// virtual fake's clock and ends by its explosion; sched_due is then not read.
u32   TasEdPhysGhostThrow     (CMissile& missile, const Fmatrix& matrix, const Fvector& dir, float force, u32 kind, u32 fuse_ms, u32 sched_due = 0,
                               const STasEdNadeClock* nade = 0);  // the ghost serial, 0 when full
// The virtual fakes (design 2026-12-08-tas-grenade-prediction, N5), with TasFrozenGrenadesActive() only.
void  TasEdPhysFakeSpawn      (CMissile& item);                 // frozen spawn_fake_missile of the actor's grenade: one virtual fake per item id
bool  TasEdPhysFakeTake       (u16 item_id, STasEdNadeClock& out);  // the frozen throw takes (and removes) the item's virtual fake; FALSE without one
// T4's reads: whether a grenade ghost with an uncertain fuse has its fuse window open on this tick and lies within reach of
// p (its explosion place once exploded); section: its section.
bool  TasEdPhysFuseUncertainNear(const Fvector& p, float reach, LPCSTR& section);
void  TasEdPhysGhostActivatePending();                          // frozen: at the frame phase of the live reject handling (design 4.3)
// Frozen, in the scheduler pass: the scheduled updates of the flying bolts that fall due before `before` (and before the pass's
// Device.dwTimeGlobal) run their spatial_update(0.05, 0.05), in due order (design 2026-12-07-tas-electra-bolt, B2). A predicted
// zone calls it with its own due time before its feel_touch_update; TasEdPhysGhostActivatePending runs the rest of the pass.
void  TasEdPhysGhostSchedule  (u32 before);
// Frozen, before the frame's ProcessGameEvents: latches the held grenade items' act, proc and hud flags for phase S's
// 'nade item' line (design 2026-12-11-tas-cnpp-pipe-climb, section 10, fixer round 2). Print only.
void  TasEdPhysNadeItemsLatch ();
void  TasEdPhysThrowSpin      (Fvector& a_vel);                 // the three ::Random draws, then the private spin (design 4.4)
// prediction_start: the freeze starts a prediction (the first boot, CSession::TakeOver); false for an advance and the dev
// host (design 2026-12-11-tas-cnpp-pipe-climb, A3: the held grenade items' clock is then not certain).
void  TasEdPhysFreezeBegin    (bool prediction_start);           // live -> frozen, before g_tas_world_frozen is set (design 4.5, 4.1)
void  TasEdPhysDoorTick       ();                               // frozen: where the live world updates ph_commander_scripts
void  TasEdPhysStepsBegin     ();                               // frozen: before the tick's steps (the ragdoll cost count, logging only)
void  TasEdPhysTickEnd        ();                               // frozen: after the tick's physics: ends, samples, moved notices, visuals
void  TasEdPhysTeardownGhosts ();                               // without a touch step (design 4.3)
void  TasEdPhysReset          ();                               // set, ghosts (torn down), doors, keys emptied: live run start, session end, level destruction
void  TasEdPhysForget         (CPHObject* obj);                 // frozen, tas_editor_predict_loot: a shell destroyed (deactivate_physics_shell) leaves the glue's lists
// A predicted drop's item (tas_editor_predict_drops, design 2026-12-05-tas-drop-prediction D3) is parked: never joined,
// baselined or tracked (can_join is false for it; TasFrozenWindows.h TasFrozenIsParkedDrop), and NearCallback vetoes it.
void  TasEdPhysVisualUpdate   ();                               // joined and left shells' transforms into their objects (design 4.6)
bool  TasEdPhysReadDoorLua    (CGameObject* object, STasEdDoorLua& out);  // FALSE on a Lua error (logged once) or without a level
void  TasEdPhysDump           (float radius);                   // tas_editor_physics_dump (design 4.7)
// Task 1's additions to the interface (design 4.1, 4.3).
void  TasEdPhysJoinActivated  (CPHObject* obj);                 // frozen, at a step's start: a joinable shell an engine path other than a contact woke joins
bool  TasEdPhysTearingDown    (CPHObject* obj);                 // obj is a ghost torn down without a touch step: it collides with nothing
void  TasEdPhysLogForeign     (u32 notice, CPhysicsShellHolder* other, CPHObject* by);  // the foreign contact notice's log line, once per object and freeze
// For the savestate (design 5).
xr_vector<STasEdJoined>& TasEdPhysJoined();
xr_vector<STasEdGhost>&  TasEdPhysGhosts();
xr_vector<STasEdDoor>&   TasEdPhysDoors();
u32&  TasEdPhysTick          ();                                // the frozen tick counter the ghost ticks are counted in
u32&  TasEdPhysSerial        ();                                // the last ghost serial given (Task 1: a checkpoint must restore it with the tick, or a re-run's records carry other serials)
xr_vector<STasEdNadeFake>& TasEdPhysNadeFakes();                // the virtual fakes (design 2026-12-08-tas-grenade-prediction, N5, N14)
bool& TasEdPhysAdoptPending  ();                                // a freeze's real fakes are still to be adopted at the first frozen scheduler phase
xr_vector<STasEdNadeItem>& TasEdPhysNadeItems();                // the held grenade items (design 2026-12-11-tas-cnpp-pipe-climb, A3, A9)
void  TasEdPhysCaptureShell  (CPhysicsShell& shell, xr_vector<u8>& out);
void  TasEdPhysRestoreShell  (CPhysicsShell& shell, const xr_vector<u8>& in);
CPhysicsShell* TasEdPhysCreateGhostShell(STasEdGhost& g);       // model instance + shell, not activated
// Task 2's additions (design 5, the orchestrator's ruling R12): the rest of the glue's state a checkpoint holds.
xr_vector<u16>&          TasEdPhysNever       ();               // the live-part projectiles that left the set for good
xr_map<ISpatial*, u32>&  TasEdPhysSeen        ();               // the collide sort's first-seen order of objects without a freeze key
u32&  TasEdPhysSeenCount     ();
xr_vector<u32>&          TasEdPhysContactPrev ();               // the ghosts with a contact in the last tick (the log line's streak; no state of the prediction)
void  TasEdPhysClearDispLog  ();                                // the displacement log's maxima (evidence only) and the pre-wake baselines: emptied by a restore
class CPhysicsShellHolder;
void  TasEdPhysBeforeWake     (CPhysicsShellHolder* ref);       // frozen: an engine path is about to wake ref's shell (the activation shape's depth callback): its baseline first
bool  TasEdPhysGhostRecreate (STasEdGhost& g);                  // a restore: the ghost's model and shell, activated as at its activation but at rest and without the spin's draws
// The dead ragdolls of design 2026-12-01-tas-corpse-ragdoll-prediction (4.1-4.3, 5-8).
void  TasEdPhysRagdollUpdate  ();                               // frozen, in CLevel::OnFrame where live's Objects.Update runs UpdateCL: the joined ragdolls' ramps
void  TasEdPhysJoinByContact  (CPHObject* by, CPHObject* obj, bool was_active);  // NearCallback's joinable branch: the join with the joiner's flags, then the contact
void  TasEdPhysContact        (CPHObject* a, CPHObject* b, bool was_active_b);   // NearCallback: a contact between two simulated objects (the notice rule)
bool  TasEdPhysNoticeEligible (CPHObject* obj);                 // the actor, a ghost, or a joined entry that is influenced or legacy
void  TasEdPhysForeignContact (u32 notice, CPhysicsShellHolder* other, CPHObject* by);  // a foreign contact's notice (when by is eligible) and its log line
bool  TasEdPhysIsDeadRagdoll  (CPHShell* shell);                // the class test of a dead ragdoll, without the splitter part (the savestate's check)
CCharacterPhysicsSupport* TasEdPhysRagdollSupport(u16 id);      // the support of a dead ragdoll's object, NULL for another
void  TasEdPhysRagdollBones   (u16 id);                         // the bone refresh of design 7 (the bones, the visual box, the box counter pinned)
void  TasEdPhysRagdollBonesAll();                               // TasEdPhysRagdollBones for every joined ragdoll
bool  TasEdPhysRampRead       (u16 id, STasEdRagdollRamp& out); // FALSE without a dead ragdoll's support
void  TasEdPhysRampWrite      (u16 id, const STasEdRagdollRamp& in);
bool  TasEdPhysPickRead       (u16 id, STasEdPickBox& out);     // FALSE without a collide form
void  TasEdPhysPickWrite      (u16 id, const STasEdPickBox& in);

