// X18: the sealed part of a demo (block type 0x33, format/SrmSealed.h) is there and has the form in which the recorder
// writes it. Nothing is decrypted, so the rule needs no key and says nothing about the content.
//
// What the recorder of schema 2 and later writes (rec/SrmEncSealed.cpp), all of it a matter of numbers, times and sizes:
//
// - OPEN once, as the first record of the stream;
// - bundles that are numbered from 0 on, each a TWIN and its pieces;
// - one bundle for every multiple of 5 s of the take, of a size that follows from its number of 5 s alone. It is written by
//   the first cycle of the writer that closes a group after that time, behind all groups of the cycle. A cycle that comes
//   late may close a group for every epoch, for every snapshot and whenever one is full, but by time only its last one. So a
//   bundle is missing when two groups that were closed by time stand behind the due one without it;
// - in front of a snapshot and of the end a flush: some bundles of 256 KiB, as many as the time asks for, and one of 4 KiB. It is
//   shorter when its group has no room for more; the TWIN of its last bundle names the number;
// - so a closed take ends with a flush.
//
// Whatever finds no room is counted in the SEAL of its group. What is missing beside such a count is told as that and is
// no finding.

#include "SrmRule.h"
#include "../../../xr_3da/srm_demo/crypto/SrmCertificate.h"
#include "../../../xr_3da/srm_demo/format/SrmSealed.h"

namespace srmd {

namespace {

enum { kSchemaWithSealed = 2, kMaxBundles = 1u << 18 };
// The recorder closes a group after one second and at most one of its cycles; a busy PC takes some more.
const uint64_t kGroupUs = 1000000, kGroupLateUs = 1500000;
// Half of the memory at which the recorder closes a group before its second is over (kGroupSoft, rec/SrmWriter.cpp). What a
// group took there is known from the file only roughly.
const uint64_t kGroupFull = 2 << 20;

struct SGroup { uint64_t t_us, lost; uint32_t epoch; bool full; };		// lost: records, from the start of the file to the end of this group
struct SBundle
{
	uint64_t t_us;
	uint32_t number, group, flush;
	uint32_t size, pieces;
	bool last, broken;			// the last piece was there; a piece is missing
	bool Whole() const { return last && !broken; }
};
// Something that may be found many times: told once, with the number and the first time.
struct STold
{
	uint32_t n;
	uint64_t t_us;
	void Add(uint64_t t)
	{
		if (!n++)
			t_us = t;
	}
};

class CRuleX18 : public IRule
{
public:
	CRuleX18() : m_begun(false), m_good_open(false), m_behind(false), m_full(false), m_lost(0), m_bytes(0), m_open(), m_odd(), m_unknown() {}

	uint64_t Streams() const override { return uint64_t(1) << BT_SEALED; }

	void Record(const STakeFacts&, const SBlockHeader&, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (!m_begun) {
			m_begun = true;
			m_good_open = type == SEALED_OPEN && Decode(body, n, m_open);
			return;
		}
		m_behind = true;
		if (!m_good_open || m_open.version != kSealedVersion || m_open.status)
			return;
		SSealedTwin twin;
		SSealedPart part;
		if (type == SEALED_TWIN && Decode(body, n, twin)) {
			SBundle b = SBundle();
			b.t_us = t;
			b.number = twin.bundle;
			b.group = m_groups.Count();
			b.flush = twin.flush;
			if (!m_bundles.Push(b, kMaxBundles))
				m_full = true;
		} else if (type == SEALED_PART && Decode(body, n, part)) {
			if (m_full)
				return;
			const uint32_t count = m_bundles.Count();
			if (!count || m_bundles[count - 1].number != part.bundle || m_bundles[count - 1].last) {
				m_odd.Add(t);
				return;
			}
			SBundle& b = m_bundles[count - 1];
			if (part.piece != b.pieces || part.n > kSealedMaxStored - b.size) {
				b.broken = true;
				return;
			}
			++b.pieces;
			b.size += part.n;
			b.last = (part.flags & SPF_LAST) != 0;
			m_bytes += part.n;
		} else if (type > SEALED_PART) {
			m_unknown.Add(t);
		} else {
			m_odd.Add(t);		// a second OPEN, or a record that cannot be read
		}
	}

