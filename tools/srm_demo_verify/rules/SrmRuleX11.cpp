// X11 (F.6, F.2, F.5): the modules of the game process. The ledger lists every module with its path class (game
// folder, system, other) and, for all but those of the system, a SHA-256 of the file. A release take
// carries the certificate (HEAD tag 4) with one line sha256_<module> for the exe and every DLL that the release ships: a module
// whose hash differs from it is a finding (a binary patched on disk or built from source, T10). These lines count only when
// a root key of builds.txt has signed the certificate (SrmCertificate.h). Else the modules are compared with nothing, which is
// unknown, and the names are taken as in a developer take.
//
// Every other module of the game folder or of another path is looked up in policy/modules.txt by name (and by hash
// when the line gives one); one that is not there is listed (T11: an injected DLL or a proxy d3d9.dll, never judged,
// because overlays inject too). The lines without a hash are for the engine's own modules, which the certificate of a release
// names with theirs. So in a release take a module that only such a line knows is told too: the release does not ship it, and
// any file can bear a name. System modules are Windows' own and are not listed: files directly in System32 or SysWOW64, and
// below the few folders where Windows keeps drivers and shared DLLs (SrmSystem.h). Every other folder of Windows is "other path". Takes
// of older recorders have all of the Windows folder as system. A developer take has no
// certificate: its engine modules cannot be compared, which is unknown.
//
// The recorder writes the list at the take start, at every level load and when it changed: a module is judged once
// for each different hash. A record that found no room is counted in the SEAL of its group, and nobody knows which one it was: where a
// group with module records has such a count, a module may be missing here, which is unknown. So is the name of a module that the recorder
// had to write in other letters: it is compared with no list of names, only its hash is.

#include "SrmRule.h"
#include "../../../xr_3da/srm_demo/crypto/SrmCertificate.h"

namespace srmd {

namespace {

enum { kMaxModules = 4096, kMaxCert = 64, kMaxLines = 8 };

struct SModule { char name[kPolicyName]; uint8_t where; bool renamed, cut, has_hash; SSha256 hash; uint64_t t_us; };
struct SCertLine { char name[kPolicyName]; SSha256 hash; };

class CRuleX11 : public IRule
{
public:
	CRuleX11() : m_dict(1u << DK_MODULE), m_full(false), m_has_cert(false), m_in_group(false), m_lost_groups(0), m_lost_us(0) { m_cert.NoBudget(); }

	uint64_t Streams() const override { return (uint64_t(1) << BT_DICT) | (uint64_t(1) << BT_LEDGER); }

	void Record(const STakeFacts&, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (h.type == BT_DICT) {
			m_dict.Record(type, body, n);
			return;
		}
		if (type != LEDGER_MODULE)
			return;
		m_in_group = true;
		SLedgerModule m;
		if (!Decode(body, n, m))
			return;
		uint32_t len = 0;
		const char* s = m_dict.Find(m.name, DK_MODULE, len);
		if (!s || !len)
			return;
		// A longer name than those of the lists is cut, and no list knows it.
		const uint32_t shown = len < kPolicyName ? len : kPolicyName - 1;
		SModule x = {};
		memcpy(x.name, s, shown);
		x.renamed = m.renamed;
		x.cut = shown < len;
		x.where = m.where;
		x.has_hash = m.has_hash;
		x.hash = m.hash;
		x.t_us = t;
		// Every record is looked up, so by halving. The list grows to kMaxModules only.
		uint32_t lo = 0, hi = m_sorted.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			const int c = Compare(m_modules[m_sorted[mid]], x);
			if (!c)
				return;
			if (c < 0)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (m_modules.Count() >= kMaxModules || !m_sorted.Push(0, kMaxModules)) {
			m_full = true;
			return;
		}
		if (!m_modules.Push(x, kMaxModules)) {
			m_sorted.Truncate(m_sorted.Count() - 1);
			m_full = true;
			return;
		}
		for (uint32_t i = m_sorted.Count() - 1; i > lo; --i)
			m_sorted[i] = m_sorted[i - 1];
		m_sorted[lo] = m_modules.Count() - 1;
	}

