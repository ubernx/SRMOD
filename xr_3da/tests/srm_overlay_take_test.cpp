// Standalone test of srm_demo/dev/SrmOverlayTrack.h on REAL takes (not part of any vcxproj; the design,
// 8.1 with D15): the overlays of every 2D list of a take are built again with
// the recorded variables and the recorded font through the shared drawing and the list font, and compared with the
// recorded commands (R1). A second pass without the recorded digits and table gives the largest differences of the
// computed values. Takes are read only and never committed. From Git Bash at the root of the repository; srm_zlib.lib
// comes from xr_3da/srm_zlib/srm_zlib.vcxproj:
//
//   D=../srm_demo/format; C=../srm_demo/crypto
//   F="../srm_demo/dev/SrmOverlayTrack.cpp ../srm_demo/overlay/SrmPanelText.cpp ../srm_demo/dev/SrmReaderCore.cpp ../srm_demo/dev/SrmReaderInterval.cpp ../srm_demo/dev/SrmPaceMap.cpp ../srm_demo/dev/SrmDraw2DExpand.cpp $D/SrmStructure.cpp $D/SrmContainer.cpp $D/SrmDeflate.cpp $D/SrmCodec.cpp $D/SrmRecords.cpp $D/SrmRecordsWorld.cpp $D/SrmIndex.cpp $C/SrmSha256.cpp $C/SrmCryptoCng.cpp $C/SrmSeal.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_overlay_take_test /O2 /MD $F ../../libraries/Release/srm_zlib.lib"
//   SRM_TEST_OUT=srm_overlay_take_test_x87 and the same with /arch:SSE /DSRM_TEST_X87_24 (XR_3DA has no /fp:fast)
//   intermediate/srm_tests_bin/srm_overlay_take_test/srm_overlay_take_test.exe [-v] <take.srdm> ...
//
// Exit 0 when every recorded command of every take has its built one and back, else 1 with the differences by cause.
#define _CRT_SECURE_NO_WARNINGS
#include <float.h>
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "srm_demo/dev/SrmDraw2DExpand.h"
#include "srm_demo/dev/SrmOverlayTrack.h"
#include "srm_demo/dev/SrmReaderCore.h"
#include "srm_demo/dev/SrmTrueRta.h"
#include "srm_demo/format/SrmContainer.h"
#include "srm_demo/overlay/SrmListFont.h"
#include "srm_demo/overlay/SrmOverlayLayout.h"
#include "srm_demo/overlay/SrmPanelText.h"

using namespace srmd;

static bool g_verbose = false;

class CFile : public ISrmByteSource
{
public:
	explicit CFile(const char* path) : m_f(fopen(path, "rb")), m_size(0)
	{
		if (m_f) {
			_fseeki64(m_f, 0, SEEK_END);
			m_size = uint64_t(_ftelli64(m_f));
		}
	}
	~CFile() { if (m_f) fclose(m_f); }
	bool ReadAt(uint64_t offset, void* p, size_t n) override
	{
		return m_f && offset <= m_size && n <= m_size - offset && !_fseeki64(m_f, int64_t(offset), SEEK_SET) &&
			fread(p, 1, n, m_f) == n;
	}
	uint64_t Size() const override { return m_size; }

private:
	FILE* m_f;
	uint64_t m_size;
};

// Differences by cause, with examples.
struct SCauses
{
	struct SOne { uint64_t count; std::vector<std::string> example; SOne() : count(0) {} };
	std::map<std::string, SOne> all;
	void Add(const std::string& cause, const std::string& example)
	{
		SOne& c = all[cause];
		++c.count;
		if (c.example.size() < size_t(g_verbose ? 12 : 3))
			c.example.push_back(example);
	}
	void Print() const
	{
		for (auto& c : all) {
			printf("    %-72s %8llu\n", c.first.c_str(), (unsigned long long)c.second.count);
			for (auto& e : c.second.example)
				printf("        %s\n", e.c_str());
		}
	}
};

