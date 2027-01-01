// Definitions of TasEdDocument.h. Compiled once per program: by the game module through
// TasEdFrontendUnit.cpp, by a standalone tool through its only source file.

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include "TasEdDocument.h"
#include "TasEdStartWorld.h"

namespace tased {

namespace doc_detail {

const char* const kHoldNames[16] = { "crouch", "moveleft", "moveright", "forward", "back", "walk", "left", "right", "up", "down",
	"leanleft", "leanright", "fire", "zoom", "jump", "autosprint" };
const char* const kHeaderKeys[5] = { "script_type", "level_name", "start_zone", "save_name", "autostart" };

inline bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
inline bool is_blank(char c) { return c == ' ' || c == '\t'; }

inline std::string trim(const std::string& s) { return tasg::detail::trim_copy(s); }
inline std::string lower(const std::string& s) { return tasg::detail::lower_copy(s); }

inline bool is_header(const std::string& trimmed) { return !trimmed.empty() && trimmed[0] == '[' && trimmed[trimmed.size() - 1] == ']'; }

inline int section_code(const std::string& name)
{
	if (name == "script_stats") return 1;
	if (name == "script_event") return 2;
	if (name == "editor") return 3;
	return 0;
}

inline bool is_comment(const std::string& trimmed)
{
	return !trimmed.empty() && (trimmed[0] == ';' || (trimmed.size() >= 2 && trimmed[0] == '/' && trimmed[1] == '/'));
}

inline EItemKind item_kind(tasg::ETokenKind k)
{
	switch (k) {
	case tasg::eTokHold: return eItemHold;
	case tasg::eTokPulse: return eItemPulse;
	case tasg::eTokFunction: return eItemFunction;
	case tasg::eTokWait: return eItemWait;
	case tasg::eTokInclude: return eItemInclude;
	case tasg::eTokConsole: return eItemConsole;
	default: return eItemRaw;
	}
}

// What the replayer sees of each line: the text up to the first 0x1A of the file (later lines are
// gone) and up to the first 0x00 of the line.
struct SLineView { std::string text; bool dead; };

inline void line_views(const SDocument& doc, std::vector<SLineView>& out, bool& has_ctrl_z, bool& has_nul)
{
	out.clear();
	has_ctrl_z = has_nul = false;
	bool dead = false;
	for (size_t i = 0; i < doc.lines.size(); ++i) {
		SLineView v;
		v.dead = dead;
		if (!dead) {
			v.text = doc.lines[i].raw;
			const std::string::size_type z = v.text.find('\x1A');
			if (z != std::string::npos) { v.text.erase(z); dead = true; has_ctrl_z = true; }
			const std::string::size_type n = v.text.find('\0');
			if (n != std::string::npos) { v.text.erase(n); has_nul = true; }
		}
		out.push_back(v);
	}
}

inline void split_lines(const std::string& bytes, std::vector<SLine>& out)
{
	out.clear();
	std::string::size_type b = 0;
	while (b < bytes.size()) {
		const std::string::size_type e = bytes.find('\n', b);
		SLine line;
		line.section = 0;
		if (e == std::string::npos) {
			line.raw = bytes.substr(b);
			b = bytes.size();
		}
		else {
			if (e > b && bytes[e - 1] == '\r') { line.raw = bytes.substr(b, e - 1 - b); line.eol = "\r\n"; }
			else { line.raw = bytes.substr(b, e - b); line.eol = "\n"; }
			b = e + 1;
		}
		out.push_back(line);
	}
}

// The value span of "key = value // comment": after '=' and its blanks, before "//" and the blanks before it.
inline void value_span(const std::string& text, std::string::size_type eq, std::string::size_type& vb, std::string::size_type& ve)
{
	vb = eq + 1;
	while (vb < text.size() && is_space(text[vb])) ++vb;
	ve = text.find("//", vb);
	if (ve == std::string::npos) ve = text.size();
	while (ve > vb && is_space(text[ve - 1])) --ve;
}

// Rebuilds everything but the lines. FALSE when the text is not an accepted script.
inline bool analyse(SDocument& doc)
{
	const std::string bytes = WriteScript(doc);
	doc.items.clear();
	doc.editor.clear();
	doc.read_only = false;
	doc.read_only_reason.clear();
	SHeader& h = doc.header;
	h.script_type.clear(); h.level_name.clear(); h.start_zone_text.clear(); h.save_name.clear();
	h.has_start_zone = false; h.start_zone = tasg::detail::empty_zone(); h.autostart = true;

	int crlf = 0, lf = 0;
	for (size_t i = 0; i < doc.lines.size(); ++i) {
		if (doc.lines[i].eol == "\r\n") ++crlf;
		else if (doc.lines[i].eol == "\n") ++lf;
	}
	doc.default_eol = lf > crlf ? "\n" : "\r\n";

	std::vector<SLineView> views;
	bool has_ctrl_z = false, has_nul = false;
	line_views(doc, views, has_ctrl_z, has_nul);

	int section = 0;
	for (size_t i = 0; i < doc.lines.size(); ++i) {
		SLine& line = doc.lines[i];
		if (views[i].dead) { line.section = 0; continue; }
		const std::string& text = views[i].text;
		const std::string t = trim(text);
		if (is_header(t)) {
			section = section_code(lower(trim(t.substr(1, t.size() - 2))));
			line.section = section;
			continue;
		}
		line.section = section;
		if (t.empty()) continue;
		if (section == 2) {
			if (is_comment(t)) continue;
			std::string::size_type b = 0;
			for (;;) {
				std::string::size_type e = text.find(';', b);
				const std::string::size_type piece_end = e == std::string::npos ? text.size() : e;
				std::string::size_type tb = b, te = piece_end;
				while (tb < te && is_space(text[tb])) ++tb;
				while (te > tb && is_space(text[te - 1])) --te;
				if (te > tb) {
					SItem item;
					item.info = tasg::Classify(text.substr(tb, te - tb));
					item.kind = item_kind(item.info.kind);
					item.line = (int)i;
					item.begin = (int)tb;
					item.end = (int)te;
					doc.items.push_back(item);
				}
				if (e == std::string::npos) break;
				b = e + 1;
			}
		}
		else if (section == 1 || section == 3) {
			const std::string::size_type eq = t.find('=');
			if (eq == std::string::npos) continue;
			if (section == 3) {
				doc.editor.push_back(std::make_pair(trim(t.substr(0, eq)), trim(t.substr(eq + 1))));
				continue;
			}
			const std::string key = lower(trim(t.substr(0, eq)));
			std::string::size_type vb, ve;
			value_span(t, eq, vb, ve);
			const std::string value = t.substr(vb, ve - vb);
			if (key == "script_type") h.script_type = lower(tasg::detail::strip_quotes(value));
			else if (key == "level_name") h.level_name = tasg::detail::strip_quotes(value);
			else if (key == "start_zone") h.start_zone_text = value;
			else if (key == "save_name") h.save_name = tasg::detail::strip_quotes(value);
			else if (key == "autostart") h.autostart = lower(tasg::detail::strip_quotes(value)) != "off";
		}
	}

	tasg::SParsedFile parsed;
	tasg::ParseScriptText(bytes, "", parsed);
	h.has_start_zone = parsed.header.has_start_zone;
	h.start_zone = parsed.header.start_zone;

	if (!parsed.accepted) {
		doc.read_only = true;
		doc.read_only_reason = "not a script: " + parsed.reject_reason;
		return false;
	}

	// Self-verification: the item spans must be the replayer's tokens, in the replayer's order. The
	// classification is no second check: item.info is Classify of the same text, so it agrees whenever
	// the texts do; comparing the fields only catches a later change of this function that stores
	// something other than Classify of the span.
	std::vector<std::string> tokens;
	tasg::SplitTokens(parsed.event_source, tokens);
	bool same = tokens.size() == doc.items.size();
	for (size_t i = 0; same && i < tokens.size(); ++i) {
		const SItem& it = doc.items[i];
		const std::string span = doc.lines[it.line].raw.substr(it.begin, it.end - it.begin);
		const tasg::STokenInfo again = tasg::Classify(tokens[i]);
		same = span == tokens[i] && again.kind == it.info.kind && again.opcode == it.info.opcode && again.hold_on == it.info.hold_on
			&& tasg::detail::float_bits(again.value) == tasg::detail::float_bits(it.info.value) && again.name == it.info.name;
	}
	if (has_ctrl_z) { doc.read_only = true; doc.read_only_reason = "the file holds a 0x1A byte, the replayer stops reading there"; }
	else if (has_nul) { doc.read_only = true; doc.read_only_reason = "the file holds a 0x00 byte, the replayer ends the line there"; }
	else if (!same) { doc.read_only = true; doc.read_only_reason = "the items do not match the replayer's tokens"; }
	return true;
}

inline bool item_last_on_line(const SDocument& doc, int i) { return i + 1 >= (int)doc.items.size() || doc.items[i + 1].line != doc.items[i].line; }
inline bool item_first_on_line(const SDocument& doc, int i) { return i == 0 || doc.items[i - 1].line != doc.items[i].line; }

inline int first_event_header(const SDocument& doc)
{
	for (size_t i = 0; i < doc.lines.size(); ++i)
		if (doc.lines[i].section == 2 && is_header(trim(doc.lines[i].raw))) return (int)i;
	return -1;
}

inline std::string item_text(const SDocument& doc, int i)
{
	const SItem& it = doc.items[i];
	return doc.lines[it.line].raw.substr(it.begin, it.end - it.begin);
}

// ---- primitive changes of the lines; every caller analyses afterwards ----

inline void insert_line(SDocument& doc, int index, const std::string& raw)
{
	SLine line;
	line.raw = raw;
	line.section = 0;
	line.eol = doc.default_eol;
	if (index >= (int)doc.lines.size() && !doc.lines.empty() && doc.lines.back().eol.empty()) {
		doc.lines.back().eol = doc.default_eol;
		line.eol.clear();
	}
	if (index > (int)doc.lines.size()) index = (int)doc.lines.size();
	doc.lines.insert(doc.lines.begin() + index, line);
}

inline void erase_line(SDocument& doc, int index)
{
	const bool last_without_eol = index == (int)doc.lines.size() - 1 && doc.lines[index].eol.empty();
	doc.lines.erase(doc.lines.begin() + index);
	if (last_without_eol && !doc.lines.empty()) doc.lines.back().eol.clear();
}

inline void insert_before_item(SDocument& doc, int i, const std::string& token)
{
	const SItem& it = doc.items[i];
	doc.lines[it.line].raw.insert(it.begin, token + "; ");
}

inline void insert_after_item(SDocument& doc, int i, const std::string& token)
{
	const SItem& it = doc.items[i];
	doc.lines[it.line].raw.insert(it.end, "; " + token);
}

inline void replace_item(SDocument& doc, int i, const std::string& token)
{
	const SItem& it = doc.items[i];
	doc.lines[it.line].raw.replace(it.begin, it.end - it.begin, token);
}

// Removes the token and one neighbouring separator; a line left empty goes. Between two tokens the
// wider separator goes, so that a token put in with "; " after an item ("a; t;b") or before one
// ("a;t; b") comes out again without a trace.
inline void delete_item(SDocument& doc, int i)
{
	const SItem it = doc.items[i];
	std::string& raw = doc.lines[it.line].raw;
	std::string::size_type b = it.begin, e = it.end;
	std::string::size_type j = e;
	while (j < raw.size() && is_blank(raw[j])) ++j;
	std::string::size_type q = b;
	while (q > 0 && is_blank(raw[q - 1])) --q;
	const bool separator_before = q > 0 && raw[q - 1] == ';';
	if (j < raw.size() && raw[j] == ';') {
		std::string::size_type k = j + 1;
		while (k < raw.size() && is_blank(raw[k])) ++k;
		if (separator_before && k < raw.size() && k - e < b - (q - 1)) raw.erase(q - 1, e - (q - 1));
		else {
			raw.erase(b, (k < raw.size() ? k : j + 1) - b);
			if (trim(raw.substr(b)).empty()) {
				std::string::size_type p = b;
				while (p > 0 && is_blank(raw[p - 1])) --p;
				raw.erase(p);
			}
		}
	}
	else {
		std::string::size_type p = b;
		while (p > 0 && is_blank(raw[p - 1])) --p;
		if (p > 0 && raw[p - 1] == ';') b = p - 1;
		raw.erase(b, e - b);
	}
	if (trim(raw).empty()) erase_line(doc, it.line);
}

// Puts token text after the last token of node a: a new line when that token ends its line (or the
// node is node 0 without tokens), else "; text" right after it.
inline bool insert_after_node(SDocument& doc, const std::vector<SNode>& nodes, int a, const std::string& text, bool new_line)
{
	const SNode& n = nodes[a];
	const int last = n.end_item > n.first_item ? n.end_item - 1 : n.wait_item;
	if (last < 0) {
		if (!new_line && !doc.items.empty()) { insert_before_item(doc, 0, text); return true; }
		const int header = first_event_header(doc);
		if (header < 0) return false;
		insert_line(doc, header + 1, text);
		return true;
	}
	if (new_line && item_last_on_line(doc, last)) insert_line(doc, doc.items[last].line + 1, text);
	else insert_after_item(doc, last, text);
	return true;
}

// Puts a token before every other item of node a (after the wait).
inline bool insert_front_of_node(SDocument& doc, const std::vector<SNode>& nodes, int a, const std::string& text)
{
	const SNode& n = nodes[a];
	if (n.end_item > n.first_item) { insert_before_item(doc, n.first_item, text); return true; }
	if (n.wait_item >= 0) { insert_after_item(doc, n.wait_item, text); return true; }
	return insert_after_node(doc, nodes, a, text, false);
}

inline bool valid_token_text(const std::string& t, std::string& error)
{
	if (t.empty()) { error = "empty token"; return false; }
	for (size_t i = 0; i < t.size(); ++i)
		if (t[i] == ';' || t[i] == '\r' || t[i] == '\n' || t[i] == '\0' || t[i] == '\x1A') { error = "a token cannot hold ';', a line break, 0x00 or 0x1A"; return false; }
	if (t[0] == '[' || (t.size() >= 2 && t[0] == '/' && t[1] == '/')) { error = "a token cannot start with '[' or '//'"; return false; }
	return true;
}

// tas_strafebot (1) and tas_strafebot_side (2) console tokens, read as the game's console reads them
// (CConsole::Execute, CCC_Boolean and CCC_Integer of xr_3da/xr_ioc_cmd.h): the command's name is the
// first word as written (the console finds commands by their exact name, so "Tas_Strafebot" is no
// command), the argument is the rest in lower case; tas_strafebot takes "on", "1", "off", "0" and
// otherwise the leading integer of the argument (atoi: "true" and any other word are 0) when it lies in
// [0, 1], tas_strafebot_side the leading integer when it lies in [0, 2]. value -1 when the console
// changes nothing (no argument, or a number out of range).
inline int strafe_token(const SItem& it, int& value)
{
	if (it.kind != eItemConsole) return 0;
	// The console's own normalisation: tabs and line breaks are spaces, runs of spaces are one, no
	// leading or trailing space.
	std::string t;
	for (size_t i = 0; i < it.info.text.size(); ++i) {
		const char c = it.info.text[i] == '\t' || it.info.text[i] == '\n' || it.info.text[i] == '\r' ? ' ' : it.info.text[i];
		if (c == ' ' && (t.empty() || t[t.size() - 1] == ' ')) continue;
		t += c;
	}
	if (!t.empty() && t[t.size() - 1] == ' ') t.erase(t.size() - 1);
	const std::string::size_type sp = t.find(' ');
	const std::string name = t.substr(0, sp);
	const std::string arg = sp == std::string::npos ? std::string() : lower(t.substr(sp + 1));
	const int var = name == "tas_strafebot" ? 1 : name == "tas_strafebot_side" ? 2 : 0;
	if (!var) return 0;
	const long number = strtol(arg.c_str(), 0, 10);
	const long top = var == 1 ? 1 : 2;
	if (arg.empty()) value = -1;
	else if (var == 1 && (arg == "on" || arg == "1")) value = 1;
	else if (var == 1 && (arg == "off" || arg == "0")) value = 0;
	else value = number >= 0 && number <= top ? (int)number : -1;
	return var;
}

inline std::string strafe_text(int var, int value)
{
	return std::string(var == 1 ? "tas_strafebot " : "tas_strafebot_side ") + (char)('0' + value);
}

inline int state_var(const SNodeState& s, int var) { return var == 1 ? s.strafebot : s.strafebot_side; }

// Makes var (1 strafebot, 2 side) equal want from node a on with the fewest tokens, then removes the
// later toggles that no longer change anything, up to the first one that does.
inline void set_strafe_var(SDocument& doc, int a, int var, int want, int ambient_before = -1, bool write_over_ambient = false)
{
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	for (int i = nodes[a].end_item - 1; i >= nodes[a].first_item; --i) {
		int v;
		if (strafe_token(doc.items[i], v) == var) delete_item(doc, i);
	}
	analyse(doc);
	BuildNodes(doc, nodes);
	std::vector<SNodeState> st;
	DeriveStates(doc, nodes, st);
	int before = a == 0 ? -1 : state_var(st[a - 1], var);
	if (before < 0 && a > 0) before = ambient_before;      // no token decides the part before the node: it runs with the ambient value
	// write_over_ambient: the part before the node is decided by the console's value only, and the token is written anyway (minor 16).
	const bool from_ambient = a > 0 && state_var(st[a - 1], var) < 0;
	if (a == 0 || before != want || (write_over_ambient && from_ambient)) {
		// on a jump's ground node the token follows the landing releases
		std::vector<SJump> jumps;
		FindJumps(doc, nodes, jumps);
		int p = -1;
		for (size_t k = 0; k < jumps.size(); ++k) if (jumps[k].node + 2 == a) p = jumps[k].end_landing_release;
		const SNode& n = nodes[a];
		if (p > n.first_item && p < n.end_item) insert_before_item(doc, p, strafe_text(var, want));
		else if (p > n.first_item) insert_after_item(doc, n.end_item - 1, strafe_text(var, want));
		else insert_front_of_node(doc, nodes, a, strafe_text(var, want));
		analyse(doc);
		BuildNodes(doc, nodes);
	}
	std::vector<int> redundant;
	for (int i = nodes[a].end_item; i < (int)doc.items.size(); ++i) {
		int v;
		if (strafe_token(doc.items[i], v) != var) continue;
		if (v != want) break;
		redundant.push_back(i);
	}
	for (int k = (int)redundant.size() - 1; k >= 0; --k) delete_item(doc, redundant[k]);
	analyse(doc);
}

// Replaces the text between the first '(' and the last ')' of item i.
inline bool set_argument(SDocument& doc, int i, const std::string& arg)
{
	const std::string t = item_text(doc, i);
	const std::string::size_type open = t.find('('), close = t.find_last_of(')');
	if (open == std::string::npos || close == std::string::npos || close <= open) return false;
	const SItem& it = doc.items[i];
	doc.lines[it.line].raw.replace(it.begin + open + 1, close - open - 1, arg);
	return true;
}

// Sets the number of wait item i to value in the spelling of its argument (E-M4 of the whole-branch
// review, Task 20 of plan 2): an unchanged value keeps the argument as written; else the blanks around
// the number stay, and a number written with decimals (WAITPH( 10.0 )) keeps their count while the new
// value needs no more (6.0), so that a placing and its removal give the text back byte for byte.
inline bool set_wait_value(SDocument& doc, int i, float value)
{
	const std::string t = item_text(doc, i);
	const std::string::size_type open = t.find('('), close = t.find_last_of(')');
	if (open == std::string::npos || close == std::string::npos || close <= open) return false;
	const std::string arg = t.substr(open + 1, close - open - 1);
	std::string::size_type b = 0, e = arg.size();
	while (b < e && is_blank(arg[b])) ++b;
	while (e > b && is_blank(arg[e - 1])) --e;
	const std::string core = arg.substr(b, e - b);
	if (!core.empty() && tasg::detail::float_bits(doc.items[i].info.value) == tasg::detail::float_bits(value)) return true;
	std::string number = tasg::FormatFloatShortest(value);
	const std::string::size_type dot = core.find('.');
	if (dot != std::string::npos && core.find_first_not_of("+-0123456789.") == std::string::npos && number.find_first_of("eE") == std::string::npos) {
		const std::string::size_type decimals = core.size() - dot - 1, have_dot = number.find('.');
		const std::string::size_type have = have_dot == std::string::npos ? 0 : number.size() - have_dot - 1;
		if (have < decimals) {
			if (have_dot == std::string::npos) number += '.';
			number.append(decimals - have, '0');
		}
	}
	return set_argument(doc, i, arg.substr(0, b) + number + arg.substr(e));
}

// TRUE when line is an annotation line (";@ ...") of the [script_event] section.
inline bool is_annotation(const SDocument& doc, int line)
{
	if (line < 0 || line >= (int)doc.lines.size() || doc.lines[line].section != 2) return false;
	const std::string t = trim(doc.lines[line].raw);
	return t.size() >= 2 && t[0] == ';' && t[1] == '@';
}

inline int annotation_line(const SDocument& doc, const SNode& n)
{
	if (n.wait_item < 0) return -1;
	const int line = doc.items[n.wait_item].line;
	for (int i = n.wait_item - 1; i >= 0 && doc.items[i].line == line; --i)
		if (doc.items[i].kind == eItemWait) return -1;          // not the first wait of its line
	if (line == 0) return -1;
	const std::string t = trim(doc.lines[line - 1].raw);
	return (doc.lines[line - 1].section == 2 && t.size() >= 2 && t[0] == ';' && t[1] == '@') ? line - 1 : -1;
}

inline bool parse_label(const std::string& raw, std::string& label, std::string::size_type& vb, std::string::size_type& ve)
{
	const std::string::size_type p = raw.find("label=\"");
	if (p == std::string::npos) return false;
	vb = p + 7;
	ve = raw.find('"', vb);
	if (ve == std::string::npos) return false;
	label = raw.substr(vb, ve - vb);
	return true;
}

inline bool hold_name_opcode(const std::string& name) { return tasg::detail::hold_opcode(lower(name)) != 0; }

// ---- jumps (see SJump) ----

inline bool is_plus_jump(const SItem& it) { return it.kind == eItemHold && it.info.opcode == tasg::opHoldJump && it.info.hold_on; }
inline bool is_minus_jump(const SItem& it) { return it.kind == eItemHold && it.info.opcode == tasg::opHoldJump && !it.info.hold_on; }
inline bool is_release(const SItem& it) { return it.kind == eItemHold && !it.info.hold_on; }
inline int strafe_var(const SItem& it) { int v; return strafe_token(it, v); }
inline bool is_strafe(const SItem& it) { return strafe_var(it) != 0; }

// TRUE when item i is a part of the pin: in node 0, the leading tas_strafebot and the leading
// tas_strafebot_side token, at most one of each and only while they are the first items of node 0.
inline bool is_pin(const SDocument& doc, const std::vector<SNode>& nodes, int i)
{
	if (i < 0 || i > 1 || i >= nodes[0].end_item) return false;
	const int v0 = strafe_var(doc.items[0]);
	if (v0 == 0) return false;
	if (i == 0) return true;
	const int v1 = strafe_var(doc.items[1]);
	return v1 != 0 && v1 != v0;
}

inline bool run_item(const SItem& it) { return (it.kind == eItemHold && it.info.hold_on) || it.kind == eItemFunction || is_strafe(it); }

// The first item of node k's take-off run, -1 when the node does not end in +jump.
inline int run_begin(const SDocument& doc, const std::vector<SNode>& nodes, int k)
{
	const SNode& n = nodes[k];
	if (n.end_item <= n.first_item || !is_plus_jump(doc.items[n.end_item - 1])) return -1;
	int b = n.end_item - 1;
	while (b > n.first_item && run_item(doc.items[b - 1]) && !is_pin(doc, nodes, b - 1)) --b;
	return b;
}

// TRUE when node k is a jump's take-off node.
inline bool takes_off(const SDocument& doc, const std::vector<SNode>& nodes, int k)
{
	if (k + 2 >= (int)nodes.size() || run_begin(doc, nodes, k) < 0) return false;
	const SNode& air = nodes[k + 1];
	if (doc.items[air.wait_item].info.opcode != tasg::opWaitAirborne || air.end_item - air.first_item != 1 || !is_minus_jump(doc.items[air.first_item])) return false;
	return doc.items[nodes[k + 2].wait_item].info.opcode == tasg::opWaitGround;
}

// TRUE when node a is the only wait between a broken jump's airborne node and its ground(): a wait
// that an element put into the jump's air made (eEditInsertNode with b = 1). Taking it out (deleting
// it, moving it elsewhere) forms the jump again.
inline bool alone_in_a_jumps_air(const SDocument& doc, const std::vector<SNode>& nodes, int a)
{
	if (a < 2 || a + 1 >= (int)nodes.size() || run_begin(doc, nodes, a - 2) < 0) return false;
	const SNode& air = nodes[a - 1];
	if (doc.items[air.wait_item].info.opcode != tasg::opWaitAirborne || air.end_item - air.first_item != 1 || !is_minus_jump(doc.items[air.first_item])) return false;
	return doc.items[nodes[a + 1].wait_item].info.opcode == tasg::opWaitGround;
}

// The keys of this jump only: each landing release takes the nearest hold-on of its key in the run
// before +jump that no other release has taken. out[r - first_landing_release] is the press that
// release r takes, -1 when it takes none (eEditDeleteJump removes the pairs, CopyRow copies them).
inline void pair_landing_releases(const SDocument& doc, const SJump& jump, std::vector<int>& out)
{
	out.assign(jump.end_landing_release - jump.first_landing_release, -1);
	std::vector<bool> used(doc.items.size(), false);
	for (int i = jump.first_landing_release; i < jump.end_landing_release; ++i)
		for (int q = jump.item_plus_jump - 1; q >= jump.first_takeoff_item; --q) {
			const SItem& h = doc.items[q];
			if (used[q] || h.kind != eItemHold || !h.info.hold_on || h.info.opcode != doc.items[i].info.opcode) continue;
			used[q] = true;
			out[i - jump.first_landing_release] = q;
			break;
		}
}

}   // namespace doc_detail

// ---------------------------------------------------------------------------------------------

std::string WriteScript(const SDocument& doc)
{
	std::string out;
	for (size_t i = 0; i < doc.lines.size(); ++i) out += doc.lines[i].raw + doc.lines[i].eol;
	return out;
}

std::string ExportScriptText(const SDocument& doc, bool keep_verification, const std::string& save_name)
{
	SDocument copy = doc;
	if (!keep_verification)
	{
		const char* const keys[] = { "verified_hash", "verified_ticks", "verified_finish", "verified_env", "verified_pace", "verified_script", "verified_save" };
		for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); ++k)
		{
			bool has_value = false;
			for (size_t i = 0; i < copy.editor.size(); ++i)
				if (doc_detail::lower(copy.editor[i].first) == keys[k] && !copy.editor[i].second.empty()) has_value = true;
			if (has_value) ApplyEdit(copy, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, std::string(keys[k]) + "="));
		}
		// The start world keys belong to the saved text and its save as the verified_ keys do (TasEdStartWorld.h).
		std::vector<std::string> start;
		for (size_t i = 0; i < copy.editor.size(); ++i)
			if (IsStartWorldKey(copy.editor[i].first) && !copy.editor[i].second.empty()) start.push_back(copy.editor[i].first);
		for (size_t k = 0; k < start.size(); ++k) ApplyEdit(copy, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, start[k] + "="));
	}
	if (copy.header.save_name.empty() && !save_name.empty())
		ApplyEdit(copy, MakeEdit(eEditSetHeader, 3, 0, 0, 0.f, save_name));
	return WriteScript(copy);
}

