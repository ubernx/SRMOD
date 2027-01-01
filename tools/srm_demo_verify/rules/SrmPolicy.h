#pragma once

// The policy files of the verifier (design F.8): text beside the tool,
// versioned apart from the format, so an old demo can be judged again with better rules.
//
//   builds.txt       root <public key hex>
//                    release <name> <public key hex> [revoked]        (the name may hold blanks and may be quoted)
//   files_<id>.txt   archives <sha256 over the sorted table hashes>, then <class> <sha256> <size> <name>
//   cvars.txt        <command> <allowed value> ...
//   modules.txt      <module name> [<sha256>]
//   limits.txt       <threshold name> <value>
//
// Every file: one entry per line, fields split by blanks or tabs, an empty line or a line that starts with '#' is
// skipped. A line that does not parse is skipped and counted (BadLines), never guessed at. A missing file is an empty
// list. Policy is read like a demo: lines, fields and counts are bounded before anything is kept.
//
// Pure: standard library types only, no allocation outside the class, nothing throws.

#include <stddef.h>
#include <stdint.h>

#include "../../../xr_3da/srm_demo/crypto/SrmCrypto.h"

namespace srmd {

enum
{
	kPolicyName = 64,			// bytes of a name with its terminator
	kPolicyValues = 8,			// allowed values of one command
	kPolicyLine = 1024,			// longer lines are skipped
	kPolicyFileBytes = 64 << 20	// a larger policy file is not read
};

struct SPolicyRelease { char name[kPolicyName]; SPublicKey key; bool revoked; };
struct SPolicyCvar { char name[kPolicyName]; uint32_t values; char value[kPolicyValues][kPolicyName]; };
struct SPolicyModule { char name[kPolicyName]; bool has_hash; SSha256 hash; };
struct SPolicyLimit { char name[kPolicyName]; int64_t micro; };	// the value x 1 000 000
struct SPolicyFile { uint8_t cls; SSha256 hash; uint64_t size; char name[260]; };

// One files_<id>.txt.
class CPolicyFileList
{
public:
	CPolicyFileList();
	~CPolicyFileList();
	CPolicyFileList(const CPolicyFileList&) = delete;
	CPolicyFileList& operator=(const CPolicyFileList&) = delete;

	// False: cannot be read, too large, no memory, or the first entry is no archives line.
	bool Load(const wchar_t* path);
	// The file's name without folder and ".txt", printable ASCII only, cut to 47 bytes.
	const char* Name() const { return m_name; }
	const SSha256& Archives() const { return m_archives; }
	uint32_t Count() const { return m_count; }
	const SPolicyFile& At(uint32_t i) const { return m_items[i]; }
	uint32_t BadLines() const { return m_bad; }

private:
	char m_name[48];
	SSha256 m_archives;
	SPolicyFile* m_items;
	uint32_t m_count, m_cap, m_bad;
};

class CPolicy
{
public:
	CPolicy();
	~CPolicy();
	CPolicy(const CPolicy&) = delete;
	CPolicy& operator=(const CPolicy&) = delete;

	// Reads builds.txt, cvars.txt, modules.txt and limits.txt of the folder. dir NULL or missing: empty policy.
	// False only when there was no memory; what was read up to then stays.
	bool Load(const wchar_t* dir);
	const wchar_t* Dir() const { return m_dir; }	// empty without a folder

	uint32_t Roots() const { return m_roots.count; }
	const SPublicKey& Root(uint32_t i) const { return static_cast<const SPublicKey*>(m_roots.p)[i]; }
	uint32_t Releases() const { return m_releases.count; }
	const SPolicyRelease& Release(uint32_t i) const { return static_cast<const SPolicyRelease*>(m_releases.p)[i]; }
	uint32_t Cvars() const { return m_cvars.count; }
	const SPolicyCvar& Cvar(uint32_t i) const { return static_cast<const SPolicyCvar*>(m_cvars.p)[i]; }
	uint32_t Modules() const { return m_modules.count; }
	const SPolicyModule& Module(uint32_t i) const { return static_cast<const SPolicyModule*>(m_modules.p)[i]; }

	// The release line with this key: one that says "revoked" before all others, else the first. NULL: none.
	const SPolicyRelease* FindRelease(const SPublicKey& key) const;
	// A threshold of limits.txt in millionths, or the built-in value the rule passes.
	int64_t LimitMicro(const char* name, int64_t builtin) const;
	// Loads a files_<id>.txt whose archives line equals 'archives': the first one, or the one after 'skip' others.
	// Several lists can name the same archives (F.8). False: there is none.
	bool FindFileList(const SSha256& archives, CPolicyFileList& out, uint32_t skip = 0) const;

	uint32_t BadLines() const { return m_bad; }		// of the four files
	uint32_t BadBuilds() const { return m_bad_builds; }	// of builds.txt

private:
	struct SList { void* p; uint32_t count, cap; };
	bool Push(SList& list, const void* item, size_t size);
	bool ReadFile(const wchar_t* name, int which);
	bool Line(int which, char* line);

	wchar_t m_dir[260];
	SList m_roots, m_releases, m_cvars, m_modules, m_limits;
	uint32_t m_bad, m_bad_builds;
};

// Helpers shared by the policy reader and the rules.
bool PolicyHex(const char* s, size_t digits, unsigned char* out);	// exactly 'digits' hex digits, then the end
// Splits 'line' in place at blanks and tabs into at most 'max' fields; gives the count.
uint32_t PolicyFields(char* line, char** field, uint32_t max);
// "12", "0.3", "-5", "500e-6" is not allowed: an optional sign, digits, an optional point and at most six more digits.
bool PolicyMicro(const char* s, int64_t& out);

}	// namespace srmd
