// X12 (F.6, D.6): the takes of one process run form one line. Each take names the take before it in HEAD tag 5 (its
// id and its chain head after END, or a zero chain when it ended without END), END names the next take when it
// started in the same frame, and the prologues carry the process id and the ordinal. Two files with one take id are a
// snapshot (END reason 7) and the take it was copied from, or copies: they have to agree at every seal both hold.
//
// The other takes are looked for in the links folder (the file's own folder when none is given). A take that is not
// there is "unknown", never a finding: a single file sent to a moderator has no neighbours.

#include <io.h>
#include <stdarg.h>
#include <wchar.h>

#include "SrmRule.h"

namespace srmd {

namespace {

const uint32_t kMaxLookedAt = 4096;		// directory entries
const uint32_t kMaxChecked = 256;		// files of the same process that get the structure check
const uint32_t kMaxChains = 1u << 22;	// seal chain heads of all checked files together

struct SLink
{
	char name[64];					// bare file name, ASCII
	SPrologue p;
	bool stopped;					// it is longer than this program reads
	bool checked;					// the structure check ran (same process, or the file named as the take before)
	uint32_t state;
	uint8_t end_reason;
	SSha256 final_chain;
	bool has_prev;
	SHeadPrev prev;
	bool has_clock;
	uint64_t qpc;
	uint8_t next_take[16];
	uint32_t chain_first, chain_count;	// into CRuleX12::m_chains
};

bool Same16(const uint8_t* a, const uint8_t* b) { return memcmp(a, b, 16) == 0; }
bool SameHash(const SSha256& a, const SSha256& b) { return memcmp(a.b, b.b, 32) == 0; }
bool Zero(const void* p, size_t n)
{
	const uint8_t* b = static_cast<const uint8_t*>(p);
	for (size_t i = 0; i < n; ++i)
		if (b[i])
			return false;
	return true;
}

void AsciiName(const wchar_t* w, char (&out)[64])
{
	size_t i = 0;
	for (; w[i] && i + 1 < sizeof(out); ++i)
		out[i] = (w[i] >= 32 && w[i] < 127) ? char(w[i]) : '?';
	out[i] = 0;
}

bool EndsWith(const wchar_t* s, const wchar_t* tail)
{
	const size_t n = wcslen(s), m = wcslen(tail);
	return n >= m && _wcsicmp(s + n - m, tail) == 0;
}

// Reads what X12 needs of one other file: HEAD tags 5 and 6, the chain head after every seal with a good signature, END.
class CLinkReader : public IStructureOut
{
public:
	CLinkReader(SLink& link, CVerifyArray<SSha256>& chains, ISrmByteSource& in)
		: m_link(link), m_chains(chains), m_open(false), m_full(false), m_enough(false)
	{
		SPrologue p;
		m_open = m_scanner.Open(in, p);
	}
	CLinkReader(const CLinkReader&) = delete;
	CLinkReader& operator=(const CLinkReader&) = delete;

	bool Full() const { return m_full; }
	bool Enough() override { return m_enough; }

