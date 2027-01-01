// See SrmSanitise.h.

#include "SrmSanitise.h"
#include "../format/SrmRecords.h"
#include <initializer_list>
#include <string.h>

namespace srmd {

namespace {

const char kAppData[] = "$app_data_root$";
const char kFsRoot[] = "$fs_root$";
const char kDash[] = "%dash%";
const size_t kMinAccount = 3;

// Small letters. The upper half is folded as in the code pages 1251 and 1252, where the capitals are 32 below.
unsigned char Fold(char ch)
{
	const unsigned char c = (unsigned char)ch;
	if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDF))
		return (unsigned char)(c + 32);
	return c;
}

bool IsSeparator(char c) { return c == '\\' || c == '/'; }
bool IsLetter(char c) { const unsigned char f = Fold(c); return f >= 'a' && f <= 'z'; }
bool IsWord(char c) { return IsLetter(c) || (c >= '0' && c <= '9') || (unsigned char)c >= 0x80; }
bool IsSpace(char c) { return c == ' ' || c == '\t'; }

struct SText { const char* s; size_t n; };

bool StartsWith(SText t, size_t at, const char* name, size_t length)
{
	if (length > t.n - at)
		return false;
	for (size_t i = 0; i < length; ++i) {
		if (Fold(t.s[at + i]) != Fold(name[i]) && !(IsSeparator(t.s[at + i]) && IsSeparator(name[i])))
			return false;
	}
	return true;
}

// Whether a switch of the command line could begin at this place.
bool SwitchAt(SText t, size_t i)
{
	return t.s[i] == '-' && i + 1 < t.n && !IsSpace(t.s[i + 1]) && !IsSeparator(t.s[i + 1]) && t.s[i + 1] != '"';
}

bool DashAt(SText t, size_t i) { return StartsWith(t, i, kDash, sizeof(kDash) - 1); }

// Collects the result. It is cut at the end, so the part that is thrown away has to be kept for a while; nothing
// the engine gives is longer than this.
struct SResult
{
	char s[2048];
	size_t n;
	uint32_t changed;		// places that are not as in the input
	const bool command_line;

	explicit SResult(bool command_line_) : n(0), changed(0), command_line(command_line_) {}

	void Add(const char* p, size_t count)
	{
		if (count > sizeof(s) - n)
			count = sizeof(s) - n;
		memcpy(s + n, p, count);
		n += count;
	}
	void Add(const char* p) { Add(p, strlen(p)); }

	// This part is left out here. In a command line the result shows it when a switch could be in it. True: it does.
	bool Hide(SText t)
	{
		for (size_t i = 0; command_line && i < t.n; ++i) {
			if (SwitchAt(t, i) || DashAt(t, i)) {
				Add(kDash);
				return true;
			}
		}
		return false;
	}
};

// The length of the name that stands at this place as a whole token, 0 if none does.
size_t NameAt(SText t, size_t at, const char* name)
{
	const size_t n = strlen(name);
	if (n < kMinAccount || !StartsWith(t, at, name, n))
		return 0;
	if (at && IsWord(t.s[at - 1]))
		return 0;
	return at + n == t.n || !IsWord(t.s[at + n]) ? n : 0;
}

// What stands at this place: a name, or one character. Gives its length.
size_t AddToken(const SPrivacyNames& names, SText t, size_t i, SResult& out)
{
	if (out.command_line && DashAt(t, i)) {		// "dash" may be a name
		out.Add(kDash);
		return sizeof(kDash) - 1;
	}
	size_t n = NameAt(t, i, names.user);
	if (n)
		out.Add("%user%");
	else if ((n = NameAt(t, i, names.computer)) != 0)
		out.Add("%pc%");
	else {
		out.Add(t.s + i, 1);
		return 1;
	}
	++out.changed;
	out.Hide(SText{ t.s + i, n });
	return n;
}

void AddTokens(const SPrivacyNames& names, SText t, SResult& out)
{
	for (size_t i = 0; i < t.n;)
		i += AddToken(names, t, i, out);
}

bool IsDrive(SText t, size_t at) { return t.n - at >= 3 && IsLetter(t.s[at]) && t.s[at + 1] == ':' && IsSeparator(t.s[at + 2]); }

