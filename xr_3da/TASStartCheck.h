#ifndef XR_3DA_TAS_START_CHECK_H_INCLUDED
#define XR_3DA_TAS_START_CHECK_H_INCLUDED
#pragma once

// The true run's start check (plan 2026-12-03-tas-loot-live-vs-true, W2, W3): the stored start_* keys of a level script
// (written by the editor's Save, formats in xrGame/tas_editor/core/TasEdStartWorld.h) against the world this run starts
// its program in. Read-only and standard library only: the replayer (TASReplayer.cpp) reads the keys, asks the game module
// for the objects, the actor and the console values (IGame_Level::tas_start_world_read) and prints the lines this header
// makes; the unit test tas_start_world_test runs the same functions.
//
// Lines (the '!' lines are red in the log; the others carry the replayer's prefix):
//   start check '<script>': N objects, actor and env as in the editor
//   start check '<script>': N objects (k not comparable), actor and env as in the editor
//   ! start world differs from '<script>': <object> saved pose <run>, editor <stored>
//   ! start world differs from '<script>': <object> shell state <run>, editor <stored>
//   start check '<script>': <object> has a saved pose in the editor's project save and none in this run (plain level
//       entry): not comparable
//   start check '<script>': <object> is not online in this run: not comparable
//   start check '<script>': <object> has an auto-disable flag the game never set in this load (<n> of its physics
//       elements): compared as clear   (not a difference: S hashed that flag as clear, plan 2026-12-05 section 10)
// (in a plain level entry shell states are not compared: an object without a comparable saved pose counts as "not
// comparable" without a line of its own)
//   ! start actor differs from '<script>': power 0.83, editor 1.00
//   ! start env differs from '<script>': tas_radar_exo_loot off, editor on
//   start check: '<script>' has no stored start world (open and Save it in the editor)
//   start check: '<script>' has a malformed stored start world (open and Save it in the editor)
//   start check: not checked, <n> level scripts matched (<names>)
//   start check: not checked, stored keys belong to another script text
// and on a difference one remedy line (W3; none for a plain level entry and for a run that reloaded nothing):
//   start check '<script>': this run's start world is kept as tas_startworld_<script>.sav; adopt it with
//       tas_editor_assign_save <script> tas_startworld_<script>
//   start check '<script>': no in-place save in this run: build the project with tas_editor_new <script> level_hardreload
//       <level> arrival <point> <this run's base save>

#include <string>
#include <vector>
#include <utility>
#include <stdio.h>
#include <string.h>
#include "TASStartWorld.h"
#include "xrGame/tas_editor/core/TasEdStartWorld.h"

