// X9 (F.6): every save that was loaded was written earlier in this take, or in an earlier take of the same process
// run. The recorder hashes the bytes the game wrote (SAVE_WRITTEN, an OPEN record with the flag "written by the
// game" and its HASH) and the bytes of a save file that the game opened (SAVE_LOAD, OPEN of class save, HASH). A
// loaded hash that no recorded write made is a save from outside the recording: listed, because a run may begin on a
// prepared save, and a segmented run shows up here (T9).
//
// The earlier takes of the process are the files in the links folder (C.7.11, as for X12) with the same process id
// and a lower ordinal whose structure is not altered; only their sealed blocks are read. A load without a hash (no
// open reference, no HASH, or status unreadable) proves nothing: unknown.
//
// The status "changed since open" says that the file was not as the game had registered it. Its hash counts for a load, unless the game
// wrote a save of that name between the OPEN and the HASH (as for X10): then the hash is that of the newer save, and the load has none. For
// a file that the game wrote such a hash never counts, because it is not that of the bytes the game wrote.
//
// The recorder writes SAVE_LOAD with open reference 0: the save hook (17) runs after the game opened the file and does
// not know the ledger's reference. Such a load is linked to the last LEDGER OPEN of class 11 at or before it whose file
// name ends in \<save>.sav (case folded). The opens are sorted once by that name and time, so a take of many loads
// and opens costs a sort and a binary search per load, not loads times opens.
//
// A take of a build whose xrGame does not call the save hook has no SAVE_LOAD, but a load leaves other traces: a KERNEL
// start of anything but a new game (its parameters begin with the save and need not say "/load"), a QUICKLOAD, an OPEN of a
// save that the game did not write. A take that has one and no SAVE_LOAD does not name what it loaded: unknown, never "no save was loaded".
// The load dialog opens saves too, to read their headers. So an open is no trace when the take shows that the hook is
// there and lost no record: MENU comes from xrGame as well (hook 16, built with hook 17), and the dialog is a page of the menu.
//
// The references and the written hashes are sorted too (CSaves), so a load does not walk the writes and references
// of the take and of the earlier takes. A list that finds no room is never replaced by a walk: what is missing then makes the
// loads unknown that the rest does not explain.

#include <io.h>

#include "SrmRule.h"

namespace srmd {

namespace {

enum { kMaxRefs = 1u << 20, kMaxLoads = 1u << 16, kMaxWritten = 1u << 16, kMaxLines = 6, kMaxFiles = 256, kMaxLooked = 4096 };

// open: the place of its first open in the list of opens, from 1; 0: none. changed: 'hash' is one with the status "changed since open", and
// has_hash is false.
struct SRef { uint32_t ref, open; bool written, has_hash, changed; SSha256 hash; };
struct SLoad { uint64_t t_us; uint32_t save; uint32_t ref; };
struct SSaveOpen { uint64_t t_us; uint32_t ref; uint32_t file; uint64_t changed_us; };	// changed_us: the time of a HASH "changed since open"
struct SWrite { uint64_t t_us; uint32_t ref; };
// An open of a save by its file name without folder and ".sav"; 'at' keeps the file order for opens of one time.
struct SNameKey { const char* s; uint32_t n; uint64_t t_us; uint32_t ref; uint32_t at; };

// The ledger and the save records of one take: what X9 needs of this file and of the earlier ones.
//
// The references are found through runs of sorted indices whose sizes are the bits of their count (a new reference is
// a run of one; two runs of one size are merged, as a binary counter carries), so the entry of a reference costs
// log n moves on average and a search log^2 n, whatever order a crafted take gives its references. After the last
// record Prepare() sorts the hashes of the written saves once: a load then costs a binary search, not a loop over
// all writes and references (review close-2026-12-15-r2 R2-A3). If there is no room for one of these lists, Full() is true, and that
// no write of a hash is found says nothing.
class CSaves
{
public:
	CSaves() : m_full(false), m_saved_full(false) {}

