#pragma once

// The start-world keys of a level script (plan 2026-12-03-tas-loot-live-vs-true, W1, E2): what the editor's prediction
// started from, written into [editor] at every editor Save that has a prediction, so that the true run outside the editor
// can tell whether it starts from the same world (W2). Standard library only and every function inline, so that the
// game module, the engine's script parser and the standalone tests can include this header in any number of units.
//
// Keys (values separated by one space; hashes are eight upper-case hexadecimal digits; '-' = no value):
//   start_world = 1 <save FNV> <script token FNV> <n> <skipped>
//       1           the format version
//       save FNV    verified_save's value: FNV-1a of the project save's bytes read at the open
//       token FNV   verified_script's value: FNV-1a of the [script_event] token texts, each followed by "\n"
//       n           the number of start_obj_<i> keys, i = 0 .. n-1
//       skipped     the objects the prediction used that are not listed: runtime names (spawn id -1: exo items,
//                   dropped items), names two objects share, names with a space or '=', objects not online at boot
//   start_obj_<i> = <name> <P> <S>
//       name        the object's name (all.spawn's name_replace, the client's cName); looked up by name, never by id
//       P           FNV-1a of CSE_PHSkeleton::STATE_Write (called qualified) on the server entity, without the packet's
//                   2-byte header; '-' when the entity is no CSE_PHSkeleton or holds no saved bones (flSavedData)
//       S           FNV-1a of the shell state the physics dump prints as state= (tased::StateCaptureShell); '-' when the
//                   object has no physics shell. One exception: an auto-disable flag the game never set (a byte
//                   above 1) is hashed as 0 (StartShellHash, plan 2026-12-05 section 10)
//   start_actor = <weight> <items> <inventory hash> <power>
//       weight %.4f kg (inventory TotalWeight), items = inventory m_all count, inventory hash = TasEventInventoryHash
//       (FNV-1a over "<section>:<rounds>;" in m_all order, no conditions), power %.4f; all at the program's tick 0
//   start_env = <name>=<value> <name>=<value> ...
//       the names of StartEnvNames() in that order; value = the console command's status text with spaces turned into
//       '_', '-' when the command does not exist; ui_aspect = Device width / height as %.4f
//
// P and S are captured at the editor's boot (the top of CSession::OnAutostartPoint) and only filtered at Save: a game save
// in the session rewrites the server entity's skeleton bytes, so a hash taken at Save would differ from every true run.
// The keys are emptied wherever the save or the script tokens change, together with the verified_ keys.

#include <string>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "TasEdRunCheck.h"

