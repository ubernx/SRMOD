// The live overlays of a demo (SrmLiveOverlay.h). Part of SrmGameUnitPlay.cpp.

#include "SrmLiveOverlay.h"
#include "SrmPuppets.h"
#include "../../../CustomHUD.h"
#include "../../gamemtllib.h"
#include "../../HUDCrosshair.h"
#include "../../Level.h"
#include "../../../igame_persistent.h"
#include "../../../Environment.h"
#include "../../../srm_demo/overlay/SrmOverlayLayout.h"

namespace srmd { namespace play {

namespace live_detail {

const u32	c_cross_group	= 3;
const u32	c_white			= 0xFFFFFFFF;		// HUDTarget.cpp, C_DEFAULT: the relation colour is not recorded
const float	c_aim_size		= 0.025f;			// C_SIZE
const float	c_near_lim		= 0.5f;				// NEAR_LIM
const float	c_spread		= 0.02f;			// Actor.cpp, the dispersion of a crosshair that is not dynamic
const float	c_shift			= 0.5f;				// SrmCap2D.cpp, what the recorder adds to the engine's 2D

struct SPick { float range; };

BOOL PickPassable(collide::rq_result& result, LPVOID params)
{
	if (!result.O)
	{
		const CDB::TRI* T = Level().ObjectSpace.GetStaticTris() + result.element;
		if (GMLib.GetMaterialByIdx(T->material)->Flags.is(SGameMtl::flPassable))
			return TRUE;
	}
	((SPick*)params)->range = result.range;
	return FALSE;
}

// The distance of the game's crosshair: its number with one decimal (HUDTarget.cpp, "%4.1f").
bool DistanceText(const S2DCmd& c)
{
	if (c.prim != PRIM_TEXT || c.align != 2)
		return false;
	const char* s = c.text;
	const char* const end = s + strnlen(s, sizeof(c.text));
	while (s < end && *s == ' ')
		++s;
	const char* const digits = s;
	while (s < end && *s >= '0' && *s <= '9')
		++s;
	return s != digits && end - s == 2 && s[0] == '.' && s[1] >= '0' && s[1] <= '9';
}

bool TextureThere(const char* name)
{
	static const char* const paths[] = { "$level$", "$game_saves$", "$game_textures$" };
	string_path file;
	for (u32 i = 0; name && name[0] && xr_strlen(name) <= 200 && i < sizeof(paths) / sizeof(paths[0]); ++i)
		if (FS.path_exist(paths[i]) && FS.exist(file, paths[i], name, ".dds"))
			return true;
	return false;
}

// A table of zeros is a font that did not decode: nothing would be drawn with it.
bool Usable(const float* table) { return table && FontUsable(table); }

// Binoculars have no crosshair; grenades, the bolt and detectors are no weapons (Actor.cpp, ShowCrosshair).
bool WeaponWithCrosshair(ISrmDemoReader& r, u32 section_id)
{
	u32 kind = 0;
	LPCSTR const section = section_id ? r.DictString(section_id, &kind) : NULL;
	if (!section || !section[0] || !pSettings->section_exist(section) || !pSettings->line_exist(section, "class"))
		return false;
	return CrosshairClass(pSettings->r_string(section, "class"));
}

u64 Us(u64 ticks, u64 f) { return f ? ticks / f * 1000000 + ticks % f * 1000000 / f : 0; }

double Seconds(u64 ticks, u64 f)
{
	SSrmPrecise precise;
	volatile double a = double(ticks);
	volatile double b = double(f ? f : 1);
	volatile double s = a / b;
	return s;
}

// The values of the timer panel for DrawTimerPanel: the state, the table and, where the take showed a value, its digits.
struct SDemoPanel
{
	const SOverlayState& s;
	const STimerTable& table;
	const SPanelText* shown;	// NULL: no recorded digits
	bool row_texts;				// the rows were written with the precision and the display that hold now
	u64 rta_us;					// already held inside the recorded digits, and the true RTA of a lockstep take

