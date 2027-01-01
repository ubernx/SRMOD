// Definitions of core/TasEdPath.h. The includer includes xr_3da/TASScriptGrammar.h first (PulseKeyword names its opcodes).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "TasEdPath.h"

namespace tased {

namespace path_detail {

inline unsigned float_bits(float f)
{
	unsigned bits;
	memcpy(&bits, &f, sizeof(bits));
	return bits;
}

// The record line of TASTraceOnFrame for sample s, with tick, steps and time relative to origin.
inline void format_line(const SSample& s, const SSample& origin, char* line, size_t size)
{
	snprintf(line, size, "%llu %llu %u %08X %08X %08X %08X %08X %08X %08X %08X %u %u %d",
		s.tick - origin.tick, s.steps - origin.steps, s.time_ms - origin.time_ms,
		float_bits(s.pos[0]), float_bits(s.pos[1]), float_bits(s.pos[2]),
		float_bits(s.vel[0]), float_bits(s.vel[1]), float_bits(s.vel[2]),
		float_bits(s.yaw), float_bits(s.pitch), s.mstate, s.mstate_wishful, s.airborne ? 1 : 0);
}

}

const char* NoticeName(unsigned bit)
{
	static const char* const names[] = { "shell contact", "character contact", "breakable", "anomaly", "level changer",
		"script zone", "tutorial", "capture", "near character", "foreign event", "death", "beyond online", "level change approved", "level change rejected", "level change exact", "level change stays",
		"pulse not run", "pulse without effect", "shot not flown", "reload not run", "launcher not fired", "grenade thrown", "bolt thrown",
		"object moved", "touched while settling", "not predicted", "leftover cursor", "real-time double click (warning)", "real-time double click",
		"zone strike", "grenade", "grenade hit" };
	static_assert(sizeof(names) / sizeof(names[0]) == kNoticeBits, "a notice bit without a name");
	return bit < kNoticeBits ? names[bit] : "?";
}

const char* PulseKeyword(int opcode)
{
	switch (opcode) {
	case tasg::opTriggerInventory: return "inventory";
	case tasg::opTriggerMedkit: return "medkit";
	case tasg::opTriggerBandage: return "bandage";
	case tasg::opTriggerSprint: return "sprint";
	case tasg::opTriggerDrop: return "drop";
	case tasg::opTriggerQuicksave: return "quicksave";
	case tasg::opTriggerQuickload: return "quickload";
	case tasg::opTriggerJump: return "jump";
	case tasg::opTriggerKnife: return "knife";
	case tasg::opTriggerPistol: return "pistol";
	case tasg::opTriggerRifle: return "rifle";
	case tasg::opTriggerNade: return "nade";
	case tasg::opTriggerBinoc: return "binoc";
	case tasg::opTriggerBolt: return "bolt";
	case tasg::opTriggerReload: return "reload";
	case tasg::opTriggerAmmoType: return "type";
	case tasg::opTriggerLauncher: return "launcher";
	case tasg::opTriggerUse: return "use";
	case tasg::opTriggerPause: return "pause";
	case tasg::opTriggerEscape: return "escape";
	case tasg::opTriggerFiremode: return "firemode";
	case tasg::opTriggerTimeAccel: return "timeaccel";
	case tasg::opTriggerTimeDecel: return "timedeccel";
	case tasg::opTriggerMouse1Click: return "mouse1click";
	case tasg::opTriggerMouse2Click: return "mouse2click";
	case kItemLootClick1: return "mouse1click";     // a click the loot window mirror took (design 2026-12-01-tas-corpse-use-prediction, 7)
	case kItemLootClick2: return "mouse2click";
	default: return "";
	}
}

unsigned UiDoubleClickNotice(unsigned gap)
{
	if (gap == 0 || gap > kUiDoubleClickMaxTicks) return 0;
	return gap <= kUiDoubleClickWarnTicks ? kNoticeUiDoubleClick : kNoticeUiDoubleClickRealTime;
}

std::string UiLeftoverText()
{
	return "window click before any cursorX/cursorY of the program uses the leftover cursor";
}

std::string UiDoubleClickText(unsigned tick, unsigned gap)
{
	char text[160];
	if (gap) snprintf(text, sizeof(text), "double click at tick %u (presses %u ticks apart) is decided by real time while tas_replayer_ui_isolation is 0", tick, gap);
	else snprintf(text, sizeof(text), "double click at tick %u is decided by real time while tas_replayer_ui_isolation is 0", tick);
	return text;
}

namespace path_detail {
// The ticks between the presses of a double click notice from its object "dbclick|<K>"; 0 when the object is another's.
inline unsigned double_click_gap(const char* object)
{
	if (!object || strncmp(object, "dbclick|", 8)) return 0;
	return (unsigned)strtoul(object + 8, 0, 10);
}

// Design 2026-12-08-tas-grenade-prediction, N12: the fields of a bit 30 or 31 object, split at '|'.
inline void split_bars(const char* object, std::vector<std::string>& out)
{
	out.clear();
	if (!object) return;
	const char* begin = object;
	for (const char* c = object; ; ++c)
	{
		if (*c != '|' && *c) continue;
		out.push_back(std::string(begin, c - begin));
		if (!*c) break;
		begin = c + 1;
	}
}

inline bool all_digits(const std::string& v)
{
	if (v.empty() || v.size() > 9) return false;
	for (size_t i = 0; i < v.size(); ++i) if (v[i] < '0' || v[i] > '9') return false;
	return true;
}

// A number field of a hit object as the game module wrote it: digits, one point, a leading minus; read back verbatim.
inline bool number_field(const std::string& v)
{
	if (v.empty() || v.size() > 12) return false;
	bool digit = false, point = false;
	for (size_t i = 0; i < v.size(); ++i)
	{
		const char c = v[i];
		if (c >= '0' && c <= '9') digit = true;
		else if (c == '.' && !point) point = true;
		else if (c == '-' && i == 0) {}
		else return false;
	}
	return digit;
}

// The sentence of bit 25 kind nadehit for its name "<section>[ q<slot>/<others>][ m][ z]" (N8; z: the blast's raw effect
// samples lie on both sides of the game's send threshold); empty for a malformed name (the caller's generic sentence).
inline std::string nade_hit_text(const char* name, unsigned tick)
{
	const char* space = strchr(name, ' ');
	if (!space || space == name) return std::string();
	const std::string section(name, space - name);
	std::string parts;
	bool q = false, m = false, z = false;
	const char* c = space;
	while (*c)
	{
		if (*c != ' ') return std::string();
		++c;
		const char* end = strchr(c, ' ');
		const std::string token = end ? std::string(c, end - c) : std::string(c);
		c = end ? end : c + token.size();
		std::string part;
		if (token == "m" && !m) { m = true; part = "the actor stands at the edge of the blast's reach: live may not hit"; }
		else if (token == "z" && !z) { z = true; part = "the blast's effect on the actor lies at the game's hit threshold (some of its samples below it, some above): live may not hit"; }
		else if (token.size() > 3 && token[0] == 'q' && !q)
		{
			const size_t slash = token.find('/');
			if (slash == std::string::npos) return std::string();
			const std::string slot = token.substr(1, slash - 1), others = token.substr(slash + 1);
			if (!all_digits(slot) || !all_digits(others)) return std::string();
			q = true;
			char words[224];
			snprintf(words, sizeof(words), "%s other objects lie in the blast and the game hits three objects a frame (queue place %s of %s): live can hit a tick or more earlier or later",
				others.c_str(), slot.c_str(), others.c_str());
			part = words;
		}
		else return std::string();
		parts += parts.empty() ? part : "; " + part;
	}
	if (parts.empty()) return std::string();
	char head[160];
	snprintf(head, sizeof(head), "the blast of '%s' on the actor at tick %u is not exactly predicted: ", section.c_str(), tick);
	return head + parts;
}

// The sentence of bit 30 (kNoticeBlast) for its object; the neutral fallback for a bit 25 name or a malformed object.
inline std::string blast_text(const char* object, unsigned tick)
{
	char text[512];
	std::vector<std::string> f;
	split_bars(object, f);
	if (f.size() == 2 && !f[0].empty() && f[1] == "throw")
	{
		snprintf(text, sizeof(text), "%s thrown at tick %u: its flight and explosion are predicted", f[0].c_str(), tick);
		return text;
	}
	// Design 2026-12-09-tas-grenade-stable, S9: the exact hit of the switch tas_grenade_stable 1, "<section>|stable|<e>|<h>|<letters>"
	// (BlastStableObject); letters "-", "f" (fuse uncertain), "t" (a living character in the blast), "ft" (round 2 ruling 2).
	if (f.size() == 5 && !f[0].empty() && f[1] == "stable" && number_field(f[2]) && number_field(f[3])
		&& (f[4] == "-" || f[4] == "f" || f[4] == "t" || f[4] == "ft"))
	{
		std::string letters;
		if (f[4].find('f') != std::string::npos) letters += "; fuse uncertain";
		if (f[4].find('t') != std::string::npos) letters += "; a living character is in the blast: the launch's end is not predicted";
		snprintf(text, sizeof(text), "the blast of '%s' hits the actor at tick %u: exact with tas_grenade_stable 1 (effect %s, health %s%s)",
			f[0].c_str(), tick, f[2].c_str(), f[3].c_str(), letters.c_str());
		return text;
	}
	// The fragment class s (S9): the actor is within frags_r and tas_grenade_stable 1 keeps its own fragments off it.
	const bool frag_ok = f.size() == 7 && (f[4] == "-" || f[4] == "r" || f[4] == "rr" || f[4] == "s" || all_digits(f[4]));
	if (f.size() == 7 && !f[0].empty() && f[1] == "boom" && all_digits(f[2]) && all_digits(f[3]) && frag_ok && all_digits(f[5]) && all_digits(f[6]))
	{
		const unsigned chars = (unsigned)strtoul(f[2].c_str(), 0, 10), objects = (unsigned)strtoul(f[3].c_str(), 0, 10);
		const unsigned before = (unsigned)strtoul(f[5].c_str(), 0, 10), after = (unsigned)strtoul(f[6].c_str(), 0, 10);
		std::string out;
		if (before || after)
			snprintf(text, sizeof(text), "%s explodes at about tick %u (fuse uncertain: live between tick %u and %u)", f[0].c_str(), tick,
				before < tick ? tick - before : 0u, tick + after);
		else
			snprintf(text, sizeof(text), "%s explodes at tick %u", f[0].c_str(), tick);
		out = text;
		if (chars || objects)
		{
			snprintf(text, sizeof(text), ": %u characters and %u objects in its blast are not moved by the prediction", chars, objects);
			out += text;
		}
		if (f[4] == "r") out += "; a fragment can reach the actor only after a bounce (not simulated)";
		else if (f[4] == "rr") out += "; a fragment can reach the actor only after two or more bounces (not simulated)";
		else if (f[4] == "s") out += "; its fragments cannot hit the actor (tas_grenade_stable 1)";
		else if (f[4] != "-")
		{
			snprintf(text, sizeof(text), "; a fragment can hit the actor directly (about %.1f %%, bounces not counted; not simulated)", (float)strtoul(f[4].c_str(), 0, 10) / 10.f);
			out += text;
		}
		return out;
	}
	snprintf(text, sizeof(text), "a grenade mark at tick %u", tick);
	return text;
}

// The sentence of bit 31 (kNoticeBlastHit) for its object; the neutral fallback for a bit 25 name or a malformed object.
inline std::string blast_hit_text(const char* object, unsigned tick)
{
	char text[512];
	std::vector<std::string> f;
	split_bars(object, f);
	bool ok = f.size() == 9 && !f[0].empty() && f[1] == "hit";
	for (size_t i = 2; ok && i < 8; ++i) ok = number_field(f[i]);
	std::string letters;
	if (ok)
	{
		const std::string& l = f[8];
		if (l != "-")
		{
			ok = !l.empty() && l.size() <= 4;
			for (size_t i = 0; ok && i < l.size(); ++i)
				ok = (l[i] == 't' || l[i] == 'b' || l[i] == 's' || l[i] == 'f') && l.find(l[i]) == i;
			if (ok && l.find('t') != std::string::npos) letters += "; a character stands in the blast";
			if (ok && l.find('b') != std::string::npos) letters += "; the actor's box is undecided";
			if (ok && l.find('s') != std::string::npos) letters += "; stance not measured";
			if (ok && l.find('f') != std::string::npos) letters += "; fuse uncertain";
		}
	}
	if (!ok)
	{
		snprintf(text, sizeof(text), "a grenade's blast hits the actor at tick %u (approximate)", tick);
		return text;
	}
	snprintf(text, sizeof(text), "the blast of '%s' hits the actor at tick %u: approximate (effect %s, live %s to %s; health %s, live %s to %s%s)",
		f[0].c_str(), tick, f[2].c_str(), f[3].c_str(), f[4].c_str(), f[5].c_str(), f[6].c_str(), f[7].c_str(), letters.c_str());
	return text;
}

// The sentence of bit 25 (kNoticeNotPredicted, plan 2026-12-03-tas-loot-live-vs-true A5) for its notice object
// "<kind>|<name>".
inline std::string not_predicted_text(const char* object, unsigned tick)
{
	struct SKind { const char* kind; const char* what; const char* why; };
	static const SKind kinds[] = {
		{ "eat", "eat '%s'", "the frozen world does not eat items from a window" },
		// With tas_editor_predict_drops (design 2026-12-05-tas-drop-prediction, D6) the frozen world drops items as live,
		// except a used-up one (CInventoryItem::Useful false: an empty ammo box, a used-up eatable, a spent grenade; the game
		// destroys it, the frozen world destroys nothing), the bolt (infinite, outside ALife) and a grenade of a section the
		// frozen world has thrown (its objects stand in for used-up ones); "fall" (D4): the drop ran (its weight is
		// predicted), but with tas_ignore_item_collision 0 the dropped item can touch the actor live while it falls, which
		// the prediction does not simulate (the item is parked at the hand).
		// With tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N3) a thrown grenade is used up as live:
		// only one that is not used up yet (between its throw and its hide) is refused; with the switch 0 a grenade of a
		// thrown kind stands in for one live has used up.
		{ "drop", "drop '%s'", "with tas_editor_predict_drops 0, or for a used-up item (the game destroys it), the bolt, a grenade of a thrown kind (tas_editor_predict_grenades 0) or a thrown grenade that is not used up yet, the frozen world does not drop it" },
		{ "fall", "the fall of '%s'", "tas_ignore_item_collision 0: live, the item can touch the actor" },
		{ "attach", "attach '%s'", "the frozen world does not attach addons" },
		{ "detach", "detach '%s'", "the frozen world does not detach addons" },
		{ "artefact", "artefact activation of '%s'", "the frozen world does not activate artefacts" },
		{ "unload", "unload magazine of '%s'", "the frozen world does not unload magazines" },
		// With tas_editor_predict_reload (design 2026-12-05-tas-reload-prediction, R6) the frozen world runs reloads as
		// live, except one that would unload rounds of another ammo type into a new box (CWeaponMagazined::UnloadMagazine
		// spawns it); the weapon then goes idle without moving rounds.
		{ "reload", "the reload of '%s'", "live, it unloads into a new ammo box, and the frozen world spawns nothing" },
		// The ammo type key with a grenade in hand runs with tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction,
		// N2): only a firearm's (or the switch 0) is left out.
		{ "key", "key '%s' in the inventory window", "the window forwards it to the actor, and the frozen world does not run its action there (use, reload, a firearm's ammo type, launcher; drop with tas_editor_predict_drops 0)" },
		{ "info", "the info transfer of '%s'", "the actor receives its info portions live and their scripts run" },
		{ "deathdrop", "loot of '%s'", "its death drop is not in the save (random per load)" },
		{ "fire", "firing '%s'", "its condition is random per run" },
		// The grenade prediction's kinds (design 2026-12-08-tas-grenade-prediction, N5, N9, N12); nadehit and nadepush have
		// their own sentences (below).
		{ "nadefuse", "the explosion tick of '%s'", "the fuse is tested on the grenade's scheduled updates and their phase is uncertain: live can explode a few ticks earlier or later, and the actor is in the blast's reach or reads its camera shake" },
		{ "nadeobj", "the push of a grenade's blast on '%s'", "the frozen world delivers a blast to the actor only" },
		{ "nadeskip", "the explosion of '%s'", "the frozen world has no predicted flight for it" },
	};
	// The electra prediction's kinds (design 2026-12-06-tas-electra-prediction, E4, E6, A6, A9, A10): their own sentences.
	struct SZoneKind { const char* kind; const char* text; };
	static const SZoneKind zone_kinds[] = {
		{ "zonecut", "the strike of %s at tick %u is near its cut-off: live may strike or not, and the hit would stop the actor on the ground or at a wall, or end its sprint" },
		{ "zonegate", "the health and stamina band of the predicted anomaly strikes and grenade blasts reaches the %s gate at tick %u: live may decide it otherwise" },
		{ "zonehit", "%s at tick %u is not predicted: the hit moves an object the prediction simulates as live" },
		{ "zonebolt", "a thrown projectile is inside %s at tick %u: live it wakes the zone, the prediction's projectile cannot" },
		{ "zonetaint", "the strike of %s at tick %u comes from a zone whose cycle may differ live (it held or struck another object)" },
	};
	char text[512];                                 // the longest sentence (nadehit with q, m and z) and a name of up to 63 characters
	const char* bar = object ? strchr(object, '|') : 0;
	if (!object || !*object) { snprintf(text, sizeof(text), "an operation at tick %u is not predicted", tick); return text; }
	if (!bar) { snprintf(text, sizeof(text), "'%s' at tick %u is not predicted", object, tick); return text; }
	const std::string kind(object, bar - object);
	const char* name = bar + 1;
	if (kind == "nadehit")
	{
		const std::string sentence = nade_hit_text(name, tick);
		if (!sentence.empty()) return sentence;
	}
	if (kind == "nadepush")
	{
		snprintf(text, sizeof(text), "'%s' was in a grenade's blast before the run touched it at tick %u: live the blast moved it, the frozen world delivers a blast to the actor only", *name ? name : "?", tick);
		return text;
	}
	for (size_t i = 0; i < sizeof(zone_kinds) / sizeof(zone_kinds[0]); ++i)
	{
		if (kind != zone_kinds[i].kind) continue;
		std::string what = *name ? name : "?";
		// zonehit names "<zone>:<object>": "<zone> strikes <object>".
		const size_t colon = what.find(':');
		if (colon != std::string::npos) what = what.substr(0, colon) + " strikes " + what.substr(colon + 1);
		snprintf(text, sizeof(text), zone_kinds[i].text, what.c_str(), tick);
		return text;
	}
	for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i)
	{
		if (kind != kinds[i].kind) continue;
		char what[192];
		snprintf(what, sizeof(what), kinds[i].what, *name ? name : "?");
		snprintf(text, sizeof(text), "%s at tick %u is not predicted: %s", what, tick, kinds[i].why);
		return text;
	}
	snprintf(text, sizeof(text), "%s '%s' at tick %u is not predicted", kind.c_str(), name, tick);
	return text;
}

// The sentence of bit 29 (kNoticeZoneStrike, design 2026-12-06-tas-electra-prediction, E5, E6) for its notice object.
// The zone kinds of bit 25 (not_predicted_text) that can share a strike's tick: the tick has one notice object, so a strike
// mark may read "<kind>|<zone>" (or "zonegate|<gate>"); the mark's sentence and the live judge read past the kind.
// "zonegate|<gate>" names a gate, not the zone, and "zonebolt|<zone>" the anomaly a projectile lies in, which may be another
// one: both give an empty object (the zone is unnamed), and the strike is still on the actor (anonymous: true).
inline const char* zone_strike_object(const char* object, bool& victim, bool& anonymous)
{
	static const char* const kinds[] = { "zonecut|", "zonetaint|", "zonebolt|", "zonegate|", "zonehit|" };
	victim = false;
	anonymous = false;
	if (!object) return object;
	for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i)
	{
		const size_t n = strlen(kinds[i]);
		if (strncmp(object, kinds[i], n)) continue;
		victim = i == 4;               // zonehit|<zone>:<object>
		anonymous = i == 2 || i == 3;  // zonebolt|<zone>, zonegate|<gate>
		return anonymous ? "" : object + n;
	}
	return object;
}

