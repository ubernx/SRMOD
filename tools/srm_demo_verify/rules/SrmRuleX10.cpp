// X10 (F.6, F.3, F.8): the files the game read against the allow list of its gamedata. The ledger holds a hash of the
// bytes the game got for every file of a hashed class (configuration, XML, script, spawn, cform, model, save,
// console configuration) and the table hash of every archive. policy/files_<id>.txt is chosen by its archives line:
// the SHA-256 over the take's archive table hashes, sorted bytewise and joined (32 bytes each, no separator).
// Several lists can name the same archives: the game runs with the mod's own files over the vanilla data or with the
// mod's whole gamedata. Exactly one is used, the one that leaves the fewest files unknown. Two lists joined would accept
// a file of one layout that somebody put into the other.
//
// An entry of an archive is looked up by its hash. A loose file needs one line of the list that holds both its hash and
// its name: the game holds empty files and contents that stand under several names, so by the hash alone a script that
// was emptied, or overwritten with another file of the game, would pass.
//
// Findings: a hash of a hashed class that the list does not hold; a loose file whose hash stands in the list under
// other names only; a loose file that hides an archive entry, has no HASH (its class is not hashed, or the recorder did not get to
// it) and is not in the list by name and size: no content would make it a file of the list; the status "unreadable" or
// "changed since open" (what holding a file locked for long or swapping it under the writer leaves behind). The recorder asks for a file that is
// held several times within half a minute before it says "unreadable". Without a list the statuses are still judged and the rest is unknown.
//
// A file that came free before that has its hash, and that is judged like any other. But whoever held it had this long to put another one
// there, with the same size and time, so the hash is not proof of what the game got. It is listed with the time: a virus scanner or a cloud
// folder does the same. A file that was still held when the take ended is listed too, and counts as one without a hash.
//
// A save (class 11) has such a status in honest play (F.3). The game writes the same save again before the writer
// reads it: "changed" is unknown when the ledger holds a write of that save (an OPEN "written by the game", which
// every SAVE_WRITTEN has) between the OPEN and the HASH. The player deletes it in the menu: "unreadable" is unknown,
// the recorder cannot tell a file that is gone from one that is locked. A save that changed without a write by the
// game stays a finding.
//
// Listed in every case: how many loose gameplay files the game ran with (the hashed classes without saves and without
// the player's console configuration) and how many of them hide an archive entry, so that a take says so also before a
// list exists; and the list that was used, by its file name, the first 8 hex digits of its archives hash and its entry
// count: the player's own copy of the list can be edited, and a report made with it must be told from a moderator's.
//
// Not looked up in the list: saves (class 11, X9 follows them), the console configuration (class 12, user.ltx: every
// player's own binds and settings, whose values the variable snapshot holds anyway) and files the game wrote. The
// recorder gives class 12 only to a .ltx below $app_data_root$ that lies below none of the content folders of
// fsgame.ltx, so the treated name is not tested again: with both roots one folder it begins with $fs_root$
// (SrmSanitise.cpp AddPath). A class-12 file is still looked up when it hides an archive entry or comes from the
// start scan, which walks only the game's content folders. The console files left out are listed: up to kMaxLines
// names, each with its end kept, and a line with the number of the others.
// The timer's file (speedrun\timer.ltx, manual 5.6) is not looked up either when it is a loose file that hides no archive
// entry: it holds the runner's own split table, and only the timer reads it. It is listed by name.

#include "SrmRule.h"

namespace srmd {

namespace {

// 2^20 opens: about 80 MiB for opens and hashes together at most, inside the budget of VerifyFile (E.12).
// A listed name keeps its last kNameTail - 1 bytes; with "not looked up: " it fits a line of 192 bytes. A name in a
// finding keeps its last kFindingTail - 1 bytes, so that "unknown loose file over an archive entry: " fits too.
enum { kMaxOpens = 1u << 20, kMaxArchives = 4096, kMaxLines = 8, kNameTail = 160, kFindingTail = 128, kHeldTail = 96 };

struct SOpen { uint64_t t_us; uint32_t ref, file; uint8_t cls, flags; bool loose, hashed; uint32_t size; };	// hashed: there is a hash for it
// A save that the game wrote: the bytes of its name in the dictionary, without folder and ".sav".
struct SSaved { const char* s; uint32_t n; };
struct SWrittenAt { uint32_t name; uint64_t t_us; };	// name: its place among the names of saves

class CRuleX10 : public IRule
{
public:
	CRuleX10() : m_dict(1u << DK_FILE), m_full(false)
	{
		// Without these every file would be an unknown one. The archives are 4096 at most, and the lines are those of the policy.
		m_archives.NoBudget();
		m_list.NoBudget();
		m_names.NoBudget();
	}