namespace tasstart {

typedef std::vector<std::pair<std::string, std::string> > TEditorValues;   // [editor] key (lower case) = value, file order

// The first value of an [editor] key; empty when absent (keys are stored lower case by the script parser).
inline std::string Value(const TEditorValues& values, const char* key)
{
	for (size_t i = 0; i < values.size(); ++i)
		if (!_stricmp(values[i].first.c_str(), key))
			return values[i].second;
	return std::string();
}

// The token hash the editor stores as verified_script and in start_world: FNV-1a over each token text followed by "\n".
inline unsigned TokenHash(const std::vector<std::string>& tokens)
{
	unsigned h = 2166136261u;
	for (size_t i = 0; i < tokens.size(); ++i)
	{
		h = tased::StartFnv((const unsigned char*)tokens[i].data(), tokens[i].size(), h);
		h = tased::StartFnv((const unsigned char*)"\n", 1, h);
	}
	return h;
}

// The stored keys of one script, parsed.
struct SStored
{
	tased::SStartWorldHeader header;
	std::vector<tased::SStartObj> objects;
	bool has_actor;
	tased::SStartActor actor;
	std::string env;
};

enum EStored { eStoredNone = 0, eStoredMalformed, eStoredOk };

inline EStored ReadStored(const TEditorValues& values, SStored& out)
{
	out = SStored();
	out.has_actor = false;
	const std::string world = Value(values, "start_world");
	if (world.empty())
		return eStoredNone;
	if (!tased::ParseStartWorld(world, out.header))
		return eStoredMalformed;
	for (unsigned i = 0; i < out.header.count; ++i)
	{
		tased::SStartObj o;
		if (!tased::ParseStartObj(Value(values, tased::StartObjKey(i).c_str()), o))
			return eStoredMalformed;
		out.objects.push_back(o);
	}
	const std::string actor = Value(values, "start_actor");
	if (!actor.empty())
	{
		if (!tased::ParseStartActor(actor, out.actor))
			return eStoredMalformed;
		out.has_actor = true;
	}
	out.env = Value(values, "start_env");
	return eStoredOk;
}

// What the run reloaded before this decision, for the remedy line of a difference (W3).
enum ERemedy
{
	eRemedyNone = 0,	// a plain level entry, or a run that loaded a save without a reload: no remedy text
	eRemedyAdopt,		// an in-place hard reload whose save was copied to tas_startworld_<script>.sav
	eRemedyRebuild,		// the quickhardload fallback: no in-place save in this run
};

struct SLine { std::string text; bool red; };

enum EVerdict { eVerdictNoKeys = 0, eVerdictNotChecked, eVerdictPass, eVerdictNotComparable, eVerdictDiffers };

struct SResult
{
	EVerdict verdict;
	std::vector<SLine> lines;
	std::string hud;			// the HUD line on a difference; empty otherwise
	unsigned objects;			// stored objects
	unsigned not_comparable;
	unsigned differences;
	SResult() : verdict(eVerdictNoKeys), objects(0), not_comparable(0), differences(0) {}
};

inline void add(SResult& r, const std::string& text, bool red)
{
	SLine l;
	l.text = text;
	l.red = red;
	r.lines.push_back(l);
}

inline std::string q(const std::string& script) { return "'" + script + "'"; }

// More than one level script matched: nothing is checked. names: the matched file names.
inline void NotCheckedMatched(const std::vector<std::string>& names, SResult& r)
{
	r = SResult();
	r.verdict = eVerdictNotChecked;
	std::string list;
	for (size_t i = 0; i < names.size(); ++i)
		list += (i ? " " : "") + names[i];
	char b[32];
	sprintf_s(b, sizeof(b), "%u", (unsigned)names.size());
	add(r, std::string("start check: not checked, ") + b + " level scripts matched (" + list + ")", false);
}

// The part before the game is asked: the keys and the script text. TRUE when the objects must be read (stored is then
// set); FALSE with the result's one line otherwise.
inline bool Prepare(const std::string& script, const TEditorValues& values, unsigned run_token_hash, SStored& stored, SResult& r)
{
	r = SResult();
	const EStored s = ReadStored(values, stored);
	if (s == eStoredNone)
	{
		r.verdict = eVerdictNoKeys;
		add(r, "start check: " + q(script) + " has no stored start world (open and Save it in the editor)", false);
		return false;
	}
	if (s == eStoredMalformed)
	{
		r.verdict = eVerdictNoKeys;
		add(r, "start check: " + q(script) + " has a malformed stored start world (open and Save it in the editor)", false);
		return false;
	}
	if (stored.header.token_hash != run_token_hash)
	{
		r.verdict = eVerdictNotChecked;
		add(r, "start check: not checked, stored keys belong to another script text", false);
		return false;
	}
	r.objects = (unsigned)stored.objects.size();
	return true;
}

// The compare (W2). run_objects[i] is the reading of stored.objects[i] by name; plain: the script is a plain level script
// (its run is a level entry that loaded no save, so a saved pose the editor's save has is not comparable); remedy and
// level: what the remedy line says on a difference.
inline void Compare(const std::string& script, bool plain, const SStored& stored, const std::vector<STASStartObject>& run_objects,
	const STASStartActor& run_actor, const std::string& run_env, ERemedy remedy, const std::string& level, SResult& r)
{
	const std::string who = q(script);
	std::vector<std::string> first;
	bool pose_first = false;
	for (size_t i = 0; i < stored.objects.size(); ++i)
	{
		const tased::SStartObj& e = stored.objects[i];
		const STASStartObject* o = i < run_objects.size() ? &run_objects[i] : 0;
		if (!o || !o->found)
		{
			++r.not_comparable;
			add(r, "start check " + who + ": " + e.name + " is not online in this run: not comparable", false);
			continue;
		}
		std::string diff;
		if (e.has_pose || o->has_pose)
		{
			if (e.has_pose && !o->has_pose && plain)
			{
				++r.not_comparable;
				add(r, "start check " + who + ": " + e.name + " has a saved pose in the editor's project save and none in this run "
					"(plain level entry): not comparable", false);
				continue;
			}
			if (e.has_pose != o->has_pose || e.pose != o->pose)
				diff = "saved pose " + tased::StartHex(o->has_pose, o->pose) + ", editor " + tased::StartHex(e.has_pose, e.pose);
		}
		// A plain level entry loaded no save: the shells were built anew at the arrival, so a shell state is not compared.
		if (diff.empty() && e.has_shell && !plain)
		{
			// A physics element's auto-disable flag the game never set in this load (a byte above 1) was hashed as clear
			// (tased::StartShellHash, plan 2026-12-05 section 10): named here, not a difference and not "not comparable".
			if (o->has_shell && o->shell_unset > 0)
			{
				char n[16];
				sprintf_s(n, sizeof(n), "%u", o->shell_unset);
				add(r, "start check " + who + ": " + e.name + " has an auto-disable flag the game never set in this load (" + n +
					" of its physics elements): compared as clear", false);
			}
			if (!o->has_shell || o->shell != e.shell)
				diff = "shell state " + tased::StartHex(o->has_shell, o->shell) + ", editor " + tased::StartHex(e.has_shell, e.shell);
		}
		if (diff.empty() && !e.has_pose && !o->has_pose && (!e.has_shell || plain))
		{
			++r.not_comparable;		// nothing stored to compare (no saved pose, a P-only class or no shell)
			continue;
		}
		if (diff.empty())
			continue;
		++r.differences;
		const std::string line = "start world differs from " + who + ": " + e.name + " " + diff;
		// The HUD names the first saved-pose difference when there is one (the cause a remedy adopts), else the first line.
		if (first.empty())
			first.push_back(line);
		else if (!pose_first && diff.compare(0, 11, "saved pose ") == 0)
			first[0] = line;
		pose_first = pose_first || diff.compare(0, 11, "saved pose ") == 0;
		add(r, "! " + line, true);
	}
	if (stored.has_actor && run_actor.valid)
	{
		tased::SStartActor a;
		a.weight = run_actor.weight;
		a.items = run_actor.items;
		a.inv_hash = run_actor.inv_hash;
		a.power = run_actor.power;
		const std::string d = tased::StartActorDifference(a, stored.actor);
		if (!d.empty())
		{
			++r.differences;
			const std::string line = "start actor differs from " + who + ": " + d;
			if (first.empty())
				first.push_back(line);
			add(r, "! " + line, true);
		}
	}
	if (!stored.env.empty())
	{
		const std::string d = tased::StartEnvDifference(run_env, stored.env);
		if (!d.empty())
		{
			++r.differences;
			const std::string line = "start env differs from " + who + ": " + d;
			if (first.empty())
				first.push_back(line);
			add(r, "! " + line, true);
		}
	}
	char n[64];
	if (r.differences)
	{
		r.verdict = eVerdictDiffers;
		r.hud = first[0];
		if (r.differences > 1)
		{
			sprintf_s(n, sizeof(n), " (+%u more, see the log)", r.differences - 1);
			r.hud += n;
		}
		if (remedy == eRemedyAdopt)
			add(r, "start check " + who + ": this run's start world is kept as tas_startworld_" + script + ".sav; adopt it with "
				"tas_editor_assign_save " + script + " tas_startworld_" + script, false);
		else if (remedy == eRemedyRebuild)
			add(r, "start check " + who + ": no in-place save in this run: build the project with tas_editor_new " + script
				+ " level_hardreload " + level + " arrival <point> <this run's base save>", false);
		return;
	}
	if (r.not_comparable)
	{
		r.verdict = eVerdictNotComparable;
		sprintf_s(n, sizeof(n), "%u objects (%u not comparable)", r.objects, r.not_comparable);
	}
	else
	{
		r.verdict = eVerdictPass;
		sprintf_s(n, sizeof(n), "%u objects", r.objects);
	}
	add(r, "start check " + who + ": " + n + ", actor and env as in the editor", false);
}

inline const char* VerdictName(EVerdict v)
{
	switch (v)
	{
	case eVerdictNoKeys: return "nokeys";
	case eVerdictNotChecked: return "notchecked";
	case eVerdictPass: return "pass";
	case eVerdictNotComparable: return "notcomparable";
	case eVerdictDiffers: return "differs";
	}
	return "-";
}

// The env text of the run with tas_lockstep set to the value the user had before the replayer switched lockstep on for the
// program (tas_lockstep_auto): the editor stores the user's value, the console holds the replayer's at the decision.
inline std::string WithLockstep(const std::string& env, int user_lockstep)
{
	std::vector<std::string> f;
	tased::StartSplit(env, f);
	std::string out;
	char b[48];
	sprintf_s(b, sizeof(b), "tas_lockstep=%d", user_lockstep);
	for (size_t i = 0; i < f.size(); ++i)
	{
		if (i) out += ' ';
		out += f[i].compare(0, 13, "tas_lockstep=") == 0 ? std::string(b) : f[i];
	}
	return out;
}

}   // namespace tasstart

#endif