bool ParseScript(const std::string& file_bytes, const std::string& file_base_name, SDocument& out)
{
	(void)file_base_name;
	out = SDocument();
	doc_detail::split_lines(file_bytes, out.lines);
	const bool accepted = doc_detail::analyse(out);
	if (!out.read_only && WriteScript(out) != file_bytes) {
		out.read_only = true;
		out.read_only_reason = "the document does not write back the same bytes";
	}
	return accepted;
}

std::string CanonicalToken(const std::string& token_text)
{
	const tasg::STokenInfo info = tasg::Classify(token_text);
	if (info.has_lift)
		return tasg::FormatLiftText(info);
	switch (info.kind) {
	case tasg::eTokHold: return std::string(info.hold_on ? "+" : "-") + info.name;
	case tasg::eTokPulse: return info.name;
	case tasg::eTokInclude: return "run(" + info.name + ")";
	case tasg::eTokFunction:
	case tasg::eTokWait:
		switch (info.opcode) {
		case tasg::opWaitAirborne: return "airborne()";
		case tasg::opWaitGround: return "ground()";
		case tasg::opWaitZone: return tasg::FormatZoneText(info.zone);
		default: {
			const char* name = "";
			switch (info.opcode) {
			case tasg::opWaitPH: name = "waitPH"; break;
			case tasg::opWaitMS: name = "waitMS"; break;
			case tasg::opYawSpeed: name = "yawspeed"; break;
			case tasg::opPitchSpeed: name = "pitchspeed"; break;
			case tasg::opYawAbsolute: name = "yaw"; break;
			case tasg::opPitchAbsolute: name = "pitch"; break;
			case tasg::opCursorX: name = "cursorX"; break;
			case tasg::opCursorY: name = "cursorY"; break;
			case tasg::opWaitLoadingStage: name = "loadingStage"; break;
			case tasg::opWaitLevelChange: name = "levelchange"; break;
			}
			return std::string(name) + "(" + tasg::FormatFloatShortest(info.value) + ")";
		}
		}
	default: return info.text;
	}
}