	uint64_t Streams() const override { return (uint64_t(1) << BT_DICT) | (uint64_t(1) << BT_LEDGER); }

	void Record(const STakeFacts&, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (h.type == BT_DICT) {
			m_dict.Record(type, body, n);
			return;
		}
		if (type == LEDGER_OPEN) {
			SLedgerOpen o;
			if (Decode(body, n, o)) {
				const SOpen x = { t, o.ref, o.file, o.cls, o.flags, !o.archive, false, o.size };
				if (!m_opens.Push(x, kMaxOpens))
					m_full = true;
			}
		} else if (type == LEDGER_HASH) {
			SLedgerHash hh;
			if (Decode(body, n, hh)) {
				const SHashAt x = { t, hh };
				if (!m_hash.Push(x, kMaxOpens))
					m_full = true;
			}
		} else if (type == LEDGER_ARCHIVE) {
			SLedgerArchive a;
			if (Decode(body, n, a)) {
				Archive(a);
			}
		}
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		m_dict.Told("X10", out);
		if (!m_opens.Count() && !m_hash.Count() && m_full) {
			out.Add("X10", VR_UNKNOWN, 0, "too many ledger records; none was looked at");
			return true;
		}
		if (!m_opens.Count() && !m_hash.Count()) {
			out.Add("X10", VR_UNKNOWN, 0, "no ledger records");
			return true;
		}
		Sort();
		Saves();
		for (uint32_t i = 0; i < m_hash.Count(); ++i)
			if (m_hash[i].h.status != HASH_STILL_HELD)
				if (SOpen* o = Open(m_hash[i].h.ref))
					o->hashed = true;
		CPolicyFileList* list = new (std::nothrow) CPolicyFileList;
		const bool have_list = ChooseList(f.policy, list);
		uint32_t findings = 0, checked = 0, unhashed = 0, saves_changed = 0, saves_gone = 0, held = 0;
		for (uint32_t i = 0; i < m_hash.Count(); ++i) {
			const SLedgerHash& hh = m_hash[i].h;
			const SOpen* o = Open(hh.ref);
			if (!o || !RuleHashed(o->cls))
				continue;
			if ((hh.status == HASH_HELD || hh.status == HASH_STILL_HELD) && ++held <= kMaxLines) {
				char file[kHeldTail], for_s[32];
				Tail(o->file, file, sizeof(file));
				FormatSeconds(uint64_t(hh.held_ms) * 1000, for_s, sizeof(for_s));
				out.Add("X10", VR_LISTED, m_hash[i].t_us, "file %s was held by another program for %s s %s", file, for_s,
					hh.status == HASH_HELD ? "before it could be read" : "and until the demo ended");
			}
			if (hh.status == HASH_STILL_HELD)
				continue;
			if (o->cls == FC_SAVE && hh.status == HASH_UNREADABLE) {
				++saves_gone;
				continue;
			}
			if (o->cls == FC_SAVE && hh.status == HASH_CHANGED && WrittenBetween(*o, m_hash[i].t_us)) {
				++saves_changed;
				continue;
			}
			// The game may have written it, and the record of that found no room.
			if (o->cls == FC_SAVE && hh.status == HASH_CHANGED && (m_full || m_dict.Refused(o->file)))
				continue;
			char name[kFindingTail], at[32];
			Tail(o->file, name, sizeof(name));
			FormatDemoTime(m_hash[i].t_us, true, at, sizeof(at));
			if (hh.status == HASH_UNREADABLE || hh.status == HASH_CHANGED) {
				if (++findings <= kMaxLines)
					out.Add("X10", VR_FINDING, m_hash[i].t_us, "file %s %s at %s", name,
						hh.status == HASH_UNREADABLE ? "unreadable" : "changed since open", at);
				continue;
			}
			if (!have_list)
				continue;
			if (o->cls == FC_CONSOLE && !(o->flags & OPF_WRITTEN) && PlayersOwn(*o)) {
				if (!m_console.Push(o->file, kMaxOpens))
					m_full = true;
				continue;
			}
			if (!(o->flags & OPF_WRITTEN) && RunnersTimer(*o)) {
				if (!m_timer.Push(o->file, kMaxOpens))
					m_full = true;
				continue;
			}
			if (!LookedUp(*o) || m_dict.Refused(o->file))
				continue;
			++checked;
			const EFound found = InList(*list, *o, hh.hash);
			if (found != FOUND && ++findings <= kMaxLines)
				out.Add("X10", VR_FINDING, m_hash[i].t_us, found == OTHER_NAME ? "file %s has the content of another file of the list"
					: (o->flags & OPF_HIDES_ARCHIVE) ? "unknown loose file over an archive entry: %s" : "unknown file %s", name);
		}
		// A loose file without a hash that hides an archive entry: by name and size.
		for (uint32_t i = 0; i < m_opens.Count(); ++i) {
			const SOpen& o = m_opens[i];
			if (!ByName(i))
				continue;
			if (!RuleHashed(o.cls))
				++unhashed;
			if (!have_list || m_dict.Refused(o.file))
				continue;
			if (!InListByName(*list, o) && ++findings <= kMaxLines) {
				char name[kFindingTail];
				Tail(o.file, name, sizeof(name));
				out.Add("X10", VR_FINDING, 0, "unknown loose file over an archive entry: %s", name);
			}
		}
		char used[112];
		used[0] = 0;
		if (have_list) {
			const uint8_t* b = list->Archives().b;
			snprintf(used, sizeof(used), "file list %s %02x%02x%02x%02x with %u entries", list->Name(), b[0], b[1], b[2], b[3], list->Count());
		}
		delete list;
		Loose(out, used);
		Timer(out);
		Console(out);
		if (!m_full)
			Unhashed(out);
		if (held > kMaxLines)
			out.Add("X10", VR_LISTED, 0, "%u more files were held by another program", held - kMaxLines);
		if (saves_changed)
			out.Add("X10", VR_UNKNOWN, 0, "saves written again by the game before they were hashed: %u", saves_changed);
		if (saves_gone)
			out.Add("X10", VR_UNKNOWN, 0, "saves deleted or locked before they were hashed: %u", saves_gone);
		if (findings > kMaxLines)
			out.Add("X10", VR_FINDING, 0, "%u more files", findings - kMaxLines);
		if (m_full)
			out.Add("X10", VR_UNKNOWN, 0, "too many ledger records; some were not looked at");
		if (!m_archives.Count())
			out.Add("X10", VR_UNKNOWN, 0, "no archive records");
		else if (!have_list)
			out.Add("X10", VR_UNKNOWN, 0, "no file list for this game");
		if (!findings && have_list)
			out.Add("X10", VR_PASS, 0, "%u hashed files and %u loose files over archive entries are in the %s", checked, unhashed, used);
		else if (!findings)
			out.Add("X10", VR_PASS, 0, "no file was unreadable or changed since open");
		return true;
	}

private:
	struct SHashAt { uint64_t t_us; SLedgerHash h; };
	struct SListed { SSha256 hash; uint32_t line; };
	struct SNamed { SSaved name; uint32_t file; };
	struct SPlace { uint32_t file, place; };
	enum EFound { NOT_FOUND, OTHER_NAME, FOUND };

