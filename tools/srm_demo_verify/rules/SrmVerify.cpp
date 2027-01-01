#include "SrmVerify.h"

#include <float.h>
#include <new>
#include <share.h>
#include <stdarg.h>
#include <stdio.h>

#include "SrmRule.h"
#include "../../../xr_3da/srm_demo/crypto/SrmCertificate.h"
#include "../../../xr_3da/srm_demo/format/SrmCodec.h"

namespace srmd {

CVerifyFile::~CVerifyFile()
{
	if (m_f)
		fclose(m_f);
}

bool CVerifyFile::Open(const wchar_t* path)
{
	if (m_f)
		fclose(m_f);
	m_size = 0;
	m_f = _wfsopen(path, L"rb", _SH_DENYNO);
	if (!m_f || _fseeki64(m_f, 0, SEEK_END) != 0)
		return false;
	const long long n = _ftelli64(m_f);
	if (n < 0)
		return false;
	m_size = uint64_t(n);
	return true;
}

bool CVerifyFile::ReadAt(uint64_t offset, void* p, size_t n)
{
	if (!m_f || offset > m_size || n > m_size - offset)
		return false;
	return _fseeki64(m_f, (long long)offset, SEEK_SET) == 0 && fread(p, 1, n, m_f) == n;
}

namespace {

// Hands the sealed blocks to the rules and gathers the facts that the report itself needs.
class CCollector : public CLimitedOut
{
public:
	CCollector(STakeFacts& facts, IRule** rules, size_t count, ISrmByteSource& in, const SVerifyOptions& options)
		: CLimitedOut(uint64_t(1) << BT_EVT, options.cancel), m_facts(facts), m_rules(rules), m_count(count), m_in(in), m_percent(options.percent), m_buf(0), m_cap(0),
		m_open(false), m_failed(false)
	{
		memset(m_readers, 0, sizeof(m_readers));
		for (size_t i = 0; i < count; ++i) {
			const uint64_t streams = rules[i]->Streams();
			m_wanted |= streams;
			for (int type = 0; type < 64; ++type)
				if (streams >> type & 1)
					m_reader[type][m_readers[type]++] = rules[i];
		}
	}
	~CCollector() { free(m_buf); }
	CCollector(const CCollector&) = delete;
	CCollector& operator=(const CCollector&) = delete;

	bool Start()
	{
		SPrologue p;
		m_open = m_scanner.Open(m_in, p);
		return m_open;
	}
	bool Failed() const { return m_failed || NoMemory(); }

protected:
	void Read(const SBlockRef& b) override
	{
		if (!m_open)
			return;
		if (m_percent && m_in.Size())
			*m_percent = long(b.offset * 90 / m_in.Size());
		if (b.h.type == BT_HEAD) {
			// The HEAD is read even when no seal covers it: the report says what the file claims, and the File and
			// Signatures lines say how far that goes.
			if (Load(b, false))
				Head(m_buf, b.h.stored);
			return;
		}
		if (b.h.type == BT_SEAL) {
			SSealPayload s;
			if (Load(b, false) && Decode(m_buf, b.h.stored, s)) {
				const SSealFact f = { s.index, s.t_us, s.flags, b.chain_after };
				if (!m_facts.seals.Push(f))
					m_failed = true;
				if (s.dropped && !m_facts.dropped)
					m_facts.dropped_us = s.t_us;
				m_facts.dropped += s.dropped;
				for (size_t i = 0; i < m_count; ++i)
					m_rules[i]->Seal(m_facts, s);
				m_facts.group_bytes = 0;
			} else {
				++m_facts.bad_blocks;
			}
			return;
		}
		if (b.h.type == BT_END) {
			SEndPayload e;
			if (Load(b, false) && Decode(m_buf, b.h.stored, e)) {
				m_facts.has_end = true;
				m_facts.end = e;
				m_facts.features |= e.features;
			}
			return;
		}
		m_facts.group_bytes += b.h.raw + uint64_t(b.h.records) * kRecordHead;
		if (b.h.type == BT_SEALED && b.h.codec) {
			if (!m_facts.packed_sealed++)
				m_facts.packed_sealed_us = b.h.t_us;
			return;
		}
		if (b.h.type >= 64 || !(m_wanted & (uint64_t(1) << b.h.type)))
			return;
		if (!Load(b, true)) {
			++m_facts.bad_blocks;
			return;
		}
		CRecordReader r;
		r.Begin(m_buf, b.h.raw, b.h.t_us);
		uint64_t t = 0;
		uint8_t type = 0;
		const uint8_t* body = 0;
		size_t n = 0;
		IRule* const* const reader = m_reader[b.h.type];
		const uint32_t readers = m_readers[b.h.type];
		// The limit of the take counts what the header says, so no more than that is read.
		uint32_t left = b.h.records;
		bool more = false;
		while (!more && r.Next(t, type, body, n)) {
			more = !left--;
			if (more)
				break;
			if (b.h.type == BT_EVT)
				Evt(t, type, body, n);
			for (uint32_t i = 0; i < readers; ++i)
				reader[i]->Record(m_facts, b.h, t, type, body, n);
		}
		if (r.Bad() || more)
			++m_facts.bad_blocks;
	}

private:
	enum { kRecordHead = 24 };		// of one record in the recorder's memory (SRec, rec/SrmWriter.cpp)