	void Record(uint8_t stream, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (stream == BT_LEDGER) {
			if (type == LEDGER_OPEN) {
				SLedgerOpen o;
				if (Decode(body, n, o) && (o.cls == FC_SAVE || (o.flags & OPF_WRITTEN))) {
					SRef* r = Ref(o.ref, true);
					if (r)
						r->written = r->written || (o.flags & OPF_WRITTEN) != 0;
					if (o.cls == FC_SAVE && !(o.flags & OPF_WRITTEN)) {
						const SSaveOpen x = { t, o.ref, o.file, 0 };
						if (!m_opens.Push(x, kMaxLoads))
							m_full = true;
						else if (r && !r->open)
							r->open = m_opens.Count();
					} else if (o.cls == FC_SAVE) {
						const SSaveOpen x = { t, o.ref, o.file, 0 };
						if (!m_saved.Push(x, kMaxWritten))
							m_saved_full = true;
					}
				}
			} else if (type == LEDGER_HASH) {
				SLedgerHash hh;
				if (Decode(body, n, hh) && hh.status != HASH_UNREADABLE && hh.status != HASH_STILL_HELD) {
					SRef* r = Ref(hh.ref, false);
					if (r && hh.status != HASH_CHANGED) {
						r->has_hash = true;
						r->hash = hh.hash;
					} else if (r && r->open && !r->has_hash) {
						r->changed = true;
						r->hash = hh.hash;
						m_opens[r->open - 1].changed_us = t;
					}
				}
			}
		} else if (stream == BT_EVT) {
			if (type == EVT_SAVE_LOAD) {
				SEvtSaveLoad l;
				if (Decode(body, n, l)) {
					const SLoad x = { t, l.save, l.open_ref };
					if (!m_loads.Push(x, kMaxLoads))
						m_full = true;
				}
			} else if (type == EVT_SAVE_WRITTEN) {
				SEvtSaveWritten w;
				if (Decode(body, n, w) && w.open_ref) {
					const SWrite x = { t, w.open_ref };
					if (!m_writes.Push(x, kMaxWritten))
						m_full = true;
					SRef* r = Ref(w.open_ref, true);
					if (r)
						r->written = true;
				}
			}
		}
	}

	// After the last record: the written hashes, sorted. Wrote and Written want it.
	void Prepare()
	{
		for (uint32_t i = 0; i < m_writes.Count(); ++i) {
			const SRef* r = Hash(m_writes[i].ref);
			const SWritten x = { r ? r->hash : SSha256(), m_writes[i].t_us };
			if (r && !m_by_hash.Push(x, kMaxWritten)) {
				m_full = true;
				break;
			}
		}
		// A file written by the game without a SAVE_WRITTEN record of its own (the record was dropped).
		for (uint32_t i = 0; i < m_refs.Count(); ++i) {
			const SWritten x = { m_refs[i].hash, 0 };
			if (m_refs[i].written && m_refs[i].has_hash && !m_any.Push(x, kMaxRefs)) {
				m_full = true;
				break;
			}
		}
		if (m_by_hash.Count() > 1)
			HeapSort(&m_by_hash[0], m_by_hash.Count(), Before);
		if (m_any.Count() > 1)
			HeapSort(&m_any[0], m_any.Count(), Before);
	}

	// The hash of an open reference, or NULL.
	const SRef* Hash(uint32_t ref) const
	{
		const uint32_t i = Find(ref);
		return i != kNone && m_refs[i].has_hash ? &m_refs[i] : 0;
	}

	// The hash "changed since open" of a save that the game read and did not write, and in 'open' that open. NULL: none.
	const SRef* Changed(uint32_t ref, const SSaveOpen*& open) const
	{
		const uint32_t i = Find(ref);
		if (i == kNone || !m_refs[i].changed || m_refs[i].has_hash || m_refs[i].written)
			return 0;
		open = &m_opens[m_refs[i].open - 1];
		return &m_refs[i];
	}