	// The archives by their index, each once: the first record of it counts.
	void Archive(const SLedgerArchive& a)
	{
		uint32_t lo = 0, hi = m_archives.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (m_archives[mid].index < a.index)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (lo < m_archives.Count() && m_archives[lo].index == a.index)
			return;
		if (!m_archives.Push(a, kMaxArchives)) {
			m_full = true;
			return;
		}
		for (uint32_t i = m_archives.Count() - 1; i > lo; --i)
			m_archives[i] = m_archives[i - 1];
		m_archives[lo] = a;
	}

	// The opens by reference, for a binary search; the recorder may write two threads' records out of order.
	void Sort()
	{
		const uint32_t n = m_opens.Count();
		if (n > 1)
			HeapSort(&m_opens[0], n, [](const SOpen& a, const SOpen& b) { return a.ref != b.ref ? a.ref < b.ref : a.t_us < b.t_us; });
	}
	SOpen* Open(uint32_t ref) { return const_cast<SOpen*>(static_cast<const CRuleX10*>(this)->Open(ref)); }
	const SOpen* Open(uint32_t ref) const
	{
		uint32_t lo = 0, hi = m_opens.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (m_opens[mid].ref < ref)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo < m_opens.Count() && m_opens[lo].ref == ref ? &m_opens[lo] : 0;
	}

