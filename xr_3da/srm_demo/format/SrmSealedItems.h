#pragma once

// The bodies of some items of the sealed stream (SrmSealed.h): CONDITIONS, PURE, CONSOLE, CONFIG, PARAMS, END and WITNESS.
// What the values mean is described in the maintainers' documents. Pure: standard library only, no allocation, nothing
// throws. Pointers that come out of a decoder point into its input and have no terminator.
//
// Every body is of version 1. Later versions append: fields to a line, lines to a text, bytes to the others. So a reader
// takes the version it knows and ignores what follows.

#include "../crypto/SrmCrypto.h"
#include "SrmSealed.h"

namespace srmd {

// ---------------------------------------------------------------------------------------------
// Text bodies: lines that end in '\n', fields parted by a tab, in the code page of the engine
// ---------------------------------------------------------------------------------------------

struct SSealedField { const char* s; size_t n; };

// Collects lines. One that does not fit is left out whole, and Ok is false from then on.
class CSealedText
{
public:
	CSealedText(char* out, size_t cap) : m_out(out), m_cap(cap), m_done(0), m_at(0), m_fields(0), m_ok(true), m_fits(true) {}

	void Field(const char* s, size_t n);		// a tab, a line end or another control character in it becomes '?'
	void Field(const char* s);
	void Number(uint64_t v);
	void EndLine();
	void Pair(const char* key, const char* value);		// the line "key=value"
	void Pair(const char* key, uint64_t value);

	size_t Size() const { return m_done; }		// of the finished lines
	bool Ok() const { return m_ok; }

private:
	void Add(const char* s, size_t n, bool clean);

	char* m_out;
	size_t m_cap, m_done, m_at;
	uint32_t m_fields;
	bool m_ok, m_fits;
};

class CSealedLines
{
public:
	CSealedLines(const uint8_t* p, size_t n) : m_p((const char*)p), m_left(n), m_bad(false) {}
	// Up to 'cap' fields of the next line; 'count' is how many there are in 'out'. An empty line has one empty field.
	// False: the end, or a line without its end (Bad).
	bool Next(SSealedField* out, size_t cap, size_t& count);
	bool Bad() const { return m_bad; }

private:
	const char* m_p;
	size_t m_left;
	bool m_bad;
};

// A line "key=value", parted at the first '='. False: there is none.
bool SealedPair(const SSealedField& line, SSealedField& key, SSealedField& value);

// SI_CONDITIONS: lines "key=value", one field each. The first is "at": start, epoch, change or end; the second "changes": how
// many changes of the rows of SI_PURE there were since the item before; the third "was_active": the names, parted by ", ", that
// counted as active at any time since then, for a whole frame or longer.
// SI_CONSOLE: the text of cfg_save, one field each line.

// SI_PURE: one line for every row and fact: name, value in effect, value of the player, flags, 1 while it counts as active.
enum { SPL_HELPER = 1, SPL_FLOAT = 2, SPL_TEXT = 4, SPL_FACT = 8 };		// the first three as in SrmPure.h
enum { kSealedPureFields = 5 };
struct SSealedPure { SSealedField name, effective, user; uint32_t flags; bool active; };
void PutPure(CSealedText& out, const SSealedPure& v);
bool Decode(const SSealedField* fields, size_t count, SSealedPure& out);

// ---------------------------------------------------------------------------------------------
// SI_SCRIPTFILE: u8 how, u8 flags, u16 length of the name, u32 size, the SHA-256 of the file, the name, and the text to the end of the item
// ---------------------------------------------------------------------------------------------

enum { SFH_DOFILE = 1, SFH_LOADFILE = 2, SFH_OPEN = 3 };		// r_open of a file that lies outside of $game_data$
enum { SFF_READ = 1, SFF_CUT = 2, SFF_REPLACED = 4 };		// it could be read (else size and hash are 0); the text goes on; the recorder replaced something in it
enum { kSealedScriptFileHead = 40, kSealedScriptFileName = 260, kSealedScriptFileText = 48 << 10 };
struct SSealedScriptFile { uint8_t how, flags; uint32_t size; SSha256 hash; SSealedField name, text; };
size_t Encode(const SSealedScriptFile& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedScriptFile& out);

// ---------------------------------------------------------------------------------------------
// SI_CONFIG: "section\0key\0value\0" for every key, "section\0\0\0" for a section without one
// ---------------------------------------------------------------------------------------------

class CSealedConfig
{
public:
	CSealedConfig(const uint8_t* p, size_t n) : m_p((const char*)p), m_left(n), m_bad(false) {}
	bool Next(SSealedField& section, SSealedField& key, SSealedField& value);	// false: the end, or a text without its end (Bad)
	bool Bad() const { return m_bad; }

private:
	bool Text(SSealedField& out);

	const char* m_p;
	size_t m_left;
	bool m_bad;
};

// ---------------------------------------------------------------------------------------------
// SI_PARAMS: u16 count; for each value u8 length and name, last, smallest, largest as float bits, u32 changes, u64 time of
// the first change; then twice u64 time of the last change, u16 length and text: outfit, belt
// ---------------------------------------------------------------------------------------------

struct SSealedParam
{
	SSealedField name;			// 1 to kSealedParamName characters
	uint32_t last, smallest, largest;	// float bits
	uint32_t changes;			// since the beat before
	uint64_t first_us;			// time of the take at the first of them; 0 without one
};
struct SSealedGear { uint64_t t_us; SSealedField text; };		// text: at most kSealedGearText characters
enum { kSealedMaxParams = 256, kSealedParamName = 63, kSealedGearText = 1024 };
size_t EncodeParams(const SSealedParam* v, size_t count, const SSealedGear gear[2], uint8_t* out, size_t cap);
// False: too short, a value outside its range, or more than 'cap' values; count is 0 then.
bool DecodeParams(const uint8_t* in, size_t n, SSealedParam* out, size_t cap, size_t& count, SSealedGear gear[2]);

// ---------------------------------------------------------------------------------------------
// SI_END: the last item of a snapshot and of a take, alone in its bundle. The stream of a running take goes on behind the
// one of a snapshot.
// ---------------------------------------------------------------------------------------------

enum { SEK_SNAPSHOT = 1, SEK_TAKE_END = 2 };
struct SSealedEnd
{
	uint32_t kind;
	uint32_t left_out;			// items since the start of the take that found no room and are in no bundle
	uint32_t waiting;			// items that this flush did not reach; behind a snapshot they still come
	uint32_t flush;				// bundles of this flush, the one with this item included; 0: not told
};
enum { kSealedEndSize = 16 };
size_t Encode(const SSealedEnd& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedEnd& out);

// ---------------------------------------------------------------------------------------------
// SI_WITNESS: the actor and the newest seal at one moment
// ---------------------------------------------------------------------------------------------

enum { SWF_ACTOR = 1, SWF_SEAL = 2 };		// the fields of the actor, of the seal are filled; else they are 0
struct SSealedWitness
{
	uint64_t t_us;				// time of the take
	uint32_t time_global;		// dwTimeGlobal
	uint32_t flags;
	uint32_t position[3], velocity[3];	// float bits
	uint32_t state_real, state_wishful, state_flags;	// as in the ACTOR record A
	uint32_t health, power;		// float bits
	uint32_t seal;				// index of the last SEAL that is on the disk
	uint8_t chain[32];			// its chain value
};
enum { kSealedWitnessSize = 96 };
size_t Encode(const SSealedWitness& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedWitness& out);

}	// namespace srmd