	// True: a save with this hash was written up to 't'.
	bool Wrote(const SSha256& h, uint64_t t) const
	{
		// The writes of one hash are sorted by time: the first is the earliest.
		const uint32_t i = LowerBound(m_by_hash, h);
		return i < m_by_hash.Count() && memcmp(m_by_hash[i].hash.b, h.b, 32) == 0 && m_by_hash[i].t_us <= t;
	}

	// Adds the hashes of all saves that were written. False: no room.
	bool Written(CVerifyArray<SSha256>& to) const
	{
		for (uint32_t i = 0; i < m_by_hash.Count(); ++i)
			if (!to.Push(m_by_hash[i].hash))
				return false;
		for (uint32_t i = 0; i < m_any.Count(); ++i)
			if (!to.Push(m_any[i].hash))
				return false;
		return true;
	}

	const CVerifyArray<SLoad>& Loads() const { return m_loads; }
	const CVerifyArray<SSaveOpen>& Opens() const { return m_opens; }
	const CVerifyArray<SSaveOpen>& Saved() const { return m_saved; }
	bool Full() const { return m_full; }
	bool SavedFull() const { return m_saved_full; }

private:
	struct SWritten { SSha256 hash; uint64_t t_us; };
	enum : uint32_t { kNone = 0xFFFFFFFFu };

	// The entry of an open reference; 'make': a new one when there is none. Only saves and files the game wrote are
	// followed, so the list stays short.
	SRef* Ref(uint32_t ref, bool make)
	{
		if (!ref)
			return 0;
		const uint32_t i = Find(ref);
		if (i != kNone)
			return &m_refs[i];
		if (!make)
			return 0;
		// First its place in the order: a reference that cannot be found again is not taken.
		SRef r = {};
		r.ref = ref;
		if (m_full || !Room()) {
			m_full = true;
			return 0;
		}
		if (!m_refs.Push(r, kMaxRefs)) {
			m_by_ref.Truncate(m_by_ref.Count() - 1);
			m_full = true;
			return 0;
		}
		Index(m_refs.Count() - 1);
		return &m_refs[m_refs.Count() - 1];
	}

	// The index in m_refs of a reference, or kNone. References are unique in m_refs.
	uint32_t Find(uint32_t ref) const
	{
		const uint32_t n = m_by_ref.Count();
		uint32_t size = 1;
		while (size <= n / 2)
			size <<= 1;
		for (uint32_t at = 0; size; size >>= 1) {
			if (!(n & size))
				continue;
			uint32_t lo = at, hi = at + size;
			while (lo < hi) {
				const uint32_t mid = lo + (hi - lo) / 2;
				if (m_refs[m_by_ref[mid]].ref < ref)
					lo = mid + 1;
				else
					hi = mid;
			}
			if (lo < at + size && m_refs[m_by_ref[lo]].ref == ref)
				return m_by_ref[lo];
			at += size;
		}
		return kNone;
	}

	// Memory for one more run and the merges it leads to. m_by_ref grows by an entry, which Index fills.
	bool Room()
	{
		for (uint32_t size = 1; m_by_ref.Count() & size; size <<= 1)
			while (m_merge.Count() < size)
				if (!m_merge.Push(0, kMaxRefs))
					return false;
		return m_by_ref.Push(0, kMaxRefs);
	}

	// Entry i of m_refs, the newest, as a run of one, and merges the runs it completes.
	void Index(uint32_t i)
	{
		const uint32_t before = m_by_ref.Count() - 1, end = before + 1;
		m_by_ref[before] = i;
		for (uint32_t size = 1; before & size; size <<= 1) {
			// The run [end - 2 size, end - size) and the new one behind it, both 'size' long.
			const uint32_t a = end - 2 * size;
			memcpy(&m_merge[0], &m_by_ref[a], size * sizeof(uint32_t));
			uint32_t l = 0, r = a + size, out = a;
			while (l < size && r < end)
				m_by_ref[out++] = m_refs[m_merge[l]].ref < m_refs[m_by_ref[r]].ref ? m_merge[l++] : m_by_ref[r++];
			while (l < size)
				m_by_ref[out++] = m_merge[l++];
		}
	}