	SSha256 ArchivesId()
	{
		const uint32_t n = m_archives.Count();
		CVerifyArray<SSha256> tables;
		tables.NoBudget();
		for (uint32_t i = 0; i < n; ++i)
			tables.Push(m_archives[i].table_hash);
		if (tables.Count() > 1)
			HeapSort(&tables[0], tables.Count(), [](const SSha256& a, const SSha256& b) { return memcmp(a.b, b.b, 32) < 0; });
		CSha256 h;
		for (uint32_t i = 0; i < tables.Count(); ++i)
			h.Update(tables[i].b, 32);
		return h.Final();
	}

	// Of the lists for the take's archives the one that leaves the fewest files unknown, in 'list' and m_list.
	bool ChooseList(const CPolicy* policy, CPolicyFileList*& list)
	{
		if (!list || !m_archives.Count())
			return false;
		const SSha256 id = ArchivesId();
		if (!policy->FindFileList(id, *list))
			return false;
		Hashes(*list);
		uint32_t best = Unknown(*list);
		for (uint32_t i = 1; best; ++i) {
			CPolicyFileList* next = new (std::nothrow) CPolicyFileList;
			if (!next || !policy->FindFileList(id, *next, i)) {
				delete next;
				break;
			}
			Hashes(*next);
			const uint32_t unknown = Unknown(*next);
			if (unknown < best) {
				best = unknown;
				CPolicyFileList* worse = list;
				list = next;
				next = worse;
			}
			delete next;
		}
		Hashes(*list);
		return true;
	}

	// The lines of the list in the two orders in which they are searched.
	void Hashes(const CPolicyFileList& list)
	{
		m_list.Truncate(0);
		m_names.Truncate(0);
		for (uint32_t i = 0; i < list.Count(); ++i) {
			const SListed x = { list.At(i).hash, i };
			if (!m_list.Push(x, kMaxOpens) || !m_names.Push(i, kMaxOpens))
				m_full = true;
		}
		if (m_list.Count() > 1)
			HeapSort(&m_list[0], m_list.Count(), [&list](const SListed& a, const SListed& b) {
				const int c = memcmp(a.hash.b, b.hash.b, 32);
				return c ? c < 0 : CompareLines(list, a.line, b.line) < 0;
			});
		if (m_names.Count() > 1)
			HeapSort(&m_names[0], m_names.Count(), [&list](uint32_t a, uint32_t b) {
				const int c = CompareLines(list, a, b);
				return c ? c < 0 : list.At(a).size < list.At(b).size;
			});
	}
	// By name without its root and without regard to case.
	static int CompareLines(const CPolicyFileList& list, uint32_t a, uint32_t b)
	{
		const char* s = list.At(b).name;
		uint32_t n = uint32_t(strlen(s));
		SkipRoot(s, n);
		return CompareListed(list.At(a), s, n);
	}