inline std::string zone_strike_text(const char* object_in, unsigned tick)
{
	char text[256];
	bool victim_kind = false, anonymous = false;
	const char* object = zone_strike_object(object_in, victim_kind, anonymous);
	if (anonymous) { snprintf(text, sizeof(text), "an anomaly strikes the actor at tick %u", tick); return text; }
	if (!object || !*object) { snprintf(text, sizeof(text), "an anomaly strikes at tick %u", tick); return text; }
	const std::string o = object;
	const size_t colon = o.find(':'), bar = o.find('|');
	// The thrown bolt of the prediction (design 2026-12-07-tas-electra-bolt, B3, B4): "<zone>:@wake" its first membership,
	// "<zone>:@bolt" a strike on it (the hit is not delivered; its push on the bolt is not simulated).
	if (colon != std::string::npos && o.substr(colon + 1) == "@wake")
		snprintf(text, sizeof(text), "the thrown bolt wakes %s at tick %u", o.substr(0, colon).c_str(), tick);
	else if (colon != std::string::npos && o.substr(colon + 1) == "@bolt")
		snprintf(text, sizeof(text), "%s strikes the thrown bolt at tick %u (its push is not simulated)", o.substr(0, colon).c_str(), tick);
	else if (colon != std::string::npos)
		snprintf(text, sizeof(text), "%s strikes %s at tick %u (not predicted: the hit is not delivered)", o.substr(0, colon).c_str(), o.substr(colon + 1).c_str(), tick);
	else if (bar != std::string::npos && o.substr(bar + 1) == "edge")
		snprintf(text, sizeof(text), "%s strikes the actor at tick %u near its cut-off (live may not strike; the path is the same)", o.substr(0, bar).c_str(), tick);
	else if (bar != std::string::npos && o.substr(bar + 1) == "nostrike")
		snprintf(text, sizeof(text), "%s may strike the actor at tick %u (near its cut-off, not predicted; the path is the same)", o.substr(0, bar).c_str(), tick);
	else if (bar != std::string::npos)
		// Another bit 25 operation of the tick ("fire|wpn_ak74", a key, a drop) holds the tick's name: the zone is unnamed.
		snprintf(text, sizeof(text), "an anomaly strikes the actor at tick %u", tick);
	else
		snprintf(text, sizeof(text), "%s strikes the actor at tick %u", o.c_str(), tick);
	return text;
}