	static bool Before(const SWritten& a, const SWritten& b)
	{
		const int c = memcmp(a.hash.b, b.hash.b, 32);
		return c ? c < 0 : a.t_us < b.t_us;
	}

	// The first entry whose hash is not below h.
	static uint32_t LowerBound(const CVerifyArray<SWritten>& v, const SSha256& h)
	{
		uint32_t lo = 0, hi = v.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (memcmp(v[mid].hash.b, h.b, 32) < 0)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo;
	}

	CVerifyArray<SRef> m_refs;
	CVerifyArray<uint32_t> m_by_ref;	// indices into m_refs: runs sorted by reference, see above
	CVerifyArray<uint32_t> m_merge;		// the left run of a merge
	CVerifyArray<SLoad> m_loads;
	CVerifyArray<SSaveOpen> m_opens;
	CVerifyArray<SSaveOpen> m_saved;	// the opens "written by the game" of saves
	CVerifyArray<SWrite> m_writes;
	CVerifyArray<SWritten> m_by_hash;	// the writes whose reference has a hash, by hash and time
	CVerifyArray<SWritten> m_any;		// the hashes of written references
	bool m_full;						// something found no room; no reference is added any more
	bool m_saved_full;					// m_saved had no room
};

// Reads the sealed LEDGER and EVT blocks of an earlier take.
class CEarlier : public CLimitedOut
{
public:
	CEarlier(CSaves& saves, ISrmByteSource& in, volatile long* cancel) : CLimitedOut((uint64_t(1) << BT_LEDGER) | (uint64_t(1) << BT_EVT), cancel), m_saves(saves), m_buf(0), m_cap(0), m_failed(false)
	{
		SPrologue p;
		m_open = m_scanner.Open(in, p);
	}
	~CEarlier() { free(m_buf); }
	CEarlier(const CEarlier&) = delete;
	CEarlier& operator=(const CEarlier&) = delete;
	bool Failed() const { return m_failed || NoMemory(); }

protected:
	void Read(const SBlockRef& b) override
	{
		if (!m_open || (b.h.type != BT_LEDGER && b.h.type != BT_EVT) || b.h.raw > kMaxStreamRaw)
			return;
		if (b.h.raw + 1 > m_cap) {
			free(m_buf);
			m_buf = static_cast<uint8_t*>(malloc(size_t(b.h.raw) + 1));
			m_cap = m_buf ? b.h.raw + 1 : 0;
			m_failed = m_failed || !m_buf;
		}
		if (!m_buf || !m_scanner.Payload(b, m_z, m_buf, m_cap))
			return;
		CRecordReader r;
		r.Begin(m_buf, b.h.raw, b.h.t_us);
		uint64_t t = 0;
		uint8_t type = 0;
		const uint8_t* body = 0;
		size_t n = 0;
		for (uint32_t left = b.h.records; left && r.Next(t, type, body, n); --left)
			m_saves.Record(b.h.type, t, type, body, n);
	}

private:
	CSaves& m_saves;
	CBlockScanner m_scanner;
	CInflater m_z;
	uint8_t* m_buf;
	uint32_t m_cap;
	bool m_failed;
	bool m_open;
};

class CRuleX09 : public IRule
{
public:
	CRuleX09() : m_dict((1u << DK_SAVE) | (1u << DK_FILE) | (1u << DK_TEXT)), m_started(), m_opened(),
		m_hooks(false), m_lost(false), m_earlier_files(0), m_earlier_cut(0), m_earlier_unread(0), m_earlier_more(false), m_saved_lost(false), m_full(false) {}
	CRuleX09(const CRuleX09&) = delete;
	CRuleX09& operator=(const CRuleX09&) = delete;

	uint64_t Streams() const override
	{
		return (uint64_t(1) << BT_DICT) | (uint64_t(1) << BT_EVT) | (uint64_t(1) << BT_LEDGER);
	}