	bool Load(const SBlockRef& b, bool inflate)
	{
		const uint32_t need = inflate ? b.h.raw : b.h.stored;
		if (need + 1 > m_cap) {
			free(m_buf);
			m_cap = 0;
			m_buf = static_cast<uint8_t*>(malloc(size_t(need) + 1));
			if (!m_buf) {
				m_failed = true;
				return false;
			}
			m_cap = need + 1;
		}
		return inflate ? m_scanner.Payload(b, m_z, m_buf, m_cap) : m_scanner.Stored(b, m_buf, m_cap);
	}

	void Head(const uint8_t* p, size_t n)
	{
		CHeadReader r;
		if (!r.Open(p, n))
			return;
		m_facts.head_read = true;
		const uint8_t* at = 0;
		size_t len = 0;
		if (r.Find(HT_PREV, at, len) && Decode(at, len, m_facts.prev))
			m_facts.has_prev = true;
		if (r.Find(HT_CLOCK, at, len) && Decode(at, len, m_facts.clock))
			m_facts.has_clock = true;
		char value[64];
		if (r.Value(HT_SCHEMA, "schema", value, sizeof(value)))
			m_facts.schema = uint32_t(strtoul(value, 0, 10));
		if (r.Value(HT_BUILD, "flavour", value, sizeof(value))) {
			uint8_t bytes[4];
			if (PolicyHex(value, 8, bytes)) {
				m_facts.has_flavour = true;
				m_facts.flavour = uint32_t(bytes[0]) << 24 | uint32_t(bytes[1]) << 16 | uint32_t(bytes[2]) << 8 | bytes[3];
			}
		}
		if (!r.Value(HT_CERTIFICATE, "build_id", m_facts.build_id, sizeof(m_facts.build_id)))
			m_facts.build_id[0] = 0;
		if (r.Find(HT_CERTIFICATE, at, len))
			m_facts.cert = !m_facts.policy->Roots() ? CERT_NO_ROOT
				: CheckCertificate(reinterpret_cast<const char*>(at), len, &m_facts.policy->Root(0), m_facts.policy->Roots(), &m_facts.cert_root);
	}

	void Evt(uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (type == EVT_FEATURE) {
			SEvtFeature f;
			if (!Decode(body, n, f) || f.bit >= 64)
				return;
			m_facts.features |= uint64_t(1) << f.bit;
			if (uint64_t(kRuleNoTool) >> f.bit & 1)
				return;
			if (f.flags & 1)
				m_facts.features_before = true;
			if (!m_facts.has_feature_time) {
				m_facts.has_feature_time = true;
				m_facts.feature_first_us = t;
			}
		} else if (type == EVT_STATE) {
			SEvtState s;
			if (Decode(body, n, s))
				m_facts.features |= s.features;
		}
	}

