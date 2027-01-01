/* A small plug-in of the demo editor (srm_demo/SRMEditorPlugin.h) for the tests: it asks for every function of the host
   once and writes what happened to plugin_sample.log beside itself. C and C++ alike: build.bat makes the DLL from it, the
   shell test and the preview tool include it.

   It also does what a careless plug-in does, to show that the host copes: it changes the precision of the x87 unit and
   leaves a clip open. A demo whose path holds "refuse" it does not take. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#ifdef __cplusplus
#include "srm_demo/SRMEditorPlugin.h"
extern "C" {
#else
#include "../../srm_demo/SRMEditorPlugin.h"
#endif

#define SAMPLE_ROWS 40
#define SAMPLE_LINES 200

typedef struct SSample {
	const SrmPluginHost* host;
	HANDLE stop, worker;
	volatile LONG ticks;			/* of the worker */
	int tab, selected, show_line, frames, toasts;
	char field[64];
	char text[SAMPLE_LINES * 48];
	uint32_t bytes;
} SSample;

static SSample g_sample;

static void sample_log(const char* line)
{
	wchar_t path[MAX_PATH * 2];
	HMODULE self = NULL;
	wchar_t* slash;
	FILE* f = NULL;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void*)&g_sample, &self);
	if (!GetModuleFileNameW(self, path, MAX_PATH * 2)) return;
	slash = wcsrchr(path, L'\\');
	if (!slash) return;
	wcscpy_s(slash + 1, (size_t)(path + MAX_PATH * 2 - slash - 1), L"plugin_sample.log");
	if (_wfopen_s(&f, path, L"ab") || !f) return;
	fprintf(f, "%s\r\n", line);
	fclose(f);
}

/* A thread as a real plug-in has one: close() ends it. */
static DWORD WINAPI sample_work(void* p)
{
	SSample* s = (SSample*)p;
	while (WaitForSingleObject(s->stop, 20) == WAIT_TIMEOUT) InterlockedIncrement(&s->ticks);
	return 0;
}

static void* SRM_PLUGIN_CALL sample_open(const SrmPluginHost* host, const SrmPluginDemo* demo)
{
	SSample* s = &g_sample;
	char line[1024], path[768];
	int i;
	if (!WideCharToMultiByte(CP_ACP, 0, demo->path, -1, path, sizeof(path), NULL, NULL)) strcpy_s(path, sizeof(path), "?");
	sprintf_s(line, sizeof(line), "open length_ms=%d take=%02x%02x%02x%02x path=%s", (int)(demo->length_us / 1000), demo->take_id[0], demo->take_id[1],
		demo->take_id[2], demo->take_id[3], path);
	sample_log(line);
	sprintf_s(line, sizeof(line), "folders game=%d policy=%d", demo->game_folder[0] != 0, demo->policy_folder[0] != 0);
	sample_log(line);
	/* the variable that names the demo to a started game: no part of that process may still have it */
	SetLastError(0);
	i = GetEnvironmentVariableW(L"SRM_DEMO_PATH", NULL, 0) != 0 || GetLastError() != ERROR_ENVVAR_NOT_FOUND;
	sprintf_s(line, sizeof(line), "SRM_DEMO_PATH set=%d", i);
	sample_log(line);
	if (wcsstr(demo->path, L"refuse")) {
		host->log(host->ctx, "the sample does not take this demo");
		return NULL;
	}
	memset(s, 0, sizeof(*s));
	s->host = host;
	s->selected = -1;
	s->show_line = -1;
	for (i = 0; i < SAMPLE_LINES; ++i)
		s->bytes += (uint32_t)sprintf_s(s->text + s->bytes, sizeof(s->text) - s->bytes, "setting_%03d %d\r\n", i + 1, i * 37 % 100);
	s->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
	s->worker = CreateThread(NULL, 0, sample_work, s, 0, NULL);
	host->log(host->ctx, "the sample is open");
	return s;
}

static SrmPluginRect sample_box(float x, float y, float w, float h)
{
	SrmPluginRect r;
	r.x0 = x; r.y0 = y; r.x1 = x + w; r.y1 = y + h;
	return r;
}