// Characters that no path holds.
bool EndsPath(char c) { return (unsigned char)c < 32 || c == '"' || c == '<' || c == '>' || c == '|' || c == '*' || c == '?'; }

// "//server/folder", which Windows takes like "\\server\folder", with any mixture of the two separators. Texts hold "//" for other
// reasons too (a comment, an address of the web), so a server and a name have to follow, and only "file:" may stand in front.
bool IsServer(SText t, size_t at)
{
	if (t.n - at < 5 || !IsSeparator(t.s[at]) || !IsSeparator(t.s[at + 1]))
		return false;
	if (at && (IsSeparator(t.s[at - 1]) || (t.s[at - 1] == ':' && (at < 5 || !StartsWith(t, at - 5, "file:", 5)))))
		return false;
	size_t i = at + 2;
	while (i < t.n && !IsSeparator(t.s[i]) && !IsSpace(t.s[i]) && (!EndsPath(t.s[i]) || t.s[i] == '?'))		// "//?/" begins a long path
		++i;
	const size_t name = i;
	while (i < t.n && IsSeparator(t.s[i]))
		++i;
	return name > at + 2 && i > name && i < t.n && !IsSpace(t.s[i]) && !EndsPath(t.s[i]);
}

bool IsAbsolute(SText t, size_t at)
{
	if (at >= t.n)
		return false;
	return IsDrive(t, at) || (t.n - at >= 2 && t.s[at] == '\\' && t.s[at + 1] == '\\') || IsServer(t, at);
}

// The length of a folder without the separators at its end; 0 for a folder that says nothing (none, or a whole drive).
size_t FolderLength(const char* folder)
{
	size_t n = strlen(folder);
	while (n && IsSeparator(folder[n - 1]))
		--n;
	return n > 2 ? n : 0;
}

// The length of the folder if the path at this place is the folder or lies below it.
size_t FolderAt(SText t, size_t at, const char* folder)
{
	const size_t n = FolderLength(folder);
	if (!n || !StartsWith(t, at, folder, n))
		return 0;
	return at + n == t.n || IsSeparator(t.s[at + n]) || EndsPath(t.s[at + n]) || IsSpace(t.s[at + n]) ? n : 0;
}

bool HasParentStep(SText t)
{
	for (size_t i = 0; i + 1 < t.n; ++i) {
		if (t.s[i] == '.' && t.s[i + 1] == '.' && (!i || IsSeparator(t.s[i - 1])) && (i + 2 == t.n || IsSeparator(t.s[i + 2])))
			return true;
	}
	return false;
}

// No path holds a drive behind its beginning: somebody has put two paths together.
bool HoldsDrive(SText t, size_t from)
{
	for (size_t i = from; i + 1 < t.n; ++i) {
		if (t.s[i] == ':' && IsSeparator(t.s[i + 1]))
			return true;
	}
	return false;
}

// The length of the prefix for long paths at this place, 0 if there is none or nothing follows it.
size_t LongPrefixAt(SText t, size_t at) { return t.n - at > 4 && !memcmp(t.s + at, "\\\\?\\", 4) ? 4 : 0; }

// A path that begins with a game folder of this length (0: with none) and stays in it.
bool Inside(SText t, size_t inner) { return inner && !HasParentStep(t) && !HoldsDrive(t, inner); }

// t is an absolute path and nothing else.
void AddPath(const SPrivacyNames& names, SText t, SResult& out)
{
	const size_t prefix = LongPrefixAt(t, 0);
	t.s += prefix;
	t.n -= prefix;
	const size_t data = FolderAt(t, 0, names.app_data_root);
	const size_t root = FolderAt(t, 0, names.fs_root);
	const size_t inner = data > root ? data : root;
	if (Inside(t, inner)) {
		out.Add(data > root ? kAppData : kFsRoot);
		out.Hide(SText{ t.s, inner });
		size_t i = inner;
		while (i < t.n && IsSeparator(t.s[i]))
			++i;
		if (i < t.n) {
			out.Add("\\");
			AddTokens(names, SText{ t.s + i, t.n - i }, out);
		}
		return;
	}
	size_t end = t.n;
	while (end && IsSeparator(t.s[end - 1]))
		--end;
	size_t begin = end;
	while (begin && !IsSeparator(t.s[begin - 1]))
		--begin;
	if (end) {
		if (out.Hide(SText{ t.s, begin }))
			out.Add("\\");
		AddTokens(names, SText{ t.s + begin, end - begin }, out);
	}
	else
		out.Add(t.s, t.n);		// separators only
}

