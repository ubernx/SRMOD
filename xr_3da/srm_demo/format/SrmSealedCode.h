#pragma once

// The bodies of the items CODE and CODEFULL of the sealed stream (SrmSealed.h): the program of the game as it lies in
// memory. What the values mean is described in the maintainers' documents. Pure: standard library only, no allocation,
// nothing throws. Texts that come out of a decoder point into its input and have no terminator.
//
// Every body is of version 1. Later versions append behind the last field.

#include "SrmCodec.h"
#include "SrmSealedItems.h"

namespace srmd {

// ---------------------------------------------------------------------------------------------
// SI_CODE: one per beat, of a fixed size
// ---------------------------------------------------------------------------------------------

enum { SCS_NOT_BEGUN = 0, SCS_FIRST = 1, SCS_RUNS = 2, SCS_FAILED = 3 };	// state; FIRST: the first full pass is at work
// flags, also of CODEFULL. INCOMPLETE: something could not be read, the list of the modules could not be taken, or they never stayed
// the same for as long as a pass takes. STOPPED, of CODE only: a command of a test (-srm_test) has stopped the later passes in this
// process; it stays when they go on. OUTSIDE, of CODE only: something outside of the recorder has stopped its thread in this process; it was
// woken, and this stays.
enum { SCF_DEBUGGER = 1, SCF_REMOTE_DEBUGGER = 2, SCF_INCOMPLETE = 4, SCF_STOPPED = 8, SCF_OUTSIDE = 16 };
struct SSealedCode
{
	uint8_t state, flags;		// flags: as the last pass found it
	uint32_t full, later;		// passes since the start of the process
	uint64_t last_us;			// time of the take at which the last one ended; 0: none in this take
	uint32_t changes;			// later passes that found other bytes, or other modules, than the pass before
	uint32_t modules, differ, ranges, slots;	// of the last full pass: modules, those that differ, their ranges, slots told
	uint32_t regions;			// private memory that may be executed, as the last pass found it
	uint64_t region_bytes;
	// CODEFULL items that this process has made, and full passes that it had no room for. A pass that only tried again to read
	// something and found the same as the one before is in neither number.
	// A pass in which only functions of SCodeFunction differ from the one before has room when one of them has a state that no item
	// has told yet, or comes and goes for the first few times.
	uint32_t kept, not_kept;
	uint8_t digest[32];			// SHA-256 of the body of the last CODEFULL that was kept; zero without one
};
enum { kSealedCodeSize = 90 };
size_t Encode(const SSealedCode& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedCode& out);

// ---------------------------------------------------------------------------------------------
// SI_CODEFULL: SCodeHead; 'functions' x SCodeFunction; for each of 'modules': SCodeModule, its 'sections' x SCodeSection,
// its 'ranges' x SCodeRange; then 'slots' x SCodeSlot.
// ---------------------------------------------------------------------------------------------

// why: the first pass, other bytes than before, other modules; the pass before could not read something
enum { SCR_FIRST = 1, SCR_BYTES = 2, SCR_MODULES = 4, SCR_AGAIN = 8 };
struct SCodeHead
{
	uint8_t why, flags;
	uint64_t at;				// FILETIME, UTC, of the end of the pass
	uint32_t took_ms;
	uint32_t regions; uint64_t region_bytes, largest;	// private memory that may be executed
	uint32_t slots_found;		// may be more than 'slots'
	uint32_t functions, modules, slots;
};
// A function of Windows that the game calls: 16 bytes at its beginning in memory, and what the file of its module makes of
// that place. 'leads_to': the module behind the jumps that it may begin with.
enum { SCU_MEMORY = 1, SCU_FILE = 2 };		// these bytes are known, else they are 0
struct SCodeFunction { SSealedField name, module, leads_to; uint32_t rva; uint8_t flags; uint8_t memory[16], file[16]; };

// NO_FILE, NO_IMAGE: the file could not be opened or not be read to its end, or is no program: the sections come from the headers in memory or from the pass
// before and are SCT_MEMORY_ONLY; there are no ranges and no slots. NOT_READ: the memory was not there; no sections.
enum { SCM_CHECKED = 0, SCM_NO_FILE = 1, SCM_NO_IMAGE = 2, SCM_NOT_READ = 3 };
// flags: the headers in memory are not those of the file; a list in the file does not hold; the headers in memory could not be read
enum { SCM_OTHER_FILE = 1, SCM_LISTS = 2, SCM_NO_HEADERS = 4 };
struct SCodeModule
{
	SSealedField name;
	uint8_t status, flags;
	uint32_t link_time, image_size, file_size;	// the first two without a file: from the headers in memory, or 0
	uint8_t file_hash[32];		// of the whole file
	uint32_t left_out;			// bytes that are not compared, because the loader writes them; 0 when nobody knows them
	uint32_t ranges_found;		// may be more than 'ranges'
	uint32_t sections, ranges;
};
// A section that is not writable. Both hashes are taken without the bytes left out, that of the memory with relocations undone.
// NOT_READ: nobody may read one of its pages, or more. The others are compared; the hash of the memory, when there is one, has the
// bytes of the file in place of those pages.
// MEMORY_ONLY: there is no hash of the file; pages that nobody may read are zeros in that of the memory. With FROM_ZERO as well it is
// taken without the bytes left out and with relocations undone to an image that lies at 0, by the lists in the memory of the module:
// the file gives the same with PeUndo(image, ..., image.Base()) and PeLeaveOut. Without FROM_ZERO it is over the bytes as they are.
enum { SCT_DIFFERS = 1, SCT_NOT_READ = 2, SCT_OTHER_THAN_BEFORE = 4, SCT_MEMORY_ONLY = 8, SCT_FROM_ZERO = 16 };
struct SCodeSection { char name[8]; uint32_t rva, size; uint8_t flags; uint8_t file_hash[32], memory_hash[32]; };	// both are written only when they differ
enum { kCodeBytes = 32 };
struct SCodeRange { uint32_t rva, length, n; const uint8_t *file, *memory; };	// the first n bytes, at most kCodeBytes
// An entry of a table of imports that leads out of the game's modules and of Windows, or elsewhere than before.
enum { SCP_OUTSIDE = 1, SCP_OTHER_THAN_BEFORE = 2 };
struct SCodeSlot { uint32_t module, rva; uint8_t flags; SSealedField dll, function, leads_to; };	// module: number in the list; leads_to: empty when it is in none

enum { kCodeName = 63, kCodeFunctions = 32, kCodeModules = 64, kCodeSections = 32, kCodeRanges = 16, kCodeSlots = 64 };

// A name longer than kCodeName is cut, a control character in it becomes '?'.
void Put(CByteWriter& w, const SCodeHead& v);
void Put(CByteWriter& w, const SCodeFunction& v);
void Put(CByteWriter& w, const SCodeModule& v);
void Put(CByteWriter& w, const SCodeSection& v);
void Put(CByteWriter& w, const SCodeRange& v);
void Put(CByteWriter& w, const SCodeSlot& v);
// False: too short, or a value outside its range (the counts are at most those above); all zero then, and so is what follows.
bool Get(CByteReader& r, SCodeHead& out);
bool Get(CByteReader& r, SCodeFunction& out);
bool Get(CByteReader& r, SCodeModule& out);
bool Get(CByteReader& r, SCodeSection& out);
bool Get(CByteReader& r, SCodeRange& out);
bool Get(CByteReader& r, SCodeSlot& out);

}	// namespace srmd