	// How many files of the take the list does not hold (m_list: its hashes).
	uint32_t Unknown(const CPolicyFileList& list) const
	{
		uint32_t n = 0;
		for (uint32_t i = 0; i < m_hash.Count(); ++i) {
			const SLedgerHash& hh = m_hash[i].h;
			const SOpen* o = Open(hh.ref);
			n += o && LookedUp(*o) && hh.status != HASH_UNREADABLE && hh.status != HASH_CHANGED && hh.status != HASH_STILL_HELD && InList(list, *o, hh.hash) != FOUND;
		}
		for (uint32_t i = 0; i < m_opens.Count(); ++i)
			n += ByName(i) && !InListByName(list, m_opens[i]);
		return n;
	}

	// The file is looked up by name and size: it hides an archive entry, and its class is not hashed or its HASH is missing.
	bool ByName(uint32_t i) const
	{
		const SOpen& o = m_opens[i];
		return (o.flags & OPF_HIDES_ARCHIVE) && (!RuleHashed(o.cls) || (!m_full && o.loose && NoHash(i) && LookedUp(o)));
	}
	// A file of a hashed class whose HASH the take does not hold. After Sort: opens of one reference stand together, and the first of
	// them has the mark.
	bool NoHash(uint32_t i) const
	{
		const SOpen& o = m_opens[i];
		return !o.hashed && RuleHashed(o.cls) && !(i && m_opens[i - 1].ref == o.ref);
	}

	bool LookedUp(const SOpen& o) const
	{
		return RuleHashed(o.cls) && o.cls != FC_SAVE && !(o.flags & OPF_WRITTEN) && !(o.cls == FC_CONSOLE && PlayersOwn(o))
			&& !RunnersTimer(o);
	}

	// The split table of the timer where the timer looks for it (SpeedrunTimer.cpp): $game_data$\speedrun\,
	// $game_config$\speedrun\ and $game_config$\ of the shipped fsgame.ltx.
	bool RunnersTimer(const SOpen& o) const
	{
		static const char* const kNames[] = { "gamedata\\speedrun\\timer.ltx", "gamedata\\config\\speedrun\\timer.ltx",
			"gamedata\\config\\timer.ltx" };
		uint32_t n = 0;
		const char* s = o.loose && !(o.flags & OPF_HIDES_ARCHIVE) ? m_dict.Find(o.file, DK_FILE, n) : 0;
		if (!s)
			return false;
		SkipRoot(s, n);
		for (const char* name : kNames)
			if (RuleSameName(name, strlen(name), s, n))
				return true;
		return false;
	}

	// By name and size. The list names the game folder "$fs_root$\"; the engine's path of that alias is empty, so a take names the
	// file from "gamedata\" on.
	bool InListByName(const CPolicyFileList& list, const SOpen& o) const
	{
		uint32_t n = 0;
		const char* s = m_dict.Find(o.file, DK_FILE, n);
		if (!s)
			return false;
		SkipRoot(s, n);
		uint32_t lo = 0, hi = m_names.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			const SPolicyFile& e = list.At(m_names[mid]);
			const int c = CompareListed(e, s, n);
			if (c < 0 || (!c && e.size < o.size))
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo < m_names.Count() && list.At(m_names[lo]).size == o.size && !CompareListed(list.At(m_names[lo]), s, n);
	}
	// 's' without the root, as SkipRoot leaves it.
	static int CompareListed(const SPolicyFile& e, const char* s, uint32_t n)
	{
		const char* name = e.name;
		uint32_t len = uint32_t(strlen(name));
		SkipRoot(name, len);
		return RuleCompareNames(name, len, s, n);
	}
	static void SkipRoot(const char*& s, uint32_t& n)
	{
		static const char kRoot[] = "$fs_root$\\";
		const uint32_t len = sizeof(kRoot) - 1;
		if (n > len && RuleSameName(s, len, kRoot, len)) {
			s += len;
			n -= len;
		}
	}

	// The name of a save without its folder and ".sav".
	SSaved SaveName(uint32_t file) const
	{
		SSaved x = { "", 0 };
		uint32_t n = 0;
		const char* s = m_dict.Find(file, DK_FILE, n);
		if (!s)
			return x;
		uint32_t at = n;
		while (at && s[at - 1] != '\\' && s[at - 1] != '/')
			--at;
		if (n - at > 4 && RuleSameName(s + n - 4, 4, ".sav", 4))
			n -= 4;
		x.s = s + at;
		x.n = n - at;
		return x;
	}