SDocument NewScript(const char* script_type, const char* level_name, const tasg::SZone* start_zone, const char* save_name, int strafebot_ambient)
{
	std::string t = "[script_stats]\r\nscript_type = " + std::string(script_type ? script_type : "extended") + "\r\n";
	if (level_name && *level_name) t += "level_name = " + std::string(level_name) + "\r\n";
	if (start_zone) t += "start_zone = " + tasg::FormatZoneText(*start_zone) + "\r\n";
	if (save_name && *save_name) t += "save_name = " + std::string(save_name) + "\r\n";
	t += "\r\n[script_event]\r\n";
	if (strafebot_ambient == 0 || strafebot_ambient == 1) t += doc_detail::strafe_text(1, strafebot_ambient) + "\r\n";
	t += "\r\n[editor]\r\nversion = 1\r\n";
	SDocument doc;
	ParseScript(t, "", doc);
	return doc;
}

void BuildNodes(const SDocument& doc, std::vector<SNode>& out)
{
	out.clear();
	SNode n0;
	n0.wait_item = -1;
	n0.first_item = 0;
	out.push_back(n0);
	for (int i = 0; i < (int)doc.items.size(); ++i) {
		if (doc.items[i].kind != eItemWait) continue;
		SNode n;
		n.wait_item = i;
		n.first_item = i + 1;
		out.push_back(n);
	}
	for (size_t k = 0; k < out.size(); ++k) {
		SNode& n = out[k];
		n.end_item = k + 1 < out.size() ? out[k + 1].wait_item : (int)doc.items.size();
		const int first = n.wait_item >= 0 ? n.wait_item : (n.end_item > 0 ? 0 : -1);
		const int last = n.end_item > n.first_item ? n.end_item - 1 : n.wait_item;
		if (first >= 0) {
			n.first_line = doc.items[first].line;
			n.end_line = doc.items[last].line + 1;
		}
		else {
			const int header = doc_detail::first_event_header(doc);
			n.first_line = header;
			n.end_line = header + 1;
		}
		n.label.clear();
		const int ann = doc_detail::annotation_line(doc, n);
		std::string::size_type vb, ve;
		if (ann >= 0) doc_detail::parse_label(doc.lines[ann].raw, n.label, vb, ve);
	}
}

void DeriveStates(const SDocument& doc, const std::vector<SNode>& nodes, std::vector<SNodeState>& out)
{
	out.clear();
	SNodeState s;
	s.holds = 0; s.autosprint = false; s.yawspeed = s.pitchspeed = 0.f; s.yawspeed_set = s.pitchspeed_set = false; s.strafebot = -1; s.strafebot_side = -1;
	for (size_t k = 0; k < nodes.size(); ++k) {
		for (int i = nodes[k].first_item; i < nodes[k].end_item; ++i) {
			const SItem& it = doc.items[i];
			if (it.kind == eItemHold) {
				const unsigned bit = 1u << (it.info.opcode - 1);
				if (it.info.hold_on) s.holds |= bit; else s.holds &= ~bit;
				if (it.info.opcode == tasg::opHoldAutosprint) s.autosprint = it.info.hold_on;
			}
			else if (it.kind == eItemFunction && it.info.opcode == tasg::opYawSpeed) { s.yawspeed = it.info.value; s.yawspeed_set = true; }
			else if (it.kind == eItemFunction && it.info.opcode == tasg::opPitchSpeed) { s.pitchspeed = it.info.value; s.pitchspeed_set = true; }
			else {
				int v;
				const int var = doc_detail::strafe_token(it, v);
				if (var == 1 && v >= 0) s.strafebot = v;
				else if (var == 2 && v >= 0) s.strafebot_side = v;
			}
		}
		out.push_back(s);
	}
}

void FindJumps(const SDocument& doc, const std::vector<SNode>& nodes, std::vector<SJump>& out)
{
	out.clear();
	std::vector<SNodeState> st;
	DeriveStates(doc, nodes, st);
	for (int k = 0; k < (int)nodes.size(); ++k) {
		if (!doc_detail::takes_off(doc, nodes, k)) continue;
		const SNode& n = nodes[k];
		const SNode& air = nodes[k + 1];
		const SNode& gr = nodes[k + 2];
		SJump j;
		j.node = k;
		j.first_takeoff_item = doc_detail::run_begin(doc, nodes, k);
		j.item_plus_jump = n.end_item - 1;
		j.item_airborne = air.wait_item;
		j.item_minus_jump = air.first_item;
		j.item_ground = gr.wait_item;
		j.first_landing_release = j.end_landing_release = gr.first_item;
		while (j.end_landing_release < gr.end_item && doc_detail::is_release(doc.items[j.end_landing_release])) ++j.end_landing_release;
		j.item_wait_after = -1;
		j.node_last = k + 2;
		if (k + 3 < (int)nodes.size()) {
			// the waitPH after the landing is the jump's only when it holds nothing of its own
			const SNode& w = nodes[k + 3];
			if (doc.items[w.wait_item].info.opcode == tasg::opWaitPH
				&& (w.end_item == w.first_item || (doc_detail::takes_off(doc, nodes, k + 3) && doc_detail::run_begin(doc, nodes, k + 3) == w.first_item))) {
				j.item_wait_after = w.wait_item;
				j.node_last = k + 3;
			}
		}
		j.strafed = st[k].strafebot == 1;
		j.side = st[k].strafebot_side;
		out.push_back(j);
	}
}

bool RunHoldIsFromHere(const SDocument& doc, const SJump& jump, int item)
{
	if (item < jump.first_takeoff_item || item >= jump.item_plus_jump || item < 0 || item >= (int)doc.items.size()) return false;
	const SItem& it = doc.items[item];
	if (it.kind != eItemHold || !it.info.hold_on) return false;
	for (int i = jump.first_landing_release; i < jump.end_landing_release && i < (int)doc.items.size(); ++i)
		if (i >= 0 && doc.items[i].kind == eItemHold && !doc.items[i].info.hold_on && doc.items[i].info.opcode == it.info.opcode) return false;
	return true;
}

int OwnItemsEnd(const std::vector<SNode>& nodes, const std::vector<SJump>& jumps, int k)
{
	if (k < 0 || k >= (int)nodes.size()) return 0;
	for (size_t j = 0; j < jumps.size(); ++j) if (jumps[j].node == k) return jumps[j].first_takeoff_item;
	return nodes[k].end_item;
}

bool WaitInJump(const std::vector<SJump>& jumps, int k)
{
	for (size_t j = 0; j < jumps.size(); ++j) if (jumps[j].node < k && k <= jumps[j].node_last) return true;
	return false;
}

void RowItems(const SDocument& doc, const std::vector<SNode>& nodes, const std::vector<SJump>& jumps, int node, int jump, std::vector<int>& out_items, int* out_first_landing)
{
	out_items.clear();
	int which = 0, value = 0;
	if (jump < 0) {
		if (node >= 0 && node < (int)nodes.size()) {
			const SJump* run = 0;
			for (size_t k = 0; k < jumps.size(); ++k) if (jumps[k].node == node) run = &jumps[k];
			const int end = OwnItemsEnd(nodes, jumps, node);
			for (int i = nodes[node].first_item; i < end; ++i) out_items.push_back(i);
			if (run) for (int i = run->first_takeoff_item; i < run->item_plus_jump; ++i) if (RunHoldIsFromHere(doc, *run, i)) out_items.push_back(i);
		}
		if (out_first_landing) *out_first_landing = (int)out_items.size();
		return;
	}
	if (jump >= (int)jumps.size()) { if (out_first_landing) *out_first_landing = 0; return; }
	const SJump& j = jumps[jump];
	// the take-off node has a plain row unless its wait belongs to another jump; that row lists the from-here presses
	const bool plain_row = !WaitInJump(jumps, j.node);
	for (int i = j.first_takeoff_item; i < j.item_plus_jump; ++i)
		if (!StrafebotToken(doc.items[i], which, value) && !(plain_row && RunHoldIsFromHere(doc, j, i))) out_items.push_back(i);
	if (out_first_landing) *out_first_landing = (int)out_items.size();
	const int ground = j.node + 2;
	int end = nodes[ground].end_item;
	for (size_t k = 0; k < jumps.size(); ++k) if (jumps[k].node == ground) end = jumps[k].first_takeoff_item;     // a next jump's run
	for (int i = nodes[ground].first_item; i < end; ++i)
		if (!StrafebotToken(doc.items[i], which, value)) out_items.push_back(i);
}

std::string EventSource(const SDocument& doc)
{
	tasg::SParsedFile parsed;
	tasg::ParseScriptText(WriteScript(doc), "", parsed);
	return parsed.event_source;
}

bool StrafebotToken(const SItem& item, int& which, int& value)
{
	int v = -1;
	const int var = doc_detail::strafe_token(item, v);
	which = var - 1;
	value = var ? v : -1;
	return var != 0;
}

SEdit MakeEdit(EEditKind kind, int a, int b, int c, float value, const std::string& text, int d)
{
	SEdit e;
	e.kind = kind; e.a = a; e.b = b; e.c = c; e.value = value; e.d = d; e.text = text;
	e.zone = tasg::detail::empty_zone();
	return e;
}