	void Seal(const STakeFacts& f, const SSealPayload& s) override
	{
		m_lost += s.dropped;
		const SGroup g = { s.t_us, m_lost, s.epoch, f.group_bytes >= kGroupFull };
		if (!m_groups.Push(g))
			m_full = true;
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		if (!f.head_read) {
			out.Add("X18", VR_UNKNOWN, 0, "no readable HEAD; whether the recorder writes a sealed part is not known");
			return true;
		}
		// Every release has a recorder that writes the sealed part, whatever the HEAD says about the schema.
		if (f.schema < kSchemaWithSealed && f.st.head_signature) {
			char schema[24] = "no schema";
			if (f.schema)
				sprintf_s(schema, "schema %u", f.schema);
			out.Add("X18", VR_FINDING, 0, "%s, but %s: a release always writes a sealed part", schema,
				f.cert == CERT_SIGNED ? "the certificate of a release" : "a certificate or a signature like that of a release, which is not proven");
			return true;
		}
		if (!f.schema) {
			out.Add("X18", VR_UNKNOWN, 0, "the HEAD names no schema; whether the recorder writes a sealed part is not known");
			return true;
		}
		if (f.schema < kSchemaWithSealed) {
			out.Add("X18", VR_PASS, 0, "schema %u: a recorder of that schema need not write a sealed part", f.schema);
			return true;
		}
		if (!m_groups.Count()) {
			out.Add("X18", VR_UNKNOWN, 0, "no seal; the sealed part was not looked at");
			return true;
		}
		if (f.packed_sealed) {
			char at[32];
			FormatDemoTime(f.packed_sealed_us, true, at, sizeof(at));
			out.Add("X18", VR_FINDING, f.packed_sealed_us, "sealed part: %u compressed blocks, which the recorder does not write, first at %s", f.packed_sealed, at);
		}
		if (!m_begun) {
			// OPEN is the first record of a take. When it finds no room, there is no stream.
			if (m_groups[0].lost)
				out.Add("X18", VR_UNKNOWN, 0, "sealed part missing; the recorder counted %llu lost records in the first group",
					(unsigned long long)m_groups[0].lost);
			else
				out.Add("X18", VR_FINDING, 0, "sealed part missing: a recorder of schema %u always writes one", f.schema);
			return true;
		}
		if (!m_good_open) {
			out.Add("X18", VR_FINDING, 0, "sealed part incomplete: it does not begin with its first record");
			return true;
		}
		if (m_open.version != kSealedVersion) {
			out.Add("X18", VR_UNKNOWN, 0, "sealed part of version %u; this program knows version %u", unsigned(m_open.version), unsigned(kSealedVersion));
			return true;
		}
		if (m_open.status) {
			out.Add("X18", m_behind ? VR_FINDING : VR_LISTED, 0, "the recorder could not begin the sealed part (step %u)%s", unsigned(m_open.status),
				m_behind ? ", and there are records behind that" : "; it is empty");
			return true;
		}
		if (m_full) {
			out.Add("X18", VR_UNKNOWN, 0, "too many groups or bundles; the sealed part was not looked at");
			return true;
		}
		if (m_bundles.Count() && m_bundles[m_bundles.Count() - 1].group >= m_groups.Count()) {
			out.Add("X18", VR_UNKNOWN, 0, "a seal could not be read a second time; the sealed part was not looked at");
			return true;
		}
		Bundles(f, out);
		return true;
	}

private:
	uint64_t Lost(uint32_t first, uint32_t last) const { return m_groups[last].lost - (first ? m_groups[first - 1].lost : 0); }

	// The recorder closed this group because its second was over, and not for an epoch, its size or the end. Never the last one:
	// a file without END may end where the process was failing.
	bool ByTime(uint32_t g) const
	{
		if (!g || m_groups[g].full || g + 1 >= m_groups.Count() || m_groups[g].epoch != m_groups[g + 1].epoch)
			return false;
		const uint64_t span = m_groups[g].t_us - m_groups[g - 1].t_us;
		return span >= kGroupUs && span <= kGroupLateUs;
	}

	// The times at which a bundle is due and none stands; 'counted' are those beside a count of lost records.
	void Missing(STold& missing, STold& counted) const
	{
		uint64_t due = kSealedBeatUs;
		uint32_t b = 0, since = 0;
		bool owed = false;
		int whole_seconds = 0;
		for (uint32_t g = 0; g < m_groups.Count(); ++g) {
			for (; b < m_bundles.Count() && m_bundles[b].group <= g; ++b) {
				if (m_bundles[b].t_us < due)
					continue;
				due = (m_bundles[b].t_us / kSealedBeatUs + 1) * kSealedBeatUs;
				owed = false;
			}
			if (owed && ByTime(g) && ++whole_seconds == 2) {
				const uint64_t t = m_groups[since].t_us;
				(Lost(since + 1, g) ? counted : missing).Add(t);
				due = (t / kSealedBeatUs + 1) * kSealedBeatUs;
				owed = false;
			}
			if (!owed && m_groups[g].t_us >= due) {
				owed = true;
				since = g;
				whole_seconds = 0;
			}
		}
	}