	void Seal(const STakeFacts&, const SSealPayload& s) override
	{
		if (m_in_group && s.dropped && !m_lost_groups++)
			m_lost_us = s.t_us;
		m_in_group = false;
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		m_dict.Told("X11", out);
		if (m_lost_groups) {
			char at[32];
			FormatDemoTime(m_lost_us, true, at, sizeof(at));
			out.Add("X11", VR_UNKNOWN, m_lost_us, "the recorder lost records in %u groups with a list of the modules, first at %s: a module may be missing here", m_lost_groups, at);
		}
		if (!m_modules.Count() && m_full) {
			out.Add("X11", VR_UNKNOWN, 0, "too many records; there was no room for the modules");
			return true;
		}
		if (!m_modules.Count()) {
			out.Add("X11", VR_UNKNOWN, 0, "no module records");
			return true;
		}
		const bool cert = Certificate(f);
		uint32_t findings = 0, listed = 0, engine = 0, unhashed = 0, renamed = 0;
		const SModule* first_renamed = 0;
		for (uint32_t i = 0; i < m_modules.Count(); ++i) {
			const SModule& m = m_modules[i];
			const bool no_name = m.renamed || m.cut;
			if (m.renamed && m.where != 1 && !renamed++)
				first_renamed = &m;
			const SCertLine* c = no_name ? 0 : InCertificate(m.name);
			if (c) {
				++engine;
				if (!m.has_hash) {
					++unhashed;
				} else if (memcmp(c->hash.b, m.hash.b, 32) != 0 && ++findings <= kMaxLines) {
					out.Add("X11", VR_FINDING, m.t_us, "engine module %s differs from the certificate", m.name);
				}
				continue;
			}
			const int known = m.where == 1 ? KNOWN_HASH : Known(f.policy, m);
			if (known == KNOWN_HASH || (known == KNOWN_NAME && !cert))
				continue;
			if (++listed > kMaxLines)
				continue;
			const char* const where = m.where == 0 ? "game folder" : "other path";
			if (known == KNOWN_NAME)
				out.Add("X11", VR_LISTED, m.t_us, "module %s (%s) is known by its name alone, and the certificate does not name it: the release does not ship it", m.name, where);
			else
				out.Add("X11", VR_LISTED, m.t_us, "unknown module %s (%s)", m.name, where);
		}
		if (findings > kMaxLines)
			out.Add("X11", VR_FINDING, 0, "%u more engine modules differ from the certificate", findings - kMaxLines);
		if (listed > kMaxLines)
			out.Add("X11", VR_LISTED, 0, "%u more unknown modules", listed - kMaxLines);
		if (!cert)
			out.Add("X11", VR_UNKNOWN, 0, m_has_cert ? "the certificate %s. The engine modules were compared with nothing"
				: "developer build: no certificate to compare the engine modules with", CertificateFault(f.cert));
		if (unhashed)
			out.Add("X11", VR_UNKNOWN, 0, "%u engine modules without a hash", unhashed);
		if (renamed)
			out.Add("X11", VR_UNKNOWN, first_renamed->t_us, "%u modules whose files have other names than the recorder can write, first %s", renamed, first_renamed->name);
		if (m_full)
			out.Add("X11", VR_UNKNOWN, 0, "more than %u modules; the rest was not looked at", m_modules.Count());
		if (!findings)
			out.Add("X11", VR_PASS, 0, "%u modules; %u engine modules equal the certificate", m_modules.Count(),
				engine - unhashed);
		return true;
	}

private:
	// By name without regard to case, then by hash; 0: the same module.
	static int Compare(const SModule& a, const SModule& b)
	{
		const int c = RuleCompareNames(a.name, strlen(a.name), b.name, strlen(b.name));
		if (!c && (a.renamed || a.cut) != (b.renamed || b.cut))
			return a.renamed || a.cut ? 1 : -1;
		if (c || a.has_hash != b.has_hash)
			return c ? c : int(a.has_hash) - int(b.has_hash);
		return a.has_hash ? memcmp(a.hash.b, b.hash.b, 32) : 0;
	}

	// The lines sha256_<module>=<64 hex digits> of HEAD tag 4. False: no certificate, or none whose root signature holds.
	bool Certificate(const STakeFacts& f)
	{
		uint8_t* head = static_cast<uint8_t*>(malloc(kMaxHead));
		size_t n = 0;
		CHeadReader r;
		const uint8_t* at = 0;
		size_t len = 0;
		m_has_cert = head && RuleReadHead(f, head, kMaxHead, n) && r.Open(head, n) && r.Find(HT_CERTIFICATE, at, len);
		const bool found = m_has_cert && f.cert == CERT_SIGNED;
		if (found) {
			static const char kKey[] = "sha256_";
			const char* p = reinterpret_cast<const char*>(at);
			size_t i = 0;
			while (i < len) {
				size_t e = i;
				while (e < len && p[e] != '\n')
					++e;
				const char* eq = static_cast<const char*>(memchr(p + i, '=', e - i));
				const size_t key = eq ? size_t(eq - (p + i)) : 0;
				if (eq && key > 7 && memcmp(p + i, kKey, 7) == 0 && key - 7 < kPolicyName && size_t(p + e - eq - 1) == 64) {
					SCertLine c = {};
					memcpy(c.name, p + i + 7, key - 7);
					char hex[65];
					memcpy(hex, eq + 1, 64);
					hex[64] = 0;
					if (PolicyHex(hex, 64, c.hash.b))
						m_cert.Push(c, kMaxCert);
				}
				i = e + 1;
			}
		}
		free(head);
		return found;
	}

	const SCertLine* InCertificate(const char* name) const
	{
		for (uint32_t i = 0; i < m_cert.Count(); ++i)
			if (RuleSameName(m_cert[i].name, strlen(m_cert[i].name), name, strlen(name)))
				return &m_cert[i];
		return 0;
	}

	enum { KNOWN_NOT, KNOWN_NAME, KNOWN_HASH };		// by a line of modules.txt: none, one without a hash, one with this hash
	static int Known(const CPolicy* policy, const SModule& m)
	{
		int known = KNOWN_NOT;
		for (uint32_t i = 0; i < policy->Modules(); ++i) {
			const SPolicyModule& k = policy->Module(i);
			if (!m.renamed && !m.cut && !RuleSameName(k.name, strlen(k.name), m.name, strlen(m.name)))
				continue;
			if (!k.has_hash)
				known = m.renamed || m.cut ? known : KNOWN_NAME;
			else if (m.has_hash && memcmp(k.hash.b, m.hash.b, 32) == 0)
				return KNOWN_HASH;
		}
		return known;
	}

	CRuleDict m_dict;
	CVerifyArray<SModule> m_modules;	// in the order of the file
	CVerifyArray<uint32_t> m_sorted;	// places in m_modules, in the order of Compare
	CVerifyArray<SCertLine> m_cert;
	bool m_full;
	bool m_has_cert;					// signed or not
	bool m_in_group;					// the open group has module records
	uint32_t m_lost_groups;				// groups with module records and a count of lost ones
	uint64_t m_lost_us;					// the first of them
};

}	// namespace

IRule* MakeRuleX11() { return new (std::nothrow) CRuleX11; }

}	// namespace srmd