struct SCvars
{
	const COverlayTrack* track;
	uint64_t t;
	COverlayTrack* m;
	std::string Text(const char* name) const
	{
		char v[64];
		return m->Cvar(t, name, v, sizeof(v)) ? v : "";
	}
	bool Bool(const char* name, bool fallback) const
	{
		const std::string v = Text(name);
		return v.empty() ? fallback : v == "on" || v == "1" || v == "true";
	}
	int Int(const char* name, int fallback) const { const std::string v = Text(name); return v.empty() ? fallback : atoi(v.c_str()); }
	float Float(const char* name, float fallback) const { const std::string v = Text(name); return v.empty() ? fallback : float(atof(v.c_str())); }
	uint32_t Colour(const char* name, uint32_t fallback) const
	{
		const std::string v = Text(name);
		return 0xFF000000u | ((v.empty() ? fallback : uint32_t(strtoul(v.c_str(), NULL, 0))) & 0x00FFFFFFu);
	}
};

// The looks as SRMOverlay.cpp reads the console.
static void Looks(const SCvars& c, STimerLook& t, SSpeedLook& s, SPositionLook& p)
{
	t.on = c.Bool("srm_timer", true);
	t.real_time = c.Bool("srm_timer_draw_real_time", true);
	t.run_time = c.Bool("srm_timer_draw_run_time", true);
	t.map_time = c.Bool("srm_timer_draw_map_time", true);
	t.splits = c.Bool("srm_timer_draw_splits", true);
	t.splits_absolute = c.Bool("srm_timer_splits_absolute", false);
	t.precision = c.Int("srm_timer_precision", 3);
	t.x = c.Int("srm_timer_x", 0);
	t.y = c.Int("srm_timer_y", 0);
	t.size = c.Float("srm_timer_size", 1.f);
	t.heading = c.Colour("srm_timer_heading_color", 0xFFFFFF);
	t.run_idle = c.Colour("srm_timer_run_idle_color", 0x006400);
	t.run_active = c.Colour("srm_timer_run_active_color", 0x39FF14);
	t.map_idle = c.Colour("srm_timer_map_idle_color", 0x4169E1);
	t.map_active = c.Colour("srm_timer_map_active_color", 0x00BFFF);
	t.real_idle = c.Colour("srm_timer_real_idle_color", 0xFFFFFF);
	t.real_active = c.Colour("srm_timer_real_active_color", 0xFFFFFF);
	t.splits_maps = c.Colour("srm_timer_splits_maps_color", 0xFFFFFF);
	t.splits_times = c.Colour("srm_timer_splits_times_color", 0xFFFFFF);
	t.total_label = c.Colour("srm_timer_total_color", 0xFFD700);
	t.total_time = c.Colour("srm_timer_total_time_color", 0xFFD700);

	s.on = c.Bool("srm_speedometer", false);
	s.labels = c.Bool("srm_speedometer_draw_labels", true);
	static const struct { const char* name; bool on; } line[SL_COUNT] = {
		{ "horizontal", true }, { "accel", false }, { "jerk", false }, { "vertical", true }, { "average", true },
		{ "distance", true }, { "max", false }, { "jump_max", false }, { "jump_gap", false }, { "jump_speed", false } };
	for (int i = 0; i < SL_COUNT; ++i)
		s.line[i] = c.Bool((std::string("srm_speedometer_draw_") + line[i].name).c_str(), line[i].on);
	const int sx = c.Int("srm_speedometer_x", 50), sy = c.Int("srm_speedometer_y", 50);
	s.x = sx ? sx : 50;		// the live overlay shows its default place for 0
	s.y = sy ? sy : 50;
	s.size = c.Float("srm_speedometer_size", 2.f);

	p.on = c.Bool("srm_show_position", false);
	const int px = c.Int("srm_show_position_x", 50), py = c.Int("srm_show_position_y", 180);
	p.x = px ? px : 50;
	p.y = py ? py : 180;
	p.size = c.Float("srm_show_position_size", 2.f);
}

static double Seconds(uint64_t ticks, uint64_t f)
{
	SSrmPrecise precise;
	volatile double a = double(ticks);
	volatile double b = double(f ? f : 1);
	volatile double s = a / b;
	return s;
}

static uint64_t Us(uint64_t ticks, uint64_t f) { return f ? ticks / f * 1000000 + ticks % f * 1000000 / f : 0; }

// The panel of the player: the state, the table and, with R3, the recorded texts.
struct SDemoPanel
{
	const SOverlayState& s;
	const STimerTable& table;
	const SPanelText* shown;		// NULL: no recorded digits
	SDemoPanel(const SOverlayState& st, const STimerTable& tb, const SPanelText* sh) : s(st), table(tb), shown(sh) {}