	void Block(const SBlockRef& b, bool sealed) override
	{
		if (!m_open)
			return;
		if (b.h.type == BT_HEAD && b.h.stored <= kMaxHead) {
			CHeadReader r;
			const uint8_t* at = 0;
			size_t n = 0;
			if (m_scanner.Stored(b, m_buf, sizeof(m_buf)) && r.Open(m_buf, b.h.stored)) {
				if (r.Find(HT_PREV, at, n) && Decode(at, n, m_link.prev))
					m_link.has_prev = true;
				SHeadClock clock;
				if (r.Find(HT_CLOCK, at, n) && Decode(at, n, clock)) {
					m_link.has_clock = true;
					m_link.qpc = clock.qpc;
				}
			}
		} else if (sealed && b.h.type == BT_SEAL) {
			if (m_link.chain_count >= g_verify_seals)
				m_enough = true;
			else if (m_chains.Push(b.chain_after, kMaxChains))
				++m_link.chain_count;
			else
				m_full = true;
		} else if (sealed && b.h.type == BT_END) {
			SEndPayload e;
			if (m_scanner.Stored(b, m_buf, sizeof(m_buf)) && Decode(m_buf, b.h.stored, e))
				memcpy(m_link.next_take, e.next_take, 16);
		}
	}

private:
	SLink& m_link;
	CVerifyArray<SSha256>& m_chains;
	CBlockScanner m_scanner;
	uint8_t m_buf[kMaxHead];
	bool m_open, m_full, m_enough;
};

class CRuleX12 : public IRule
{
public:
	CRuleX12() : m_findings(0), m_unknown(0), m_agree(0), m_more(false) { m_links.NoBudget(); }

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		const SPrologue& me = f.st.prologue;
		uint32_t looked = 0;
		const int listed = List(f, looked);
		if (listed < 0)
			return false;
		if (listed == 0) {
			out.Add("X12", VR_UNKNOWN, 0, "the links folder cannot be read");
			return true;
		}

		Backward(f, out);
		Forward(f, out);
		SameTake(f, out);

		// Another file of this process with the same ordinal is a second take where only one can be.
		for (uint32_t i = 0; i < m_links.Count(); ++i) {
			const SLink& l = m_links[i];
			if (Same16(l.p.process_id, me.process_id) && l.p.ordinal == me.ordinal && !Same16(l.p.take_id, me.take_id))
				Finding(out, "%s is take %u of this process too, with another take id", l.name, l.p.ordinal);
		}

		if (m_more) {
			out.Add("X12", VR_UNKNOWN, 0, "the links folder holds more than this program reads; some files of it were not compared");
			++m_unknown;
		}
		if (!m_findings && !m_unknown) {
			if (m_agree)
				out.Add("X12", VR_PASS, 0, "links agree with %u other files of its process", m_agree);
			else
				out.Add("X12", VR_PASS, 0, "take %u of its process; no other file of it in the links folder", me.ordinal);
		}
		return true;
	}

private:
	void Finding(CRuleOut& out, const char* format, ...)
	{
		va_list args;
		va_start(args, format);
		out.AddV("X12", VR_FINDING, 0, format, args);
		va_end(args);
		++m_findings;
	}

	// The file of the take with this id, preferring one that is not a snapshot; NULL: none.
	const SLink* Find(const uint8_t* take_id) const
	{
		const SLink* best = 0;
		for (uint32_t i = 0; i < m_links.Count(); ++i) {
			const SLink& l = m_links[i];
			if (!Same16(l.p.take_id, take_id))
				continue;
			if (!best || (best->end_reason == 7 && l.end_reason != 7))
				best = &l;
		}
		return best;
	}