	void Record(const STakeFacts&, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (h.type == BT_DICT) {
			m_dict.Record(type, body, n);
			return;
		}
		m_mine.Record(h.type, t, type, body, n);
		if (h.type == BT_LEDGER) {
			SLedgerOpen o;
			if (type == LEDGER_OPEN && Decode(body, n, o) && o.cls == FC_SAVE && !(o.flags & OPF_WRITTEN))
				m_opened.Add(t);
			return;
		}
		SEvtKernel k;
		if (type == EVT_QUICKLOAD || (type == EVT_KERNEL && Decode(body, n, k) && k.kind == KERNEL_START && StartsSave(k.a)))
			m_started.Add(t);
		m_hooks = m_hooks || type == EVT_MENU;
		m_lost = m_lost || type == EVT_GAP || (h.flags & BF_GAP);
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		m_dict.Told("X9", out);
		const CVerifyArray<SLoad>& loads = m_mine.Loads();
		STraces traces = m_started;
		if (!m_hooks || m_lost)
			traces.Add(m_opened);
		if (!loads.Count() && traces.count) {
			char at[32];
			FormatDemoTime(traces.first_us, true, at, sizeof(at));
			out.Add("X9", VR_UNKNOWN, traces.first_us, "traces of a load that no record names, first at %s (starts with a save: %u, saves read: %u)",
				at, m_started.count, m_opened.count);
			return true;
		}
		if (!loads.Count() && (m_full || m_mine.Full())) {
			out.Add("X9", VR_UNKNOWN, 0, "too many ledger records; some were not followed; whether a save was loaded is not known");
			return true;
		}
		if (!loads.Count() && !f.seals.Count()) {
			out.Add("X9", VR_UNKNOWN, 0, "no seal; whether a save was loaded is not known");
			return true;
		}
		if (!loads.Count() && f.bad_blocks) {
			out.Add("X9", VR_UNKNOWN, 0, "%u blocks cannot be read; whether a save was loaded is not known", f.bad_blocks);
			return true;
		}
		if (!loads.Count() && f.st.stopped) {
			char at[32];
			FormatDemoTime(f.st.last_seal_us, true, at, sizeof(at));
			out.Add("X9", VR_PASS, 0, "no save was loaded up to %s; not read behind that", at);
			return true;
		}
		if (!loads.Count()) {
			out.Add("X9", VR_PASS, 0, f.st.state == ST_CLOSED ? "no save was loaded in the take" : "no save was loaded up to the last seal");
			return true;
		}
		m_mine.Prepare();
		m_full = m_full || m_mine.Full();
		BuildKeys();
		const bool opens_full = m_full;		// not those of an earlier take
		bool read_earlier = false;
		uint32_t here = 0, earlier = 0, outside = 0, unknown = 0, unjudged = 0;
		volatile long* cancel = f.options ? f.options->cancel : 0;
		for (uint32_t i = 0; i < loads.Count(); ++i) {
			if (cancel && *cancel)
				return false;
			const SLoad& l = loads[i];
			char name[64], at[32];
			m_dict.Text(l.save, DK_SAVE, name, sizeof(name));
			FormatDemoTime(l.t_us, true, at, sizeof(at));
			// An open that found no room may be a later one of the same name.
			const uint32_t ref = l.ref || opens_full ? l.ref : Link(l);
			const SRef* r = m_mine.Hash(ref);
			if (!r && !opens_full)
				r = Changed(ref);
			if (!r && opens_full) {
				++unjudged;
				continue;
			}
			if (!r) {
				if (++unknown <= kMaxLines)
					out.Add("X9", VR_UNKNOWN, l.t_us, "save %s loaded at %s without a hash", name, at);
				continue;
			}
			if (m_mine.Wrote(r->hash, l.t_us)) {
				++here;
				continue;
			}
			if (!read_earlier) {
				read_earlier = true;
				if (!ReadEarlier(f))
					return false;
			}
			if (Before(r->hash)) {
				++earlier;
				continue;
			}
			if (m_full) {
				++unjudged;
				continue;
			}
			if (++outside <= kMaxLines)
				out.Add("X9", VR_LISTED, l.t_us, "save from outside the recording: %s at %s", name, at);
		}
		if (outside > kMaxLines)
			out.Add("X9", VR_LISTED, 0, "%u more saves from outside the recording", outside - kMaxLines);
		if (outside && m_earlier_cut)
			out.Add("X9", VR_UNKNOWN, 0, "%u earlier takes of the process are longer than this program reads; a save may be from there", m_earlier_cut);
		if (outside && m_earlier_unread)
			out.Add("X9", VR_UNKNOWN, 0, "there was no memory to read %u earlier takes of the process; a save may be from there", m_earlier_unread);
		if (outside && m_earlier_more)
			out.Add("X9", VR_UNKNOWN, 0, "the links folder holds more than this program reads; a save may be from another take there");
		if (unknown > kMaxLines)
			out.Add("X9", VR_UNKNOWN, 0, "%u more saves loaded without a hash", unknown - kMaxLines);
		if (m_full)
			out.Add("X9", VR_UNKNOWN, 0, "too many ledger records; some were not followed, and %u loaded saves are not judged for that", unjudged);
		if (!outside && !unknown && !unjudged)
			out.Add("X9", VR_PASS, 0, "%u loaded saves: %u written in this take, %u in %u earlier takes of the process",
				loads.Count(), here, earlier, m_earlier_files);
		return true;
	}

private:
	// What a load leaves besides SAVE_LOAD.
	struct STraces
	{
		uint32_t count;
		uint64_t first_us;

