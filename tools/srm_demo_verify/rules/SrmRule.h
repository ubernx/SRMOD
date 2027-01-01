#pragma once

// Inside the verifier library: what VerifyFile learnt about a take, what a rule is, and the rule table
// (design F.6, F.8). Not for the fronts: they call VerifyFile.
//
// How a rule works. VerifyFile runs the structure check once. Every block that a seal with a good signature covers is handed to
// the rules as it comes, group by group, in file order: the SEAL payloads to Seal(), the records of the block types a
// rule names in Streams() to Record(). The unsealed tail of a file is never handed out (E.11). Finish() then gets the
// facts of the whole take and writes the rule's results. A rule never reads the file itself, except to look at other
// files (X12).
//
// A new rule is a file SrmRuleXnn.cpp with a Make function and one line in SrmRuleTable.cpp.

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <new>

#include "SrmPolicy.h"
#include "SrmVerify.h"
#include "../../../xr_3da/srm_demo/format/SrmHeapSort.h"
#include "../../../xr_3da/srm_demo/format/SrmRecords.h"
#include "../../../xr_3da/srm_demo/format/SrmStructure.h"

namespace srmd {

// The memory of one VerifyFile (E.12: a reader of hostile files stays within 256 MiB in all; in the game the verifier
// runs inside the 2 GiB process). Every array and dictionary of the rules, the policy and the facts is counted
// against it, so a crafted file that is signed by its own key cannot make the rules together allocate more; an
// array that would go over it refuses like one at its own limit, and the rule says "unknown". One per thread: the
// game may verify on a worker while the editor's check panel verifies on another.
struct SVerifyBudget
{
	size_t limit;		// 0: none (outside VerifyFile)
	size_t used, peak;
	uint32_t run;		// counts the VerifyFile calls of the thread; memory of an older run is not given back to a newer
};
SVerifyBudget& VerifyBudget();
void VerifyBudgetBegin(size_t limit);
void VerifyBudgetEnd();
// The budget of VerifyFile. The structure check, its inflater and the report need the rest of E.12's 256 MiB.
extern size_t g_verify_memory;

// Growth by 'more' bytes under the budget of the thread. False: over it. 'run' gets the run that was charged.
inline bool VerifyCharge(size_t more, uint32_t& run)
{
	SVerifyBudget& b = VerifyBudget();
	if (b.limit && (b.used > b.limit || more > b.limit - b.used))
		return false;
	b.used += more;
	if (b.used > b.peak)
		b.peak = b.used;
	run = b.run;
	return true;
}
inline void VerifyRelease(size_t bytes, uint32_t run)
{
	SVerifyBudget& b = VerifyBudget();
	if (run == b.run)
		b.used = bytes > b.used ? 0 : b.used - bytes;
}

// A growing array of plain structs in malloc memory (no std:: container may reach the engine, no exception).
template <class T> class CVerifyArray
{
public:
	CVerifyArray() : m_p(0), m_count(0), m_cap(0), m_run(0), m_free(false) {}
	~CVerifyArray()
	{
		free(m_p);
		if (!m_free)
			VerifyRelease(size_t(m_cap) * sizeof(T), m_run);
	}
	CVerifyArray(const CVerifyArray&) = delete;
	CVerifyArray& operator=(const CVerifyArray&) = delete;

	// False: over 'limit' entries, over the budget or no memory; nothing was added.
	bool Push(const T& v, uint32_t limit = 1u << 24)
	{
		if (m_count == m_cap) {
			const uint32_t cap = m_cap ? m_cap * 2 : 64;
			if (cap > limit || size_t(cap) > ((size_t)-1) / sizeof(T))
				return false;
			// The old block is given back first: the budget counts what the array holds, and realloc moves it.
			if (!m_free) {
				VerifyRelease(size_t(m_cap) * sizeof(T), m_run);
				if (!VerifyCharge(size_t(cap) * sizeof(T), m_run)) {
					VerifyCharge(size_t(m_cap) * sizeof(T), m_run);
					return false;
				}
			}
			void* p = realloc(m_p, size_t(cap) * sizeof(T));
			if (!p) {
				if (!m_free) {
					VerifyRelease(size_t(cap) * sizeof(T), m_run);
					VerifyCharge(size_t(m_cap) * sizeof(T), m_run);
				}
				return false;
			}
			m_p = static_cast<T*>(p);
			m_cap = cap;
		}
		memcpy(static_cast<void*>(m_p + m_count), &v, sizeof(T));
		++m_count;
		return true;
	}
	// Not counted against the budget: only for lists that a small fixed number limits, and without which there would be no report
	// or a wrong one: the lines of the report and of a rule, the seals, the blocks of a group, the lines of the policy.
	void NoBudget() { m_free = true; }
	uint32_t Count() const { return m_count; }
	// Keeps the first n entries; the memory stays with the array.
	void Truncate(uint32_t n) { if (n < m_count) m_count = n; }
	const T& operator[](uint32_t i) const { return m_p[i]; }
	T& operator[](uint32_t i) { return m_p[i]; }

private:
	T* m_p;
	uint32_t m_count, m_cap;
	uint32_t m_run;
	bool m_free;
};

// A file through the C runtime, shared for reading and writing: a running take may be read while it grows (the
// structure check reads its length once).
class CVerifyFile : public ISrmByteSource
{
public:
	CVerifyFile() : m_f(0), m_size(0) {}
	~CVerifyFile();
	CVerifyFile(const CVerifyFile&) = delete;
	CVerifyFile& operator=(const CVerifyFile&) = delete;