static void sample_rows(SSample* s, const SrmPluginHost* h, const SrmPluginFrame* f, SrmPluginRect body)
{
	static const uint32_t colour[4] = { SRM_PLUGIN_ERROR, SRM_PLUGIN_WARNING, SRM_PLUGIN_GOOD, SRM_PLUGIN_TEXT_DIM };
	const float row_h = (float)(int)(28 * f->scale + 0.5f), dot = 5 * f->scale;
	float scroll = 0, right = body.x1 - 12 * f->scale;
	char line[96];
	int i;
	if (h->begin_scroll(h->ctx, "rows", &body, row_h * SAMPLE_ROWS, &scroll))
		for (i = 0; i < SAMPLE_ROWS; ++i) {
			const int64_t at = (int64_t)i * 1000000;
			const float y = body.y0 + row_h * (float)i - scroll, tick = 64 * f->scale;
			const SrmPluginRect row = sample_box(body.x0, y, right - body.x0, row_h);
			SrmPluginRect part;
			int answer;
			if (row.y1 < body.y0 || row.y0 > body.y1) continue;
			answer = h->row(h->ctx, "row", i, &row, i == s->selected);
			if (answer & SRM_PLUGIN_ROW_CLICK) {
				s->selected = i;
				h->seek(h->ctx, at);
				sprintf_s(line, sizeof(line), "row %d, seek_ms=%d", i, (int)(at / 1000));
				sample_log(line);
			}
			if (answer & SRM_PLUGIN_ROW_HOVER) h->tooltip(h->ctx, "Go there");
			part = sample_box(body.x0 + 8 * f->scale, y + row_h * 0.5f - dot, dot * 2, dot * 2);
			h->round_rect(h->ctx, &part, dot, colour[i % 4]);
			sprintf_s(line, sizeof(line), i % 5 ? "Row %d" : "Row %d with a text that is far too long for the panel at its usual width, so it is cut", i + 1);
			part = sample_box(body.x0 + 28 * f->scale, y, row.x1 - body.x0 - 36 * f->scale - tick, row_h);
			h->text(h->ctx, SRM_PLUGIN_FONT_BODY, &part, SRM_PLUGIN_LEFT, SRM_PLUGIN_TEXT, line);
			sprintf_s(line, sizeof(line), "%d:%02d", i / 60, i % 60);
			part = sample_box(row.x1 - tick - 8 * f->scale, y, tick, row_h);
			h->text(h->ctx, SRM_PLUGIN_FONT_SMALL, &part, SRM_PLUGIN_RIGHT, SRM_PLUGIN_TEXT_DIM, line);
		}
	h->end_scroll(h->ctx);
}

