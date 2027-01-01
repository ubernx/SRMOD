// Preview pages of the demo editor's dialogs (spec H.10.7), drawn over the whole screen by EdShellPage of ed_shell.cpp:
//   ed_render            the render dialog: a range, a preset, every parameter, the frame count and the estimates
//   ed_render_encoder    RenderCheck: the encoder is not available, Render is off
//   ed_render_memory     RenderCheck: the memory check refuses the size, Render is off
//   ed_render_pending    RenderCheck still asking
//   ed_render_all_refused "All ranges" with the encoder not available
//   ed_preset_ask        "Save preset" over a preset of the user: the dialog asks; the chips of two user presets
//   ed_close_ask         "Close demo" with changes: Save and close, Close without saving, Back
//   ed_render_progress   a job runs ("Render all"): the window of the frame, the bar, frames, speed, time left
//   ed_render_cancel     the same, "Cancel the job" pressed once: the progress asks
//   ed_render_ranges     eight ranges: the list of the range row is open
//   ed_render_all        eight ranges, "All ranges": no parameters, the sum of all with their own presets
//   ed_check             the check panel with the verifier's report
//   ed_menu              the editor menu (Esc), the pointer on an item
//   ed_help              the help page with the key table
//   ed_help_mouse        the help page of the mouse and the views
//   ed_path_save_ask     "Save the path" over an existing file: the dialog asks first
//   ed_path_load         "Load a path" with three files, one chosen
#include "../srm_ui_preview.h"

// From ed_shell.cpp: the stage with the fake take and its project; page numbers of its enum.
void EdShellPage(srm_preview::SCanvas& c, int page);
namespace { enum { ePageRender = 10, ePageRenderEncoder, ePageRenderMemory, ePageRenderProgress, ePageCheck, ePageMenu, ePageHelp, ePageHelpMouse,
                   ePageRenderRanges, ePageRenderAll, ePageRenderCancel, ePageShotThird, ePagePathSaveAsk, ePagePathLoad,
                   ePageRenderPending, ePagePresetAsk, ePageCloseAsk, ePageThird, ePageHud, ePageHover, ePageFirst, ePageRenderAllRefused }; }

SRM_PREVIEW_PAGE(ed_render)          { EdShellPage(c, ePageRender); }
SRM_PREVIEW_PAGE(ed_render_encoder)  { EdShellPage(c, ePageRenderEncoder); }
SRM_PREVIEW_PAGE(ed_render_memory)   { EdShellPage(c, ePageRenderMemory); }
SRM_PREVIEW_PAGE(ed_render_progress) { EdShellPage(c, ePageRenderProgress); }
SRM_PREVIEW_PAGE(ed_check)           { EdShellPage(c, ePageCheck); }
SRM_PREVIEW_PAGE(ed_menu)            { EdShellPage(c, ePageMenu); }
SRM_PREVIEW_PAGE(ed_help)            { EdShellPage(c, ePageHelp); }
SRM_PREVIEW_PAGE(ed_help_mouse)      { EdShellPage(c, ePageHelpMouse); }
SRM_PREVIEW_PAGE(ed_render_ranges)   { EdShellPage(c, ePageRenderRanges); }
SRM_PREVIEW_PAGE(ed_render_all)      { EdShellPage(c, ePageRenderAll); }
SRM_PREVIEW_PAGE(ed_render_cancel)   { EdShellPage(c, ePageRenderCancel); }
SRM_PREVIEW_PAGE(ed_path_save_ask)   { EdShellPage(c, ePagePathSaveAsk); }
SRM_PREVIEW_PAGE(ed_path_load)       { EdShellPage(c, ePagePathLoad); }
SRM_PREVIEW_PAGE(ed_render_pending)  { EdShellPage(c, ePageRenderPending); }
SRM_PREVIEW_PAGE(ed_render_all_refused) { EdShellPage(c, ePageRenderAllRefused); }
SRM_PREVIEW_PAGE(ed_preset_ask)      { EdShellPage(c, ePagePresetAsk); }
SRM_PREVIEW_PAGE(ed_close_ask)       { EdShellPage(c, ePageCloseAsk); }
