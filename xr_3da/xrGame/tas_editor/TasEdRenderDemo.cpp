#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
// The preview pages use the C library's plain string functions; the engine's build warns about them.
#pragma warning(disable: 4996)
#include "TasEdRender.h"

// The demo of "tas_editor_ui demo <page>" (development code behind a console command): a page of the
// front end's preview tool (xr_3da/tests/preview_pages) drawn by the game's renderers over whatever is
// on screen, so that the game's pictures can be compared with the preview tool's.
//
// The page files are compiled here as they are. They draw through the software renderer of
// tests/tas_ui_soft.h; its five drawing functions are replaced below, for the page files only, by
// functions that keep a copy of every list in the order the page draws them: 2D lists, the
// background colour of a picture, and the parts of world lists with the matrix they are seen through.
// The game then draws the copies every frame: the 2D lists with Render2D, the world parts with
// Render3DPart without the depth test (the stand-in level of the session pages is not the game's
// scene, so the scene's depth means nothing to it; the stand-in level is drawn first and is opaque,
// which leaves only its walls' occlusion of the path different from the preview).
//
// The pages run at the size of the back buffer and the scale of the atlas (height / 1080 times
// tas_editor_ui_scale); when the atlas is rebuilt the page is run again. The shell's driver of the
// session pages gets that scale too, and the last frame's draw log of its shell is kept, from which
// the layout line for the tests is written.

#include "../../tests/tas_fake_model.h"
#include "../../tests/tas_shell_driver.h"
#include "../../tests/tas_ui_preview.h"
#include "../../tests/tas_ui_soft.h"

extern float g_tas_editor_ui_scale;
void TasEdRenderRegisterDev();

namespace
{
	using namespace tased;
	using namespace tased::ui;

	const char* const c_log_prefix = "[tas_editor]";

	// One thing the page drew: a 2D list, or a part of a world list seen through view_proj.
	struct SStep
	{
		bool			world;
		CDrawList		list;
		CWorldDrawList	world_list;
		bool			see_through_part;
		SMat4			view_proj;
	};

	struct SDemo
	{
		bool					active;
		std::string				page;
		std::vector<SStep*>		steps;              // the lists hold a pointer to the live atlas, which is rebuilt in place
		float					built_scale;
		u32						built_w, built_h;
		// The driver of a session page: its shell's last draw log and panel rectangles.
		bool					has_log;
		SDrawLog				log;
		SPanelRects				rects;
		float					driver_scale;
	};

	SDemo& demo()
	{
		static SDemo d;
		static bool first = true;
		if (first)
		{
			first			= false;
			d.active		= false;
			d.built_scale	= 0;
			d.built_w		= d.built_h = 0;
			d.has_log		= false;
			d.driver_scale	= 1;
		}
		return d;
	}

	const SAtlas*	g_capture_atlas		= NULL;     // the atlas the page is run with
	bool			g_capturing			= false;

	void clear_steps()
	{
		SDemo& d = demo();
		for (size_t i = 0; i < d.steps.size(); ++i)
			xr_delete(d.steps[i]);
		d.steps.clear();
	}

	SStep* new_step(bool world)
	{
		SStep* s			= xr_new<SStep>();
		s->world			= world;
		s->see_through_part	= false;
		demo().steps.push_back(s);
		return s;
	}

	void capture_background(unsigned color)
	{
		if (!g_capturing || !g_capture_atlas)
			return;
		SStep* s			= new_step(false);
		s->list.SetAtlas	(g_capture_atlas);
		s->list.Rect		(MakeRect(0, 0, float(Device.dwWidth), float(Device.dwHeight)), color);
	}

	// The replacements of tas_ui_soft.h's drawing functions for the page files.
	void DemoSoftDraw(const CDrawList& list, const SAtlas&, int, int, std::vector<unsigned>&)
	{
		if (!g_capturing)	return;
		new_step(false)->list = list;
	}

	void DemoSoftRender(const CDrawList& list, const SAtlas&, int, int, unsigned background, std::vector<unsigned>& out_pixels)
	{
		if (!g_capturing)	return;
		capture_background	(background);
		new_step(false)->list = list;
		out_pixels.assign	(1, background);         // the page sees a picture, as after SoftRender
	}