	bool Open(const wchar_t* path);
	bool ReadAt(uint64_t offset, void* p, size_t n) override;
	uint64_t Size() const override { return m_size; }

private:
	FILE* m_f;
	uint64_t m_size;
};

// How much of one take is read (E.12): so many records, in the block types that the rules want, and so many seals. A take of
// 10 hours has about 11 million records and 36 000 seals; one of 10 hours with the busiest second of all takes, 95 million. Fixed
// numbers and never a time, so that everybody gets the same report. Behind them the take is treated as a file that ends there.
extern uint64_t g_verify_records;
extern uint32_t g_verify_seals;

// Gives the blocks of a take to Read, group by group, up to those limits. A group that goes over one is not given at all, and
// the structure check ends in front of it.
class CLimitedOut : public IStructureOut
{
public:
	// wanted: bit (1 << block type) of the types that are read. cancel: may be NULL; it is looked at before every block, because one group
	// can hold the work of the whole limit. Once it is set nothing more is read, and the reader is Cancelled().
	explicit CLimitedOut(uint64_t wanted, volatile long* cancel = 0) : m_wanted(wanted), m_cancel(cancel), m_records(0), m_group(0), m_seals(0), m_enough(false), m_no_memory(false)
	{
		m_blocks.NoBudget();		// the structure check allows a group no more than 87 381
	}
	CLimitedOut(const CLimitedOut&) = delete;
	CLimitedOut& operator=(const CLimitedOut&) = delete;

	void Block(const SBlockRef& b, bool sealed) final;
	bool Enough() final { return m_enough; }
	bool NoMemory() const { return m_no_memory; }
	bool Cancelled() const { return m_cancel && *m_cancel; }

protected:
	~CLimitedOut() {}
	// HEAD; the blocks of a group that is read, its SEAL last; INDEX and END. Not the unsealed tail.
	virtual void Read(const SBlockRef& b) = 0;
	uint64_t m_wanted;

private:
	volatile long* const m_cancel;
	CVerifyArray<SBlockRef> m_blocks;	// of the open group
	uint64_t m_records, m_group;		// of the groups that were read, and of the open one
	uint32_t m_seals;
	bool m_enough, m_no_memory;
};

struct SSealFact { uint32_t index; uint64_t t_us; uint32_t flags; SSha256 chain_after; };

enum ECertificate : unsigned char;	// crypto/SrmCertificate.h

// Everything VerifyFile knows about the take when the rules finish. Fields from HEAD are what the file claims; whether
// a signature covers them is in st.head_signature and st.state.
struct STakeFacts
{
	const wchar_t* path;
	const SVerifyOptions* options;
	const CPolicy* policy;