// NoticeReason's body; loot_click: the item is a loot click pseudo item (kItemLootClick1, kItemLootClick2), which has its
// own sentence (design 2026-12-01-tas-corpse-use-prediction, 7). Only NoticeReasonItem knows it from the item code.
inline std::string notice_reason(unsigned notices, unsigned tick, const float* warp_pos, const char* item, bool loot_click, const char* object)
{
	unsigned first = kNoticeBits;
	for (unsigned bit = 0; bit < kNoticeBits && first == kNoticeBits; ++bit)
		if ((notices & (1u << bit)) & kNoticesUnvouching) first = bit;
	for (unsigned bit = 0; bit < kNoticeBits && first == kNoticeBits; ++bit)
		if (notices & (1u << bit)) first = bit;
	if (first == kNoticeBits) return std::string();
	char text[512];                                 // the moved bit names an object of up to 63 characters; bits 25, 30 and 31 longer sentences
	switch (1u << first)
	{
	case kNoticeShellContact: snprintf(text, sizeof(text), "contact with a moving physics object at tick %u", tick); break;
	case kNoticeCharacterContact: snprintf(text, sizeof(text), "contact with a character at tick %u", tick); break;
	case kNoticeBreakable: snprintf(text, sizeof(text), "contact with a breakable object at tick %u", tick); break;
	case kNoticeAnomaly: snprintf(text, sizeof(text), "the actor enters an anomaly at tick %u", tick); break;
	case kNoticeLevelChanger: snprintf(text, sizeof(text), "shape contact with a level changer at tick %u", tick); break;
	// The zone is named when the sample's notice object is "zone|<name>" (design 2026-12-05-tas-editor-hardreload-boot, H5);
	// another name of the tick (a moved object, an operation) leaves the zone unnamed.
	case kNoticeScriptZone:
		if (object && !strncmp(object, "zone|", 5) && object[5]) snprintf(text, sizeof(text), "the actor is in scripted zone %s at tick %u", object + 5, tick);
		else snprintf(text, sizeof(text), "the actor is in a scripted zone at tick %u", tick);
		break;
	case kNoticeTutorial: snprintf(text, sizeof(text), "a tutorial callback was not run at tick %u", tick); break;
	case kNoticeCapture: snprintf(text, sizeof(text), "the actor holds a physics capture at tick %u", tick); break;
	case kNoticeNearCharacter: snprintf(text, sizeof(text), "a character is near the actor at tick %u", tick); break;
	case kNoticeForeignEvent: snprintf(text, sizeof(text), "an event for another object was dropped at tick %u", tick); break;
	case kNoticeDeath: snprintf(text, sizeof(text), "a hit would kill the actor at tick %u", tick); break;
	case kNoticeLevelChangeApproved:
		snprintf(text, sizeof(text), notices & kNoticeLevelChangeExact ? "level change approved at tick %u" : "level change approved at tick %u (approximate)", tick); break;
	case kNoticeLevelChangeRejected: snprintf(text, sizeof(text), "%s", LevelChangeVerdictText(notices, tick, warp_pos).c_str()); break;
	case kNoticeLevelChangeExact: snprintf(text, sizeof(text), "a level change was found by the exact contact test at tick %u", tick); break;
	case kNoticeLevelChangeStays: snprintf(text, sizeof(text), "a rejected level changer has no reject point at tick %u", tick); break;
	case kNoticeItemNotRun:
	{
		const std::string pulse = item && *item ? item : "a pulse";
		if (loot_click) snprintf(text, sizeof(text), "%s at tick %u is not run in the prediction: it clicks in the loot window, and the items it takes live are not moved", item, tick);
		else if (pulse == "escape") snprintf(text, sizeof(text), "escape at tick %u: the main menu is mirrored in the prediction (a live run stops before it)", tick);
		else if (pulse == "quickload") snprintf(text, sizeof(text), "quickload at tick %u is not run in the prediction: the live game loads the quicksave here", tick);
		else snprintf(text, sizeof(text), "%s at tick %u is not run in the prediction", pulse.c_str(), tick);
		break;
	}
	case kNoticeItemNoEffect:
		// A loot click reads the same with either bit (design 2026-12-01-tas-corpse-use-prediction, 7).
		if (loot_click) snprintf(text, sizeof(text), "%s at tick %u is not run in the prediction: it clicks in the loot window, and the items it takes live are not moved", item, tick);
		else snprintf(text, sizeof(text), "%s at tick %u is not run in the prediction (it does not move the actor)", item && *item ? item : "a pulse", tick);
		break;
	case kNoticeShot: snprintf(text, sizeof(text), "shot at tick %u is not flown in the prediction (what it hits is not simulated)", tick); break;
	case kNoticeReload: snprintf(text, sizeof(text), "the weapon reloads by itself at tick %u in the live game; the reload is not run in the prediction", tick); break;
	case kNoticeLauncher: snprintf(text, sizeof(text), "a launcher round or rocket at tick %u is not fired in the prediction", tick); break;
	case kNoticeGrenade: snprintf(text, sizeof(text), "grenade thrown at tick %u: its flight is drawn by the editor; the explosion is not simulated", tick); break;
	case kNoticeBolt: snprintf(text, sizeof(text), "bolt thrown at tick %u: its flight is drawn by the editor", tick); break;
	// An object's cName never holds '|': a name with one is another bit's (a grenade mark's, a scripted zone's) that holds the
	// tick's one name slot (fixer round 2).
	case kNoticeObjectMoved:
		snprintf(text, sizeof(text), "%s is moved by the prediction at tick %u (simulated as live)", object && *object && !strchr(object, '|') ? object : "an object", tick); break;
	case kNoticeSettlingContact:
		snprintf(text, sizeof(text), "%s is touched by the prediction at tick %u while it still settles (live it may lie a little elsewhere)", object && *object && !strchr(object, '|') ? object : "an object", tick); break;
	case kNoticeNotPredicted: snprintf(text, sizeof(text), "%s", not_predicted_text(object, tick).c_str()); break;
	case kNoticeUiLeftover: snprintf(text, sizeof(text), "%s", UiLeftoverText().c_str()); break;
	case kNoticeUiDoubleClick:
	case kNoticeUiDoubleClickRealTime: snprintf(text, sizeof(text), "%s", UiDoubleClickText(tick, double_click_gap(object)).c_str()); break;
	case kNoticeZoneStrike: snprintf(text, sizeof(text), "%s", zone_strike_text(object, tick).c_str()); break;
	case kNoticeBlast: snprintf(text, sizeof(text), "%s", blast_text(object, tick).c_str()); break;
	case kNoticeBlastHit: snprintf(text, sizeof(text), "%s", blast_hit_text(object, tick).c_str()); break;
	default: snprintf(text, sizeof(text), "objects beyond the online radius are not loaded (from tick %u)", tick); break;
	}
	std::string out = text, also;
	// A verdict rides after the first bit's sentence in its own words, and its helper bits are not listed again.
	const unsigned verdict_bits = kNoticeLevelChangeApproved | kNoticeLevelChangeRejected;
	const unsigned helper_bits = verdict_bits | kNoticeLevelChangeExact | kNoticeLevelChangeStays;
	if (!((1u << first) & helper_bits) && (notices & verdict_bits))
		out += "; " + LevelChangeVerdictText(notices, tick, warp_pos);
	for (unsigned bit = 0; bit < kNoticeBits; ++bit)
		if (bit != first && (notices & (1u << bit)) && !((1u << bit) & helper_bits)) { also += also.empty() ? "; also: " : ", "; also += NoticeName(bit); }
	return out + also;
}
}