namespace doc_detail {

inline bool fail(std::string& error, const char* text) { error = text; return false; }

const char* const kAirborneTakesNothing = "a jump's airborne node takes no items; put it on the take-off node or after the landing";
const char* const kAmbientUnknown = "the script is not pinned and the ambient strafebot state is unknown";

// The nodes and jumps of a document.
struct SJumps {
	std::vector<SNode> nodes;
	std::vector<SJump> jumps;
	explicit SJumps(const SDocument& doc) { BuildNodes(doc, nodes); FindJumps(doc, nodes, jumps); }
	int at(int t) const { for (size_t i = 0; i < jumps.size(); ++i) if (jumps[i].node == t) return (int)i; return -1; }      // take-off node t
	int inside(int k) const { for (size_t i = 0; i < jumps.size(); ++i) if (k == jumps[i].node + 1 || k == jumps[i].node + 2) return (int)i; return -1; }   // airborne or ground node k
};

inline void sort_down(std::vector<int>& v)
{
	std::sort(v.begin(), v.end());
	v.erase(std::unique(v.begin(), v.end()), v.end());
	std::reverse(v.begin(), v.end());
}

// ---- the user's strafebot tokens (the header: standings) ----

// One flag per strafebot token of the document, in item order: TRUE for a token of the user (one that
// stood among the own items of an ordinary node when the edit began). An edit that may wrap jumps
// sets the flags at its start and passes every change it makes to strafebot tokens through
// keep_erase and keep_insert, so that a flag stays with its token whatever the edit does to the
// text around it; a token the editor writes is never the user's.
struct SKeep { std::vector<char> user; };

inline int strafe_ordinal(const SDocument& doc, int item)      // strafebot tokens before item
{
	int n = 0;
	for (int i = 0; i < item && i < (int)doc.items.size(); ++i) if (is_strafe(doc.items[i])) ++n;
	return n;
}

inline int strafe_total(const SDocument& doc) { return strafe_ordinal(doc, (int)doc.items.size()); }

// The standings before an edit: a token in a jump's take-off run or in a jump's ground node is the
// editor's, the pin is the pin, every other strafebot token is the user's.
inline void keep_init(const SDocument& doc, SKeep& keep)
{
	const SJumps an(doc);
	std::vector<char> editor(doc.items.size(), 0);
	for (size_t k = 0; k < an.jumps.size(); ++k) {
		const SJump& jump = an.jumps[k];
		const SNode& ground = an.nodes[jump.node + 2];
		for (int i = jump.first_takeoff_item; i < jump.item_plus_jump; ++i) editor[i] = 1;
		for (int i = ground.first_item; i < ground.end_item; ++i) editor[i] = 1;
	}
	keep.user.clear();
	for (int i = 0; i < (int)doc.items.size(); ++i)
		if (is_strafe(doc.items[i])) keep.user.push_back(!editor[i] && !is_pin(doc, an.nodes, i) ? 1 : 0);
}

// out[i] TRUE when item i is a user's strafebot token.
inline void kept_items(const SDocument& doc, const SKeep& keep, std::vector<char>& out)
{
	out.assign(doc.items.size(), 0);
	int o = 0;
	for (size_t i = 0; i < doc.items.size(); ++i) {
		if (!is_strafe(doc.items[i])) continue;
		if (o < (int)keep.user.size()) out[i] = keep.user[o];
		++o;
	}
}

// The texts of the user's tokens in order (the edit's own check that none was touched).
inline void user_texts(const SDocument& doc, const SKeep& keep, std::vector<std::string>& out)
{
	std::vector<char> user;
	kept_items(doc, keep, user);
	out.clear();
	for (size_t i = 0; i < doc.items.size(); ++i) if (user[i]) out.push_back(item_text(doc, (int)i));
}

// Call before the items (numbers in doc as it is) are deleted.
inline void keep_erase(const SDocument& doc, SKeep& keep, std::vector<int> items)
{
	sort_down(items);
	for (size_t k = 0; k < items.size(); ++k) {
		if (items[k] < 0 || items[k] >= (int)doc.items.size() || !is_strafe(doc.items[items[k]])) continue;
		const int o = strafe_ordinal(doc, items[k]);
		if (o < (int)keep.user.size()) keep.user.erase(keep.user.begin() + o);
	}
}

// The strafebot tokens of a text of tokens separated by ';'.
inline int strafe_count(const std::string& text)
{
	int n = 0;
	for (std::string::size_type b = 0; ;) {
		const std::string::size_type e = text.find(';', b);
		const std::string piece = trim(text.substr(b, e == std::string::npos ? std::string::npos : e - b));
		if (!piece.empty()) {
			SItem it;
			it.info = tasg::Classify(piece);
			it.kind = item_kind(it.info.kind);
			it.line = it.begin = it.end = 0;
			if (is_strafe(it)) ++n;
		}
		if (e == std::string::npos) break;
		b = e + 1;
	}
	return n;
}

// Call before text (the editor's tokens) is put in front of item (doc.items.size(): after the last item).
inline void keep_insert(const SDocument& doc, SKeep& keep, int item, const std::string& text)
{
	int o = strafe_ordinal(doc, item);
	if (o > (int)keep.user.size()) o = (int)keep.user.size();
	keep.user.insert(keep.user.begin() + o, (size_t)strafe_count(text), (char)0);
}

// Erases the comment lines (they hold no items, so the item numbers stay), then the items; keep
// follows the deleted strafebot tokens.
inline void remove_lines_and_items(SDocument& doc, std::vector<int> lines, std::vector<int> items, SKeep* keep = 0)
{
	if (keep) keep_erase(doc, *keep, items);
	sort_down(lines);
	for (size_t i = 0; i < lines.size(); ++i) erase_line(doc, lines[i]);
	analyse(doc);
	sort_down(items);
	for (size_t i = 0; i < items.size(); ++i) delete_item(doc, items[i]);
	analyse(doc);
}

// Puts text before item p of node k, or after the node's last item (its wait when it has none) when p is its end.
inline void insert_at(SDocument& doc, const std::vector<SNode>& nodes, int k, int p, const std::string& text)
{
	const SNode& n = nodes[k];
	if (p < n.end_item) insert_before_item(doc, p, text);
	else insert_after_item(doc, n.end_item > n.first_item ? n.end_item - 1 : n.wait_item, text);
}

// "After node a" for a new node or jump: the airborne or ground node of a jump means that jump's last node.
inline int insertion_node(const SDocument& doc, int a)
{
	const SJumps an(doc);
	const int j = an.inside(a);
	return j >= 0 ? an.jumps[j].node_last : a;
}

// Splits the line of item r before r: the part before stays, the new line is text and the rest.
inline void split_line_before(SDocument& doc, int r, const std::string& text)
{
	const SItem it = doc.items[r];
	SLine& line = doc.lines[it.line];
	std::string left = line.raw.substr(0, it.begin);
	SLine fresh;
	while (!left.empty() && is_blank(left[left.size() - 1])) { fresh.split_blanks.insert(fresh.split_blanks.begin(), left[left.size() - 1]); left.erase(left.size() - 1); }
	fresh.raw = text + "; " + line.raw.substr(it.begin);
	fresh.section = 0;
	fresh.eol = line.eol;
	fresh.split = true;
	line.raw = left;
	if (line.eol.empty()) line.eol = doc.default_eol;
	doc.lines.insert(doc.lines.begin() + it.line + 1, fresh);
}

// Puts text after node a by "after node a" (the header): before node a's take-off run, else after
// its last item. When the run starts its line, the text is a line of its own before it; otherwise
// split = TRUE splits the line before the run, FALSE puts the text inline before it.
inline bool insert_after_split(SDocument& doc, int a, const std::string& text, bool split)
{
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	const int r = run_begin(doc, nodes, a);
	if (r < 0) return insert_after_node(doc, nodes, a, text, true);
	if (item_first_on_line(doc, r)) {
		const int line = r > 0 ? doc.items[r - 1].line + 1 : first_event_header(doc) + 1;
		if (line <= 0) return false;
		insert_line(doc, line, text);
	}
	else if (split) split_line_before(doc, r, text);
	else insert_before_item(doc, r, text);
	return true;
}

// After a new node was put after node a before its take-off run (insert_after_split), the run's
// presses that held from node a on (RunHoldIsFromHere: the jump does not release them on landing)
// are node a's own keys: they go back to the end of node a's items, in their order and with their
// own bytes, so that node a keeps them and the new node takes only the jump.
inline void keep_own_presses(SDocument& doc, int a)
{
	const SJumps an(doc);
	const int j = an.at(a + 1);
	if (j < 0) return;
	const SJump& jump = an.jumps[j];
	std::vector<int> items;
	std::vector<std::string> texts;
	for (int i = jump.first_takeoff_item; i < jump.item_plus_jump; ++i)
		if (RunHoldIsFromHere(doc, jump, i)) {
			const SItem& it = doc.items[i];
			items.push_back(i);
			texts.push_back(doc.lines[it.line].raw.substr(it.begin, it.end - it.begin));
		}
	if (items.empty()) return;
	sort_down(items);
	for (size_t i = 0; i < items.size(); ++i) delete_item(doc, items[i]);
	analyse(doc);
	for (size_t i = 0; i < texts.size(); ++i) {
		std::vector<SNode> nodes;
		BuildNodes(doc, nodes);
		insert_after_node(doc, nodes, a, texts[i], false);
		analyse(doc);
	}
}

// TRUE when material put after node a (as insert_after_split does) is a line of its own; line = its index.
inline bool new_line_place(const SDocument& doc, const std::vector<SNode>& nodes, int a, int& line)
{
	const int r = run_begin(doc, nodes, a);
	if (r >= 0) {
		if (!item_first_on_line(doc, r)) return false;
		line = r > 0 ? doc.items[r - 1].line + 1 : first_event_header(doc) + 1;
		return line > 0;
	}
	const SNode& n = nodes[a];
	const int last = n.end_item > n.first_item ? n.end_item - 1 : n.wait_item;
	if (last < 0) { line = first_event_header(doc) + 1; return line > 0; }
	if (!item_last_on_line(doc, last)) return false;
	line = doc.items[last].line + 1;
	return true;
}

// Appends token to node a (eEditSetHold, eEditAddItem and eEditMoveItem at the end): before a take-off
// run; never on a jump's airborne node; on a ground node a release joins the landing releases.
inline bool append_to_node(SDocument& doc, int a, const std::string& token, std::string& error)
{
	const SJumps an(doc);
	const int j = an.inside(a);
	if (j >= 0 && a == an.jumps[j].node + 1) return fail(error, kAirborneTakesNothing);
	const tasg::STokenInfo info = tasg::Classify(token);
	if (j >= 0 && info.kind == tasg::eTokHold && !info.hold_on) {
		insert_at(doc, an.nodes, a, an.jumps[j].end_landing_release, token);
		return true;
	}
	const int r = run_begin(doc, an.nodes, a);
	if (r >= 0) { insert_before_item(doc, r, token); return true; }
	if (!insert_after_node(doc, an.nodes, a, token, false)) return fail(error, "no [script_event] section");
	return true;
}

// ---- strafebot state (spec R8 and the header) ----

struct SStrafe { int on, side; };      // -1: ambient (unknown), or for a wanted state: as it is

// The state in force before item end.
inline SStrafe strafe_state(const SDocument& doc, int end)
{
	SStrafe s = { -1, -1 };
	for (int i = 0; i < end && i < (int)doc.items.size(); ++i) {
		int v;
		const int var = strafe_token(doc.items[i], v);
		if (v < 0) continue;
		if (var == 1) s.on = v;
		else if (var == 2) s.side = v;
	}
	return s;
}

// TRUE when the state cur is the wanted state (a plain jump wants on = 0 and any side).
inline bool same_state(const SStrafe& cur, const SStrafe& want)
{
	if (want.on >= 0 && cur.on != want.on) return false;
	return want.on != 1 || want.side < 0 || cur.side == want.side;
}

inline void jump_states(const SDocument& doc, std::vector<SStrafe>& out)
{
	const SJumps an(doc);
	out.clear();
	for (size_t i = 0; i < an.jumps.size(); ++i) out.push_back(strafe_state(doc, an.jumps[i].item_plus_jump));
}

// The ambient value of part var (1 on, 2 side) from SEdit::d (on + 2 * side), -1 unknown.
inline int ambient_part(int d, int var)
{
	if (d < 0 || d > 5) return -1;
	return var == 1 ? d % 2 : d / 2;
}

inline int pin_item(const SDocument& doc, const std::vector<SNode>& nodes, int var)
{
	for (int i = 0; i < 2; ++i)
		if (is_pin(doc, nodes, i) && strafe_var(doc.items[i]) == var) return i;
	return -1;
}

// Pins part var (1 on, 2 side) with value: the pin token of that part is replaced or written, the
// on part first.
inline void pin_part(SDocument& doc, int var, int value, SKeep* keep = 0)
{
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	const std::string text = strafe_text(var, value);
	const int p = pin_item(doc, nodes, var), on = pin_item(doc, nodes, 1);
	if (p >= 0) replace_item(doc, p, text);
	else if (var == 2 && on >= 0) {
		if (keep) keep_insert(doc, *keep, on + 1, text);
		insert_after_item(doc, on, text);
	}
	else {
		if (keep) keep_insert(doc, *keep, 0, text);
		// before items of node 0 the first pin is a line of its own (above an annotation of that line),
		// so that their line stays as it is
		if (nodes[0].end_item > 0 && on < 0 && pin_item(doc, nodes, 2) < 0) {
			int line = doc.items[0].line;
			while (is_annotation(doc, line - 1)) --line;
			insert_line(doc, line, text);
		}
		else insert_front_of_node(doc, nodes, 0, text);
	}
	analyse(doc);
}

// The clean-up: removes, one at a time, a strafebot token that does not change the state at its
// place; one that a later token of the same part overrides before anything else runs (only strafebot
// tokens between them in one node); and a restore after a jump's landing releases that the next
// jump's own tokens directly undo. Only the editor's tokens are ever removed: a token in a jump's
// take-off run or in a jump's ground node that is not the user's (keep) and not the pin. The user's
// tokens and the pin stay, but they count for the state.
inline void strafe_cleanup(SDocument& doc, SKeep& keep)
{
	for (;;) {
		const SJumps an(doc);
		const int n = (int)doc.items.size();
		std::vector<char> user;
		kept_items(doc, keep, user);
		std::vector<bool> owned(n, false);
		for (size_t k = 0; k < an.jumps.size(); ++k) {
			const SJump& jump = an.jumps[k];
			const SNode& ground = an.nodes[jump.node + 2];
			for (int i = jump.first_takeoff_item; i < jump.item_plus_jump; ++i) owned[i] = !user[i];
			for (int i = ground.first_item; i < ground.end_item; ++i) owned[i] = !user[i];
		}
		int remove = -1;
		int cur[3] = { 0, -1, -1 };
		for (int i = 0; i < n && remove < 0; ++i) {
			int v;
			const int var = strafe_token(doc.items[i], v);
			if (var == 0) continue;
			const bool stays = is_pin(doc, an.nodes, i) || !owned[i];
			if (!stays && v >= 0 && cur[var] == v) { remove = i; break; }
			cur[var] = v >= 0 ? v : -2;
			if (stays || v < 0) continue;
			for (int k = i + 1; k < n && is_strafe(doc.items[k]); ++k) {
				int w;
				if (strafe_token(doc.items[k], w) == var && w >= 0) { remove = i; break; }
			}
		}
		for (size_t k = 0; remove < 0 && k + 1 < an.jumps.size(); ++k) {
			const SJump& jump = an.jumps[k];
			const SJump& next = an.jumps[k + 1];
			const SNode& ground = an.nodes[jump.node + 2];
			for (int r = jump.end_landing_release; remove < 0 && r < ground.end_item && is_strafe(doc.items[r]); ++r) {
				int v;
				const int var = strafe_token(doc.items[r], v);
				const SStrafe s = strafe_state(doc, r);
				const int was = var == 1 ? s.on : s.side;
				if (v < 0 || was < 0 || !owned[r]) continue;
				for (int q = r + 1; q < n; ++q) {
					int w;
					if (strafe_token(doc.items[q], w) != var) continue;
					if (q >= next.first_takeoff_item && q < next.item_plus_jump && owned[q] && w == was) remove = r;
					break;
				}
			}
		}
		if (remove < 0) return;
		remove_lines_and_items(doc, std::vector<int>(), std::vector<int>(1, remove), &keep);
	}
}

// Where jump k's own strafebot tokens go: the first item of its take-off run that follows every
// user's token in the run (a user's token directly before the jump stays where it is; the jump's
// tokens are added after it).
inline int wrap_place(const SDocument& doc, const SKeep& keep, const SJump& jump)
{
	std::vector<char> user;
	kept_items(doc, keep, user);
	int q = jump.first_takeoff_item;
	for (int i = jump.first_takeoff_item; i < jump.item_plus_jump; ++i) if (user[i]) q = i + 1;
	return q;
}

// Gives jump k (its index) the state want, wrapped: its own strafebot tokens (the editor's tokens of
// its run) and its restore (the strafebot tokens right after its landing releases, not those of a
// next jump's run) are taken out; then the tokens that make want true are written as the first items
// of its run behind the user's tokens there (wrap_place) and, unless it is the last jump, the state
// from before them after its landing releases. A part that no token decides before the jump (the
// ambient state) is restored with its value from ambient, so that nothing is written at the head of
// the script (an unknown ambient refuses; nothing is restored after the last jump). A token of the
// wrap that would be the first item of node 0, and so the pin by its place, is preceded by a pin of
// its part from ambient. Every kind of edit restores the same way.
inline bool wrap_jump(SDocument& doc, SKeep& keep, int k, const SStrafe& want, int ambient, std::string& error)
{
	{
		const SJumps an(doc);
		const SJump& jump = an.jumps[k];
		const int g = jump.node + 2;
		const int end = takes_off(doc, an.nodes, g) ? run_begin(doc, an.nodes, g) : an.nodes[g].end_item;
		std::vector<char> user;
		kept_items(doc, keep, user);
		std::vector<int> del;
		for (int i = jump.end_landing_release; i < end && is_strafe(doc.items[i]); ++i) if (!user[i]) del.push_back(i);
		for (int i = jump.first_takeoff_item; i < jump.item_plus_jump; ++i)
			if (is_strafe(doc.items[i]) && !user[i]) del.push_back(i);
		remove_lines_and_items(doc, std::vector<int>(), del, &keep);
	}
	SStrafe before = { -1, -1 };
	int from_ambient[3] = { -1, -1, -1 };      // a part the jump runs with from the ambient state: its value, restored after the jump
	for (;;) {
		for (int var = 1; var <= 2; ++var) {
			const SJumps an(doc);
			before = strafe_state(doc, wrap_place(doc, keep, an.jumps[k]));
			const int have = var == 1 ? before.on : before.side;
			const int wanted = var == 1 ? want.on : (want.on == 1 ? want.side : -1);
			if (wanted < 0 || have >= 0) continue;
			if (k + 1 >= (int)an.jumps.size()) continue;       // nothing to restore after the last jump
			const int value = ambient_part(ambient, var);
			if (value < 0) return fail(error, kAmbientUnknown);
			from_ambient[var] = value;
		}
		const SJumps an(doc);
		const int q = wrap_place(doc, keep, an.jumps[k]);
		before = strafe_state(doc, q);
		std::string wrap;
		if (want.on >= 0 && before.on != want.on) wrap = strafe_text(1, want.on);
		if (want.on == 1 && want.side >= 0 && before.side != want.side) wrap += (wrap.empty() ? "" : "; ") + strafe_text(2, want.side);
		if (wrap.empty()) break;
		const bool pinned[2] = { pin_item(doc, an.nodes, 1) >= 0, pin_item(doc, an.nodes, 2) >= 0 };
		const SDocument saved = doc;
		const SKeep saved_keep = keep;
		keep_insert(doc, keep, q, wrap);
		insert_before_item(doc, q, wrap);
		analyse(doc);
		std::vector<SNode> nodes;
		BuildNodes(doc, nodes);
		int made = 0;
		for (int var = 1; var <= 2 && !made; ++var) if (!pinned[var - 1] && pin_item(doc, nodes, var) >= 0) made = var;
		if (!made) break;
		// the wrap would be the pin by its place: the part is pinned from the ambient value instead,
		// and the wrap follows the pin
		doc = saved;
		keep = saved_keep;
		const int value = ambient_part(ambient, made);
		if (value < 0) return fail(error, kAmbientUnknown);
		pin_part(doc, made, value, &keep);
	}
	if (k + 1 >= (int)SJumps(doc).jumps.size()) return true;          // no restore after the last jump
	const SJumps after(doc);
	const SJump& jump = after.jumps[k];
	const SStrafe cur = strafe_state(doc, jump.end_landing_release);
	// A part from the ambient state is restored with its ambient value (no pin at the head of the script).
	if (before.on < 0) before.on = from_ambient[1];
	if (before.side < 0) before.side = from_ambient[2];
	std::string restore;
	if (before.on >= 0 && cur.on != before.on) restore = strafe_text(1, before.on);
	if (before.side >= 0 && cur.side != before.side) restore += (restore.empty() ? "" : "; ") + strafe_text(2, before.side);
	if (!restore.empty()) {
		keep_insert(doc, keep, jump.end_landing_release, restore);
		insert_at(doc, after.nodes, jump.node + 2, jump.end_landing_release, restore);
		analyse(doc);
	}
	return true;
}

// Gives every jump its entry of want (one per jump, in order) with the wrapping of wrap_jump; the
// jump with index fresh (-1: none) is wrapped at its place even when its state is right. A part of
// want that is -1 (the jump ran with the ambient state) stays as it is while no token decides it at
// the jump; where a token decides it now (a jump moved behind a strafebot token), it is the ambient
// value from ambient, and an unknown ambient refuses. Then the clean-up, which runs only when a wrap
// changed the text or the edit removed or moved strafebot tokens (clean = TRUE).
inline bool give_states(SDocument& doc, SKeep& keep, const std::vector<SStrafe>& want, int fresh, int ambient, bool clean, std::string& error)
{
	const std::string before = WriteScript(doc);
	for (int k = 0; ; ++k) {
		const SJumps an(doc);
		if (k >= (int)an.jumps.size() || k >= (int)want.size()) break;
		SStrafe w = want[k];
		const SStrafe cur = strafe_state(doc, an.jumps[k].item_plus_jump);
		if (w.on < 0 && cur.on >= 0 && (w.on = ambient_part(ambient, 1)) < 0) return fail(error, kAmbientUnknown);
		if (w.on == 1 && w.side < 0 && cur.side >= 0 && (w.side = ambient_part(ambient, 2)) < 0) return fail(error, kAmbientUnknown);
		const bool wrap = (k == fresh && w.on >= 0) || !same_state(cur, w);
		if (wrap && !wrap_jump(doc, keep, k, w, ambient, error)) return false;
	}
	if (clean || WriteScript(doc) != before) strafe_cleanup(doc, keep);
	return true;
}

// A strafebot token that the edit has made the first item of node 0 would be the pin by its place:
// when its part was not pinned before the edit (pinned) and the token is not the user's, it goes
// (the jumps are then given their states again, which pins from d where a pin is needed). A user's
// token there stays: nothing runs before it, so it decides the state from the start, as a pin does.
// TRUE when a token went.
inline bool drop_new_pins(SDocument& doc, SKeep& keep, const bool pinned[2])
{
	bool any = false;
	for (bool again = true; again;) {
		again = false;
		std::vector<SNode> nodes;
		BuildNodes(doc, nodes);
		std::vector<char> user;
		kept_items(doc, keep, user);
		for (int var = 1; var <= 2 && !again; ++var) {
			const int p = pin_item(doc, nodes, var);
			if (p < 0 || pinned[var - 1] || user[p]) continue;
			remove_lines_and_items(doc, std::vector<int>(), std::vector<int>(1, p), &keep);
			again = any = true;
		}
	}
	return any;
}

// After an edit of ordinary nodes (eEditDeleteNode and eEditMoveNode of an ordinary node,
// eEditSetHold): when drop_new_pins takes a jump's token from the front of node 0, every jump gets
// the state it had before that (d = ambient).
inline bool unpin_ordinary(SDocument& doc, SKeep& keep, const bool pinned[2], int ambient, std::string& error)
{
	std::vector<SStrafe> states;
	jump_states(doc, states);
	if (!drop_new_pins(doc, keep, pinned)) return true;
	return give_states(doc, keep, states, -1, ambient, true, error);
}

// ---- deleting and moving ----

// eEditDeleteJump: +jump, the airborne node, the ground wait, every landing release with a hold-on of
// the same key in the run (the nearest one before +jump, pair_landing_releases) together with that
// hold-on, the jump's own strafebot tokens (those of its run and of its ground node, not a next jump's
// run: the editor's) and the wait after landing when it is the jump's. Everything else stays, in
// order, at the end of the take-off node. Returns the number of strafebot tokens that went.
inline int delete_jump(SDocument& doc, int k, SKeep& keep)
{
	const SJumps an(doc);
	const SJump& jump = an.jumps[k];
	std::vector<int> lines, del;
	del.push_back(jump.item_plus_jump);
	del.push_back(jump.item_airborne);
	del.push_back(jump.item_minus_jump);
	del.push_back(jump.item_ground);
	std::vector<char> user;
	kept_items(doc, keep, user);
	const int g = jump.node + 2;
	const int end = takes_off(doc, an.nodes, g) ? run_begin(doc, an.nodes, g) : an.nodes[g].end_item;
	int strafe = 0;
	for (int i = jump.first_takeoff_item; i < end; ++i)
		if ((i < jump.item_plus_jump || i >= an.nodes[g].first_item) && is_strafe(doc.items[i]) && !user[i]) { del.push_back(i); ++strafe; }
	std::vector<int> press;
	pair_landing_releases(doc, jump, press);
	for (int i = jump.first_landing_release; i < jump.end_landing_release; ++i)
		if (press[i - jump.first_landing_release] >= 0) { del.push_back(press[i - jump.first_landing_release]); del.push_back(i); }
	if (jump.item_wait_after >= 0) del.push_back(jump.item_wait_after);
	for (int m = jump.node + 1; m <= jump.node_last; ++m) {
		const int ann = annotation_line(doc, an.nodes[m]);
		if (ann >= 0) lines.push_back(ann);
	}
	remove_lines_and_items(doc, lines, del, &keep);
	return strafe;
}

// eEditDeleteNode of a node that is no airborne or ground node: its wait, its annotation and its
// items except a take-off run, which joins the node before.
inline void delete_node_keep_run(SDocument& doc, int a, SKeep& keep)
{
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	const int r = run_begin(doc, nodes, a);
	std::vector<int> lines, del;
	const int w = nodes[a].wait_item;
	for (int i = w; i < (r >= 0 ? r : nodes[a].end_item); ++i) del.push_back(i);
	const int ann = annotation_line(doc, nodes[a]);
	if (ann >= 0) lines.push_back(ann);
	// A node that stands alone before the take-off run on its line, written as split_line_before writes
	// it (the wait, "; ", the run) on the line it split off the line above (SLine::split), was put there
	// by that split: taking it out joins the two lines again with the blanks the split took (E-M3 of the
	// whole-branch review, Task 20 of plan 2, and its fix round 1), so that a placing and its removal give
	// the text back byte for byte. A user's own layout of the same bytes is no split and stays. The mark
	// stays on the line while the lines around it change, so the line above must still end with the
	// separator the split left: otherwise it is a line the split never touched, and a join would merge
	// its last token with the run's first into one raw token (fix round 2).
	const int wline = doc.items[w].line;
	bool join = r == w + 1 && ann < 0 && item_first_on_line(doc, w) && doc.items[r].line == wline && w > 0 && doc.items[w - 1].line == wline - 1
		&& doc.lines[wline].split;
	if (join) {
		const std::string& above = doc.lines[wline - 1].raw;
		join = !above.empty() && above[above.size() - 1] == ';'
			&& doc.lines[wline].raw.compare(doc.items[w].end, doc.items[r].begin - doc.items[w].end, "; ") == 0;
	}
	const std::string blanks = join ? doc.lines[wline].split_blanks : std::string();
	remove_lines_and_items(doc, lines, del, &keep);
	if (join && wline < (int)doc.lines.size()) {
		const std::string rest = doc.lines[wline].raw;
		std::string::size_type b = 0;
		while (b < rest.size() && is_blank(rest[b])) ++b;
		doc.lines[wline - 1].raw += blanks + rest.substr(b);
		erase_line(doc, wline);
		analyse(doc);
	}
}

inline bool apply_edit(SDocument& doc, const SEdit& e, std::string& error);

inline bool move_node(SDocument& doc, const SEdit& e, SKeep& keep, std::string& error)
{
	const SJumps an(doc);
	const int node_count = (int)an.nodes.size();
	if (e.a <= 0 || e.a >= node_count || e.b < 0 || e.b >= node_count) return fail(error, "no such node (node 0 cannot be moved)");
	for (size_t i = 0; i < an.jumps.size(); ++i)
		if (an.jumps[i].item_wait_after >= 0 && an.jumps[i].node_last == e.a) return fail(error, "the wait after a landing moves with its jump");
	const int moved = an.inside(e.a);
	int m0, m1, lo, hi;                 // items [m0, m1) move, nodes [lo, hi] go
	if (moved >= 0) {
		const SJump& jump = an.jumps[moved];
		if (e.b == jump.node) return true;
		const int g = jump.node + 2;
		m0 = jump.first_takeoff_item;
		m1 = jump.item_wait_after >= 0 ? jump.item_wait_after + 1 : (takes_off(doc, an.nodes, g) ? run_begin(doc, an.nodes, g) : an.nodes[g].end_item);
		lo = jump.node + 1;
		hi = jump.node_last;
	}
	else {
		if (e.b == e.a || e.b == e.a - 1) return true;
		const int r = run_begin(doc, an.nodes, e.a);
		m0 = an.nodes[e.a].wait_item;
		m1 = r >= 0 ? r : an.nodes[e.a].end_item;
		lo = hi = e.a;
	}
	int dest = e.b;
	const int in = an.inside(e.b);
	if (in >= 0) dest = an.jumps[in].node_last;
	if ((e.b >= lo && e.b <= hi) || (dest >= lo && dest <= hi)) return fail(error, "the target is inside the moved material");

	std::vector<SStrafe> states;
	if (moved >= 0) jump_states(doc, states);
	const bool pinned[2] = { pin_item(doc, an.nodes, 1) >= 0, pin_item(doc, an.nodes, 2) >= 0 };
	std::vector<std::string> labels, texts;
	for (int m = lo; m <= hi; ++m) labels.push_back(an.nodes[m].label);
	for (int i = m0; i < m1; ++i) texts.push_back(item_text(doc, i));
	// the flags of the strafebot tokens that move go with them
	const int o0 = strafe_ordinal(doc, m0), o1 = strafe_ordinal(doc, m1);
	const std::vector<char> moved_flags(keep.user.begin() + o0, keep.user.begin() + o1);
	keep.user.erase(keep.user.begin() + o0, keep.user.begin() + o1);
	const bool no_final_eol = doc.lines.back().eol.empty();
	bool own_lines = item_first_on_line(doc, m0) && item_last_on_line(doc, m1 - 1);
	// an annotation line directly above the material's first line labels a node of the material, or
	// none (a take-off run that starts its own line): it moves with the material
	const int above = item_first_on_line(doc, m0) && is_annotation(doc, doc.items[m0].line - 1) ? doc.items[m0].line - 1 : -1;
	const int from = above >= 0 ? above : (own_lines ? doc.items[m0].line : 0);
	const int to = own_lines ? doc.items[m1 - 1].line + 1 : 0;
	if (own_lines) {
		// whether the lines can move as they are is decided before anything is erased: when they cannot,
		// the items move as text and every other line (comment, blank line) stays where it is
		SDocument trial = doc;
		trial.lines.erase(trial.lines.begin() + from, trial.lines.begin() + to);
		analyse(trial);
		std::vector<SNode> tn;
		BuildNodes(trial, tn);
		const int td = dest > hi ? dest - (hi - lo + 1) : dest;
		int tl = -1;
		own_lines = td < (int)tn.size() && new_line_place(trial, tn, td, tl);
	}
	std::vector<SLine> block;
	if (own_lines) {
		// the material has lines of its own: they move as they are, with the annotation above them and
		// every line between its items
		block.assign(doc.lines.begin() + from, doc.lines.begin() + to);
		doc.lines.erase(doc.lines.begin() + from, doc.lines.begin() + to);
		analyse(doc);
	}
	else {
		std::vector<int> lines, del;
		for (int m = lo; m <= hi; ++m) {
			const int ann = annotation_line(doc, an.nodes[m]);
			if (ann >= 0) lines.push_back(ann);
		}
		// an annotation that labels no node would label another one when the material's line goes
		if (above >= 0 && std::find(lines.begin(), lines.end(), above) == lines.end()) return fail(error, "the label cannot be kept");
		for (int i = m0; i < m1; ++i) del.push_back(i);
		remove_lines_and_items(doc, lines, del);
	}
	if (dest > hi) dest -= hi - lo + 1;
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	if (dest >= (int)nodes.size()) return fail(error, "no place for the node");
	{
		const int r = run_begin(doc, nodes, dest);
		int o = strafe_ordinal(doc, r >= 0 ? r : nodes[dest].end_item);
		if (o > (int)keep.user.size()) o = (int)keep.user.size();
		keep.user.insert(keep.user.begin() + o, moved_flags.begin(), moved_flags.end());
	}
	int line = -1;
	const bool verbatim = own_lines && new_line_place(doc, nodes, dest, line);
	if (verbatim) {
		for (size_t i = 0; i < block.size(); ++i) if (block[i].eol.empty()) block[i].eol = doc.default_eol;
		doc.lines.insert(doc.lines.begin() + line, block.begin(), block.end());
	}
	else {
		std::string text;
		for (size_t i = 0; i < texts.size(); ++i) text += (i ? "; " : "") + texts[i];
		if (!insert_after_split(doc, dest, text, true)) return fail(error, "no place for the node");
	}
	for (size_t i = 0; i + 1 < doc.lines.size(); ++i) if (doc.lines[i].eol.empty()) doc.lines[i].eol = doc.default_eol;
	if (no_final_eol) doc.lines.back().eol.clear();       // the file ends without a newline: so does the result
	analyse(doc);
	if (!verbatim)
		for (size_t m = 0; m < labels.size(); ++m) {
			if (labels[m].empty()) continue;
			std::string sub;
			if (!apply_edit(doc, MakeEdit(eEditSetLabel, dest + 1 + (int)m, 0, 0, 0.f, labels[m]), sub)) return fail(error, "the label cannot be kept");
			analyse(doc);
		}
	if (moved < 0) return unpin_ordinary(doc, keep, pinned, e.d, error);
	// a jump moved to the front of node 0 must not make its own strafebot tokens the pin: they go, and
	// the jump is wrapped again below
	const bool dropped = drop_new_pins(doc, keep, pinned);
	// every jump keeps its strafebot state, the moved one is wrapped at its new place
	const SJumps now(doc);
	const int p = now.at(dest);
	if (p < 0) return fail(error, "the moved jump was not found");
	const SStrafe own = states[moved];
	states.erase(states.begin() + moved);
	states.insert(states.begin() + p, own);
	return give_states(doc, keep, states, p, e.d, o1 > o0 || dropped, error);
}

// The edit itself (apply_edit). keep: the standings of the strafebot tokens and pinned: the parts
// pinned before the edit, both set by apply_edit for the kinds that may wrap jumps.
inline bool apply_kind(SDocument& doc, const SEdit& e, SKeep& keep, const bool pinned[2], std::string& error)
{
	std::vector<SNode> nodes;
	std::vector<SNodeState> st;
	BuildNodes(doc, nodes);
	const int node_count = (int)nodes.size();
	const int item_count = (int)doc.items.size();
	switch (e.kind) {
	case eEditInsertNode: {
		if (e.a < 0 || e.a >= node_count) return fail(error, "no such node");
		if (!valid_token_text(trim(e.text), error)) return false;
		const tasg::STokenInfo info = tasg::Classify(e.text);
		if (info.kind != tasg::eTokWait) return fail(error, "a node starts with a wait");
		int a = e.a;                      // b = 1 and b = 2 insert directly after e.a
		bool keep_own = false;            // node a has a plain row and a take-off run: its presses that hold from there on stay its own
		if (e.b == 1) {
			// into a jump's air: directly after the -jump of its airborne node, before its ground()
			const SJumps an(doc);
			const int j = an.inside(e.a);
			if (j < 0 || e.a != an.jumps[j].node + 1) return fail(error, "no jump's airborne node");
		}
		else if (e.b == 2) {
			// into a jump's wait after landing: directly after its ground node, before that wait, which
			// gives up the ticks the new wait costs (c = 2, value)
			const SJumps an(doc);
			const int j = an.inside(e.a);
			if (j < 0 || e.a != an.jumps[j].node + 2 || an.jumps[j].item_wait_after < 0) return fail(error, "no jump's ground node with a wait after landing");
		}
		if (e.b != 1 && e.b != 2) {
			a = insertion_node(doc, e.a);
			std::vector<SJump> before;
			FindJumps(doc, nodes, before);
			keep_own = !WaitInJump(before, a) && run_begin(doc, nodes, a) >= 0;
		}
		if (!insert_after_split(doc, a, CanonicalToken(e.text), true)) return fail(error, "no [script_event] section");
		analyse(doc);
		if (keep_own) keep_own_presses(doc, a);
		if (e.c == 2 || e.c == 3) {
			BuildNodes(doc, nodes);
			if (a + 2 < (int)nodes.size()) {
				const int w = nodes[a + 2].wait_item;
				if (doc.items[w].info.opcode == (e.c == 2 ? tasg::opWaitPH : tasg::opWaitMS)) {
					// A cost larger than the wait is refused, not clamped (E-M4): the sum would not stay.
					const float rest = doc.items[w].info.value - e.value;
					if (rest < 0.f) return fail(error, "the wait after it is shorter than what the new wait would take from it");
					set_wait_value(doc, w, rest);
				}
			}
		}
		else if (e.c == 1 && (info.opcode == tasg::opWaitPH || info.opcode == tasg::opWaitMS)) {
			BuildNodes(doc, nodes);
			if (a + 2 < (int)nodes.size()) {
				const int w = nodes[a + 2].wait_item;
				if (doc.items[w].info.opcode == info.opcode) {
					const float rest = doc.items[w].info.value - info.value;
					if (rest < 0.f) return fail(error, "the timer after it is shorter than the new timer's count");
					set_wait_value(doc, w, rest);
				}
			}
		}
		return true;
	}
	case eEditDeleteNode:
	case eEditDeleteJump: {
		if (e.a < 0 || e.a >= node_count || (e.kind == eEditDeleteNode && e.a == 0)) return fail(error, "no such node (node 0 cannot be deleted)");
		const SJumps an(doc);
		const int k = e.kind == eEditDeleteJump ? an.at(e.a) : an.inside(e.a);
		if (k < 0) {
			if (e.kind == eEditDeleteJump) return fail(error, "the node is no jump's take-off node");
			delete_node_keep_run(doc, e.a, keep);
			return unpin_ordinary(doc, keep, pinned, e.d, error);
		}
		std::vector<SStrafe> states;
		jump_states(doc, states);
		states.erase(states.begin() + k);
		const int gone = delete_jump(doc, k, keep);
		const bool dropped = drop_new_pins(doc, keep, pinned);
		return give_states(doc, keep, states, -1, e.d, gone > 0 || dropped, error);
	}
	case eEditMoveNode:
		return move_node(doc, e, keep, error);
	case eEditAddItem: {
		if (e.a < 0 || e.a >= node_count) return fail(error, "no such node");
		if (!valid_token_text(trim(e.text), error)) return false;
		if (tasg::Classify(e.text).kind == tasg::eTokWait) return fail(error, "a wait opens a node: use eEditInsertNode");
		const std::string token = CanonicalToken(e.text);
		const SNode& n = nodes[e.a];
		if (e.b >= 0 && e.b < n.end_item - n.first_item) insert_before_item(doc, n.first_item + e.b, token);
		else if (!append_to_node(doc, e.a, token, error)) return false;
		return true;
	}
	case eEditSetItem:
		if (e.a < 0 || e.a >= item_count) return fail(error, "no such item");
		if (!valid_token_text(trim(e.text), error)) return false;
		replace_item(doc, e.a, CanonicalToken(e.text));
		return true;
	case eEditDeleteItem:
		if (e.a < 0 || e.a >= item_count) return fail(error, "no such item");
		delete_item(doc, e.a);
		return true;
	case eEditMoveItem: {
		if (e.a < 0 || e.a >= item_count) return fail(error, "no such item");
		if (doc.items[e.a].kind == eItemWait) return fail(error, "a wait is moved with its node");
		const std::string text = item_text(doc, e.a);
		delete_item(doc, e.a);
		analyse(doc);
		BuildNodes(doc, nodes);
		if (e.b < 0 || e.b >= (int)nodes.size()) return fail(error, "no such node");
		const SNode& n = nodes[e.b];
		if (e.c >= 0 && e.c < n.end_item - n.first_item) insert_before_item(doc, n.first_item + e.c, text);
		else if (!append_to_node(doc, e.b, text, error)) return false;
		return true;
	}
	case eEditSetHold: {
		if (e.a < 0 || e.a >= node_count) return fail(error, "no such node");
		if (e.b < tasg::opHoldCrouch || e.b > tasg::opHoldAutosprint) return fail(error, "not a hold opcode");
		{
			const SJumps an(doc);
			const int j = an.inside(e.a);
			if (j >= 0 && e.a == an.jumps[j].node + 1) return fail(error, kAirborneTakesNothing);
			if (e.b == tasg::opHoldJump && an.at(e.a) >= 0) return fail(error, "the node is a jump's take-off node: edit the jump instead");
		}
		const unsigned bit = 1u << (e.b - 1);
		const bool want = e.c != 0;
		DeriveStates(doc, nodes, st);
		if (((st[e.a].holds & bit) != 0) == want) return true;
		for (int i = nodes[e.a].end_item - 1; i >= nodes[e.a].first_item; --i)
			if (doc.items[i].kind == eItemHold && doc.items[i].info.opcode == e.b) delete_item(doc, i);
		analyse(doc);
		BuildNodes(doc, nodes);
		DeriveStates(doc, nodes, st);
		if (((st[e.a].holds & bit) != 0) != want) {
			if (!append_to_node(doc, e.a, std::string(want ? "+" : "-") + kHoldNames[e.b - 1], error)) return false;
			analyse(doc);
			BuildNodes(doc, nodes);
		}
		for (int i = nodes[e.a].end_item; i < (int)doc.items.size(); ++i) {
			const SItem& it = doc.items[i];
			if (it.kind != eItemHold || it.info.opcode != e.b) continue;
			if (it.info.hold_on == want) delete_item(doc, i);
			break;
		}
		analyse(doc);
		return unpin_ordinary(doc, keep, pinned, e.d, error);
	}
	case eEditSetStrafebot: {
		if (e.a < 0 || e.a >= node_count) return fail(error, "no such node");
		if (e.b != 0 && e.b != 1) return fail(error, "strafebot is 0 or 1");
		if (e.c < -1 || e.c > 2) return fail(error, "side is 0, 1, 2 or -1");
		{
			const SJumps an(doc);
			const int j = an.inside(e.a);
			if (j >= 0 && e.a == an.jumps[j].node + 1) return fail(error, kAirborneTakesNothing);
		}
		DeriveStates(doc, nodes, st);
		const int ambient = e.d != 0 ? e.d : (e.value != 0.f ? 1 : 0);
		// Q2 of play test 2: a node that no token has decided yet runs with the ambient state. The state
		// the node runs with is that of the node's end (its own tokens included), the ambient value
		// where no token decides a part; a click on that state is no edit, and a click on another one
		// writes its tokens at this node only, never a pin at the head of the script (which would move
		// the ambient state of every jump before the node), and only for the part that differs.
		const bool need_on = st[e.a].strafebot < 0, need_side = e.c >= 0 && st[e.a].strafebot_side < 0;
		if ((need_on && ambient_part(ambient, 1) < 0) || (need_side && ambient_part(ambient, 2) < 0)) return fail(error, kAmbientUnknown);
		const int now_on = need_on ? ambient_part(ambient, 1) : st[e.a].strafebot;
		const int now_side = e.c < 0 ? -1 : need_side ? ambient_part(ambient, 2) : st[e.a].strafebot_side;
		if (e.a > 0 && now_on == e.b && (e.b == 0 || e.c < 0 || now_side == e.c)) return true;
		const int before_on = e.a == 0 ? -1 : st[e.a - 1].strafebot >= 0 ? st[e.a - 1].strafebot : ambient_part(ambient, 1);
		const int before_side = e.a == 0 ? -1 : st[e.a - 1].strafebot_side >= 0 ? st[e.a - 1].strafebot_side : ambient_part(ambient, 2);
		// Turning the bot on writes both tokens (state and side) where the console's value decided them
		// before, so that the jumps after the node do not run on the console's side (minor 16).
		const bool both = e.b == 1 && e.c >= 0;
		if (e.c >= 0) set_strafe_var(doc, e.a, 2, e.c, before_side, both);
		set_strafe_var(doc, e.a, 1, e.b, before_on, both);
		return true;
	}
	case eEditPinStrafebot:
		if (e.b != 0 && e.b != 1) return fail(error, "strafebot is 0 or 1");
		if (e.c < 0 || e.c > 2) return fail(error, "side is 0, 1 or 2");
		pin_part(doc, 1, e.b);
		pin_part(doc, 2, e.c);
		return true;
	case eEditSetZone: {
		const std::string text = tasg::FormatZoneText(e.zone);
		if (e.a == -1) return apply_edit(doc, MakeEdit(eEditSetHeader, 2, 0, 0, 0.f, text), error);
		if (e.a < 0 || e.a >= item_count) return fail(error, "no such item");
		if (doc.items[e.a].info.opcode != tasg::opWaitZone) return fail(error, "the item is not a zone");
		replace_item(doc, e.a, text);
		return true;
	}
	case eEditSetValue: {
		if (e.a < 0 || e.a >= item_count) return fail(error, "no such item");
		const SItem& it = doc.items[e.a];
		const int op = it.info.opcode;
		const bool numeric = (it.kind == eItemFunction) || (it.kind == eItemWait && (op == tasg::opWaitPH || op == tasg::opWaitMS || op == tasg::opWaitLoadingStage || op == tasg::opWaitLevelChange));
		if (!numeric) return fail(error, "the item has no number");
		// A number the script can hold: finite; a wait's count is not negative, and the counts of physics
		// steps and loading stages are whole numbers.
		if (!(e.value == e.value) || e.value > 3.402823466e+38f || e.value < -3.402823466e+38f) return fail(error, "the value is not a finite number");
		if (it.kind == eItemWait && e.value < 0.f) return fail(error, "a wait's count cannot be negative");
		// The answer to the change-level box is 0 (No) or 1 (Yes).
		if (it.kind == eItemWait && op == tasg::opWaitLevelChange && e.value != 0.f && e.value != 1.f) return fail(error, "the answer is 0 or 1");
		if ((op == tasg::opWaitPH || op == tasg::opWaitLoadingStage) && it.kind == eItemWait && floorf(e.value) != e.value)
			return fail(error, "the count of this wait is a whole number");
		// A wait keeps the spelling of its argument (set_wait_value); a function's is written anew.
		const bool set = it.kind == eItemWait ? set_wait_value(doc, e.a, e.value) : set_argument(doc, e.a, tasg::FormatFloatShortest(e.value));
		if (!set) return fail(error, "the item has no argument");
		return true;
	}
	case eEditSetHeader: {
		if (e.a < 0 || e.a > 4) return fail(error, "no such header key");
		const std::string key = kHeaderKeys[e.a];
		const std::string value = trim(e.text);
		for (size_t i = 0; i < value.size(); ++i)
			if (value[i] == '\r' || value[i] == '\n' || value[i] == '\0' || value[i] == '\x1A') return fail(error, "a value cannot hold a line break, 0x00 or 0x1A");
		int found = -1, last_line = -1;
		for (int i = 0; i < (int)doc.lines.size(); ++i) {
			if (doc.lines[i].section != 1) continue;
			const std::string t = trim(doc.lines[i].raw);
			if (t.empty()) continue;
			last_line = i;
			const std::string::size_type eq = t.find('=');
			if (eq != std::string::npos && !is_header(t) && lower(trim(t.substr(0, eq))) == key) found = i;
		}
		if (found >= 0) {
			std::string& raw = doc.lines[found].raw;
			const std::string::size_type eq = raw.find('=');
			std::string::size_type vb, ve;
			value_span(raw, eq, vb, ve);
			raw.replace(vb, ve - vb, value);
		}
		else {
			if (last_line < 0) return fail(error, "no [script_stats] section");
			insert_line(doc, last_line + 1, key + " = " + value);
		}
		return true;
	}
	case eEditSetEditorValue: {
		const std::string::size_type eq = e.text.find('=');
		if (eq == std::string::npos) return fail(error, "the text is key=value");
		const std::string key = trim(e.text.substr(0, eq)), value = trim(e.text.substr(eq + 1));
		if (key.empty()) return fail(error, "empty key");
		for (size_t i = 0; i < e.text.size(); ++i)
			if (e.text[i] == '\r' || e.text[i] == '\n' || e.text[i] == '\0' || e.text[i] == '\x1A') return fail(error, "a value cannot hold a line break, 0x00 or 0x1A");
		int found = -1, last_line = -1;
		for (int i = 0; i < (int)doc.lines.size(); ++i) {
			if (doc.lines[i].section != 3) continue;
			const std::string t = trim(doc.lines[i].raw);
			if (t.empty()) continue;
			last_line = i;
			const std::string::size_type q = t.find('=');
			if (q != std::string::npos && !is_header(t) && lower(trim(t.substr(0, q))) == lower(key)) found = i;
		}
		if (found >= 0) {
			std::string& raw = doc.lines[found].raw;
			const std::string::size_type q = raw.find('=');
			std::string::size_type vb = q + 1, ve = raw.size();
			while (vb < ve && is_space(raw[vb])) ++vb;
			while (ve > vb && is_space(raw[ve - 1])) --ve;
			raw.replace(vb, ve - vb, value);
		}
		else if (last_line >= 0) insert_line(doc, last_line + 1, key + " = " + value);
		else {
			if (!doc.lines.empty() && !trim(doc.lines.back().raw).empty()) insert_line(doc, (int)doc.lines.size(), "");
			insert_line(doc, (int)doc.lines.size(), "[editor]");
			insert_line(doc, (int)doc.lines.size(), key + " = " + value);
		}
		return true;
	}
	case eEditSetLabel: {
		if (e.a <= 0 || e.a >= node_count) return fail(error, "no such node (node 0 has no label)");
		if (e.text.find('"') != std::string::npos || e.text.find('\n') != std::string::npos || e.text.find('\r') != std::string::npos
			|| e.text.find('\0') != std::string::npos || e.text.find('\x1A') != std::string::npos)
			return fail(error, "a label cannot hold '\"' or a line break");
		const SNode& n = nodes[e.a];
		const int line = doc.items[n.wait_item].line;
		for (int i = n.wait_item - 1; i >= 0 && doc.items[i].line == line; --i)
			if (doc.items[i].kind == eItemWait) return fail(error, "the node's wait is not the first wait of its line");
		const int ann = annotation_line(doc, n);
		if (ann >= 0) {
			std::string& raw = doc.lines[ann].raw;
			std::string old;
			std::string::size_type vb, ve;
			if (parse_label(raw, old, vb, ve)) {
				if (!e.text.empty()) raw.replace(vb, ve - vb, e.text);
				else {
					std::string::size_type b = vb - 7;
					while (b > 0 && is_blank(raw[b - 1])) --b;
					raw.erase(b, ve + 1 - b);
					if (trim(raw) == ";@") erase_line(doc, ann);
				}
			}
			else if (!e.text.empty()) raw += " label=\"" + e.text + "\"";
		}
		else if (!e.text.empty()) insert_line(doc, line, ";@ label=\"" + e.text + "\"");
		return true;
	}
	case eEditInsertJump: {
		if (e.a < 0 || e.a >= node_count) return fail(error, "no such node");
		if (e.b < -1 || e.b > 1) return fail(error, "strafed is 0, 1 or -1");
		if (e.c < -1 || e.c > 2) return fail(error, "side is 0, 1, 2 or -1");
		const std::string::size_type bar = e.text.find('|');
		std::string keys = trim(e.text.substr(0, bar));
		const bool once = !keys.empty() && keys[0] == '!';
		if (once) keys = trim(keys.substr(1));
		std::vector<std::string> names, run;      // the names released after the landing; the run's tokens before +jump
		for (std::string::size_type p = 0; p < keys.size();) {
			while (p < keys.size() && is_space(keys[p])) ++p;
			std::string::size_type q = p;
			while (q < keys.size() && !is_space(keys[q])) ++q;
			if (q > p) {
				const std::string word = keys.substr(p, q - p);
				if (tasg::Classify(word).kind == tasg::eTokFunction) run.push_back(CanonicalToken(word));
				else if (word.find('(') != std::string::npos) {
					// A function word the language does not take (yaw(abc)): its own reason, not "not a hold name".
					if (!valid_token_text(word, error)) return false;
					error = "not a function the script takes: " + word;
					return false;
				}
				else {
					const bool held = word[0] == '+';
					const std::string name = lower(held ? word.substr(1) : word);
					if (!hold_name_opcode(name) || name == "jump") return fail(error, "not a hold name");
					run.push_back("+" + name);
					if (!held) names.push_back(name);
				}
			}
			p = q;
		}
		std::vector<std::string> landing;           // the ground node's tokens after the landing releases
		for (std::string::size_type p = bar == std::string::npos ? e.text.size() : bar + 1; p < e.text.size();) {
			std::string::size_type q = e.text.find(';', p);
			if (q == std::string::npos) q = e.text.size();
			const std::string token = trim(e.text.substr(p, q - p));
			p = q + 1;
			if (token.empty()) continue;
			if (!valid_token_text(token, error)) return false;
			SItem it = SItem();
			it.info = tasg::Classify(token);
			it.kind = item_kind(it.info.kind);
			if (it.kind == eItemWait) return fail(error, "a wait opens a node: the landing takes no wait");
			if (is_strafe(it)) return fail(error, "a jump's strafebot tokens are written by the document");
			if (it.kind == eItemHold && it.info.opcode == tasg::opHoldJump) return fail(error, "the jump's own key is written by the document: the landing takes no +jump or -jump");
			landing.push_back(CanonicalToken(token));
		}
		std::string line;
		for (size_t i = 0; i < run.size(); ++i) line += run[i] + "; ";
		line += "+jump; airborne(); -jump; ground()";
		if (once) for (size_t i = 0; i < names.size(); ++i) line += "; -" + names[i];
		for (size_t i = 0; i < landing.size(); ++i) line += "; " + landing[i];
		if (e.value >= 0.f) line += "; waitPH(" + tasg::FormatFloatShortest(e.value) + ")";
		const int a = insertion_node(doc, e.a);
		std::vector<SStrafe> states;
		jump_states(doc, states);
		if (!insert_after_split(doc, a, line, false)) return fail(error, "no [script_event] section");
		analyse(doc);
		const SJumps an(doc);
		const int p = an.at(a);
		if (p < 0 || an.jumps.size() != states.size() + 1) return fail(error, "the jump cannot be put there");
		// a plain jump where the on-state is ambient runs with the ambient state, like every jump there,
		// unless d says that the ambient state is on; the state is the one in force behind the user's
		// tokens that now stand directly before the new jump
		const bool ambient_here = strafe_state(doc, wrap_place(doc, keep, an.jumps[p])).on < 0;
		// a part of -1 (b = -1, or c = -1 when strafed): the ambient state, as give_states treats it
		const SStrafe s = { e.b == 1 ? 1 : e.b < 0 ? -1 : (ambient_here && ambient_part(e.d, 1) != 1 ? -1 : 0), e.b == 1 ? e.c : -1 };
		states.insert(states.begin() + p, s);
		return give_states(doc, keep, states, p, e.d, false, error);
	}
	case eEditSetJumpStrafed: {
		if (e.b != 0 && e.b != 1) return fail(error, "strafed is 0 or 1");
		if (e.c < 0 || e.c > 2) return fail(error, "side is 0, 1 or 2");
		const SJumps an(doc);
		const int k = e.a >= 0 && e.a < node_count ? an.at(e.a) : -1;
		if (k < 0) return fail(error, "the node is no jump's take-off node");
		std::vector<SStrafe> states;
		jump_states(doc, states);
		const SStrafe s = { e.b, e.b ? e.c : -1 };
		if (same_state(states[k], s)) return true;
		states[k] = s;
		return give_states(doc, keep, states, -1, e.d, false, error);
	}
	case eEditReplaceText: {
		if (e.a < 0 || e.b < 0 || e.a + e.b > (int)doc.lines.size()) return fail(error, "no such lines");
		const bool last_without_eol = e.a + e.b == (int)doc.lines.size() && e.b > 0 && doc.lines.back().eol.empty();
		std::vector<SLine> fresh;
		std::string::size_type b = 0;
		for (;;) {
			const std::string::size_type p = e.text.find('\n', b);
			SLine l;
			l.section = 0;
			l.raw = e.text.substr(b, p == std::string::npos ? std::string::npos : p - b);
			if (!l.raw.empty() && l.raw[l.raw.size() - 1] == '\r') l.raw.erase(l.raw.size() - 1);
			l.eol = doc.default_eol;
			fresh.push_back(l);
			if (p == std::string::npos) break;
			b = p + 1;
		}
		if (last_without_eol) fresh.back().eol.clear();
		doc.lines.erase(doc.lines.begin() + e.a, doc.lines.begin() + e.a + e.b);
		doc.lines.insert(doc.lines.begin() + e.a, fresh.begin(), fresh.end());
		return true;
	}
	}
	return fail(error, "unknown edit");
}

// Applies the edit to doc (a copy); the caller keeps it only on success. An edit that may wrap jumps
// takes the standings of the strafebot tokens first (SKeep); one that must leave every user's token
// as it is (all of them but eEditDeleteNode and eEditMoveNode of an ordinary node, which delete or
// move that node's tokens) checks at the end that their texts are all there, in order.
inline bool apply_edit(SDocument& doc, const SEdit& e, std::string& error)
{
	SKeep keep;
	bool pinned[2] = { false, false };
	bool check = false;
	switch (e.kind) {
	case eEditInsertJump: case eEditSetJumpStrafed: case eEditDeleteJump: case eEditDeleteNode: case eEditMoveNode: case eEditSetHold: {
		keep_init(doc, keep);
		const SJumps an(doc);
		pinned[0] = pin_item(doc, an.nodes, 1) >= 0;
		pinned[1] = pin_item(doc, an.nodes, 2) >= 0;
		check = !((e.kind == eEditDeleteNode || e.kind == eEditMoveNode) && an.inside(e.a) < 0);
		break;
	}
	default: break;
	}
	std::vector<std::string> before, after;
	if (check) user_texts(doc, keep, before);
	if (!apply_kind(doc, e, keep, pinned, error)) return false;
	if (!check) return true;
	analyse(doc);
	user_texts(doc, keep, after);
	if (after != before || (int)keep.user.size() != strafe_total(doc)) return fail(error, "internal error: the edit would change a strafebot token of the user");
	return true;
}

inline std::string int_text(int v)
{
	std::string t;
	const bool negative = v < 0;
	unsigned u = negative ? 0u - (unsigned)v : (unsigned)v;
	do { t.insert(t.begin(), (char)('0' + u % 10)); u /= 10; } while (u);
	return negative ? "-" + t : t;
}

inline int jump_count(const SDocument& doc) { const SJumps an(doc); return (int)an.jumps.size(); }

// TRUE when the edited document has a section header or a comment line that the document before it
// did not have (counted by their texts): a token that starts with '[' and ends with ']', or starts
// with "//", came to stand first on its line, and the line changed its kind (every item after a header
// leaves [script_event]). The lines an edit writes itself are not counted: a label (";@") of
// eEditSetLabel and the [editor] header of eEditSetEditorValue; for every other kind they count as
// the other lines do.
inline bool line_kind_changed(const SDocument& before, const SDocument& after, int kind)
{
	std::vector<std::string> had;
	for (size_t i = 0; i < before.lines.size(); ++i) {
		const std::string t = trim(before.lines[i].raw);
		if (is_header(t) || is_comment(t)) had.push_back(t);
	}
	for (size_t i = 0; i < after.lines.size(); ++i) {
		const std::string t = trim(after.lines[i].raw);
		if (!(is_header(t) || is_comment(t))) continue;
		if ((kind == eEditSetLabel && t.compare(0, 2, ";@") == 0) || (kind == eEditSetEditorValue && lower(t) == "[editor]")) continue;
		const std::vector<std::string>::iterator it = std::find(had.begin(), had.end(), t);
		if (it == had.end()) return true;
		had.erase(it);
	}
	return false;
}

}   // namespace doc_detail