	SStructure st;					// CheckStructure; st.prologue holds take id, process id and ordinal
	uint64_t file_bytes;

	bool head_read;					// the HEAD payload was found and opened
	uint32_t schema;				// tag 1; 0: not named
	bool has_prev;					// tag 5
	SHeadPrev prev;
	bool has_clock;					// tag 6
	SHeadClock clock;
	bool has_flavour;				// tag 2, key flavour
	uint32_t flavour;
	char build_id[64];				// certificate line build_id, empty without one
	ECertificate cert;				// tag 4 against the root keys of builds.txt; CERT_NO_ROOT when that has none; CERT_NO_LINE without tag 4
	size_t cert_root;				// which of them signed it, with CERT_SIGNED

	bool has_end;					// a sealed END (the file is closed)
	SEndPayload end;

	uint64_t features;				// sealed FEATURE and STATE records, END
	// Both without the bits of kRuleNoTool:
	bool features_before;			// a FEATURE record says: set before this take started
	bool has_feature_time;
	uint64_t feature_first_us;		// the first FEATURE record

	CVerifyArray<SSealFact> seals;	// every seal with a good signature, in order
	uint32_t bad_blocks;			// sealed blocks that did not inflate or held a malformed record
	uint32_t packed_sealed;			// compressed blocks of type BT_SEALED: against the format, and not unpacked
	uint64_t packed_sealed_us;		// the first one
	uint64_t dropped, dropped_us;	// records that the recorder counted as lost, and the time of the first seal that says so
	uint64_t group_bytes;			// while Seal runs: about what the group of that seal took in the recorder's memory
};

class CRuleOut
{
public:
	explicit CRuleOut(IVerifyOut& out) : m_out(out), m_failed(false) { m_lines.NoBudget(); }
	// rule: "X12"; text: printf format; it is cut to 191 bytes and non-ASCII bytes become '?'.
	void Add(const char* rule, int result, uint64_t t_us, const char* format, ...);
	void AddV(const char* rule, int result, uint64_t t_us, const char* format, va_list args);
	// The lines so far, for the report.
	uint32_t Count() const { return m_lines.Count(); }
	const SVerifyLine& At(uint32_t i) const { return m_lines[i]; }
	bool Failed() const { return m_failed; }

private:
	IVerifyOut& m_out;
	CVerifyArray<SVerifyLine> m_lines;
	bool m_failed;
};

class IRule
{
public:
	virtual ~IRule() {}
	// Bit (1 << block type) for each block type whose records the rule wants. Types are below 64 (E.4).
	virtual uint64_t Streams() const { return 0; }
	virtual void Seal(const STakeFacts&, const SSealPayload&) {}
	// One record of a sealed block; t_us is the record's time, body the bytes after the framing.
	virtual void Record(const STakeFacts&, const SBlockHeader&, uint64_t, uint8_t, const uint8_t*, size_t) {}
	// False: cancelled (only rules that read other files look).
	virtual bool Finish(const STakeFacts& facts, CRuleOut& out) = 0;
};

struct SRuleEntry { const char* id; IRule* (*make)(); };
const SRuleEntry* RuleTable(size_t& count);

IRule* MakeRuleX01();
IRule* MakeRuleX02();
IRule* MakeRuleX03();
IRule* MakeRuleX04();
IRule* MakeRuleX05();
IRule* MakeRuleX06();
IRule* MakeRuleX07();
IRule* MakeRuleX08();
IRule* MakeRuleX09();
IRule* MakeRuleX10();
IRule* MakeRuleX11();
IRule* MakeRuleX12();
IRule* MakeRuleX14();
IRule* MakeRuleX16();
IRule* MakeRuleX17();
IRule* MakeRuleX18();

// ---------------------------------------------------------------------------------------------
// Helpers of the rules
// ---------------------------------------------------------------------------------------------

// Bytes in malloc memory that only grow (the strings of a dictionary). No exception, no std:: container.
class CRuleBytes
{
public:
	CRuleBytes() : m_p(0), m_size(0), m_cap(0), m_run(0) {}
	~CRuleBytes()
	{
		free(m_p);
		VerifyRelease(m_cap, m_run);
	}
	CRuleBytes(const CRuleBytes&) = delete;
	CRuleBytes& operator=(const CRuleBytes&) = delete;

