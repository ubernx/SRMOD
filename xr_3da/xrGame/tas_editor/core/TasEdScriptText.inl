// Definitions of core/TasEdScriptText.h.

#include <string>
#include "TasEdScriptText.h"

namespace tased {

namespace script_text_detail {

inline std::string trim(const std::string& value)
{
	std::string::size_type begin = 0, end = value.size();
	while (begin < end && (value[begin] == ' ' || value[begin] == '\t' || value[begin] == '\r' || value[begin] == '\n')) ++begin;
	while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t' || value[end - 1] == '\r' || value[end - 1] == '\n')) --end;
	return value.substr(begin, end - begin);
}

inline std::string lower(std::string value)
{
	for (std::string::size_type i = 0; i < value.size(); ++i)
		if (value[i] >= 'A' && value[i] <= 'Z') value[i] = (char)(value[i] - 'A' + 'a');
	return value;
}

}

// The line stage of tasg::ParseScriptText: reading stops at the first 0x1A, CR LF is one line end,
// a line ends at its first 0x00 byte, lines are trimmed, "[name]" opens a section.
bool FindStatsValue(const std::string& file_bytes, const char* key, std::string& out_value)
{
	using namespace script_text_detail;
	out_value.clear();
	const std::string wanted = lower(trim(key ? key : ""));
	bool found = false;
	std::string section;
	std::string::size_type begin = 0;
	std::string::size_type limit = file_bytes.find('\x1A');
	if (limit == std::string::npos) limit = file_bytes.size();
	while (begin < limit) {
		std::string::size_type end = file_bytes.find('\n', begin);
		if (end == std::string::npos || end > limit) end = limit;
		std::string raw = file_bytes.substr(begin, end - begin);
		begin = end + 1;
		const std::string::size_type nul = raw.find('\0');
		if (nul != std::string::npos) raw.erase(nul);
		const std::string line = trim(raw);
		if (line.empty()) continue;
		if (line[0] == '[' && line[line.size() - 1] == ']') {
			section = lower(trim(line.substr(1, line.size() - 2)));
			continue;
		}
		if (section != "script_stats") continue;
		const std::string::size_type eq = line.find('=');
		if (eq == std::string::npos) continue;
		if (lower(trim(line.substr(0, eq))) != wanted) continue;
		std::string value = trim(line.substr(eq + 1));
		const std::string::size_type comment = value.find("//");
		if (comment != std::string::npos) value.erase(comment);
		value = trim(value);
		if (value.size() >= 2 && value[0] == '"' && value[value.size() - 1] == '"')
			value = trim(value.substr(1, value.size() - 2));
		out_value = value;
		found = true;
	}
	return found;
}

}
