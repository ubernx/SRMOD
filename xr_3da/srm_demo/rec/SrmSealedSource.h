#pragma once

// What the recorder itself has for the sealed stream (format/SrmSealedItems.h), the part on the writer thread: it treats the
// text of the console settings, takes the dump of the configuration from the ledger, and chooses the moments for WITNESS.
// The part on the main thread is SrmSealedPart.cpp.

#include "SrmEncSealed.h"
#include "SrmLedgerClass.h"
#include <string.h>

namespace srmd {

enum
{
	RF_CONSOLE = RT_SEALED_RAW + 1	// SFactConsole, then the text that cfg_save would write
};
struct SFactConsole { uint32_t always; };		// 0: only when it differs from the last one of the take

// When a change is told that may come in every frame, main thread: the first at once, the next ones at most once a second,
// always with the newest state and with their number.
class CChangePace
{
public:
	CChangePace() : m_serial(0), m_qpc(0) {}
	bool Due(uint32_t serial, uint64_t qpc, uint64_t frequency) const { return serial != m_serial && qpc >= m_qpc + frequency; }
	void Sent(uint32_t serial, uint64_t qpc) { m_serial = serial; m_qpc = qpc; }
	uint32_t Changes(uint32_t serial) const { return serial - m_serial; }		// since the last Sent
private:
	uint32_t m_serial;
	uint64_t m_qpc;
};

// The records A of the actor beside a moment for WITNESS, main thread. A record A is made late in a frame and at most 144 times a
// second, the sample for WITNESS at the begin of a frame, where the place is still that of the frame before. So the frame in which
// the moment is reached writes a record whatever its rate says, the next one takes the sample and writes a record too.
class CMomentRecords
{
public:
	CMomentRecords() { Reset(); }
	void Reset() { m_state = NONE; m_point = true; }
	// Late in a frame. due: a moment has been reached. True: this frame writes a record A.
	bool SamplePoint(bool due)
	{
		m_point = true;
		const bool taken = m_state == TAKEN;
		if (due || m_state == WAITS)
			m_state = REACHED;
		else if (taken)
			m_state = NONE;
		return taken || m_state == REACHED;
	}
	// Frames that a tool makes have no such point and no records A: then the sample is taken as soon as it is due.
	bool NoPoint() const { return !m_point; }
	// The begin of a frame. due: a moment has been reached, only asked with NoPoint. True: the sample is taken now.
	bool Frame(bool due)
	{
		m_point = false;
		if (m_state != REACHED && !due)
			return false;
		m_state = TAKEN;
		return true;
	}
	// A step of a load, which has no records A. True: the sample is taken now; with a level that still runs it waits for the frames.
	bool LoadStep(bool due, bool level)
	{
		const bool open = due || m_state == REACHED || m_state == WAITS;
		m_point = true;
		m_state = open && level ? WAITS : NONE;
		return open && !level;
	}
private:
	enum { NONE, REACHED, TAKEN, WAITS } m_state;
	bool m_point;		// since the begin of the last frame
};

// Names that were there at any time since a moment, main thread. The strings are static ones.
class CNamesSince
{
public:
	enum { kMost = 128 };
	CNamesSince() : m_count(0) {}
	void Add(const char* const* names, uint32_t count)
	{
		for (uint32_t i = 0; i < count; ++i) {
			uint32_t k = 0;
			while (k < m_count && strcmp(m_name[k], names[i]))
				++k;
			if (k == m_count && m_count < kMost)
				m_name[m_count++] = names[i];
		}
	}
	void Restart(const char* const* names, uint32_t count)
	{
		m_count = 0;
		Add(names, count);
	}
	// "a, b"; a name that does not fit ends the text.
	void Text(char* out, size_t cap) const
	{
		size_t used = 0;
		out[0] = 0;
		for (uint32_t i = 0; i < m_count; ++i) {
			const size_t n = strlen(m_name[i]), comma = i ? 2 : 0;
			if (used + comma + n + 1 > cap)
				return;
			memcpy(out + used, ", ", comma);
			memcpy(out + used + comma, m_name[i], n + 1);
			used += comma + n;
		}
	}
private:
	const char* m_name[kMost];
	uint32_t m_count;
};

class CSealedSource : public ISrmStreamEncoder, public ISealedBeat, public ISrmConfigSink
{
public:
	explicit CSealedSource(CSealedEncoder& to);
	~CSealedSource();
	CSealedSource(const CSealedSource&) = delete;
	CSealedSource& operator=(const CSealedSource&) = delete;

	// Main thread. True once for every moment that the writer thread has chosen, when 'qpc' has reached it.
	bool WitnessDue(uint64_t qpc);
	// Main thread. True once when the configuration has changed: only its hash was taken then, so the dump has to come again.
	bool ConfigAgain();

	void TakeStart(CGroupOut& out) override;
	void Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out) override;
	void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) override {}
	void Key(uint64_t, CGroupOut&) override {}
	void Epoch(uint32_t, CGroupOut&) override {}
	void Idle(uint64_t, CGroupOut&) override {}
	void TakeEnd(CGroupOut&) override {}
	void Wipe() override;

	void Beat(ESealedAsk why, uint64_t t_us, CSealedEncoder& out) override;

	void ConfigPiece(bool first, const void* bytes, uint32_t n, uint64_t t_us) override;
	void ConfigEnd(const SSha256* hash) override;

private:
	void Choose(uint64_t t_us);
	bool Reached(volatile long long& moment, uint64_t qpc);

	enum { kTextRoom = 128 << 10, kConfigTries = 3 };
	CSealedEncoder& m_to;
	uint64_t m_start, m_frequency;		// of the take
	volatile long long m_witness[2];	// the moments of an even and of an odd part of the take as stamps, 0: none
	uint64_t m_parts;					// so many parts of 5 s have their moment
	volatile long m_config_again;

	char* m_text;						// kTextRoom bytes
	bool m_console_known, m_config_known, m_collect;
	SSha256 m_console_hash, m_config_hash;
	uint64_t m_config_t;
	int m_config_tries;					// how many dumps in a row found no room
};

// The one of the exe.
CSealedSource& SealedSource();

}	// namespace srmd