bool ZoneStrikeHitsActor(const char* object)
{
	bool victim = false, anonymous = false;
	const char* o = path_detail::zone_strike_object(object, victim, anonymous);
	return !victim && (!o || !strchr(o, ':'));
}

std::string BlastThrowObject(const char* section)
{
	return std::string(section ? section : "") + "|throw";
}

std::string BlastBoomObject(const char* section, unsigned chars, unsigned objects, const char* frag, unsigned before, unsigned after)
{
	char text[160];
	snprintf(text, sizeof(text), "%s|boom|%u|%u|%s|%u|%u", section ? section : "", chars, objects, frag && *frag ? frag : "-", before, after);
	return text;
}

std::string BlastHitObject(const char* section, const char* e, const char* lo, const char* hi, const char* h, const char* hlo, const char* hhi, const char* letters)
{
	char text[256];
	snprintf(text, sizeof(text), "%s|hit|%s|%s|%s|%s|%s|%s|%s", section ? section : "", e, lo, hi, h, hlo, hhi, letters && *letters ? letters : "-");
	return text;
}

std::string BlastStableObject(const char* section, const char* e, const char* h, const char* letters)
{
	char text[160];
	snprintf(text, sizeof(text), "%s|stable|%s|%s|%s", section ? section : "", e ? e : "", h ? h : "", letters && *letters ? letters : "-");
	return text;
}