	SDemoPanel(const SOverlayState& st, const STimerTable& tb) : s(st), table(tb), shown(NULL), row_texts(false), rta_us(0) {}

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
		return shown && row_texts && i >= start && i - start < shown->row_count ? &shown->row[i - start] : NULL;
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
	static double FromUs(u64 us)
	{
		SSrmPrecise precise;
		volatile double v = double(us);
		volatile double r = v / 1e6;
		return r;
	}
	double Held(u64 ticks, const SPanelTime* t) const
	{
		u64 us = Us(ticks, s.frequency);
		if (t && t->has)
			us = HoldInside(us, t->text);
		return FromUs(us);
	}
	double Rta() const { return FromUs(rta_us); }
	double Igt() const { return Held(s.igt_ticks, shown ? &shown->igt : NULL); }
	double Map() const { return Held(s.map_ticks, shown ? &shown->map : NULL); }
	// A take that ends inside its first load has no START record: its recorded RTA says that the timer counted.
	bool Counting() const
	{
		return s.counting || ((s.timer_state & TFS_ARMED) && shown && shown->rta.has && shown->rta.us > 0);
	}
	bool ShowTotal() const { return s.show_total || (shown && shown->total.has); }
	double Total() const { return Held(s.finished_ticks, shown ? &shown->total : NULL); }
};

}	// namespace live_detail

float RayWorld(const Fvector& origin, const Fvector& dir, float max_dist, bool skip_passable)
{
	if (!g_pGameLevel || !g_pGameLevel->bReady || !(max_dist > 0.f))
		return max_dist;
	if (!skip_passable)
	{
		collide::rq_result hit;
		return Level().ObjectSpace.RayPick(origin, dir, max_dist, collide::rqtStatic, hit, NULL) ? _min(hit.range, max_dist) : max_dist;
	}
	live_detail::SPick pick = { max_dist };
	collide::ray_defs ray(origin, dir, max_dist, CDB::OPT_CULL, collide::rqtStatic);
	collide::rq_results results;
	if (!fis_zero(ray.dir.square_magnitude()))
		Level().ObjectSpace.RayQuery(results, ray, live_detail::PickPassable, &pick, NULL, NULL);
	return _min(pick.range, max_dist);
}

float RayPuppet(const CSrmPuppet& p, const Fvector& origin, const Fvector& dir)
{
	// What somebody holds belongs to him. The sphere of a model is wide: two thirds of it.
	if (!p.m_shown || p.m_parent)
		return -1.f;
	Fvector to;
	to.sub(p.spatial.sphere.P, origin);
	const float along = to.dotproduct(dir), radius = p.spatial.sphere.R * 0.66f, off = to.square_magnitude() - along * along;
	if (along <= 0.f || off > radius * radius)
		return -1.f;
	return along - _sqrt(radius * radius - off);
}

CLiveOverlay::CLiveOverlay() : m_cross_count(0), m_cross_vtx_count(0), m_cross_table_set(false), m_cross_kind(eCrossNone),
	m_drawn(0), m_t_us(0), m_font_state(eFontUnknown), m_take_font(0), m_take_texture(0), m_name_count(0)
{
}

void CLiveOverlay::Take()
{
	m_font_state = eFontUnknown;
	m_list.Clear(0, 0);
	m_cross_count = m_cross_vtx_count = 0;
	m_cross_table_set = false;
	m_cross_kind = eCrossNone;
	m_drawn = 0;
}

S2DList CLiveOverlay::Cross() const
{
	const S2DList l = { m_list.width, m_list.height, 0, m_cross_count, m_cross_cmd, m_cross_vtx, m_cross_vtx_count };
	return l;
}

const float* CLiveOverlay::Font(u32 id) const
{
	if (id < kLiveIds || id >= kLiveIds + kLiveOverlays)
		return NULL;
	if (id - kLiveIds == 3)
		return m_cross_table_set ? m_cross_table : NULL;
	return m_list.Table(id - kLiveIds);
}

const char* CLiveOverlay::TextureName(u32 id) const
{
	return id >= kLiveIds + 16 && id - kLiveIds - 16 < m_name_count ? m_names[id - kLiveIds - 16] : NULL;
}

u32 CLiveOverlay::Name(const char* texture)
{
	u32 i = 0;
	while (i < m_name_count && xr_strcmp(m_names[i], texture))
		++i;
	if (i == m_name_count)
	{
		if (i >= kNames || xr_strlen(texture) >= sizeof(m_names[0]))
			return 0;
		strcpy_s(m_names[m_name_count++], texture);
	}
	return kLiveIds + 16 + i;
}

bool CLiveOverlay::Recorded(ISrmDemoReader& r, u64 t_us, const char* name, bool fallback) const
{
	char v[32];
	if (!r.CvarAt(t_us, name, v, sizeof(v)) || !v[0])
		return fallback;
	return xr_strcmp(v, "off") && xr_strcmp(v, "0") && xr_strcmp(v, "false");
}

// The font of the overlays: the one that the take's own overlays were drawn with, else the engine's for its width (D6).
bool CLiveOverlay::Font(ISrmDemoReader& r, const SPicture& p, bool timer, float (&table)[kFontTableFloats], u32& texture, float& height)
{
	if (m_font_state == eFontUnknown)
	{
		m_font_state = eFontEngine;
		u32 kind = 0;
		if (r.OverlayFont(FALSE, m_take_font, m_take_texture) && live_detail::Usable(r.FontTable(m_take_font)))
		{
			LPCSTR const name = r.DictString(m_take_texture, &kind);
			if (kind == DK_TEXTURE && live_detail::TextureThere(name))
				m_font_state = eFontTake;
		}
	}
	if (m_font_state == eFontTake)
	{
		const float* const t = r.FontTable(m_take_font);
		if (!t)
			return false;
		CopyMemory(table, t, sizeof(table));
		texture = m_take_texture;
		height = t[kFontLineHeight];
		return true;
	}
	char name[128];
	if (!SRMOverlayFont(p.width, timer, table, name, height))
		return false;
	texture = Name(name);
	return texture != 0;
}

bool CLiveOverlay::Append(const S2DCmd& cmd, const S2DVertex* v)
{
	if (m_cross_count >= kCrossCmd || cmd.vertex_count > kCrossVtx - m_cross_vtx_count)
		return false;
	S2DCmd& c = m_cross_cmd[m_cross_count++];
	c = cmd;
	c.group = live_detail::c_cross_group;
	c.first_vertex = m_cross_vtx_count;
	CopyMemory(m_cross_vtx + m_cross_vtx_count, v, cmd.vertex_count * sizeof(S2DVertex));
	m_cross_vtx_count += cmd.vertex_count;
	return true;
}

void CLiveOverlay::Cross(ISrmDemoReader& r, const SPicture& p, const SOverlayState& s)
{
	using namespace live_detail;
	if (!psHUD_Flags.test(HUD_CROSSHAIR))
		return;

	bool recorded = false, shape = false;
	int distance = -1;
	for (u32 i = 0; p.list && i < p.list->count; ++i)
	{
		const S2DCmd& c = p.list->cmd[i];
		if (c.group != c_cross_group)
			continue;
		recorded = true;
		if (c.first_vertex > p.list->vertex_total || c.vertex_count > p.list->vertex_total - c.first_vertex ||
			!Append(c, p.list->vtx + c.first_vertex))
			continue;
		if (c.prim != PRIM_TEXT)
			shape = true;
		else if (distance < 0 && c.vertex_count && DistanceText(c))
			distance = int(m_cross_count) - 1;
	}

	SSrmCamSample cam;
	ZeroMemory(&cam, sizeof(cam));
	const bool camera = p.world && r.Camera(p.t_us, cam) && cam.fov > 0.f && cam.aspect > 0.f;

	// Without a recorded one only a crosshair that was off while recording is drawn, never over a film or a loading
	// picture (D1) and not in a scene that hides the HUD.
	bool live = false;
	if (!recorded)
	{
		// After the death of the actor the game draws it whatever these flags say: the camera of the death is not first person.
		live = camera && (!p.list || CrossMayBeMade(*p.list)) && s.actor && (!(s.actor_flags & ACF_ALIVE) || (s.actor_flags & ACF_FIRST_PERSON)) &&
			!s.dialog && !s.zoom && !Recorded(r, p.t_us, "hud_crosshair", true);
		if (!live)
			return;
	}

	const float w = float(m_list.width), h = float(m_list.height);
	const float cx = w * 0.5f, cy = h * 0.5f;
	// Fixed spread of the cross: what SetDispersion makes of 0.02 with the recorded camera.
	float from = 0.f, to = 0.f;
	if (camera)
	{
		const float m11 = cam.aspect / tanf(deg2rad(cam.fov * cam.aspect) * 0.5f);
		const float least = pSettings->r_float(HUD_CURSOR_SECTION, "min_radius") * w;
		const float most = pSettings->r_float(HUD_CURSOR_SECTION, "max_radius") * w;
		float radius = _abs(_sin(c_spread) * m11) * cx;		// the division by the depth takes NEAR away
		clamp(radius, least, _max(least, most));
		from = least + radius;
		to = from + pSettings->r_float(HUD_CURSOR_SECTION, "cross_length") * w;
	}
	const float cross[10][2] = {
		{ cx + 1, cy + from }, { cx + 1, cy + to }, { cx + 1, cy - from }, { cx + 1, cy - to }, { cx + from + 1, cy },
		{ cx + to + 1, cy }, { cx - from, cy }, { cx - to, cy }, { cx, cy }, { cx + 1, cy }
	};

	// cl_dynamiccrosshair 0: the recorded cross gets the fixed spread. A take recorded with it off has it already.
	if (recorded && camera && !psHUD_Flags.test(HUD_CROSSHAIR_DYNAMIC) && Recorded(r, p.t_us, "cl_dynamiccrosshair", true))
		for (u32 i = 0; i < m_cross_count; ++i)
		{
			const S2DCmd& c = m_cross_cmd[i];
			if (c.prim != PRIM_LINES || c.vertex_count != 10)
				continue;
			for (u32 k = 0; k < 10; ++k)
			{
				m_cross_vtx[c.first_vertex + k].x = cross[k][0] + c_shift;
				m_cross_vtx[c.first_vertex + k].y = cross[k][1] + c_shift;
			}
		}

	const bool show_distance = !!psHUD_Flags.test(HUD_CROSSHAIR_DIST);
	const bool add_distance = show_distance && distance < 0 && camera && (live ||
		(shape && !Recorded(r, p.t_us, "hud_crosshair_dist", true)));

	float range = 0.f;
	if (camera && (live || add_distance))
	{
		Fmatrix m;
		m.rotation(cam.rot);
		const float far_away = g_pGamePersistent->Environment().CurrentEnv.far_plane * 0.99f;
		float best = RayWorld(cam.pos, m.k, far_away, true);
		const xr_vector<CSrmPuppet*>& list = Puppets().List();
		for (u32 i = 0; i < list.size(); ++i)
		{
			if (list[i]->m_flags & PUF_ACTOR)
				continue;
			const float hit = RayPuppet(*list[i], cam.pos, m.k);
			if (hit >= 0.f && hit < best)
				best = hit;
		}
		range = best < far_away ? _max(best, c_near_lim) : far_away;
	}

	if (live)
	{
		S2DCmd c;
		ZeroMemory(&c, sizeof(c));
		c.colour = c_white;
		S2DVertex v[10];
		ZeroMemory(v, sizeof(v));
		for (u32 k = 0; k < 10; ++k)
			v[k].colour = c_white;
		if (WeaponWithCrosshair(r, s.active_item))
		{
			c.prim = PRIM_LINES;
			c.blender = B2D_WIRE;
			c.vertex_count = 10;
			for (u32 k = 0; k < 10; ++k)
			{
				v[k].x = cross[k][0] + c_shift;
				v[k].y = cross[k][1] + c_shift;
			}
			Append(c, v);
		}
		else if (range > 0.f)
		{
			// The aim point, as CHUDTarget::Render makes it for the middle of the picture.
			const float size = w * c_aim_size / powf(range, 0.2f);
			c.prim = PRIM_QUAD;
			c.blender = B2D_CURSOR;
			c.texture = Name("ui\\cursor");
			c.vertex_count = 2;
			v[0].x = cx - size + c_shift;
			v[0].y = cy - size + c_shift;
			v[1].x = cx + size + c_shift;
			v[1].y = cy + size + c_shift;
			v[1].u = v[1].v = 1.f;
			if (c.texture)
				Append(c, v);
		}
	}
	m_cross_kind = recorded ? eCrossRecorded : m_cross_count ? eCrossLive : eCrossNone;

	// hud_crosshair_dist 0: the distance goes and the texts under it move up its line.
	if (!show_distance && distance >= 0)
	{
		const float line = m_cross_cmd[distance].text_height;
		const float y = m_cross_vtx[m_cross_cmd[distance].first_vertex].y;
		for (u32 i = distance; i + 1 < m_cross_count; ++i)
			m_cross_cmd[i] = m_cross_cmd[i + 1];
		--m_cross_count;
		for (u32 i = 0; i < m_cross_count; ++i)
		{
			const S2DCmd& c = m_cross_cmd[i];
			if (c.prim == PRIM_TEXT && c.vertex_count && m_cross_vtx[c.first_vertex].y > y)
				m_cross_vtx[c.first_vertex].y -= line;
		}
		return;
	}
	if (!add_distance)
		return;

	// Its font: the one of the take's recorded distance texts, else the HUD's for the recorded width (D6).
	S2DCmd c;
	ZeroMemory(&c, sizeof(c));
	u32 font = 0, texture = 0, kind = 0;
	const float* table = r.OverlayFont(TRUE, font, texture) ? r.FontTable(font) : NULL;
	LPCSTR const name = table ? r.DictString(texture, &kind) : NULL;
	float height = 0.f;
	if (Usable(table) && kind == DK_TEXTURE && TextureThere(name))
		height = table[kFontLineHeight];
	else
	{
		char engine_name[128];
		if (!SRMOverlayHudFont(p.width, m_cross_table, engine_name, height) || !(texture = Name(engine_name)))
			return;
		m_cross_table_set = true;
		font = kLiveIds + 3;
	}

	S2DVertex v;
	CrossTextPlace(m_list.width, m_list.height, v.x, v.y);
	v.u = v.v = 0.f;
	v.colour = c_white;
	for (u32 i = 0; i < m_cross_count; ++i)
	{
		const S2DCmd& t = m_cross_cmd[i];
		if (t.prim == PRIM_TEXT && t.vertex_count && m_cross_vtx[t.first_vertex].y >= v.y - 1.5f)
			m_cross_vtx[t.first_vertex].y += height;
	}
	c.prim = PRIM_TEXT;
	c.blender = B2D_FONT;
	c.align = 2;
	c.font = font;
	c.texture = texture;
	c.colour = c_white;
	c.vertex_count = 1;
	c.text_height = height;
	c.text_scale = 1.f;
	sprintf_s(c.text, "%4.1f", range);
	Append(c, &v);
}

void CLiveOverlay::Panel(ISrmDemoReader& r, const SPicture& p, const SOverlayState& s, const STimerLook& look)
{
	using namespace live_detail;
	float table[kFontTableFloats];
	u32 texture = 0;
	float height = 0.f;
	if (!Font(r, p, true, table, texture, height))
		return;

	SPanelText text;
	const bool have_text = p.list && ReadPanel(*p.list, text);

	STimerTable game, splits;
	SRMOverlayTable(game);
	if (!r.OverlayTable(p.t_us, game, splits))
		splits = game;

	SOverlayState state = s;
	// Without a usable record of the run the recorded rows are all there is (D25).
	if (!state.frequency && have_text)
	{
		u32 done = 0;
		for (u32 i = 0; i < text.row_count; ++i)
			if (text.row[i].delta[0] || !xr_strcmp(text.row[i].time, " - ") || !xr_strcmp(text.row[i].time, "?"))
				done = i + 1;
		state.done = done;
		for (u32 i = 0; i < done; ++i)
		{
			state.split[i].state = SPS_DONE;
			state.split[i].known = false;
		}
		u8 seen[kOverlayMaxSplits] = {};
		MergePanel(text, done, false, state.split, 0, splits, seen);
	}

	SDemoPanel panel(state, splits);
	if (have_text)
	{
		panel.shown = &text;
		char v[32];
		const int precision = r.CvarAt(p.t_us, "srm_timer_precision", v, sizeof(v)) ? atoi(v) : look.precision;
		panel.row_texts = clampr(precision, 0, 4) == clampr(look.precision, 0, 4) &&
			Recorded(r, p.t_us, "srm_timer_splits_absolute", look.splits_absolute) == look.splits_absolute;
	}

	// The RTA: inside the recorded digits, and of a lockstep take without what a slow PC added (D13).
	panel.rta_us = Us(state.rta_ticks, state.frequency);
	if (have_text && text.rta.has)
		panel.rta_us = HoldInside(panel.rta_us, text.rta.text);
	if (p.true_rta)
		panel.rta_us = TrueRtaUs(r, RunEnd(p.marks, p.mark_count, p.t_us), panel.rta_us);

	CListFont font(m_list);
	font.Begin(0, 11, table, texture, height);
	float chain_x, chain_right, chain_y;
	DrawTimerPanel(font, panel, look, chain_x, chain_right, chain_y);
	m_drawn |= 1u << 11;
}

void CLiveOverlay::Speed(ISrmDemoReader& r, const SPicture& p, const SOverlayState& s, const SSpeedLook& look)
{
	float table[kFontTableFloats];
	u32 texture = 0;
	float height = 0.f;
	if (!Font(r, p, false, table, texture, height))
		return;

	double value[SL_COUNT];
	CopyMemory(value, s.speed, sizeof(value));
	const char* shown[SL_COUNT] = {};

	// Where the take showed a line, its number (R3); the labels are those of now.
	SSpeedText text;
	if (p.list && ReadSpeed(*p.list, text))
	{
		static const struct { const char* name; bool on; } line[SL_COUNT] = {
			{ "horizontal", true }, { "accel", false }, { "jerk", false }, { "vertical", true }, { "average", true },
			{ "distance", true }, { "max", false }, { "jump_max", false }, { "jump_gap", false }, { "jump_speed", false } };
		// Lines without labels are those of the recorded switches, in draw order (D8).
		bool recorded[SL_COUNT];
		u32 lines = 0, at = 0;
		for (u32 i = 0; i < SL_COUNT; ++i)
		{
			char name[64];
			strconcat(name, "srm_speedometer_draw_", line[i].name);
			recorded[i] = Recorded(r, p.t_us, name, line[i].on);
			lines += recorded[i] ? 1 : 0;
		}
		for (u32 i = 0; i < SL_COUNT; ++i)
		{
			// Only a number that the game can have written; else the computed value stays.
			const char* number = NULL;
			if (text.has[i])
				number = SpeedLineNumber(text.text[i], i);
			else if (recorded[i] && text.unlabelled_count == lines && at < text.unlabelled_count)
				number = text.unlabelled[at++];
			if (number)
				value[i] = strtod(number, NULL);
		}
	}

	CListFont font(m_list);
	font.Begin(1, 12, table, texture, height);
	DrawSpeedometer(font, value, shown, look);
	m_drawn |= 1u << 12;
}

void CLiveOverlay::Position(ISrmDemoReader& r, const SPicture& p, const SOverlayState& s, const SPositionLook& look)
{
	float table[kFontTableFloats];
	u32 texture = 0;
	float height = 0.f;
	if (!Font(r, p, false, table, texture, height))
		return;

	SPositionValues v;
	v.actor = s.actor;
	CopyMemory(v.position, s.position, sizeof(v.position));
	v.yaw = s.yaw;
	v.pitch = s.pitch;
	v.level = s.level_name;

	SPositionText text;
	const bool have = p.list && ReadPosition(*p.list, text);
	const char* shown[4];
	for (u32 i = 0; i < 4; ++i)
		shown[i] = have && text.has[i] ? text.text[i] : NULL;

	CListFont font(m_list);
	font.Begin(2, 13, table, texture, height);
	DrawPosition(font, v, shown, look);
	m_drawn |= 1u << 13;
}

void CLiveOverlay::Build(ISrmDemoReader& r, const SPicture& p)
{
	m_list.Clear(u16(_min(p.width, 65535u)), u16(_min(p.height, 65535u)));
	m_cross_count = m_cross_vtx_count = 0;
	m_cross_table_set = false;
	m_cross_kind = eCrossNone;
	m_drawn = 0;
	m_t_us = p.t_us;
	if (!p.width || !p.height)
		return;

	SOverlayState state;
	if (!r.OverlayAt(p.t_us, state))
		ZeroMemory(&state, sizeof(state));

	if (p.groups & (1u << live_detail::c_cross_group))
		Cross(r, p, state);

	STimerLook timer;
	SSpeedLook speed;
	SPositionLook position;
	SRMOverlayLooks(timer, speed, position);
	// In the order of the live game (Stats.cpp).
	if (speed.on && (p.groups & (1u << 12)))
		Speed(r, p, state, speed);
	if (position.on && (p.groups & (1u << 13)))
		Position(r, p, state, position);
	if (timer.on && (p.groups & (1u << 11)))
		Panel(r, p, state, timer);
}

}}
