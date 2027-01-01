/* The border between the demo editor and a plug-in that shows a panel of its own beside the picture. Plain C, also usable
   from C++; no type of the engine. A second program may be the host as well: it fills SrmPluginHost with functions of its own.

   The plug-in is a 32-bit Windows DLL with the undecorated export SRM_PLUGIN_ENTRY (a .def file). The game looks for
   ..\verificator\srm_verificator.dll and then verificator\srm_verificator.dll, both seen from the folder of its exe. It
   loads the DLL when a demo has been opened in the editor and frees it when that demo closes.

   Rules
   - Every call comes from the main thread of the host, and every function of SrmPluginHost may be called there only: all of
     them inside frame(); log() and toast() also inside open().
   - The panel is drawn anew in every frame (immediate mode): frame() asks for what it wants to have on the screen, and a
     widget answers at once. The host keeps focus, scroll positions and the text of an area between the frames by the id.
   - Nothing that is allocated on one side is freed on the other. A text or an array that is handed over is read during the
     call only. No exception leaves either side.
   - Texts are Windows-1251 with a zero at the end. Lengths are pixels of the device, colours 0xAARRGGBB (not premultiplied).
   - Times are microseconds of FILE time, as the file and its verifier have them. The host turns them into the time of its
     player, which differs for a take that ran in lockstep.
   - The host restores the floating point control words after every call.
   - close() has to end every thread, timer, hook and window of the plug-in: the DLL is unloaded right behind it.
   - Structs only grow at their end; "size" is what the side that filled them knows. */
#ifndef SRM_EDITOR_PLUGIN_H
#define SRM_EDITOR_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
#pragma pack(push, 8)

#define SRM_PLUGIN_VERSION 1u
#define SRM_PLUGIN_ENTRY "srm_editor_plugin"
#define SRM_PLUGIN_CALL __cdecl

typedef struct SrmPluginRect { float x0, y0, x1, y1; } SrmPluginRect;

enum { SRM_PLUGIN_FONT_SMALL = 0, SRM_PLUGIN_FONT_BODY = 1, SRM_PLUGIN_FONT_TITLE = 2, SRM_PLUGIN_FONT_BIG = 3 };
enum { SRM_PLUGIN_LEFT = -1, SRM_PLUGIN_CENTRE = 0, SRM_PLUGIN_RIGHT = 1 };
enum { SRM_PLUGIN_ROW_CLICK = 1, SRM_PLUGIN_ROW_DOUBLE = 2, SRM_PLUGIN_ROW_HOVER = 4 };		/* what row() answers */

/* The colours of the editor. */
#define SRM_PLUGIN_TEXT        0xFFE8EDF2u
#define SRM_PLUGIN_TEXT_DIM    0xFF8B96A3u
#define SRM_PLUGIN_ACCENT      0xFF35D6FFu
#define SRM_PLUGIN_ACCENT_TEXT 0xFF9BE9FFu
#define SRM_PLUGIN_GOOD        0xFF5CE08Au
#define SRM_PLUGIN_WARNING     0xFFFFC53Du
#define SRM_PLUGIN_ERROR       0xFFFF4D5Eu
#define SRM_PLUGIN_FILL        0x14FFFFFFu		/* a quiet box */

/* What frame() gets. */
typedef struct SrmPluginFrame {
	uint32_t      size;
	SrmPluginRect panel;			/* the area to draw in; what lies outside is cut */
	float         scale;			/* pixels of the device per pixel of a screen with 1080 lines: 28 * scale is a row */
	double        real_time;		/* seconds, for animations */
	int64_t       file_us;			/* where the player stands */
	int64_t       length_us;		/* of the take */
	float         mouse_x, mouse_y;
	uint32_t      mouse_in_panel;	/* 0 also while a page or a menu of the editor lies over the panel */
} SrmPluginFrame;

/* What open() gets. */
typedef struct SrmPluginDemo {
	uint32_t       size;
	const wchar_t* path;			/* the whole path. The host has it open for reading. The plug-in may open it without
	                                   sharing it for writing or deleting: then nobody can change it while the plug-in reads */
	const wchar_t* game_folder;		/* where fsgame.ltx lies, without a backslash at the end; may be empty */
	const wchar_t* policy_folder;	/* srm_demo_policy beside the exe; may be empty */
	uint8_t        take_id[16];
	int64_t        length_us;
} SrmPluginDemo;

