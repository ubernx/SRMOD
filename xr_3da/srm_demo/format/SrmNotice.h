#pragma once

// What a player is told about the encrypted part of a demo, and the version of what he is told (HEAD tag 14). The main menu,
// the console and the info text of a demo print these lines, so they say the same.
//
// Pure: standard library only.

#include <stdint.h>

namespace srmd {

// Raise it when a demo holds more than the player was told: no take starts by itself until he has accepted the new text.
enum { kPrivacyVersion = 2 };

inline bool ConsentGiven(uint32_t version_shown) { return version_shown >= kPrivacyVersion; }

enum
{
	kNoticeLines = 7,		// of the console; on the picture they are one text, broken to its width
	kNoticeFacts = 5		// of them, from the first on: what holds for a demo that exists already
};

// test_key: the part is sealed for the development key (SrmSeal.h), so it is no secret of the moderators. The words do not say
// "this build": the info text prints them about a file, which may come from another build.
inline const char* NoticeLine(uint32_t i, bool test_key)
{
	static const char* const test = "DEMOS OF A TEST BUILD HOLD AN ENCRYPTED PART. ITS KEY IS NOT SECRET.";
	static const char* const line[kNoticeLines] = {
		"DEMOS NOW HOLD AN ENCRYPTED PART. ONLY THE MODERATORS CAN READ IT, YOU CANNOT.",
		"IT HOLDS YOUR SETTINGS AND KEY BINDS, NAMES AND HASHES OF GAME FILES, THE CONFIGURATION,",
		"THE TEXT OF CHANGED CONFIG, XML AND SCRIPT FILES, VALUES OF THE GAME, ITS PROGRAM IN MEMORY",
		"AND PC DATA. CONFIG VALUES AND NAMES IN ARCHIVES ARE NOT MASKED: KEEP NOTHING PRIVATE THERE.",
		"WHOEVER GETS THE DEMO GETS THIS PART.",
		"DO NOT RECORD OR SHARE IF YOU DO NOT WANT THAT.",
		"TO ACCEPT: SRM_DEMOS_RECORD 1 OR SRM_DEMOS_ACCEPT. TO HIDE: SRM_DEMOS_AUTORECORD 0"
	};
	if (test_key && !i)
		return test;
	return i < kNoticeLines ? line[i] : "";
}

}	// namespace srmd