	const char* Category() const { return table.category[0] ? table.category : "-"; }
	uint32_t Count() const { return table.count; }
	const char* Name(uint32_t i) const { return table.split[i].id; }
	const char* RefText(uint32_t i) const { return table.split[i].text; }
	bool HasRef(uint32_t i) const { return table.split[i].has_ref; }
	double Ref(uint32_t i) const { return table.split[i].ref_s; }
	uint32_t Done() const { return s.done; }
	uint32_t State(uint32_t i) const { return s.split[i].state; }
	bool Known(uint32_t i) const { return s.split[i].known; }
	double Time(uint32_t i) const { return Seconds(s.split[i].run_ticks, s.frequency); }
	const SPanelRow* Row(uint32_t i) const
	{
		const uint32_t start = s.done >= kOverlaySplitWindow ? s.done - kOverlaySplitWindow + 1 : 0;
		return shown && i >= start && i - start < shown->row_count ? &shown->row[i - start] : NULL;
	}
	const char* TimeText(uint32_t i) const { const SPanelRow* r = Row(i); return r && r->time[0] ? r->time : NULL; }
	const char* DeltaText(uint32_t i, uint32_t& colour) const
	{
		const SPanelRow* r = Row(i);
		if (!r || !r->delta[0])
			return NULL;
		colour = r->delta_colour;
		return r->delta;
	}
	double Value(uint64_t ticks, const SPanelTime* t) const
	{
		uint64_t us = Us(ticks, s.frequency);
		if (t && t->has)
			us = HoldInside(us, t->text);
		SSrmPrecise precise;
		volatile double v = double(us);
		volatile double r = v / 1e6;
		return r;
	}
	double Rta() const { return Value(s.rta_ticks, shown ? &shown->rta : NULL); }
	double Igt() const { return Value(s.igt_ticks, shown ? &shown->igt : NULL); }
	double Map() const { return Value(s.map_ticks, shown ? &shown->map : NULL); }
	bool Counting() const
	{
		return s.counting || ((s.timer_state & TFS_ARMED) && shown && shown->rta.has && shown->rta.us > 0);
	}
	bool ShowTotal() const { return s.show_total; }
	double Total() const { return Value(s.finished_ticks, shown ? &shown->total : NULL); }
};

struct SCmd { float x, y; const S2DCmd* c; int group; bool used; };

static std::string Show(const SCmd& c)
{
	char b[220];
	snprintf(b, sizeof(b), "g%d (%.3f,%.3f) h=%.3f s=%.3f %08X a%d '%s'", c.group, c.x, c.y, c.c->text_height, c.c->text_scale,
		c.c->colour, c.c->align, c.c->text);
	return b;
}

// The texts of groups 11 to 13; of several copies at one place the last one counts.
static std::vector<SCmd> Texts(const S2DList& list)
{
	std::vector<SCmd> out;
	for (uint32_t i = 0; i < list.count; ++i) {
		const S2DCmd& c = list.cmd[i];
		if (c.prim != 3 || c.group < 11 || c.group > 13 || !c.vertex_count ||
			uint64_t(c.first_vertex) + c.vertex_count > list.vertex_total)
			continue;
		const SCmd n = { list.vtx[c.first_vertex].x, list.vtx[c.first_vertex].y, &c, c.group, false };
		bool replaced = false;
		for (auto& o : out)
			if (fabsf(o.x - n.x) <= 1.f / 32 + 0.001f && fabsf(o.y - n.y) <= 1.f / 32 + 0.001f) {
				o = n;
				replaced = true;
				break;
			}
		if (!replaced)
			out.push_back(n);
	}
	return out;
}

enum { O_TIMER, O_SPEED, O_POSITION, O_COUNT };
static const char* const kOverlayName[O_COUNT] = { "timer", "speedometer", "position" };

// Which overlay a recorded text belongs to.
static int OverlayOf(const SCmd& c, const std::vector<SCmd>& all)
{
	if (c.group == 12) return O_SPEED;
	if (c.group == 13) return O_POSITION;
	const char* t = c.c->text;
	for (const char* p : { "pos:", "yaw:", "pitch:", "level:" })
		if (!strncmp(t, p, strlen(p)))
			return O_POSITION;
	for (int i = 0; i < SL_COUNT; ++i)
		if (!strncmp(t, kSpeedLabels[i], strlen(kSpeedLabels[i]) - 1))
			return O_SPEED;
	// An unlabelled speed line: a number "%.3f" alone, above the panel's rows.
	const char* p = t[0] == '-' ? t + 1 : t;
	const char* dot = strchr(p, '.');
	if (c.c->align == 0 && dot && dot != p && strlen(dot) == 4 && strspn(p, "0123456789.") == strlen(p))
		return O_SPEED;
	(void)all;
	return O_TIMER;
}