	// False: over 'limit' bytes in all or no memory; nothing was added.
	bool Add(const void* p, uint32_t n, uint32_t limit)
	{
		if (n > limit || m_size > limit - n)
			return false;
		if (m_size + n > m_cap) {
			uint32_t cap = m_cap ? m_cap : 4096;
			while (cap < m_size + n)
				cap = cap > limit / 2 ? limit : cap * 2;
			VerifyRelease(m_cap, m_run);
			if (!VerifyCharge(cap, m_run)) {
				VerifyCharge(m_cap, m_run);
				return false;
			}
			void* q = realloc(m_p, cap);
			if (!q) {
				VerifyRelease(cap, m_run);
				VerifyCharge(m_cap, m_run);
				return false;
			}
			m_p = static_cast<char*>(q);
			m_cap = cap;
		}
		memcpy(m_p + m_size, p, n);
		m_size += n;
		return true;
	}
	uint32_t Size() const { return m_size; }
	const char* At(uint32_t at) const { return m_p + at; }

private:
	char* m_p;
	uint32_t m_size, m_cap;
	uint32_t m_run;
};

// The dictionary of a take (E.7), as far as a rule needs it: the strings of the kinds in 'kinds' (bit 1 << kind). Ids
// rise by one over the take (E.6); an entry that breaks the row is ignored and counted, as the reader does (E.12).
//
// It keeps 16 MiB of strings at most, and what the budget has room for. From the first string on that finds no room it takes no more:
// Refused() tells such an id from one that the file does not name, and Told() says it in the report.
class CRuleDict
{
public:
	explicit CRuleDict(uint32_t kinds) : m_kinds(kinds), m_last(0), m_refused(0) {}

	// A record of a DICT block.
	void Record(uint8_t type, const uint8_t* body, size_t n)
	{
		if (type != DICT_ENTRY)
			return;
		SDictEntry e;
		if (!Decode(body, n, e) || e.id != m_last + 1)
			return;
		m_last = e.id;
		if (m_refused || e.kind >= 32 || !(m_kinds & (1u << e.kind)) || !DictNameOk(e.kind, e.s, e.n))
			return;
		const SEntry s = { e.id, m_bytes.Size(), e.n, e.kind };
		if (!m_bytes.Add(e.s, e.n, 16u << 20) || !m_entries.Push(s, kMaxDictId))
			m_refused = e.id;
	}
	// The id may belong to a string that found no room.
	bool Refused(uint32_t id) const { return m_refused && id >= m_refused && id <= m_last; }
	void Told(const char* rule, CRuleOut& out) const
	{
		if (m_refused)
			out.Add(rule, VR_UNKNOWN, 0, "more names than this program keeps; records with the others were not looked at");
	}

	// The string of 'id' if it has this kind: pointer and length, no terminator. NULL: unknown id, other kind.
	const char* Find(uint32_t id, uint8_t kind, uint32_t& n) const
	{
		uint32_t lo = 0, hi = m_entries.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (m_entries[mid].id < id)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (lo == m_entries.Count() || m_entries[lo].id != id || m_entries[lo].kind != kind) {
			n = 0;
			return 0;
		}
		n = m_entries[lo].n;
		return m_bytes.At(m_entries[lo].at);
	}