	void DemoSoftWorldBegin(SSoftWorld& pic, int width, int height, unsigned background)
	{
		pic.width = width; pic.height = height;
		capture_background	(background);
	}

	void DemoSoftWorldPass(SSoftWorld&, const CWorldDrawList& list, bool see_through, const SMat4& view_proj, bool)
	{
		if (!g_capturing)	return;
		SStep* s			= new_step(true);
		s->world_list		= list;
		s->see_through_part	= see_through;
		s->view_proj		= view_proj;
	}

	void DemoSoftWorldResolve(const SSoftWorld&, int, int, std::vector<unsigned>& out_pixels)
	{
		out_pixels.assign	(1, 0xFF000000);
	}
}

// The shell driver of the session pages, with the interface scale of the atlas and its draw log kept.
namespace tas_shell {

struct SDemoDriver : public SDriver
{
	SDemoDriver(CFakeModel* m, const SAtlas* a, float width = 1920, float height = 1080) : SDriver(m, a, width, height)
	{
		scale				= demo().driver_scale;
	}
	void Idle(int frames = 1)		{ logging = true; SDriver::Idle(frames); }
	void MoveTo(float x, float y)	{ logging = true; SDriver::MoveTo(x, y); }
	~SDemoDriver()
	{
		SDemo& d			= demo();
		d.has_log			= true;
		d.log				= log;
		d.rects				= shell.Rects();
	}
};

}

#define SDriver			SDemoDriver
#define SoftDraw		DemoSoftDraw
#define SoftRender		DemoSoftRender
#define SoftWorldBegin	DemoSoftWorldBegin
#define SoftWorldPass	DemoSoftWorldPass
#define SoftWorldResolve DemoSoftWorldResolve
#include "../../tests/preview_pages/widgets.cpp"
#include "../../tests/preview_pages/session.cpp"
#undef SDriver
#undef SoftDraw
#undef SoftRender
#undef SoftWorldBegin
#undef SoftWorldPass
#undef SoftWorldResolve

// The registry of the page files (the preview tool's main has its own).
namespace
{
	struct SPage { const char* name; tas_preview::PPageFunction draw; };
	xr_vector<SPage>& pages()
	{
		static xr_vector<SPage> p;
		return p;
	}

	const SPage* find_page(const char* name)
	{
		for (u32 i = 0; i < pages().size(); ++i)
			if (!_stricmp(pages()[i].name, name))       // page names in any case
				return &pages()[i];
		return NULL;
	}

	// The layout of a session page for the tests: the top bar, the largest accent fill inside it (the
	// play button's disc) and the ink of the first title-font text in it (the script name).
	void log_layout()
	{
		SDemo& d				= demo();
		if (!d.has_log)			return;
		const SRect& top		= d.rects.top_bar;
		SRect play				= { 0, 0, 0, 0 };
		float play_area			= 0;
		for (size_t i = 0; i < d.log.fills.size(); ++i)
		{
			const SFillRun& f	= d.log.fills[i];
			const float area	= Width(f.bounds) * Height(f.bounds);
			if (f.color == kAccent && f.bounds.y0 >= top.y0 && f.bounds.y1 <= top.y1 && area > play_area)
			{
				play			= f.bounds;
				play_area		= area;
			}
		}
		SRect name				= { 0, 0, 0, 0 };
		for (size_t i = 0; i < d.log.texts.size(); ++i)
		{
			const STextRun& t	= d.log.texts[i];
			if (t.font == eFontTitle && t.y >= top.y0 && t.y < top.y1 && Width(t.ink) > 0)
			{
				name			= t.ink;            // in device pixels, as the log records it
				break;
			}
		}
		Msg("%s demo layout top=%.0f,%.0f,%.0f,%.0f play=%.0f,%.0f,%.0f,%.0f name=%.0f,%.0f,%.0f,%.0f", c_log_prefix,
			top.x0, top.y0, top.x1, top.y1, play.x0, play.y0, play.x1, play.y1, name.x0, name.y0, name.x1, name.y1);
	}

