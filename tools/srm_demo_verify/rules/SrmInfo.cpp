// The info text of a take (design C.7.11, F.9): what its prologue and
// HEAD say about build, machine and settings, as plain lines. srm_demos_info in the game and srm_demo_verify info call
// this one function, so both print the same text; two copies of one report would drift.
//
// The HEAD is read as it stands, signed or not: the text shows what the file claims. Whether a signature covers it is
// the verifier's business (VerifyFile). The file is hostile input: every length is checked by the scanner and the
// HEAD reader, every line is cut to the size of SVerifyLine::text, every byte outside printable ASCII becomes '?'.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SrmVerify.h"
#include "../../../xr_3da/srm_demo/crypto/SrmSeal.h"
#include "../../../xr_3da/srm_demo/format/SrmContainer.h"
#include "../../../xr_3da/srm_demo/format/SrmNotice.h"
#include "../../../xr_3da/srm_demo/format/SrmRecords.h"
#include "../../../xr_3da/srm_demo/format/SrmSealed.h"

namespace srmd {

namespace {

// A running take is written by the recorder of this or another process, and the player may delete a held take while
// the console reads it: share all three.
class CInfoFile : public ISrmByteSource
{
public:
	CInfoFile() : m_file(INVALID_HANDLE_VALUE), m_size(0) {}
	~CInfoFile()
	{
		if (m_file != INVALID_HANDLE_VALUE)
			CloseHandle(m_file);
	}
	CInfoFile(const CInfoFile&) = delete;
	CInfoFile& operator=(const CInfoFile&) = delete;

	bool Open(const wchar_t* path)
	{
		m_file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		LARGE_INTEGER size;
		if (m_file == INVALID_HANDLE_VALUE || !GetFileSizeEx(m_file, &size) || size.QuadPart < 0)
			return false;
		m_size = uint64_t(size.QuadPart);
		return true;
	}
	bool ReadAt(uint64_t offset, void* p, size_t n) override
	{
		if (offset > m_size || n > m_size - offset)
			return false;
		uint8_t* at = static_cast<uint8_t*>(p);
		while (n) {
			OVERLAPPED o;
			memset(&o, 0, sizeof(o));
			o.Offset = DWORD(offset);
			o.OffsetHigh = DWORD(offset >> 32);
			const DWORD want = n > (1u << 30) ? (1u << 30) : DWORD(n);
			DWORD got = 0;
			if (!ReadFile(m_file, at, want, &got, &o) || !got)
				return false;
			at += got;
			offset += got;
			n -= got;
		}
		return true;
	}
	uint64_t Size() const override { return m_size; }

private:
	HANDLE m_file;
	uint64_t m_size;
};

class CInfoOut
{
public:
	explicit CInfoOut(IVerifyOut& out) : m_out(out) {}
	CInfoOut(const CInfoOut&) = delete;
	CInfoOut& operator=(const CInfoOut&) = delete;

	void Line(const char* format, ...)
	{
		SVerifyLine l;
		memset(&l, 0, sizeof(l));
		l.result = VR_LISTED;
		va_list args;
		va_start(args, format);
		vsnprintf(l.text, sizeof(l.text), format, args);
		va_end(args);
		l.text[sizeof(l.text) - 1] = 0;
		m_out.Line(l);
	}

	// A text tag: its title, then each of its lines indented by two blanks; a line longer than a SVerifyLine holds
	// goes on in the next one.
	void Text(const char* title, const uint8_t* p, size_t n)
	{
		Line("%s", title);
		const size_t piece = sizeof(SVerifyLine().text) - 3;
		size_t at = 0;
		while (at < n) {
			size_t end = at;
			while (end < n && p[end] != '\n')
				++end;
			do {
				const size_t take = end - at < piece ? end - at : piece;
				char line[sizeof(SVerifyLine().text)];
				line[0] = line[1] = ' ';
				for (size_t i = 0; i < take; ++i)
					line[2 + i] = Printable(p[at + i]);
				line[2 + take] = 0;
				Line("%s", line);
				at += take;
			} while (at < end);
			at = end + 1;
		}
	}

	void Hex(const char* prefix, const uint8_t* p, size_t n)
	{
		char text[sizeof(SVerifyLine().text)];
		size_t at = 0;
		for (size_t i = 0; i < n && at + 3 <= sizeof(text); ++i, at += 2)
			snprintf(text + at, sizeof(text) - at, "%02x", p[i]);
		text[at < sizeof(text) ? at : sizeof(text) - 1] = 0;
		Line("%s%s", prefix, text);
	}

	static char Printable(uint8_t c) { return c >= 32 && c < 127 ? char(c) : '?'; }

private:
	IVerifyOut& m_out;
};

// Small reads of a walk through the file come from a buffer: many short blocks would cost one read each. The buffer is
// small too, because a longer payload is jumped over and what was read of it is wasted.
class CSmallReads
{
public:
	explicit CSmallReads(CInfoFile& in) : m_in(in), m_at(0), m_size(0) {}
	CSmallReads(const CSmallReads&) = delete;
	CSmallReads& operator=(const CSmallReads&) = delete;

