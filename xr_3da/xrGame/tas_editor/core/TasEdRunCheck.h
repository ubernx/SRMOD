#pragma once

// The run check (plan 2026-12-03-tas-loot-live-vs-true, R): the editor's Save stores what its prediction did up to the
// program's finish, and the true run outside the editor compares its own trace records with it at the finish. Standard
// library only and every function inline, so that the game module (the editor's Save), the engine (TASReplayer.cpp,
// TASTrace.cpp) and the standalone tests include this header in any number of units. Read-only in the true run.
// With a default script appended after the level script, the verdict is taken when the level script's own cells are
// done (RunLevelCellsDone); the default script's cells are not compared.
//
// Keys of [editor] (values separated by one space; hashes are eight upper-case hexadecimal digits):
//   run_hash   = <hash> <records> <token FNV> <save FNV> <unvouched>
//       hash        FNV-1a over the trace record lines (TASTraceOnFrame's text, tick, steps and time relative to record 0,
//                   the same text CPath::Hash and an exported trace hash) of the prediction's samples [0, finish): the
//                   records a true run takes before its program finishes (the outside trace ends there too)
//       records     finish, the number of those records
//       token FNV   verified_script's value (FNV-1a of the [script_event] token texts, each followed by "\n")
//       save FNV    verified_save's value (FNV-1a of the project save's bytes read at the open)
//       unvouched   the first sample in [0, finish) whose notices hold an unvouching bit (kNoticesUnvouching), '-' none
//   run_extra  = <weight> <items> <belt> <inventory hash> <bag>
//       of the prediction's sample finish - 1 (the last record before the finish): weight %.4f kg (inventory
//       TotalWeight), m_all and m_belt counts, TasEventInventoryHash and TasEventBagHash (SSample's E1 fields)
//   run_blocks = <block> <H1> <H2> ...
//       the running hash after block, 2 * block, ... records (every full block in [0, finish)); block = kRunBlockSize
// The keys are written at every editor Save that has a prediction with a finish, and emptied together with the start_*
// keys (IsStartWorldKey covers them).
//
// Lines of the true run (the '!' lines are red in the log; the others carry the replayer's prefix):
//   run check '<script>': equal to the editor's path
//   ! run check '<script>': DIFFERS (path)
//   ! run check '<script>': DIFFERS (path) in ticks 1300-1399                       (with run_blocks)
//   ! run check '<script>': DIFFERS (inventory: <field> <run>, editor <stored>)
//   either DIFFERS line + " (first hit by <npc> at tick N; prediction not vouched from M)" when a hit on the actor is
//   recorded in the run ("; prediction ..." only when the stored prediction has an unvouching notice)
//   run check: '<script>' has no stored editor path (open and Save it in the editor)
//   run check '<script>': not checked, the stored prediction has no finish (the editor's prediction stops before the
//       program's end, for example at a level changer)                    (run_hash empty, start_world stored)
//   run check: '<script>' has a malformed stored editor path (open and Save it in the editor)
//   run check: not checked, <n> level scripts matched (<names>)
//   run check: not checked, stored keys belong to another script text
//   run check '<script>': not checked, the program stopped before its end (record <n>)     (a stop before record finish)
//   run check '<script>': not checked, a load came while the program ran (record <n>)     (a load before record finish)
// A program whose level script's own cells still run when the run takes a record beyond the stored finish gets its
// DIFFERS (path) line at once (RunVerdict, over), so a run that left the path and waits forever is reported. Once the
// level script's own cells are done, an appended default script's cells run unchecked (the verdict is already taken).

#include <string>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

