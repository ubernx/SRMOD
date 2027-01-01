#include "SrmPolicy.h"

#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

namespace srmd {

namespace {

enum { W_BUILDS, W_CVARS, W_MODULES, W_LIMITS };

// Limits of the lists: far above any real policy, low enough that a broken file cannot take the memory of the game.
const uint32_t kMaxEntries = 65536;
const uint32_t kMaxFiles = 1u << 20;

int HexDigit(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

bool CopyName(char (&out)[kPolicyName], const char* s)
{
	const size_t n = strlen(s);
	if (n == 0 || n >= kPolicyName)
		return false;
	memcpy(out, s, n + 1);
	return true;
}

// The whole file in one malloc block with a terminator; NULL: missing, too large or no memory.
char* ReadAll(const wchar_t* path, size_t& n)
{
	n = 0;
	FILE* f = 0;
	if (_wfopen_s(&f, path, L"rb") != 0 || !f)
		return 0;
	char* p = 0;
	if (_fseeki64(f, 0, SEEK_END) == 0) {
		const long long size = _ftelli64(f);
		if (size >= 0 && size <= kPolicyFileBytes && _fseeki64(f, 0, SEEK_SET) == 0) {
			p = static_cast<char*>(malloc(size_t(size) + 1));
			if (p && fread(p, 1, size_t(size), f) == size_t(size)) {
				p[size] = 0;
				n = size_t(size);
			} else {
				free(p);
				p = 0;
			}
		}
	}
	fclose(f);
	return p;
}

// Calls each(line) for every line that is neither empty nor a comment. Lines over kPolicyLine are counted as bad.
template <class F> void ForLines(char* text, size_t n, uint32_t& bad, F each)
{
	size_t at = 0;
	while (at < n) {
		size_t end = at;
		while (end < n && text[end] != '\n')
			++end;
		size_t len = end - at;
		if (len && text[at + len - 1] == '\r')
			--len;
		char* line = text + at;
		const char saved = line[len];
		line[len] = 0;
		size_t first = 0;
		while (first < len && (line[first] == ' ' || line[first] == '\t'))
			++first;
		if (len >= kPolicyLine || memchr(line, 0, len))
			++bad;
		else if (first < len && line[first] != '#')
			each(line);
		line[len] = saved;
		at = end + 1;
	}
}

}	// namespace

bool PolicyHex(const char* s, size_t digits, unsigned char* out)
{
	if (digits % 2 || strlen(s) != digits)
		return false;
	for (size_t i = 0; i < digits / 2; ++i) {
		const int high = HexDigit(s[2 * i]), low = HexDigit(s[2 * i + 1]);
		if (high < 0 || low < 0)
			return false;
		out[i] = (unsigned char)(high * 16 + low);
	}
	return true;
}

uint32_t PolicyFields(char* line, char** field, uint32_t max)
{
	uint32_t n = 0;
	char* p = line;
	for (;;) {
		while (*p == ' ' || *p == '\t')
			++p;
		if (!*p || n == max)
			return n;
		field[n++] = p;
		while (*p && *p != ' ' && *p != '\t')
			++p;
		if (*p)
			*p++ = 0;
	}
}

bool PolicyMicro(const char* s, int64_t& out)
{
	bool negative = false;
	if (*s == '-' || *s == '+')
		negative = *s++ == '-';
	if (*s < '0' || *s > '9')
		return false;
	int64_t whole = 0;
	while (*s >= '0' && *s <= '9') {
		if (whole > 9000000000000LL)		// keeps whole x 1 000 000 inside int64_t
			return false;
		whole = whole * 10 + (*s++ - '0');
	}
	int64_t part = 0, scale = 100000;
	if (*s == '.') {
		++s;
		if (*s < '0' || *s > '9')
			return false;
		for (int digits = 0; *s >= '0' && *s <= '9'; ++digits, ++s) {
			if (digits == 6)
				return false;
			part += (*s - '0') * scale;
			scale /= 10;
		}
	}
	if (*s)
		return false;
	const int64_t v = whole * 1000000 + part;
	out = negative ? -v : v;
	return true;
}

// ---------------------------------------------------------------------------------------------
// files_<id>.txt
// ---------------------------------------------------------------------------------------------

CPolicyFileList::CPolicyFileList() : m_name(), m_archives(), m_items(0), m_count(0), m_cap(0), m_bad(0) {}

CPolicyFileList::~CPolicyFileList() { free(m_items); }

bool CPolicyFileList::Load(const wchar_t* path)
{
	free(m_items);
	m_items = 0;
	m_count = m_cap = m_bad = 0;
	memset(&m_archives, 0, sizeof(m_archives));
	const wchar_t* base = path;
	for (const wchar_t* p = path; *p; ++p)
		if (*p == L'\\' || *p == L'/')
			base = p + 1;
	size_t len = wcslen(base);
	if (len > 4 && _wcsicmp(base + len - 4, L".txt") == 0)
		len -= 4;
	if (len >= sizeof(m_name))
		len = sizeof(m_name) - 1;
	for (size_t i = 0; i < len; ++i)
		m_name[i] = base[i] > 32 && base[i] < 127 ? char(base[i]) : '?';
	m_name[len] = 0;
	size_t n = 0;
	char* text = ReadAll(path, n);
	if (!text)
		return false;
	bool first = true, ok = true;
	ForLines(text, n, m_bad, [&](char* line) {
		if (!ok)
			return;
		const size_t line_len = strlen(line);
		char* f[3];
		const uint32_t count = PolicyFields(line, f, 3);
		if (first) {
			first = false;
			ok = count == 2 && strcmp(f[0], "archives") == 0 && PolicyHex(f[1], 64, m_archives.b);
			return;
		}
		// The name is the rest of the line behind the third field: it may hold blanks.
		SPolicyFile item = {};
		const char* name = "";
		if (count == 3) {
			char* after = f[2] + strlen(f[2]);
			if (after < line + line_len) {
				name = after + 1;
				while (*name == ' ' || *name == '\t')
					++name;
			}
		}
		char* end = 0;
		const unsigned long cls = count == 3 ? strtoul(f[0], &end, 10) : 99;
		int64_t size = 0;
		const size_t len = strlen(name);
		if (count < 3 || *end || cls > 255 || !PolicyHex(f[1], 64, item.hash.b) || !PolicyMicro(f[2], size) || size < 0
			|| size % 1000000 || len == 0 || len >= sizeof(item.name)) {
			++m_bad;
			return;
		}
		item.cls = uint8_t(cls);
		item.size = uint64_t(size / 1000000);
		memcpy(item.name, name, len + 1);
		if (m_count == m_cap) {
			const uint32_t cap = m_cap ? m_cap * 2 : 256;
			void* p = cap <= kMaxFiles ? realloc(m_items, size_t(cap) * sizeof(SPolicyFile)) : 0;
			if (!p) {
				ok = false;
				return;
			}
			m_items = static_cast<SPolicyFile*>(p);
			m_cap = cap;
		}
		m_items[m_count++] = item;
	});
	free(text);
	return ok && !first;
}

// ---------------------------------------------------------------------------------------------
// The other four files
// ---------------------------------------------------------------------------------------------

CPolicy::CPolicy() : m_roots(), m_releases(), m_cvars(), m_modules(), m_limits(), m_bad(0), m_bad_builds(0) { m_dir[0] = 0; }

CPolicy::~CPolicy()
{
	free(m_roots.p);
	free(m_releases.p);
	free(m_cvars.p);
	free(m_modules.p);
	free(m_limits.p);
}

bool CPolicy::Push(SList& list, const void* item, size_t size)
{
	if (list.count == list.cap) {
		const uint32_t cap = list.cap ? list.cap * 2 : 16;
		void* p = cap <= kMaxEntries ? realloc(list.p, size_t(cap) * size) : 0;
		if (!p)
			return false;
		list.p = p;
		list.cap = cap;
	}
	memcpy(static_cast<uint8_t*>(list.p) + size_t(list.count) * size, item, size);
	++list.count;
	return true;
}

bool CPolicy::Line(int which, char* line)
{
	char* f[kPolicyValues + 2];
	const uint32_t n = PolicyFields(line, f, kPolicyValues + 2);
	switch (which) {
	case W_BUILDS:
		if (n == 2 && strcmp(f[0], "root") == 0) {
			SPublicKey key;
			if (PolicyHex(f[1], 128, key.xy))
				return Push(m_roots, &key, sizeof(key));
		} else if (n >= 3 && strcmp(f[0], "release") == 0) {
			// From the right: an optional "revoked", the key, and everything between "release" and the key is the name.
			SPolicyRelease r = {};
			uint32_t last = n - 1;
			if (strcmp(f[last], "revoked") == 0) {
				r.revoked = true;
				--last;
			}
			if (last >= 2 && PolicyHex(f[last], 128, r.key.xy)) {
				for (char* p = f[1]; p < f[last - 1]; ++p)	// join the name again
					if (!*p)
						*p = ' ';
				char* name = f[1];
				size_t len = strlen(name);
				if (len >= 2 && name[0] == '"' && name[len - 1] == '"') {
					name[len - 1] = 0;
					++name;
				}
				if (CopyName(r.name, name))
					return Push(m_releases, &r, sizeof(r));
			}
		}
		break;
	case W_CVARS:
		if (n >= 2 && n <= kPolicyValues + 1) {
			SPolicyCvar c = {};
			bool ok = CopyName(c.name, f[0]);
			for (uint32_t i = 1; ok && i < n; ++i)
				ok = CopyName(c.value[i - 1], f[i]);
			c.values = n - 1;
			if (ok)
				return Push(m_cvars, &c, sizeof(c));
		}
		break;
	case W_MODULES:
		if (n == 1 || n == 2) {
			SPolicyModule m = {};
			m.has_hash = n == 2;
			if (CopyName(m.name, f[0]) && (!m.has_hash || PolicyHex(f[1], 64, m.hash.b)))
				return Push(m_modules, &m, sizeof(m));
		}
		break;
	case W_LIMITS:
		if (n == 2) {
			SPolicyLimit l = {};
			if (CopyName(l.name, f[0]) && PolicyMicro(f[1], l.micro))
				return Push(m_limits, &l, sizeof(l));
		}
		break;
	}
	++m_bad;
	return true;	// a bad line is counted, not fatal
}

bool CPolicy::ReadFile(const wchar_t* name, int which)
{
	wchar_t path[300];
	if (swprintf_s(path, L"%s\\%s", m_dir, name) < 0)
		return true;
	size_t n = 0;
	char* text = ReadAll(path, n);
	if (!text)
		return true;
	bool ok = true;
	const uint32_t before = m_bad;
	ForLines(text, n, m_bad, [&](char* line) {
		if (ok && !Line(which, line))
			ok = false;
	});
	free(text);
	if (which == W_BUILDS)
		m_bad_builds = m_bad - before;
	return ok;
}

bool CPolicy::Load(const wchar_t* dir)
{
	m_dir[0] = 0;
	// m_dir holds any path Windows opens without a long path prefix; the file names behind it fit the buffers of 300.
	if (!dir || !*dir || wcslen(dir) >= sizeof(m_dir) / sizeof(m_dir[0]))
		return true;
	wcscpy_s(m_dir, dir);
	const size_t len = wcslen(m_dir);
	if (m_dir[len - 1] == L'\\' || m_dir[len - 1] == L'/')
		m_dir[len - 1] = 0;
	return ReadFile(L"builds.txt", W_BUILDS) & ReadFile(L"cvars.txt", W_CVARS) & ReadFile(L"modules.txt", W_MODULES)
		& ReadFile(L"limits.txt", W_LIMITS);
}

const SPolicyRelease* CPolicy::FindRelease(const SPublicKey& key) const
{
	// A key is taken back by a line that is added, so one that says so counts wherever it stands. Else the first line names the release.
	const SPolicyRelease* found = 0;
	for (uint32_t i = 0; i < Releases(); ++i)
		if (memcmp(Release(i).key.xy, key.xy, sizeof(key.xy)) == 0 && (!found || (Release(i).revoked && !found->revoked)))
			found = &Release(i);
	return found;
}

int64_t CPolicy::LimitMicro(const char* name, int64_t builtin) const
{
	const SPolicyLimit* l = static_cast<const SPolicyLimit*>(m_limits.p);
	// The last line wins, so a local file can append a change.
	for (uint32_t i = m_limits.count; i-- > 0;)
		if (strcmp(l[i].name, name) == 0)
			return l[i].micro;
	return builtin;
}

bool CPolicy::FindFileList(const SSha256& archives, CPolicyFileList& out, uint32_t skip) const
{
	if (!m_dir[0])
		return false;
	wchar_t pattern[300];
	if (swprintf_s(pattern, L"%s\\files_*.txt", m_dir) < 0)
		return false;
	_wfinddata64_t fd;
	const intptr_t h = _wfindfirst64(pattern, &fd);
	if (h == -1)
		return false;
	bool found = false;
	uint32_t looked = 0;
	do {
		wchar_t path[600];
		if ((fd.attrib & _A_SUBDIR) || swprintf_s(path, L"%s\\%s", m_dir, fd.name) < 0)
			continue;
		found = out.Load(path) && memcmp(out.Archives().b, archives.b, 32) == 0;
		if (found && skip) {
			--skip;
			found = false;
		}
	} while (!found && ++looked < 4096 && _wfindnext64(h, &fd) == 0);
	_findclose(h);
	return found;
}

}	// namespace srmd
