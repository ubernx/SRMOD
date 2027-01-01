#pragma once

// The demo that another program names for the game it starts (-srm_demo): the environment variable SRM_DEMO_PATH. The
// rule for its text; pure. The game reads the variable once at its start and takes it away (SrmDemoConsole.cpp).

#include <stddef.h>
#include <wchar.h>

namespace srmd {

const wchar_t* const kStartVariable = L"SRM_DEMO_PATH";
const size_t kStartPathCap = 512;		// with the zero; the player of the demos takes no longer one

// An absolute path of a drive that ends in ".srdm". n: characters without the zero. Whether there is such a file is asked
// by whoever opens it.
inline bool StartPathGood(const wchar_t* s, size_t n)
{
	static const wchar_t kEnd[] = L".srdm";
	const size_t end = sizeof(kEnd) / sizeof(kEnd[0]) - 1;
	if (n < 3 + 1 + end || n >= kStartPathCap)
		return false;
	const wchar_t drive = wchar_t(s[0] | 0x20);
	if (drive < L'a' || drive > L'z' || s[1] != L':' || s[2] != L'\\')
		return false;
	for (size_t i = 2; i < n; ++i)
		if (s[i] < 32 || wcschr(L"/:*?\"<>|", s[i]))
			return false;
	return s[n - end - 1] != L'\\' && _wcsnicmp(s + n - end, kEnd, end) == 0;
}

}	// namespace srmd