		void Add(uint64_t t) { Add(STraces{ 1, t }); }
		void Add(const STraces& x)
		{
			if (x.count && (!count || x.first_us < first_us))
				first_us = x.first_us;
			count += x.count;
		}
	};

	// A start for every record, so the text is looked at once per id.
	bool StartsSave(uint32_t text)
	{
		if (text < m_starts.Count() && m_starts[text])
			return m_starts[text] == 2;
		while (m_starts.Count() <= text && m_starts.Push(0, kMaxDictId + 1)) {}
		if (text >= m_starts.Count() && text <= kMaxDictId) {
			m_full = true;
			return false;
		}
		const bool save = NamesSave(text);
		if (text < m_starts.Count())
			m_starts[text] = save ? 2 : 1;
		return save;
	}
	// The server parameters of a start, "<save>/single/alife", "<save>/single/alife/load" or "all/single/alife/new".
	bool NamesSave(uint32_t text) const
	{
		uint32_t n = 0;
		const char* s = m_dict.Find(text, DK_TEXT, n);
		for (uint32_t i = 0; s && i + 4 <= n; ++i)
			if (RuleSameName(s + i, 4, "/new", 4))
				return false;
		return s != 0;
	}

	// The open reference of a load that has none: the last OPEN of a save at or before it with its name (of opens at
	// one time the last in the file). 0: none.
	uint32_t Link(const SLoad& l)
	{
		uint32_t save_n = 0;
		const char* save = m_dict.Find(l.save, DK_SAVE, save_n);
		if (!save || !save_n)
			return 0;
		// The first key past (save, l.t_us); the one before it, if of the same name, is the answer.
		const SNameKey probe = { save, save_n, l.t_us, 0, 0xFFFFFFFFu };
		uint32_t lo = 0, hi = m_keys.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (CompareKeys(m_keys[mid], probe) <= 0)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (!lo)
			return 0;
		const SNameKey& k = m_keys[lo - 1];
		return CompareNames(k.s, k.n, save, save_n) == 0 ? k.ref : 0;
	}