	STakeFacts& m_facts;
	IRule** m_rules;
	size_t m_count;
	ISrmByteSource& m_in;
	volatile long* m_percent;
	CBlockScanner m_scanner;	// a second one: the structure check owns its own
	CInflater m_z;
	uint8_t* m_buf;
	uint32_t m_cap;
	bool m_open, m_failed;
	enum { kMaxRules = 32 };
	IRule* m_reader[64][kMaxRules];		// the rules that want a block type
	uint32_t m_readers[64];
};

// The x87 precision of the calling thread at 53 bits while it lives: the game's threads run at 24, at which a line fit
// through QPC values fails (F.8). Only 32-bit code has an x87 control word to set.
class CPrecision53
{
public:
	CPrecision53() : m_old(0)
	{
#if defined(_M_IX86)
		unsigned int unused;
		_controlfp_s(&m_old, 0, 0);
		_controlfp_s(&unused, _PC_53, _MCW_PC);
#endif
	}
	~CPrecision53()
	{
#if defined(_M_IX86)
		unsigned int unused;
		_controlfp_s(&unused, m_old & _MCW_PC, _MCW_PC);
#endif
	}
	CPrecision53(const CPrecision53&) = delete;
	CPrecision53& operator=(const CPrecision53&) = delete;

private:
	unsigned int m_old;
};

class CRules
{
public:
	CRules() : m_count(0), m_ok(true)
	{
		size_t n = 0;
		const SRuleEntry* table = RuleTable(n);
		for (size_t i = 0; i < n && i < kMax; ++i) {
			m_rules[m_count] = table[i].make();
			if (m_rules[m_count])
				++m_count;
			else
				m_ok = false;
		}
		if (n > kMax)
			m_ok = false;
	}
	~CRules()
	{
		for (size_t i = 0; i < m_count; ++i)
			delete m_rules[i];
	}
	CRules(const CRules&) = delete;
	CRules& operator=(const CRules&) = delete;