	bool ReadAt(uint64_t offset, void* p, size_t n)
	{
		if (n > sizeof(m_data) || offset > m_in.Size() || n > m_in.Size() - offset)
			return false;
		if (offset < m_at || offset - m_at > m_size || n > m_size - size_t(offset - m_at)) {
			const uint64_t left = m_in.Size() - offset;
			m_at = offset;
			m_size = left < sizeof(m_data) ? size_t(left) : sizeof(m_data);
			if (!m_in.ReadAt(m_at, m_data, m_size)) {
				m_size = 0;
				return false;
			}
		}
		memcpy(p, m_data + size_t(offset - m_at), n);
		return true;
	}

private:
	CInfoFile& m_in;
	uint64_t m_at;
	size_t m_size;
	uint8_t m_data[4096];
};

// About 11 blocks belong to a second of a take, so this is 10 hours. The records of the encrypted part count too.
const uint32_t kMaxWalk = 400000;

// What stands readable in the encrypted part: its first record, and the two hashes in front of its last bundle.
struct SSealedFacts
{
	bool begun, open, twin;
	SSealedOpen first;
	SSealedTwin last;
};

// From record to record of one block: frame, and of the body only what is short. The frame is that of CRecordReader. False: the
// walk is over.
bool SealedRecords(CSmallReads& in, uint64_t at, uint64_t end, uint32_t& steps, SSealedFacts& f)
{
	while (at < end) {
		if (++steps > kMaxWalk)
			return false;
		uint8_t frame[24], body[kSealedOpenSize > kSealedTwinMax ? kSealedOpenSize : kSealedTwinMax];
		const size_t n = end - at < sizeof(frame) ? size_t(end - at) : sizeof(frame);
		if (!in.ReadAt(at, frame, n))
			return true;
		CByteReader r(frame, n);
		r.Vu();
		const uint8_t type = r.U8();
		const uint64_t length = r.Vu();
		const bool first = !f.begun;
		f.begun = true;
		if (!r.Ok())
			return true;
		at += n - r.Left();
		if (length > end - at)
			return true;
		if (length <= sizeof(body) && ((first && type == SEALED_OPEN) || type == SEALED_TWIN) && in.ReadAt(at, body, size_t(length))) {
			if (type == SEALED_OPEN)
				f.open = Decode(body, size_t(length), f.first);
			else {
				SSealedTwin twin;
				if (Decode(body, size_t(length), twin)) {
					f.twin = true;
					f.last = twin;
				}
			}
		}
		at += length;
	}
	return true;
}

// The size of the encrypted part, the key that it was made for, its last two hashes, and what the recorder put in. Goes from
// header to header without reading the other payloads, and not without end: the game prints this on its main thread, also for a
// long take.
void Sealed(CInfoFile& file, uint64_t at, CInfoOut& out)
{
	CSmallReads in(file);
	uint8_t header[kBlockHeaderSize];
	SBlockHeader h;
	uint64_t bytes = 0;
	uint32_t steps = 0;
	bool cut = false;
	SSealedFacts f = SSealedFacts();
	while (in.ReadAt(at, header, sizeof(header)) && DecodeBlockHeader(header, h)) {
		if (++steps > kMaxWalk) {
			cut = true;
			break;
		}
		at += kBlockHeaderSize;
		if (at > file.Size() || h.stored > file.Size() - at)
			break;
		if (h.type == BT_SEALED) {
			if (!h.codec && !SealedRecords(in, at, at + h.stored, steps, f)) {
				cut = true;
				bytes += h.stored;
				break;
			}
			bytes += h.stored;
		}
		at += h.stored;
	}
	if (!bytes) {
		out.Line(cut ? "encrypted part: none found (too many blocks, the rest was not read)" : "encrypted part: none");
		return;
	}
	if (cut)
		out.Line("encrypted part: at least %llu bytes (too many blocks, the rest was not read)", (unsigned long long)bytes);
	else
		out.Line("encrypted part: %llu bytes", (unsigned long long)bytes);
	if (!f.open)
		out.Line("  its first record cannot be read");
	else if (f.first.status)
		out.Line("  empty: it could not be made (step %u)", unsigned(f.first.status));
	else {
		out.Line("  readable by the holder of the key only");
		out.Hex("  key id ", f.first.key_id, sizeof(f.first.key_id));
		if (f.twin) {
			out.Line("  its last bundle%s is number %u, with the hashes", cut ? " that was looked at" : "", f.last.bundle);
			out.Hex("  A ", f.last.a, sizeof(f.last.a));
			out.Hex("  B ", f.last.b, sizeof(f.last.b));
		}
	}
	SSealKeyId id;
	memcpy(id.b, f.first.key_id, sizeof(id.b));
	for (uint32_t i = 0; i < kNoticeFacts; ++i)
		out.Line("  %s", NoticeLine(i, IsDevelopmentKey(id)));
}

}	// namespace

int InfoFile(const wchar_t* path, IVerifyOut& out_)
{
	CInfoOut out(out_);
	CInfoFile in;
	CBlockScanner scanner;
	SPrologue p;
	if (!path || !in.Open(path) || !scanner.Open(in, p)) {
		out.Line("not a demo, or cannot be read");
		return 1;
	}
	out.Hex("take id     ", p.take_id, 16);
	out.Hex("process id  ", p.process_id, 16);
	out.Line("ordinal     %u", p.ordinal);
	out.Line("file bytes  %llu", (unsigned long long)in.Size());

	// From the heap, not static: the game may read an info on the main thread while a worker reads another.
	uint8_t* const head = static_cast<uint8_t*>(malloc(kMaxHead));
	SBlockRef b;
	CHeadReader r;
	if (!head || scanner.Next(b) != SCAN_BLOCK || b.h.type != BT_HEAD || b.h.codec != 0 || b.h.stored > kMaxHead
		|| !scanner.Stored(b, head, kMaxHead) || !r.Open(head, b.h.stored)) {
		free(head);
		out.Line("no readable HEAD");
		return 1;
	}
	static const struct { uint16_t tag; const char* title; } kText[] = {
		{ HT_SCHEMA, "schema (tag 1)" }, { HT_BUILD, "build (tag 2)" }, { HT_CERTIFICATE, "release certificate (tag 4)" },
		{ HT_START, "start (tag 9)" }, { HT_MACHINE, "machine (tag 10)" }, { HT_VIDEO, "video (tag 11)" },
		{ HT_SETTINGS, "settings (tag 12)" },
	};
	const uint8_t* at = nullptr;
	size_t n = 0;
	for (const auto& t : kText)
		if (r.Find(t.tag, at, n))
			out.Text(t.title, at, n);
	if (r.Find(HT_KEY0, at, n) && n == 64) {
		out.Line("public key 0 (tag 3)");
		out.Hex("  ", at, n);
	}
	SHeadPrev prev;
	if (r.Find(HT_PREV, at, n) && Decode(at, n, prev)) {
		out.Line("take before (tag 5)");
		out.Hex("  take id ", prev.take_id, 16);
		out.Hex("  chain head ", prev.chain.b, 32);
	}
	SHeadClock c;
	if (r.Find(HT_CLOCK, at, n) && Decode(at, n, c)) {
		out.Line("clocks (tag 6)");
		out.Line("  qpc=%llu qpc_frequency=%llu utc_filetime=%llu bias_min=%d", (unsigned long long)c.qpc,
			(unsigned long long)c.qpc_frequency, (unsigned long long)c.utc_filetime, c.bias_min);
		out.Line("  tuple %llu %llu %llu %llu %llu %llu %llu %llu", (unsigned long long)c.clock[0],
			(unsigned long long)c.clock[1], (unsigned long long)c.clock[2], (unsigned long long)c.clock[3],
			(unsigned long long)c.clock[4], (unsigned long long)c.clock[5], (unsigned long long)c.clock[6],
			(unsigned long long)c.clock[7]);
	}
	SHeadChallenge ch;
	if (r.Find(HT_CHALLENGE, at, n) && Decode(at, n, ch)) {
		char text[65];
		size_t k = 0;
		for (; k < sizeof(ch.text) && ch.text[k]; ++k)
			text[k] = CInfoOut::Printable(uint8_t(ch.text[k]));
		text[k] = 0;
		out.Line("challenge (tag 7)");
		out.Line("  type=%u text=%s", unsigned(ch.type), text);
	}
	SHeadTimer tm;
	if (r.Find(HT_TIMER, at, n) && Decode(at, n, tm)) {
		out.Line("timer at the start (tag 13), take_has_run=%u", tm.take_has_run ? 1u : 0u);
		out.Line("  state=%u start_reason=%u rta_ticks=%llu igt_ticks=%llu map_ticks=%llu", unsigned(tm.tf.state),
			unsigned(tm.tf.start_reason), (unsigned long long)tm.tf.rta_ticks, (unsigned long long)tm.tf.igt_ticks,
			(unsigned long long)tm.tf.map_ticks);
		out.Line("  zero_qpc=%llu split_index=%d split_count=%u stutter_ms=%u", (unsigned long long)tm.tf.zero_qpc,
			tm.tf.split_index, tm.tf.split_count, tm.tf.stutter_ms);
	}
	if (r.Find(HT_PRIVACY, at, n) && n == 4) {
		out.Line("privacy summary accepted (tag 14)");
		out.Line("  version %u", unsigned(at[0] | at[1] << 8 | at[2] << 16 | uint32_t(at[3]) << 24));
	}
	if (r.Find(HT_SIGNATURE, at, n)) {
		out.Line("release signature (tag 15)");
		out.Line("  present");
	}
	free(head);
	Sealed(in, b.offset + kBlockHeaderSize + b.h.stored, out);
	return 0;
}

}	// namespace srmd
