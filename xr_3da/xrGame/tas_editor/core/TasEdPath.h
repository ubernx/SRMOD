#pragma once

// The path of a TAS editor session: one sample per simulation tick, as the trace recorder of
// xr_3da/TASTrace.cpp writes them plus what the editor needs besides (spec 7.2, 11.6). The
// predicted path and the path of a live run are both a CPath. Definitions are in TasEdPath.inl.

#include <string>
#include <vector>

namespace tased {

struct SSample {
	unsigned long long tick, steps; unsigned time_ms;                     // absolute values of the trace record
	float pos[3], vel[3], yaw, pitch; unsigned mstate, mstate_wishful; int airborne;
	float body[3]; float health, power;                                    // physics body position, conditions
	unsigned contact, notices;                                             // ETasEdContact and ETasEdNotice bits latched during the tick before
	unsigned flags;                                                        // bit 0: the strafebot steers on this tick (set afterwards from the jump summaries); bit 1: kSampleFlagLive; bit 2: kSampleFlagFromRestore
	unsigned cell_begin, cell_end; int wait_kind;                          // the replayer's dispatch of this tick
	int item;                                                              // the opcode of the pulse the tick's item notice names (tasg::opTrigger*), 0 for none; not a trace field (design 2026-11-25-tas-pulses-keep-prediction, 7)
	// E1 (plan 2026-12-03-tas-loot-live-vs-true): what the judge of a live run compares besides the trace record
	// (JudgeLiveExtras). Not in the trace line (format_line), so path hashes, exported traces and stored keys keep
	// their meaning.
	float weight;                                                          // the actor's inventory TotalWeight, kg
	unsigned items, belt;                                                  // the actor's inventory m_all and m_belt counts
	unsigned inv_hash, bag;                                                // FNV-1a of "<section>:<rounds>;" in m_all order, and of the bag in the inventory window's order (no conditions)
};
// Bits of SSample copied from the game module, named once for the core and the panels.
const unsigned kSampleContactWall = 1u << 1;   // SSample::contact bit 1; mirrors eContactWall of ETasEdContact (TasEdWorld.h): the actor touched a wall
const unsigned kNoticeLevelChanger = 16;       // SSample::notices bit 4; mirrors eNoticeLevelChanger of the game module
const unsigned kSampleFlagBotSteers = 1;       // SSample::flags bit 0: the strafebot steers on this tick (set from the jump summaries)
// SSample::flags bit 2: the sample was recorded in a world that descends from a checkpoint's restore (a prediction made
// from a checkpoint). Provenance, not state: no comparison of samples, no path hash, no exported trace and no
// statistic reads it, and the path cache does not store it.
const unsigned kSampleFlagFromRestore = 1u << 2;
// SSample::flags bit 1: the sample was recorded in a live world, the part of an advanced path before its epoch tick
// or a path of the live prediction (plan 3 Task 9, CSession::RequestAdvance). Like bit 2 it is read by no comparison
// of samples, no path hash, no exported trace and no statistic; the path cache stores it with the sample, and the
// timeline marks the epoch from IEditorModel::WorldEpochTick, not from it. It is set on samples pushed while the
// world is live: a compare run in a live world that finds a recorded sample equal keeps that sample as it was, with
// or without the bit, so the bit says "recorded live", not "a live world reproduced it" (only the dump reads it).
const unsigned kSampleFlagLive = 1u << 1;

// The notices of the frozen world (SSample::notices), one bit each as ETasEdNotice of the game module
// (TasEdWorld.h) has them, and what the editor says about them (spec W3, W6, W9; plan 3 Task 24). The
// unvouching set ends the trust in the prediction from its tick on (the game module's session uses the
// same set); a near character and a suppressed tutorial callback are point notices only (W6); the death
// of the actor is a horizon of its own, never a notice mark.
const unsigned kNoticeShellContact = 1u << 0, kNoticeCharacterContact = 1u << 1, kNoticeBreakable = 1u << 2, kNoticeAnomaly = 1u << 3;
const unsigned kNoticeScriptZone = 1u << 5, kNoticeTutorial = 1u << 6, kNoticeCapture = 1u << 7, kNoticeNearCharacter = 1u << 8;
const unsigned kNoticeForeignEvent = 1u << 9, kNoticeDeath = 1u << 10, kNoticeBeyondOnline = 1u << 11;
// The change-level box's verdicts (design 2026-11-24-tas-levelchange-gate 5.7): point notices raised at the touch
// tick. Approved is approximate in the frozen world (the geometric changer contact stands for it). Neither
// ends the trust in the prediction: a rejected box warps the actor and the run goes on, and the approved
// verdict ends a live run.
const unsigned kNoticeLevelChangeApproved = 1u << 12, kNoticeLevelChangeRejected = 1u << 13;
// Exact: the verdict was found by the game's own contact test (an exact check in force), not by the frozen
// world's approximate sphere, so its words drop "(approximate)". Stays: the rejected changer has no reject
// point, so the actor is not warped. Point bits too.
const unsigned kNoticeLevelChangeExact = 1u << 14, kNoticeLevelChangeStays = 1u << 15;
// A pulse of a frozen run that the session leaves out (design 2026-11-25-tas-pulses-keep-prediction, 7): not run and
// unvouching (the live game does something the frozen world does not, or the main menu is only mirrored), or not run
// and without effect on the actor (a point notice). SSample::item says which pulse.
const unsigned kNoticeItemNotRun = 1u << 16, kNoticeItemNoEffect = 1u << 17;
// Pseudo item codes outside the trigger range (100 to 124) for SSample::item (design 2026-12-01-tas-corpse-use-prediction,
// 7): a mouse1click or mouse2click left out because the loot window mirror takes it, on a corpse that still holds items.
// PulseKeyword names them "mouse1click" and "mouse2click"; NoticeReasonItem gives them their own sentence for bit 16 and 17.
const int kItemLootClick1 = 125, kItemLootClick2 = 126;
// The weapon actions of a frozen run (design 2026-11-27-tas-fire-zoom-prediction, 6): fire and zoom run, and what reaches
// outside the actor is left out. A shot's bullet is not flown (a point notice that makes no mark: NoticeMarksAdd); the
// automatic reload and a launcher are not run (unvouching; the automatic reload only with tas_editor_predict_reload 0 or for
// launchers, rockets, tri-state reloads and an unload into a new box: design 2026-12-05-tas-reload-prediction); a thrown
// grenade's explosion is not simulated (unvouching); a thrown bolt only flies (a point notice). The flights of both are the editor's (core/TasEdProjectile.h).
const unsigned kNoticeShot = 1u << 18, kNoticeReload = 1u << 19, kNoticeLauncher = 1u << 20, kNoticeGrenade = 1u << 21, kNoticeBolt = 1u << 22;
// A joined physics object (a door, a gate, a box the actor or a thrown projectile touched) that the frozen world simulates
// as live moved from where the run met it (design 2026-11-27-tas-physics-prediction, 4.1 and 6.3): a point notice that
// makes a mark, named after the object.
const unsigned kNoticeObjectMoved = 1u << 23;
// A joined dead body that still settled by itself was touched by the prediction (the actor or a thrown projectile; design
// 2026-12-01-tas-corpse-ragdoll-prediction, 6): live it may lie a little elsewhere. A point notice that makes a mark, named.
const unsigned kNoticeSettlingContact = 1u << 24;
// An operation the frozen world refuses and the live game runs (plan 2026-12-03-tas-loot-live-vs-true, A5): eat, drop,
// the fall of a predicted drop with tas_ignore_item_collision 0 (design 2026-12-05-tas-drop-prediction, D4), attach/detach, artefact activation, unload magazine, an actor key the inventory window forwards, a corpse's info
// portions, the loot of a dead stalker whose death drop is not in the save, firing a weapon whose condition is random per
// run. Unvouching, named: the sample's notice object (the moved name) holds "<kind>|<name>" (NoticeReason).
const unsigned kNoticeNotPredicted = 1u << 25;
// The game's UI under the switch tas_replayer_ui_isolation 0 (plan 2026-12-03-tas-loot-live-vs-true, D): the live run and the
// true run keep the cursor the last run or the menu left and decide the double click by real time, the prediction uses a
// fresh cursor and the tick clock. A window click before any cursorX/cursorY of the program uses the leftover cursor: a
// point notice (bit 26). Every double click of the program, two presses on one cell 1 to kUiDoubleClickMaxTicks ticks apart
// (UiDoubleClickNotice), is decided by real time there: a warning that keeps the prediction vouched for up to
// kUiDoubleClickWarnTicks ticks apart (bit 27; it is lost only by a frame stall of 250 ms between the presses), unvouching
// from kUiDoubleClickWarnTicks + 1 on (bit 28; the answer depends on the pace). Bits 27 and 28 are named: the sample's notice
// object is "dbclick|<K>", K the ticks between the presses (NoticeReason). With the switch 1 neither is raised.
const unsigned kNoticeUiLeftover = 1u << 26, kNoticeUiDoubleClick = 1u << 27, kNoticeUiDoubleClickRealTime = 1u << 28;
// A predicted zone (an electra; design 2026-12-06-tas-electra-prediction, E5, E6) strikes in the prediction: a point notice
// that makes a mark, named by the sample's notice object: "<zone>" a strike on the actor, "<zone>|edge" one near its cut-off
// that live may not deliver, "<zone>|nostrike" one near its cut-off that the prediction did not deliver and live may (both
// without an effect on the path), "<zone>:<object>" a strike on another object, not delivered ("<zone>:@wake" the thrown bolt
// of the prediction wakes the zone, "<zone>:@bolt" the zone strikes it; design 2026-12-07-tas-electra-bolt). What decides the path near
// a strike is said by bit 25 kinds: zonecut, zonegate, zonehit, zonebolt, zonetaint (NoticeReason). The live judge takes
// the ticks of the strikes on the actor (every bit-29 sample whose object has no ':') as hits (ZoneStrikeHitsActor).
const unsigned kNoticeZoneStrike = 1u << 29;
// A grenade of the prediction (design 2026-12-08-tas-grenade-prediction, N12; with tas_editor_predict_grenades 1). Both are
// point notices that make a mark, both named, neither unvouching. Bit 30 (short name "grenade"): "<section>|throw" a frozen
// throw (its flight and explosion are predicted; it takes the place of bit 21), "<section>|boom|<chars>|<objects>|<frag>|
// <before>|<after>" its explosion (BlastBoomObject), "<section>|stable|<e>|<h>|<letters>" the exact blast hit on the actor
// with tas_grenade_stable 1 (BlastStableObject; design 2026-12-09-tas-grenade-stable, S9: it takes the place of bit 31).
// Bit 31 (short name "grenade hit"): the blast lands on the actor,
// approximate, "<section>|hit|<e>|<lo>|<hi>|<h>|<hlo>|<hhi>|<letters>" (BlastHitObject); user ruling Q2: the path after it
// stays vouched. A tick has one notice object: a bit 25 name or a malformed one reads a neutral sentence. The judge and the
// Verify tolerance read bit 31 itself, never the name.
const unsigned kNoticeBlast = 1u << 30, kNoticeBlastHit = 1u << 31;
const unsigned kNoticeBits = 32;                      // bit 31 (kNoticeBlastHit) is the last: every bit of SSample::notices is used
// Whether a bit-29 sample's notice object names a strike on the actor (or one live may deliver to it): no ':' in it.
bool ZoneStrikeHitsActor(const char* object);
const unsigned kNoticesUnvouching = kNoticeShellContact | kNoticeCharacterContact | kNoticeBreakable | kNoticeAnomaly | kNoticeLevelChanger
	| kNoticeScriptZone | kNoticeCapture | kNoticeBeyondOnline | kNoticeForeignEvent | kNoticeItemNotRun | kNoticeReload | kNoticeLauncher | kNoticeGrenade
	| kNoticeNotPredicted | kNoticeUiDoubleClickRealTime;
// The bits whose reason names the sample's notice object (CSession::MovedObjectName): the moved object, the settling body,
// the operation that is not predicted, the ticks between the presses of a double click, the scripted zone ("zone|<name>").
const unsigned kNoticesNamed = kNoticeObjectMoved | kNoticeSettlingContact | kNoticeNotPredicted | kNoticeUiDoubleClick | kNoticeUiDoubleClickRealTime
	| kNoticeScriptZone | kNoticeZoneStrike | kNoticeBlast | kNoticeBlastHit;
const unsigned kNoticesPoint = kNoticeNearCharacter | kNoticeTutorial | kNoticeLevelChangeApproved | kNoticeLevelChangeRejected
	| kNoticeLevelChangeExact | kNoticeLevelChangeStays | kNoticeItemNoEffect | kNoticeShot | kNoticeBolt | kNoticeObjectMoved | kNoticeSettlingContact
	| kNoticeUiLeftover | kNoticeUiDoubleClick | kNoticeZoneStrike | kNoticeBlast | kNoticeBlastHit;
// The notice objects of bits 30 and 31 (design 2026-12-08-tas-grenade-prediction, N12), as the game module writes them.
// BlastThrowObject: "<section>|throw". BlastBoomObject: "<section>|boom|<chars>|<objects>|<frag>|<before>|<after>": the
// living characters and the other objects in the blast that the prediction does not move, the fragment class (frag: "-"
// none, a permille number for a direct hit's estimate, "r" only after a bounce, "rr" only after two or more bounces, "s"
// when the actor is within frags_r and tas_grenade_stable 1 keeps the actor's own fragments off it) and the fuse window
// (before and after: how many ticks earlier or later live can explode; 0 and 0 is a certain fuse).
// BlastHitObject: "<section>|hit|<e>|<lo>|<hi>|<h>|<hlo>|<hhi>|<letters>": the blast's effect and its band, the health
// after the hit and its band (the caller formats the numbers; they are read back as they are), letters from t (a living
// character in the blast), b (the actor's box class undecided), s (stance not measured), f (fuse uncertain), or "-" for
// none. The caller keeps the whole name under 64 characters (the tick's name buffer).
// BlastStableObject (design 2026-12-09-tas-grenade-stable, S9 and round 2 ruling 2): "<section>|stable|<e>|<h>|<letters>":
// the exact effect (two decimals) and the health after the hit (three decimals), letters "-", "f" (fuse uncertain), "t" (a
// living character in the blast: the launch's end is not predicted) or "ft".
std::string BlastThrowObject(const char* section);
std::string BlastBoomObject(const char* section, unsigned chars, unsigned objects, const char* frag, unsigned before, unsigned after);
std::string BlastHitObject(const char* section, const char* e, const char* lo, const char* hi, const char* h, const char* hlo, const char* hhi, const char* letters);
std::string BlastStableObject(const char* section, const char* e, const char* h, const char* letters);
// The grenade section a tick's notice object names: the text before the first '|' of a bit 30 or bit 31 object (its second
// field throw, boom, hit or stable), the name part up to its first space of the bit 25 kinds that can take a blast hit's tick
// (nadehit, nadefuse); empty for any other object (the judge then names "grenade blast").
std::string BlastObjectSection(const char* object);
const unsigned kUiDoubleClickWarnTicks = 10, kUiDoubleClickMaxTicks = 125;
// The notice bit of two presses on one cell gap ticks apart under the switch 0: 0 for 0 ticks (one frame, decided the same
// in every run) and for more than kUiDoubleClickMaxTicks, kNoticeUiDoubleClick for 1 to kUiDoubleClickWarnTicks,
// kNoticeUiDoubleClickRealTime for kUiDoubleClickWarnTicks + 1 to kUiDoubleClickMaxTicks.
unsigned UiDoubleClickNotice(unsigned gap);
// The words of the two switch-0 notices, as NoticeReason says them for bits 26 to 28 (gap 0: the double click's gap is not
// known, its words leave it out).
std::string UiLeftoverText();
std::string UiDoubleClickText(unsigned tick, unsigned gap);
// The short name of one notice bit (0 to kNoticeBits - 1), as tas_editor_dump and a DIFFERS reason name it.
const char* NoticeName(unsigned bit);
// The grammar's keyword of a trigger opcode (tasg::opTriggerInventory to tasg::opTriggerMouse2Click: "use", "quickload",
// "timedeccel", ...), of the pseudo items kItemLootClick1 and kItemLootClick2 ("mouse1click", "mouse2click"), "" for any
// other value. Names the pulse of a sample's item.
const char* PulseKeyword(int opcode);
// A change-level verdict among the bits is said in its words (LevelChangeVerdictText, with warp_pos for a rejected
// one), after the first bit's sentence when that is another bit.
// The reason of a notice in words, for the notices of one tick: the sentence of the first unvouching
// bit (the first bit when none unvouches), for example "shape contact with a level changer at tick 412"
// or "objects beyond the online radius are not loaded (from tick 566)", followed by the short names of
// the other bits ("; also: script zone"). Empty for no bit. item: the keyword of the pulse the item bits (16, 17)
// name (PulseKeyword of the sample's item); null or empty reads "a pulse". object: the name of the object the moved bit
// (23) or the settling-contact bit (24) names (the sample's notice object); null or empty reads "an object". For bit 25
// (not predicted) object is "<kind>|<name>": kind eat, drop, attach, detach, artefact, unload, key, info, deathdrop or
// fire; the reason names the operation, the item (or key, or corpse) and why the prediction does not run it. For bits 27 and
// 28 (a double click decided by real time) object is "dbclick|<K>" (UiDoubleClickText). For bit 5 (a scripted zone) object
// "zone|<name>" names the zone ("the actor is in scripted zone <name> at tick N"); any other object reads "a scripted zone".
// For bit 30 and bit 31 object is the grenade's (BlastThrowObject, BlastBoomObject, BlastStableObject, BlastHitObject); a bit 25 name or a
// malformed one reads "a grenade mark at tick N" (bit 30), "a grenade's blast hits the actor at tick N (approximate)" (bit 31).
// Bit 25's grenade kinds (design 2026-12-08-tas-grenade-prediction, N12): nadehit ("<section>[ q<slot>/<others>][ m][ z]"),
// nadefuse, nadeobj, nadepush and nadeskip.
std::string NoticeReason(unsigned notices, unsigned tick, const float* warp_pos = 0, const char* item = 0, const char* object = 0);
// NoticeReason for a sample's item code (SSample::item, SNoticeMark::item): names the pulse by PulseKeyword, and gives the
// loot click pseudo items (kItemLootClick1, kItemLootClick2) their own sentence for bit 16 and 17 (design
// 2026-12-01-tas-corpse-use-prediction, 7). Callers that hold the item code use it.
std::string NoticeReasonItem(unsigned notices, unsigned tick, const float* warp_pos, int item, const char* object = 0);
// The words of a change-level verdict at a tick, as the world's label, the statistics tile and the console dump
// say them: "level change approved at tick N (approximate)" or "level change rejected at tick N, warped to x, y, z"
// (warp_pos: the actor position of the first sample after the rejected one, where the warp landed; null leaves
// the warp out; the stays bit says "no reject point (stays inside)" instead). The exact bit drops "(approximate)".
// Empty when notices carries neither verdict bit.
std::string LevelChangeVerdictText(unsigned notices, unsigned tick, const float* warp_pos);
// The marks of a path's notices, the places where the timeline and the world show a notice: a mark
// stands on the tick where a notice bit appears that the path did not have in the kNoticeMarkGapTicks
// ticks before (a notice that lasts, the script zone the actor stands in, is one mark, not one per tick);
// bits that appear on the same tick share one mark. Unvouching marks carry the reason, point marks are
// drawn smaller. At most kNoticeMarksMax marks; the death bit and the shot bit make none. The scan is fed one sample
// after the other (NoticeMarksAdd), so that the session's path and the model's samples use one rule.
// item: the sample's item (the pulse the item bits name), 0 for none, and 0 also when no fresh bit of the
// mark names it (a fresh no-effect bit next to a stale not-run bit).
// named: the sample's notice object ("<kind>|<name>", CSession::MovedObjectName), read only for bit 25
// (kNoticeNotPredicted), bit 29 (kNoticeZoneStrike), bit 30 (kNoticeBlast) and bit 31 (kNoticeBlastHit): each not-predicted operation has its own object, so bit 25 is
// fresh again within the gap when its object differs from the object of the last bit-25 sample (the eat of a medkit 3
// ticks after the info transfer of the corpse it came from gets its own mark; the shots of one random-condition weapon
// stay one mark). Bit 29 is fresh again within the gap when a strike on the actor (ZoneStrikeHitsActor) has another
// object than the last bit-29 sample (a strike 10 ticks after the thrown bolt's "<zone>:@wake" or "<zone>:@bolt" gets its
// own mark; the wakes and the strikes on the bolt stay one mark; design 2026-12-07-tas-electra-bolt). Bits 30 and 31 are
// each fresh again within the gap when their object differs from the object of the last sample of that bit (a grenade's
// explosion 3 ticks after another grenade's throw, a second blast hit; design 2026-12-08-tas-grenade-prediction, N12). Null
// keeps the gap rule alone.
struct SNoticeMark { unsigned tick; unsigned bits; bool unvouching; int item; };
const unsigned kNoticeMarkGapTicks = 25;
const size_t kNoticeMarksMax = 256;
struct SNoticeScan { unsigned last[kNoticeBits]; bool seen[kNoticeBits]; unsigned named_hash; bool named_seen; unsigned zone_hash; bool zone_seen;
	unsigned blast_hash; bool blast_seen; unsigned blast_hit_hash; bool blast_hit_seen; };
void NoticeMarksBegin(SNoticeScan& scan, std::vector<SNoticeMark>& out);
void NoticeMarksAdd(SNoticeScan& scan, unsigned tick, unsigned notices, std::vector<SNoticeMark>& out, int item = 0, const char* named = 0);

enum EHorizon { eHorizonNone = 0, eHorizonEnd, eHorizonStall, eHorizonItem, eHorizonDeath, eHorizonLimit };
class CPath {
public:
	void Clear(); void Truncate(size_t count); void Push(const SSample& s);
	size_t Size() const; const SSample& At(size_t index) const;           // index 0 is the start tick
	void ClearFlags(size_t index, unsigned bits);                         // the provenance bit of a sample a reload confirmed (kSampleFlagFromRestore)
	unsigned Hash() const;   // FNV-1a over the formatted trace lines of all samples (tick, steps and time relative to sample 0), as the trace recorder hashes
	// The same hash over the first count samples only, and the running hash after every block samples into prefix (when
	// block > 0): the run check's run_hash and run_blocks (plan 2026-12-03-tas-loot-live-vs-true, R). HashPrefix(Size(), 0, v) == Hash().
	unsigned HashPrefix(size_t count, unsigned block, std::vector<unsigned>& prefix) const;
	static int FirstDifference(const CPath& a, const CPath& b, size_t count, std::string& out_field);   // over the first count samples; -1 when equal
private:
	std::vector<SSample> m_samples;
};

// The comparison of a live run with the predicted path (spec 7.7, 11.6, amendment X3), over the
// fields of the trace record (CPath::FirstDifference). Verified: equal over the common length and
// the live run reached the prediction's end. Verified to the horizon: the prediction stops at a
// horizon other than the script's end (horizon_tick, its last sample) and the live run followed
// it up to there. Differs: at tick (an index into the paths) in field; a live run that ended before
// the prediction did differs at its end, field "length". When the prediction stops at an item the
// frozen world did not run and the live run's sample of the last predicted tick ran a cell past the
// prediction's (cell_end), the live run executed the item on that tick: the comparison covers the
// ticks before it, whatever the lengths, and horizon_tick is the last one compared (-1 for an item on
// tick 0, which JudgeLiveRun reads as a comparison that proves nothing: eVerdictUnchanged, tick -1).
enum ECompareResult { eCompareVerified = 0, eCompareVerifiedToHorizon, eCompareDiffers };
// at_break: the verdict of a live run that stopped at its break cell, with the prediction going on past it (JudgeLiveRun, eLiveEndBreak).
struct SCompare { ECompareResult status; int tick; std::string field; int horizon_tick; bool at_break; };   // tick and horizon_tick -1 when not set

// Verify within blast spread (design 2026-12-08-tas-grenade-prediction, N18). A blast hit on the actor (kNoticeBlastHit) is
// approximate: from the first predicted sample with that bit on, position and velocity are compared within limits.
// from: the index of the first predicted sample with kNoticeBlastHit, -1 for none (FirstBlastHit). pos (m), vel (m/s): the
// limits; pos <= 0 turns the tolerance off. ticks: how many samples the matching predicted sample may lie before or after.
struct SBlastTolerance { int from; float pos, vel; unsigned ticks; };
// What the tolerance did. used: some live sample at or after from was not bit-equal and the limits passed it. pos, vel: the
// largest position distance and velocity difference accepted (per sample the smallest over the predicted samples within the
// slack that pass both limits). tick: the sample index of the largest accepted position distance, -1 for none. diff_pos,
// diff_vel: at a blast-spread difference, the smallest position distance within the slack, and the smallest velocity
// difference among the samples inside the position limit (-1 when there is none).
struct SBlastSeen { bool used; float pos, vel; int tick; float diff_pos, diff_vel; };
// The two fields of a difference the tolerance found ("pos (blast spread)": no predicted sample within the slack lies inside
// the position limit; "vel (blast spread)": some do, none of them inside the velocity limit).
const char kFieldBlastPos[] = "pos (blast spread)";
const char kFieldBlastVel[] = "vel (blast spread)";
// The first sample of a path with kNoticeBlastHit, -1 for none.
int FirstBlastHit(const CPath& path);
// CPath::FirstDifference with the blast tolerance. With tol.from < 0 or tol.pos <= 0 it is FirstDifference, bit for bit.
// Else the samples before tol.from are compared by FirstDifference's rules; from tol.from on a live sample i agrees when
// tick, steps and time_ms agree exactly at i (relative to sample 0) and it is bit-equal in every field of FirstDifference,
// or some predicted sample j with |j - i| <= tol.ticks lies within tol.pos (distance) and tol.vel (the difference vector's
// length) of it; yaw, pitch, mstate, mstate_wishful and airborne are not compared from tol.from on. The length rule at the
// end is FirstDifference's. seen (may be null) is filled anew.
int FirstDifferenceBlast(const CPath& predicted, const CPath& live, size_t count, const SBlastTolerance& tol, SBlastSeen* seen,
	std::string& out_field);
// tol, seen: the blast tolerance for every compare made (FirstDifferenceBlast); null is today's exact compare.
ECompareResult CompareForStatus(const CPath& predicted, EHorizon horizon, const CPath& live, SCompare& out,
	const SBlastTolerance* tol = 0, SBlastSeen* seen = 0);

// How a live run ended, and what its comparison does to the verification (fix round 1 of Task 9). A run
// that ended by request or at a level changer is compared over the ticks it covered: a difference there
// is a difference; when they agree, a run stopped by request proves nothing (the verification stays as
// it was, out.tick is its last tick), and a run that reached a level changer is verified (reaching the
// changer is the end of a level script's run; out.tick is its last tick). A run that ended with its
// script (or at the break cell) is judged by CompareForStatus. A run that ended at the actor's death is
// judged like one stopped by request (fix round 2 of Task 10). A run that ended because it ran far past
// the prediction's last tick is judged by CompareForStatus, and when the prediction ends with the
// script's end and every predicted tick agrees, it differs in length at the first tick past the
// prediction: the program did not end where the prediction says.
// A run that stopped before a live-stop item (eLiveEndBreak: quicksave, quickload, escape, a live-stop console) while the
// prediction goes on past it (more samples, or its sample of the break tick ran a cell further) cannot vouch for the path
// after the item: the ticks it covered are compared (the break tick's left out when the prediction ran a cell further
// there); a difference differs, agreement up to the prediction's last tick but one is verified to the horizon, and
// otherwise the verdict is unchanged with out.tick the last agreeing tick and out.at_break set. When the prediction
// stops first, or both stop at one cell, the run is judged as eLiveEndScript.
enum ELiveEnd { eLiveEndScript = 0, eLiveEndRequest, eLiveEndChanger, eLiveEndDeath, eLiveEndPast, eLiveEndBreak };
enum ELiveVerdict { eVerdictVerified = 0, eVerdictVerifiedToHorizon, eVerdictDiffers, eVerdictUnchanged };
// tol, seen: the blast tolerance (CompareForStatus); null is today's judgement.
ELiveVerdict JudgeLiveRun(const CPath& predicted, EHorizon horizon, const CPath& live, ELiveEnd end, SCompare& out,
	const SBlastTolerance* tol = 0, SBlastSeen* seen = 0);

// E1 (plan 2026-12-03-tas-loot-live-vs-true): the judge of a live run on the fields that are not in the trace record.
// Fields in this order: weight (kJudgeWeightTolerance kg), items, belt, inventory (inv_hash), bag, health, power (exact).
// A difference before the first unvouching notice of the prediction (cut_tick) makes the live run DIFFERS at that tick
// and field; from the cut on the prediction is not vouched and the inventory fields (weight .. bag) are not judged.
// Health and power have no cut: they are judged over all compared ticks (out.compared). A health or power difference is a
// warning, not a difference, when a recorded hit on the actor by another object lies at or before its tick (hit.tick <=
// tick; the hit record's script tick); after a warning health and power are not compared any more (the hit changed them).
// The judge runs after JudgeLiveRun on its verdict: Unchanged stays unchanged; Verified and VerifiedToHorizon are judged
// over the ticks they compared; Differs over the ticks before its difference (an extra field that differs earlier names
// the earlier tick). out.raw_tick/raw_field: the first extra difference over the common length whatever the cut and the
// verdict (-1, ""), for the log line.
const float kJudgeWeightTolerance = 1e-3f;
struct SJudgeHit { int tick; std::string who; };
struct SExtraJudge {
	int compared;                       // ticks judged ([0, compared))
	int cut_tick;                       // first unvouching notice of the prediction, -1 for none
	int tick; std::string field;        // the judged difference, -1 for none
	int warn_tick; std::string warn_field; std::string hit_who; int hit_tick;   // the warning, -1 for none
	int raw_tick; std::string raw_field;
};
// The first extra field in which two samples differ ("" for none); with_conditions false leaves health and power out.
const char* ExtraFieldDifference(const SSample& a, const SSample& b, bool with_conditions);
ELiveVerdict JudgeLiveExtras(const CPath& predicted, const CPath& live, ELiveVerdict verdict, SCompare& io,
	const std::vector<SJudgeHit>& hits, SExtraJudge& out);

}