// Whether another path begins at next, so that the one from begin ends at end. A drive and the long prefix always
// begin one. Two backslashes may also be a separator written twice: a path outside of the game folders goes on there,
// because it is cut down to its last part, and that would be the name of a folder.
bool NextPath(SText t, size_t begin, size_t inner, size_t end, size_t next)
{
	return IsDrive(t, next) || LongPrefixAt(t, next) || (IsAbsolute(t, next) && Inside(SText{ t.s + begin, end - begin }, inner));
}

// Where the next switch of a command line begins: at the blank in front of it.
size_t SwitchFrom(SText t, size_t at)
{
	for (size_t i = at; i + 1 < t.n; ++i) {
		if (IsSpace(t.s[i]) && SwitchAt(t, i + 1))
			return i;
	}
	return t.n;
}

// Where the path that begins at this place of a text ends. In quotes the closing quote ends it. Without quotes a
// blank may belong to the path: it does when a separator follows it before the next path begins. Another path (NextPath)
// behind a character that is no letter, digit or separator ends it in both cases. A little too much text may be taken
// for a path, never too little of one. In a command line the next switch ends it too.
size_t PathEnd(const SPrivacyNames& names, SText t, size_t at, bool quoted, bool command_line)
{
	const size_t begin = at + LongPrefixAt(t, at);
	const size_t data = FolderAt(t, begin, names.app_data_root), root = FolderAt(t, begin, names.fs_root);
	const size_t inner = data > root ? data : root;
	size_t i = begin + inner;
	while (i < t.n && !(EndsPath(t.s[i]) && !(t.s[i] == '?' && i == at + 2))) {
		size_t n = NameAt(t, i, names.user);	// an account with a blank in it
		if (!n)
			n = NameAt(t, i, names.computer);
		if (n) {
			i += n;
			continue;
		}
		const size_t last = command_line && IsSpace(t.s[i]) ? SwitchFrom(t, i) : t.n;
		if (last == i)
			break;
		if (!quoted && IsSpace(t.s[i])) {
			size_t k = i;
			bool more = false;
			while (k < last && !EndsPath(t.s[k]) && !more) {
				if (!IsWord(t.s[k]) && NextPath(t, begin, inner, i, k + 1))
					break;
				more = IsSeparator(t.s[k++]);
			}
			if (!more)
				break;
			i = k;
			continue;
		}
		if (!IsWord(t.s[i]) && !IsSeparator(t.s[i]) && NextPath(t, begin, inner, i, i + 1))
			break;
		++i;
	}
	return i;
}

size_t Finish(const SResult& r, char* out, size_t cap, bool keep_end)
{
	if (r.n <= cap) {
		memcpy(out, r.s, r.n);
		return r.n;
	}
	if (cap < 3)
		return 0;
	const size_t n = cap - 3;
	if (keep_end) {
		memcpy(out, "...", 3);
		memcpy(out + 3, r.s + r.n - n, n);
	}
	else {
		memcpy(out, r.s, n);
		memcpy(out + n, "...", 3);
	}
	return cap;
}

size_t Treat(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap, bool command_line, uint32_t* changed = nullptr);

}	// namespace

bool SecretCommand(const char* name, size_t n)
{
	const SText t = { name, n };
	for (size_t i = 0; i < n; ++i) {
		if (StartsWith(t, i, "key", 3) || StartsWith(t, i, "password", 8) || StartsWith(t, i, "mm_net_srv_name", 15) || StartsWith(t, i, "mm_net_player_name", 18))
			return true;
	}
	return false;
}

size_t TreatText(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap, uint32_t* changed)
{
	return Treat(names, s, n, out, cap, false, changed);
}