bool ApplyEdit(SDocument& doc, const SEdit& edit, std::string* out_error)
{
	std::string error;
	if (doc.read_only) error = "the document is read-only: " + doc.read_only_reason;
	else {
		// the guard: the number of jumps changes only as the edit's kind demands
		const int before = doc_detail::jump_count(doc);
		int delta = 0, delta_also = 0;          // the jump counts an edit may leave: before + delta, or before + delta_also
		bool any = false;
		switch (edit.kind) {
		case eEditInsertJump: delta = 1; break;
		case eEditInsertNode: delta = edit.b == 1 ? -1 : 0; break;        // into a jump's air: that jump is no compound any more
		case eEditDeleteJump: delta = -1; break;
		case eEditDeleteNode: case eEditMoveNode: {
			// a jump's node: the jump goes (a move takes the whole jump along); the only wait in a broken
			// jump's air: the jump is formed again
			const doc_detail::SJumps an(doc);
			if (an.inside(edit.a) >= 0) delta = edit.kind == eEditDeleteNode ? -1 : 0;
			else if (doc_detail::alone_in_a_jumps_air(doc, an.nodes, edit.a)) delta = 1;
			// a move of that wait to directly after its take-off node (one row up) leaves the jump broken
			delta_also = edit.kind == eEditMoveNode && delta == 1 && (edit.b == edit.a || edit.b == edit.a - 1) ? 0 : delta;
			break;
		}
		case eEditSetItem: case eEditDeleteItem: case eEditMoveItem: case eEditReplaceText: any = true; break;
		default: break;
		}
		if (edit.kind != eEditDeleteNode && edit.kind != eEditMoveNode) delta_also = delta;
		SDocument copy = doc;
		if (doc_detail::apply_edit(copy, edit, error)) {
			if (!doc_detail::analyse(copy)) error = "the result is not a script: " + copy.read_only_reason;
			else if (copy.read_only) error = "the result cannot be kept: " + copy.read_only_reason;
			// The text of the lines is the user's own in eEditReplaceText; any other edit keeps every line's kind.
			else if (edit.kind != eEditReplaceText && doc_detail::line_kind_changed(doc, copy, edit.kind))
				error = "refused: the edit would make a line a section header or a comment (a token that starts with '[' or '//' would stand first on its line)";
			else {
				const int after = doc_detail::jump_count(copy);
				if (!any && after != before + delta && after != before + delta_also) {
					error = "refused: the edit would change the number of jumps from " + doc_detail::int_text(before) + " to " + doc_detail::int_text(after)
						+ " (this kind of edit allows " + doc_detail::int_text(before + delta) + ")";
				}
				else { doc = copy; return true; }
			}
		}
	}
	if (out_error) *out_error = error;
	return false;
}

