#pragma once

// What happens to a string before it goes into a demo (design F.9
// and E.12): names are checked and stay as they are, file paths lose everything outside the game's folders, texts lose
// the names of the account and of the computer.
//
// Pure: standard library types only, no allocation, no state, nothing throws. Strings are in the game's code page and
// have no terminator where a length is given.

#include <stddef.h>
#include <stdint.h>

#include "../format/SrmCodec.h"

namespace srmd {

enum
{
	kMaxTextBytes = 260		// a string of the dictionary that is no name (names: kMaxNameBytes, SrmCodec.h)
};

// Everything the rules have to know of this machine. An empty text switches its rule off.
struct SPrivacyNames
{
	char user[260];				// Core.UserName
	char computer[260];			// Core.CompName
	char app_data_root[520];	// what $app_data_root$ stands for, an absolute path
	char fs_root[520];			// $fs_root$
};

// True for cdkey, for every command whose name contains "password" or "key", and for mm_net_srv_name and mm_net_player_name, which
// come from user.ltx and from the registry: they may hold the name of another PC, or of a person, that SPrivacyNames does not know. The
// arguments and the status of such a command must be recorded as "***"; the encoder that knows the command does it.
bool SecretCommand(const char* name, size_t n);

// The two treatments. Both give the length of the result, at most cap. A result that is too long is cut and shows it
// with "...": a text loses its end, a path its beginning.
//
// Text: the account and the computer become %user% and %pc% where they stand as a whole token, that is, between
// characters that are no letters or digits, and have at least 3 characters. An absolute path inside the text is
// treated as a path, also one that begins with "//server/folder"; "http://" and the like begin none.
// 'changed' gets the number of places at which the result is another text than the input: names, whole paths, a cut end.
size_t TreatText(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap, uint32_t* changed = nullptr);
// One line of a console configuration (user.ltx): "command arguments", without its line end. The arguments of a secret
// command become "***"; in "bind_console command arguments key" that rule looks at the command inside, and the key stays.
// What stands behind "psw=", "cdkey=" and "hname=" (blanks around the '=' do not matter) becomes "***", a network address "%address%". Then
// the rules for a text.
size_t TreatConsoleLine(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap);
// The arguments of a command that somebody typed, by the same rules, but without those for a text: the dictionary has them
// (TreatByKind). In a line that begins with bind, bind_sec or bind_console everything behind the name of a secret command is
// "***", wherever that name stands; a last word that looks like the name of a key stays when another word is between them.
size_t TreatArguments(const char* name, size_t name_n, const char* args, size_t n, char* out, size_t cap);
// The two texts of a "start" without the words around them, "level/single/..." and "host/name=...": what TreatArguments makes of
// them inside of "server(...)" and "client(...)".
size_t TreatServer(const char* s, size_t n, char* out, size_t cap);
size_t TreatClient(const char* s, size_t n, char* out, size_t cap);
// A text of the 2D picture: "psw=", "cdkey=" and "hname=" as in the dictionary. One of the console, which shows the line that is typed
// behind its prompt and the commands before in its log, gets the rules of TreatArguments as a whole line. But the key of a bind is
// not shown behind a secret, because the line may still be typed. What stands behind "Unknown command: " is such a line too.
// Then the rules for a text.
size_t TreatDrawn(const SPrivacyNames& names, bool console, const char* s, size_t n, char* out, size_t cap);
// The command line of the program, or a part of it: the same without the rule for secret commands, because its first word is
// the path of the program. The engine looks for its switches anywhere in this text. So a path, a password or an address ends in
// front of a blank with a switch behind it, also in quotes or brackets, and where a '-' that could begin a switch is left out
// with one of them, or with a name, "%dash%" stands in its place.
size_t TreatCommandLine(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap);
// Path: one below the two folders becomes $app_data_root$\... or $fs_root$\..., any other absolute path the bare
// file name. What is left gets the rule for the account and the computer. A path that is not absolute keeps its folders.
size_t TreatPath(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap);
// The same without the rule for the account and the computer: for a file whose name comes from the game and not from the player.
size_t TreatKnownPath(const SPrivacyNames& names, const char* s, size_t n, char* out, size_t cap);

// A name for the dictionary kinds 1 to 10 made of any text that is not empty, with room for kMaxNameBytes: '_' stands for every character that such a
// name may not hold, and for the second of two points. Of a long one the beginning (at least 63 bytes) and the end stay, with "_-300-_" between them, the
// length that it had. Gives the length of the result.
size_t PlainName(uint8_t kind, const char* s, size_t n, char* out);

// By dictionary kind (EDictKind). In a text what stands behind "psw=", "cdkey=" and "hname=" becomes "***". False: a name outside the character set of its kind (DictNameOk, SrmCodec.h), or an
// unknown kind; nothing is stored. 'out' has room for kMaxTextBytes.
// A section, a level, a name or a module outside of it is not refused, because a record that is lost makes the ones beside it worth less: it gets
// the PlainName, and *renamed is true. Such names come from the files of a mod or from the disk. A model, a texture, a font, a sound or an effect
// with another name would only be looked for in vain.
bool TreatByKind(const SPrivacyNames& names, uint8_t kind, const char* s, size_t n, char* out, size_t& written, bool* renamed = nullptr);

}	// namespace srmd