	static int CompareName(const SSaved& x, const SSaved& y) { return RuleCompareNames(x.s, x.n, y.s, y.n); }

	// The saves the game wrote, sorted by name and time. After the last record: the dictionary does not move any more. The names are
	// sorted by themselves, once per id, and stand for their place then: the writes need no look at the letters.
	void Saves()
	{
		CVerifyArray<uint32_t> ids;
		for (uint32_t i = 0; i < m_opens.Count(); ++i)
			if (m_opens[i].cls == FC_SAVE && !ids.Push(m_opens[i].file, kMaxOpens))
				m_full = true;
		const uint32_t count = Unique(ids);
		CVerifyArray<SNamed> names;
		for (uint32_t i = 0; i < count; ++i) {
			const SNamed x = { SaveName(ids[i]), ids[i] };
			if (x.name.n && !names.Push(x, kMaxOpens))
				m_full = true;
		}
		if (names.Count() > 1)
			HeapSort(&names[0], names.Count(), [](const SNamed& a, const SNamed& b) { return CompareName(a.name, b.name) < 0; });
		uint32_t place = 0;
		for (uint32_t i = 0; i < names.Count(); ++i) {
			if (!i || CompareName(names[i - 1].name, names[i].name))
				++place;
			const SPlace x = { names[i].file, place };
			if (!m_place.Push(x, kMaxOpens))
				m_full = true;
		}
		if (m_place.Count() > 1)
			HeapSort(&m_place[0], m_place.Count(), [](const SPlace& a, const SPlace& b) { return a.file < b.file; });
		for (uint32_t i = 0; i < m_opens.Count(); ++i) {
			if (m_opens[i].cls != FC_SAVE || !(m_opens[i].flags & OPF_WRITTEN))
				continue;
			const SWrittenAt x = { Place(m_opens[i].file), m_opens[i].t_us };
			if (x.name && !m_saved.Push(x, kMaxOpens))
				m_full = true;
		}
		if (m_saved.Count() > 1)
			HeapSort(&m_saved[0], m_saved.Count(), [](const SWrittenAt& a, const SWrittenAt& b) { return a.name != b.name ? a.name < b.name : a.t_us < b.t_us; });
	}
	// The place of a save's name among all of them, from 1 on; equal names have one place. 0: no name.
	uint32_t Place(uint32_t file) const
	{
		uint32_t lo = 0, hi = m_place.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (m_place[mid].file < file)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo < m_place.Count() && m_place[lo].file == file ? m_place[lo].place : 0;
	}

	// The game wrote the save of 'o' after that OPEN and not after its HASH.
	bool WrittenBetween(const SOpen& o, uint64_t hash_us) const
	{
		const uint32_t name = Place(o.file);
		if (!name)
			return false;
		uint32_t lo = 0, hi = m_saved.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (m_saved[mid].name < name || (m_saved[mid].name == name && m_saved[mid].t_us <= o.t_us))
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo < m_saved.Count() && m_saved[lo].name == name && m_saved[lo].t_us <= hash_us;
	}

