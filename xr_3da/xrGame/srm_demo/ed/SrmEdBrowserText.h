#pragma once

// Texts of the demo browser (design H.1) that need no engine: the levels
// of a demo, for the eye and for the test of what is installed, which file names are demo names already, and what is
// said of TAS before a check.
//
// Pure: standard library only, nothing throws, no allocation. A worker thread uses it.

#include <string.h>

namespace srmd { namespace ed {

// Filled with zeros it is empty.
struct SLevelNames
{
	char	shown[1024];		// "l01_escape > l02_garbage"; with more than fits it ends in " > ..."
	char	distinct[2048];		// every level once, one text behind the other, an empty one ends the list
	bool	full;				// 'shown' is closed with " > ..."
};

// The next level segment of the time line. Both texts hold whole names only. What does not fit into 'distinct' (some
// hundred levels, no honest demo) is left out.
inline void AddLevel(SLevelNames& n, const char* level)
{
	static const char more[] = " > ...";
	const size_t length = strlen(level);
	if (!length)
		return;
	if (!n.full)
	{
		const size_t used = strlen(n.shown), gap = used ? 3 : 0;
		// Behind every name there is room left for the mark.
		n.full = used + gap + length + sizeof(more) > sizeof(n.shown);
		if (n.full)
			memcpy(n.shown + used, more, sizeof(more));
		else
		{
			memcpy(n.shown + used, " > ", gap);
			memcpy(n.shown + used + gap, level, length + 1);
		}
	}
	char* p = n.distinct;
	for (; *p; p += strlen(p) + 1)
		if (!strcmp(p, level))
			return;
	const size_t at = p - n.distinct;
	if (at + length + 2 > sizeof(n.distinct))
		return;
	memcpy(p, level, length + 1);
	p[length + 1] = 0;
}

// True for a name that has only the characters of a demo name (D.6), whatever its length.
inline bool PlainName(const char* name)
{
	return name[0] && !name[strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-")];
}

// used: the file names a TAS tool that was used; capable: its build has them; whole: the file's end was read, so that no
// use can be missing. Only then "not used" is said.
inline const char* TasLine(bool used, bool capable, bool whole)
{
	return used ? "TAS: used" : !capable ? "TAS: none named in the file" : whole ? "TAS: built in, not used" : "TAS: built in";
}

}}
