// Preview tool of the TAS editor's interface (not part of any vcxproj): renders a named page of
// the front end with the software renderer of tas_ui_soft.h and writes it as a PNG file, so that
// the interface can be judged by eye without starting the game.
//
// Build (main and every page):
//   build_test.bat tas_ui_preview preview_pages\*.cpp      (writes intermediate\tas_tests_bin\tas_ui_preview.exe)
// Run from anywhere inside the repository:
//   tas_ui_preview.exe <page> [width height [x y w h zoom]]
// The picture goes to intermediate/tas_ui_preview/<page>_<height>.png; the default size is 1920 by
// 1080. With a rectangle and a zoom factor, that part of the picture is also written, enlarged
// without filtering, to <page>_<height>_crop_<x>_<y>.png: single pixels become visible.
//
// This file is the tool's main, its registry of pages and the one translation unit that compiles
// the front end's .inl files. Pages are files preview_pages/<name>.cpp (see tas_ui_preview.h).
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "ui/TasUiDraw.inl"
#include "ui/TasUiAtlas.inl"
#include "ui/TasUiGdiFont.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "../TASScriptGrammar.h"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdTimelineMath.inl"
#include "core/TasEdElements.inl"
#include "ui/TasEdLayout.inl"
#include "ui/TasEdTopBar.inl"
#include "ui/TasEdOutline.inl"
#include "ui/TasEdMenu.inl"
#include "core/TasEdProjectile.inl"
#include "ui/TasEdTimeline.inl"
#include "ui/TasEdInspector.inl"
#include "ui/TasEdPalette.inl"
#include "core/TasEdGeometry.inl"
#include "core/TasEdCamera.inl"
#include "ui/TasEdWorldDraw.inl"
#include "ui/TasEdWorldLayer.inl"
#include "ui/TasEdGizmo.inl"
#include "core/TasEdKeys.inl"
#include "core/TasEdStats.inl"
#include "ui/TasEdStatsPanel.inl"
#include "ui/TasEdShell.inl"

#include "tas_ui_soft.h"
#include "tas_ui_preview.h"

using namespace tased::ui;
using namespace tas_preview;

// ---------------------------------------------------------------------------------------------
// The registry
// ---------------------------------------------------------------------------------------------
struct SPage { const char* name; PPageFunction draw; };

static std::vector<SPage>& Pages()
{
	static std::vector<SPage> pages;          // built before main, by the pages' static initialisers
	return pages;
}

bool tas_preview::RegisterPage(const char* name, PPageFunction draw)
{
	SPage page = { name, draw };
	std::vector<SPage>& pages = Pages();
	size_t at = 0;
	while (at < pages.size() && strcmp(pages[at].name, name) < 0) ++at;      // sorted by name
	pages.insert(pages.begin() + at, page);
	return true;
}

// ---------------------------------------------------------------------------------------------
// The tool
// ---------------------------------------------------------------------------------------------
// intermediate/tas_ui_preview/ of the repository that the working directory is in, created when it
// is missing. Empty when there is no repository around the working directory or the folder cannot
// be created.
static std::string OutputFolder()
{
	std::string up;
	for (int level = 0; level < 8; ++level, up += "..\\")
	{
		DWORD attributes = GetFileAttributesA((up + "xr_3da").c_str());
		if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
		std::string folder = up + "intermediate";
		if (!CreateDirectoryA(folder.c_str(), NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return "";
		folder += "\\tas_ui_preview";
		if (!CreateDirectoryA(folder.c_str(), NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return "";
		return folder + "\\";
	}
	return "";
}

int main(int argc, char** argv)
{
	const std::vector<SPage>& pages = Pages();
	const SPage* page = 0;
	for (size_t i = 0; argc >= 2 && i < pages.size(); ++i) if (!strcmp(argv[1], pages[i].name)) page = &pages[i];
	if (!page || (argc != 2 && argc != 4 && argc != 9))
	{
		printf("usage: tas_ui_preview <page> [width height [x y w h zoom]]\npages:");
		for (size_t i = 0; i < pages.size(); ++i) printf(" %s", pages[i].name);
		printf("\n");
		return 2;
	}
	SCanvas canvas;
	canvas.width = argc >= 4 ? atoi(argv[2]) : 1920;
	canvas.height = argc >= 4 ? atoi(argv[3]) : 1080;
	if (canvas.width < 320 || canvas.height < 200 || canvas.width > 8192 || canvas.height > 8192) { printf("error: bad size\n"); return 2; }
	canvas.scale = DrawScale((float)canvas.height, 1);
	canvas.background = kBackdropNone;
	const int named_height = canvas.height;
	const std::string folder = OutputFolder();
	if (folder.empty()) { printf("error: cannot find or create intermediate\\tas_ui_preview: run the tool inside the repository\n"); return 1; }

	IGlyphSource* glyphs = CreateGdiGlyphSource(L"Segoe UI Semibold", L"Tahoma");
	SAtlas atlas;
	DWORD started = GetTickCount();
	if (!glyphs || !BuildAtlas(canvas.scale, *glyphs, atlas)) { printf("error: no atlas\n"); return 1; }
	printf("atlas %d by %d at scale %.3f, icons %g px, built in %lu ms\n", atlas.width, atlas.height, atlas.scale, atlas.icon_size, (unsigned long)(GetTickCount() - started));
	for (int f = 0; f < eFontCount; ++f)
		printf("  font %d: %g px, ascent %g, descent %g, line %g\n", f, atlas.font[f].size, atlas.font[f].ascent, atlas.font[f].descent, atlas.font[f].line_height);
	DestroyGlyphSource(glyphs);

	canvas.atlas = &atlas;
	canvas.list.SetAtlas(&atlas);
	page->draw(canvas);
	if (canvas.pixels.empty())
	{
		SoftRender(canvas.list, atlas, canvas.width, canvas.height, canvas.background, canvas.pixels);
		printf("%s: %u vertices, %u indices, %u commands\n", page->name, (unsigned)canvas.list.Vertices().size(), (unsigned)canvas.list.Indices().size(), (unsigned)canvas.list.Commands().size());
	}

	char name[128];
	sprintf(name, "%s_%d.png", page->name, named_height);
	std::string path = folder + name;
	if (!WritePng(path.c_str(), canvas.width, canvas.height, &canvas.pixels[0])) { printf("error: cannot write %s\n", path.c_str()); return 1; }
	printf("wrote %s (%d by %d)\n", path.c_str(), canvas.width, canvas.height);

	if (argc == 9)
	{
		int x = atoi(argv[4]), y = atoi(argv[5]), w = atoi(argv[6]), h = atoi(argv[7]), zoom = atoi(argv[8]);
		if (x < 0 || y < 0 || w < 1 || h < 1 || zoom < 1 || zoom > 32 || x + w > canvas.width || y + h > canvas.height) { printf("error: bad crop\n"); return 2; }
		std::vector<unsigned> crop((size_t)w * zoom * h * zoom);
		for (int cy = 0; cy < h * zoom; ++cy)
			for (int cx = 0; cx < w * zoom; ++cx)
				crop[(size_t)cy * w * zoom + cx] = canvas.pixels[(size_t)(y + cy / zoom) * canvas.width + x + cx / zoom];
		sprintf(name, "%s_%d_crop_%d_%d.png", page->name, named_height, x, y);
		path = folder + name;
		if (!WritePng(path.c_str(), w * zoom, h * zoom, &crop[0])) { printf("error: cannot write %s\n", path.c_str()); return 1; }
		printf("wrote %s (%d by %d)\n", path.c_str(), w * zoom, h * zoom);
	}
	return 0;
}