std::string BlastObjectSection(const char* object)
{
	std::vector<std::string> f;
	path_detail::split_bars(object, f);
	if (f.size() < 2 || f[0].empty()) return std::string();
	if (f[0] == "nadehit" || f[0] == "nadefuse")
	{
		const std::string name = object + f[0].size() + 1;
		return name.substr(0, name.find(' '));
	}
	if (f[1] == "throw" || f[1] == "boom" || f[1] == "hit" || f[1] == "stable") return f[0];
	return std::string();
}

std::string NoticeReason(unsigned notices, unsigned tick, const float* warp_pos, const char* item, const char* object)
{
	return path_detail::notice_reason(notices, tick, warp_pos, item, false, object);
}

std::string NoticeReasonItem(unsigned notices, unsigned tick, const float* warp_pos, int item, const char* object)
{
	return path_detail::notice_reason(notices, tick, warp_pos, PulseKeyword(item), item == kItemLootClick1 || item == kItemLootClick2, object);
}

std::string LevelChangeVerdictText(unsigned notices, unsigned tick, const float* warp_pos)
{
	if (notices & kNoticeLevelChangeRejected)
	{
		char text[160];
		if (notices & kNoticeLevelChangeStays) snprintf(text, sizeof(text), "level change rejected at tick %u, no reject point (stays inside)", tick);
		else if (warp_pos) snprintf(text, sizeof(text), "level change rejected at tick %u, warped to %.2f, %.2f, %.2f", tick, warp_pos[0], warp_pos[1], warp_pos[2]);
		else snprintf(text, sizeof(text), "level change rejected at tick %u", tick);
		return text;
	}
	if (notices & kNoticeLevelChangeApproved) return NoticeReason(notices & (kNoticeLevelChangeApproved | kNoticeLevelChangeExact), tick);
	return std::string();
}

void NoticeMarksBegin(SNoticeScan& scan, std::vector<SNoticeMark>& out)
{
	memset(&scan, 0, sizeof(scan));
	out.clear();
}

