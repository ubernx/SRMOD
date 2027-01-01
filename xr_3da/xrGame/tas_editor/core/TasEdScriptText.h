#pragma once

// Reading values out of the bytes of a script file without the engine (spec 10.2). Definitions are
// in TasEdScriptText.inl.

#include <string>

namespace tased {

// The [script_stats] value as the replayer's line stage would read it: the text after the first '='
// of the last line with that key (key compared trimmed and lower case), its "//" tail comment
// removed, trimmed, and one pair of surrounding quotes removed as the line stage does for every key
// it reads. FALSE when the section has no such key.
bool FindStatsValue(const std::string& file_bytes, const char* key, std::string& out_value);

}
