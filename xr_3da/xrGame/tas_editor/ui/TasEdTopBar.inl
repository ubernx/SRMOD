// Definitions of the top bar of ui/TasEdPanels.h: the name block, the transport, the speed chip, the
// tick read-out, the prediction and verification chips and the buttons at the right. Compiled once
// per program, after TasEdLayout.inl.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "TasEdPanels.h"

namespace tased {

// The words a verdict of the fast pace ends with (fix round 3 of plan 1 Task 12, P2).
static const char* const kFastPaceSuffix = " (fast pace)";
// The prediction chip's first words in the live prediction (plan 3 Task 9).
static const char* const kLivePredictionPrefix = "LIVE \xB7 ";
// The prediction chip while a drag's text is held back (SStatusView::held).
static const char* const kDragWaitText = "WAITS FOR THE DRAG'S END";

void PredictionChipText(const SStatusView& s, std::string& out_text, ui::Color& out_color, ui::EIcon& out_icon)
{
	char buffer[96];
	std::string reason;
	Utf8ToCp1251(s.reason, reason);
	// A drag's text held back: nothing of the path or its verdict belongs to it (the verification chip
	// is not shown, TopBar).
	if (s.held) { out_text = kDragWaitText; out_color = ui::kTextDim; out_icon = ui::eIconCount; return; }
	switch (s.status)
	{
	case eStatusSimulating:
		snprintf(buffer, sizeof(buffer), "SIMULATING %u %%", s.simulated_percent);
		out_text = buffer; out_color = ui::kAccent; out_icon = ui::eIconLoadingStage;
		break;
	case eStatusPredicted:
		if (s.unvouched_from != UINT_MAX)
		{
			snprintf(buffer, sizeof(buffer), "PREDICTED, unvouched from tick %u", s.unvouched_from);
			out_text = buffer; out_color = ui::kWarning; out_icon = ui::eIconWarning;
		}
		else { out_text = "PREDICTED"; out_color = ui::kAccent; out_icon = ui::eIconCheck; }
		break;
	case eStatusPredictedTo:
		snprintf(buffer, sizeof(buffer), "PREDICTED to tick %u", s.tick);
		out_text = buffer;
		if (!reason.empty()) out_text += ": " + reason;
		out_color = ui::kWarning; out_icon = ui::eIconWarning;
		break;
	case eStatusStale:
		out_text = reason.empty() ? std::string("STALE") : "STALE: " + reason;
		out_color = ui::kError; out_icon = ui::eIconError;
		break;
	default:
		out_text = "NO PATH"; out_color = ui::kTextDim; out_icon = ui::eIconCount;
		break;
	}
}

// "VERIFIED" with its suffixes in one pair of brackets, in this order: the kind (alone, stored, lockstep only), "within blast
// spread" (design 2026-12-08-tas-grenade-prediction, N18), "fast pace". kind may be null.
inline std::string VerifiedText(const char* kind, bool blast, bool fast)
{
	std::string parts = kind ? kind : "";
	if (blast) { if (!parts.empty()) parts += ", "; parts += "within blast spread"; }
	if (fast) { if (!parts.empty()) parts += ", "; parts += "fast pace"; }
	return parts.empty() ? std::string("VERIFIED") : "VERIFIED (" + parts + ")";
}

void VerifyChipText(const SStatusView& s, std::string& out_text, ui::Color& out_color, ui::EIcon& out_icon)
{
	char buffer[64];
	// A verdict of the fast pace says so: the living world at another pace is another world.
	const bool fast = s.verify_fast;
	// A verdict that held within blast spread only says so too (N18).
	const bool blast = s.verify_blast;
	switch (s.verify)
	{
	case eVerifyVerified: out_text = VerifiedText(0, blast, fast); out_color = ui::kVerified; out_icon = ui::eIconCheck; break;
	case eVerifyVerifiedAlone: out_text = VerifiedText("alone", blast, fast); out_color = ui::kVerified; out_icon = ui::eIconCheck; break;
	case eVerifyVerifiedStored: out_text = VerifiedText("stored", blast, fast); out_color = ui::kVerified; out_icon = ui::eIconCheck; break;
	case eVerifyVerifiedLockstepOnly:
	case eVerifyVerifiedStoredLockstepOnly: out_text = VerifiedText("lockstep only", blast, fast); out_color = ui::kVerified; out_icon = ui::eIconCheck; break;
	case eVerifyDiffers:
		if (s.verify_tick != UINT_MAX) { snprintf(buffer, sizeof(buffer), "DIFFERS at tick %u", s.verify_tick); out_text = buffer; }
		else out_text = "DIFFERS";
		if (fast) out_text += kFastPaceSuffix;
		out_color = ui::kError; out_icon = ui::eIconError;
		break;
	default: out_text = "NOT VERIFIED"; out_color = ui::kTextDim; out_icon = ui::eIconCount; break;
	}
}

namespace topbar_detail {

const float kSpeeds[] = { 0.1f, 0.25f, 0.5f, 1.f, 2.f, 4.f, 0.f };          // 0: as fast as possible
const int kSpeedCount = (int)(sizeof(kSpeeds) / sizeof(kSpeeds[0]));

inline bool SameSpeed(float a, float b) { return (a <= 0 && b <= 0) || fabsf(a - b) < 1e-3f; }

struct STexts
{
	std::string name, level, tick, seconds, tick_slot, seconds_slot, detail, detail_short, speed, speed_number, prediction, verification, verification_tip, snap, camera;
	std::string prediction_tip;                              // the live prediction says so on the prediction's chip (plan 3 Task 9)
	std::string warning, warning_more, warning_tip;     // the model's first warning, "+N" for the others, all of them
	size_t prediction_state, verification_state;            // the length of the state words at the start of the chips' texts: never cut
	ui::Color prediction_color, verification_color; ui::EIcon prediction_icon, verification_icon;
	bool dirty, read_only, can_undo, can_redo, playing, loop;
	bool live;                                               // a live run is under way (IEditorModel::LiveRunning)
	bool held;                                               // a drag's text waits for its end (SStatusView::held): one chip says so
};

// The state words of the chips (spec X3): what is before the reason.
inline size_t PredictionStateLength(const SStatusView& s, const std::string& text)
{
	if (s.status == eStatusPredicted && s.unvouched_from != UINT_MAX) return strlen("PREDICTED");
	if (s.status == eStatusPredictedTo) { const size_t colon = text.find(": "); return colon == std::string::npos ? text.size() : colon; }
	if (s.status == eStatusStale) return strlen("STALE");
	return text.size();
}

inline size_t VerifyStateLength(const SStatusView& s, const std::string& text)
{
	if (s.verify == eVerifyVerifiedAlone || s.verify == eVerifyVerifiedStored || s.verify == eVerifyVerifiedLockstepOnly
		|| s.verify == eVerifyVerifiedStoredLockstepOnly || (s.verify == eVerifyVerified && (s.verify_fast || s.verify_blast))) return strlen("VERIFIED");
	const size_t suffix = strlen(kFastPaceSuffix);
	if (s.verify == eVerifyDiffers && s.verify_fast && text.size() >= suffix) return text.size() - suffix;
	return text.size();
}

inline void BuildTexts(SFrameContext& f, STexts& t)
{
	char buffer[64];
	SInfoView info; f.model->Info(info);
	SStatusView status; f.model->Status(status);
	Utf8ToCp1251(info.script_key, t.name); Utf8ToCp1251(info.level_name, t.level);
	const unsigned tick = f.model->Playhead();
	snprintf(buffer, sizeof(buffer), "tick %u", tick); t.tick = buffer;
	snprintf(buffer, sizeof(buffer), "%.3f s", (double)tick * (double)info.tick_seconds); t.seconds = buffer;
	// The slots of the read-out: as wide as the largest tick of the path needs (figures are of one
	// width), so the seconds and the note stand still while a run plays.
	{
		const size_t count = f.model->SampleCount();
		const unsigned most = count > 0 && count - 1 > (size_t)tick ? (unsigned)(count - 1) : tick;
		snprintf(buffer, sizeof(buffer), "tick %u", most); t.tick_slot = buffer;
		snprintf(buffer, sizeof(buffer), "%.3f s", (double)most * (double)info.tick_seconds); t.seconds_slot = buffer;
		for (size_t i = 0; i < t.tick_slot.size(); ++i) if (t.tick_slot[i] >= '0' && t.tick_slot[i] <= '9') t.tick_slot[i] = '0';
		for (size_t i = 0; i < t.seconds_slot.size(); ++i) if (t.seconds_slot[i] >= '0' && t.seconds_slot[i] <= '9') t.seconds_slot[i] = '0';
	}
	snprintf(buffer, sizeof(buffer), "%g ms tick \xB7 x%d", (double)info.tick_seconds * 1000.0, info.lockstep); t.detail = buffer;     // spec 11.5: the tick length in use, in steps
	snprintf(buffer, sizeof(buffer), "x%d", info.lockstep); t.detail_short = buffer;     // the tick length alone, where the small text does not fit
	t.detail += info.early_start ? " \xB7 early start" : " \xB7 normal start";          // spec 11.5: which start is in force
	SpeedChipText(f.model->PlaySpeed(), t.speed);
	t.speed_number = t.speed;
	if (!t.speed_number.empty() && t.speed_number[t.speed_number.size() - 1] == 'x') t.speed_number.erase(t.speed_number.size() - 1);
	PredictionChipText(status, t.prediction, t.prediction_color, t.prediction_icon);
	t.prediction_state = PredictionStateLength(status, t.prediction);
	// The live prediction shows on the chip itself: "LIVE" ahead of the state words, counted with them, so
	// that no shortening of the bar cuts it (fix round 1, review finding 3); the tooltip names the mode.
	if (f.model->LivePrediction())
	{
		t.prediction = kLivePredictionPrefix + t.prediction;
		t.prediction_state += strlen(kLivePredictionPrefix);
		t.prediction_tip = "Prediction: live  \xB7  " + t.prediction.substr(strlen(kLivePredictionPrefix));
	}
	else t.prediction_tip.clear();
	// The reason of the first unvouching notice (spec W6, plan 3 Task 24): in the chip's tooltip.
	if (status.unvouched_from != UINT_MAX && !status.unvouched_reason.empty())
	{
		std::string reason; Utf8ToCp1251(status.unvouched_reason, reason);
		const std::string shown = t.prediction_tip.empty() ? t.prediction : t.prediction_tip;
		if (shown.find("unvouched") != std::string::npos) t.prediction_tip = shown + ": " + reason;
		else { snprintf(buffer, sizeof(buffer), "  \xB7  unvouched from tick %u: ", status.unvouched_from); t.prediction_tip = shown + buffer + reason; }
	}
	VerifyChipText(status, t.verification, t.verification_color, t.verification_icon);
	t.verification_state = VerifyStateLength(status, t.verification);
	t.held = status.held;
	t.verification_tip.clear();
	if (!status.verify_reason.empty()) { std::string reason; Utf8ToCp1251(status.verify_reason, reason); t.verification_tip = t.verification + ": " + reason; }
	static const char* const snaps[] = { "off", "path", "ground", "grid" };
	static const char* const cameras[] = { "free", "follow", "first person", "top" };
	const int snap = (int)f.view->snap, camera = (int)f.view->camera;
	t.snap = std::string("Snap: ") + (!f.view->snap_on ? "off" : snap >= 0 && snap < 4 ? snaps[snap] : "?");
	t.camera = std::string("Camera: ") + (camera >= 0 && camera < 4 ? cameras[camera] : "?");
	t.warning.clear(); t.warning_more.clear(); t.warning_tip.clear();
	for (size_t i = 0; i < info.warnings.size(); ++i)
	{
		std::string w; Utf8ToCp1251(info.warnings[i], w);
		if (i == 0) t.warning = w;
		else t.warning_tip += "  \xB7  ";
		t.warning_tip += w;
	}
	if (info.warnings.size() > 1) { snprintf(buffer, sizeof(buffer), "+%u", (unsigned)(info.warnings.size() - 1)); t.warning_more = buffer; }
	t.dirty = f.model->Dirty(); t.read_only = info.read_only;
	t.can_undo = f.model->CanUndo(); t.can_redo = f.model->CanRedo();
	t.playing = f.model->Playing(); t.loop = f.view->loop_selection;
	// A live run shows itself on the prediction's chip (the world runs live, nothing of it is
	// predicted); what the chip said before comes back when the run has ended.
	t.live = f.model->LiveRunning();
	if (t.live) { t.prediction = "LIVE RUN"; t.prediction_color = ui::kWorldLive; t.prediction_icon = ui::eIconCount; t.prediction_state = t.prediction.size(); }
}

inline float TextW(ui::CContext& c, ui::EFont font, const std::string& s) { return c.Draw().TextWidth(font, s.c_str()); }
inline float ChipRoomFor(ui::CContext& c, bool icon) { return c.Px(ui::kChipPadX) * 2 + (icon ? c.Px(ui::kIconSmallPx) + c.Px(ui::kChipIconGap) : 0.f); }
inline float ChipW(ui::CContext& c, const std::string& text, bool icon) { return ui::Snap(TextW(c, ui::eFontSmall, text) + ChipRoomFor(c, icon)); }
inline float ButtonW(ui::CContext& c, const char* text) { return ui::Snap(c.Draw().TextWidth(ui::eFontSmall, text) + c.Px(ui::kTopBarButtonPadX) * 2); }
inline float Max(float a, float b) { return a > b ? a : b; }
inline bool Empty(const ui::SRect& r) { return ui::Width(r) <= 0 || ui::Height(r) <= 0; }
inline float Min(float a, float b) { return a < b ? a : b; }

// A chip's text in room pixels: whole when it fits, else the state words and as much of the reason
// as fits, ended by an ellipsis. The state words are never cut (the layout gives them room).
inline std::string FitChipText(ui::CContext& c, const std::string& full, size_t state, float room)
{
	using namespace ui;
	CDrawList& d = c.Draw();
	if (TextW(c, eFontSmall, full) <= room + 0.5f || state >= full.size()) return full;
	const char ellipsis[2] = { widgets_detail::kEllipsis, 0 };
	const float e = d.TextWidth(eFontSmall, ellipsis);
	std::string out = full.substr(0, state);
	float used = TextW(c, eFontSmall, out);
	for (size_t i = state; i < full.size(); ++i)
	{
		const float w = d.TextWidth(eFontSmall, full.c_str() + i, full.c_str() + i + 1);
		if (used + w + e > room + 0.5f) break;
		used += w; out += full[i];
	}
	while (out.size() > state && strchr(" ,:(", out[out.size() - 1])) out.erase(out.size() - 1);
	out += widgets_detail::kEllipsis;
	return out;
}

// The least width of a chip: its state words and an ellipsis when it has a reason.
inline float ChipLeastW(ui::CContext& c, const std::string& full, size_t state, bool icon)
{
	if (state >= full.size()) return ChipW(c, full, icon);
	return ChipW(c, full.substr(0, state) + ui::widgets_detail::kEllipsis, icon);
}

// The warning chip: the first warning, then " +N" for the others; at its least width an ellipsis
// and the count.
inline std::string WarningSuffix(const STexts& t) { return t.warning_more.empty() ? std::string() : " " + t.warning_more; }
inline std::string WarningChipText(const STexts& t) { return t.warning + WarningSuffix(t); }
inline float WarningChipLeastW(ui::CContext& c, const STexts& t) { return ChipW(c, std::string(1, ui::widgets_detail::kEllipsis) + WarningSuffix(t), true); }

// The tick read-out: "tick N" and the seconds, each right-aligned in a slot as wide as the path's
// largest tick needs (at least "tick 0000" and "00.000 s"), so that the seconds, the note and the
// chips after it do not move while the tick counts; and the small text when it is shown.
inline float TickSlotW(ui::CContext& c, const STexts& t) { using namespace ui; return Max(Max(TextW(c, eFontTitle, t.tick_slot), TextW(c, eFontTitle, t.tick)), TextW(c, eFontTitle, "tick 0000")); }
inline float SecondsSlotW(ui::CContext& c, const STexts& t) { using namespace ui; return Max(Max(TextW(c, eFontBody, t.seconds_slot), TextW(c, eFontBody, t.seconds)), TextW(c, eFontBody, "00.000 s")); }

inline float TickW(ui::CContext& c, const STexts& t, bool detail, bool seconds)
{
	using namespace ui;
	const float gap = c.Px(kTopBarTextGap);
	float w = TickSlotW(c, t);
	if (seconds) w += gap + SecondsSlotW(c, t);
	if (seconds) w += gap + TextW(c, eFontSmall, detail ? t.detail : t.detail_short);
	return Snap(w);
}

// The top of a line box of the font whose base line is at `baseline`.
inline float BaselineTop(ui::CContext& c, ui::EFont font, float baseline) { return ui::Snap(baseline - c.Draw().Ascent(font)); }

// One widget of the bar for the layout: its rectangle, size, the gap to its neighbour towards the
// bar's middle edge it is laid out from, and whether it is shown.
struct SItem { ui::SRect* rect; float w, h, gap; bool shown; };
enum { eLeftName = 0, eLeftToStart, eLeftStepBack, eLeftPlay, eLeftStepForward, eLeftToEnd, eLeftStop, eLeftLoop, eLeftSpeed, eLeftTick, eLeftPrediction, eLeftVerification, eLeftWarning, eLeftCount };
enum { eRightMenu = 0, eRightRedo, eRightUndo, eRightSave, eRightLive, eRightVerify, eRightCamera, eRightSnap, eRightCount };

inline float SideW(const SItem* items, int count)
{
	float w = 0; bool first = true;
	for (int i = 0; i < count; ++i)
	{
		if (!items[i].shown) continue;
		if (!first) w += items[i].gap;
		w += items[i].w; first = false;
	}
	return w;
}

inline float Excess(const SItem* left, const SItem* right, float pad, float gap, float width)
{
	const float l = SideW(left, eLeftCount), r = SideW(right, eRightCount);
	return pad * 2 + l + r + (l > 0 && r > 0 ? gap : 0.f) - width;
}

inline void LayoutWith(SFrameContext& f, const ui::SRect& r, const STexts& t, STopBarRects& out)
{
	using namespace ui;
	CContext& c = *f.c;
	const float pad = c.Px(kPadX), gap = c.Px(kTopBarGap), near_gap = c.Px(kTopBarGapNear), tight = c.Px(kTopBarGapTight);
	const float big = c.Px(kTransportW), little = c.Px(kTransportSmallW), bar_h = Height(r);
	// A widget is never lower than its text needs at the font size in use (the minimum font size
	// applies): a chip its line and kTopBarTextPadY above and below, a button its line and the
	// insets Button gives its text.
	const float line = c.Draw().LineHeight(eFontSmall), pad_y = Max(1.f, c.Px(kTopBarTextPadY));
	const float chip_h = Max(c.Px(kChipH), Snap(line + pad_y * 2)), button_h = Max(c.Px(kButtonH), Snap(line + c.Px(kPadX))), live = c.Px(kTopBarLiveW);
	const bool pred_icon = t.prediction_icon != eIconCount, ver_icon = t.verification_icon != eIconCount;
	out.tick_detail = true; out.tick_seconds = true; out.icon_chips = false; out.in_menu = false; out.speed_number = false;

	SItem left[eLeftCount] = {
		{ &out.name, c.Px(kTopBarNameW), bar_h, 0, true },
		{ &out.to_start, big, big, gap, true }, { &out.step_back, big, big, tight, true }, { &out.play, big, big, tight, true },
		{ &out.step_forward, big, big, tight, true }, { &out.to_end, big, big, tight, true },
		{ &out.stop, little, little, near_gap, true }, { &out.loop, little, little, tight, true },
		{ &out.speed, ChipW(c, t.speed, false), chip_h, gap, true },
		{ &out.tick, TickW(c, t, true, true), bar_h, gap, true },
		{ &out.prediction, ChipW(c, t.prediction, pred_icon), chip_h, gap, true },
		{ &out.verification, ChipW(c, t.verification, ver_icon), chip_h, near_gap, !t.held },
		{ &out.warning, ChipW(c, WarningChipText(t), true), chip_h, near_gap, !t.warning.empty() },
	};
	SItem right[eRightCount] = {
		{ &out.menu, big, big, 0, true }, { &out.redo, big, big, tight, true }, { &out.undo, big, big, tight, true },
		{ &out.save, ButtonW(c, "Save"), button_h, gap, true }, { &out.live, live, live, near_gap, true },
		{ &out.verify, ButtonW(c, "Verify"), button_h, near_gap, true },
		{ &out.camera, ChipW(c, t.camera, false), chip_h, near_gap, true }, { &out.snap, ChipW(c, t.snap, false), chip_h, near_gap, true },
	};

	// The ruling's order: each step gives only what is still too much.
	const float width = Width(r);
	float excess = Excess(left, right, pad, gap, width);
	// The name block's unused room gives up width first (with or without a warning since Task 18 of plan
	// 2), then a long warning (down to kTopBarWarningW), so that the tick length in the read-out's small
	// text stays in sight beside it (spec 11.5); the warning's tooltip has its whole text. The name block
	// goes to its content in one step, so that the widgets after it do not move when a chip's text changes.
	if (excess > 0)
	{
		const float used = Snap(TextW(c, eFontTitle, t.name) + c.Px(kTopBarTextGap) * 2 + TextW(c, eFontSmall, t.level) + (t.dirty ? c.Px(kTopBarDot) : 0.f));
		const float take = Max(0.f, left[eLeftName].w - Max(used, c.Px(kTopBarNameMinW)));
		left[eLeftName].w -= take; excess -= take;
	}
	if (excess > 0 && left[eLeftWarning].shown)
	{
		float take = Min(excess, Max(0.f, left[eLeftWarning].w - Max(c.Px(kTopBarWarningW), WarningChipLeastW(c, t))));
		if (take < 0) take = 0;
		left[eLeftWarning].w -= take; excess -= take;
	}
	// Long chips shorten before the read-out loses its small text (the play test's P14: the tick length
	// and the start mode went while the prediction's reason stood whole): each down to its state words
	// and an ellipsis, its whole text in its tooltip (StatusChip); then the warning down to its least,
	// but only when that keeps the small text (else the warning keeps its room for the steps after it).
	if (excess > 0)
	{
		const float take = Min(excess, Max(0.f, left[eLeftPrediction].w - ChipLeastW(c, t.prediction, t.prediction_state, pred_icon)));
		left[eLeftPrediction].w -= take; excess -= take;
	}
	if (excess > 0 && left[eLeftVerification].shown)
	{
		const float take = Min(excess, Max(0.f, left[eLeftVerification].w - ChipLeastW(c, t.verification, t.verification_state, ver_icon)));
		left[eLeftVerification].w -= take; excess -= take;
	}
	if (excess > 0 && left[eLeftWarning].shown)
	{
		const float take = Min(excess, Max(0.f, left[eLeftWarning].w - WarningChipLeastW(c, t)));
		if (take >= excess) { left[eLeftWarning].w -= take; excess -= take; }
	}
	if (excess > 0) { out.tick_detail = false; left[eLeftTick].w = TickW(c, t, false, true); excess = Excess(left, right, pad, gap, width); }
	if (excess > 0)
	{
		const float take = Min(excess, Max(0.f, left[eLeftName].w - c.Px(kTopBarNameMinW)));
		left[eLeftName].w -= take; excess -= take;
	}
	if (excess > 0 && left[eLeftWarning].shown)
	{
		const float take = Min(excess, Max(0.f, left[eLeftWarning].w - WarningChipLeastW(c, t)));
		left[eLeftWarning].w -= take; excess -= take;
	}
	if (excess > 0)
	{
		out.icon_chips = true;
		right[eRightSnap].w = right[eRightCamera].w = Snap(c.Px(kChipPadX) * 2 + c.Px(kIconSmallPx));
		excess = Excess(left, right, pad, gap, width);
	}
	if (excess > 0) { out.tick_seconds = false; left[eLeftTick].w = TickW(c, t, false, false); excess = Excess(left, right, pad, gap, width); }
	if (excess > 0) { out.in_menu = true; left[eLeftStop].shown = left[eLeftLoop].shown = false; excess = Excess(left, right, pad, gap, width); }
	if (excess > 0) { out.speed_number = true; left[eLeftSpeed].w = ChipW(c, t.speed_number, false); excess = Excess(left, right, pad, gap, width); }
	// Then widgets are left out from the right; the transport and the name stay as long as anything
	// else can go, the menu button is the last.
	struct SDrop { bool is_left; int index; };
	static const SDrop drops[] = {
		{ false, eRightRedo }, { false, eRightUndo }, { false, eRightSave }, { false, eRightLive }, { false, eRightVerify }, { false, eRightCamera }, { false, eRightSnap },
		{ true, eLeftWarning }, { true, eLeftVerification }, { true, eLeftPrediction }, { true, eLeftTick }, { true, eLeftSpeed }, { true, eLeftName },
		{ true, eLeftToEnd }, { true, eLeftStepForward }, { true, eLeftStepBack }, { true, eLeftToStart }, { true, eLeftPlay }, { false, eRightMenu },
	};
	for (size_t k = 0; excess > 0 && k < sizeof(drops) / sizeof(drops[0]); ++k)
	{
		(drops[k].is_left ? left[drops[k].index] : right[drops[k].index]).shown = false;
		excess = Excess(left, right, pad, gap, width);
	}
	// A later step can leave room over (the read-out's small text is wider than what was still too
	// much): a cut warning gets it back first, up to its whole width, then the cut chips, the
	// prediction's first.
	if (left[eLeftWarning].shown)
	{
		excess = Excess(left, right, pad, gap, width);
		const float give = Min(Max(0.f, -excess), Max(0.f, ChipW(c, WarningChipText(t), true) - left[eLeftWarning].w));
		left[eLeftWarning].w += floorf(give);
	}
	{
		const float full[2] = { ChipW(c, t.prediction, pred_icon), ChipW(c, t.verification, ver_icon) };
		const int index[2] = { eLeftPrediction, eLeftVerification };
		for (int k = 0; k < 2; ++k)
		{
			SItem& it = left[index[k]];
			if (!it.shown) continue;
			excess = Excess(left, right, pad, gap, width);
			const float give = Min(Max(0.f, -excess), Max(0.f, full[k] - it.w));
			it.w += floorf(give);
		}
	}

	// Left to right, then right to left; what is not shown gets a rectangle without width.
	const float mid = Snap((r.y0 + r.y1) * 0.5f);
	float x = r.x0 + pad;
	bool first = true;
	for (int i = 0; i < eLeftCount; ++i)
	{
		SItem& it = left[i];
		if (!it.shown) { *it.rect = MakeRect(x, mid, 0, 0); continue; }
		if (!first) x += it.gap;
		*it.rect = MakeRect(x, it.h >= bar_h ? r.y0 : mid - Snap(it.h * 0.5f), it.w, it.h >= bar_h ? bar_h : it.h);
		x += it.w; first = false;
	}
	x = r.x1 - pad; first = true;
	for (int i = 0; i < eRightCount; ++i)
	{
		SItem& it = right[i];
		if (!it.shown) { *it.rect = MakeRect(x, mid, 0, 0); continue; }
		if (!first) x -= it.gap;
		*it.rect = MakeRect(x - it.w, mid - Snap(it.h * 0.5f), it.w, it.h);
		x -= it.w; first = false;
	}
}

}   // namespace topbar_detail

void SpeedChipText(float speed, std::string& out_text)
{
	char buffer[32];
	if (speed <= 0) { out_text = "max"; return; }
	snprintf(buffer, sizeof(buffer), "%gx", (double)speed);
	out_text = buffer;
}

float NextPlaySpeed(float speed)
{
	using namespace topbar_detail;
	for (int i = 0; i < kSpeedCount; ++i)
		if (SameSpeed(kSpeeds[i], speed)) return kSpeeds[(i + 1) % kSpeedCount];
	for (int i = 0; i < kSpeedCount - 1; ++i)         // a speed that is not on the list: the next one up
		if (kSpeeds[i] > speed) return kSpeeds[i];
	return 0.f;
}

void TopBarLayout(SFrameContext& f, const ui::SRect& r, STopBarRects& out)
{
	topbar_detail::STexts t; topbar_detail::BuildTexts(f, t);
	topbar_detail::LayoutWith(f, r, t, out);
}

namespace topbar_detail {

// A round button of the transport with a glyph that the icon atlas lacks: kind 0 stop, 1 loop.
inline bool GlyphButton(ui::CContext& c, const ui::SRect& r, const char* tip, int kind, bool on)
{
	using namespace ui;
	CDrawList& d = c.Draw();
	const Id id = c.MakeId(tip);
	bool hovered = false, held = false;
	const bool clicked = c.Behave(id, r, hovered, held);
	const float hot = c.Animate(c.MakeId(tip, 1), hovered ? 1.f : 0.f, kHoverSeconds);
	const float radius = Min(Width(r), Height(r)) * 0.5f, cx = (r.x0 + r.x1) * 0.5f, cy = (r.y0 + r.y1) * 0.5f;
	if (on) d.RoundRect(r, radius, WithAlpha(kAccent, kChipFill + (kChipFillHot - kChipFill) * hot));
	else if (hot > 0) d.RoundRect(r, radius, WithAlpha(kWidgetHot, hot));
	if (held && hovered) d.RoundRect(r, radius, kPressShade);
	const Color ink = on ? kAccentText : kText;
	if (kind == 0)
	{
		const float s = c.Px(kStopGlyph);
		d.RoundRect(MakeRect(Snap(cx - s * 0.5f), Snap(cy - s * 0.5f), s, s), c.Px(kStopGlyphRadius), ink);
	}
	else
	{
		const float rad = c.Px(kLoopGlyphRadius), line = c.Px(kLoopGlyphLine);
		d.Arc(cx, cy, rad, kLoopArcFrom, kLoopArcTo, line, ink);
		// An arrow head at the end of the arc, pointing along the way round (clockwise).
		const float a = kLoopArcTo, px = cx + rad * sinf(a), py = cy - rad * cosf(a);
		const float tx = cosf(a), ty = sinf(a), nx = sinf(a), ny = -cosf(a);
		const float head = c.Px(kLoopHead), half = c.Px(kLoopHeadHalf);
		d.Triangle(px + tx * head, py + ty * head, px + nx * half, py + ny * half, px - nx * half, py - ny * half, ink);
	}
	if (hovered && tip && *tip) c.RequestTooltip(tip);
	return clicked;
}

// A chip of the bar with an id of its own (its text may change from frame to frame) and a tooltip
// only when there is more to say than it shows.
inline bool BarChip(ui::CContext& c, const ui::SRect& r, const char* name, const std::string& text, ui::Color tint, ui::EIcon icon, const std::string& tip)
{
	using namespace ui;
	using namespace ui::widgets_detail;
	const Id id = c.MakeId(name);
	bool hovered = false, held = false;
	const bool clicked = c.Behave(id, HitRect(c, r), hovered, held);
	const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
	ChipBody(c, r, text.c_str(), tint, false, hot, icon, 0);
	if (held && hovered) c.Draw().RoundRect(r, Height(r) * 0.5f, kPressShade);
	if (hovered && !tip.empty()) c.RequestTooltip(tip.c_str());
	return clicked;
}

// A status chip: its text fitted to its width (the state words whole), the full text in the tooltip
// when it was shortened, and extra (a reason) after it when there is one.
inline bool StatusChip(ui::CContext& c, const ui::SRect& r, const char* name, const std::string& full, size_t state, const std::string& extra, ui::Color tint, ui::EIcon icon)
{
	const std::string shown = FitChipText(c, full, state, Width(r) - ChipRoomFor(c, icon != ui::eIconCount));
	const std::string tip = !extra.empty() ? extra : shown != full ? full : std::string();
	return BarChip(c, r, name, shown, tint, icon, tip);
}

}   // namespace topbar_detail

ETopBarAction TopBar(SFrameContext& f, const ui::SRect& r)
{
	using namespace ui;
	using namespace topbar_detail;
	CContext& c = *f.c;
	CDrawList& d = c.Draw();
	STexts t; BuildTexts(f, t);
	STopBarRects rect; LayoutWith(f, r, t, rect);
	SPanelState& state = PanelState();
	state.menu_transport = rect.in_menu; state.menu_loop_on = t.loop;
	// What is left out this frame, for the main menu to list with its state.
	struct SLeftOut { const SRect* rect; ETopBarAction action; };
	const SLeftOut left_out[] = {
		{ &rect.to_start, eTopToStart }, { &rect.step_back, eTopStepBack }, { &rect.play, eTopPlayPause }, { &rect.step_forward, eTopStepForward }, { &rect.to_end, eTopToEnd },
		{ &rect.stop, eTopStop }, { &rect.loop, eTopLoop }, { &rect.speed, eTopCycleSpeed }, { &rect.snap, eTopCycleSnap }, { &rect.camera, eTopCycleCamera },
		{ &rect.verify, eTopVerify }, { &rect.live, eTopLiveRun }, { &rect.save, eTopSave }, { &rect.undo, eTopUndo }, { &rect.redo, eTopRedo },
	};
	state.menu_left_out = 0;
	for (size_t i = 0; i < sizeof(left_out) / sizeof(left_out[0]); ++i)
		if (Empty(*left_out[i].rect)) state.menu_left_out |= 1u << left_out[i].action;
	state.menu_snap = t.snap; state.menu_camera = t.camera; state.menu_speed = "Play speed: " + t.speed;
	state.menu_prediction = f.model->LivePrediction() ? "Prediction: live" : "Prediction: frozen";     // the mode's entry in the menu (plan 3 Task 9)
	state.menu_playing = t.playing || t.live; state.menu_can_undo = t.can_undo; state.menu_can_redo = t.can_redo; state.menu_read_only = t.read_only;

	// The bar: glass across the top with a line under it.
	d.Shadow(r, 0, c.Px(kShadowSize), kShadow);
	d.Rect(r, kPanelFill);
	d.Rect(MakeRect(r.x0, r.y1 - 1, Width(r), 1), kPanelLine);
	c.BlockMouse(r);
	c.PushId("top bar");
	const float mid = (r.y0 + r.y1) * 0.5f;

	// The name block: script name, level, and the dot of unsaved changes, on one base line.
	if (!Empty(rect.name))
	{
		const float gap = c.Px(kTopBarTextGap), room = Width(rect.name);
		const float dot = c.Px(kTopBarDot), dot_room = t.dirty ? dot + gap : 0.f;
		const float title_h = d.LineHeight(eFontTitle), small_h = d.LineHeight(eFontSmall);
		const float title_top = Snap(mid - title_h * 0.5f), baseline = title_top + d.Ascent(eFontTitle);
		const float full_name_w = TextW(c, eFontTitle, t.name);
		const float name_w = Min(full_name_w, Max(0.f, room - dot_room));
		float x = rect.name.x0;
		Label(c, MakeRect(x, title_top, name_w, title_h), eFontTitle, kText, t.name.c_str());
		x += name_w + gap;
		const float level_w = Min(TextW(c, eFontSmall, t.level), room - name_w - gap - dot_room);
		const bool level_shown = level_w > c.Px(kTopBarDot);
		if (level_shown)
		{
			Label(c, MakeRect(x, BaselineTop(c, eFontSmall, baseline), level_w, small_h), eFontSmall, kTextDim, t.level.c_str());
			x += level_w + gap;
		}
		if (t.dirty) d.Circle(x + dot * 0.5f, Snap(mid), dot * 0.5f, kCatKeys);
		const bool shortened = name_w < full_name_w || !level_shown || level_w < TextW(c, eFontSmall, t.level);
		if (shortened && c.PointerIn(rect.name)) c.RequestTooltip((t.name + "  \xB7  " + t.level).c_str());
	}

	ETopBarAction action = eTopNone;
	if (!Empty(rect.to_start) && IconButton(c, rect.to_start, eIconToStart, "To start", kText)) action = eTopToStart;
	if (!Empty(rect.step_back) && IconButton(c, rect.step_back, eIconStepBack, "Step back", kText)) action = eTopStepBack;
	// During a live run the button is a stop button: play or pause ends the run.
	if (!Empty(rect.play) && t.live) { if (GlyphButton(c, rect.play, "Stop the live run", 0, true)) action = eTopPlayPause; }
	else if (!Empty(rect.play) && IconButton(c, rect.play, t.playing ? eIconPause : eIconPlay, t.playing ? "Pause" : "Play", kOnAccent, true, kAccent)) action = eTopPlayPause;
	if (!Empty(rect.step_forward) && IconButton(c, rect.step_forward, eIconStepForward, "Step forward", kText)) action = eTopStepForward;
	if (!Empty(rect.to_end) && IconButton(c, rect.to_end, eIconToEnd, "To end", kText)) action = eTopToEnd;
	if (!Empty(rect.stop) && GlyphButton(c, rect.stop, "Stop: back to where play began", 0, false)) action = eTopStop;
	if (!Empty(rect.loop) && GlyphButton(c, rect.loop, "Loop the selection", 1, t.loop)) action = eTopLoop;
	if (!Empty(rect.speed) && BarChip(c, rect.speed, "speed", rect.speed_number ? t.speed_number : t.speed, kTextDim, eIconCount, rect.speed_number ? "Play speed " + t.speed : std::string()))
		action = eTopCycleSpeed;

	// The read-out: tick and seconds on one base line, the little text after them.
	if (!Empty(rect.tick))
	{
		const float gap = c.Px(kTopBarTextGap);
		const float title_h = d.LineHeight(eFontTitle), body_h = d.LineHeight(eFontBody), small_h = d.LineHeight(eFontSmall);
		const float title_top = Snap(mid - title_h * 0.5f), baseline = title_top + d.Ascent(eFontTitle);
		const float tick_w = TextW(c, eFontTitle, t.tick), seconds_w = TextW(c, eFontBody, t.seconds);
		const float tick_slot = TickSlotW(c, t), seconds_slot = SecondsSlotW(c, t);     // reserved by the layout: what follows stays put
		float x = rect.tick.x0;
		Label(c, MakeRect(x + tick_slot - tick_w, title_top, tick_w, title_h), eFontTitle, kText, t.tick.c_str());
		x += tick_slot + gap;
		if (rect.tick_seconds) Label(c, MakeRect(x + seconds_slot - seconds_w, BaselineTop(c, eFontBody, baseline), seconds_w, body_h), eFontBody, kTextDim, t.seconds.c_str());
		x += seconds_slot + gap;
		if (rect.tick_seconds) Label(c, MakeRect(x, BaselineTop(c, eFontSmall, baseline), Max(0.f, rect.tick.x1 - x), small_h), eFontSmall, kTextDim, rect.tick_detail ? t.detail.c_str() : t.detail_short.c_str());
		if ((!rect.tick_detail || !rect.tick_seconds) && c.PointerIn(rect.tick)) c.RequestTooltip((t.tick + "  \xB7  " + t.seconds + "  \xB7  " + t.detail).c_str());
	}

	if (!Empty(rect.prediction)) StatusChip(c, rect.prediction, "prediction", t.prediction, t.prediction_state, t.prediction_tip, t.prediction_color, t.prediction_icon);
	if (!Empty(rect.verification) && StatusChip(c, rect.verification, "verification", t.verification, t.verification_state, t.verification_tip, t.verification_color, t.verification_icon))
		action = eTopVerify;
	// The model's warnings (spec 7.7, 11.5): the first one fitted to the chip, the count of the others,
	// every one in the tooltip.
	if (!Empty(rect.warning))
	{
		const std::string suffix = WarningSuffix(t);
		const float room = Width(rect.warning) - ChipRoomFor(c, true) - TextW(c, eFontSmall, suffix);
		BarChip(c, rect.warning, "warning", FitChipText(c, t.warning, 0, room) + suffix, kWarning, eIconWarning, t.warning_tip);
	}

	const Color snap_tint = f.view->snap_on ? kTextDim : kTextOff;
	if (!Empty(rect.snap) && BarChip(c, rect.snap, "snap", rect.icon_chips ? std::string() : t.snap, snap_tint, rect.icon_chips ? eIconSnap : eIconCount, rect.icon_chips ? t.snap : std::string()))
		action = eTopCycleSnap;
	if (!Empty(rect.camera) && BarChip(c, rect.camera, "camera", rect.icon_chips ? std::string() : t.camera, kTextDim, rect.icon_chips ? eIconCamera : eIconCount, rect.icon_chips ? t.camera : std::string()))
		action = eTopCycleCamera;
	if (!Empty(rect.verify) && Button(c, rect.verify, "Verify", kWidget, kText)) action = eTopVerify;
	if (!Empty(rect.live) && IconButton(c, rect.live, eIconLive, "Live run: watch it in real time", kText)) action = eTopLiveRun;
	if (!Empty(rect.save) && Button(c, rect.save, "Save", kWidget, kText, !t.read_only)) action = eTopSave;
	if (!Empty(rect.undo) && IconButton(c, rect.undo, eIconUndo, "Undo", kText, t.can_undo)) action = eTopUndo;
	if (!Empty(rect.redo) && IconButton(c, rect.redo, eIconRedo, "Redo", kText, t.can_redo)) action = eTopRedo;
	const bool menu_clicked = !Empty(rect.menu) && IconButton(c, rect.menu, eIconMenu, "Menu", kText);
	if (menu_clicked && !state.menu_closed_by_press) action = eTopMenu;          // the press that closed the open menu is not a request to open it again
	if (!c.Input().down[0] && !c.Input().released[0]) state.menu_closed_by_press = false;      // after the button's result: a quick click reports on the next frame
	c.PopId();
	return action;
}

}