	void Bundles(const STakeFacts& f, CRuleOut& out)
	{
		STold order = STold(), gaps = STold(), lost = STold(), torn = STold(), sizes = STold(), flushes = STold(), untold = STold();
		int64_t last = -1;
		uint32_t last_group = 0;
		uint64_t beat = 0;
		bool flush = false, ended = false;	// inside a flush; the bundle before was the last one of a flush
		bool judge = true;					// the flush is whole so far
		uint32_t full = 0;
		uint64_t flush_t = 0;
		bool doubt = false;					// at doubt_t a bundle behind a gap was taken for the one that is due; it may be the first of a flush
		uint64_t doubt_t = 0;
		for (uint32_t i = 0; i < m_bundles.Count(); ++i) {
			const SBundle& b = m_bundles[i];
			bool gap = false;
			if (int64_t(b.number) <= last) {
				order.Add(b.t_us);
				gap = true;
			} else {
				if (int64_t(b.number) > last + 1) {
					gap = true;
					(Lost(last_group, b.group) >= uint64_t(b.number - last - 1) ? lost : gaps).Add(b.t_us);
				}
				last = b.number;
				last_group = b.group;
			}
			const bool whole = b.Whole();
			if (!whole)
				(!b.broken && Lost(b.group, b.group) ? lost : torn).Add(b.t_us);

			// A flush is written at one moment. One that has no last bundle:
			const uint64_t k = b.t_us / kSealedBeatUs;
			if (flush && (k > beat || b.t_us != flush_t)) {
				if (judge && !gap)
					flushes.Add(flush_t);
				flush = false;
			}
			ended = false;
			if (k > beat) {
				beat = k;
				// Behind a gap it may be a part of the flush whose first bundle is the one that is due.
				if (!whole || (b.size == SealedBeatSize(k) && !(gap && b.flush))) {
					doubt = gap;
					doubt_t = b.t_us;
					continue;
				}
				if (!gap) {
					sizes.Add(b.t_us);
					continue;
				}
			}
			if (!flush) {
				flush = true;
				flush_t = b.t_us;
				full = 0;
				judge = !doubt || doubt_t != flush_t;
			}
			judge = judge && whole && !gap;
			if (!whole || b.size == kSealedFull) {
				++full;
			} else if (b.size == kSealedSmall) {
				const uint32_t have = full + 1, due = SealedFlushBundles(beat) + 1;
				if (judge && (have > due || (b.flush && b.flush != have)))
					flushes.Add(b.t_us);
				else if (judge && have < due && !b.flush)
					untold.Add(b.t_us);
				flush = false;
				ended = true;
			} else {
				sizes.Add(b.t_us);
				judge = false;
			}
		}
		if (flush && judge)
			(Lost(last_group, last_group) ? lost : flushes).Add(flush_t);

		const bool closed = f.st.state == ST_CLOSED;
		const uint32_t end = m_groups.Count() - 1;
		STold missing = STold(), missing_counted = STold();
		Missing(missing, missing_counted);

		int findings = f.packed_sealed != 0;
		const auto told = [&](int result, const STold& what, const char* text) {
			if (!what.n)
				return;
			char at[32];
			FormatDemoTime(what.t_us, true, at, sizeof(at));
			out.Add("X18", result, what.t_us, "sealed part incomplete: %u %s, first at %s", what.n, text, at);
			findings += result == VR_FINDING;
		};
		told(VR_FINDING, m_odd, "records that the recorder does not write");
		told(VR_FINDING, order, "bundles whose number does not rise");
		told(VR_FINDING, gaps, "gaps in the numbers of the bundles");
		told(VR_FINDING, torn, "bundles without all their pieces");
		told(VR_FINDING, sizes, "bundles of another size than their time gives");
		told(VR_FINDING, flushes, "snapshots or ends without all their bundles");
		told(VR_FINDING, missing, "bundles that are due every 5 s are not there");
		if (closed && !(ended && m_bundles[m_bundles.Count() - 1].group == end)) {
			const uint64_t n = Lost(end, end);
			if (n)
				out.Add("X18", VR_UNKNOWN, m_groups[end].t_us, "sealed part incomplete: no last bundle; the recorder counted %llu lost records there", (unsigned long long)n);
			else
				out.Add("X18", VR_FINDING, m_groups[end].t_us, "sealed part incomplete: the take is closed, and the last bundle is missing");
			findings += !n;
		}
		told(VR_UNKNOWN, lost, "places without a bundle or a piece, where the recorder counted lost records");
		told(VR_UNKNOWN, missing_counted, "bundles that are due every 5 s are not there, where the recorder counted lost records");
		told(VR_UNKNOWN, untold, "snapshots or ends with fewer bundles than usual, and the file does not name their number");
		if (m_unknown.n)
			out.Add("X18", VR_LISTED, m_unknown.t_us, "%u records of an unknown type in the sealed part", m_unknown.n);
		if (!findings)
			out.Add("X18", VR_PASS, 0, "sealed part: %u bundles, %llu bytes, in the form that the recorder writes", m_bundles.Count(), (unsigned long long)m_bytes);
	}

	bool m_begun, m_good_open, m_behind, m_full;
	uint64_t m_lost, m_bytes;
	SSealedOpen m_open;
	STold m_odd, m_unknown;
	CVerifyArray<SGroup> m_groups;
	CVerifyArray<SBundle> m_bundles;
};

}	// namespace

IRule* MakeRuleX18() { return new (std::nothrow) CRuleX18; }

}	// namespace srmd