void NoticeMarksAdd(SNoticeScan& scan, unsigned tick, unsigned notices, std::vector<SNoticeMark>& out, int item, const char* named)
{
	unsigned fresh = 0;
	for (unsigned bit = 0; bit < kNoticeBits; ++bit)
	{
		if (!(notices & (1u << bit))) continue;
		if (!scan.seen[bit] || tick > scan.last[bit] + kNoticeMarkGapTicks) fresh |= 1u << bit;
		scan.seen[bit] = true; scan.last[bit] = tick;
	}
	// Bit 25 names its operation: another operation within the gap is a new notice (see the header).
	if ((notices & kNoticeNotPredicted) && named)
	{
		unsigned hash = 2166136261u;
		for (const char* c = named; *c; ++c) { hash ^= (unsigned char)*c; hash *= 16777619u; }
		if (scan.named_seen && hash != scan.named_hash) fresh |= kNoticeNotPredicted;
		scan.named_seen = true; scan.named_hash = hash;
	}
	// Bit 29 too: a strike on the actor after another object's bit-29 sample (the thrown bolt's wake or strike) within the
	// gap is a new notice (see the header).
	if ((notices & kNoticeZoneStrike) && named)
	{
		unsigned hash = 2166136261u;
		for (const char* c = named; *c; ++c) { hash ^= (unsigned char)*c; hash *= 16777619u; }
		if (scan.zone_seen && hash != scan.zone_hash && ZoneStrikeHitsActor(named)) fresh |= kNoticeZoneStrike;
		scan.zone_seen = true; scan.zone_hash = hash;
	}
	// Bits 30 and 31 too (design 2026-12-08-tas-grenade-prediction, N12): a grenade mark whose object differs from the last
	// one of its bit within the gap is a new notice (see the header).
	if ((notices & kNoticeBlast) && named)
	{
		unsigned hash = 2166136261u;
		for (const char* c = named; *c; ++c) { hash ^= (unsigned char)*c; hash *= 16777619u; }
		if (scan.blast_seen && hash != scan.blast_hash) fresh |= kNoticeBlast;
		scan.blast_seen = true; scan.blast_hash = hash;
	}
	if ((notices & kNoticeBlastHit) && named)
	{
		unsigned hash = 2166136261u;
		for (const char* c = named; *c; ++c) { hash ^= (unsigned char)*c; hash *= 16777619u; }
		if (scan.blast_hit_seen && hash != scan.blast_hit_hash) fresh |= kNoticeBlastHit;
		scan.blast_hit_seen = true; scan.blast_hit_hash = hash;
	}
	fresh &= ~kNoticeDeath;
	// The shot bit makes no mark: a full-auto burst raises it every few ticks, and its marks would use up the
	// kNoticeMarksMax places before a later unvouching notice got one. The dump and the sample still show it.
	fresh &= ~kNoticeShot;
	if (!fresh || out.size() >= kNoticeMarksMax) return;
	// The item names the pulse of its bit: keep it only when a fresh bit can speak for it (the unvouching
	// pulse leads when both are set, so a no-effect bit speaks only without kNoticeItemNotRun).
	const bool names = (fresh & kNoticeItemNotRun) || ((fresh & kNoticeItemNoEffect) && !(notices & kNoticeItemNotRun));
	const SNoticeMark mark = { tick, fresh, (fresh & kNoticesUnvouching) != 0, names ? item : 0 };
	out.push_back(mark);
}

void CPath::Clear() { m_samples.clear(); }
void CPath::Truncate(size_t count) { if (count < m_samples.size()) m_samples.resize(count); }
void CPath::Push(const SSample& s) { m_samples.push_back(s); }
size_t CPath::Size() const { return m_samples.size(); }
const SSample& CPath::At(size_t index) const { return m_samples[index]; }
void CPath::ClearFlags(size_t index, unsigned bits) { if (index < m_samples.size()) m_samples[index].flags &= ~bits; }

unsigned CPath::Hash() const
{
	unsigned hash = 2166136261u;
	char line[512];
	for (size_t i = 0; i < m_samples.size(); ++i) {
		path_detail::format_line(m_samples[i], m_samples[0], line, sizeof(line));
		for (const unsigned char* p = (const unsigned char*)line; *p; ++p) {
			hash ^= *p;
			hash *= 16777619u;
		}
	}
	return hash;
}

unsigned CPath::HashPrefix(size_t count, unsigned block, std::vector<unsigned>& prefix) const
{
	prefix.clear();
	unsigned hash = 2166136261u;
	char line[512];
	if (count > m_samples.size()) count = m_samples.size();
	for (size_t i = 0; i < count; ++i) {
		path_detail::format_line(m_samples[i], m_samples[0], line, sizeof(line));
		for (const unsigned char* p = (const unsigned char*)line; *p; ++p) {
			hash ^= *p;
			hash *= 16777619u;
		}
		if (block && (i + 1) % block == 0) prefix.push_back(hash);
	}
	return hash;
}

// The fields of a trace record in the order of the line; tick, steps and time relative to sample 0
// of each path. A path with fewer than count samples differs at its end, field "length".
int CPath::FirstDifference(const CPath& a, const CPath& b, size_t count, std::string& out_field)
{
	out_field.clear();
	const size_t common = count < a.Size() ? (count < b.Size() ? count : b.Size()) : (a.Size() < b.Size() ? a.Size() : b.Size());
	for (size_t i = 0; i < common; ++i) {
		const SSample& x = a.At(i);
		const SSample& y = b.At(i);
		const SSample& x0 = a.At(0);
		const SSample& y0 = b.At(0);
		const char* field = 0;
		if (x.tick - x0.tick != y.tick - y0.tick) field = "tick";
		else if (x.steps - x0.steps != y.steps - y0.steps) field = "steps";
		else if (x.time_ms - x0.time_ms != y.time_ms - y0.time_ms) field = "time_ms";
		else {
			static const char* const kVectorNames[2][3] = { { "pos.x", "pos.y", "pos.z" }, { "vel.x", "vel.y", "vel.z" } };
			for (int k = 0; k < 3 && !field; ++k) {
				if (path_detail::float_bits(x.pos[k]) != path_detail::float_bits(y.pos[k])) field = kVectorNames[0][k];
			}
			for (int k = 0; k < 3 && !field; ++k) {
				if (path_detail::float_bits(x.vel[k]) != path_detail::float_bits(y.vel[k])) field = kVectorNames[1][k];
			}
			if (field) {}
			else if (path_detail::float_bits(x.yaw) != path_detail::float_bits(y.yaw)) field = "yaw";
			else if (path_detail::float_bits(x.pitch) != path_detail::float_bits(y.pitch)) field = "pitch";
			else if (x.mstate != y.mstate) field = "mstate";
			else if (x.mstate_wishful != y.mstate_wishful) field = "mstate_wishful";
			else if ((x.airborne != 0) != (y.airborne != 0)) field = "airborne";
		}
		if (field) {
			out_field = field;
			return (int)i;
		}
	}
	if (common < count && a.Size() != b.Size()) {
		out_field = "length";
		return (int)common;
	}
	return -1;
}

int FirstBlastHit(const CPath& path)
{
	for (size_t i = 0; i < path.Size(); ++i)
		if (path.At(i).notices & kNoticeBlastHit) return (int)i;
	return -1;
}

