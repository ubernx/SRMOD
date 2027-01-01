#pragma once

// The render dialog of the demo editor (spec I.1, I.2, I.10, H.10.3): every parameter of SEdRenderParams, the presets,
// the ranges, the frame count, the estimated size and time, why a start is refused; while a job runs its progress over
// a window that shows the frame. Pure. It emits CMD_RENDER_START and CMD_RENDER_CANCEL.
//
// What the dialog shows and starts is EdRenderParamsFor (SrmEdCommands.h) of its range. A preset chosen in the dialog
// is the range's preset, written with CMD_KEY_FIELD (one undo step; without a range the project's preset). A parameter
// changed in the dialog goes into SEdRunCtx::render_custom for that range, directly, as a text field changes its text:
// no part of the project, no undo, gone when the demo closes; choosing a preset drops it. "All ranges" shows no
// parameters: each range renders with its own.

#include "SrmEdPanels.h"

namespace srmd { namespace ed {

// Film frames of a range at the parameters' frame rate, through the speed keys (H.7). 0: no such range.
int64_t EdRenderFrames(const SEdProject& p, int range, const SEdRenderParams& r);
// Rough size of the output in bytes and the time of the job in seconds (S2: 0.55 s per 4K frame of 16 sub-frames on R2).
void    EdRenderEstimate(const SEdRenderParams& r, int64_t frames, double& bytes, double& seconds);
// "1.4 GB", "350 MB"; "3 min", "1 h 05 min".
void    EdBytesText(double bytes, char* out, size_t cap);
void    EdDurationText(double seconds, char* out, size_t cap);

void EdRenderDialog(SEdPanelIn& f, const srmui::ui::SRect& screen, std::vector<SEdRenderCustom>& custom);

// IEdModel::RenderCheck depends on these: size, rate, codec, encoder, output, sub-frames, supersampling (H.10.8).
bool EdRenderCheckSame(const SEdRenderParams& a, const SEdRenderParams& b);
// The shell calls it every frame the dialog is open and no job runs (opened: the first frame). It asks the model for
// each range the dialog shows (all of them for "All ranges", -1 without ranges) when the dialog opened, when the range
// or one of those parameters changed, and again while the answer is pending (encoder or memory 0); checks keeps the
// answers.
void EdRenderCheckUpdate(IEdModel& m, const SEdProject& p, const SEdRunCtx& ctx, int range, bool opened, std::vector<SEdRenderChecked>& checks);
// The answer kept for a range at these parameters; NULL: not asked yet.
const SEdRenderCheck* EdRenderCheckFor(const std::vector<SEdRenderChecked>& checks, const SEdProject& p, int range, const SEdRenderParams& r);

}}