namespace {

size_t Treat(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap, bool command_line, uint32_t* changed)
{
	SResult r(command_line);
	const SText t = { s, n };
	bool quoted = false;		// a path began behind a quote, and the closing one has not come yet
	for (size_t i = 0; i < n && r.n < sizeof(r.s);) {
		const bool fresh = !i || (!IsWord(s[i - 1]) && s[i - 1] != '\\');
		if (fresh && IsAbsolute(t, i)) {
			quoted = quoted || (i && s[i - 1] == '"');
			const size_t end = PathEnd(names, t, i, quoted, command_line);
			const size_t from = r.n;
			const uint32_t before = r.changed;
			AddPath(names, SText{ s + i, end - i }, r);
			r.changed = before + (r.n - from != end - i || memcmp(r.s + from, s + i, end - i) ? 1 : 0);
			i = end;
			continue;
		}
		if (s[i] == '"')
			quoted = false;
		i += AddToken(names, t, i, r);
	}
	if (changed)
		*changed = r.changed + (r.n > cap || r.n == sizeof(r.s) ? 1 : 0);
	return Finish(r, out, cap, false);
}

const char kSecret[] = "***";
const char kAddress[] = "%address%";
const char kBind[] = "bind_console";

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

// The length of an IPv4 address that stands at this place as a whole token, 0 if none does.
size_t AddressAt(SText t, size_t at)
{
	if (at && (IsWord(t.s[at - 1]) || t.s[at - 1] == '.'))
		return 0;
	size_t i = at;
	for (int part = 0; part < 4; ++part) {
		if (part && (i == t.n || t.s[i++] != '.'))
			return 0;
		unsigned value = 0;
		const size_t begin = i;
		while (i < t.n && i - begin < 3 && IsDigit(t.s[i]))
			value = value * 10 + (unsigned)(t.s[i++] - '0');
		if (i == begin || value > 255)
			return 0;
	}
	return i < t.n && (IsWord(t.s[i]) || t.s[i] == '.') ? 0 : i - at;
}

// Where the parts "psw=", "cdkey=" and "hname=" stand: in some text, in the inside of the brackets of a list, or in a line of the console.
enum class EPlace { Text, List, Line };

// Whether a '/' has "name=" behind it.
bool PartAt(SText t, size_t at)
{
	size_t i = ++at;
	while (i < t.n && IsWord(t.s[i]))
		++i;
	const bool name = i > at;
	while (i < t.n && IsSpace(t.s[i]))
		++i;
	return name && i < t.n && t.s[i] == '=';
}

// The secret ends where the engine ends it (Level_start.cpp), at the next '/'. Without one the last ')' closes the list;
// too much may be left out here, never too little. In a line of the console that ')' needs a blank, the cursor or the end of the
// line behind it, else the secret goes on to the end. Where no bracket is open ('open') only another part ends it there.
// One case is accepted: a line that is still being typed, with a password that has ") " in it. Until its closing bracket is there, what follows
// looks like the key of "bind_console start client(...) kF9", and is shown.
size_t SecretEnd(SText t, size_t at, EPlace place, bool open)
{
	const bool line = place == EPlace::Line;
	size_t close = t.n;
	for (size_t i = at; i < t.n; ++i) {
		if (t.s[i] == '/' && (!line || open || PartAt(t, i)))
			return i;
		if (t.s[i] != ')' || place == EPlace::List || (line && !open))
			continue;
		const bool ends = i + 1 == t.n || IsSpace(t.s[i + 1]) || (t.s[i + 1] == '|' && i + 2 == t.n);
		close = !line || ends ? i : t.n;
	}
	return close;
}

// The length of "psw=", "cdkey=" or "hname=" at this place, with the blanks in front of the '='; 0 if none stands there. The last is the name of a
// server: the menu for multiplayer puts the value of mm_net_srv_name there.
size_t SecretAt(SText t, size_t at)
{
	size_t i = at;
	for (const char* const name : { "psw", "cdkey", "hname" })
		if (i == at && StartsWith(t, at, name, strlen(name)))
			i += strlen(name);
	if (i == at)
		return 0;
	while (i < t.n && IsSpace(t.s[i]))
		++i;
	return i < t.n && t.s[i] == '=' ? i + 1 - at : 0;
}

// The host of a connection, up to 'last' or the end of its part. Gives its length.
size_t AddHost(SText t, size_t at, size_t last, SResult& out)
{
	static const char here[] = "localhost";
	size_t end = at;
	while (end < last && t.s[end] != '/' && t.s[end] != ')')
		++end;
	const SText host = { t.s + at, end - at };
	if (host.n == sizeof(here) - 1 && StartsWith(host, 0, here, host.n))
		out.Add(host.s, host.n);
	else if (host.n) {
		out.Add(kAddress);
		out.Hide(host);
	}
	return host.n;
}

// 'addresses': also those of the network. Only what begins in front of 'shown' is written, but the end of a secret is looked for in
// the whole text. True: a secret reaches 'shown', so what follows there may be a part of it.
bool AddArguments(SText t, size_t shown, EPlace place, SResult& out, bool addresses = true)
{
	static const char client[] = "client(";
	bool open = false, reached = false;
	for (size_t i = 0; i < shown;) {
		size_t n = addresses ? AddressAt(t, i) : 0;
		if (n)
			out.Add(kAddress);
		else if ((n = SecretAt(t, i)) != 0) {
			out.Add(t.s + i, n);
			out.Add(kSecret);
			const size_t from = i + n, end = SecretEnd(SText{ t.s, out.command_line ? SwitchFrom(t, from) : t.n }, from, place, open);
			out.Hide(SText{ t.s + from, end - from });
			n = end - i;
			reached = end >= shown;
		}
		else if (addresses && StartsWith(t, i, client, 7)) {		// the host to connect to
			out.Add(t.s + i, 7);
			n = 7 + AddHost(t, i + 7, out.command_line ? SwitchFrom(t, i + 7) : shown, out);
			open = true;
		}
		else {
			if (t.s[i] == '(' || t.s[i] == ')')
				open = t.s[i] == '(';
			out.Add(t.s + i, n = 1);
		}
		i += n;
	}
	return reached;
}

// The end of what may be shown of a word that is the name of a secret command, 0 if it is none. Behind such a name with a '='
// the value begins at once, and the end is behind the '='. The parts "psw=", "cdkey=" and "hname=" are left to AddArguments, and in a
// list in brackets a value is no command: "client(x/name=monkey)".
size_t SecretWord(SText t, size_t begin, size_t end)
{
	size_t shown = 0;
	bool list = false, value = false;
	for (size_t from = begin, i = begin; i <= end; ++i) {
		const char c = i < end ? t.s[i] : '/';
		if (c != '=' && c != '/' && c != '(')
			continue;
		list = list || c == '(';
		if (c == '=') {
			size_t at = from;
			while (at < i && !(SecretAt(t, at) && at + SecretAt(t, at) == i + 1))
				++at;
			if (at < i) {
				while (i < end && t.s[i] != '/')
					++i;
				from = i + 1;
				value = false;
				continue;
			}
		}
		if (SecretCommand(t.s + from, i - from) && !(value && list)) {
			if (c == '=')
				return i + 1;
			shown = end;
		}
		value = c == '=';
		from = i + 1;
	}
	return shown;
}

void AddCommand(SText t, SResult& out)
{
	for (;;) {
		size_t begin = 0;
		while (begin < t.n && IsSpace(t.s[begin]))
			++begin;
		size_t end = begin;
		while (end < t.n && !IsSpace(t.s[end]))
			++end;
		if (const size_t shown = SecretWord(t, begin, end)) {
			if (AddArguments(t, shown, EPlace::Line, out))
				return;
			if (shown < end)
				out.Add(kSecret);
			else if (end < t.n) {
				out.Add(" ");
				out.Add(kSecret);
			}
			return;
		}
		if (end == t.n || end - begin != sizeof(kBind) - 1 || !StartsWith(t, begin, kBind, sizeof(kBind) - 1)) {
			AddArguments(t, t.n, EPlace::Line, out);
			return;
		}
		// The command inside, from the blank on.
		out.Add(t.s, end + 1);
		t.s += end + 1;
		t.n -= end + 1;
	}
}

// The next word at or behind a place: where it begins, and its end; both are the end of the text when there is none.
size_t WordAt(SText t, size_t at, size_t& end)
{
	while (at < t.n && IsSpace(t.s[at]))
		++at;
	for (end = at; end < t.n && !IsSpace(t.s[end]);)
		++end;
	return at;
}

// Whether a word has the form that the engine's names of keys have (xr_level_controller.cpp): "kF9", "mouse1".
bool KeyName(SText word)
{
	if (word.n < 2 || word.n > 16 || !(StartsWith(word, 0, "k", 1) || StartsWith(word, 0, "mouse", 5)))
		return false;
	for (size_t i = 0; i < word.n; ++i)
		if (!IsWord(word.s[i]) || (unsigned char)word.s[i] >= 0x80)
			return false;
	return true;
}

// Whether nothing but blanks stands between "psw=", "cdkey=" or "hname=" and this place.
bool BehindSecret(SText t, size_t at)
{
	while (at && IsSpace(t.s[at - 1]))
		--at;
	for (size_t i = 0; i < at; ++i)
		if (const size_t n = SecretAt(t, i))
			if (i + n == at)
				return true;
	return false;
}

// A line that somebody typed. In a bind its words may stand in any order, or its key may be missing: the engine refuses such a
// line, but only behind the record of it. So nothing behind the name of a secret command is shown but the key at the end, and
// without 'show_key' not even that: in a line that is still being typed the last word may be a part of the secret.
void AddTyped(const char* s, size_t n, bool show_key, SResult& r)
{
	const SText t = { s, n };
	size_t end = 0;
	const size_t first = WordAt(t, 0, end);
	const SText command = { s + first, end - first };
	const auto is = [&](const char* name) { return command.n == strlen(name) && StartsWith(command, 0, name, command.n); };
	if (!is(kBind) && !is("bind") && !is("bind_sec")) {
		AddCommand(t, r);
		return;
	}
	size_t last = n;
	while (last && IsSpace(s[last - 1]))
		--last;
	const size_t text = last;
	while (last && !IsSpace(s[last - 1]))
		--last;
	const bool key = show_key && last >= end && KeyName(SText{ s + last, text - last }) && !BehindSecret(t, last);
	for (size_t at = WordAt(t, end, end); at < n; at = WordAt(t, end, end)) {
		const size_t shown = SecretWord(t, at, end);
		if (!shown)
			continue;
		const bool inside = AddArguments(t, shown, EPlace::Line, r);
		if (shown < text) {
			if (!inside) {
				if (shown == end)
					r.Add(" ");
				r.Add(kSecret);
			}
			size_t next = 0;
			if (key && (shown < end || WordAt(t, end, next) < last)) {
				r.Add(" ");
				r.Add(s + last, text - last);
			}
		}
		return;
	}
	const size_t split = key ? last : n;
	if (AddArguments(SText{ s, split }, split, EPlace::Line, r) && key)
		r.Add(" ");
	AddArguments(SText{ s + split, n - split }, n - split, EPlace::Line, r);
}

// A line of a console configuration, without the rules for a text.
void AddLine(const char* s, size_t n, SResult& r)
{
	const SText t = { s, n };
	size_t first = 0;
	while (first < n && IsSpace(s[first]))
		++first;
	// A bind ends with its key, behind the last blank (ConsoleBindCmds::save), and it may be empty.
	size_t key = n;
	if (n - first > sizeof(kBind) - 1 && StartsWith(t, first, kBind, sizeof(kBind) - 1) && IsSpace(s[first + sizeof(kBind) - 1])) {
		while (!IsSpace(s[key - 1]))
			--key;
		--key;
		if (key < first + sizeof(kBind))
			key = n;			// no command between them
	}
	AddCommand(SText{ s, key }, r);
	AddArguments(SText{ s + key, n - key }, n - key, EPlace::Line, r);
}

}	// namespace

