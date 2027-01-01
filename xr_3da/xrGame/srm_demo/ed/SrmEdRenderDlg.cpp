// Definitions of SrmEdRenderDlg.h. No precompiled header.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "SrmEdRenderDlg.h"
#include "SrmEdProject.h"
#include "SrmEdTimeline.h"

namespace srmd { namespace ed {

using namespace srmui;
using namespace srmui::ui;

namespace render_detail {

const float kLabelW = 150, kRowGap = 8, kPreviewW = 960;
const double kSecondsPerSubPixel = 0.55 / (16.0 * 3840 * 2160), kSecondsPerFrame = 0.01;

inline float Max(float a, float b) { return a > b ? a : b; }
inline float Min(float a, float b) { return a < b ? a : b; }

// A row: the label at the left, the rest for the controls.
struct SRows
{
	CContext& c; float x0, x1, y, h, label_w, gap;
	SRows(CContext& context, const SRect& r) : c(context), x0(r.x0), x1(r.x1), y(r.y0)
	{
		h = Max(c.Px(kFieldH), c.Draw().LineHeight(eFontSmall) + c.Px(8));
		label_w = c.Px(kLabelW); gap = c.Px(kRowGap);
	}
	SRows& operator=(const SRows&) = delete;
	SRect Next(const char* label)
	{
		Label(c, MakeRect(x0, y, label_w - c.Px(10), h), eFontSmall, kTextDim, label);
		const SRect r = MakeRect(x0 + label_w, y, x1 - x0 - label_w, h);
		y += h + gap;
		return r;
	}
};

// A choice of several, as a segmented control of a given width; true when it changed.
bool Choice(CContext& c, SRect& row, float w_ref, const char* id, const char* const* labels, int count, int& value)
{
	const float w = Min(c.Px(w_ref), Width(row));
	c.PushId(id);
	int v = value;
	const bool changed = Segmented(c, MakeRect(row.x0, row.y0, w, Height(row)), labels, count, v, kAccent) && v != value;
	c.PopId();
	if (changed) value = v;
	row.x0 += w + c.Px(10);
	return changed;
}

bool Number(SEdPanelIn& f, SRect& row, float w_ref, const char* id, const char* caption, int& value, float per_px, int lo, int hi)
{
	CContext& c = f.ui;
	const float w = Min(c.Px(w_ref), Width(row));
	float v = (float)value;
	// Tab skips a disabled field: it takes no focus (the shutter without motion blur).
	if (!c.Disabled()) f.ps.fields.push_back(c.MakeId(id));
	const bool changed = NumberField(c, MakeRect(row.x0, row.y0, w, Height(row)), id, v, per_px, (float)lo, (float)hi, 0, caption) && (int)v != value;
	if (changed) value = (int)v;
	row.x0 += w + c.Px(10);
	return changed;
}

bool Toggle(CContext& c, SRect& row, const char* label, int& value)
{
	const float w = Snap(c.Draw().TextWidth(eFontSmall, label) + c.Px(kPadX) * 2 + c.Px(8));
	c.PushId(label);
	const bool clicked = ToggleButton(c, MakeRect(row.x0, row.y0, w, Height(row)), label, value != 0, kAccent);
	c.PopId();
	if (clicked) value = !value;
	row.x0 += w + c.Px(6);
	return clicked;
}

float SmallChipW(CContext& c, const char* label) { return Snap(c.Draw().TextWidth(eFontSmall, label) + c.Px(kChipPadX) * 2); }

// The preset names of the dialog: the five built in, then those of the user's file that are not built in.
int PresetNames(const std::string& presets_text, char (*names)[32])
{
	SEdRenderParams scratch;
	int count = 0;
	for (int i = 0; count < kEdMaxPresets; ++i) { const char* name = EdPresetBuiltIn(i, scratch); if (!name) break; snprintf(names[count++], 32, "%s", name); }
	char user[kEdMaxPresets][32];
	const int users = presets_text.empty() ? 0 : EdPresetNames(presets_text.data(), presets_text.size(), user, kEdMaxPresets);
	for (int i = 0; i < users && count < kEdMaxPresets; ++i)
	{
		bool built = false;
		for (int k = 0; k < count && !built; ++k) built = !strcmp(names[k], user[i]);
		if (!built) memcpy(names[count++], user[i], 32);
	}
	return count;
}

// Lines the preset chips take in a row of this width; the last one keeps room for the note "custom".
int PresetLines(CContext& c, float width, const char (*names)[32], int count)
{
	int lines = 1;
	float x = 0;
	for (int i = 0; i <= count; ++i)
	{
		const float w = i < count ? SmallChipW(c, names[i]) : Snap(c.Draw().TextWidth(eFontSmall, "custom, not saved")) + c.Px(6);
		if (x > 0 && x + w > width) { ++lines; x = 0; }
		x += w + c.Px(6);
	}
	return lines;
}

bool SmallChip(CContext& c, SRect& row, const char* label, bool on, int index)
{
	const float w = SmallChipW(c, label);
	if (row.x0 + w > row.x1) return false;
	c.PushId("chip", index);
	const bool clicked = EdChoiceChip(c, MakeRect(row.x0, row.y0, w, Height(row)), label, on);
	c.PopId();
	row.x0 += w + c.Px(6);
	return clicked;
}

// The ranges whose parameters the dialog shows: one, every one ("All ranges"), or -1 (no range: the project's).
void ShownRanges(const SEdProject& p, int range, std::vector<int>& out)
{
	out.clear();
	if (range >= 0 && range < (int)p.ranges.size()) out.push_back(range);
	else if (p.ranges.empty()) out.push_back(-1);
	else for (int i = 0; i < (int)p.ranges.size(); ++i) out.push_back(i);
}

// The line of the encoder and the line of the memory (H.10.8) for the ranges shown. True: a start is refused. 'note'
// gets the reason of a memory refusal, which is too long for the row and is the only line that says why Render is off:
// the dialog shows it in the notice box under the summary.
bool CheckLines(SEdPanelIn& f, SRows& rows, int range, const std::vector<SEdRenderChecked>& checks, char* note, size_t note_cap)
{
	if (note_cap) note[0] = 0;
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	std::vector<int> shown;
	ShownRanges(f.p, range, shown);
	int pending_encoder = 0, pending_memory = 0, bad_encoder = -1, bad_memory = -1;
	const SEdRenderCheck* first = 0;
	const SEdRenderCheck* answers[2] = { 0, 0 };                 // the first refusal of the encoder, of the memory
	for (size_t i = 0; i < shown.size(); ++i)
	{
		SEdRenderParams own;
		char own_name[32];
		EdRenderParamsFor(f.p, shown[i], f.ctx, own, own_name);
		const SEdRenderCheck* a = EdRenderCheckFor(checks, f.p, shown[i], own);
		if (!first) first = a;
		if (!a || a->encoder == 0) ++pending_encoder;
		else if (a->encoder == 2 && bad_encoder < 0) { bad_encoder = shown[i]; answers[0] = a; }
		if (!a || a->memory == 0) ++pending_memory;
		else if (a->memory == 2 && bad_memory < 0) { bad_memory = shown[i]; answers[1] = a; }
	}
	const bool several = shown.size() > 1;
	const auto Line = [&](const char* label, Color colour, EIcon icon, const char* text)
	{
		SRect row = rows.Next(label);
		if (icon != eIconCount)
		{
			d.Icon(icon, row.x0 + c.Px(8), Snap((row.y0 + row.y1) * 0.5f), c.Px(kIconSmallPx), colour);
			row.x0 += c.Px(22);
		}
		Label(c, row, eFontSmall, colour == kError ? Mix(kError, kWhite, 0.35f) : colour, text);
		if (c.PointerIn(row) && d.TextWidth(eFontSmall, text) > Width(row)) c.RequestTooltip(text);
	};
	char text[320];
	const char* name = 0;
	// The encoder.
	if (bad_encoder >= 0)
	{
		name = several && bad_encoder >= 0 ? f.p.ranges[bad_encoder].name : 0;
		snprintf(text, sizeof(text), "%s%snot available: %s", name ? name : "", name ? ": " : "", answers[0]->message[0] ? answers[0]->message : "the probe gave no reason");
		Line("Encoder", kError, eIconWarning, text);
	}
	else if (pending_encoder)
	{
		if (several) snprintf(text, sizeof(text), "asking the encoder for %d range%s...", pending_encoder, pending_encoder == 1 ? "" : "s");
		else snprintf(text, sizeof(text), "asking the encoder...");
		Line("Encoder", kTextDim, eIconCount, text);
	}
	else
	{
		if (several) snprintf(text, sizeof(text), "available for every range");
		else snprintf(text, sizeof(text), "%s", first->encoder_name[0] ? first->encoder_name : "available");
		Line("Encoder", 0xFF5CE08A, eIconCheck, text);
	}
	// The memory (I.5).
	if (bad_memory >= 0)
	{
		const SEdRenderCheck& a = *answers[1];
		name = several ? f.p.ranges[bad_memory].name : 0;
		snprintf(text, sizeof(text), "%s%srefused: %d MiB free, largest block %d MiB", name ? name : "", name ? ": " : "", a.free_mib, a.largest_mib);
		Line("Memory", kError, eIconWarning, text);
		if (a.encoder != 2 && a.message[0] && note_cap) snprintf(note, note_cap, "Memory: %s", a.message);
	}
	else if (pending_memory) Line("Memory", kTextDim, eIconCount, "checking...");
	else
	{
		if (several) snprintf(text, sizeof(text), "enough for every range");
		else snprintf(text, sizeof(text), "enough: %d MiB free, largest block %d MiB, video memory %d MiB", first->free_mib, first->largest_mib, first->video_mib);
		Line("Memory", 0xFF5CE08A, eIconCheck, text);
	}
	return bad_encoder >= 0 || bad_memory >= 0;
}

// While a job runs: the window of the frame in the render's aspect and a glass panel under it. The job draws its picture
// into the real back buffer under the editor's lists (I.10), so the window is left open: only its frame is drawn.
void Progress(SEdPanelIn& f, const SRect& screen, const SEdJob& job, float render_aspect, int range, const char* title)
{
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	const float panel_h = Max(c.Px(150), d.LineHeight(eFontTitle) + d.LineHeight(eFontBody) + d.LineHeight(eFontSmall) * 2 + c.Px(70)), gap = c.Px(12);
	float w = Min(c.Px(kPreviewW), Width(screen) - c.Px(48)), h = w / render_aspect;
	const float most_h = Height(screen) - panel_h - gap - c.Px(48);
	if (h > most_h) { h = most_h; w = h * render_aspect; }
	const float x0 = Snap((screen.x0 + screen.x1 - w) * 0.5f), y0 = Snap((screen.y0 + screen.y1 - h - gap - panel_h) * 0.5f);
	const SRect window = MakeRect(x0, y0, Snap(w), Snap(h));
	// The shade around the window, the window's frame and its label.
	const Color shade = 0x8C000000;
	d.Rect(MakeRect(screen.x0, screen.y0, Width(screen), window.y0 - screen.y0), shade);
	d.Rect(MakeRect(screen.x0, window.y1, Width(screen), screen.y1 - window.y1), shade);
	d.Rect(MakeRect(screen.x0, window.y0, window.x0 - screen.x0, Height(window)), shade);
	d.Rect(MakeRect(window.x1, window.y0, screen.x1 - window.x1, Height(window)), shade);
	c.BlockMouse(screen);
	d.RoundRectLine(Inset(window, -2), c.Px(2), 2, 0xB3FFFFFF);
	const SRect tag = MakeRect(window.x0 + c.Px(10), window.y0 + c.Px(10), Snap(d.TextWidth(eFontSmall, "frame of the render") + c.Px(20)), Max(c.Px(22), d.LineHeight(eFontSmall) + c.Px(6)));
	d.RoundRect(tag, Height(tag) * 0.5f, kPanelFill);
	d.TextIn(eFontSmall, tag, 0, 0, kTextDim, "frame of the render");
	// The panel: title and buttons, the bar, the line of I.10, the file, the ranges still to come.
	const SRect panel = MakeRect(window.x0, window.y1 + gap, Width(window), panel_h);
	Panel(c, panel);
	SRect body = Inset(panel, c.Px(16));
	const float button_h = Max(c.Px(kButtonH), d.LineHeight(eFontSmall) + c.Px(10));
	SRect head = CutTop(body, button_h);
	// The cancel asks first (I.10): the frames so far are lost unless the container is fragmented.
	if (!f.ps.cancel_confirm)
	{
		if (Button(c, MakeRect(head.x1 - c.Px(140), head.y0, c.Px(140), button_h), "Cancel the job", kError, kWhite)) f.ps.cancel_confirm = true;
		if (Button(c, MakeRect(head.x1 - c.Px(250), head.y0, c.Px(100), button_h), "Hide")) f.out.push_back(EdCmd(CMD_RENDER_DIALOG));
		Label(c, MakeRect(head.x0, head.y0, Width(head) - c.Px(260), button_h), eFontTitle, kText, title);
	}
	else
	{
		if (Button(c, MakeRect(head.x1 - c.Px(140), head.y0, c.Px(140), button_h), "Yes, cancel", kError, kWhite)) { f.out.push_back(EdCmd(CMD_RENDER_CANCEL)); f.ps.cancel_confirm = false; }
		if (Button(c, MakeRect(head.x1 - c.Px(300), head.y0, c.Px(150), button_h), "Keep rendering")) f.ps.cancel_confirm = false;
		Label(c, MakeRect(head.x0, head.y0, Width(head) - c.Px(310), button_h), eFontTitle, kWarning, "Cancel the job?");
	}
	CutTop(body, c.Px(12));
	const float bar_h = c.Px(8);
	const SRect bar = CutTop(body, bar_h);
	const float part = job.frames > 0 ? (float)((double)job.frame / (double)job.frames) : 0.f;
	d.RoundRect(bar, bar_h * 0.5f, kWidget);
	if (part > 0) d.RoundRect(MakeRect(bar.x0, bar.y0, Max(bar_h, Snap(Width(bar) * Min(part, 1.f))), bar_h), bar_h * 0.5f, kAccent);
	CutTop(body, c.Px(10));
	char line[192], eta[32];
	const double left = job.fps > 0 ? (double)(job.frames - job.frame) / job.fps : 0;
	EdDurationText(left, eta, sizeof(eta));
	const char* name = range >= 0 && range < (int)f.p.ranges.size() ? f.p.ranges[range].name : "";
	snprintf(line, sizeof(line), "%s   frame %lld / %lld   %d %%   %.1f fps   %s left", name, (long long)job.frame, (long long)job.frames, (int)(part * 100), job.fps, eta);
	Label(c, CutTop(body, d.LineHeight(eFontBody)), eFontBody, kText, line);
	char file[200];
	if (!f.ctx.render_next.empty()) snprintf(file, sizeof(file), "%s   \xB7   %d more range%s after this one", job.message, (int)f.ctx.render_next.size(), f.ctx.render_next.size() == 1 ? "" : "s");
	else snprintf(file, sizeof(file), "%s", job.message);
	Label(c, CutTop(body, d.LineHeight(eFontSmall) + c.Px(4)), eFontSmall, kTextDim, file);
}

}   // namespace render_detail

int64_t EdRenderFrames(const SEdProject& p, int range, const SEdRenderParams& r)
{
	if (range < 0 || range >= (int)p.ranges.size() || r.fps_num <= 0 || r.fps_den <= 0) return 0;
	CSpeedMap map;
	map.Build(p.speed.empty() ? 0 : &p.speed[0], (int)p.speed.size());
	const int64_t film = map.FilmOfDemo(p.ranges[range].t_out) - map.FilmOfDemo(p.ranges[range].t_in);
	if (film <= 0) return 0;
	// The frames that begin inside the film, as CFilm::Build counts them.
	const int64_t n = MulDivFloor(film, r.fps_num, 1000000LL * r.fps_den);
	return n > 0 && MulDivFloor(n, 1000000LL * r.fps_den, r.fps_num) >= film ? n : n + 1;
}

void EdRenderEstimate(const SEdRenderParams& r, int64_t frames, double& bytes, double& seconds)
{
	using namespace render_detail;
	const double fps = r.fps_den > 0 ? (double)r.fps_num / r.fps_den : 60, film = fps > 0 ? (double)frames / fps : 0;
	const double pixels = (double)r.width * r.height;
	if (r.output == eOutTga) bytes = pixels * 3 * (double)frames;
	else if (r.output == eOutPng) bytes = pixels * 1.6 * (double)frames;
	else if (r.rate_mode == eRateBitrate) bytes = r.bitrate_kbps * 125.0 * film;
	else bytes = pixels * fps * 0.11 * pow(2.0, (20 - r.qp) / 6.0) / 8 * film;     // about 0.11 bits per pixel at QP 20, half every 6 steps
	if (r.audio == eAudioAac) bytes += r.audio_kbps * 125.0 * film;
	if (r.audio == eAudioWav) bytes += r.audio_rate * 4.0 * film;
	const double ss = r.supersample > 1 ? 4 : 1;
	seconds = (double)frames * (kSecondsPerFrame + (r.subframes > 0 ? r.subframes : 1) * ss * pixels * kSecondsPerSubPixel);
}

void EdBytesText(double bytes, char* out, size_t cap)
{
	if (bytes >= 1e9) snprintf(out, cap, "%.1f GB", bytes / 1e9);
	else if (bytes >= 1e6) snprintf(out, cap, "%.0f MB", bytes / 1e6);
	else snprintf(out, cap, "%.0f KB", bytes / 1e3 < 1 ? 1 : bytes / 1e3);
}

void EdDurationText(double seconds, char* out, size_t cap)
{
	const long long s = (long long)(seconds + 0.5);
	if (s < 60) snprintf(out, cap, "%lld s", s);
	else if (s < 3600) snprintf(out, cap, "%lld min", (s + 30) / 60);
	else snprintf(out, cap, "%lld h %02lld min", s / 3600, (s % 3600) / 60);
}

void EdRenderDialog(SEdPanelIn& f, const SRect& screen, std::vector<SEdRenderCustom>& custom)
{
	using namespace render_detail;
	SEdPanelState& ps = f.ps;
	if (f.s.dialog != eDialogRender) { ps.range_menu_open = false; ps.cancel_confirm = false; ps.preset_overwrite = ps.preset_delete_ask = false; return; }
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	SEdJob job = {};
	f.m.Job(job);
	if (!job.running) ps.cancel_confirm = false;
	c.PushId("render");
	SEdInfo info = {};
	f.m.Info(info);
	char title[160];
	snprintf(title, sizeof(title), job.running ? "Rendering %s" : "Render %s", info.name);
	const int ranges = (int)f.p.ranges.size();
	int& range = ps.render_range;
	if (!ranges) range = -1;
	else if (range >= ranges) range = ranges - 1;
	else if (range < 0 && ranges == 1) range = 0;
	if (job.running)
	{
		const int shown = f.ctx.render_range;
		SEdRenderParams running;
		char running_preset[32];
		EdRenderParamsFor(f.p, shown, f.ctx, running, running_preset);
		Progress(f, screen, job, running.height > 0 ? (float)running.width / (float)running.height : 16.f / 9, shown, title);
		c.PopId();
		return;
	}
	// One row more while the frame rate is custom, and for each further line of preset chips (they wrap at 720).
	char presets[kEdMaxPresets][32];
	const int preset_count = PresetNames(f.ctx.presets_text, presets);
	const float row_ref = Max(c.Px(kFieldH), d.LineHeight(eFontSmall) + c.Px(8)) / c.Scale() + kRowGap;
	const float dialog_w = Min(c.Px(820), Width(screen) - c.Px(24));
	const int preset_lines = ranges && range < 0 ? 1 : PresetLines(c, dialog_w - c.Px(kEdDialogPad) * 2 - c.Px(kLabelW), presets, preset_count);
	// Two rows more than round 2 (the user's preset, the encoder, the memory), one for the shutter, and always the room of
	// the notice line: the dialog does not change its height when a film is done.
	SRect body = EdDialogFrame(c, screen, 820, (ps.fps_custom ? 692.f : 652.f) + row_ref * (preset_lines + 2), title);
	const float button_h = Max(c.Px(kButtonH), d.LineHeight(eFontSmall) + c.Px(10));
	SRect buttons = CutBottom(body, button_h);

	SRows rows(c, body);
	// Range: "All ranges", then the chosen one between arrows that step through every range; the name opens the list.
	{
		SRect row = rows.Next("Range");
		if (!ranges) Label(c, row, eFontSmall, kWarning, "No range yet: [ and ] at the playhead make one");
		else
		{
			if (g_ed_extras && ranges > 1 && SmallChip(c, row, "All ranges", range < 0, 999)) { range = -1; ps.range_menu_open = false; }
			const float arrow = Height(row);
			const bool step = ranges > 1;
			if (step && Button(c, MakeRect(row.x0, row.y0, arrow, arrow), "<")) range = range >= 0 ? (range + ranges - 1) % ranges : ranges - 1;
			if (step) row.x0 += arrow + c.Px(4);
			std::vector<std::string> labels(ranges);
			for (int i = 0; i < ranges; ++i)
			{
				char label[80], from[24], to[24];
				EdTimeText(f.p.ranges[i].t_in, 0, true, from, sizeof(from)); EdTimeText(f.p.ranges[i].t_out, 0, true, to, sizeof(to));
				snprintf(label, sizeof(label), "%s  %s-%s", f.p.ranges[i].name, from, to);
				labels[i] = label;
			}
			char all[48];
			snprintf(all, sizeof(all), "%d ranges, each with its preset", ranges);
			const float name_w = Min(c.Px(300), Width(row) - (step ? arrow + c.Px(4) : 0.f));
			const SRect name = MakeRect(row.x0, row.y0, name_w, Height(row));
			c.PushId("range list");
			if (Button(c, name, range >= 0 ? labels[range].c_str() : all)) ps.range_menu_open = !ps.range_menu_open;
			c.PopId();
			row.x0 += name_w + c.Px(4);
			if (step && Button(c, MakeRect(row.x0, row.y0, arrow, arrow), ">")) range = range >= 0 ? (range + 1) % ranges : 0;
			if (ps.range_menu_open)
			{
				std::vector<const char*> items(ranges);
				for (int i = 0; i < ranges; ++i) items[i] = labels[i].c_str();
				const int chosen = Menu(c, "ranges", name.x0, name.y1 + c.Px(2), &items[0], ranges, ps.range_menu_open);
				if (chosen >= 0) range = chosen;
			}
		}
	}
	// What follows shows the range as the row above left it.
	const bool editable = range >= 0;
	SEdRenderParams r;
	char preset[32];
	EdRenderParamsFor(f.p, range, f.ctx, r, preset);
	// Preset: the five built in and those of the user's file. A choice is the range's preset (or the project's).
	const bool all = ranges && !editable;
	{
		SRect row = rows.Next("Preset");
		// "All ranges": no chip is the choice of every range, so none is shown as chosen.
		if (all) Label(c, row, eFontSmall, kTextDim, "each range: its own preset");
		else
		{
			// The chips wrap onto further lines (the dialog grew by them): every preset can be chosen at 720.
			const float line_x0 = row.x0;
			for (int i = 0; i < preset_count; ++i)
			{
				if (row.x0 > line_x0 && row.x0 + SmallChipW(c, presets[i]) > row.x1) row = rows.Next("");
				if (SmallChip(c, row, presets[i], !strcmp(presets[i], preset), i) && strcmp(presets[i], preset))
				{
					SEdCmd cmd = EdCmd(CMD_KEY_FIELD, ranges ? eFieldRangePreset : eFieldProjectPreset, ranges ? range + 1 : 0);
					snprintf(cmd.text, sizeof(cmd.text), "%s", presets[i]);
					f.out.push_back(cmd);
				}
			}
			// Changed parameters hold for this range until the demo closes; a preset chip drops them.
			if (!strcmp(preset, "custom"))
			{
				if (row.x0 > line_x0 && row.x0 + Snap(d.TextWidth(eFontSmall, "custom, not saved")) > row.x1) row = rows.Next("");
				const SRect note = MakeRect(row.x0, row.y0, Width(row), Height(row));
				Label(c, note, eFontSmall, kWarning, "custom, not saved");
				if (c.PointerIn(note)) c.RequestTooltip("Changed for this range until the demo closes: Save preset keeps them for every demo");
			}
		}
	}
	// Save preset and Delete preset (H.8): the shown parameters as a preset of the user, valid for every demo.
	if (!all)
	{
		SRect row = rows.Next("Your presets");
		char reduced[32];
		EdNameReduce(ps.preset_name.c_str(), reduced, sizeof(reduced));
		bool user = false;
		{
			char names[kEdMaxPresets][32];
			const int n = f.ctx.presets_text.empty() ? 0 : EdPresetNames(f.ctx.presets_text.data(), f.ctx.presets_text.size(), names, kEdMaxPresets);
			for (int i = 0; i < n && !user; ++i) user = !strcmp(names[i], preset) && !EdPresetIsBuiltIn(preset);
			if (ps.preset_overwrite) { bool still = false; for (int i = 0; i < n && !still; ++i) still = !strcmp(names[i], reduced); ps.preset_overwrite = still; }
		}
		const float bh = Height(row);
		if (ps.preset_overwrite || (ps.preset_delete_ask && user))
		{
			// The file holds for every demo: replacing or deleting a preset asks first, as the cancel of a job does.
			char question[96];
			if (ps.preset_overwrite) snprintf(question, sizeof(question), "%s exists: overwrite it?", reduced);
			else snprintf(question, sizeof(question), "Delete %s? Every demo loses it", preset);
			const float keep_w = c.Px(100), do_w = c.Px(110);
			Label(c, MakeRect(row.x0, row.y0, Width(row) - keep_w - do_w - c.Px(16), bh), eFontSmall, kWarning, question);
			if (Button(c, MakeRect(row.x1 - do_w - keep_w - c.Px(6), row.y0, keep_w, bh), "Keep it")) ps.preset_overwrite = ps.preset_delete_ask = false;
			if (Button(c, MakeRect(row.x1 - do_w, row.y0, do_w, bh), ps.preset_overwrite ? "Overwrite" : "Delete", kError, kWhite))
			{
				SEdCmd cmd = EdCmd(ps.preset_overwrite ? CMD_PRESET_SAVE : CMD_PRESET_DELETE, range);
				snprintf(cmd.text, sizeof(cmd.text), "%s", ps.preset_overwrite ? reduced : preset);
				f.out.push_back(cmd);
				ps.preset_overwrite = ps.preset_delete_ask = false;
			}
		}
		else
		{
			ps.preset_delete_ask = false;
			const float save_w = c.Px(120), delete_w = c.Px(130), field_w = Max(Width(row) - save_w - delete_w - c.Px(12), c.Px(60));
			bool enter = false;
			for (int i = 0; i < c.Input().key_count; ++i) enter |= c.Input().keys[i] == eKeyEnter;
			std::string name = ps.preset_name;
			const Id field = c.MakeId("preset name");
			const bool typing = c.Focused(field);
			ps.fields.push_back(field);
			const bool committed = TextField(c, MakeRect(row.x0, row.y0, field_w, bh), "preset name", name, 31, "name of a new preset", true);
			ps.preset_name = name;
			EdNameReduce(name.c_str(), reduced, sizeof(reduced));
			const bool can_save = *reduced != 0;
			if ((Button(c, MakeRect(row.x0 + field_w + c.Px(6), row.y0, save_w, bh), "Save preset", kWidget, kText, can_save) || (enter && typing && committed)) && can_save)
			{
				char names[kEdMaxPresets][32];
				const int n = f.ctx.presets_text.empty() ? 0 : EdPresetNames(f.ctx.presets_text.data(), f.ctx.presets_text.size(), names, kEdMaxPresets);
				bool exists = false;
				for (int i = 0; i < n && !exists; ++i) exists = !strcmp(names[i], reduced);
				if (exists) ps.preset_overwrite = true;
				else
				{
					SEdCmd cmd = EdCmd(CMD_PRESET_SAVE, range);
					snprintf(cmd.text, sizeof(cmd.text), "%s", reduced);
					f.out.push_back(cmd);
				}
			}
			const SRect del = MakeRect(row.x1 - delete_w, row.y0, delete_w, bh);
			if (g_ed_extras && Button(c, del, "Delete preset", kWidget, kText, user)) ps.preset_delete_ask = true;
			if (g_ed_extras && c.PointerIn(del)) c.RequestTooltip(user ? "Deletes the chosen preset of yours from demos\\render_presets.ltx" : "Only a preset of yours can be deleted: choose one");
		}
	}
	// "All ranges": in place of parameters that may hold for no range, what each range renders with.
	if (all)
	{
		// At most as many lines as the parameters take, the last one "and n more" when they do not fit.
		const int most = 8, lines = ranges > most ? most - 1 : ranges;
		for (int i = 0; i < lines; ++i)
		{
			SEdRenderParams own;
			char own_name[32], line[160], fps[24];
			EdRenderParamsFor(f.p, i, f.ctx, own, own_name);
			if (own.fps_den == 1) snprintf(fps, sizeof(fps), "%d", own.fps_num);
			else snprintf(fps, sizeof(fps), "%.3f", own.fps_den > 0 ? (double)own.fps_num / own.fps_den : 0.0);
			snprintf(line, sizeof(line), "%s   %dx%d   %s fps   %s", own_name, own.width, own.height, fps, own.output == eOutTga ? "TGA" : own.output == eOutPng ? "PNG" : own.output == eOutFfmpeg ? "ffmpeg" : "MP4");
			const SRect row = rows.Next(f.p.ranges[i].name);
			Label(c, row, eFontSmall, kText, line);
		}
		if (ranges > lines)
		{
			char more[48];
			snprintf(more, sizeof(more), "and %d more", ranges - lines);
			Label(c, rows.Next(""), eFontSmall, kTextDim, more);
		}
	}
	bool changed = false;
	if (!all)
	{
		if (!editable) c.PushDisabled(ranges ? "Each range renders with its own preset: choose one range to change it" : "Make a range first: [ and ] at the playhead");
		// Size.
		{
			SRect row = rows.Next("Size");
			changed |= Number(f, row, 110, "width", "W", r.width, 4, 320, 7680);
			changed |= Number(f, row, 110, "height", "H", r.height, 2, 240, 4320);
			static const int sizes[5][2] = { { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 1080, 1920 } };
			static const char* const names[5] = { "720p", "1080p", "1440p", "2160p", "portrait" };
			for (int i = 0; i < 5; ++i)
				if (SmallChip(c, row, names[i], r.width == sizes[i][0] && r.height == sizes[i][1], 100 + i)) { r.width = sizes[i][0]; r.height = sizes[i][1]; changed = true; }
		}
		// Frame rate: the rates of I.1 and "custom", which shows numerator and denominator.
		{
			SRect row = rows.Next("Frame rate");
			static const int rates[9][2] = { { 24, 1 }, { 25, 1 }, { 30, 1 }, { 50, 1 }, { 60, 1 }, { 120, 1 }, { 24000, 1001 }, { 30000, 1001 }, { 60000, 1001 } };
			static const char* const names[10] = { "24", "25", "30", "50", "60", "120", "23.976", "29.97", "59.94", "custom" };
			int at = 9;
			for (int i = 0; i < 9; ++i) if (r.fps_num == rates[i][0] && r.fps_den == rates[i][1]) at = i;
			if (ps.fps_custom) at = 9;
			// The nine rates share a segmented control; "custom" is a chip of its own width, so it is never cut.
			const float custom_w = SmallChipW(c, names[9]);
			const float seg_w = Min(c.Px(560), Width(row) - custom_w - c.Px(10));
			int chosen = at;
			c.PushId("fps");
			if (Segmented(c, MakeRect(row.x0, row.y0, seg_w, Height(row)), names, 9, chosen, kAccent) && chosen != at && chosen < 9)
			{
				ps.fps_custom = false;
				at = chosen; r.fps_num = rates[at][0]; r.fps_den = rates[at][1]; changed = true;
			}
			c.PopId();
			row.x0 += seg_w + c.Px(10);
			if (SmallChip(c, row, names[9], at == 9, 200) && at != 9) { ps.fps_custom = true; at = 9; }
			if (at == 9)
			{
				SRect custom_row = rows.Next("Custom rate");
				changed |= Number(f, custom_row, 150, "fps_num", "num", r.fps_num, 10, 1, 240000);
				changed |= Number(f, custom_row, 150, "fps_den", "den", r.fps_den, 1, 1, 1001);
				char rate[48];
				snprintf(rate, sizeof(rate), "%.3f frames per second", r.fps_den > 0 ? (double)r.fps_num / r.fps_den : 0.0);
				Label(c, custom_row, eFontSmall, kTextDim, rate);
			}
		}
		// Output and container.
		{
			SRect row = rows.Next("Output");
			static const char* const outputs[eOutCount] = { "MP4", "ffmpeg", "TGA", "PNG" };
			if (g_ed_extras) changed |= Choice(c, row, 320, "output", outputs, eOutCount, r.output);
			else
			{
				static const char* const offered[2] = { "MP4", "pictures (TGA)" };
				int at = r.output == eOutMp4 ? 0 : 1;
				if (Choice(c, row, 320, "output", offered, 2, at)) 
				{
					// Pictures take their sound beside them, an mp4 inside.
					r.output = at ? eOutTga : eOutMp4; changed = true;
					if (r.audio != eAudioOff) r.audio = at ? eAudioWav : eAudioAac;
				}
			}
			if (r.output == eOutMp4 || r.output == eOutFfmpeg)
			{
				static const char* const containers[eContainerCount] = { "mp4", "fragmented" };
				changed |= Choice(c, row, 230, "container", containers, eContainerCount, r.container);
				if (c.PointerIn(MakeRect(row.x0 - c.Px(240), row.y0, c.Px(230), Height(row)))) c.RequestTooltip("fragmented: a job that is cut short leaves a file that plays");
			}
			else Label(c, row, eFontSmall, kTextDim, "a picture per frame and a WAV file");
		}
		{
			SRect row = rows.Next("Video");
			static const char* const codecs[eCodecCount] = { "H.264", "HEVC" };
			static const char* const encoders[eEncoderCount] = { "auto", "software", "hardware" };
			static const char* const profiles[eProfileCount] = { "main", "high" };
			changed |= Choice(c, row, 170, "codec", codecs, eCodecCount, r.codec);
			changed |= Choice(c, row, 250, "encoder", encoders, eEncoderCount, r.encoder);
			changed |= Choice(c, row, 130, "profile", profiles, eProfileCount, r.profile);
		}
		{
			SRect row = rows.Next("Rate");
			static const char* const modes[eRateCount] = { "quality", "bit rate" };
			changed |= Choice(c, row, 200, "rate", modes, eRateCount, r.rate_mode);
			if (r.rate_mode == eRateQuality) changed |= Number(f, row, 120, "qp", "QP", r.qp, 0.1f, 14, 40);
			else changed |= Number(f, row, 170, "kbps", "kbit/s", r.bitrate_kbps, 100, 500, 400000);
			changed |= Number(f, row, 150, "gop", "key ms", r.gop_ms, 10, 500, 10000);
		}
		{
			SRect row = rows.Next("Sound");
			static const char* const audio[eAudioCount] = { "off", "AAC", "WAV" };
			changed |= Choice(c, row, 210, "audio", audio, eAudioCount, r.audio);
			if (r.audio == eAudioAac)
			{
				static const int rates[4] = { 96, 128, 160, 192 };
				static const char* const names[4] = { "96", "128", "160", "192" };
				int at = 3;
				for (int i = 0; i < 4; ++i) if (r.audio_kbps == rates[i]) at = i;
				if (Choice(c, row, 230, "kbps", names, 4, at)) { r.audio_kbps = rates[at]; changed = true; }
			}
			if (r.audio != eAudioOff)
			{
				static const char* const hz[2] = { "48000", "44100" };
				int at = r.audio_rate == 44100 ? 1 : 0;
				if (Choice(c, row, 170, "hz", hz, 2, at)) { r.audio_rate = at ? 44100 : 48000; changed = true; }
			}
		}
		{
			SRect row = rows.Next("Motion blur");
			static const char* const subs[7] = { "0 (off)", "2", "4", "8", "16", "32", "64" };
			int at = 0;
			while (at < 6 && (1 << at) < r.subframes) ++at;
			const SRect blur = MakeRect(row.x0, row.y0, Min(c.Px(520), Width(row)), Height(row));
			if (Choice(c, row, 520, "subframes", subs, 7, at)) { r.subframes = 1 << at; changed = true; if (r.subframes >= 4) r.jitter = 1; }
			if (r.subframes <= 1 && c.PointerIn(blur)) c.RequestTooltip("0 (off): one picture per frame, no motion blur");
		}
		{
			// A row of their own: the dial needs the whole width of its row for "0 (off)".
			SRect row = rows.Next("Shutter");
			if (r.subframes <= 1) c.PushDisabled("The shutter and the jitter need motion blur: at least 2 sub-frames");
			changed |= Number(f, row, 170, "shutter", "degrees", r.shutter_deg, 1, 0, 360);
			changed |= Toggle(c, row, "jitter", r.jitter);
			if (r.subframes <= 1) c.PopDisabled();
		}
		{
			// More sub-frames for an output frame with much motion (I.1, I.4); it needs a blur to begin with.
			SRect row = rows.Next("Fast motion");
			static const char* const more[3] = { "off", "up to 32", "up to 64" };
			int at = r.fast_subframes >= 64 ? 2 : r.fast_subframes >= 32 ? 1 : 0;
			const SRect choice = MakeRect(row.x0, row.y0, c.Px(210), Height(row));
			if (r.subframes <= 1) c.PushDisabled("More for fast motion needs motion blur: at least 2 sub-frames");
			if (Choice(c, row, 210, "fast", more, 3, at)) { r.fast_subframes = at ? 16 << at : 0; changed = true; }
			if (r.subframes <= 1) c.PopDisabled();
			else if (c.PointerIn(choice)) c.RequestTooltip("More for fast motion: a picture in which the camera moves far gets up to this many sub-frames");
			static const char* const gamma[eGammaCount] = { "as recorded", "neutral", "as set now" };
			const float w = Snap(c.Draw().TextWidth(eFontSmall, "gamma") + c.Px(12));
			// A dialog that a large editor scale squeezes into the window has no room for three words here: a line of their own.
			if (Width(row) < c.Px(340) + c.Px(10) + w) row = rows.Next("");
			Label(c, MakeRect(row.x0 + c.Px(10), row.y0, w, Height(row)), eFontSmall, kTextDim, "gamma");
			row.x0 += c.Px(10) + w;
			const SRect films = MakeRect(row.x0, row.y0, Min(c.Px(340), Width(row)), Height(row));
			changed |= Choice(c, row, 340, "gamma", gamma, eGammaCount, r.gamma);
			if (c.PointerIn(films)) c.RequestTooltip("The film's gamma. as set now: rs_c_gamma, rs_c_brightness and rs_c_contrast as they are now");
		}
		{
			SRect row = rows.Next("Also");
			int cut = r.loads == eLoadsCut;
			if (Toggle(c, row, "cut the loads", cut)) { r.loads = cut ? eLoadsCut : eLoadsKeep; changed = true; }
			changed |= Toggle(c, row, "music", r.music);
			changed |= Toggle(c, row, "TAS mark", r.mark_tas);
			if (g_ed_extras)
			{
				static const char* const ss[2] = { "1x", "2x" };
				int at = r.supersample > 1 ? 1 : 0;
				if (Choice(c, row, 130, "ss", ss, 2, at)) { r.supersample = at + 1; changed = true; }
				if (c.PointerIn(MakeRect(row.x0 - c.Px(140), row.y0, c.Px(130), Height(row)))) c.RequestTooltip("Supersampling per axis");
			}
		}
		if (!editable) c.PopDisabled();
	}
	// A change holds for this range until the demo closes.
	if (changed && editable)
	{
		const char* name = f.p.ranges[range].name;
		size_t at = 0;
		while (at < custom.size() && strncmp(custom[at].range, name, sizeof(custom[at].range))) ++at;
		if (at == custom.size()) { custom.push_back(SEdRenderCustom()); snprintf(custom[at].range, sizeof(custom[at].range), "%s", name); }
		custom[at].r = r;
	}

	// What the model says of the encoder and the memory (H.10.8). custom is ctx.render_custom: the lines read this frame's
	// change, which the shell asks the model about after the panels; until then the line says "asking".
	char memory_note[200];
	const bool blocked = CheckLines(f, rows, range, ps.checks, memory_note, sizeof(memory_note));
	// What it will be, and whether it can start: of one range, or the sum of all with their own parameters.
	rows.y += c.Px(4);
	const char* why = "";
	bool valid = true;
	int64_t frames = 0;
	double bytes = 0, seconds = 0, film = 0;
	for (int i = 0; i < ranges; ++i)
	{
		if (editable && i != range) continue;
		SEdRenderParams own;
		char own_name[32];
		if (editable && i == range) own = r; else EdRenderParamsFor(f.p, i, f.ctx, own, own_name);
		const char* own_why = "";
		if (!EdRenderParamsValid(own, &own_why) && valid) { valid = false; why = own_why; }
		const int64_t n = EdRenderFrames(f.p, i, own);
		double b = 0, sec = 0;
		EdRenderEstimate(own, n, b, sec);
		// The model knows the speed of this PC (H.10.8): its time replaces the rough one. The size stays the dialog's,
		// which follows every parameter (rate mode, quality, sound) at once.
		const SEdRenderCheck* answer = EdRenderCheckFor(ps.checks, f.p, i, own);
		if (answer && answer->encoder != 0 && answer->est_seconds > 0) sec = answer->est_seconds;
		frames += n; bytes += b; seconds += sec;
		if (own.fps_num > 0) film += (double)n * own.fps_den / own.fps_num;
	}
	char sum[192], size_text[32], time_text[32], film_text[32];
	EdBytesText(bytes, size_text, sizeof(size_text));
	EdDurationText(seconds, time_text, sizeof(time_text));
	EdTimeText((int64_t)(film * 1e6), 2, true, film_text, sizeof(film_text));
	snprintf(sum, sizeof(sum), "%lld frames   %s of film   about %s   about %s to render", (long long)frames, film_text, size_text, time_text);
	const SRect summary = MakeRect(rows.x0, rows.y, rows.x1 - rows.x0, d.LineHeight(eFontBody) + c.Px(12));
	d.RoundRect(summary, c.Px(kRadiusField), 0x0AFFFFFF);
	Label(c, Inset(summary, c.Px(10)), eFontBody, kText, sum);
	rows.y = summary.y1 + c.Px(8);
	// A problem of the parameters, the reason of a memory refusal, a refusal of the last start, or the file just
	// written. The probe and the memory check have their own lines above (RenderCheck).
	const char* notice = 0;
	Color notice_colour = kError;
	char refused[200];
	if (!valid) { snprintf(refused, sizeof(refused), "Cannot render: %s", why); notice = refused; }
	else if (memory_note[0]) notice = memory_note;
	else if (job.message[0] && job.frames == 0) { snprintf(refused, sizeof(refused), "Refused: %s", job.message); notice = refused; }
	else if (job.message[0] && job.frame >= job.frames) { snprintf(refused, sizeof(refused), "Written: %s", job.message); notice = refused; notice_colour = 0xFF5CE08A; }
	if (notice)
	{
		const SRect box = MakeRect(rows.x0, rows.y, rows.x1 - rows.x0, d.LineHeight(eFontSmall) + c.Px(12));
		d.RoundRect(box, c.Px(kRadiusField), WithAlpha(notice_colour, 0.14f));
		d.Icon(notice_colour == kError ? eIconWarning : eIconCheck, box.x0 + c.Px(16), Snap((box.y0 + box.y1) * 0.5f), c.Px(kIconSmallPx), notice_colour);
		Label(c, MakeRect(box.x0 + c.Px(32), box.y0, Width(box) - c.Px(40), Height(box)), eFontSmall, Mix(notice_colour, kWhite, 0.4f), notice);
	}
	// Start is refused while the memory check says no or the chosen encoder is not available (H.10.8): another output
	// (pictures) is checked anew and may start.
	const bool can = valid && ranges > 0 && !blocked;
	if (Button(c, MakeRect(buttons.x1 - c.Px(110), buttons.y0, c.Px(110), button_h), "Close")) f.out.push_back(EdCmd(CMD_RENDER_DIALOG));
	const SRect start = MakeRect(buttons.x1 - c.Px(250), buttons.y0, c.Px(130), button_h);
	if (Button(c, start, editable ? "Render" : "Render all", kAccent, kOnAccent, can)) f.out.push_back(EdCmd(CMD_RENDER_START, range));
	if (blocked && c.PointerIn(start)) c.RequestTooltip("The encoder or the memory says no: see the lines above. Pictures need no encoder");
	// Frame (extra K.5): the picture at the playhead with these parameters, as one image.
	const SRect frame = MakeRect(buttons.x1 - c.Px(360), buttons.y0, c.Px(100), button_h);
	if (g_ed_extras && Button(c, frame, "Frame", kWidget, kText, !all && valid)) f.out.push_back(EdCmd(CMD_RENDER_FRAME, range, f.s.play.t_us));
	if (g_ed_extras && c.PointerIn(frame)) c.RequestTooltip("Writes the picture at the playhead with these parameters into demos\\renders\\ as one PNG (or TGA)");
	Label(c, MakeRect(buttons.x0, buttons.y0, Width(buttons) - c.Px(370), button_h), eFontSmall, kTextDim, "Into demos\\renders\\");
	c.PopId();
}


bool EdRenderCheckSame(const SEdRenderParams& a, const SEdRenderParams& b)
{
	return a.width == b.width && a.height == b.height && a.fps_num == b.fps_num && a.fps_den == b.fps_den && a.codec == b.codec && a.encoder == b.encoder &&
	       a.output == b.output && a.subframes == b.subframes && a.supersample == b.supersample;
}

namespace render_detail {

bool SameRange(const SEdRenderChecked& k, const SEdProject& p, int range)
{
	if (k.range != range) return false;
	if (range < 0) return true;
	return range < (int)p.ranges.size() && k.t_in == p.ranges[range].t_in && k.t_out == p.ranges[range].t_out;
}

}   // namespace render_detail

const SEdRenderCheck* EdRenderCheckFor(const std::vector<SEdRenderChecked>& checks, const SEdProject& p, int range, const SEdRenderParams& r)
{
	for (size_t i = 0; i < checks.size(); ++i)
		if (render_detail::SameRange(checks[i], p, range) && EdRenderCheckSame(checks[i].r, r)) return &checks[i].answer;
	return 0;
}

void EdRenderCheckUpdate(IEdModel& m, const SEdProject& p, const SEdRunCtx& ctx, int range, bool opened, std::vector<SEdRenderChecked>& checks)
{
	if (opened) checks.clear();
	std::vector<int> shown;
	render_detail::ShownRanges(p, range, shown);
	for (size_t i = 0; i < shown.size(); ++i)
	{
		SEdRenderParams r;
		char preset[32];
		EdRenderParamsFor(p, shown[i], ctx, r, preset);
		size_t at = 0;
		while (at < checks.size() && !render_detail::SameRange(checks[at], p, shown[i])) ++at;
		// Pending until both lines have their answer: a model may answer the encoder before the memory.
		if (at < checks.size() && EdRenderCheckSame(checks[at].r, r) && checks[at].answer.encoder != 0 && checks[at].answer.memory != 0) continue;
		if (at == checks.size()) checks.push_back(SEdRenderChecked());
		SEdRenderChecked& k = checks[at];
		k.range = shown[i];
		k.t_in = shown[i] >= 0 ? p.ranges[shown[i]].t_in : 0;
		k.t_out = shown[i] >= 0 ? p.ranges[shown[i]].t_out : 0;
		k.r = r;
		memset(&k.answer, 0, sizeof(k.answer));
		m.RenderCheck(p, shown[i], r, k.answer);
		k.answer.encoder_name[sizeof(k.answer.encoder_name) - 1] = 0;  // the model's texts end inside their arrays
		k.answer.message[sizeof(k.answer.message) - 1] = 0;
	}
	// Answers of ranges that are gone or moved go: at most one per range of the project and one without a range.
	for (size_t i = checks.size(); i-- > 0;)
		if (!render_detail::SameRange(checks[i], p, checks[i].range)) checks.erase(checks.begin() + i);
}

}}