static void sample_widgets(SSample* s, const SrmPluginHost* h, const SrmPluginFrame* f, SrmPluginRect body)
{
	const float k = f->scale, w = body.x1 - body.x0, line_h = h->line_height(h->ctx, SRM_PLUGIN_FONT_BODY) + 8 * k;
	float y = body.y0, x;
	char line[128];
	SrmPluginRect r = sample_box(body.x0, y, w, 30 * k);
	if (h->text_field(h->ctx, "find", &r, s->field, sizeof(s->field), "Type here")) {
		sprintf_s(line, sizeof(line), "field %s", s->field);
		sample_log(line);
	}
	y = r.y1 + 12 * k;
	r = sample_box(body.x0, y, 110 * k, 32 * k);
	if (h->button(h->ctx, "copy", &r, "Copy", 1)) {
		h->copy(h->ctx, "copied by the sample\nin two lines");
		sample_log("button copy");
	}
	r = sample_box(r.x1 + 8 * k, y, 110 * k, 32 * k);
	if (h->button(h->ctx, "toast", &r, "Message", 1)) {
		h->toast(h->ctx, "A message of the sample", s->toasts++ & 1);
		sample_log("button toast");
	}
	r = sample_box(r.x1 + 8 * k, y, 110 * k, 32 * k);
	h->button(h->ctx, "off", &r, "Disabled", 0);
	y = r.y1 + 14 * k;
	h->line(h->ctx, body.x0, y, body.x1, y, 1, SRM_PLUGIN_TEXT_DIM);
	y += 12 * k;
	r = sample_box(body.x0, y, w, 6 * k);
	h->round_rect(h->ctx, &r, 3 * k, SRM_PLUGIN_FILL);
	r.x1 = body.x0 + (f->length_us > 0 ? w * (float)(int)(f->file_us / 1000) / (float)(int)(f->length_us / 1000 + 1) : 0);
	h->rect(h->ctx, &r, SRM_PLUGIN_ACCENT);
	y = r.y1 + 12 * k;
	sprintf_s(line, sizeof(line), "%d of %d ms", (int)(f->file_us / 1000), (int)(f->length_us / 1000));
	x = h->text_width(h->ctx, SRM_PLUGIN_FONT_BODY, line);
	r = sample_box(body.x0, y, x + 1, line_h);
	h->text(h->ctx, SRM_PLUGIN_FONT_BODY, &r, SRM_PLUGIN_LEFT, SRM_PLUGIN_TEXT, line);
	r = sample_box(body.x0 + x + 12 * k, y, body.x1 - body.x0 - x - 12 * k, line_h);
	h->text(h->ctx, SRM_PLUGIN_FONT_SMALL, &r, SRM_PLUGIN_LEFT, SRM_PLUGIN_ACCENT_TEXT, "beside it, by text_width");
	y = r.y1 + 8 * k;
	r = sample_box(body.x0, y, w * 0.5f, 40 * k);
	h->push_clip(h->ctx, &r);			/* never popped: the host closes it */
	r.x1 = body.x1;
	h->rect(h->ctx, &r, SRM_PLUGIN_FILL);
}

static void SRM_PLUGIN_CALL sample_frame(void* self, const SrmPluginHost* h, const SrmPluginFrame* f)
{
	static const char* const labels[3] = { "Rows", "Text", "Widgets" };
	SSample* s = (SSample*)self;
	const float k = f->scale;
	SrmPluginRect r = f->panel;
	_control87(_PC_53, _MCW_PC);
	if (!s->frames++) sample_log("frame");
	r.y1 = r.y0 + 24 * k;
	h->tabs(h->ctx, "pages", &r, labels, 3, &s->tab);
	r.y0 = r.y1 + 12 * k;
	r.y1 = f->panel.y1;
	if (s->tab == 0) sample_rows(s, h, f, r);
	else if (s->tab == 1) {
		SrmPluginRect button = sample_box(r.x0, r.y0, 130 * k, 32 * k);
		if (h->button(h->ctx, "line", &button, "Show line 120", 1)) s->show_line = 119;
		r.y0 = button.y1 + 10 * k;
		h->text_area(h->ctx, "text", &r, s->text, s->bytes, 1, s->show_line);
		s->show_line = -1;
	}
	else sample_widgets(s, h, f, r);
}

static void SRM_PLUGIN_CALL sample_pause(void* self, int on)
{
	(void)self;
	sample_log(on ? "pause" : "goes on");
}

static void SRM_PLUGIN_CALL sample_close(void* self)
{
	SSample* s = (SSample*)self;
	char line[64];
	SetEvent(s->stop);
	WaitForSingleObject(s->worker, INFINITE);
	CloseHandle(s->worker);
	CloseHandle(s->stop);
	sprintf_s(line, sizeof(line), "close frames=%d worked=%d", s->frames, s->ticks != 0);
	sample_log(line);
}

static const SrmPluginPanel g_sample_panel = { sizeof(SrmPluginPanel), SRM_PLUGIN_VERSION, "Sample", sample_open, sample_frame, sample_pause, sample_close };

const SrmPluginPanel* SRM_PLUGIN_CALL srm_editor_plugin(uint32_t host_version)
{
	return host_version == SRM_PLUGIN_VERSION ? &g_sample_panel : NULL;
}

#ifdef __cplusplus
}
#endif