namespace path_detail {
// The field of the trace record in which samples x and y differ, by CPath::FirstDifference's rules (tick, steps and time
// relative to x0 and y0), 0 when equal; clock_only stops after the three clock fields.
inline const char* trace_field(const SSample& x, const SSample& y, const SSample& x0, const SSample& y0, bool clock_only)
{
	if (x.tick - x0.tick != y.tick - y0.tick) return "tick";
	if (x.steps - x0.steps != y.steps - y0.steps) return "steps";
	if (x.time_ms - x0.time_ms != y.time_ms - y0.time_ms) return "time_ms";
	if (clock_only) return 0;
	static const char* const kVectorNames[2][3] = { { "pos.x", "pos.y", "pos.z" }, { "vel.x", "vel.y", "vel.z" } };
	for (int k = 0; k < 3; ++k)
		if (float_bits(x.pos[k]) != float_bits(y.pos[k])) return kVectorNames[0][k];
	for (int k = 0; k < 3; ++k)
		if (float_bits(x.vel[k]) != float_bits(y.vel[k])) return kVectorNames[1][k];
	if (float_bits(x.yaw) != float_bits(y.yaw)) return "yaw";
	if (float_bits(x.pitch) != float_bits(y.pitch)) return "pitch";
	if (x.mstate != y.mstate) return "mstate";
	if (x.mstate_wishful != y.mstate_wishful) return "mstate_wishful";
	if ((x.airborne != 0) != (y.airborne != 0)) return "airborne";
	return 0;
}

inline float vec_distance(const float* a, const float* b)
{
	const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
	return sqrtf(dx * dx + dy * dy + dz * dz);
}
}

int FirstDifferenceBlast(const CPath& predicted, const CPath& live, size_t count, const SBlastTolerance& tol, SBlastSeen* seen,
	std::string& out_field)
{
	if (seen) { seen->used = false; seen->pos = 0.f; seen->vel = 0.f; seen->tick = -1; seen->diff_pos = -1.f; seen->diff_vel = -1.f; }
	if (tol.from < 0 || !(tol.pos > 0.f))
		return CPath::FirstDifference(predicted, live, count, out_field);
	// Before the first blast hit: FirstDifference over those samples (its length rule within them is the whole compare's).
	const size_t head = count < (size_t)tol.from ? count : (size_t)tol.from;
	const int at = CPath::FirstDifference(predicted, live, head, out_field);
	if (at >= 0)
		return at;
	out_field.clear();
	const CPath& a = predicted;
	const CPath& b = live;
	const size_t common = count < a.Size() ? (count < b.Size() ? count : b.Size()) : (a.Size() < b.Size() ? a.Size() : b.Size());
	for (size_t i = head; i < common; ++i) {
		const SSample& x = a.At(i);
		const SSample& y = b.At(i);
		const char* field = path_detail::trace_field(x, y, a.At(0), b.At(0), false);
		if (!field) continue;   // bit-equal: agrees without the limits
		const char* clock = path_detail::trace_field(x, y, a.At(0), b.At(0), true);
		if (clock) { out_field = clock; if (seen) { seen->diff_pos = -1.f; seen->diff_vel = -1.f; } return (int)i; }
		const size_t lo = i > tol.ticks ? i - tol.ticks : 0;
		size_t hi = i + tol.ticks;
		if (hi >= a.Size()) hi = a.Size() - 1;
		float near_pos = -1.f, near_vel = -1.f, best_pos = -1.f, best_vel = -1.f;
		for (size_t j = lo; j <= hi; ++j) {
			const SSample& p = a.At(j);
			const float dp = path_detail::vec_distance(p.pos, y.pos);
			const float dv = path_detail::vec_distance(p.vel, y.vel);
			if (near_pos < 0.f || dp < near_pos) near_pos = dp;
			if (!(dp <= tol.pos)) continue;
			if (near_vel < 0.f || dv < near_vel) near_vel = dv;
			if (!(dv <= tol.vel)) continue;
			if (best_pos < 0.f || dp < best_pos) best_pos = dp;
			if (best_vel < 0.f || dv < best_vel) best_vel = dv;
		}
		if (best_pos < 0.f) {
			out_field = near_vel < 0.f ? kFieldBlastPos : kFieldBlastVel;
			if (seen) { seen->diff_pos = near_pos; seen->diff_vel = near_vel; }
			return (int)i;
		}
		if (seen) {
			seen->used = true;
			if (seen->tick < 0 || best_pos > seen->pos) { seen->pos = best_pos; seen->tick = (int)i; }
			if (best_vel > seen->vel) seen->vel = best_vel;
		}
	}
	if (common < count && a.Size() != b.Size()) {
		out_field = "length";
		return (int)common;
	}
	return -1;
}

namespace path_detail {
inline int compare_paths(const CPath& predicted, const CPath& live, size_t count, const SBlastTolerance* tol, SBlastSeen* seen,
	std::string& out_field)
{
	return tol ? FirstDifferenceBlast(predicted, live, count, *tol, seen, out_field) : CPath::FirstDifference(predicted, live, count, out_field);
}
}

ECompareResult CompareForStatus(const CPath& predicted, EHorizon horizon, const CPath& live, SCompare& out,
	const SBlastTolerance* tol, SBlastSeen* seen)
{
	out.tick = -1;
	out.horizon_tick = -1;
	out.field.clear();
	out.at_break = false;
	std::string field;
	// An item horizon that the live run executed: the frozen world stopped before the item (its sample
	// of the horizon tick stands at the break cell), the live run executed it on the horizon tick (its
	// sample of that tick ran a cell past the prediction's), and that sample already carries the item's
	// effect. The comparison covers the ticks before the horizon tick, whatever the lengths of the two
	// runs; with the item on tick 0 it covers none (fix rounds 1 and 2 of plan 3 task 14).
	size_t compared = predicted.Size();
	if (horizon == eHorizonItem && compared && live.Size() >= compared
		&& live.At(compared - 1).cell_end > predicted.At(compared - 1).cell_end)
		--compared;
	const int at = path_detail::compare_paths(predicted, live, compared, tol, seen, field);
	if (at >= 0 || (predicted.Size() && !live.Size())) {
		out.status = eCompareDiffers;
		out.tick = at >= 0 ? at : 0;
		out.field = at >= 0 ? field : std::string("length");
		return out.status;
	}
	if (horizon != eHorizonEnd && predicted.Size()) {
		out.status = eCompareVerifiedToHorizon;
		out.horizon_tick = (int)compared - 1;
		return out.status;
	}
	out.status = eCompareVerified;
	return out.status;
}