	// The same as a text with a terminator, cut to fit; "?" for an id that resolves to nothing.
	void Text(uint32_t id, uint8_t kind, char* out, size_t cap) const
	{
		if (!cap)
			return;
		uint32_t n = 0;
		const char* s = Find(id, kind, n);
		if (!s) {
			s = "?";
			n = 1;
		}
		const size_t k = n < cap - 1 ? n : cap - 1;
		memcpy(out, s, k);
		out[k] = 0;
	}

private:
	struct SEntry { uint32_t id, at, n; uint8_t kind; };
	uint32_t m_kinds, m_last, m_refused;	// the first string without room, 0: none
	CVerifyArray<SEntry> m_entries;
	CRuleBytes m_bytes;
};

// The file classes whose content the ledger hashes (F.3).
inline bool RuleHashed(uint8_t cls)
{
	return (cls >= FC_CONFIG && cls <= FC_CFORM) || cls == FC_MODEL || cls == FC_SAVE || cls == FC_CONSOLE;
}

// The HEAD payload of the take, read again from the file: VerifyFile keeps only what the report needs, and a rule
// that wants another tag (X1: tag 10, X11: tag 4) reads it here. HEAD is the first block (E.2). False: no HEAD.
inline bool RuleReadHead(const STakeFacts& f, uint8_t* buf, size_t cap, size_t& n)
{
	n = 0;
	CVerifyFile in;
	CBlockScanner scanner;
	SPrologue p;
	SBlockRef b;
	if (!in.Open(f.path) || !scanner.Open(in, p) || scanner.Next(b) != SCAN_BLOCK || b.h.type != BT_HEAD
		|| b.h.stored > cap || !scanner.Stored(b, buf, cap))
		return false;
	n = b.h.stored;
	return true;
}

// Case-insensitive equality of two ASCII strings of given lengths.
inline bool RuleSameName(const char* a, size_t an, const char* b, size_t bn)
{
	if (an != bn)
		return false;
	for (size_t i = 0; i < an; ++i) {
		char x = a[i], y = b[i];
		if (x >= 'A' && x <= 'Z')
			x = char(x - 'A' + 'a');
		if (y >= 'A' && y <= 'Z')
			y = char(y - 'A' + 'a');
		if (x != y)
			return false;
	}
	return true;
}

// The order of two names without regard to case, for lists that are searched by halving; 0 where RuleSameName is true. Names come
// from the file, so a hash table would not do: they could be chosen to collide.
inline int RuleCompareNames(const char* a, size_t an, const char* b, size_t bn)
{
	const auto low = [](char c) { return (unsigned char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); };
	for (size_t i = 0; i < an && i < bn; ++i) {
		const unsigned char x = low(a[i]), y = low(b[i]);
		if (x != y)
			return x < y ? -1 : 1;
	}
	return an < bn ? -1 : an > bn ? 1 : 0;
}

// The physics variables of a take from its CVAR and CVARSNAP records (X5, X6). The rule hands over every record of DICT
// and EVT blocks, then asks for the values at rising times.
//
// ph_timefactor is a command of debug builds only (console_commands.cpp): a snapshot of the variables that does not name
// it comes from a game in which nothing but a write into memory changes it from 1.
//
// Behind the first change that finds no room, or whose name or value has none in the dictionary, both are not known any more, and
// Lost() is true.
class CRulePhysicsVariables
{
public:
	CRulePhysicsVariables() : m_dict((1u << DK_COMMAND) | (1u << DK_TEXT)), m_at(0), m_frequency(0), m_factor(0), m_full(false), m_lost_us(~0ull), m_lost(false) {}

	void Record(uint8_t stream, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (stream == BT_DICT) {
			m_dict.Record(type, body, n);
		} else if (type == EVT_CVAR) {
			SEvtCvar c;
			if (Decode(body, n, c))
				Value(t, c.name, c.status);
		} else if (type == EVT_CVARSNAP) {
			SEvtCvarSnapView v;
			SCvarItem it;
			if (!Decode(body, n, v))
				return;
			bool factor = false;
			for (uint32_t i = 0; i < v.count && Item(v, i, it); ++i)
				factor = Value(t, it.name, it.status) || factor;
			if (!factor)
				Push(t, true, 1);
		}
	}
	// The values at t. True: one of them changed since the last call.
	bool Pass(uint64_t t)
	{
		bool changed = false;
		for (; m_at < m_changes.Count() && m_changes[m_at].t_us <= t; ++m_at) {
			double& v = m_changes[m_at].factor ? m_factor : m_frequency;
			changed = changed || v != m_changes[m_at].value;
			v = m_changes[m_at].value;
		}
		if (t >= m_lost_us) {
			m_lost = true;
			m_frequency = m_factor = 0;
		}
		return changed;
	}
	bool Lost() const { return m_lost; }
	double Frequency() const { return m_frequency; }	// 0: not known
	double Factor() const { return m_factor; }			// 0: not known
	bool Full() const { return m_full; }
	void Told(const char* rule, CRuleOut& out) const { m_dict.Told(rule, out); }

private:
	struct SChange { uint64_t t_us; bool factor; double value; };