	// The hash of a save that was not as the game had registered it. NULL: none, or the game wrote a save of that name after the OPEN
	// and not after the HASH, or whether it did is not known.
	const SRef* Changed(uint32_t ref) const
	{
		const SSaveOpen* o = 0;
		const SRef* r = m_mine.Changed(ref, o);
		if (!r || m_saved_lost)
			return 0;
		SNameKey probe;
		if (!SaveKey(*o, 0xFFFFFFFFu, probe))
			return 0;
		// The first write of that name behind the OPEN.
		uint32_t lo = 0, hi = m_saved.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (CompareKeys(m_saved[mid], probe) <= 0)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo < m_saved.Count() && CompareNames(m_saved[lo].s, m_saved[lo].n, probe.s, probe.n) == 0 && m_saved[lo].t_us <= o->changed_us ? 0 : r;
	}
	// The name of the file without its folder and ".sav". False: the dictionary does not have it.
	bool SaveKey(const SSaveOpen& o, uint32_t at, SNameKey& k) const
	{
		uint32_t n = 0;
		const char* s = m_dict.Find(o.file, DK_FILE, n);
		if (!s)
			return false;
		uint32_t base = n;
		while (base && s[base - 1] != '\\' && s[base - 1] != '/')
			--base;
		if (n - base > 4 && RuleSameName(s + n - 4, 4, ".sav", 4))
			n -= 4;
		k = { s + base, n - base, o.t_us, o.ref, at };
		return true;
	}

	void BuildKeys()
	{
		const CVerifyArray<SSaveOpen>& saved = m_mine.Saved();
		m_saved_lost = m_mine.SavedFull();
		for (uint32_t i = 0; i < saved.Count() && !m_saved_lost; ++i) {
			SNameKey k;
			m_saved_lost = SaveKey(saved[i], i, k) ? !m_saved.Push(k, kMaxWritten) : m_dict.Refused(saved[i].file);
		}
		if (m_saved.Count() > 1)
			HeapSort(&m_saved[0], m_saved.Count(), [](const SNameKey& a, const SNameKey& b) { return CompareKeys(a, b) < 0; });
		const CVerifyArray<SSaveOpen>& opens = m_mine.Opens();
		for (uint32_t i = 0; i < opens.Count(); ++i) {
			const SSaveOpen& o = opens[i];
			uint32_t n = 0;
			const char* s = m_dict.Find(o.file, DK_FILE, n);
			if (!s)
				continue;
			// The name must end in \<save>.sav: a folder before it and a name of at least one letter.
			uint32_t base = n;
			while (base && s[base - 1] != '\\' && s[base - 1] != '/')
				--base;
			if (!base || n - base < 5 || Low(s[n - 4]) != '.' || Low(s[n - 3]) != 's' || Low(s[n - 2]) != 'a'
				|| Low(s[n - 1]) != 'v')
				continue;
			const SNameKey k = { s + base, n - base - 4, o.t_us, o.ref, i };
			if (!m_keys.Push(k, kMaxLoads)) {
				m_full = true;
				break;
			}
		}
		if (m_keys.Count() > 1)
			HeapSort(&m_keys[0], m_keys.Count(), [](const SNameKey& a, const SNameKey& b) { return CompareKeys(a, b) < 0; });
	}

	static char Low(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c == '/' ? '\\' : c; }

	static int CompareNames(const char* a, uint32_t an, const char* b, uint32_t bn)
	{
		const uint32_t n = an < bn ? an : bn;
		for (uint32_t i = 0; i < n; ++i) {
			const unsigned char x = (unsigned char)Low(a[i]), y = (unsigned char)Low(b[i]);
			if (x != y)
				return x < y ? -1 : 1;
		}
		return an < bn ? -1 : an > bn ? 1 : 0;
	}

	static int CompareKeys(const SNameKey& a, const SNameKey& b)
	{
		const int c = CompareNames(a.s, a.n, b.s, b.n);
		if (c)
			return c;
		if (a.t_us != b.t_us)
			return a.t_us < b.t_us ? -1 : 1;
		return a.at < b.at ? -1 : a.at > b.at ? 1 : 0;
	}