	// The files of a hashed class whose HASH the take does not hold: their content is not known. A recorder that had no time for it
	// counts it as lost, and a take that was cut off has it behind its last seal. Named is one over an archive entry before others,
	// and a save only when there is nothing else that is loose.
	void Unhashed(CRuleOut& out) const
	{
		enum { LOOSE, SAVE, PACKED, KINDS };
		static const char* const kText[KINDS] = { "loose files", "saves", "files of archives" };
		uint32_t count[KINDS] = {}, hide = 0;
		const SOpen* first[KINDS] = {};
		for (uint32_t i = 0; i < m_opens.Count(); ++i) {
			const SOpen& o = m_opens[i];
			if (!NoHash(i))
				continue;
			const int kind = !o.loose ? PACKED : o.cls == FC_SAVE ? SAVE : LOOSE;
			const bool hides = kind == LOOSE && (o.flags & OPF_HIDES_ARCHIVE);
			if (!count[kind]++ || (hides && !hide))
				first[kind] = &o;
			hide += hides;
		}
		int kind = 0;
		while (kind < KINDS && !count[kind])
			++kind;
		if (kind == KINDS)
			return;
		char front[96], over[48] = "", more[80] = "", name[96];
		if (hide)
			snprintf(over, sizeof(over), ", %u of them over archive entries", hide);
		const int before = snprintf(front, sizeof(front), "%u %s without a hash%s, first ", count[kind], kText[kind], over);
		const uint32_t saves = kind < SAVE ? count[SAVE] : 0, packed = kind < PACKED ? count[PACKED] : 0;
		int behind = 0;
		if (saves && packed)
			behind = snprintf(more, sizeof(more), "; %u saves and %u files of archives without one", saves, packed);
		else if (saves || packed)
			behind = snprintf(more, sizeof(more), "; %u %s without one", saves ? saves : packed, kText[saves ? SAVE : PACKED]);
		// A line has 191 bytes; the numbers have 7 digits at most, so the name keeps 50 at least.
		const size_t room = 192 - size_t(before) - size_t(behind);
		Tail(first[kind]->file, name, room < sizeof(name) ? room : sizeof(name));
		out.Add("X10", VR_UNKNOWN, first[kind]->t_us, "%s%s%s", front, name, more);
	}

	// The loose gameplay files, each name once, and the list.
	void Loose(CRuleOut& out, const char* used)
	{
		CVerifyArray<uint32_t> names;		// id x 2, plus 1 when it hides an archive entry
		for (uint32_t i = 0; i < m_opens.Count(); ++i) {
			const SOpen& o = m_opens[i];
			if (!o.loose || !RuleHashed(o.cls) || o.cls == FC_SAVE || (o.flags & OPF_WRITTEN) || (o.cls == FC_CONSOLE && PlayersOwn(o)))
				continue;
			if (!names.Push(o.file * 2 + ((o.flags & OPF_HIDES_ARCHIVE) ? 1 : 0), kMaxOpens))
				m_full = true;
		}
		if (names.Count() > 1)
			HeapSort(&names[0], names.Count(), [](uint32_t a, uint32_t b) { return a < b; });
		uint32_t files = 0, hide = 0;
		for (uint32_t i = 0; i < names.Count(); ++i)
			if (i + 1 == names.Count() || names[i + 1] / 2 != names[i] / 2) {
				++files;
				hide += names[i] & 1;		// the last of a name holds the flag if any has it
			}
		out.Add("X10", VR_LISTED, 0, "the game ran with %u loose gameplay files, %u of them over archive entries (%s)", files, hide,
			used[0] ? used : "no file list");
	}

	// The timer's files that were not looked up: at most the three names, in whatever case they were opened.
	void Timer(CRuleOut& out)
	{
		const uint32_t n = Unique(m_timer);
		for (uint32_t i = 0; i < n && i < uint32_t(kMaxLines); ++i) {
			char name[kNameTail];
			Tail(m_timer[i], name, sizeof(name));
			out.Add("X10", VR_LISTED, 0, "not looked up: %s", name);
		}
	}

	// Sorts name ids and moves each id once to the front; gives their number.
	static uint32_t Unique(CVerifyArray<uint32_t>& ids)
	{
		const uint32_t n = ids.Count();
		if (!n)
			return 0;
		HeapSort(&ids[0], n, [](uint32_t a, uint32_t b) { return a < b; });
		uint32_t unique = 0;
		for (uint32_t i = 0; i < n; ++i)
			if (!i || ids[i] != ids[i - 1])
				ids[unique++] = ids[i];
		return unique;
	}

	static bool PlayersOwn(const SOpen& o) { return !(o.flags & (OPF_HIDES_ARCHIVE | OPF_START_SCAN)); }

