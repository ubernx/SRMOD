// See SrmSealedSource.h.

#include "SrmSealedSource.h"
#include "../format/SrmSealedItems.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <new>
#include <stdlib.h>
#include <string.h>

namespace srmd {

namespace {

bool Same(const SSha256& a, const SSha256& b) { return !memcmp(a.b, b.b, sizeof(a.b)); }

}	// namespace

CSealedSource::CSealedSource(CSealedEncoder& to) : m_to(to), m_start(0), m_frequency(1), m_witness(), m_parts(0), m_config_again(0), m_text(nullptr),
	m_console_known(false), m_config_known(false), m_collect(false), m_console_hash(), m_config_hash(), m_config_t(0), m_config_tries(0)
{
	to.AddBeat(this);
}

CSealedSource::~CSealedSource() { free(m_text); }

// The encoder of the stream has the lower ring type, so its take has begun already.
void CSealedSource::TakeStart(CGroupOut& out)
{
	m_start = out.QpcStart();
	m_frequency = out.QpcFrequency() ? out.QpcFrequency() : 1;
	m_console_known = m_config_known = m_collect = false;
	m_config_tries = 0;
	InterlockedExchange(&m_config_again, 0);
	if (!m_text)
		m_text = (char*)malloc(kTextRoom);
	for (volatile long long& moment : m_witness)
		InterlockedExchange64(&moment, 0);
	m_parts = 0;
	Choose(0);
}

void CSealedSource::Wipe()
{
	for (volatile long long& moment : m_witness)
		InterlockedExchange64(&moment, 0);
	m_console_known = m_config_known = m_collect = false;
}

// ---------------------------------------------------------------------------------------------
// The moments
// ---------------------------------------------------------------------------------------------

void CSealedSource::Beat(ESealedAsk why, uint64_t t_us, CSealedEncoder&)
{
	if (why == SA_BEAT)
		Choose(t_us);
}

// Every part of 5 s has one moment, anywhere in it. It is chosen before the part begins: the bundle of a beat is made up to a
// second behind it, and no moment could lie in that time else. A sample that comes too late for one bundle goes into the next.
void CSealedSource::Choose(uint64_t t_us)
{
	const uint64_t now = t_us / kSealedBeatUs;
	if (m_parts < now)
		m_parts = now;			// the writer missed some beats
	for (; m_parts < now + 2; ++m_parts) {
		const uint64_t begin = m_parts * kSealedBeatUs, from = begin > t_us ? begin : t_us;
		uint32_t random = 0;
		RandomBytes(&random, sizeof(random));
		const uint64_t at = from + ((begin + kSealedBeatUs - from) * random >> 32);
		const uint64_t qpc = m_start + at / 1000000 * m_frequency + at % 1000000 * m_frequency / 1000000;
		InterlockedExchange64(&m_witness[m_parts & 1], (LONG64)(qpc ? qpc : 1));
	}
}

bool CSealedSource::Reached(volatile long long& moment, uint64_t qpc)
{
	const LONG64 at = InterlockedCompareExchange64(&moment, 0, 0);
	return at && qpc >= (uint64_t)at && InterlockedCompareExchange64(&moment, 0, at) == at;
}

bool CSealedSource::WitnessDue(uint64_t qpc) { return Reached(m_witness[0], qpc) || Reached(m_witness[1], qpc); }

// ---------------------------------------------------------------------------------------------
// The console settings
// ---------------------------------------------------------------------------------------------

void CSealedSource::Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out)
{
	SFactConsole f;
	if (ring_type != RF_CONSOLE || n < sizeof(f) || !m_text)
		return;
	memcpy(&f, p, sizeof(f));
	const char* s = (const char*)p + sizeof(f);
	const char* const end = (const char*)p + n;
	CSealedText text(m_text, kTextRoom);
	while (s < end) {
		const char* const stop = (const char*)memchr(s, '\n', (size_t)(end - s));
		const char* const line_end = stop ? stop : end;
		size_t length = (size_t)(line_end - s);
		while (length && s[length - 1] == '\r')
			--length;
		if (length) {
			char treated[2048];
			text.Field(treated, out.TreatConsoleLine(s, length, treated, sizeof(treated)));
			text.EndLine();
		}
		s = stop ? stop + 1 : end;
	}
	const SSha256 hash = Sha256(m_text, text.Size());
	if (!f.always && m_console_known && Same(hash, m_console_hash))
		return;
	if (m_to.Item(SI_CONSOLE, 1, t_us, m_text, text.Size())) {
		m_console_known = true;
		m_console_hash = hash;
	}
}

// ---------------------------------------------------------------------------------------------
// The configuration
// ---------------------------------------------------------------------------------------------

// The dump is some megabytes long. While its hash is known from an earlier run of the take the pieces are not kept: nearly
// always nothing has changed. When something has, or when the last one found no room, the next run is kept.
void CSealedSource::ConfigPiece(bool first, const void* bytes, uint32_t n, uint64_t t_us)
{
	if (first) {
		m_to.PiecesDrop();
		m_collect = !m_config_known;
		m_config_t = t_us;
	}
	if (m_collect && !m_to.Piece(SI_CONFIG, 1, m_config_t, bytes, n))
		m_collect = false;		// no room: counted there
}

void CSealedSource::ConfigEnd(const SSha256* hash)
{
	if (!hash)
		m_to.PiecesDrop();		// a piece is missing: the ledger's part starts again
	else if (!m_config_known) {
		if (m_collect)
			m_to.PiecesEnd();
		// What found no room is tried again with the next run, but not for ever: then the hash is noted as if it had been sent.
		m_config_tries = m_collect ? 0 : m_config_tries + 1;
		m_config_hash = *hash;
		m_config_known = m_collect || m_config_tries >= kConfigTries;
	}
	else if (!Same(*hash, m_config_hash)) {
		m_config_known = false;
		InterlockedExchange(&m_config_again, 1);
	}
	m_collect = false;
}

bool CSealedSource::ConfigAgain() { return m_config_again && InterlockedExchange(&m_config_again, 0) != 0; }

// ---------------------------------------------------------------------------------------------

CSealedSource& SealedSource()
{
	alignas(CSealedSource) static uint8_t place[sizeof(CSealedSource)];
	static CSealedSource* const source = new (place) CSealedSource(SealedEncoder());
	return *source;
}

namespace {

struct SRegister
{
	SRegister() { WriterRegister(RT_SEALED_RAW, &SealedSource()); }
};
SRegister s_register;

}	// namespace

}	// namespace srmd