struct SMax
{
	double v;
	std::string where;
	uint64_t n, over;
	SMax() : v(0), n(0), over(0) {}
	void Add(double d, double bound, const std::string& w)
	{
		++n;
		if (fabs(d) > bound)
			++over;
		if (fabs(d) > fabs(v)) {
			v = d;
			where = w;
		}
	}
	void Print(const char* name) const
	{
		if (n)
			printf("    %-28s largest %+10.3f  over bound %llu of %llu  %s\n", name, v, (unsigned long long)over,
				(unsigned long long)n, where.c_str());
	}
};

// A variable of a look has a CVAR record within two seconds of t.
static bool NearChange(COverlayTrack& track, uint64_t t)
{
	static const char* const names[] = {
		"srm_timer", "srm_timer_x", "srm_timer_y", "srm_timer_size", "srm_timer_precision", "srm_timer_draw_real_time",
		"srm_timer_draw_run_time", "srm_timer_draw_map_time", "srm_timer_draw_splits", "srm_timer_splits_absolute",
		"srm_speedometer", "srm_speedometer_x", "srm_speedometer_y", "srm_speedometer_size", "srm_speedometer_draw_labels",
		"srm_speedometer_draw_accel", "srm_speedometer_draw_jerk", "srm_speedometer_draw_max", "srm_show_position",
		"srm_show_position_x", "srm_show_position_y", "srm_show_position_size" };
	for (const char* n : names) {
		char at[64], other[64];
		track.Cvar(t, n, at, sizeof(at));
		for (int64_t d = -2000000; d <= 2000000; d += 10000) {
			const uint64_t u = d < 0 && uint64_t(-d) > t ? 0 : t + uint64_t(d);
			if (track.Cvar(u, n, other, sizeof(other)) && strcmp(at, other))
				return true;
		}
	}
	return false;
}