namespace tased {

const unsigned kRunBlockSize = 100;

// The keys this header defines: run_hash, run_extra, run_blocks (any case).
inline bool IsRunCheckKey(const std::string& key)
{
	std::string k;
	for (size_t i = 0; i < key.size(); ++i) k += (char)tolower((unsigned char)key[i]);
	return k == "run_hash" || k == "run_extra" || k == "run_blocks";
}

inline std::string RunHex(unsigned value)
{
	char b[16];
	sprintf_s(b, sizeof(b), "%08X", value);
	return b;
}

inline bool RunParseHex(const std::string& text, unsigned& value)
{
	value = 0;
	if (text.size() != 8) return false;
	for (size_t i = 0; i < 8; ++i)
	{
		const char c = text[i];
		const int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
		if (d < 0) return false;
		value = (value << 4) | unsigned(d);
	}
	return true;
}

inline bool RunParseUnsigned(const std::string& text, unsigned& value)
{
	if (text.empty() || text[0] < '0' || text[0] > '9') return false;
	char* end = 0;
	const unsigned long v = strtoul(text.c_str(), &end, 10);
	if (!end || *end) return false;
	value = (unsigned)v;
	return true;
}

inline void RunSplit(const std::string& text, std::vector<std::string>& out)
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

// ---------------------------------------------------------------------------------------------
// The running hash of record lines (the prediction at Save, the true run while its program runs).

struct CRunHasher
{
	unsigned hash, records, block;
	std::vector<unsigned> prefix;     // hash after block, 2 * block, ... records
	CRunHasher() : hash(2166136261u), records(0), block(kRunBlockSize) {}
	void Begin(unsigned block_size) { hash = 2166136261u; records = 0; block = block_size; prefix.clear(); }
	void Add(const char* line)
	{
		for (const unsigned char* p = (const unsigned char*)line; *p; ++p) { hash ^= *p; hash *= 16777619u; }
		++records;
		if (block && records % block == 0) prefix.push_back(hash);
	}
};

// ---------------------------------------------------------------------------------------------
// run_hash

struct SRunHash { unsigned hash, records, token_hash, save_hash; int unvouched; SRunHash() : hash(0), records(0), token_hash(0), save_hash(0), unvouched(-1) {} };

inline std::string FormatRunHash(const SRunHash& h)
{
	char b[96];
	if (h.unvouched >= 0)
		sprintf_s(b, sizeof(b), "%08X %u %08X %08X %d", h.hash, h.records, h.token_hash, h.save_hash, h.unvouched);
	else
		sprintf_s(b, sizeof(b), "%08X %u %08X %08X -", h.hash, h.records, h.token_hash, h.save_hash);
	return b;
}

inline bool ParseRunHash(const std::string& value, SRunHash& out)
{
	std::vector<std::string> f;
	RunSplit(value, f);
	if (f.size() != 5) return false;
	SRunHash h;
	if (!RunParseHex(f[0], h.hash) || !RunParseUnsigned(f[1], h.records) || !RunParseHex(f[2], h.token_hash) || !RunParseHex(f[3], h.save_hash))
		return false;
	if (f[4] == "-") h.unvouched = -1;
	else
	{
		unsigned u = 0;
		if (!RunParseUnsigned(f[4], u)) return false;
		h.unvouched = (int)u;
	}
	out = h;
	return true;
}

// ---------------------------------------------------------------------------------------------
// run_extra

struct SRunExtra { float weight; unsigned items, belt, inv_hash, bag; SRunExtra() : weight(0.f), items(0), belt(0), inv_hash(0), bag(0) {} };

inline std::string FormatRunExtra(const SRunExtra& e)
{
	char b[96];
	sprintf_s(b, sizeof(b), "%.4f %u %u %08X %08X", e.weight, e.items, e.belt, e.inv_hash, e.bag);
	return b;
}

inline bool ParseRunExtra(const std::string& value, SRunExtra& out)
{
	std::vector<std::string> f;
	RunSplit(value, f);
	if (f.size() != 5) return false;
	char* end = 0;
	const double weight = strtod(f[0].c_str(), &end);
	if (!end || *end || f[0].empty()) return false;
	SRunExtra e;
	e.weight = (float)weight;
	if (!RunParseUnsigned(f[1], e.items) || !RunParseUnsigned(f[2], e.belt) || !RunParseHex(f[3], e.inv_hash) || !RunParseHex(f[4], e.bag))
		return false;
	out = e;
	return true;
}

// The E1 order and tolerance: weight (1e-3 kg), items, belt, inventory, bag. "" when equal, else
// "<field> <run>, editor <stored>" of the first field that differs. The stored weight has four decimals, so the run's
// weight is rounded the same way before the compare.
inline std::string RunExtraDifference(const SRunExtra& run, const SRunExtra& editor)
{
	char b[128];
	SRunExtra r = run;
	ParseRunExtra(FormatRunExtra(run), r);
	const double dw = (double)r.weight - (double)editor.weight;
	if (dw > 1e-3 || dw < -1e-3) { sprintf_s(b, sizeof(b), "weight %.4f, editor %.4f", r.weight, editor.weight); return b; }
	if (run.items != editor.items) { sprintf_s(b, sizeof(b), "items %u, editor %u", run.items, editor.items); return b; }
	if (run.belt != editor.belt) { sprintf_s(b, sizeof(b), "belt %u, editor %u", run.belt, editor.belt); return b; }
	if (run.inv_hash != editor.inv_hash) { sprintf_s(b, sizeof(b), "inventory %08X, editor %08X", run.inv_hash, editor.inv_hash); return b; }
	if (run.bag != editor.bag) { sprintf_s(b, sizeof(b), "bag %08X, editor %08X", run.bag, editor.bag); return b; }
	return std::string();
}

// ---------------------------------------------------------------------------------------------
// run_blocks

struct SRunBlocks { unsigned block; std::vector<unsigned> prefix; SRunBlocks() : block(0) {} };

inline std::string FormatRunBlocks(unsigned block, const std::vector<unsigned>& prefix)
{
	char b[16];
	sprintf_s(b, sizeof(b), "%u", block);
	std::string t = b;
	for (size_t i = 0; i < prefix.size(); ++i) t += " " + RunHex(prefix[i]);
	return t;
}

inline bool ParseRunBlocks(const std::string& value, SRunBlocks& out)
{
	std::vector<std::string> f;
	RunSplit(value, f);
	if (f.empty()) return false;
	SRunBlocks r;
	if (!RunParseUnsigned(f[0], r.block) || !r.block) return false;
	for (size_t i = 1; i < f.size(); ++i)
	{
		unsigned h = 0;
		if (!RunParseHex(f[i], h)) return false;
		r.prefix.push_back(h);
	}
	out = r;
	return true;
}

// The records [from, to] that hold the first difference of two paths that differ: the first full block whose running
// hash differs (or that the run did not reach); after the last stored block, the rest up to the longer path's end.
inline void RunDifferingRange(const SRunBlocks& stored, unsigned stored_records, const std::vector<unsigned>& run_prefix,
	unsigned run_records, unsigned& from, unsigned& to)
{
	const unsigned block = stored.block;
	for (size_t k = 0; k < stored.prefix.size(); ++k)
		if (k >= run_prefix.size() || run_prefix[k] != stored.prefix[k])
		{
			from = unsigned(k) * block;
			to = from + block - 1;
			return;
		}
	from = unsigned(stored.prefix.size()) * block;
	const unsigned end = stored_records > run_records ? stored_records : run_records;
	to = end > from ? end - 1 : from;
}

// ---------------------------------------------------------------------------------------------
// The check's verdict and lines.

enum ERunVerdict { eRunNoKeys = 0, eRunNotChecked, eRunEqual, eRunDiffersPath, eRunDiffersInventory };

struct SRunResult
{
	ERunVerdict verdict;
	std::string line;     // without the replayer's prefix
	bool red;             // a '!' line
	std::string hud;      // the HUD line on a difference; empty otherwise
	SRunResult() : verdict(eRunNoKeys), red(false) {}
};

struct SRunStored { SRunHash hash; SRunExtra extra; bool has_blocks; SRunBlocks blocks; SRunStored() : has_blocks(false) {} };

inline std::string RunQ(const std::string& script) { return "'" + script + "'"; }

// More than one level script matched: nothing is checked. names: the matched file names.
inline void RunNotCheckedMatched(const std::vector<std::string>& names, SRunResult& r)
{
	r = SRunResult();
	r.verdict = eRunNotChecked;
	std::string list;
	for (size_t i = 0; i < names.size(); ++i)
		list += (i ? " " : "") + names[i];
	char b[32];
	sprintf_s(b, sizeof(b), "%u", (unsigned)names.size());
	r.line = std::string("run check: not checked, ") + b + " level scripts matched (" + list + ")";
}

// run_hash is empty while start_world is stored: the editor Saved this script from a prediction without a finish (it
// stops before the program's end, for example at a level changer). TRUE with the result's line; nothing is compared.
inline bool RunNoFinish(const std::string& script, const std::string& hash_text, const std::string& start_world_text, SRunResult& r)
{
	if (!hash_text.empty() || start_world_text.empty())
		return false;
	r = SRunResult();
	r.verdict = eRunNotChecked;
	r.line = "run check " + RunQ(script) + ": not checked, the stored prediction has no finish (the editor's prediction stops before the program's end, for example at a level changer)";
	return true;
}

// The program of an autostart is the matched level script's cells [0, level_cells) followed by the cells of an appended
// default script. TRUE when the level script's own cells are done while default cells remain: the replayer takes the
// run check's verdict there, as a level script alone gets it at its program's finish. ip: the next cell to run;
// waiting: a wait is pending. A level script alone (level_cells == total_cells) never gives TRUE.
inline bool RunLevelCellsDone(unsigned ip, unsigned level_cells, unsigned total_cells, bool waiting)
{
	return !waiting && level_cells < total_cells && ip >= level_cells && ip < total_cells;
}

// The keys of one script against its token hash. TRUE when the run is to be hashed (stored is then set); FALSE with the
// result's line otherwise. An empty run_blocks is allowed (the line then names no ticks).
inline bool RunPrepare(const std::string& script, const std::string& hash_text, const std::string& extra_text,
	const std::string& blocks_text, unsigned run_token_hash, SRunStored& stored, SRunResult& r)
{
	r = SRunResult();
	stored = SRunStored();
	if (hash_text.empty())
	{
		r.verdict = eRunNoKeys;
		r.line = "run check: " + RunQ(script) + " has no stored editor path (open and Save it in the editor)";
		return false;
	}
	if (!ParseRunHash(hash_text, stored.hash) || !ParseRunExtra(extra_text, stored.extra)
		|| (!blocks_text.empty() && !ParseRunBlocks(blocks_text, stored.blocks)))
	{
		r.verdict = eRunNoKeys;
		r.line = "run check: " + RunQ(script) + " has a malformed stored editor path (open and Save it in the editor)";
		return false;
	}
	stored.has_blocks = !blocks_text.empty();
	if (stored.hash.token_hash != run_token_hash)
	{
		r.verdict = eRunNotChecked;
		r.line = "run check: not checked, stored keys belong to another script text";
		return false;
	}
	return true;
}

// A program that ended without its finish, or crossed a load: nothing is compared.
inline void RunNotFinished(const std::string& script, bool load, unsigned records, SRunResult& r)
{
	r = SRunResult();
	r.verdict = eRunNotChecked;
	char b[32];
	sprintf_s(b, sizeof(b), "%u", records);
	r.line = "run check " + RunQ(script) + ": not checked, " + (load ? "a load came while the program ran" : "the program stopped before its end")
		+ " (record " + b + ")";
}

struct SRunHit { bool has; std::string who; int tick; SRunHit() : has(false), tick(-1) {} };

// The compare at the finish. records/hash/prefix: the run's records [0, finish); extra: the run's E1 fields at its last
// record (extra_valid FALSE when the game gave none); hit: the first recorded hit on the actor in the run.
inline void RunCompare(const std::string& script, const SRunStored& stored, unsigned records, unsigned hash,
	const std::vector<unsigned>& prefix, bool extra_valid, const SRunExtra& extra, const SRunHit& hit, SRunResult& r)
{
	r = SRunResult();
	const std::string head = "run check " + RunQ(script) + ": ";
	std::string what;
	if (records != stored.hash.records || hash != stored.hash.hash)
	{
		r.verdict = eRunDiffersPath;
		what = "DIFFERS (path)";
		if (stored.has_blocks)
		{
			unsigned from = 0, to = 0;
			RunDifferingRange(stored.blocks, stored.hash.records, prefix, records, from, to);
			char b[64];
			sprintf_s(b, sizeof(b), " in ticks %u-%u", from, to);
			what += b;
		}
	}
	else
	{
		const std::string diff = extra_valid ? RunExtraDifference(extra, stored.extra) : std::string("inventory not read, editor read");
		if (diff.empty())
		{
			r.verdict = eRunEqual;
			r.line = head + "equal to the editor's path";
			return;
		}
		r.verdict = eRunDiffersInventory;
		what = "DIFFERS (inventory: " + diff + ")";
	}
	r.red = true;
	r.hud = head + what;
	std::string tail;
	if (hit.has)
	{
		char b[160];
		sprintf_s(b, sizeof(b), " (first hit by %s at tick %d", hit.who.empty() ? "-" : hit.who.c_str(), hit.tick);
		tail = b;
		if (stored.hash.unvouched >= 0)
		{
			sprintf_s(b, sizeof(b), "; prediction not vouched from %d", stored.hash.unvouched);
			tail += b;
		}
		tail += ")";
	}
	r.line = "! " + head + what + tail;
}

// The verdict of an armed run (the replayer takes it at a stop, at a load, or at once when over is set).
// over: the run took a record beyond the stored finish while its program still ran. The hasher stops adding at the
// finish, so records/hash/prefix/extra are those of [0, finish); the path differs (the program did not finish at the
// stored finish), with the block of the first differing prefix, whatever ends the run afterwards.
// Without over: the program's finish compares; a stop before the finish or a load inside the program is "not checked".
inline void RunVerdict(const std::string& script, const SRunStored& stored, bool finished, bool load, bool over,
	unsigned records, unsigned hash, const std::vector<unsigned>& prefix, bool extra_valid, const SRunExtra& extra,
	const SRunHit& hit, SRunResult& r)
{
	if (over)
	{
		const unsigned past = (records > stored.hash.records ? records : stored.hash.records) + 1;
		RunCompare(script, stored, past, hash, prefix, extra_valid, extra, hit, r);
		return;
	}
	if (!finished || load)
	{
		RunNotFinished(script, load, records, r);
		return;
	}
	RunCompare(script, stored, records, hash, prefix, extra_valid, extra, hit, r);
}

}