	void Backward(const STakeFacts& f, CRuleOut& out)
	{
		const SPrologue& me = f.st.prologue;
		if (!f.head_read) {
			out.Add("X12", VR_UNKNOWN, 0, "no readable HEAD; which take it names before it is not known");
			++m_unknown;
			return;
		}
		const bool named = f.has_prev && !Zero(f.prev.take_id, 16);
		if (me.ordinal == 0) {
			if (named)
				Finding(out, "the first take of its process names a take before it");
			return;
		}
		if (!named) {
			Finding(out, "take %u of its process names no take before it", me.ordinal);
			return;
		}
		const SLink* l = Find(f.prev.take_id);
		if (!l) {
			out.Add("X12", VR_UNKNOWN, 0, "the take before (ordinal %u) is not among the files in the links folder",
				me.ordinal - 1);
			++m_unknown;
			return;
		}
		if (!Same16(l->p.process_id, me.process_id)) {
			Finding(out, "the take before, %s, belongs to another process", l->name);
			return;
		}
		if (!l->checked) {
			out.Add("X12", VR_UNKNOWN, 0, "the take before, %s, was not read", l->name);
			++m_unknown;
			return;
		}
		if (l->p.ordinal + 1 != me.ordinal)
			Finding(out, "the take before, %s, has ordinal %u, not %u", l->name, l->p.ordinal, me.ordinal - 1);
		if (l->stopped) {
			out.Add("X12", VR_UNKNOWN, 0, "the take before, %s, is longer than this program reads", l->name);
			++m_unknown;
		} else if (l->state == ST_CLOSED && l->end_reason != 7) {
			if (Zero(f.prev.chain.b, 32))
				Finding(out, "names the take before, %s, as ended without END, but it is closed", l->name);
			else if (!SameHash(f.prev.chain, l->final_chain))
				Finding(out, "the take before, %s, ends with another chain head than this take names", l->name);
			else
				++m_agree;
		} else if (l->state == ST_NOT_CLOSED && Zero(f.prev.chain.b, 32)) {
			++m_agree;
		} else if (l->state == ST_ALTERED) {
			Finding(out, "the take before, %s, is altered", l->name);
		} else {
			out.Add("X12", VR_UNKNOWN, 0, "the links folder holds the take before, %s, only in part", l->name);
			++m_unknown;
		}
		if (f.has_clock && l->has_clock && l->qpc >= f.clock.qpc)
			Finding(out, "the take before, %s, starts later than this take", l->name);
	}

	void Forward(const STakeFacts& f, CRuleOut& out)
	{
		const SPrologue& me = f.st.prologue;
		for (uint32_t i = 0; i < m_links.Count(); ++i) {
			const SLink& l = m_links[i];
			if (!l.checked || !l.has_prev || !Same16(l.prev.take_id, me.take_id) || Same16(l.p.take_id, me.take_id))
				continue;
			if (!Same16(l.p.process_id, me.process_id)) {
				Finding(out, "%s of another process names this take before it", l.name);
				continue;
			}
			bool ok = true;
			if (l.p.ordinal != me.ordinal + 1) {
				Finding(out, "%s follows this take with ordinal %u, not %u", l.name, l.p.ordinal, me.ordinal + 1);
				ok = false;
			}
			if (f.st.state == ST_CLOSED && f.has_end && f.end.reason != 7 && !SameHash(l.prev.chain, f.st.final_chain)) {
				Finding(out, "%s names this take before it, with another chain head", l.name);
				ok = false;
			}
			if (f.has_clock && l.has_clock && l.qpc <= f.clock.qpc) {
				Finding(out, "%s follows this take but starts earlier", l.name);
				ok = false;
			}
			if (ok)
				++m_agree;
		}
		// END names the next take when it started in the same frame: that file must name this take back.
		if (f.has_end && !Zero(f.end.next_take, 16)) {
			const SLink* n = Find(f.end.next_take);
			if (n && n->checked && (!n->has_prev || !Same16(n->prev.take_id, me.take_id)))
				Finding(out, "END names %s as the next take, but it does not name this take before it", n->name);
		}
	}

	void SameTake(const STakeFacts& f, CRuleOut& out)
	{
		const SPrologue& me = f.st.prologue;
		const bool me_snapshot = f.has_end && f.end.reason == 7;
		for (uint32_t i = 0; i < m_links.Count(); ++i) {
			const SLink& l = m_links[i];
			if (!l.checked || !Same16(l.p.take_id, me.take_id))
				continue;
			const uint32_t common = l.chain_count < f.seals.Count() ? l.chain_count : f.seals.Count();
			uint32_t k = 0;
			while (k < common && SameHash(m_chains[l.chain_first + k], f.seals[k].chain_after))
				++k;
			if (k < common) {
				out.Add("X12", VR_FINDING, f.seals[k].t_us, "%s has the same take id and differs at seal %u", l.name, k);
				++m_findings;
				continue;
			}
			if (!Same16(l.p.process_id, me.process_id) || l.p.ordinal != me.ordinal) {
				// No seal differs (one of the two has none yet): only the prologue does.
				out.Add("X12", VR_FINDING, 0, "%s has the same take id, but another process or ordinal", l.name);
				++m_findings;
				continue;
			}
			const bool l_snapshot = l.state == ST_CLOSED && l.end_reason == 7;
			if (me_snapshot && !l_snapshot && f.seals.Count() <= l.chain_count)
				out.Add("X12", VR_LISTED, 0, "snapshot of a running take; prefix of %s", l.name);
			else if (l_snapshot && !me_snapshot && l.chain_count <= f.seals.Count())
				out.Add("X12", VR_LISTED, 0, "%s is a snapshot of this take, up to seal %u", l.name,
					l.chain_count ? l.chain_count - 1 : 0);
			else
				++m_agree;
		}
	}