static bool Take(const char* path)
{
	printf("== %s\n", path);
	CFile file(path);
	std::unique_ptr<CReaderCore> core(new CReaderCore);
	const uint32_t o = core->Open(file);
	if (o != RO_OK && o != RO_VERSION) {
		printf("  cannot open: %u\n", o);
		return false;
	}
	if (core->Index(NULL, NULL) != RO_OK) {
		printf("  cannot index\n");
		return false;
	}
	SOverlayHead head;
	core->OverlayHead(head);
	SReaderInfo info;
	core->Info(info);
	std::unique_ptr<COverlayTrack> track(new COverlayTrack);
	const auto a = std::chrono::steady_clock::now();
	const uint32_t built = track->Build(head, *core, *core, NULL);
	const auto b = std::chrono::steady_clock::now();
	printf("  %.1f s of demo, %.2f MB, %u groups; OverlayBuild %u: %.0f ms, %.2f MB held; HEAD %ux%u state %u split %d\n",
		info.length_us / 1e6, info.file_bytes / 1048576.0, core->Groups(), built,
		std::chrono::duration<double, std::milli>(b - a).count(), track->Memory() / 1048576.0, head.width, head.height,
		head.has_timer ? head.timer.state : 255, head.has_timer ? head.timer.split_index : -9);
	if (built != RO_OK)
		return false;

	std::map<uint64_t, std::vector<float> > tables;		// by font << 32 | texture
	const auto Font = [&](uint32_t font) -> const float* {
		std::vector<float>& t = tables[font];
		if (t.empty()) {
			SDictFontView v;
			t.assign(kFontTableFloats, 0.f);
			if (!core->Font(font, v) || !FontTable(v, t.data()))
				t.assign(kFontTableFloats, 0.f);
		}
		return t[kFontCount] > 0 ? t.data() : NULL;
	};

	uint32_t take_font = 0, take_texture = 0;
	track->Font(false, take_font, take_texture);

	SCauses causes;
	uint64_t lists = 0, overlay_lists = 0, matched = 0, built_total = 0, recorded_total = 0, late_commands = 0, near_commands = 0, worst_delay = 0;
	SMax rta0, rta_other, igt, map, total, split, pos, yaw, pitch, speed[SL_COUNT];
	static const char* const speed_name[SL_COUNT] = { "ups", "accl", "jerk", "vups", "avg", "dist", "max", "jmax", "gap",
		"javg" };
	uint64_t rows_compared = 0, deltas_compared = 0, delta_differs = 0, ref_compared = 0, ref_differs = 0;
	std::string delta_where, ref_where;
	uint64_t split_count_differs = 0;
	static SLiveList live;
	CListWalker walker(*core);
	walker.SeekKey(0);
	uint64_t t;
	S2DList list;
	STimerTable game = STimerTable();
	while (walker.Next(t, list)) {
		++lists;
		SOverlayState s;
		track->At(t, s);
		// The recorder reads the variables in turn, some per frame: a CVAR record can lie behind the first picture that
		// shows the new value. A list that differs is compared again with the variables a little later; when that list is
		// equal, it is counted under that cause, with the delay.
		static const uint64_t delays[] = { 0, 20000, 100000, 500000, 2000000, 8000000 };
		SCauses tried[2];
		uint64_t n_matched[2] = {}, n_built[2] = {}, n_recorded[2] = {};
		uint64_t delay = 0;
		int slot = 0;
		for (int attempt = 0; attempt < int(sizeof(delays) / sizeof(delays[0])); ++attempt) {
		slot = attempt ? 1 : 0;
		tried[slot] = SCauses();
		n_matched[slot] = n_built[slot] = n_recorded[slot] = 0;
		SCauses& now = tried[slot];
		const SCvars cvars = { track.get(), t + delays[attempt], track.get() };
		STimerLook tl;
		SSpeedLook sl;
		SPositionLook pl;
		Looks(cvars, tl, sl, pl);
		const std::vector<SCmd> rec = Texts(list);
		const bool any_on = tl.on || sl.on || pl.on;
		if (rec.empty() && !any_on)
			break;

		char where_[64];
		snprintf(where_, sizeof(where_), "t=%llu kind%u", (unsigned long long)t, list.kind);
		const std::string where = where_;

		bool present[O_COUNT] = {};
		uint32_t rec_font = 0, rec_texture = 0;
		for (auto& c : rec) {
			present[OverlayOf(c, rec)] = true;
			rec_font = c.c->font;
			rec_texture = c.c->texture;
		}
		const bool on[O_COUNT] = { tl.on, sl.on, pl.on };

		if (rec_font && (rec_font != take_font || rec_texture != take_texture))
			now.Add("font: a list's overlay font differs from the take's", where);
		const float* table = Font(rec_font ? rec_font : take_font);
		if (!table) {
			now.Add("font: the take has no usable overlay font", where);
			break;
		}

		STimerTable splits;
		track->Table(t, game, splits);
		SPanelText panel;
		const bool have_panel = ReadPanel(list, panel);
		SSpeedText speed_text;
		ReadSpeed(list, speed_text);
		SPositionText position_text;
		ReadPosition(list, position_text);

		SPositionValues pv = {};
		pv.actor = s.actor;
		memcpy(pv.position, s.position, sizeof(pv.position));
		pv.yaw = s.yaw;
		pv.pitch = s.pitch;
		pv.level = s.level_name;

		// The speed lines with the recorded texts (R3): by label, or in draw order without labels.
		const char* speed_shown[SL_COUNT] = {};
		uint32_t lines = 0, at = 0;
		for (int i = 0; i < SL_COUNT; ++i)
			lines += sl.line[i] ? 1 : 0;
		for (int i = 0; i < SL_COUNT; ++i) {
			if (sl.labels && speed_text.has[i])
				speed_shown[i] = speed_text.text[i];
			else if (!sl.labels && sl.line[i] && speed_text.unlabelled_count == lines)
				speed_shown[i] = speed_text.unlabelled[at++];
		}
		const char* pos_shown[4] = {};
		for (int i = 0; i < 4; ++i)
			pos_shown[i] = position_text.has[i] ? position_text.text[i] : NULL;

		live.Clear(list.width, list.height);
		CListFont font(live);
		const float height = table[kFontLineHeight];
		if (sl.on) {
			font.Begin(1, 12, table, rec_texture, height);
			DrawSpeedometer(font, s.speed, speed_shown, sl);
		}
		if (pl.on) {
			font.Begin(2, 13, table, rec_texture, height);
			DrawPosition(font, pv, pos_shown, pl);
		}
		if (tl.on) {
			const SDemoPanel p(s, splits, have_panel ? &panel : NULL);
			font.Begin(0, 11, table, rec_texture, height);
			float x, right, y;
			DrawTimerPanel(font, p, tl, x, right, y);
		}

		// Compare: text and place, then the looks.
		std::vector<SCmd> want = rec;
		std::vector<SCmd> made;
		const S2DList out = live.List();
		for (uint32_t i = 0; i < out.count; ++i) {
			const S2DCmd& c = out.cmd[i];
			const SCmd n = { out.vtx[c.first_vertex].x, out.vtx[c.first_vertex].y, &c, c.group, false };
			made.push_back(n);
		}
		const char* const flags = s.level ? "level" : "no actor";
		for (int k = 0; k < O_COUNT; ++k) {
			if (k == O_POSITION && on[k] && !present[k] && !on[O_TIMER] && !on[O_SPEED])
				continue;		// D24: the live game shows the position only beside another overlay
			if (on[k] && !present[k])
				now.Add(std::string(kOverlayName[k]) + ": variable on, recorded list without it, " + flags + " kind " +
					std::to_string(list.kind), where);
			if (!on[k] && present[k])
				now.Add(std::string(kOverlayName[k]) + ": variable off, recorded list with it", where);
		}
		n_built[slot] = made.size();
		n_recorded[slot] = want.size();
		std::vector<SCmd> lost;
		for (auto& m : made) {
			const int k = m.group - 11;
			const int overlay = k == 0 ? O_TIMER : k == 1 ? O_SPEED : O_POSITION;
			if (!present[overlay])
				continue;
			SCmd* hit = NULL;
			for (auto& w : want)
				if (!w.used && fabsf(w.x - m.x) <= 1.f / 32 + 0.001f && fabsf(w.y - m.y) <= 1.f / 32 + 0.001f) {
					hit = &w;
					break;
				}
			if (!hit) {
				lost.push_back(m);
				continue;
			}
			hit->used = true;
			const S2DCmd& r = *hit->c;
			const S2DCmd& g = *m.c;
			std::string what;
			if (strcmp(r.text, g.text)) what = "text";
			else if (fabsf(r.text_height - g.text_height) > 1e-3f) what = "height";
			else if (fabsf(r.text_scale - g.text_scale) > 1e-5f) what = "scale";
			else if (r.colour != g.colour) what = "colour";
			else if (r.align != g.align) what = "align";
			if (what.empty())
				++n_matched[slot];
			else
				now.Add(std::string(kOverlayName[overlay]) + ": " + what + " differs, " + flags + " kind " +
					std::to_string(list.kind), where + " rec " + Show(*hit) + " | made " + Show(m));
		}
		for (auto& m : lost) {
			const int overlay = m.group == 11 ? O_TIMER : m.group == 12 ? O_SPEED : O_POSITION;
			now.Add(std::string(kOverlayName[overlay]) + ": built text with no recorded one at its place, " + flags +
				" kind " + std::to_string(list.kind), where + " made " + Show(m));
		}
		for (auto& w : want) {
			const int overlay = OverlayOf(w, rec);
			if (!w.used && on[overlay])
				now.Add(std::string(kOverlayName[overlay]) + ": recorded text with no built one at its place, " + flags +
					" kind " + std::to_string(list.kind), where + " rec " + Show(w));
		}

		if (now.all.empty()) {
			delay = delays[attempt];
			break;
		}
		}
		SPanelText panel;
		const bool have_panel = ReadPanel(list, panel);
		SSpeedText speed_text;
		ReadSpeed(list, speed_text);
		SPositionText position_text;
		ReadPosition(list, position_text);
		const SCvars cvars = { track.get(), t + delay, track.get() };
		STimerLook tl;
		SSpeedLook sl;
		SPositionLook pl;
		Looks(cvars, tl, sl, pl);
		const std::vector<SCmd> rec = Texts(list);
		if (rec.empty() && !tl.on && !sl.on && !pl.on)
			continue;
		++overlay_lists;
		char where_[64];
		snprintf(where_, sizeof(where_), "t=%llu kind%u", (unsigned long long)t, list.kind);
		const std::string where = where_;
		// The first comparison counts, unless a later one of the variables makes the list equal.
		const bool late = delay != 0;
		const int use = late ? 1 : 0;
		if (late) {
			causes.Add("variables: the picture shows a value before its CVAR record (list equal later)", where + " delay up to " +
				std::to_string((unsigned long long)(delay / 1000)) + " ms");
			if (delay > worst_delay)
				worst_delay = delay;
			late_commands += n_matched[use];
		} else if (!tried[0].all.empty() && NearChange(*track, t)) {
			// Several variables changing quickly: the picture holds a mix that no one time of the records gives, and a
			// value that was set and set back between two readings has no record at all.
			causes.Add("variables: a list that differs within 2 s of a change of a variable", where);
			near_commands += n_recorded[use] - n_matched[use];
		} else {
			for (auto& c : tried[0].all)
				for (uint64_t i = 0; i < c.second.count; ++i)
					causes.Add(c.first, i < c.second.example.size() ? c.second.example[size_t(i)] : "");
		}
		matched += n_matched[use];
		built_total += n_built[use];
		recorded_total += n_recorded[use];

		// Second pass: the computed values against the recorded digits, without R3 and without the recorded table.
		if (have_panel) {
			const auto Diff = [&](SMax& m, const SPanelTime& rec_t, uint64_t ticks, double bound) {
				if (!rec_t.has)
					return;
				uint64_t unit = 1000000;
				for (uint32_t i = 0; i < rec_t.decimals; ++i)
					unit /= 10;
				const uint64_t us = Us(ticks, s.frequency) / unit * unit;
				m.Add((double(us) - double(rec_t.us)) / 1000.0, bound, where + " " + rec_t.text);
			};
			Diff(list.kind == 0 ? rta0 : rta_other, panel.rta, s.rta_ticks, 20.0);
			Diff(igt, panel.igt, s.igt_ticks, 0.0);
			Diff(map, panel.map, s.map_ticks, 0.0);
			if (s.show_total)
				Diff(total, panel.total, s.finished_ticks, 0.0);
			const uint32_t start = s.done >= kOverlaySplitWindow ? s.done - kOverlaySplitWindow + 1 : 0;
			uint32_t recorded_done = 0;
			for (uint32_t i = 0; i < panel.row_count; ++i)
				if (panel.row[i].delta[0] || !strcmp(panel.row[i].time, " - ") || !strcmp(panel.row[i].time, "?"))
					recorded_done = start + i + 1;
			if (recorded_done > s.done)
				++split_count_differs;
			for (uint32_t i = start; i < s.done && i - start < panel.row_count; ++i) {
				uint64_t us;
				uint32_t decimals;
				if (!s.split[i].known || s.split[i].state != SPS_DONE || !PanelTimeParse(panel.row[i - start].time, us, decimals))
					continue;
				if (!tl.splits_absolute && i && !s.split[i - 1].known)
					continue;
				const uint64_t ticks = s.split[i].run_ticks - (!tl.splits_absolute && i ? s.split[i - 1].run_ticks : 0);
				uint64_t unit = 1000000;
				for (uint32_t k = 0; k < decimals; ++k)
					unit /= 10;
				split.Add((double(Us(ticks, s.frequency) / unit * unit) - double(us)) / 1000.0, 0.0, where + " " + panel.row[i - start].time);
			}
		}
		if (position_text.has[0] && s.actor) {
			float x, y, z;
			if (sscanf(position_text.text[0], "pos: %f %f %f", &x, &y, &z) == 3) {
				const double d = sqrt(double((x - s.position[0]) * (x - s.position[0]) + (y - s.position[1]) * (y - s.position[1]) +
					(z - s.position[2]) * (z - s.position[2])));
				pos.Add(d, 0.0015, where);
			}
		}
		// All ten speed lines: by label, without labels those of the recorded switches in draw order.
		if (s.actor) {
			uint32_t lines = 0, at = 0;
			for (int i = 0; i < SL_COUNT; ++i)
				lines += sl.line[i] ? 1 : 0;
			for (int i = 0; i < SL_COUNT; ++i) {
				const char* number = NULL;
				if (speed_text.has[i])
					number = speed_text.text[i] + strlen(kSpeedLabels[i]);
				else if (!sl.labels && sl.line[i] && speed_text.unlabelled_count == lines)
					number = speed_text.unlabelled[at++];
				float v;
				if (number && sscanf(number, "%f", &v) == 1)
					speed[i].Add(double(v) - s.speed[i], 0.0015, where);
			}
			float v;
			if (position_text.has[1] && sscanf(position_text.text[1], "yaw: %f", &v) == 1)
				yaw.Add(double(v) - s.yaw, 0.0015, where);
			if (position_text.has[2] && sscanf(position_text.text[2], "pitch: %f", &v) == 1)
				pitch.Add(double(v) - s.pitch, 0.0015, where);
		}
		// The delta and reference texts of the rows, computed from the records and the table, against the recorded ones.
		if (have_panel && tl.on && s.frequency) {
			STimerTable splits;
			track->Table(t, game, splits);
			const SDemoPanel p(s, splits, NULL);
			const float* table = Font(take_font);
			if (table) {
				live.Clear(list.width, list.height);
				CListFont font(live);
				font.Begin(0, 11, table, take_texture, table[kFontLineHeight]);
				float x, right, y;
				DrawTimerPanel(font, p, tl, x, right, y);
				SPanelText made;
				const uint32_t start = s.done >= kOverlaySplitWindow ? s.done - kOverlaySplitWindow + 1 : 0;
				if (ReadPanel(live.List(), made))
					for (uint32_t i = 0; i < panel.row_count && i < made.row_count; ++i) {
						++rows_compared;
						const SPanelRow& was = panel.row[i];
						const SPanelRow& now = made.row[i];
						if (start + i < s.done) {
							if (!was.delta[0] && !now.delta[0])
								continue;
							++deltas_compared;
							if (strcmp(was.delta, now.delta) && !delta_differs++)
								delta_where = where + " rec '" + was.delta + "' made '" + now.delta + "'";
						} else {
							++ref_compared;
							if (strcmp(was.time, now.time) && !ref_differs++)
								ref_where = where + " rec '" + was.time + "' made '" + now.time + "'";
						}
					}
			}
		}
	}

	printf("  lists %llu, with overlays %llu; commands: recorded %llu, built %llu, equal %llu\n", (unsigned long long)lists,
		(unsigned long long)overlay_lists, (unsigned long long)recorded_total, (unsigned long long)built_total,
		(unsigned long long)matched);
	if (worst_delay)
		printf("  of the equal commands %llu only with variables up to %llu ms later\n", (unsigned long long)late_commands,
			(unsigned long long)(worst_delay / 1000));
	if (near_commands)
		printf("  recorded commands without an equal one in lists near a change of a variable: %llu\n",
			(unsigned long long)near_commands);
	causes.Print();
	printf("  second pass (no recorded digits, no recorded table), ms unless said:\n");
	rta0.Print("RTA, lists of kind 0");
	rta_other.Print("RTA, other lists");
	igt.Print("IGT");
	map.Print("Map");
	total.Print("Total");
	split.Print("split row times");
	pos.Print("position, metres");
	yaw.Print("yaw, degrees");
	pitch.Print("pitch, degrees");
	for (int i = 0; i < SL_COUNT; ++i)
		speed[i].Print((std::string("speed line ") + speed_name[i]).c_str());
	if (rows_compared)
		printf("    rows %llu: delta texts differ %llu of %llu %s; reference texts differ %llu of %llu %s\n",
			(unsigned long long)rows_compared, (unsigned long long)delta_differs, (unsigned long long)deltas_compared,
			delta_where.c_str(), (unsigned long long)ref_differs, (unsigned long long)ref_compared, ref_where.c_str());
	if (split_count_differs)
		printf("    lists with a done row beyond the computed splits: %llu\n", (unsigned long long)split_count_differs);
	causes.all.erase("variables: the picture shows a value before its CVAR record (list equal later)");
	causes.all.erase("variables: a list that differs within 2 s of a change of a variable");
	return causes.all.empty();
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	unsigned cw;
	_controlfp_s(&cw, _PC_24, _MCW_PC);
#endif
	int failed = 0, takes = 0;
	for (int i = 1; i < argc; ++i) {
		if (!strcmp(argv[i], "-v")) {
			g_verbose = true;
			continue;
		}
		++takes;
		if (!Take(argv[i]))
			++failed;
	}
	printf("%d takes, %d with differences\n", takes, failed);
	return failed ? 1 : 0;
}