	bool Ok() const { return m_ok; }
	IRule** List() { return m_rules; }
	size_t Count() const { return m_count; }

private:
	enum { kMax = 32 };				// as CCollector::kMaxRules
	IRule* m_rules[kMax];
	size_t m_count;
	bool m_ok;
};

}	// namespace

void CRuleOut::Add(const char* rule, int result, uint64_t t_us, const char* format, ...)
{
	va_list args;
	va_start(args, format);
	AddV(rule, result, t_us, format, args);
	va_end(args);
}

void CRuleOut::AddV(const char* rule, int result, uint64_t t_us, const char* format, va_list args)
{
	SVerifyLine l = {};
	strncpy_s(l.rule, rule, _TRUNCATE);
	l.result = result;
	l.t_us = t_us;
	if (vsnprintf(l.text, sizeof(l.text), format, args) < 0)
		l.text[0] = 0;
	for (char* p = l.text; *p; ++p)
		if ((unsigned char)*p < 32 || (unsigned char)*p > 126)
			*p = '?';
	if (!m_lines.Push(l))
		m_failed = true;
	m_out.Line(l);
}

size_t g_verify_memory = size_t(160) << 20;
uint64_t g_verify_records = uint64_t(1) << 27;
uint32_t g_verify_seals = 172800;		// 48 hours

void CLimitedOut::Block(const SBlockRef& b, bool sealed)
{
	const uint8_t type = b.h.type;
	if (type == BT_HEAD) {
		Read(b);
		return;
	}
	if (!sealed || m_enough)
		return;
	if (type == BT_INDEX || type == BT_END) {
		Read(b);
		return;
	}
	if (type != BT_SEAL) {
		// What is not unpacked costs nothing, whatever its header says: too long a block, and a compressed one of the sealed part.
		if (type < 64 && (m_wanted >> type & 1) && b.h.raw <= MaxRawOf(type) && !(type == BT_SEALED && b.h.codec)) {
			const uint32_t most = b.h.raw / 3, records = b.h.records < most ? b.h.records : most;	// a record has 3 bytes at least
			// A record of these two can hold a list, whose items cost as much as records: an item of CVARSNAP has 2 bytes at least. One
			// of INPUT DEVICE has 4 and costs no less, but the events of the busiest take have 8, and that take has to fit. So a file can
			// hold twice as many of them as the limit says: with buttons of the mouse some 50 s of work, the most of all kinds.
			const uint32_t items = type == BT_EVT ? b.h.raw / 2 : type == BT_INPUT ? b.h.raw / 8 : 0;
			m_group += items > records ? items : records;
		}
		if (!m_blocks.Push(b))
			m_no_memory = true;
		return;
	}
	if (m_seals >= g_verify_seals || m_group > g_verify_records - m_records) {
		m_enough = true;
		return;
	}
	m_records += m_group;
	m_group = 0;
	++m_seals;
	for (uint32_t i = 0; i < m_blocks.Count(); ++i) {
		if (Cancelled()) {
			m_enough = true;
			return;
		}
		Read(m_blocks[i]);
	}
	m_blocks.Truncate(0);
	Read(b);
}

SVerifyBudget& VerifyBudget()
{
	// Plain data: no constructor runs for it on a new thread.
	static thread_local SVerifyBudget budget = { 0, 0, 0, 0 };
	return budget;
}

void VerifyBudgetBegin(size_t limit)
{
	SVerifyBudget& b = VerifyBudget();
	++b.run;
	b.limit = limit;
	b.used = b.peak = 0;
}

void VerifyBudgetEnd()
{
	// The memory of the run is given back after this; a run that is over counts nothing more.
	SVerifyBudget& b = VerifyBudget();
	b.limit = 0;
	++b.run;
}

int VerifyFile(const wchar_t* path, const SVerifyOptions& options, IVerifyOut& out)
{
	CPrecision53 precision;
	VerifyBudgetBegin(g_verify_memory);
	if (options.percent)
		*options.percent = 0;

	CPolicy* policy = new (std::nothrow) CPolicy;
	STakeFacts* facts = new (std::nothrow) STakeFacts;
	CRules* rules = new (std::nothrow) CRules;
	int result = 1;
	uint32_t unreadable = ST_IO;
	CVerifyFile* in = new (std::nothrow) CVerifyFile;
	if (policy && facts && rules && in && rules->Ok() && policy->Load(options.policy_dir)) {
		memset(&facts->st, 0, sizeof(facts->st));
		facts->path = path;
		facts->options = &options;
		facts->policy = policy;
		facts->file_bytes = 0;
		facts->head_read = facts->has_prev = facts->has_clock = facts->has_flavour = facts->has_end = false;
		memset(&facts->prev, 0, sizeof(facts->prev));
		memset(&facts->clock, 0, sizeof(facts->clock));
		memset(&facts->end, 0, sizeof(facts->end));
		facts->schema = 0;
		facts->flavour = 0;
		facts->build_id[0] = 0;
		facts->cert = CERT_NO_LINE;
		facts->cert_root = 0;
		facts->features = 0;
		facts->features_before = facts->has_feature_time = false;
		facts->feature_first_us = 0;
		facts->bad_blocks = 0;
		facts->packed_sealed = 0;
		facts->packed_sealed_us = facts->group_bytes = 0;
		facts->dropped = facts->dropped_us = 0;
		facts->seals.NoBudget();

		if (in->Open(path)) {
			facts->file_bytes = in->Size();
			CCollector* collector = new (std::nothrow) CCollector(*facts, rules->List(), rules->Count(), *in, options);
			if (collector) {
				if (collector->Start()) {
					const uint32_t st = CheckStructure(*in, facts->st, collector, options.cancel);
					if (st == ST_CANCELLED || collector->Cancelled())
						result = 2;
					else if (st == ST_NOT_SRDM || st == ST_IO)
						unreadable = st;
					else if (!collector->Failed())
						result = 0;
				} else {
					unreadable = ST_NOT_SRDM;
				}
				delete collector;
			}
		}
		if (result == 0) {
			CRuleOut lines(out);
			if (facts->st.stopped) {
				char at[32];
				FormatDemoTime(facts->st.last_seal_us, true, at, sizeof(at));
				lines.Add("File", VR_UNKNOWN, facts->st.last_seal_us, "not read behind here: %s. This program reads %llu records and %u seals of a take",
					at, (unsigned long long)g_verify_records, g_verify_seals);
			}
			if (facts->dropped) {
				char at[32];
				FormatDemoTime(facts->dropped_us, true, at, sizeof(at));
				lines.Add("File", VR_UNKNOWN, facts->dropped_us, "the recorder counts %llu records that it could not write, the first before %s",
					(unsigned long long)facts->dropped, at);
			}
			for (size_t i = 0; result == 0 && i < rules->Count(); ++i) {
				if (options.cancel && *options.cancel)
					result = 2;
				else if (!rules->List()[i]->Finish(*facts, lines))
					result = 2;
			}
			if (result == 0) {
				char* text = lines.Failed() ? 0 : BuildReport(*facts, lines);
				if (text) {
					out.Report(text);
					free(text);
				} else {
					result = 1;
				}
			}
		}
	}
	if (result == 1)
		out.Report(UnreadableReport(unreadable));
	if (result == 0 && options.percent)
		*options.percent = 100;
	delete in;
	delete rules;
	delete facts;
	delete policy;
	VerifyBudgetEnd();
	return result;
}

}	// namespace srmd