	// Reads the prologue of every take file in the links folder and checks those that X12 compares. 1: done, 0: the
	// folder cannot be read, -1: cancelled.
	int List(const STakeFacts& f, uint32_t& looked)
	{
		wchar_t dir[300];
		const wchar_t* given = f.options->links_dir;
		if (given && *given) {
			if (wcslen(given) >= 260)
				return 0;
			wcscpy_s(dir, given);
		} else {
			if (wcslen(f.path) >= 260)
				return 0;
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

		wchar_t me_full[300];
		if (!_wfullpath(me_full, f.path, 300))
			me_full[0] = 0;

		wchar_t pattern[320];
		swprintf_s(pattern, L"%s\\*.srdm*", dir);
		_wfinddata64_t fd;
		const intptr_t h = _wfindfirst64(pattern, &fd);
		if (h == -1)
			return _waccess(dir, 0) == 0 ? 1 : 0;	// a folder without takes has no match; a missing one cannot be read
		uint32_t checked = 0;
		int result = 1;
		do {
			if (++looked > kMaxLookedAt) {
				m_more = true;
				break;
			}
			if ((fd.attrib & _A_SUBDIR) || !(EndsWith(fd.name, L".srdm") || EndsWith(fd.name, L".srdm.part")))
				continue;
			wchar_t path[600], full[300];
			if (swprintf_s(path, L"%s\\%s", dir, fd.name) < 0)
				continue;
			if (me_full[0] && _wfullpath(full, path, 300) && _wcsicmp(full, me_full) == 0)
				continue;		// the file itself
			CVerifyFile in;
			uint8_t raw[kPrologueSize];
			SLink l = {};
			if (!in.Open(path) || !in.ReadAt(0, raw, sizeof(raw)) || !DecodePrologue(raw, l.p))
				continue;
			AsciiName(fd.name, l.name);
			const bool wanted = Same16(l.p.process_id, f.st.prologue.process_id)
				|| Same16(l.p.take_id, f.st.prologue.take_id) || (f.has_prev && Same16(l.p.take_id, f.prev.take_id));
			if (wanted && checked < kMaxChecked) {
				++checked;
				l.chain_first = m_chains.Count();
				CLinkReader reader(l, m_chains, in);
				SStructure st;
				const uint32_t state = CheckStructure(in, st, &reader, f.options->cancel);
				if (state == ST_CANCELLED) {
					result = -1;
					break;
				}
				l.checked = state <= ST_ALTERED && !reader.Full();
				l.state = state;
				l.stopped = st.stopped;
				m_more = m_more || reader.Full();
				l.end_reason = st.end_reason;
				l.final_chain = st.final_chain;
			} else if (wanted) {
				m_more = true;
			}
			if (!m_links.Push(l, kMaxLookedAt)) {
				m_more = true;
				break;
			}
		} while (_wfindnext64(h, &fd) == 0);
		_findclose(h);
		return result;
	}

	CVerifyArray<SLink> m_links;
	CVerifyArray<SSha256> m_chains;
	uint32_t m_findings, m_unknown, m_agree;
	bool m_more;					// some files were not looked at
};

}	// namespace

IRule* MakeRuleX12() { return new (std::nothrow) CRuleX12; }

}	// namespace srmd
