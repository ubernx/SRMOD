// Definitions of SrmEdProject.h. No precompiled header, /std:c++17.

#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <charconv>
#include "SrmEdProject.h"

namespace srmd { namespace ed {

namespace {

using namespace srmui;

const float kMaxCoordinate = 1e5f, kMaxAngle = 1e5f;

bool Within(float v, float lo, float hi) { return EdFinite(v) && v >= lo && v <= hi; }
bool TimeOk(int64_t t) { return t >= 0 && t <= kCamMaxTime; }

// A terminated name of a-z 0-9 _ -, empty allowed.
template <size_t N> bool NameOk(const char (&name)[N])
{
	for (size_t i = 0; i < N; ++i)
	{
		const char c = name[i];
		if (!c) return true;
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
	}
	return false;
}
bool PlainChar(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }
// As EdNameText leaves one; empty allowed.
template <size_t N> bool NameTextOk(const char (&name)[N])
{
	for (size_t i = 0; i < N && i < (size_t)kEdNameSize; ++i)
	{
		const unsigned char c = (unsigned char)name[i];
		if (!c) return !i || (name[0] != ' ' && name[i - 1] != ' ');
		if (c < 32 || c == 127) return false;
	}
	return false;
}
// A terminated text of one line, Windows-1251. It is shown and compared, never used as a file name.
bool LineOk(const char* text, size_t size)
{
	for (size_t i = 0; i < size; ++i)
	{
		const unsigned char c = (unsigned char)text[i];
		if (!c) return true;
		if (c < 32 || c == 127) return false;
	}
	return false;
}

// ---------------------------------------------------------------------------------------------
// Writing and reading of one line
// ---------------------------------------------------------------------------------------------
template <class T> void PutNumber(std::string& out, T v)
{
	char b[32];
	const std::to_chars_result r = std::to_chars(b, b + sizeof(b), v);
	out.append(b, r.ptr);
}
template <class T> void Put(std::string& out, const char* before, T v) { out += before; PutNumber(out, v); }
void PutFloats(std::string& out, const char* before, const float* v, int count)
{
	out += before;
	for (int i = 0; i < count; ++i) { if (i) out += ','; PutNumber(out, v[i]); }
}

void PutName(std::string& out, const char* name)
{
	static const char digits[] = "0123456789abcdef";
	for (; *name; ++name)
		if (PlainChar(*name)) out += *name;
		else { out += '%'; out += digits[(unsigned char)*name >> 4]; out += digits[*name & 15]; }
}

struct SText                                                     // a piece of the file
{
	const char* p; const char* end;
	bool   Empty() const { return p == end; }
	size_t Size() const { return (size_t)(end - p); }
	bool   Is(const char* s) const { return Size() == strlen(s) && !memcmp(p, s, Size()); }
	SText  Cut(char c)                                           // what is before the next c, or everything; steps over the c
	{
		SText head = { p, p };
		while (head.end != end && *head.end != c) ++head.end;
		p = head.end == end ? end : head.end + 1;
		return head;
	}
	SText  Word() { while (p != end && *p == ' ') ++p; return Cut(' '); }
	SText  Line() { SText line = Cut('\n'); if (!line.Empty() && line.end[-1] == '\r') --line.end; return line; }
	bool   Ascii() const { for (const char* c = p; c != end; ++c) if (*c < 32 || *c > 126) return false; return true; }
};

template <class T> bool Get(SText t, T& v)
{
	const std::from_chars_result r = std::from_chars(t.p, t.end, v);
	return r.ec == std::errc() && r.ptr == t.end && !t.Empty();
}
bool Get(SText t, bool& v) { int n; if (!Get(t, n) || (n != 0 && n != 1)) return false; v = n == 1; return true; }
bool GetFloats(SText t, float* v, int count)
{
	for (int i = 0; i < count; ++i) if (!Get(t.Cut(','), v[i]) || !EdFinite(v[i])) return false;
	return t.Empty() && t.p[-1] != ',';
}
template <size_t N> bool GetText(SText t, char (&out)[N])        // an empty one is all right: name=
{
	if (t.Size() >= N) return false;
	memset(out, 0, N);
	memcpy(out, t.p, t.Size());
	return true;
}
// A name as PutName writes it, and only so: one text has one form.
template <size_t N> bool GetName(SText t, char (&out)[N])
{
	const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
	memset(out, 0, N);
	size_t n = 0;
	for (size_t i = 0; i < t.Size(); ++i)
	{
		char c = t.p[i];
		if (c == '%')
		{
			const int hi = i + 2 < t.Size() ? digit(t.p[i + 1]) : -1, lo = i + 2 < t.Size() ? digit(t.p[i + 2]) : -1;
			if (hi < 0 || lo < 0) return false;
			c = (char)(hi * 16 + lo);
			if (PlainChar(c) || (unsigned char)c < 32) return false;
			i += 2;
		}
		else if (!PlainChar(c)) return false;
		if (n + 1 >= N) return false;
		out[n++] = c;
	}
	return NameTextOk(out);
}
int Choice(SText t, const char* const* words, int count)
{
	for (int i = 0; i < count; ++i) if (t.Is(words[i])) return i;
	return -1;
}

// The fields of a line, name=value in any order. Every Get takes one; what is left over is unknown or repeated.
class CFields
{
public:
	bool Split(SText line)
	{
		m_count = 0;
		for (SText word = line.Word(); !word.Empty(); word = line.Word())
		{
			if (m_count == kMax) return false;
			m_name[m_count] = word.Cut('=');
			if (word.p[-1] != '=') return false;
			m_value[m_count++] = word;
		}
		return true;
	}
	bool Take(const char* name, SText& value)
	{
		for (int i = 0; i < m_count; ++i)
			if (m_name[i].Is(name)) { value = m_value[i]; --m_count; m_name[i] = m_name[m_count]; m_value[i] = m_value[m_count]; return true; }
		return false;
	}
	template <class T> bool Number(const char* name, T& v) { SText t; return Take(name, t) && Get(t, v); }
	bool Floats(const char* name, float* v, int count) { SText t; return Take(name, t) && GetFloats(t, v, count); }
	template <size_t N> bool Text(const char* name, char (&out)[N]) { SText t; return Take(name, t) && GetText(t, out); }
	template <size_t N> bool Name(const char* name, char (&out)[N]) { SText t; return Take(name, t) && GetName(t, out); }
	bool Word(const char* name, const char* const* words, int count, int& v) { SText t; return Take(name, t) && (v = Choice(t, words, count)) >= 0; }
	bool Done() const { return m_count == 0; }
private:
	enum { kMax = 16 };
	SText m_name[kMax], m_value[kMax];
	int m_count;
};

// A time of the project through the take's map; a negative one stays, and none passes the editor's limit.
int64_t MapTime(const IEdModel& m, bool to_file, int64_t t)
{
	if (t < 0) return t;
	const int64_t r = to_file ? m.FileOfDemo(t) : m.DemoOfFile(t);
	return r < 0 ? t : r > kCamMaxTime && t <= kCamMaxTime ? kCamMaxTime : r;
}
// The map rises, so in <= out holds; an out that lay behind its in stays behind it.
void MapEdges(const IEdModel& m, bool to_file, int64_t& in, int64_t& out)
{
	const bool behind = out > in;
	in = MapTime(m, to_file, in);
	out = MapTime(m, to_file, out);
	if (behind && out <= in) out = in + 1;
}
// One after the other: a time that the map puts on or before the one before lies 1 us behind it.
int64_t MapAfter(const IEdModel& m, bool to_file, int64_t t, bool first, int64_t before)
{
	const int64_t r = MapTime(m, to_file, t);
	return !first && r <= before ? before + 1 : r;
}
void MapProject(SEdProject& p, const IEdModel& m, bool to_file)
{
	for (size_t i = 0; i < p.ranges.size(); ++i) MapEdges(m, to_file, p.ranges[i].t_in, p.ranges[i].t_out);
	for (size_t i = 0; i < p.bookmarks.size(); ++i) p.bookmarks[i].t_us = MapTime(m, to_file, p.bookmarks[i].t_us);
	for (size_t i = 0; i < p.speed.size(); ++i) p.speed[i].t_us = MapAfter(m, to_file, p.speed[i].t_us, !i, i ? p.speed[i - 1].t_us : 0);
	for (size_t i = 0; i < p.shots.size(); ++i)
	{
		SCamShot& s = p.shots[i];
		MapEdges(m, to_file, s.t_in, s.t_out);
		if (s.kind == eShotFreeze) continue;                    // its t_first and keys are film time
		std::vector<SCamKey>& key = s.path.key;
		if (key.empty()) { s.t_first = MapTime(m, to_file, s.t_first); continue; }
		// Every key at its own time: the stretches of the path follow the map.
		int64_t first = 0, before = 0;
		for (size_t k = 0; k < key.size(); ++k)
		{
			before = MapAfter(m, to_file, s.t_first + key[k].t_us, !k, before);
			if (!k) first = before;
			key[k].t_us = before - first;
		}
		s.t_first = first;
	}
}

const char* const kShotKind[eShotCount] = { "path", "first", "third", "follow", "freeze" };
const char* const kFxLayerName[FxLayerCount] = { "gi", "reflection", "ao", "hdr", "curves" };
const char* const kHudXfName[eHudXfCount] = { "timer", "speedometer", "position" };
const char* const kViewName[] = { "default", "free", "follow", "first", "third", "path" };                // EEdViewId
const int kViewCount = 6;

}   // namespace

// ---------------------------------------------------------------------------------------------
// The project
// ---------------------------------------------------------------------------------------------
SEdProject EdProjectDefault()
{
	SEdProject p = {};
	p.hud_groups = kEdHudFirstPerson;
	p.hud_model = true;
	strcpy_s(p.preset, "1080p60");
	return p;
}

void EdNameReduce(const char* text, char* out, size_t size)
{
	if (!size) return;
	size_t n = 0;
	for (; text && *text && n + 1 < size; ++text)
	{
		const char c = *text >= 'A' && *text <= 'Z' ? (char)(*text + 32) : *text;
		out[n++] = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ? c : '_';
	}
	out[n] = 0;
}

void EdNameText(const char* text, char (&out)[kEdNameSize])
{
	memset(out, 0, sizeof(out));
	size_t n = 0;
	for (; text && *text && n + 1 < sizeof(out); ++text)
		if ((unsigned char)*text >= 32 && *text != 127 && (n || *text != ' ')) out[n++] = *text;
	while (n && out[n - 1] == ' ') out[--n] = 0;
}

size_t EdKeyCount(const SEdProject& p)
{
	size_t n = 0;
	for (size_t i = 0; i < p.shots.size(); ++i) n += p.shots[i].path.key.size();
	return n;
}

bool EdProjectValid(const SEdProject& p, const char** why)
{
	const char* problem = 0;
	if (!LineOk(p.take_name, sizeof(p.take_name))) problem = "a bad demo name";
	else if (!NameOk(p.preset)) problem = "a bad preset name";
	else if (p.shots.size() > (size_t)kEdMaxShots || p.ranges.size() > (size_t)kEdMaxRanges || p.bookmarks.size() > (size_t)kEdMaxBookmarks || p.speed.size() > (size_t)kSpeedMaxKeys) problem = "too many entries";
	else if (EdKeyCount(p) > (size_t)kEdMaxKeys) problem = "too many camera keys in all shots together";
	for (size_t i = 0; !problem && i < p.shots.size(); ++i)
	{
		const SCamShot& s = p.shots[i];
		const SCamView& v = s.view;
		if (!NameTextOk(s.name)) problem = "a bad shot name";
		else if (s.kind < 0 || s.kind >= eShotCount) problem = "a bad shot kind";
		else if (!TimeOk(s.t_in) || !TimeOk(s.t_out) || s.t_in > s.t_out || s.t_first < -kCamMaxTime || s.t_first > kCamMaxTime) problem = "a shot time out of range";
		else if (!Within(v.yaw, -kMaxAngle, kMaxAngle) || !Within(v.pitch, -kMaxAngle, kMaxAngle) || !Within(v.distance, 0, 1000) ||
		         !Within(v.height, -1000, 1000) || !Within(v.lag, 0, 10)) problem = "a view value out of range";
		else if (!CamPathValid(s.path, &problem)) {}             // CamPathValid names the problem
		else if (!s.path.key.empty() && s.path.key[0].t_us != 0) problem = "a path that does not start at 0";
		else problem = 0;
	}
	for (size_t i = 0; !problem && i < p.speed.size(); ++i)
		if (!TimeOk(p.speed[i].t_us) || !Within(p.speed[i].v, kSpeedMin, kSpeedMax) || (i && p.speed[i].t_us <= p.speed[i - 1].t_us)) problem = "a bad speed key";
	for (size_t i = 0; !problem && i < p.bookmarks.size(); ++i)
		if (!TimeOk(p.bookmarks[i].t_us) || !NameTextOk(p.bookmarks[i].name)) problem = "a bad bookmark";
	for (size_t i = 0; !problem && i < p.ranges.size(); ++i)
	{
		const SEdRange& r = p.ranges[i];
		if (!TimeOk(r.t_in) || !TimeOk(r.t_out) || r.t_in > r.t_out || !NameTextOk(r.name) || !NameOk(r.preset) || r.fallback_view < 0 || r.fallback_view >= kViewCount) problem = "a bad range";
		// "Render all", the dialog's changes and the output files go by the name (at most kEdMaxRanges, so the square is small).
		for (size_t k = 0; !problem && k < i; ++k)
			if (!strncmp(p.ranges[k].name, r.name, sizeof(r.name))) problem = "two ranges of one name";
	}
	for (int i = 0; !problem && i < 4; ++i)
	{
		const SEdCamMark& c = p.cam[i];
		if (!c.set) continue;
		for (int a = 0; a < 3; ++a) if (!Within(c.pos[a], -kMaxCoordinate, kMaxCoordinate)) problem = "a bad camera bookmark";
		if (!Within(c.yaw, -kMaxAngle, kMaxAngle) || !Within(c.pitch, -kMaxAngle, kMaxAngle) || !Within(c.roll, -kMaxAngle, kMaxAngle) || !Within(c.fov, 1, 170)) problem = "a bad camera bookmark";
	}
	for (int i = 0; !problem && i < eHudXfCount; ++i)
	{
		const SEdHudXf& x = p.hud_xf[i];
		if (!(x.scale == 0 || Within(x.scale, kEdHudScaleMin, kEdHudScaleMax)) || !Within(x.x, -kEdHudMoveX, kEdHudMoveX) || !Within(x.y, -kEdHudMoveY, kEdHudMoveY))
			problem = "a bad place of a HUD group";
	}
	for (int i = 0; !problem && i < FxCount; ++i)
		if (!EdFxValueValid(i, p.effectors.v[i])) problem = "an effect setting out of range";
	if (!problem && !FxOrderValid(p.effectors)) problem = "a bad effect order";
	if (why) *why = problem ? problem : "";
	return !problem;
}

bool EdProjectWrite(const SEdProject& p, std::string& out)
{
	if (!EdProjectValid(p)) return false;
	std::string s = "srproj 1\ntake ";
	for (int i = 0; i < 16; ++i) { s += "0123456789abcdef"[p.take_id[i] >> 4]; s += "0123456789abcdef"[p.take_id[i] & 15]; }
	s += "\ntake_name "; s += p.take_name;
	Put(s, "\nhud groups=", p.hud_groups); s += p.hud_model ? " model=1" : " model=0";
	s += "\npreset "; s += p.preset;
	s += '\n';
	for (int i = 0; i < FxCount; ++i)
	{
		if (p.effectors.v[i] == FxInfo(i).initial) continue;
		s += "effect "; s += FxInfo(i).name;
		Put(s, " ", p.effectors.v[i]); s += '\n';
	}
	if (!FxOrderDefault(p.effectors))
	{
		s += "effect_order";
		for (int i = 0; i < FxLayerCount; ++i) { s += ' '; s += kFxLayerName[p.effectors.order[i]]; }
		s += '\n';
	}
	// Only the groups that a render moves: a project without them reads as before.
	for (int i = 0; i < eHudXfCount; ++i)
	{
		const SEdHudXf& x = p.hud_xf[i];
		const float scale = x.scale == 0 ? 1.f : x.scale;
		if (scale == 1 && x.x == 0 && x.y == 0) continue;
		s += "hudxf group="; s += kHudXfName[i];
		PutFloats(s, " scale=", &scale, 1); PutFloats(s, " x=", &x.x, 1); PutFloats(s, " y=", &x.y, 1);
		s += '\n';
	}
	for (int i = 0; i < 4; ++i)
	{
		const SEdCamMark& c = p.cam[i];
		if (!c.set) continue;
		const float dir[2] = { c.yaw, c.pitch };
		Put(s, "cam n=", i + 1);
		PutFloats(s, " pos=", c.pos, 3); PutFloats(s, " dir=", dir, 2); PutFloats(s, " roll=", &c.roll, 1); PutFloats(s, " fov=", &c.fov, 1);
		s += '\n';
	}
	for (size_t i = 0; i < p.speed.size(); ++i) { Put(s, "speed t=", p.speed[i].t_us); Put(s, " v=", p.speed[i].v); s += '\n'; }
	for (size_t i = 0; i < p.bookmarks.size(); ++i) { Put(s, "bookmark t=", p.bookmarks[i].t_us); s += " name="; PutName(s, p.bookmarks[i].name); s += '\n'; }
	for (size_t i = 0; i < p.ranges.size(); ++i)
	{
		const SEdRange& r = p.ranges[i];
		Put(s, "range in=", r.t_in); Put(s, " out=", r.t_out);
		s += " name="; PutName(s, r.name); s += " preset="; s += r.preset; s += " view="; s += kViewName[r.fallback_view];
		s += '\n';
	}
	for (size_t i = 0; i < p.shots.size(); ++i)
	{
		const SCamShot& c = p.shots[i];
		const float dir[2] = { c.view.yaw, c.view.pitch };
		std::string path;
		if (!CamWritePath(c.path, path)) return false;
		s += "shot kind="; s += kShotKind[c.kind]; s += " name="; PutName(s, c.name);
		Put(s, " in=", c.t_in); Put(s, " out=", c.t_out); Put(s, " first=", c.t_first);
		PutFloats(s, " dir=", dir, 2); Put(s, " distance=", c.view.distance); Put(s, " height=", c.view.height); Put(s, " lag=", c.view.lag);
		s += c.view.chase ? " chase=1\n" : " chase=0\n";
		s += path;
	}
	s += "end\n";
	if (s.size() > kEdMaxProjectFile) return false;
	out.swap(s);
	return true;
}

bool EdProjectParse(const char* text, size_t n, SEdProject& out, SCamFileError& err)
{
	static const char* const names[] = { "srproj", "take", "take_name", "hud", "preset", "cam", "speed", "bookmark", "range", "shot", "end", "hudxf", "effect", "effect_order" };
	enum { lVersion, lTake, lTakeName, lHud, lPreset, lCam, lSpeed, lBookmark, lRange, lShot, lEnd, lHudXf, lEffect, lFxOrder, lCount };
	const uint32_t many = 1u << lCam | 1u << lSpeed | 1u << lBookmark | 1u << lRange | 1u << lShot | 1u << lHudXf | 1u << lEffect;
	bool fx_seen[FxCount] = {};
	bool hud_xf_seen[eHudXfCount] = { false, false, false };
	const uint32_t need = 1u << lVersion | 1u << lTake | 1u << lTakeName | 1u << lHud | 1u << lPreset | 1u << lEnd;
	SEdProject p = {};
	const char* problem = 0;
	char inner[sizeof(err.text)];
	uint32_t seen = 0;
	int line_number = 0;
	size_t keys = 0;                                             // of all shots so far
	SText rest = { text, text };
	if (!text || n > kEdMaxProjectFile) problem = "the file is too large";
	else rest.end += n;
	while (!problem && !rest.Empty())
	{
		SText line = rest.Line();
		++line_number;
		if (!line.Empty() && *line.p == '#') continue;
		const SText whole = line;
		const SText word = line.Word();
		if (word.Empty()) continue;
		const int kind = Choice(word, names, lCount);
		if (kind != lTakeName && !whole.Ascii()) { problem = "a character that does not belong here"; break; }
		if (!seen && kind != lVersion) { problem = "not a project file"; break; }
		if (kind < 0) { problem = "an unknown line"; break; }
		if (seen & (1u << lEnd)) { problem = "text after the end"; break; }
		if (!(many & (1u << kind)) && (seen & (1u << kind))) { problem = "a line given twice"; break; }
		seen |= 1u << kind;
		bool ok = false;
		CFields f;
		switch (kind)
		{
		case lVersion: {
			int number = 0;
			ok = Get(line.Word(), number) && line.Word().Empty();
			if (ok && number != 1) problem = "a version of the file format that this build does not know";
			break; }
		case lTake: {
			const SText id = line.Word();
			ok = id.Size() == 32 && line.Word().Empty();
			for (int i = 0; ok && i < 16; ++i)
			{
				const std::from_chars_result r = std::from_chars(id.p + i * 2, id.p + i * 2 + 2, p.take_id[i], 16);
				ok = r.ec == std::errc() && r.ptr == id.p + i * 2 + 2;
			}
			break; }
		case lTakeName:
			ok = GetText(line, p.take_name) && LineOk(p.take_name, sizeof(p.take_name));
			break;
		case lHud:
			ok = f.Split(line) && f.Number("groups", p.hud_groups) && f.Number("model", p.hud_model) && f.Done();
			break;
		case lPreset:
			ok = GetText(line.Word(), p.preset) && line.Word().Empty();
			break;
		case lEffect: {
			const SText name = line.Word();
			int i = 0;
			while (i < FxCount && !name.Is(FxInfo(i).name)) ++i;
			float value = 0;
			ok = i < FxCount && !fx_seen[i] && Get(line.Word(), value) && line.Word().Empty() && EdFxValueValid(i, value);
			if (ok) { fx_seen[i] = true; p.effectors.v[i] = value; }
			break; }
		case lFxOrder: {
			ok = true;
			for (int i = 0; ok && i < FxLayerCount; ++i)
			{
				const int layer = Choice(line.Word(), kFxLayerName, FxLayerCount);
				ok = layer >= 0;
				if (ok) p.effectors.order[i] = (unsigned char)layer;
			}
			ok = ok && line.Word().Empty() && FxOrderValid(p.effectors);
			break; }
		case lCam: {
			int index = 0;
			SEdCamMark c = {};
			float dir[2] = { 0, 0 };
			ok = f.Split(line) && f.Number("n", index) && index >= 1 && index <= 4 && !p.cam[index - 1].set && f.Floats("pos", c.pos, 3) &&
			     f.Floats("dir", dir, 2) && f.Floats("roll", &c.roll, 1) && f.Floats("fov", &c.fov, 1) && f.Done();
			if (ok) { c.set = true; c.yaw = dir[0]; c.pitch = dir[1]; p.cam[index - 1] = c; }
			break; }
		case lSpeed: {
			SSpeedKey k = { 0, 0 };
			ok = p.speed.size() < (size_t)kSpeedMaxKeys && f.Split(line) && f.Number("t", k.t_us) && f.Floats("v", &k.v, 1) && f.Done();
			if (ok) p.speed.push_back(k);
			break; }
		case lBookmark: {
			SEdBookmark b = {};
			ok = p.bookmarks.size() < (size_t)kEdMaxBookmarks && f.Split(line) && f.Number("t", b.t_us) && f.Name("name", b.name) && f.Done();
			if (ok) p.bookmarks.push_back(b);
			break; }
		case lRange: {
			SEdRange r = {};
			ok = p.ranges.size() < (size_t)kEdMaxRanges && f.Split(line) && f.Number("in", r.t_in) && f.Number("out", r.t_out) && f.Name("name", r.name) &&
			     f.Text("preset", r.preset) && f.Word("view", kViewName, kViewCount, r.fallback_view) && f.Done();
			if (ok) p.ranges.push_back(r);
			break; }
		case lShot: {
			SCamShot s = {};
			s.path = CamDefaultPath();
			float dir[2] = { 0, 0 };
			ok = p.shots.size() < (size_t)kEdMaxShots && f.Split(line) && f.Word("kind", kShotKind, eShotCount, s.kind) && f.Name("name", s.name) &&
			     f.Number("in", s.t_in) && f.Number("out", s.t_out) && f.Number("first", s.t_first) && f.Floats("dir", dir, 2) && f.Floats("distance", &s.view.distance, 1) &&
			     f.Floats("height", &s.view.height, 1) && f.Floats("lag", &s.view.lag, 1) && f.Number("chase", s.view.chase) && f.Done();
			if (!ok) break;
			s.view.yaw = dir[0]; s.view.pitch = dir[1];
			// The path's text goes to its own parser, from the next line to the line "end".
			const char* const begin = rest.p;
			int lines = 0;
			bool closed = false;
			while (!closed && !rest.Empty())
			{
				SText inside = rest.Line();
				++lines;
				closed = inside.Word().Is("end") && inside.Word().Empty();
			}
			SCamFileError bad;
			if (!closed) { line_number += lines; problem = "the file is cut off"; break; }
			if (!CamParsePath(begin, (size_t)(rest.p - begin), s.path, bad))
			{
				line_number += bad.line;
				snprintf(inner, sizeof(inner), "%s", bad.text);
				problem = inner;
				break;
			}
			line_number += lines;
			keys += s.path.key.size();                           // looked at here, before a file of many shots has filled the memory
			if (keys > (size_t)kEdMaxKeys) { problem = "too many camera keys in all shots together"; break; }
			p.shots.push_back(std::move(s));
			break; }
		case lEnd:
			ok = line.Word().Empty();
			break;
		case lHudXf: {
			int group = -1;
			SEdHudXf x = {};
			ok = f.Split(line) && f.Word("group", kHudXfName, eHudXfCount, group) && !hud_xf_seen[group] && f.Floats("scale", &x.scale, 1) &&
			     f.Floats("x", &x.x, 1) && f.Floats("y", &x.y, 1) && f.Done();
			if (ok) { hud_xf_seen[group] = true; p.hud_xf[group] = x; }
			break; }
		}
		if (!problem && !ok) problem = "a bad, missing or repeated value";
		// EdProjectValid finds this too, but only after the last line: here the error gets the number of its line.
		if (!problem && kind == lSpeed && p.speed.size() > 1 && p.speed.back().t_us <= p.speed[p.speed.size() - 2].t_us) problem = "a speed key out of order";
	}
	if (!problem && (seen & need) != need) problem = (seen & (1u << lEnd)) ? "a missing line" : "the file is cut off";
	if (!problem)
	{
		const char* why;
		if (!EdProjectValid(p, &why)) problem = why;
	}
	err.line = problem ? line_number : 0;
	snprintf(err.text, sizeof(err.text), "%s", problem ? problem : "");
	if (problem) return false;
	std::swap(out, p);
	return true;
}

void EdProjectToDemo(SEdProject& p, const IEdModel& m) { MapProject(p, m, false); }
void EdProjectToFile(SEdProject& p, const IEdModel& m) { MapProject(p, m, true); }

// ---------------------------------------------------------------------------------------------
// Render parameters
// ---------------------------------------------------------------------------------------------
bool EdRenderParamsValid(const SEdRenderParams& r, const char** why)
{
	const char* problem = 0;
	const auto bad = [](int v, int lo, int hi) { return v < lo || v > hi; };
	const bool pictures = r.output == eOutTga || r.output == eOutPng;
	const int longer = r.width > r.height ? r.width : r.height, shorter = r.width > r.height ? r.height : r.width;
	if (bad(r.output, 0, eOutCount - 1) || bad(r.codec, 0, eCodecCount - 1) || bad(r.encoder, 0, eEncoderCount - 1) || bad(r.profile, 0, eProfileCount - 1) ||
	    bad(r.rate_mode, 0, eRateCount - 1) || bad(r.container, 0, eContainerCount - 1) || bad(r.audio, 0, eAudioCount - 1) || bad(r.gamma, 0, eGammaCount - 1) ||
	    bad(r.loads, 0, eLoadsCount - 1) || bad(r.jitter, 0, 1) || bad(r.music, 0, 1) || bad(r.mark_tas, 0, 1)) problem = "an unknown choice";
	else if (r.width < 320 || r.width % 4) problem = "the width is a multiple of 4, at least 320";
	else if (r.height < 240 || r.height % 2) problem = "the height is a multiple of 2, at least 240";
	else if (!pictures && longer > 4096) problem = "a film is at most 4096 wide and high";
	else if (longer > 7680 || shorter > 4320) problem = "a picture is at most 7680x4320";
	else if (bad(r.fps_num, 1, 1000000) || bad(r.fps_den, 1, 1000000) || (int64_t)r.fps_num < 4LL * r.fps_den || (int64_t)r.fps_num > 240LL * r.fps_den) problem = "the frame rate is 4 to 240";
	else if (r.codec == eCodecHevc && r.encoder == eEncoderSoftware && r.output == eOutMp4) problem = "HEVC needs the hardware encoder";
	else if (bad(r.gop_ms, 500, 10000)) problem = "the key frame distance is 0.5 to 10 s";
	else if (bad(r.qp, 14, 40)) problem = "the quality is 14 to 40";
	else if (bad(r.bitrate_kbps, 500, 400000)) problem = "the bit rate is 500 to 400000 kbit/s";
	else if (r.audio_rate != 48000 && r.audio_rate != 44100) problem = "the sound rate is 48000 or 44100 Hz";
	else if (r.audio_kbps != 96 && r.audio_kbps != 128 && r.audio_kbps != 160 && r.audio_kbps != 192) problem = "the sound bit rate is 96, 128, 160 or 192 kbit/s";
	else if (pictures && r.audio == eAudioAac) problem = "pictures take their sound as a WAV file";
	else if (r.fast_subframes && r.fast_subframes != 32 && r.fast_subframes != 64) problem = "more sub-frames for fast motion: off, 32 or 64";
	else if (bad(r.subframes, 1, 64) || (r.subframes & (r.subframes - 1))) problem = "the sub-frames are 1, 2, 4, 8, 16, 32 or 64";
	else if (bad(r.shutter_deg, 0, 360)) problem = "the shutter is 0 to 360 degrees";
	else if (bad(r.supersample, 1, 2)) problem = "the supersampling is 1 or 2";
	if (why) *why = problem ? problem : "";
	return !problem;
}

const char* EdPresetBuiltIn(int i, SEdRenderParams& out)
{
	static const char* const names[] = { "1080p60", "1440p60", "2160p60", "2160p60_motion_blur", "image_sequence" };
	if (i < 0 || i >= 5) return 0;
	SEdRenderParams r = {};
	r.width = 1920; r.height = 1080; r.fps_num = 60; r.fps_den = 1;
	r.profile = eProfileHigh; r.gop_ms = 2000; r.rate_mode = eRateQuality; r.qp = 20; r.bitrate_kbps = 20000;
	r.audio = eAudioAac; r.audio_rate = 48000; r.audio_kbps = 192;
	r.subframes = 1; r.shutter_deg = 180; r.supersample = 1; r.music = 1; r.mark_tas = 1;
	if (i == 1) { r.width = 2560; r.height = 1440; r.bitrate_kbps = 35000; }
	if (i == 2 || i == 3) { r.width = 3840; r.height = 2160; r.bitrate_kbps = 70000; }
	if (i == 3) { r.subframes = 16; r.fast_subframes = 64; r.jitter = 1; }
	if (i == 4) { r.output = eOutTga; r.audio = eAudioWav; }
	out = r;
	return names[i];
}

// ---------------------------------------------------------------------------------------------
// The preset file: "srpreset 1", then blocks of "preset <name>", one line per parameter, "end"
// ---------------------------------------------------------------------------------------------
namespace {

const char* const kOutputWords[eOutCount] = { "mp4", "ffmpeg", "tga", "png" };
const char* const kCodecWords[eCodecCount] = { "h264", "hevc" };
const char* const kEncoderWords[eEncoderCount] = { "auto", "software", "hardware" };
const char* const kProfileWords[eProfileCount] = { "main", "high" };
const char* const kRateWords[eRateCount] = { "quality", "bitrate" };
const char* const kContainerWords[eContainerCount] = { "mp4", "fragmented" };
const char* const kAudioWords[eAudioCount] = { "off", "aac", "wav" };
const char* const kGammaWords[eGammaCount] = { "recorded", "neutral", "current" };
const char* const kLoadsWords[eLoadsCount] = { "keep", "cut" };
const char* const kSwitchWords[2] = { "off", "on" };

struct SParam { const char* name; int SEdRenderParams::* value; const char* const* words; int count; };   // words: 0 for a number
const SParam kParams[] = {
	{ "width", &SEdRenderParams::width, 0, 0 },							{ "height", &SEdRenderParams::height, 0, 0 },
	{ "fps_num", &SEdRenderParams::fps_num, 0, 0 },						{ "fps_den", &SEdRenderParams::fps_den, 0, 0 },
	{ "output", &SEdRenderParams::output, kOutputWords, eOutCount },	{ "codec", &SEdRenderParams::codec, kCodecWords, eCodecCount },
	{ "encoder", &SEdRenderParams::encoder, kEncoderWords, eEncoderCount },	{ "profile", &SEdRenderParams::profile, kProfileWords, eProfileCount },
	{ "gop_ms", &SEdRenderParams::gop_ms, 0, 0 },						{ "rate_mode", &SEdRenderParams::rate_mode, kRateWords, eRateCount },
	{ "qp", &SEdRenderParams::qp, 0, 0 },								{ "bitrate_kbps", &SEdRenderParams::bitrate_kbps, 0, 0 },
	{ "container", &SEdRenderParams::container, kContainerWords, eContainerCount },	{ "audio", &SEdRenderParams::audio, kAudioWords, eAudioCount },
	{ "audio_rate", &SEdRenderParams::audio_rate, 0, 0 },				{ "audio_kbps", &SEdRenderParams::audio_kbps, 0, 0 },
	{ "fast_subframes", &SEdRenderParams::fast_subframes, 0, 0 },
	{ "subframes", &SEdRenderParams::subframes, 0, 0 },					{ "shutter_deg", &SEdRenderParams::shutter_deg, 0, 0 },
	{ "jitter", &SEdRenderParams::jitter, kSwitchWords, 2 },			{ "supersample", &SEdRenderParams::supersample, 0, 0 },
	{ "gamma", &SEdRenderParams::gamma, kGammaWords, eGammaCount },		{ "loads", &SEdRenderParams::loads, kLoadsWords, eLoadsCount },
	{ "music", &SEdRenderParams::music, kSwitchWords, 2 },				{ "mark_tas", &SEdRenderParams::mark_tas, kSwitchWords, 2 } };
const int kParamCount = sizeof(kParams) / sizeof(kParams[0]);
static_assert(sizeof(SEdRenderParams) == kParamCount * sizeof(int), "every parameter has its line");

struct SPreset { char name[32]; SEdRenderParams params; size_t begin, end; };    // begin, end: its lines in the text

// at: where the line begins that was read last, of a bad file the bad one. why: left alone when the line itself is the fault.
bool ParsePresets(const char* text, size_t n, std::vector<SPreset>& out, size_t* at = 0, std::string* why = 0)
{
	if (text && n > kEdMaxPresetFile && why) *why = "the file is longer than 256 KiB";
	if (!text || n > kEdMaxPresetFile) return false;
	SText rest = { text, text + n };
	bool first = true, open = false;
	uint32_t seen = 0;
	SPreset now = {};
	while (!rest.Empty())
	{
		const size_t begin = (size_t)(rest.p - text);
		if (at) *at = begin;
		SText line = rest.Line();
		if (!line.Ascii()) return false;
		if (!line.Empty() && *line.p == '#') continue;
		const SText word = line.Word(), value = line.Word();
		if (word.Empty()) continue;
		if (!line.Word().Empty()) return false;
		if (first) { if (!word.Is("srpreset") || !value.Is("1")) return false; first = false; continue; }
		if (!open)
		{
			now = SPreset();
			if (!word.Is("preset") || value.Empty() || !GetText(value, now.name) || !NameOk(now.name) || out.size() >= (size_t)kEdMaxPresets) return false;
			for (size_t i = 0; i < out.size(); ++i) if (!strcmp(out[i].name, now.name)) return false;
			now.begin = begin; open = true; seen = 0;
			continue;
		}
		if (word.Is("end"))
		{
			const char* fault = 0;
			const bool whole = seen == (1u << kParamCount) - 1;
			if (!whole) fault = "a line is missing";
			if (!value.Empty() || !whole || !EdRenderParamsValid(now.params, whole ? &fault : 0))
			{
				if (value.Empty() && why && fault) *why = std::string("the preset '") + now.name + "' that ends here: " + fault;
				return false;
			}
			now.end = (size_t)(rest.p - text); open = false;
			out.push_back(now);
			continue;
		}
		int i = 0;
		while (i < kParamCount && !word.Is(kParams[i].name)) ++i;
		if (i == kParamCount || (seen & (1u << i))) return false;
		seen |= 1u << i;
		int& v = now.params.*kParams[i].value;
		if (kParams[i].words) { v = Choice(value, kParams[i].words, kParams[i].count); if (v < 0) return false; }
		else if (!Get(value, v)) return false;
	}
	return !first && !open;
}

}   // namespace

bool EdPresetWrite(const SEdRenderParams& r, const char* name, std::string& out)
{
	if (!name || !*name || strlen(name) >= 32 || !EdRenderParamsValid(r, 0)) return false;
	SPreset check = {};
	strcpy_s(check.name, name);
	if (!NameOk(check.name)) return false;
	std::vector<SPreset> all;
	if (!out.empty() && !ParsePresets(out.data(), out.size(), all)) return false;
	std::string block = "preset "; block += name; block += '\n';
	for (int i = 0; i < kParamCount; ++i)
	{
		const SParam& k = kParams[i];
		block += k.name; block += ' ';
		if (k.words) block += k.words[r.*k.value]; else PutNumber(block, r.*k.value);
		block += '\n';
	}
	block += "end\n";
	size_t begin = out.size(), end = out.size();
	for (size_t i = 0; i < all.size(); ++i) if (!strcmp(all[i].name, name)) { begin = all[i].begin; end = all[i].end; }
	if (begin == out.size() && all.size() >= (size_t)kEdMaxPresets) return false;
	if (out.empty()) out = "srpreset 1\n";
	else if (begin != out.size()) { out.replace(begin, end - begin, block); return true; }
	else if (out.back() != '\n') out += '\n';
	out += block;
	return true;
}

bool EdPresetParse(const char* text, size_t n, const char* name, SEdRenderParams& out)
{
	std::vector<SPreset> all;
	if (!name || !ParsePresets(text, n, all)) return false;
	for (size_t i = 0; i < all.size(); ++i) if (!strcmp(all[i].name, name)) { out = all[i].params; return true; }
	return false;
}

bool EdPresetDelete(const char* name, std::string& text)
{
	std::vector<SPreset> all;
	if (!name || text.empty() || !ParsePresets(text.data(), text.size(), all)) return false;
	for (size_t i = 0; i < all.size(); ++i)
		if (!strcmp(all[i].name, name)) { text.erase(all[i].begin, all[i].end - all[i].begin); return true; }
	return false;
}

bool EdPresetIsBuiltIn(const char* name)
{
	SEdRenderParams scratch;
	for (int i = 0; name; ++i)
	{
		const char* built = EdPresetBuiltIn(i, scratch);
		if (!built) break;
		if (!strcmp(built, name)) return true;
	}
	return false;
}

int EdPresetNames(const char* text, size_t n, char names[][32], int cap)
{
	std::vector<SPreset> all;
	if (!ParsePresets(text, n, all)) return -1;
	int count = 0;
	for (size_t i = 0; i < all.size() && count < cap; ++i) memcpy(names[count++], all[i].name, 32);
	return count;
}

int EdPresetFault(const char* text, size_t n, std::string* why)
{
	if (why) *why = "this line is wrong";
	std::vector<SPreset> all;
	size_t at = 0;
	if (ParsePresets(text, n, all, &at, why)) return 0;
	int line = 1;
	for (size_t i = 0; i < at; ++i) line += text[i] == '\n';
	return line;
}

// ---------------------------------------------------------------------------------------------
// Undo
// ---------------------------------------------------------------------------------------------
static size_t BytesOf(const SEdProject& p)
{
	size_t n = sizeof(p) + p.shots.capacity() * sizeof(SCamShot) + p.speed.capacity() * sizeof(SSpeedKey) + p.bookmarks.capacity() * sizeof(SEdBookmark) +
	           p.ranges.capacity() * sizeof(SEdRange);
	for (size_t i = 0; i < p.shots.size(); ++i) n += p.shots[i].path.key.capacity() * sizeof(SCamKey);
	return n;
}

size_t CEdUndo::Bytes() const
{
	size_t n = 0;
	for (size_t i = 0; i < m_undo.size(); ++i) n += BytesOf(m_undo[i]);
	for (size_t i = 0; i < m_redo.size(); ++i) n += BytesOf(m_redo[i]);
	return n;
}

void CEdUndo::Trim()
{
	size_t bytes = Bytes(), old = 0, late = 0;
	for (; old + 1 < m_undo.size() && (bytes > kEdUndoBytes || m_undo.size() - old > kEdUndoLevels); ++old) bytes -= BytesOf(m_undo[old]);
	for (; late + 1 < m_redo.size() && bytes > kEdUndoBytes; ++late) bytes -= BytesOf(m_redo[late]);
	m_undo.erase(m_undo.begin(), m_undo.begin() + old);
	m_redo.erase(m_redo.begin(), m_redo.begin() + late);
}

void CEdUndo::Push(const SEdProject& p)
{
	m_redo.clear();
	m_undo.push_back(p);
	Trim();
}

bool CEdUndo::Undo(SEdProject& p)
{
	if (m_undo.empty()) return false;
	m_redo.push_back(std::move(p));
	p = std::move(m_undo.back());
	m_undo.pop_back();
	Trim();
	return true;
}

bool CEdUndo::Redo(SEdProject& p)
{
	if (m_redo.empty()) return false;
	m_undo.push_back(std::move(p));
	p = std::move(m_redo.back());
	m_redo.pop_back();
	Trim();
	return true;
}

void CEdUndo::Clear() { m_undo.clear(); m_redo.clear(); }

}}