	// The console configuration that was not looked up: one line per file for up to kMaxLines of them, those in a
	// subfolder first (a level.ltx read through a moved $level$ lies in one; user.ltx and cfg_load files usually do
	// not), each group by name id, then a line with the number of the others, as X9 and X11 do: up to kMaxLines files
	// "Listed" counts files (close review round 3, R3-A1). A long name keeps its end, which holds the file's own name.
	// A file read twice counts once (close review round 2, R2-A1).
	void Console(CRuleOut& out)
	{
		const uint32_t files = Unique(m_console);
		uint32_t named = 0;
		for (int pass = 0; pass < 2; ++pass)
			for (uint32_t i = 0; i < files && named < kMaxLines; ++i) {
				if (InSubfolder(m_console[i]) != (pass == 0))
					continue;
				char name[kNameTail];
				Tail(m_console[i], name, sizeof(name));
				out.Add("X10", VR_LISTED, 0, "not looked up: %s", name);
				++named;
			}
		if (files > kMaxLines)
			out.Add("X10", VR_LISTED, 0, "%u more console configuration files not looked up", files - uint32_t(kMaxLines));
	}

	// Below a folder of its own under the root its name begins with: "$app_data_root$\l01_escape\level.ltx", not
	// "$app_data_root$\user.ltx". A name without an alias counts every separator but the one after its drive.
	bool InSubfolder(uint32_t id) const
	{
		uint32_t n = 0;
		const char* s = m_dict.Find(id, DK_FILE, n);
		if (!s)
			return false;
		uint32_t at = 0;
		if (n && s[0] == '$') {
			at = 1;
			while (at < n && s[at] != '$')
				++at;
			++at;
		}
		uint32_t separators = 0;
		for (uint32_t i = at; i < n; ++i)
			separators += s[i] == '\\' || s[i] == '/';
		return separators > 1;
	}

	// The name of 'id', cut to fit from its front: "..." and the last bytes.
	void Tail(uint32_t id, char* out, size_t cap) const
	{
		uint32_t n = 0;
		const char* s = m_dict.Find(id, DK_FILE, n);
		if (!s) {
			s = "?";
			n = 1;
		}
		if (n < cap) {
			memcpy(out, s, n);
			out[n] = 0;
			return;
		}
		const size_t keep = cap - 4;
		memcpy(out, "...", 3);
		memcpy(out + 3, s + n - keep, keep);
		out[cap - 1] = 0;
	}

	// A file of a hashed class (m_list: the hashes of 'list'): an archive entry by its hash, a loose file by hash and name.
	EFound InList(const CPolicyFileList& list, const SOpen& o, const SSha256& hash) const
	{
		uint32_t n = 0;
		const char* s = 0;
		if (o.loose) {
			s = m_dict.Find(o.file, DK_FILE, n);
			if (s)
				SkipRoot(s, n);
		}
		// The first line that is not below the hash, and with a name not below hash and name.
		uint32_t lo = 0, hi = m_list.Count();
		bool hashed = false;
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			int c = memcmp(m_list[mid].hash.b, hash.b, 32);
			hashed = hashed || !c;
			if (!c && s)
				c = CompareListed(list.At(m_list[mid].line), s, n);
			if (!c && (s || !o.loose))
				return FOUND;
			if (c < 0)
				lo = mid + 1;
			else
				hi = mid;
		}
		return hashed ? OTHER_NAME : NOT_FOUND;
	}

	CRuleDict m_dict;
	CVerifyArray<SOpen> m_opens;
	CVerifyArray<SHashAt> m_hash;
	CVerifyArray<SLedgerArchive> m_archives;
	CVerifyArray<SListed> m_list;	// the hashes of the file list with their lines, sorted by hash and name
	CVerifyArray<uint32_t> m_names;	// the lines of the file list, sorted by name and size
	CVerifyArray<SPlace> m_place;	// the places of the names of saves, by id
	CVerifyArray<SWrittenAt> m_saved;	// the saves the game wrote, by name and time
	CVerifyArray<uint32_t> m_timer;		// name ids of the timer's files that were not looked up
	CVerifyArray<uint32_t> m_console;	// name ids of the console configuration that was not looked up
	bool m_full;
};

}	// namespace

IRule* MakeRuleX10() { return new (std::nothrow) CRuleX10; }

}	// namespace srmd