	// The earlier takes of this process in the links folder. False: cancelled.
	bool ReadEarlier(const STakeFacts& f)
	{
		wchar_t dir[300];
		const wchar_t* given = f.options->links_dir;
		if (given && *given) {
			if (wcslen(given) >= 260)
				return true;
			wcscpy_s(dir, given);
		} else {
			if (wcslen(f.path) >= 260)
				return true;
			wcscpy_s(dir, f.path);
			wchar_t* slash = 0;
			for (wchar_t* p = dir; *p; ++p)
				if (*p == L'\\' || *p == L'/')
					slash = p;
			if (slash)
				*slash = 0;
			else
				wcscpy_s(dir, L".");
		}
		size_t len = wcslen(dir);
		if (len && (dir[len - 1] == L'\\' || dir[len - 1] == L'/'))
			dir[--len] = 0;
		wchar_t pattern[320];
		swprintf_s(pattern, L"%s\\*.srdm*", dir);
		_wfinddata64_t fd;
		const intptr_t h = _wfindfirst64(pattern, &fd);
		if (h == -1)
			return true;
		bool ok = true;
		uint32_t looked = 0;
		do {
			if (++looked > kMaxLooked) {
				m_earlier_more = true;
				break;
			}
			if (fd.attrib & _A_SUBDIR)
				continue;
			wchar_t path[600];
			if (swprintf_s(path, L"%s\\%s", dir, fd.name) < 0)
				continue;
			CVerifyFile in;
			uint8_t raw[kPrologueSize];
			SPrologue p;
			if (!in.Open(path) || !in.ReadAt(0, raw, sizeof(raw)) || !DecodePrologue(raw, p))
				continue;
			if (memcmp(p.process_id, f.st.prologue.process_id, 16) != 0 || p.ordinal >= f.st.prologue.ordinal)
				continue;
			if (m_earlier_files >= kMaxFiles) {
				m_earlier_more = true;
				break;
			}
			// A snapshot and its original hold the same take: both are read, which does no harm. An altered file
			// counts for nothing.
			CSaves saves;
			CEarlier reader(saves, in, f.options->cancel);
			SStructure st;
			const uint32_t state = CheckStructure(in, st, &reader, f.options->cancel);
			if (state == ST_CANCELLED || reader.Cancelled()) {
				ok = false;
				break;
			}
			if (reader.Failed()) {
				++m_earlier_unread;
				continue;
			}
			if (state > ST_NOT_CLOSED)
				continue;
			// One list of what all of them wrote, so that a load does not walk the takes.
			saves.Prepare();
			const bool all = saves.Written(m_before);
			m_full = m_full || !all || saves.Full();
			++m_earlier_files;
			m_earlier_cut += st.stopped;
		} while (_wfindnext64(h, &fd) == 0);
		_findclose(h);
		if (m_before.Count() > 1)
			HeapSort(&m_before[0], m_before.Count(), [](const SSha256& a, const SSha256& b) { return memcmp(a.b, b.b, 32) < 0; });
		return ok;
	}
	bool Before(const SSha256& h) const
	{
		uint32_t lo = 0, hi = m_before.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (memcmp(m_before[mid].b, h.b, 32) < 0)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo < m_before.Count() && memcmp(m_before[lo].b, h.b, 32) == 0;
	}

	CRuleDict m_dict;
	CSaves m_mine;
	STraces m_started, m_opened;	// starts and quick loads; saves that the game read
	bool m_hooks, m_lost;			// the take has a record of xrGame's hooks; it lost records
	CVerifyArray<uint8_t> m_starts;	// of a text id: 0 not looked at, 1 no save, 2 the start of a save
	uint32_t m_earlier_files, m_earlier_cut;	// read, and of these longer than the limit
	uint32_t m_earlier_unread;		// for lack of memory
	bool m_earlier_more;			// the folder holds more of them, or more files, than are looked at
	CVerifyArray<SSha256> m_before;	// the hashes of all saves of the earlier takes, sorted
	CVerifyArray<SNameKey> m_keys;	// the opens of saves by name and time
	CVerifyArray<SNameKey> m_saved;	// the saves that the game wrote, in the same order
	bool m_saved_lost;				// not all of them are there
	bool m_full;					// some list, also one of an earlier take, had no room for something
};

}	// namespace

IRule* MakeRuleX09() { return new (std::nothrow) CRuleX09; }

}	// namespace srmd