	void Lose(uint64_t t)
	{
		if (t < m_lost_us)
			m_lost_us = t;
	}

	void Push(uint64_t t, bool factor, double value)
	{
		const SChange c = { t, factor, value };
		if (!m_changes.Push(c, 1u << 16)) {
			m_full = true;
			Lose(t);
		}
	}
	// Which of the two a name id is. Every item of a snapshot asks this, so it is looked up once per id.
	enum EName : uint8_t { NAME_NEW, NAME_OTHER, NAME_FREQUENCY, NAME_FACTOR };
	EName Name(uint32_t id)
	{
		if (id < m_names.Count() && m_names[id] != NAME_NEW)
			return m_names[id];
		uint32_t n = 0;
		const char* s = m_dict.Find(id, DK_COMMAND, n);
		if (!s)
			return NAME_OTHER;
		const EName name = RuleSameName(s, n, "ph_timefactor", 13) ? NAME_FACTOR : RuleSameName(s, n, "ph_frequency", 12) ? NAME_FREQUENCY : NAME_OTHER;
		while (m_names.Count() <= id && m_names.Push(NAME_NEW, kMaxDictId + 1)) {}
		if (id < m_names.Count())
			m_names[id] = name;
		return name;
	}

	// True: it was ph_timefactor.
	bool Value(uint64_t t, uint32_t name, uint32_t status)
	{
		const EName which = Name(name);
		if (which == NAME_OTHER) {
			if (m_dict.Refused(name))
				Lose(t);
			return false;
		}
		const bool factor = which == NAME_FACTOR;
		if (m_dict.Refused(status)) {
			Lose(t);
			return factor;
		}
		uint32_t k = 0;
		char text[64];
		const char* v = m_dict.Find(status, DK_TEXT, k);
		int64_t micro = 0;
		double value = 0;		// not known from here on
		if (v && k < sizeof(text)) {
			memcpy(text, v, k);
			text[k] = 0;
			// CCC_Float cuts the zeros behind the point and leaves the point: "1.".
			if (k && text[k - 1] == '.')
				text[k - 1] = 0;
			if (PolicyMicro(text, micro) && micro > 0)
				value = double(micro) * 1e-6;
		}
		Push(t, factor, value);
		return factor;
	}

	CRuleDict m_dict;
	CVerifyArray<EName> m_names;		// by id
	CVerifyArray<SChange> m_changes;
	uint32_t m_at;
	double m_frequency, m_factor;
	bool m_full;
	uint64_t m_lost_us;		// the time of the first change that is not known
	bool m_lost;
};

// A value with one decimal as text, "4.1", cut to +-1e9: a hostile take may hold any float.
inline void RuleTenths(double v, char* out, size_t cap)
{
	const char* const sign = v < 0 ? "-" : "";
	v = v < 0 ? -v : v;
	const uint64_t n = v < 1e9 ? uint64_t(v * 10 + 0.5) : uint64_t(10000000000ull);
	snprintf(out, cap, "%s%llu.%u", n ? sign : "", (unsigned long long)(n / 10), unsigned(n % 10));
}

inline double RuleAbs(double v) { return v < 0 ? -v : v; }

// The TAS tools that the take names.
inline uint64_t RuleTools(const STakeFacts& f) { return f.features & ~uint64_t(kRuleNoTool); }

// Demo time as text: "00:41:07.2" with tenths, "00:02:10" without; the hours grow past 99. Never below 0.
void FormatDemoTime(uint64_t us, bool tenths, char* out, size_t cap);
// A length of time in seconds with one decimal: "0.6".
void FormatSeconds(uint64_t us, char* out, size_t cap);
// The report text of F.8 for a take that was read to the end. NULL: no memory. The caller frees it with free().
char* BuildReport(const STakeFacts& facts, const CRuleOut& lines);
// The report for a file that could not be read (return value 1 of VerifyFile).
const char* UnreadableReport(uint32_t state);

}	// namespace srmd