	// The layout of the widgets page for the tests, from the page's own geometry (preview_pages/
	// widgets.cpp): the "Live run" button in its normal state (an opaque kVerified fill) and the
	// filled play icon button in its normal state (a kAccent disc), in device pixels.
	void log_widgets_layout(const tas_preview::SCanvas& c)
	{
		const float first_x = 196, row_h = 62, top = 84;
		const SRect fill		= c.Box(first_x, top + 1 * row_h, 120, 32);
		const SRect play		= c.Box(first_x, top + 4 * row_h + (32 - 44) * 0.5f, 44, 44);
		Msg("%s demo layout widgets fill=%.0f,%.0f,%.0f,%.0f play=%.0f,%.0f,%.0f,%.0f", c_log_prefix,
			fill.x0, fill.y0, fill.x1, fill.y1, play.x0, play.y0, play.x1, play.y1);
	}

	bool build(const SAtlas* atlas)
	{
		SDemo& d				= demo();
		const SPage* page		= find_page(d.page.c_str());
		if (!page || !atlas)	return false;
		clear_steps				();
		d.has_log				= false;
		d.driver_scale			= atlas->scale;
		tas_preview::SCanvas	canvas;
		canvas.width			= int(Device.dwWidth);
		canvas.height			= int(Device.dwHeight);
		canvas.scale			= atlas->scale;
		canvas.atlas			= atlas;
		canvas.background		= tas_preview::kBackdropNone;
		canvas.list.SetAtlas	(atlas);
		g_capture_atlas			= atlas;
		g_capturing				= true;
		const u32 started		= GetTickCount();
		page->draw				(canvas);
		if (canvas.pixels.empty())          // a page that only drew into its list, as the tool's main renders it
		{
			capture_background	(canvas.background);
			new_step(false)->list = canvas.list;
		}
		g_capturing				= false;
		size_t vertices			= 0;
		for (size_t i = 0; i < d.steps.size(); ++i)
			vertices			+= d.steps[i]->world ? d.steps[i]->world_list.VertexCount() : d.steps[i]->list.Vertices().size();
		d.built_scale			= atlas->scale;
		d.built_w				= Device.dwWidth;
		d.built_h				= Device.dwHeight;
		Msg("%s demo page=%s lists=%u vertices=%u scale=%.3f size=%ux%u built in %u ms", c_log_prefix, d.page.c_str(),
			(u32)d.steps.size(), (u32)vertices, atlas->scale, d.built_w, d.built_h, GetTickCount() - started);
		log_layout				();
		if (d.page == "widgets")
			log_widgets_layout	(canvas);
		FlushLog				();
		return true;
	}
}

bool tas_preview::RegisterPage(const char* name, PPageFunction draw)
{
	SPage page					= { name, draw };
	pages().push_back			(page);
	return true;
}

namespace tased {

bool DemoStart(const char* page, string256& out_error)
{
	if (!page || !find_page(page))
	{
		// The list of pages goes to the log one name per line, so that no buffer can be outgrown by
		// it; the echo of the user's name is cut to 64 characters.
		Msg						("%s demo pages:", c_log_prefix);
		for (u32 i = 0; i < pages().size(); ++i)
			Msg					("%s   %s", c_log_prefix, pages()[i].name);
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "no page '%.64s' (the pages are listed above)", page ? page : "");
		return false;
	}
	SDemo& d					= demo();
	d.page						= find_page(page)->name;
	d.active					= true;
	d.built_scale				= 0;           // built at the next drawn frame, with the atlas of that frame
	clear_steps					();
	TasEdRenderRegisterDev		();
	return true;
}

void DemoStop()
{
	SDemo& d					= demo();
	d.active					= false;
	clear_steps					();
}

bool DemoActive()
{
	return demo().active;
}

void DemoDraw()
{
	SDemo& d					= demo();
	if (!d.active)				return;
	const SAtlas* atlas			= RenderAtlas();
	if (!atlas)					return;
	if (d.built_scale != atlas->scale || d.built_w != Device.dwWidth || d.built_h != Device.dwHeight)
		if (!build(atlas))
		{
			Msg					("%s error: demo page %s could not be built", c_log_prefix, d.page.c_str());
			FlushLog			();
			d.active			= false;
			return;
		}
	for (size_t i = 0; i < d.steps.size(); ++i)
	{
		const SStep& s			= *d.steps[i];
		if (!s.world)
		{
			Render2D			(s.list);
			continue;
		}
		SWorldFrame frame;
		ZeroMemory				(&frame, sizeof(frame));
		frame.view				= Identity();
		frame.proj				= s.view_proj;
		Render3DPart			(s.world_list, s.see_through_part, false, frame);
	}
}

}