size_t TreatConsoleLine(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap)
{
	SResult r(false);
	AddLine(s, n, r);
	return TreatText(names, r.s, r.n, out, cap);
}

size_t TreatArguments(const char* name, size_t name_n, const char* args, size_t n, char* out, size_t cap)
{
	SResult line(false), r(false);
	line.Add(name, name_n);
	line.Add(" ");
	line.Add(args, n);
	AddTyped(line.s, line.n, true, r);
	const size_t from = name_n + 1 < r.n ? name_n + 1 : r.n, length = r.n - from < cap ? r.n - from : cap;
	memcpy(out, r.s + from, length);
	return length;
}

namespace {

size_t Copy(const SResult& r, char* out, size_t cap)
{
	const size_t n = r.n < cap ? r.n : cap;
	memcpy(out, r.s, n);
	return n;
}

}	// namespace

size_t TreatServer(const char* s, size_t n, char* out, size_t cap)
{
	SResult r(false);
	AddArguments(SText{ s, n }, n, EPlace::List, r);
	return Copy(r, out, cap);
}

size_t TreatClient(const char* s, size_t n, char* out, size_t cap)
{
	SResult r(false);
	const SText t = { s, n };
	const size_t host = AddHost(t, 0, n, r);
	AddArguments(SText{ s + host, n - host }, n - host, EPlace::List, r);
	return Copy(r, out, cap);
}