/* The functions of the host. ctx is the first argument of every one. An id is unique in the panel. */
typedef struct SrmPluginHost {
	uint32_t size, version;
	void*    ctx;

	/* drawing */
	void  (SRM_PLUGIN_CALL *rect)        (void* ctx, const SrmPluginRect* r, uint32_t colour);
	void  (SRM_PLUGIN_CALL *round_rect)  (void* ctx, const SrmPluginRect* r, float radius, uint32_t colour);
	void  (SRM_PLUGIN_CALL *line)        (void* ctx, float x0, float y0, float x1, float y1, float thickness, uint32_t colour);
	/* one line, in the middle of the height of r; what does not fit is cut with an ellipsis and shown as a tooltip */
	void  (SRM_PLUGIN_CALL *text)        (void* ctx, int font, const SrmPluginRect* r, int align, uint32_t colour, const char* text);
	float (SRM_PLUGIN_CALL *text_width)  (void* ctx, int font, const char* text);
	float (SRM_PLUGIN_CALL *line_height) (void* ctx, int font);
	/* inside the one before; it also holds for the pointer. What is still open at the end of frame() is closed there */
	void  (SRM_PLUGIN_CALL *push_clip)   (void* ctx, const SrmPluginRect* r);
	void  (SRM_PLUGIN_CALL *pop_clip)    (void* ctx);

	/* widgets */
	int   (SRM_PLUGIN_CALL *button)      (void* ctx, const char* id, const SrmPluginRect* r, const char* label, int enabled);	/* 1: clicked */
	/* 1: *selected has changed. At most 16. A tab that has no room in r is not shown, and nothing says so: a tab is as wide as
	   its label in the small font and 28 * scale more, with 4 * scale between two; spread many over two calls */
	int   (SRM_PLUGIN_CALL *tabs)        (void* ctx, const char* id, const SrmPluginRect* r, const char* const* labels, int count, int* selected);
	/* the ground of a row that can be clicked; draw its texts afterwards */
	int   (SRM_PLUGIN_CALL *row)         (void* ctx, const char* id, int index, const SrmPluginRect* r, int selected);
	/* *scroll_y: how far the content is moved up. 0: nothing of it can be seen. end_scroll() belongs to it in either case. The
	   bar stands in the last 12 * scale pixels at the right when the content is higher than r */
	int   (SRM_PLUGIN_CALL *begin_scroll)(void* ctx, const char* id, const SrmPluginRect* r, float content_height, float* scroll_y);
	void  (SRM_PLUGIN_CALL *end_scroll)  (void* ctx);
	/* text holds cap bytes with the zero. 1: committed, by Enter or because the field was left */
	int   (SRM_PLUGIN_CALL *text_field)  (void* ctx, const char* id, const SrmPluginRect* r, char* text, int cap, const char* placeholder);
	/* A text of many lines that can be selected and copied (Ctrl+A, Ctrl+C) but not changed. The host copies it when revision
	   is another one than in the last frame. It walks the whole text in every frame: keep a text below about 1 MB, or show it in
	   parts. show_line: that line, counted from 0, is marked and brought into view; -1: the view stays */
	void  (SRM_PLUGIN_CALL *text_area)   (void* ctx, const char* id, const SrmPluginRect* r, const char* text, uint32_t bytes, uint32_t revision, int32_t show_line);
	void  (SRM_PLUGIN_CALL *tooltip)     (void* ctx, const char* text);		/* beside the pointer, for this frame */

	/* actions */
	void  (SRM_PLUGIN_CALL *seek)        (void* ctx, int64_t file_us);
	void  (SRM_PLUGIN_CALL *toast)       (void* ctx, const char* text, int error);	/* a message that goes by itself */
	void  (SRM_PLUGIN_CALL *log)         (void* ctx, const char* text);				/* a line of the game's log */
	void  (SRM_PLUGIN_CALL *copy)        (void* ctx, const char* text);				/* to the clipboard of the system; lines end with \n */
} SrmPluginHost;

typedef struct SrmPluginPanel {
	uint32_t    size, version;		/* SRM_PLUGIN_VERSION */
	const char* title;				/* a word or two, over the panel */
	/* Returns quickly: work belongs on a thread of the plug-in. NULL: it cannot show this demo, and the host says so in the panel.
	   host stays valid until close(), demo and its texts only during the call */
	void* (SRM_PLUGIN_CALL *open)  (const SrmPluginHost* host, const SrmPluginDemo* demo);
	void  (SRM_PLUGIN_CALL *frame) (void* self, const SrmPluginHost* host, const SrmPluginFrame* frame);	/* only while the panel is shown */
	void  (SRM_PLUGIN_CALL *pause) (void* self, int on);	/* 1: a film is rendered, leave the processor to it; 0: go on */
	void  (SRM_PLUGIN_CALL *close) (void* self);
} SrmPluginPanel;

/* The export. The panel it returns lives as long as the DLL. NULL: made for another version of the host. */
typedef const SrmPluginPanel* (SRM_PLUGIN_CALL *SrmPluginEntry)(uint32_t host_version);

#pragma pack(pop)
#ifdef __cplusplus
}
#endif
#endif