ELiveVerdict JudgeLiveRun(const CPath& predicted, EHorizon horizon, const CPath& live, ELiveEnd end, SCompare& out,
	const SBlastTolerance* tol, SBlastSeen* seen)
{
	out.at_break = false;
	// A live run that stopped at its break cell while the prediction goes on past it: the live run cannot vouch for the
	// path after the item, so it is compared over the ticks it covered only (the break tick's sample is left out when the
	// prediction ran a cell further there, as the live run stopped before that cell).
	if (end == eLiveEndBreak) {
		const size_t n = live.Size();
		const bool ran_past = n && n <= predicted.Size() && predicted.At(n - 1).cell_end > live.At(n - 1).cell_end;
		if (n && (n < predicted.Size() || ran_past)) {
			const size_t compared = ran_past ? n - 1 : n;
			out.status = eCompareVerified; out.tick = -1; out.horizon_tick = -1; out.field.clear(); out.at_break = true;
			std::string field;
			const int at = path_detail::compare_paths(predicted, live, compared, tol, seen, field);
			if (at >= 0) { out.status = eCompareDiffers; out.tick = at; out.field = field; return eVerdictDiffers; }
			if (compared && compared + 1 >= predicted.Size()) { out.status = eCompareVerifiedToHorizon; out.horizon_tick = (int)compared - 1; return eVerdictVerifiedToHorizon; }
			out.tick = compared ? (int)compared - 1 : -1;   // the last agreeing tick; the rest was never run live
			return eVerdictUnchanged;
		}
		end = eLiveEndScript;   // the prediction stops first, or both stop at one cell: today's judgement
	}
	if (end == eLiveEndScript || end == eLiveEndPast || live.Size() >= predicted.Size()) {
		const ECompareResult result = CompareForStatus(predicted, horizon, live, out, tol, seen);
		// No tick was compared (an item on tick 0 that the live run executed): that proves nothing.
		if (result == eCompareVerifiedToHorizon && out.horizon_tick < 0)
			return eVerdictUnchanged;
		if (end == eLiveEndPast && horizon == eHorizonEnd && result != eCompareDiffers && predicted.Size()) {
			out.status = eCompareDiffers;
			out.tick = (int)predicted.Size();
			out.horizon_tick = -1;
			out.field = "length";
			return eVerdictDiffers;
		}
		switch (result) {
		case eCompareVerifiedToHorizon:	return eVerdictVerifiedToHorizon;
		case eCompareDiffers:			return eVerdictDiffers;
		default:						return eVerdictVerified;
		}
	}
	out.tick = -1;
	out.horizon_tick = -1;
	out.field.clear();
	std::string field;
	const int at = path_detail::compare_paths(predicted, live, live.Size(), tol, seen, field);
	if (at >= 0) {
		out.status = eCompareDiffers;
		out.tick = at;
		out.field = field;
		return eVerdictDiffers;
	}
	// The live run took a Yes at the changer. A rejected mark at or after that sample means the prediction
	// answers No later there: the true run may take a default Yes because the gate started waiting inside
	// the changer's reach, so the paths cannot be vouched for.
	if (end == eLiveEndChanger) {
		for (size_t i = live.Size() ? live.Size() - 1 : 0; i < predicted.Size(); ++i) {
			if (predicted.At(i).notices & kNoticeLevelChangeRejected) {
				out.status = eCompareDiffers;
				out.tick = (int)i;
				out.field = "level change";
				return eVerdictDiffers;
			}
		}
	}
	out.status = eCompareVerified;
	out.tick = live.Size() ? (int)live.Size() - 1 : 0;
	return end == eLiveEndChanger ? eVerdictVerified : eVerdictUnchanged;
}

const char* ExtraFieldDifference(const SSample& a, const SSample& b, bool with_conditions)
{
	const float dw = a.weight - b.weight;
	if (dw > kJudgeWeightTolerance || dw < -kJudgeWeightTolerance || (a.weight != a.weight) != (b.weight != b.weight)) return "weight";
	if (a.items != b.items) return "items";
	if (a.belt != b.belt) return "belt";
	if (a.inv_hash != b.inv_hash) return "inventory";
	if (a.bag != b.bag) return "bag";
	if (!with_conditions) return "";
	if (path_detail::float_bits(a.health) != path_detail::float_bits(b.health)) return "health";
	if (path_detail::float_bits(a.power) != path_detail::float_bits(b.power)) return "power";
	return "";
}

ELiveVerdict JudgeLiveExtras(const CPath& predicted, const CPath& live, ELiveVerdict verdict, SCompare& io,
	const std::vector<SJudgeHit>& hits, SExtraJudge& out)
{
	out.compared = 0; out.cut_tick = -1; out.tick = -1; out.field.clear();
	out.warn_tick = -1; out.warn_field.clear(); out.hit_who.clear(); out.hit_tick = -1;
	out.raw_tick = -1; out.raw_field.clear();
	const size_t common = predicted.Size() < live.Size() ? predicted.Size() : live.Size();
	for (size_t i = 0; i < predicted.Size() && out.cut_tick < 0; ++i)
		if (predicted.At(i).notices & kNoticesUnvouching) out.cut_tick = (int)i;
	for (size_t i = 0; i < common && out.raw_tick < 0; ++i) {
		const char* f = ExtraFieldDifference(predicted.At(i), live.At(i), true);
		if (*f) { out.raw_tick = (int)i; out.raw_field = f; }
	}
	if (verdict == eVerdictUnchanged) return verdict;
	size_t limit = common;
	if (verdict == eVerdictVerifiedToHorizon && io.horizon_tick >= 0 && (size_t)io.horizon_tick + 1 < limit) limit = (size_t)io.horizon_tick + 1;
	if (verdict == eVerdictDiffers && io.tick >= 0 && (size_t)io.tick < limit) limit = (size_t)io.tick;
	// The notice cut ends the inventory fields only (plan E1): health and power are judged over the whole limit, so a hit
	// after an unvouching notice still gives its warning, and an unexplained difference there still differs.
	const size_t inventory_limit = out.cut_tick >= 0 && (size_t)out.cut_tick < limit ? (size_t)out.cut_tick : limit;
	out.compared = (int)limit;
	bool conditions = true;
	for (size_t i = 0; i < limit; ++i) {
		const SSample& a = predicted.At(i); const SSample& b = live.At(i);
		const char* f = i < inventory_limit ? ExtraFieldDifference(a, b, conditions) : "";
		if (!*f && conditions) {
			if (path_detail::float_bits(a.health) != path_detail::float_bits(b.health)) f = "health";
			else if (path_detail::float_bits(a.power) != path_detail::float_bits(b.power)) f = "power";
		}
		if (!*f) continue;
		const bool condition = !strcmp(f, "health") || !strcmp(f, "power");
		if (condition) {
			const SJudgeHit* hit = 0;
			for (size_t k = 0; k < hits.size(); ++k)
				if (hits[k].tick >= 0 && hits[k].tick <= (int)i && (!hit || hits[k].tick < hit->tick)) hit = &hits[k];
			if (hit) {
				out.warn_tick = (int)i; out.warn_field = f; out.hit_who = hit->who; out.hit_tick = hit->tick;
				conditions = false;
				// The same tick may still differ in nothing else: the inventory fields come first in the order.
				continue;
			}
		}
		out.tick = (int)i; out.field = f;
		io.status = eCompareDiffers; io.tick = (int)i; io.field = f; io.horizon_tick = -1; io.at_break = false;
		return eVerdictDiffers;
	}
	return verdict;
}

}