namespace tased {

const unsigned kStartWorldVersion = 1;

// FNV-1a over bytes, continuing from h (2166136261 to start).
inline unsigned StartFnv(const unsigned char* bytes, size_t n, unsigned h = 2166136261u)
{
	for (size_t i = 0; i < n; ++i) { h ^= bytes[i]; h *= 16777619u; }
	return h;
}

// S of the start check (plan 2026-12-05, section 10): FNV-1a over the shell state bytes as StartFnv, except that a byte at
// one of the flag offsets whose value is above 1 is hashed as 0 and counted in unset (set to 0 first). The flag offsets
// are where each physics element's auto-disable flag lies (CBaseDisableData::m_disabled, PHDisabling.h; marked by
// tased::StateCaptureShellFlags). The game writes that bool only in CBaseDisableData::Disabling(), on an awake step, and
// only 0 or 1; its constructor does not set it, so an element that sleeps from the load holds what the heap block held:
// 00 on the first load of a process, a random byte on some later loads. A byte above 1 therefore proves that the game
// never set the flag: it is no state of the start world and is compared as clear. A flag of 0 or 1 and every other byte
// are hashed as they are. An offset at or beyond n is ignored; the bytes are not modified. With flags == 0 the result
// equals StartFnv(bytes, n).
inline unsigned StartShellHash(const unsigned char* bytes, size_t n, const unsigned* flag_offsets, size_t flags, unsigned& unset)
{
	unset = 0;
	unsigned h = 2166136261u;
	for (size_t i = 0; i < n; ++i)
	{
		unsigned char b = bytes[i];
		if (b > 1)
			for (size_t k = 0; k < flags; ++k)
				if (flag_offsets[k] == i) { b = 0; ++unset; break; }
		h ^= b; h *= 16777619u;
	}
	return h;
}

// CSE_PHSkeleton::flSavedData (xrServer_Objects.h): the entity holds a saved pose.
const unsigned char kStartPoseSavedData = 1 << 2;

// P from the bytes CSE_PHSkeleton::STATE_Write wrote after the packet's 2-byte header (startup_animation, a 0 byte, the
// flags byte, source_id, then the saved bones when flSavedData is set). FALSE (no P, written '-') when the flags byte does
// not have flSavedData or the bytes are too short to hold the flags.
inline bool StartPoseHash(const unsigned char* state, size_t n, unsigned& out_hash)
{
	size_t z = 0;
	while (z < n && state[z]) ++z;          // startup_animation's 0 byte
	if (z + 1 >= n) return false;
	if (!(state[z + 1] & kStartPoseSavedData)) return false;
	out_hash = StartFnv(state, n);
	return true;
}

inline std::string StartHex(bool has, unsigned value)
{
	if (!has) return "-";
	char b[16];
	sprintf_s(b, sizeof(b), "%08X", value);
	return b;
}

inline bool StartParseHex(const std::string& text, bool& has, unsigned& value)
{
	has = false; value = 0;
	if (text == "-") return true;
	if (text.size() != 8) return false;
	for (size_t i = 0; i < 8; ++i)
	{
		const char c = text[i];
		const int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
		if (d < 0) return false;
		value = (value << 4) | unsigned(d);
	}
	has = true;
	return true;
}

inline void StartSplit(const std::string& text, std::vector<std::string>& out)
{
	out.clear();
	size_t i = 0;
	while (i < text.size())
	{
		while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
		size_t e = i;
		while (e < text.size() && text[e] != ' ' && text[e] != '\t') ++e;
		if (e > i) out.push_back(text.substr(i, e - i));
		i = e;
	}
}

// A name that fits a key value: not empty, no space, tab, '=', ';' or control character.
inline bool StartNameListable(const std::string& name)
{
	if (name.empty() || name == "-") return false;
	for (size_t i = 0; i < name.size(); ++i)
	{
		const unsigned char c = (unsigned char)name[i];
		if (c <= ' ' || c == '=' || c == ';' || c == 0x7F) return false;
	}
	return true;
}

// The keys this header defines: start_world, start_actor, start_env and start_obj_<digits> (any case), and the run
// check's keys of core/TasEdRunCheck.h (run_hash, run_extra, run_blocks; plan R), which are emptied wherever these are.
inline bool IsStartWorldKey(const std::string& key)
{
	if (IsRunCheckKey(key)) return true;
	std::string k;
	for (size_t i = 0; i < key.size(); ++i) k += (char)tolower((unsigned char)key[i]);
	if (k == "start_world" || k == "start_actor" || k == "start_env") return true;
	if (k.compare(0, 10, "start_obj_") != 0 || k.size() == 10) return false;
	for (size_t i = 10; i < k.size(); ++i) if (k[i] < '0' || k[i] > '9') return false;
	return true;
}

inline std::string StartObjKey(size_t index)
{
	char b[32];
	sprintf_s(b, sizeof(b), "start_obj_%u", (unsigned)index);
	return b;
}

// ---------------------------------------------------------------------------------------------
// start_world

struct SStartWorldHeader { unsigned version; unsigned save_hash; unsigned token_hash; unsigned count; unsigned skipped; };

inline std::string FormatStartWorld(const SStartWorldHeader& h)
{
	char b[96];
	sprintf_s(b, sizeof(b), "%u %08X %08X %u %u", h.version, h.save_hash, h.token_hash, h.count, h.skipped);
	return b;
}

// FALSE for another version or a malformed value. A value without the skipped count (four fields) reads skipped 0.
inline bool ParseStartWorld(const std::string& value, SStartWorldHeader& out)
{
	std::vector<std::string> f;
	StartSplit(value, f);
	if (f.size() != 4 && f.size() != 5) return false;
	char* end = 0;
	const unsigned long version = strtoul(f[0].c_str(), &end, 10);
	if (!end || *end || version != kStartWorldVersion) return false;
	bool has = false;
	if (!StartParseHex(f[1], has, out.save_hash) || !has) return false;
	if (!StartParseHex(f[2], has, out.token_hash) || !has) return false;
	const unsigned long count = strtoul(f[3].c_str(), &end, 10);
	if (!end || *end || f[3][0] == '-') return false;
	unsigned long skipped = 0;
	if (f.size() == 5)
	{
		skipped = strtoul(f[4].c_str(), &end, 10);
		if (!end || *end || f[4][0] == '-') return false;
	}
	out.version = (unsigned)version;
	out.count = (unsigned)count;
	out.skipped = (unsigned)skipped;
	return true;
}

// ---------------------------------------------------------------------------------------------
// start_obj_<i>

struct SStartObj { std::string name; bool has_pose; unsigned pose; bool has_shell; unsigned shell; };

inline std::string FormatStartObj(const SStartObj& o)
{
	return o.name + " " + StartHex(o.has_pose, o.pose) + " " + StartHex(o.has_shell, o.shell);
}

inline bool ParseStartObj(const std::string& value, SStartObj& out)
{
	std::vector<std::string> f;
	StartSplit(value, f);
	if (f.size() != 3 || !StartNameListable(f[0])) return false;
	SStartObj o;
	o.name = f[0];
	if (!StartParseHex(f[1], o.has_pose, o.pose) || !StartParseHex(f[2], o.has_shell, o.shell)) return false;
	out = o;
	return true;
}

// ---------------------------------------------------------------------------------------------
// start_actor

struct SStartActor { float weight; unsigned items; unsigned inv_hash; float power; };

inline std::string FormatStartActor(const SStartActor& a)
{
	char b[96];
	sprintf_s(b, sizeof(b), "%.4f %u %08X %.4f", a.weight, a.items, a.inv_hash, a.power);
	return b;
}

inline bool ParseStartActor(const std::string& value, SStartActor& out)
{
	std::vector<std::string> f;
	StartSplit(value, f);
	if (f.size() != 4) return false;
	char* end = 0;
	const double weight = strtod(f[0].c_str(), &end);
	if (!end || *end) return false;
	const unsigned long items = strtoul(f[1].c_str(), &end, 10);
	if (!end || *end || f[1][0] == '-') return false;
	bool has = false;
	unsigned hash = 0;
	if (!StartParseHex(f[2], has, hash) || !has) return false;
	const double power = strtod(f[3].c_str(), &end);
	if (!end || *end) return false;
	out.weight = (float)weight;
	out.items = (unsigned)items;
	out.inv_hash = hash;
	out.power = (float)power;
	return true;
}

// The compare of W2: weight and power to 1e-3, items and the inventory hash exactly. "" when equal, else the first
// field that differs as "<field> <this run>, editor <stored>".
inline std::string StartActorDifference(const SStartActor& run, const SStartActor& editor)
{
	char b[128];
	if (run.items != editor.items) { sprintf_s(b, sizeof(b), "items %u, editor %u", run.items, editor.items); return b; }
	if (run.inv_hash != editor.inv_hash) { sprintf_s(b, sizeof(b), "inventory %08X, editor %08X", run.inv_hash, editor.inv_hash); return b; }
	const double dw = (double)run.weight - (double)editor.weight;
	if (dw > 1e-3 || dw < -1e-3) { sprintf_s(b, sizeof(b), "weight %.3f, editor %.3f", run.weight, editor.weight); return b; }
	const double dp = (double)run.power - (double)editor.power;
	if (dp > 1e-3 || dp < -1e-3) { sprintf_s(b, sizeof(b), "power %.2f, editor %.2f", run.power, editor.power); return b; }
	return std::string();
}

// ---------------------------------------------------------------------------------------------
// start_env

// The console values of start_env, in this order (plan W1). ui_aspect is no console command (Device width / height).
// tas_grenade_stable follows (design 2026-12-09-tas-grenade-stable, S11): a route made with it replays in its mode only.
// tas_ghost_bullets follows it (design 2026-12-10-tas-ghost-bullets, D6): the true run's start check names a forgotten switch.
inline const std::vector<std::string>& StartEnvNames()
{
	static const char* const names[] = {
		"tas_strafebot", "tas_strafebot_side", "tas_strafebot_kick_margin", "tas_strafebot_band_margin", "tas_strafebot_nofrontback",
		"tas_replayer_level_scripts_early", "tas_lockstep", "tas_lockstep_auto", "tas_radar_exo_loot", "tas_stamina_mapswitch",
		"tas_zone_crows", "ph_frequency", "ph_iterations", "ph_timefactor", "g_game_difficulty", "tas_replayer_ui_isolation", "ui_aspect",
		"tas_stamina_art_regen_true", "tas_grenade_stable", "tas_ghost_bullets" };
	static std::vector<std::string> list(names, names + sizeof(names) / sizeof(names[0]));
	return list;
}

// What a start_env name reads when a text lacks it or holds '-': '-', except for the switches added to StartEnvNames after
// projects were stored with start_env. Those were off before they existed, so a stored text without them compares as off
// (tas_stamina_art_regen_true; tas_grenade_stable, design 2026-12-09-tas-grenade-stable, S11; tas_ghost_bullets, design
// 2026-12-10-tas-ghost-bullets, D6).
inline std::string StartEnvMissingValue(const std::string& name)
{
	if (name == "tas_stamina_art_regen_true" || name == "tas_grenade_stable" || name == "tas_ghost_bullets") return "off";
	return "-";
}

// One value as start_env writes it: spaces and tabs turned into '_', '-' for an empty or missing value.
inline std::string StartEnvValue(const std::string& raw)
{
	size_t b = 0, e = raw.size();
	while (b < e && (raw[b] == ' ' || raw[b] == '\t')) ++b;
	while (e > b && (raw[e - 1] == ' ' || raw[e - 1] == '\t')) --e;
	std::string out = raw.substr(b, e - b);
	for (size_t i = 0; i < out.size(); ++i) if (out[i] == ' ' || out[i] == '\t' || out[i] == '=') out[i] = '_';
	return out.empty() ? std::string("-") : out;
}

// start_env from (name, raw value) pairs; the order and the names are StartEnvNames'; a name missing in values reads '-'.
inline std::string FormatStartEnv(const std::vector<std::pair<std::string, std::string> >& values)
{
	const std::vector<std::string>& names = StartEnvNames();
	std::string out;
	for (size_t i = 0; i < names.size(); ++i)
	{
		std::string raw;
		for (size_t k = 0; k < values.size(); ++k) if (values[k].first == names[i]) raw = values[k].second;
		if (i) out += ' ';
		out += names[i] + "=" + StartEnvValue(raw);
	}
	return out;
}

// The first name whose value differs between two start_env texts, as "<name> <this run>, editor <stored>"; "" when equal.
// A name only one text has reads '-' in the other (StartEnvMissingValue: 'off' for a switch added later).
inline std::string StartEnvDifference(const std::string& run, const std::string& editor)
{
	std::vector<std::string> a, b;
	StartSplit(run, a);
	StartSplit(editor, b);
	std::vector<std::string> names;
	std::vector<std::pair<std::string, std::string> > va, vb;
	for (int pass = 0; pass < 2; ++pass)
	{
		const std::vector<std::string>& f = pass ? b : a;
		std::vector<std::pair<std::string, std::string> >& v = pass ? vb : va;
		for (size_t i = 0; i < f.size(); ++i)
		{
			const size_t q = f[i].find('=');
			const std::string n = q == std::string::npos ? f[i] : f[i].substr(0, q);
			v.push_back(std::make_pair(n, q == std::string::npos ? std::string("-") : f[i].substr(q + 1)));
			bool known = false;
			for (size_t k = 0; k < names.size(); ++k) known = known || names[k] == n;
			if (!known) names.push_back(n);
		}
	}
	for (size_t i = 0; i < names.size(); ++i)
	{
		std::string x = "-", y = "-";
		for (size_t k = 0; k < va.size(); ++k) if (va[k].first == names[i]) x = va[k].second;
		for (size_t k = 0; k < vb.size(); ++k) if (vb[k].first == names[i]) y = vb[k].second;
		if (x == "-") x = StartEnvMissingValue(names[i]);
		if (y == "-") y = StartEnvMissingValue(names[i]);
		if (x != y) return names[i] + " " + x + ", editor " + y;
	}
	return std::string();
}

// ---------------------------------------------------------------------------------------------
// The objects a Save lists (W1): of the objects captured at boot, those whose names the prediction used, in the capture's
// order. A used name that is not a listable capture (absent, runtime, duplicate, unfit name) counts as skipped.

struct SStartCaptured { std::string name; bool runtime; bool duplicate; bool has_pose; unsigned pose; bool has_shell; unsigned shell; };

inline void StartListObjects(const std::vector<SStartCaptured>& captured, const std::vector<std::string>& used,
	std::vector<SStartObj>& out, unsigned& skipped)
{
	out.clear();
	skipped = 0;
	std::vector<bool> listed(captured.size(), false);
	std::vector<std::string> seen;
	for (size_t u = 0; u < used.size(); ++u)
	{
		bool again = false;
		for (size_t k = 0; k < seen.size(); ++k) again = again || seen[k] == used[u];
		if (again) continue;
		seen.push_back(used[u]);
		bool found = false;
		for (size_t c = 0; c < captured.size(); ++c)
		{
			const SStartCaptured& o = captured[c];
			if (o.name != used[u]) continue;
			if (!o.runtime && !o.duplicate && StartNameListable(o.name)) { listed[c] = true; found = true; }
			break;
		}
		if (!found) ++skipped;
	}
	for (size_t c = 0; c < captured.size(); ++c)
	{
		if (!listed[c]) continue;
		SStartObj o;
		o.name = captured[c].name;
		o.has_pose = captured[c].has_pose; o.pose = captured[c].pose;
		o.has_shell = captured[c].has_shell; o.shell = captured[c].shell;
		out.push_back(o);
	}
}

// ---------------------------------------------------------------------------------------------
// E2: why a stored verification is not the current prediction's. "" when it is recognised. Each value is the file's
// stored one beside the current one; stored_start_env "" (absent) is not compared.

struct SStoredVerifyCheck {
	std::string stored_hash, hash;
	std::string stored_env, env;
	std::string stored_start_env, start_env;
	std::string stored_save, save;
	bool tokens_match;
};

inline std::string StoredVerificationDiffers(const SStoredVerifyCheck& c)
{
	if (c.stored_hash.empty()) return std::string();
	if (!c.tokens_match) return "the script's tokens";
	if (c.save.empty() || _stricmp(c.stored_save.c_str(), c.save.c_str())) return "the save";
	if (!c.stored_start_env.empty() && !StartEnvDifference(c.start_env, c.stored_start_env).empty()) return "the start environment (" + StartEnvDifference(c.start_env, c.stored_start_env) + ")";
	if (c.stored_env != c.env) return "the environment";
	if (_stricmp(c.stored_hash.c_str(), c.hash.c_str())) return "the path";
	return std::string();
}

// ---------------------------------------------------------------------------------------------
// The exit rule of S (plan W1, T10g): S is kept only for object classes whose S is equal in the editor's full-load boot, its
// quickload boot, a C1 and a C2 run of one world. A class listed here is P-only: the reader never gives it an S, so the
// editor stores '-' and the true run's start check compares its saved pose only (an object of such a class without a
// saved pose counts as "not comparable"). cls is the class id text the reader gives (STASStartObject::cls).
inline bool StartShellClassComparable(const char* cls)
{
	// P_DSTRBL (physic destroyable objects, surprise boxes): S differs between full-load and quickload boots of one save
	// (editor full-load boot and C1 against editor quickload boot and C2, rad_surprise_box_* and
	// rad_physic_destroyable_object_* on l10_radar; step report S2-s2-true-run, T10g); their saved pose stays compared.
	static const char* const p_only[] = { "P_DSTRBL" };
	for (size_t i = 0; i < sizeof(p_only) / sizeof(p_only[0]); ++i)
		if (p_only[i][0] && cls && !strcmp(cls, p_only[i]))
			return false;
	return true;
}

}   // namespace tased
