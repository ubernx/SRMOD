// The report text of the verifier. The wording is fixed by the spec (F.8): the first three lines say what the
// structure check, the signatures and the TAS facts show, then the rule results by kind, then one closing line. The
// report states facts; it has no word that judges a run (R4), and srm_verify_test looks for the banned ones.

#include <stdarg.h>
#include <stdio.h>

#include "SrmRule.h"
#include "../../../xr_3da/srm_demo/crypto/SrmCertificate.h"

namespace srmd {

namespace {

class CText
{
public:
	CText() : m_p(0), m_n(0), m_cap(0), m_failed(false) {}
	~CText() { free(m_p); }
	CText(const CText&) = delete;
	CText& operator=(const CText&) = delete;

	void Add(const char* format, ...)
	{
		char line[512];
		va_list args;
		va_start(args, format);
		const int n = vsnprintf(line, sizeof(line), format, args);
		va_end(args);
		if (n < 0) {
			m_failed = true;
			return;
		}
		Put(line, strlen(line));
	}
	void Put(const char* s, size_t n)
	{
		if (m_failed)
			return;
		if (m_n + n + 1 > m_cap) {
			size_t cap = m_cap ? m_cap : 1024;
			while (cap < m_n + n + 1)
				cap *= 2;
			char* p = static_cast<char*>(realloc(m_p, cap));
			if (!p) {
				m_failed = true;
				return;
			}
			m_p = p;
			m_cap = cap;
		}
		memcpy(m_p + m_n, s, n);
		m_n += n;
		m_p[m_n] = 0;
	}
	// The text for the caller; NULL after a failure.
	char* Take()
	{
		if (m_failed || !m_p)
			return 0;
		char* p = m_p;
		m_p = 0;
		return p;
	}

private:
	char* m_p;
	size_t m_n, m_cap;
	bool m_failed;
};

const char* const kFeatureNames[] = {
	"replayer", "lockstep", "strafebot", "editor session", "synthetic input", "prediction", "savestate", "other tool"
};

const char* const kLabel[] = { "", "Unknown", "Findings", "Listed" };

void FileLine(const STakeFacts& f, CText& t)
{
	char at[32], before[32];
	switch (f.st.state) {
	case ST_CLOSED:
		t.Add("File        consistent, closed\n");
		break;
	case ST_NOT_CLOSED:
		if (f.st.stopped) {
			FormatDemoTime(f.st.last_seal_us, true, at, sizeof(at));
			t.Add("File        consistent up to %s; not read behind that\n", at);
			break;
		}
		FormatDemoTime(f.st.last_seal_us + f.st.tail_us, true, at, sizeof(at));
		if (f.st.seals) {
			FormatSeconds(f.st.tail_us, before, sizeof(before));
			t.Add("File        not closed: ends at %s, last seal %s s earlier\n", at, before);
		} else {
			t.Add("File        not closed: ends at %s, no seal\n", at);
		}
		break;
	default:
		t.Add("File        altered at block %u (offset %llu)\n", f.st.altered_seq, (unsigned long long)f.st.altered_offset);
		break;
	}
}

void SignatureLine(const STakeFacts& f, CText& t)
{
	if (!f.head_read) {
		t.Add("Signatures  unknown: the file has no readable HEAD\n");
		return;
	}
	if (f.st.head_signature == 0) {
		t.Add("Signatures  developer build: anyone can rebuild this file\n");
		return;
	}
	if (f.st.head_signature != 1) {
		t.Add("Signatures  invalid\n");
		return;
	}
	const SPolicyRelease* r = f.policy->FindRelease(f.st.release_key);
	if (r && r->revoked) {
		t.Add("Signatures  release key revoked\n");
		return;
	}
	if (f.cert != CERT_SIGNED) {
		t.Add("Signatures  the certificate %s\n", CertificateFault(f.cert));
		return;
	}
	const char* name = r ? r->name : f.build_id[0] ? f.build_id : "unnamed";
	char shown[64];	// printable ASCII only
	size_t i = 0;
	for (; name[i] && i + 1 < sizeof(shown); ++i)
		shown[i] = (name[i] >= 32 && name[i] <= 126 && name[i] != '"') ? name[i] : '?';
	shown[i] = 0;
	const bool tas = f.has_flavour && (f.flavour & 1);
	// Anybody can add a root key of his own to his copy of builds.txt, so the line says which one it rests on. 64 bits of it:
	// a key with the same first 32 is found by trying.
	const uint8_t* const root = f.policy->Root(uint32_t(f.cert_root)).xy;
	t.Add("Signatures  valid, release \"%s\"%s, root key %02x%02x%02x%02x%02x%02x%02x%02x\n", shown, tas ? " (TAS-capable build)" : "", root[0], root[1], root[2], root[3],
		root[4], root[5], root[6], root[7]);
}

void TasLine(const STakeFacts& f, CText& t)
{
	const uint64_t tools = RuleTools(f);
	const char* const plugin = f.features & kRuleNoTool ? "; a plug-in of the demo editor was loaded" : "";
	if (!tools) {
		if (!f.has_flavour)
			t.Add("TAS         unknown: the file names no build flavour%s\n", plugin);
		else if (!(f.flavour & 1))
			t.Add("TAS         not built in%s\n", plugin);
		else if (!f.seals.Count())
			t.Add("TAS         built in; no seal, so whether it was used is not known%s\n", plugin);
		else if (f.bad_blocks)
			t.Add("TAS         built in; not used, as far as the file can be read%s\n", plugin);
		else if (f.st.stopped) {
			char at[32];
			FormatDemoTime(f.st.last_seal_us, true, at, sizeof(at));
			t.Add("TAS         built in, not used up to %s; not read behind that%s\n", at, plugin);
		}
		else if (f.st.state != ST_CLOSED)
			t.Add("TAS         built in, not used up to the last seal%s\n", plugin);
		else
			t.Add("TAS         built in, not used%s\n", plugin);
		return;
	}
	t.Add("TAS         used: ");
	bool first = true;
	for (uint32_t bit = 0; bit < 64; ++bit) {
		if (!(tools & (uint64_t(1) << bit)))
			continue;
		if (bit < sizeof(kFeatureNames) / sizeof(kFeatureNames[0]))
			t.Add("%s%s", first ? "" : ", ", kFeatureNames[bit]);
		else
			t.Add("%sbit %u", first ? "" : ", ", bit);
		first = false;
	}
	if (f.features_before) {
		t.Add(" (set before this take)");
	} else if (f.has_feature_time) {
		char at[32];
		FormatDemoTime(f.feature_first_us, false, at, sizeof(at));
		t.Add(" (first at %s)", at);
	}
	t.Add("%s\n", plugin);
}

void KindLine(const CRuleOut& lines, int result, CText& t)
{
	uint32_t n = 0;
	for (uint32_t i = 0; i < lines.Count(); ++i)
		n += lines.At(i).result == result;
	char head[32];
	snprintf(head, sizeof(head), "%-12s%u", kLabel[result], n);
	t.Put(head, strlen(head));
	if (n) {
		char pad[8];
		const size_t digits = strlen(head) - 12;
		snprintf(pad, sizeof(pad), "%*s", int(digits < 4 ? 4 - digits : 1), "");
		t.Put(pad, strlen(pad));
		bool first = true;
		for (uint32_t i = 0; i < lines.Count(); ++i) {
			const SVerifyLine& l = lines.At(i);
			if (l.result != result)
				continue;
			t.Add("%s%s %s", first ? "" : "; ", l.rule, l.text);
			first = false;
		}
	}
	t.Put("\n", 1);
}

}	// namespace

void FormatDemoTime(uint64_t us, bool tenths, char* out, size_t cap)
{
	const uint64_t s = us / 1000000;
	if (tenths)
		snprintf(out, cap, "%02llu:%02u:%02u.%u", (unsigned long long)(s / 3600), unsigned(s / 60 % 60), unsigned(s % 60),
			unsigned(us / 100000 % 10));
	else
		snprintf(out, cap, "%02llu:%02u:%02u", (unsigned long long)(s / 3600), unsigned(s / 60 % 60), unsigned(s % 60));
}

void FormatSeconds(uint64_t us, char* out, size_t cap)
{
	snprintf(out, cap, "%llu.%u", (unsigned long long)(us / 1000000), unsigned(us / 100000 % 10));
}

char* BuildReport(const STakeFacts& facts, const CRuleOut& lines)
{
	CText t;
	FileLine(facts, t);
	SignatureLine(facts, t);
	TasLine(facts, t);
	KindLine(lines, VR_FINDING, t);
	KindLine(lines, VR_LISTED, t);
	KindLine(lines, VR_UNKNOWN, t);
	if (facts.policy->BadBuilds())
		t.Add("Not read    %u lines of builds.txt have another form. A key that they name or take back counts as not named.\n", facts.policy->BadBuilds());
	// The rules see what a good seal covers, and only that.
	if (facts.bad_blocks)
		t.Add("Not read    %u blocks cannot be read. The rules know nothing of what stands in them.\n", facts.bad_blocks);
	if (facts.st.state != ST_CLOSED && facts.seals.Count()) {
		char at[32];
		FormatDemoTime(facts.seals[facts.seals.Count() - 1].t_us, true, at, sizeof(at));
		t.Add("Not read    what lies behind %s, at %s. The rules know nothing of it.\n", facts.st.stopped ? "the limit of this program" : "the last good seal", at);
	}
	t.Add("This report lists facts found in the file. It does not decide whether a run is valid.\n");
	return t.Take();
}

const char* UnreadableReport(uint32_t state)
{
	return state == ST_NOT_SRDM ? "File        not a demo: no .srdm prologue\n" : "File        cannot be read\n";
}

}	// namespace srmd