size_t TreatDrawn(const SPrivacyNames& names, bool console, const char* s, size_t n, char* out, size_t cap)
{
	static const char prompt[] = ">>> ", unknown[] = "Unknown command: ";		// XR_IOConsole.cpp; the second repeats a typed word
	SResult r(false);
	if (console) {
		const SText t = { s, n };
		const size_t from = StartsWith(t, 0, prompt, sizeof(prompt) - 1) ? sizeof(prompt) - 1 : StartsWith(t, 0, unknown, sizeof(unknown) - 1) ? sizeof(unknown) - 1 : 0;
		r.Add(s, from);
		AddTyped(s + from, n - from, false, r);
	}
	else
		AddArguments(SText{ s, n }, n, EPlace::Text, r, false);
	return TreatText(names, r.s, r.n, out, cap);
}

size_t TreatCommandLine(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap)
{
	SResult r(true);
	AddArguments(SText{ s, n }, n, EPlace::Text, r);
	return Treat(names, r.s, r.n, out, cap, true);
}

size_t TreatPath(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap)
{
	SResult r(false);
	const SText t = { s, n };
	if (IsAbsolute(t, 0))
		AddPath(names, t, r);
	else {
		// An alias in front is a word of the engine, not of the player.
		size_t i = 0;
		if (StartsWith(t, 0, kAppData, sizeof(kAppData) - 1))
			i = sizeof(kAppData) - 1;
		else if (StartsWith(t, 0, kFsRoot, sizeof(kFsRoot) - 1))
			i = sizeof(kFsRoot) - 1;
		r.Add(s, i);
		AddTokens(names, SText{ s + i, n - i }, r);
	}
	return Finish(r, out, cap, true);
}