bool CopyRow(const SDocument& doc, int node, SRowCopy& out)
{
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	std::vector<SJump> jumps;
	FindJumps(doc, nodes, jumps);
	out = SRowCopy();
	out.jump = false; out.on = out.side = -1; out.after = -1.f;
	if (node <= 0 || node >= (int)nodes.size()) return false;
	std::vector<int> shown;           // what the row shows as its own (RowItems): that is what the copy carries
	int first_landing = 0;
	for (size_t k = 0; k < jumps.size(); ++k) {
		const SJump& j = jumps[k];
		if (node <= j.node || node > j.node_last) continue;
		out.jump = true;
		// the keys for this jump only, paired as eEditDeleteJump pairs them: their releases are derived again
		std::vector<int> press;
		doc_detail::pair_landing_releases(doc, j, press);
		std::vector<bool> paired(doc.items.size(), false);
		for (size_t r = 0; r < press.size(); ++r) if (press[r] >= 0) { paired[press[r]] = true; paired[j.first_landing_release + r] = true; }
		RowItems(doc, nodes, jumps, node, (int)k, shown, &first_landing);
		for (int s = 0; s < (int)shown.size(); ++s) {
			const int i = shown[s];
			const SItem& it = doc.items[i];
			if (s >= first_landing) { if (!paired[i]) out.items.push_back(doc_detail::item_text(doc, i)); continue; }
			if (it.kind != eItemHold) { out.run.push_back(CanonicalToken(doc_detail::item_text(doc, i))); continue; }
			std::string name = doc_detail::trim(doc_detail::item_text(doc, i));
			if (!name.empty() && name[0] == '+') name = doc_detail::trim(name.substr(1));
			out.run.push_back((paired[i] ? "" : "+") + doc_detail::lower(name));
		}
		const doc_detail::SStrafe s = doc_detail::strafe_state(doc, j.item_plus_jump);
		out.on = s.on; out.side = s.on == 1 ? s.side : -1;
		if (j.item_wait_after >= 0) out.after = doc.items[j.item_wait_after].info.value;
		return true;
	}
	out.wait = doc_detail::item_text(doc, nodes[node].wait_item);
	RowItems(doc, nodes, jumps, node, -1, shown);
	for (size_t s = 0; s < shown.size(); ++s) out.items.push_back(doc_detail::item_text(doc, shown[s]));      // the user's strafebot tokens too
	return true;
}

SEdit JumpCopyEdit(const SRowCopy& copy, int a, int d)
{
	std::string text;
	for (size_t i = 0; i < copy.run.size(); ++i) text += (i ? " " : "!") + copy.run[i];
	for (size_t i = 0; i < copy.items.size(); ++i) text += (i ? "; " : "|") + copy.items[i];
	return MakeEdit(eEditInsertJump, a, copy.on, copy.on == 1 ? copy.side : -1, copy.after, text, d);
}

void CHistory::Clear()
{
	m_undo.clear();
	m_redo.clear();
	m_group_redo.clear();
	m_group_depth = 0;
	m_group_recorded = false;
}

void CHistory::Record(const SDocument& before)
{
	if (m_group_depth > 0) {
		if (m_group_recorded) return;
		m_group_recorded = true;
	}
	m_undo.push_back(before);
	m_redo.clear();
}

void CHistory::BeginGroup()
{
	if (m_group_depth++ == 0) {
		m_group_recorded = false;
		m_group_redo = m_redo;
	}
}

void CHistory::EndGroup()
{
	if (m_group_depth > 0 && --m_group_depth == 0) m_group_redo.clear();
}

bool CHistory::CancelGroup()
{
	if (m_group_depth == 0) return false;
	const bool recorded = m_group_recorded;
	if (recorded && !m_undo.empty()) m_undo.pop_back();
	m_redo.swap(m_group_redo);
	m_group_redo.clear();
	m_group_depth = 0;
	m_group_recorded = false;
	return recorded;
}

bool CHistory::Undo(SDocument& doc)
{
	if (m_undo.empty()) return false;
	m_redo.push_back(doc);
	doc = m_undo.back();
	m_undo.pop_back();
	return true;
}

bool CHistory::Redo(SDocument& doc)
{
	if (m_redo.empty()) return false;
	m_undo.push_back(doc);
	doc = m_redo.back();
	m_redo.pop_back();
	return true;
}

bool CHistory::CanUndo() const { return !m_undo.empty(); }
bool CHistory::CanRedo() const { return !m_redo.empty(); }

}