size_t TreatKnownPath(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap)
{
	SPrivacyNames folders = names;
	folders.user[0] = folders.computer[0] = 0;
	return TreatPath(folders, s, n, out, cap);
}

size_t PlainName(uint8_t kind, const char* s, size_t n, char* out)
{
	const size_t kEnd = 24;
	size_t length = 0;
	const auto add = [&](const char* p, size_t count) {
		for (size_t i = 0; i < count; ++i, ++length) {
			const bool good = DictCharOk(kind, p[i]) && !(!length && IsSeparator(p[i])) && !(p[i] == '.' && length && out[length - 1] == '.');
			out[length] = good ? p[i] : '_';
		}
	};
	if (n <= (size_t)kMaxNameBytes) {
		add(s, n);
		return length;
	}
	char mark[32] = "_-";
	size_t at = 2, digits = 1;
	for (size_t v = n; v >= 10; v /= 10)
		++digits;
	size_t v = n;
	for (size_t i = digits; i--; v /= 10)
		mark[at + i] = char('0' + v % 10);
	at += digits;
	memcpy(mark + at, "-_", 2);
	at += 2;
	add(s, (size_t)kMaxNameBytes - kEnd - at);
	add(mark, at);
	add(s + n - kEnd, kEnd);
	return length;
}

bool TreatByKind(const SPrivacyNames& names, uint8_t kind, const char* s, size_t n, char* out, size_t& written, bool* renamed)
{
	written = 0;
	if (renamed)
		*renamed = false;
	if (kind >= DK_VISUAL && kind <= DK_MODULE) {
		if (!DictNameOk(kind, s, n)) {
			if (!n || (kind != DK_SECTION && kind != DK_LEVEL && kind != DK_NAME && kind != DK_MODULE))
				return false;
			written = PlainName(kind, s, n, out);
			if (renamed)
				*renamed = true;
			return true;
		}
		memcpy(out, s, n);
		written = n;
		return true;
	}
	if (kind == DK_FILE)
		written = TreatPath(names, s, n, out, kMaxTextBytes);
	else if (kind == DK_TEXT || kind == DK_SAVE) {
		SResult r(false);
		AddArguments(SText{ s, n }, n, EPlace::Text, r, false);
		written = TreatText(names, r.s, r.n, out, kMaxTextBytes);
	}
	else
		return false;
	return true;
}

}	// namespace srmd
