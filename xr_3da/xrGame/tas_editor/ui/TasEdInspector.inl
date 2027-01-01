// Definitions of the inspector panel of ui/TasEdPanels.h and of the helpers that apply edits for the
// inspector and the palette. Compiled once per program, after TasEdLayout.inl and
// core/TasEdElements.inl, before TasEdPalette.inl.

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "TasEdPanels.h"

namespace tased {

// Every edit a panel sends carries the model's ambient strafebot state in d (the document reads it
// wherever a pin may be needed, and refuses some edits with d unknown).
inline SEdit WithAmbient(const IEditorModel& model, SEdit e)
{
	if (e.d < 0) e.d = model.AmbientStrafebot();
	return e;
}

// Why an edit leaves the script's text as it is (the toast of ApplyPanelEdits).
inline std::string NoChangeReason(const SEdit& e)
{
	if (e.kind == eEditSetHold) return e.c ? "Nothing changed: the key is already held here" : "Nothing changed: the key is not held here";
	return "Nothing changed: the script already says this";
}

bool ApplyPanelEdits(SFrameContext& f, const std::vector<SEdit>& edits_in)
{
	if (!f.model || edits_in.empty()) return false;
	std::vector<SEdit> edits(edits_in);
	for (size_t i = 0; i < edits.size(); ++i) edits[i] = WithAmbient(*f.model, edits[i]);
	// Tried on a copy first, so that a refused edit in the middle of the list changes nothing.
	SDocument scratch = f.model->Document();
	std::string error;
	if (scratch.read_only) { PanelToast(f, scratch.read_only_reason.empty() ? std::string("the script is read-only") : scratch.read_only_reason, 3); return false; }
	for (size_t i = 0; i < edits.size(); ++i)
		if (!ApplyEdit(scratch, edits[i], &error)) { PanelToast(f, error.empty() ? std::string("the edit was refused") : error, 3); return false; }
	// No click is lost without a trace: an edit that leaves the text as it is says why.
	if (WriteScript(scratch) == WriteScript(f.model->Document())) { PanelToast(f, NoChangeReason(edits[0]), 0); return false; }
	f.model->BeginEditGroup();
	bool ok = true;
	for (size_t i = 0; i < edits.size() && ok; ++i)
	{
		error.clear();
		ok = f.model->Apply(edits[i], &error);
		if (!ok) PanelToast(f, error, 3);
	}
	f.model->EndEditGroup();
	return ok;
}

// Whether the strafebot is on at each +jump of the document from node on (its items are node's first item
// or later), in the order of the script: a jump with a timer or a gate in its air has no jump row and
// counts like any other (the click of the inspector's switch, Q2 of play test 2). A part that no token
// decides is the model's ambient one.
inline void JumpBotStates(const IEditorModel& model, int node, std::vector<char>& out)
{
	out.clear();
	const SDocument& doc = model.Document();
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	if (node < 0 || node >= (int)nodes.size()) return;
	const int ambient = model.AmbientStrafebot();
	int on = -1;
	for (int i = 0; i < (int)doc.items.size(); ++i)
	{
		const SItem& it = doc.items[i];
		int which = 0, value = 0;
		if (StrafebotToken(it, which, value) && which == 0 && value >= 0) on = value;
		if (i >= nodes[node].first_item && it.kind == eItemHold && it.info.opcode == tasg::opHoldJump && it.info.hold_on)
			out.push_back((on < 0 ? ambient >= 0 && (ambient & 1) != 0 : on == 1) ? 1 : 0);
	}
}

// How many of those jumps run with the bot in one list and without it in the other.
inline int CountChangedJumps(const std::vector<char>& before, const std::vector<char>& after)
{
	int changed = 0;
	for (size_t i = 0; i < before.size() && i < after.size(); ++i)
		if (before[i] != after[i]) ++changed;
	return changed;
}

int ApplyElementEdits(SFrameContext& f, const std::vector<SEdit>& edits)
{
	if (!f.model || edits.empty()) return -2;
	int row = -1, free_item = -1;
	PlacementResult(f.model->Document(), edits, row, free_item);
	if (!ApplyPanelEdits(f, edits)) return -2;
	if (free_item >= 0 && free_item < (int)f.model->Document().items.size())
	{
		// A token the user writes: its chip opens as a focused text field holding the placeholder.
		SPanelState& s = PanelState();
		s.ins_edit_item = free_item;
		Utf8ToCp1251(f.model->Document().items[free_item].info.text, s.ins_edit_text);
		s.ins_edit_revision = f.model->DocumentRevision();
		s.ins_edit_focus = true;
		// Added to an existing node: the row to select is the one that shows the item (a yaw on the
		// plain row of a take-off node goes in front of the run, an item of the jump's row).
		if (row == -1)
		{
			std::vector<SNodeView> views; BuildNodeViews(*f.model, views);
			std::vector<int> items;
			for (size_t i = 0; i < views.size() && row == -1; ++i)
			{
				ViewItems(*f.model, views[i], items);
				for (size_t k = 0; k < items.size(); ++k) if (items[k] == free_item) { row = views[i].node; break; }
			}
		}
	}
	return row;
}

const char* const kStartJumpLeadText = "The jump takes off a tick after the start: in the early start a key pressed on the start tick is lost";
const char* const kRulerPlaceText = "The ruler measures in the world: arm its tile and click two points there";

bool StartJumpEdits(const IEditorModel& model, const SViewState& view, int element_id, int node, std::vector<SEdit>& out)
{
	out.clear();
	if (element_id != eElJump && element_id != eElStrafeJump && element_id != eElJumpChain) return false;
	const SDocument& doc = model.Document();
	if (node < 0 || ElementInsertedAfter(doc, node) != 0) return false;
	SInfoView info; model.Info(info);
	if (!info.early_start) return false;
	char text[32];
	snprintf(text, sizeof(text), "waitPH(%d)", kStartJumpLeadTicks);
	const SEdit timer = MakeEdit(eEditInsertNode, 0, 0, 0, 0.f, text, model.AmbientStrafebot());
	SDocument scratch = doc;
	if (!ApplyEdit(scratch, timer)) return false;
	std::vector<SEdit> jump;
	ElementEditsOnNode(element_id, scratch, 1, view, model.AmbientStrafebot(), jump);
	if (jump.empty()) return false;
	out.assign(1, timer);
	out.insert(out.end(), jump.begin(), jump.end());
	return true;
}

int ApplyElementOnNode(SFrameContext& f, int element_id, int node)
{
	if (!f.model || !f.view) return -2;
	std::vector<SEdit> edits;
	const bool lead = StartJumpEdits(*f.model, *f.view, element_id, node, edits);
	if (!lead) ElementEditsOnNode(element_id, f.model->Document(), node, *f.view, f.model->AmbientStrafebot(), edits);
	if (edits.empty()) return -2;
	const int row = ApplyElementEdits(f, edits);
	if (lead && row != -2) PanelToast(f, kStartJumpLeadText, 0);
	return row;
}

float TimerTickCount(const IEditorModel& model, int opcode)
{
	if (opcode != tasg::opWaitMS && opcode != tasg::opWaitPH) return 1.f;
	SInfoView info; model.Info(info);
	if (opcode == tasg::opWaitPH) return info.lockstep > 1 ? (float)info.lockstep : 1.f;
	const float ms = floorf(info.tick_seconds * 1000.f + 0.5f);
	return ms >= 1.f ? ms : 1.f;
}

int RowYawItem(const SDocument& doc, const SNodeView& row)
{
	const int node = row.is_jump ? row.takeoff_node : row.node;
	std::vector<SNode> nodes; BuildNodes(doc, nodes);
	if (node < 0 || node >= (int)nodes.size()) return -1;
	int found = -1;
	for (int i = nodes[node].first_item; i < nodes[node].end_item && i < (int)doc.items.size(); ++i)
		if (doc.items[i].kind == eItemFunction && doc.items[i].info.opcode == tasg::opYawAbsolute) found = i;
	return found;
}

namespace inspector_detail {

// Why a text outside Windows-1251 is shown but cannot be edited here (Cp1251Keeps).
const char* const kLossyTextReason = "Contains characters the editor cannot show; edit it in the script file";

const float kPi = ui::draw_detail::kPi;

// FALSE for an edit that would leave the document as it is (a control held still, a number
// committed unchanged): nothing is sent then, and the model's revision does not move.
inline bool EditChanges(const SDocument& doc, const SEdit& e)
{
	const bool item = e.a >= 0 && e.a < (int)doc.items.size();
	switch (e.kind)
	{
	case eEditSetValue: return !item || doc.items[e.a].info.value != e.value;
	case eEditSetZone: return !item || !doc.items[e.a].info.has_zone || tasg::FormatZoneText(doc.items[e.a].info.zone) != tasg::FormatZoneText(e.zone);
	case eEditSetItem: return !item || CanonicalToken(doc.items[e.a].info.text) != CanonicalToken(e.text);
	case eEditSetLabel:
	{
		std::vector<SNode> nodes; BuildNodes(doc, nodes);
		return e.a < 0 || e.a >= (int)nodes.size() || nodes[e.a].label != e.text;
	}
	default: return true;
	}
}

inline float Round3(float v) { return floorf(v * 1000.f + 0.5f) / 1000.f; }

inline float Wrap(float degrees)
{
	degrees = fmodf(degrees + 180.f, 360.f);
	if (degrees < 0) degrees += 360.f;
	return degrees - 180.f;
}

inline float HorizontalSpeed(const SSample& s) { return sqrtf(s.vel[0] * s.vel[0] + s.vel[2] * s.vel[2]); }

inline bool HasTick(const IEditorModel& m, int tick) { return tick >= 0 && (size_t)tick < m.SampleCount(); }

// The last item of node k that is the function opcode, or -1.
inline int LastFunction(const SDocument& doc, const SNode& n, int opcode)
{
	int found = -1;
	for (int i = n.first_item; i < n.end_item; ++i) if (doc.items[i].kind == eItemFunction && doc.items[i].info.opcode == opcode) found = i;
	return found;
}

// eEditSetValue on the item, or the function added at the end of the node.
inline SEdit FunctionEdit(int item, int node, const char* name, float value)
{
	if (item >= 0) return MakeEdit(eEditSetValue, item, 0, 0, value);
	return MakeEdit(eEditAddItem, node, -1, 0, 0.f, std::string(name) + "(" + tasg::FormatFloatShortest(value) + ")");
}

// A small square button with an icon that fires on the press and then repeats while it is held.
inline bool RepeatButton(ui::CContext& c, const ui::SRect& r, const char* name, ui::EIcon icon)
{
	using namespace ui;
	SPanelState& s = PanelState();
	const Id id = c.MakeId(name);
	bool hovered = false, held = false;
	c.Behave(id, r, hovered, held);
	bool fire = false;
	const double now = c.Input().time;
	if (c.Pressed(id)) { fire = true; s.ins_repeat_id = id; s.ins_repeat_next = now + kRepeatDelaySeconds; }
	else if (c.Active(id) && s.ins_repeat_id == id && now >= s.ins_repeat_next)
	{
		fire = true;
		s.ins_repeat_next += kRepeatSeconds;
		if (s.ins_repeat_next < now) s.ins_repeat_next = now + kRepeatSeconds;
	}
	const float hot = c.Animate(id ^ 0x5EEDu, hovered ? 1.f : 0.f, kHoverSeconds);
	CDrawList& d = c.Draw();
	d.RoundRect(r, c.Px(kRadiusField), Mix(kWidget, kWidgetHot, hot));
	if (held && hovered) d.RoundRect(r, c.Px(kRadiusField), kPressShade);
	d.Icon(icon, (r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f, c.Px(kIconSmallPx), kText);
	return fire;
}

// A button of a short text (the yaw steps): as Button, with the text inset by only kInspectorStepTextInset
// so that "+0.1" fits a quarter of the column.
inline bool StepButton(ui::CContext& c, const ui::SRect& r, const char* label)
{
	using namespace ui;
	const Id id = c.MakeId(label);
	bool hovered = false, held = false;
	const bool clicked = c.Behave(id, r, hovered, held);
	const float hot = c.Animate(id ^ 0x57E9u, hovered ? 1.f : 0.f, kHoverSeconds);
	CDrawList& d = c.Draw();
	d.RoundRect(r, c.Px(kRadiusField), Mix(kWidget, kWidgetHot, hot));
	if (held && hovered) d.RoundRect(r, c.Px(kRadiusField), kPressShade);
	Label(c, Inset(r, c.Px(kInspectorStepTextInset)), eFontSmall, kText, label, 0);
	return clicked;
}

// A small dim caption above a box: returns the box.
inline ui::SRect Captioned(ui::CContext& c, const ui::SRect& r, const char* caption)
{
	using namespace ui;
	const float h = c.Draw().LineHeight(eFontSmall);
	Label(c, MakeRect(r.x0, r.y0, Width(r), h), eFontSmall, kTextDim, caption);
	SRect box = { r.x0, r.y0 + h + c.Px(kInspectorCaptionGap), r.x1, r.y1 };
	return box;
}

inline void Stat(ui::CContext& c, const ui::SRect& r, const char* caption, const char* value)
{
	using namespace ui;
	CDrawList& d = c.Draw();
	const float h = d.LineHeight(eFontSmall);
	Label(c, MakeRect(r.x0, r.y0, Width(r), h), eFontSmall, kTextDim, caption);
	Label(c, MakeRect(r.x0, r.y0 + h, Width(r), d.LineHeight(eFontTitle)), eFontTitle, kText, value);
}

const char* const kAtZeroReason = "Already 0";      // the tooltip of a minus button at 0
const char* const kAtOneTickReason = "Already one tick";   // the tooltip of a timer's minus at one tick

// A timer's count after its minus button: a tick less, never below one tick (the timer keys and the
// pip drag floor there too); a count at one tick or below stays (the button is disabled there).
inline float CountMinusTick(float v, float step) { return v > step ? (v - step < step ? step : v - step) : v; }

const char* const kConvertToTimer = "Convert to timer";     // the Convert button of a gate (spec 11.4)
const char* const kConvertToGate = "Convert to gate";       // the Convert button of a timer, at the right of its count or of its label

// The four numbers from the path, 2 by 2, kInspectorStatGap apart, from y down; their height.
inline float PathNumbersHeight(ui::CContext& c)
{
	using namespace ui;
	const float stat_h = c.Draw().LineHeight(eFontSmall) + c.Draw().LineHeight(eFontTitle);
	return stat_h * 2 + c.Px(kInspectorStatGap);
}

inline void PathNumbers(ui::CContext& c, float x, float y, float W, const char caption[4][48], const char value[4][32])
{
	using namespace ui;
	const float stat_gap = c.Px(kInspectorStatGap);
	const float half = Snap((W - stat_gap) * 0.5f), stat_h = c.Draw().LineHeight(eFontSmall) + c.Draw().LineHeight(eFontTitle);
	for (int k = 0; k < 4; ++k)
	{
		const float x0 = x + (k % 2) * (half + stat_gap), y0 = y + (k / 2) * (stat_h + stat_gap);
		Stat(c, MakeRect(x0, y0, k % 2 ? W - half - stat_gap : half, stat_h), caption[k], value[k]);
	}
}

// The lift tokens (design 2026-11-21-tas-elevator, 9; plan Task 6).

// velH and velV are one function each whatever their comparison (the comparison picks the opcode).
inline int LiftFunction(int opcode)
{
	if (opcode == tasg::opWaitVelHBelow) return tasg::opWaitVelHAbove;
	if (opcode == tasg::opWaitVelVBelow) return tasg::opWaitVelVAbove;
	return opcode;
}

// The comparison after one click of its button: >=, <=, >, < and round again.
inline std::string NextComparison(const std::string& cmp)
{
	if (cmp == ">=") return "<=";
	if (cmp == "<=") return ">";
	if (cmp == ">") return "<";
	return ">=";
}

// The edit of a lift token whose arguments the inspector changed: changed is a copy of the item's
// token with one SLift field changed. Its canonical text (tasg::FormatLiftText) goes out as
// eEditSetItem of the wait item, unless the grammar drops it or makes it a token of another function
// (FALSE, with the grammar's reason in out_refused) or the text is the item's own canonical text
// (FALSE, out_refused empty).
inline bool LiftEdit(int wait, const tasg::STokenInfo& token, const tasg::STokenInfo& changed, std::vector<SEdit>& edits, std::string& out_refused)
{
	out_refused.clear();
	const std::string text = tasg::FormatLiftText(changed);
	const tasg::STokenInfo check = tasg::Classify(text);
	if (check.kind != tasg::eTokWait || !check.has_lift || LiftFunction(check.opcode) != LiftFunction(token.opcode))
	{
		out_refused = check.diagnostic.empty() ? std::string("the script would not keep this token") : check.diagnostic;
		return false;
	}
	if (text == tasg::FormatLiftText(token)) return false;
	edits.push_back(MakeEdit(eEditSetItem, wait, 0, 0, 0.f, text));
	return true;
}

// The comparison a click on the comparison button of a speed gate gives: from the shown comparison, the first
// of the cycle >=, <=, >, < (at most three steps) whose canonical text the grammar keeps as the same function
// (velH refuses < 0, for example). When none is kept, the next comparison of the cycle: LiftEdit then refuses
// it with the grammar's reason.
inline std::string NextAcceptedComparison(const tasg::STokenInfo& token)
{
	tasg::STokenInfo changed = token;
	std::string cmp = token.lift.cmp;
	for (int step = 0; step < 3; ++step)
	{
		cmp = NextComparison(cmp);
		changed.lift.cmp = cmp;
		const tasg::STokenInfo check = tasg::Classify(tasg::FormatLiftText(changed));
		if (check.kind == tasg::eTokWait && check.has_lift && LiftFunction(check.opcode) == LiftFunction(token.opcode)) return cmp;
	}
	return NextComparison(token.lift.cmp);
}

// A lift control drawn this frame, by its widget name (SPanelState::ins_lift_names).
inline void RecordLiftControl(const std::string& name, const ui::SRect& r)
{
	SPanelState& s = PanelState();
	s.ins_lift_names.push_back(name);
	s.ins_lift_rects.push_back(r);
}

// A key set as four toggle buttons F, B, L, R across box (names "<name> F" and so on); the mask after
// this frame's click.
inline unsigned LiftKeySet(ui::CContext& c, const ui::SRect& box, const char* name, unsigned mask)
{
	using namespace ui;
	static const char* const kKeys[4] = { "F", "B", "L", "R" };
	const float kg = c.Px(kInspectorStepGap);
	const float bw = Snap((Width(box) - kg * 3) / 4.f);
	unsigned out = mask;
	c.PushId(name);
	for (int k = 0; k < 4; ++k)
	{
		const float x0 = box.x0 + (bw + kg) * k;
		const SRect b = { x0, box.y0, k == 3 ? box.x1 : x0 + bw, box.y1 };
		RecordLiftControl(std::string(name) + " " + kKeys[k], b);
		const unsigned bit = 1u << k;
		if (ToggleButton(c, b, kKeys[k], (mask & bit) != 0, kCatKeys)) out = mask ^ bit;
	}
	c.PopId();
	return out;
}

// An optional number: an On/Off button (on_name) and the number field (name) after it. Off, the field
// is disabled and shows value, the number it starts at. Returns 1 switched on, -1 switched off, 2 a new
// value, 0 nothing; out_active: the field holds the pointer (a drag). decimals: the field's step (0 for a tick count).
inline int LiftOptional(ui::CContext& c, const ui::SRect& box, const char* name, const char* on_name, bool on, float& value, float per_px, float lo, float hi,
                        bool& out_active, int decimals = kEditDecimals)
{
	using namespace ui;
	const float tw = Snap(c.Draw().TextWidth(eFontSmall, "Off") + c.Px(kPadX) * 2);
	const SRect toggle = { box.x0, box.y0, box.x0 + tw, box.y1 };
	const SRect field = { toggle.x1 + c.Px(kInspectorStepGap), box.y0, box.x1, box.y1 };
	RecordLiftControl(on_name, toggle);
	RecordLiftControl(name, field);
	int result = 0;
	c.PushId(on_name);
	if (ToggleButton(c, toggle, on ? "On" : "Off", on, kCatTrigger)) result = on ? -1 : 1;
	c.PopId();
	if (!on) c.PushDisabled("Switch it on first");
	if (NumberField(c, field, name, value, per_px, lo, hi, decimals) && on && result == 0) result = 2;
	if (!on) c.PopDisabled();
	out_active = c.Active(c.MakeId(name));
	return result;
}

}   // namespace inspector_detail

void InspectorPanel(SFrameContext& f, const ui::SRect& r, const SDragPayload* drag)
{
	using namespace ui;
	using namespace inspector_detail;
	CContext& c = *f.c;
	SPanelState& s = PanelState();
	const SRect none = { 0, 0, 0, 0 };
	s.ins_trigger = s.ins_count_minus = s.ins_count_plus = none;
	for (int i = 0; i < 4; ++i) s.ins_yaw_step[i] = none;
	for (int i = 0; i < 10; ++i) s.ins_keys[i] = none;
	for (int i = 0; i < 8; ++i) s.ins_fields[i] = none;
	s.ins_dial = s.ins_label = s.ins_strafebot = s.ins_add_wait = s.ins_notice = s.ins_convert = none; s.ins_strafebot_shown = -1;
	for (int i = 0; i < 3; ++i) s.ins_look[i] = none;
	s.ins_chip_rects.clear(); s.ins_chip_items.clear();
	s.ins_lift_names.clear(); s.ins_lift_rects.clear();

	// The row shown: the first selected one.
	const SNodeView* row = 0;
	int row_index = -1;
	if (f.view && f.nodes && !f.view->selected_nodes.empty())
		for (size_t i = 0; i < f.nodes->size(); ++i) if ((*f.nodes)[i].node == f.view->selected_nodes[0]) { row = &(*f.nodes)[i]; row_index = (int)i; }
	bool any_drag = false;          // a number field or the dial is being dragged this frame
	std::vector<SEdit> edits;       // what the controls ask for, applied after drawing
	int convert_node = -1;          // the node whose wait the Convert button asks to convert (spec 11.4), applied after drawing
	const char* convert_on_label = 0;   // the Convert button's caption when it stands at the right of the label (no row of its own)
	bool edits_are_drag = false;

	if (row && f.model && Width(r) > 0 && Height(r) > 0)
	{
		IEditorModel& model = *f.model;
		const SDocument& doc = model.Document();
		const SInput& in = c.Input();
		CDrawList& d = c.Draw();
		const bool read_only = doc.read_only;
		std::vector<SNode> nodes; std::vector<SJump> jumps; std::vector<SNodeState> states;
		BuildNodes(doc, nodes); FindJumps(doc, nodes, jumps); DeriveStates(doc, nodes, states);
		const bool is_jump = row->is_jump && row->jump >= 0 && row->jump < (int)jumps.size();
		const int node = row->node;
		if (node < 0 || node >= (int)nodes.size()) { row = 0; }
		else
		{
			const SJump* jump = is_jump ? &jumps[row->jump] : 0;
			const int target = is_jump ? jump->node : node;                  // the node whose items the look and key controls edit
			const int own_end = OwnItemsEnd(nodes, jumps, node);
			const SNodeState state = is_jump ? states[target] : StateAtOwnEnd(doc, nodes, states, node, own_end);
			SInfoView info; model.Info(info);
			const float tick_seconds = info.tick_seconds > 0 ? info.tick_seconds : 0.01f;
			const int ambient = model.AmbientStrafebot();

			Panel(c, r);
			c.PushId("inspector", node);
			const float pad = c.Px(kInspectorPad), gap = c.Px(kInspectorGap);
			const SRect area = { r.x0 + pad, r.y0 + pad, r.x1 - pad, r.y1 - pad };
			const float small_h = d.LineHeight(eFontSmall);
			const int numbers_wait = !is_jump && node > 0 ? nodes[node].wait_item : -1;
			const int numbers_wait_op = numbers_wait >= 0 ? doc.items[numbers_wait].info.opcode : 0;
			char num_caption[4][48], num_value[4][32];        // the four numbers from the path, worked out before the content
			for (int k = 0; k < 4; ++k) { strcpy(num_value[k], "-"); num_caption[k][0] = 0; }
			const int n = (int)model.SampleCount();
			if (is_jump)
			{
				strcpy(num_caption[0], "Jump length"); strcpy(num_caption[1], "Peak speed"); strcpy(num_caption[2], "Air time"); strcpy(num_caption[3], "Speed at landing");
				const int t0 = model.TokenTick(jump->item_airborne), t1 = row->tick_landing;
				if (HasTick(model, t0) && HasTick(model, t1))
				{
					const SSample& a = model.Sample((size_t)t0); const SSample& b = model.Sample((size_t)t1);
					const float dx = b.pos[0] - a.pos[0], dz = b.pos[2] - a.pos[2];
					snprintf(num_value[0], 32, "%.3f m", sqrtf(dx * dx + dz * dz));
					snprintf(num_value[3], 32, "%.3f m/s", HorizontalSpeed(b));
				}
				if (HasTick(model, row->tick) && HasTick(model, t1))
				{
					float peak = 0;
					for (int t = row->tick; t <= t1; ++t) { const float v = HorizontalSpeed(model.Sample((size_t)t)); if (v > peak) peak = v; }
					snprintf(num_value[1], 32, "%.3f m/s", peak);
					snprintf(num_value[2], 32, "%.3f s", (t1 - row->tick) * tick_seconds);
				}
			}
			else
			{
				int prev = -1;
				for (int k = row_index - 1; k >= 0 && prev < 0; --k) if ((*f.nodes)[k].reached) prev = k;
				if (prev >= 0) snprintf(num_caption[0], 48, "Since node %d", prev + 1); else strcpy(num_caption[0], "Since the start");
				strcpy(num_caption[1], numbers_wait_op == tasg::opWaitZone ? "Speed at gate" : "Speed at trigger");
				strcpy(num_caption[2], "Next jump"); strcpy(num_caption[3], "Peak speed");
				if (row->reached && prev >= 0) snprintf(num_value[0], 32, "%.3f s", ((*f.nodes)[prev].tick < row->tick ? row->tick - (*f.nodes)[prev].tick : 0) * tick_seconds);
				if (HasTick(model, row->tick)) snprintf(num_value[1], 32, "%.3f m/s", HorizontalSpeed(model.Sample((size_t)row->tick)));
				for (size_t k = row_index + 1; k < f.nodes->size(); ++k)
				{
					const SNodeView& v = (*f.nodes)[k];
					if (!v.is_jump || v.jump < 0 || v.jump >= (int)jumps.size()) continue;
					const int t0 = model.TokenTick(jumps[v.jump].item_airborne);
					if (HasTick(model, t0) && HasTick(model, v.tick_landing))
					{
						const SSample& a = model.Sample((size_t)t0); const SSample& b = model.Sample((size_t)v.tick_landing);
						const float dx = b.pos[0] - a.pos[0], dz = b.pos[2] - a.pos[2];
						snprintf(num_value[2], 32, "%.3f m", sqrtf(dx * dx + dz * dz));
					}
					break;
				}
				if (HasTick(model, row->tick))
				{
					int end = n - 1;
					for (size_t k = row_index + 1; k < f.nodes->size(); ++k) if ((*f.nodes)[k].reached && (*f.nodes)[k].tick > row->tick) { end = (*f.nodes)[k].tick; break; }
					float peak = 0;
					for (int t = row->tick; t <= end && t < n; ++t) { const float v = HorizontalSpeed(model.Sample((size_t)t)); if (v > peak) peak = v; }
					snprintf(num_value[3], 32, "%.3f m/s", peak);
				}
			}
			// The numbers' band: the separator, a gap and the 2 by 2 numbers. When the content above it
			// (s.ins_content_h, of the last frame) and the band do not fit, the scroll view ends above the band.
			const float sep = c.Px(1) < 1 ? 1.f : c.Px(1);                       // the separator's thickness (Separator draws it so)
			const float band_h = sep + gap + PathNumbersHeight(c);
			const bool numbers_fit = s.ins_content_h + band_h <= Height(area);
			// The scroll view reaches into the panel's right padding: its bar stands there, and the
			// content keeps its width whether the bar shows or not.
			SRect view = area;
			view.x1 = r.x1;
			const float band_y = Snap(area.y1 - band_h);                       // whole pixels: the view's clip and the separator meet exactly
			if (!numbers_fit) view.y1 = band_y;
			float scroll = 0;
			const bool visible = BeginScroll(c, view, "content", numbers_fit ? s.ins_content_h + band_h : s.ins_content_h, scroll);
			const SRect inner = area;
			const float W = Width(inner);
			float y = inner.y0 - scroll;
			char buffer[160];
			if (visible)
			{
				// Heading: dot, title with the row's number, tick and seconds.
				const float head_h = c.Px(kInspectorHeaderH) > d.LineHeight(eFontTitle) ? c.Px(kInspectorHeaderH) : d.LineHeight(eFontTitle);
				const SRect head = { inner.x0, y, inner.x1, y + head_h };
				d.Circle(head.x0 + c.Px(kInspectorDotR), Snap((head.y0 + head.y1) * 0.5f), c.Px(kInspectorDotR), row->color);
				std::string title;
				Utf8ToCp1251(row->title, title);
				// The row's number as the outline shows it, dimmed, then the title ("10  Timer 100 steps":
				// the number never reads as part of the title).
				snprintf(buffer, sizeof(buffer), "%d  ", row_index + 1);
				const std::string heading = buffer;
				const std::string number = title;
				// A row without a tick, as the outline says it: "not yet" (dim) while the simulation's front
				// has not come to it, "not reached" (in the error colour) once the path stands.
				SStatusView head_status; model.Status(head_status);
				const bool not_yet = head_status.status == eStatusSimulating;
				if (row->reached && row->tick >= 0) snprintf(buffer, sizeof(buffer), "tick %d \xB7 %.3f s", row->tick, row->tick * tick_seconds);
				else snprintf(buffer, sizeof(buffer), not_yet ? "not yet" : "not reached");
				const float text_x = head.x0 + c.Px(kInspectorDotR) * 2 + c.Px(kInspectorDotGap);
				const float title_w = d.TextWidth(eFontTitle, heading.c_str()) + d.TextWidth(eFontTitle, number.c_str()), tick_w = d.TextWidth(eFontSmall, buffer);
				const bool tick_fits = text_x + title_w + c.Px(kInspectorDotGap) + tick_w <= head.x1;
				// Both on one base line.
				const float base = Snap((head.y0 + head.y1) * 0.5f + d.LineHeight(eFontTitle) * (kAscentRatio - 0.5f));
				const float after_number = d.Text(eFontTitle, text_x, base - Snap(d.LineHeight(eFontTitle) * kAscentRatio), kTextDim, heading.c_str());
				d.Text(eFontTitle, after_number, base - Snap(d.LineHeight(eFontTitle) * kAscentRatio), kText, number.c_str());
				if (tick_fits) d.Text(eFontSmall, head.x1 - tick_w, base - Snap(small_h * kAscentRatio), row->reached || not_yet ? kTextDim : kError, buffer);
				y = head.y1 + gap;
				SRect trigger = head;

				if (read_only)
				{
					std::string reason;
					Utf8ToCp1251(doc.read_only_reason.empty() ? std::string("The script is read-only") : "Read-only: " + doc.read_only_reason, reason);
					// Up to two lines, broken at a space; the whole reason is the banner's tooltip.
					const float text_x0 = inner.x0 + c.Px(kPadX) * 2, text_w = W - c.Px(kPadX) * 2.5f;
					std::string first = reason, second;
					if (d.TextWidth(eFontSmall, reason.c_str()) > text_w)
					{
						size_t cut = std::string::npos;
						for (size_t k = reason.find(' '); k != std::string::npos; k = reason.find(' ', k + 1))
							if (d.TextWidth(eFontSmall, reason.c_str(), reason.c_str() + k) <= text_w) cut = k; else break;
						if (cut != std::string::npos) { first = reason.substr(0, cut); second = reason.substr(cut + 1); }
					}
					const float line_h = c.Px(kInspectorBannerLineH), lines = second.empty() ? 1.f : 2.f;
					float banner_h = line_h * lines + (c.Px(kInspectorBannerH) - line_h);
					const SRect banner = { inner.x0, y, inner.x1, y + banner_h };
					d.RoundRect(banner, c.Px(kRadiusField), WithAlpha(kWarning, kChipFill));
					d.Icon(eIconLock, banner.x0 + c.Px(kPadX), (banner.y0 + banner.y1) * 0.5f, c.Px(kIconSmallPx), kWarning);
					const float text_y = Snap((banner.y0 + banner.y1 - line_h * lines) * 0.5f);
					Label(c, MakeRect(text_x0, text_y, text_w, line_h), eFontSmall, kWarning, first.c_str());
					if (!second.empty()) Label(c, MakeRect(text_x0, text_y + line_h, text_w, line_h), eFontSmall, kWarning, second.c_str());
					if (c.PointerIn(banner)) c.RequestTooltip(reason.c_str());
					y = banner.y1 + gap;
				}
				// The node in force at the first unvouched tick names the reason (spec W6, plan 3 Task 24):
				// its stretch runs from its tick to the next reached row's.
				{
					SStatusView status; model.Status(status);
					if (status.unvouched_from != UINT_MAX && !status.unvouched_reason.empty() && row->reached && row->tick >= 0 && (unsigned)row->tick <= status.unvouched_from)
					{
						unsigned stretch_end = UINT_MAX;
						for (size_t k = (size_t)row_index + 1; k < f.nodes->size(); ++k)
							if ((*f.nodes)[k].reached && (*f.nodes)[k].tick > row->tick) { stretch_end = (unsigned)(*f.nodes)[k].tick; break; }
						if (status.unvouched_from < stretch_end)
						{
							std::string notice;
							Utf8ToCp1251("Unvouched from here: " + status.unvouched_reason, notice);
							const float line_h = c.Px(kInspectorBannerLineH);
							const SRect banner = { inner.x0, y, inner.x1, y + line_h + (c.Px(kInspectorBannerH) - line_h) };
							d.RoundRect(banner, c.Px(kRadiusField), WithAlpha(kWarning, kChipFill));
							d.Icon(eIconWarning, banner.x0 + c.Px(kPadX), (banner.y0 + banner.y1) * 0.5f, c.Px(kIconSmallPx), kWarning);
							const float text_x0 = inner.x0 + c.Px(kPadX) * 2, text_w = W - c.Px(kPadX) * 2.5f;
							Label(c, MakeRect(text_x0, Snap((banner.y0 + banner.y1 - line_h) * 0.5f), text_w, line_h), eFontSmall, kWarning, notice.c_str());
							if (c.PointerIn(banner)) c.RequestTooltip(notice.c_str());
							s.ins_notice = banner;
							y = banner.y1 + gap;
						}
					}
				}
				// A read-only document: every control below is disabled (dimmed, no press, no focus, the
				// reason as its tooltip), so nothing can ask for an edit.
				std::string disabled_reason;
				if (read_only)
				{
					Utf8ToCp1251(doc.read_only_reason.empty() ? std::string("The script is read-only") : "Read-only: " + doc.read_only_reason, disabled_reason);
					c.PushDisabled(disabled_reason.c_str());
				}

				// The trigger's fields.
				// Rows are as high as their grown widgets (TextRowHeightAtLeast, ButtonHeightAtLeast), so that
				// grown widgets never meet their neighbours or their captions.
				const float field_h = TextRowHeightAtLeast(c, c.Px(kFieldH), eFontSmall), grid_gap = c.Px(kInspectorGridGap);
				const float captioned_h = small_h + c.Px(kInspectorCaptionGap) + field_h;
				const int wait = !is_jump && node > 0 ? nodes[node].wait_item : -1;
				const int wait_op = wait >= 0 ? doc.items[wait].info.opcode : 0;
				if (wait >= 0 && wait_op == tasg::opWaitZone && doc.items[wait].info.has_zone)
				{
					const tasg::SZone zone = doc.items[wait].info.zone;
					static const char* const kCaptions[8] = { "x", "y", "z", "length", "height", "gate yaw", "width", "pitch" };
					// The widgets' names: the gate's pitch is not the look's "pitch" field further down, which is shown
					// beside it on every gate since Task 22 of plan 2 (one id for both: a click on the one ended the other).
					static const char* const kNames[8] = { "x", "y", "z", "length", "height", "gate yaw", "width", "gate pitch" };
					// Length, height and width are the gate's full sizes; the zone stores half extents.
					float values[8] = { zone.center.x, zone.center.y, zone.center.z, zone.extents.x * 2, zone.extents.y * 2, zone.yaw_deg, zone.extents.z * 2, zone.pitch_deg };
					const float M = kInspectorMetresPerPx, D = kInspectorDegreesPerPx, P = kInspectorPositionMax, E0 = kInspectorExtentMin, E1 = kInspectorExtentMax;
					const float drag_per_px[8] = { M, M, M, M, M, D, M, D };
					const float lo[8] = { -P, -P, -P, E0 * 2, E0 * 2, -180, E0 * 2, -kInspectorPitchMax }, hi[8] = { P, P, P, E1 * 2, E1 * 2, 180, E1 * 2, kInspectorPitchMax };
					const int decimals[8] = { kEditDecimals, kEditDecimals, kEditDecimals, kEditDecimals, kEditDecimals, kEditDecimals, kEditDecimals, kEditDecimals };
					const float cell_w = Snap((W - grid_gap * 2) / 3.f);
					// All eight for every gate: the pitch has no handle in the world, and a field decided by the
					// value it edits would vanish under the pointer during its own drag.
					const int count = 8;
					for (int k = 0; k < count; ++k)
					{
						const int col = k % 3, line = k / 3;
						const float x0 = inner.x0 + (cell_w + grid_gap) * col;
						const SRect cell = { x0, y + (captioned_h + grid_gap) * line, col == 2 ? inner.x1 : x0 + cell_w, y + (captioned_h + grid_gap) * line + captioned_h };
						const SRect box = Captioned(c, cell, kCaptions[k]);
						s.ins_fields[k] = box;
						const Id id = c.MakeId(kNames[k]);
						float v = values[k];
						const bool changed = NumberField(c, box, kNames[k], v, drag_per_px[k], lo[k], hi[k], decimals[k]);
						if (c.Active(id)) any_drag = true;
						if (changed)
						{
							v = SnapToStep(v, decimals[k]);            // the decimals the field shows (Task 16)
							tasg::SZone z = zone;
							switch (k)
							{
							case 0: z.center.x = v; break; case 1: z.center.y = v; break; case 2: z.center.z = v; break;
							case 3: z.extents.x = v * 0.5f; break; case 4: z.extents.y = v * 0.5f; break; case 5: z.yaw_deg = v; break;
							case 6: z.extents.z = v * 0.5f; break; default: z.pitch_deg = v; break;
							}
							tasg::FinalizeZone(z);
							SEdit e = MakeEdit(eEditSetZone, wait);
							e.zone = z;
							edits.push_back(e);
							if (c.Active(id)) edits_are_drag = true;
						}
					}
					const int lines = (count + 2) / 3;
					y += captioned_h * lines + grid_gap * (lines - 1);
					// Convert (spec 11.4): the gate becomes a timer that resolves on the gate's tick. The button
					// takes no row of its own (with all eight fields the gate would not fit its panel at 1080):
					// it stands at the right of the label, further down.
					convert_on_label = kConvertToTimer;
					trigger.y1 = y;
					y += gap;
				}
				else if (wait >= 0 && (wait_op == tasg::opWaitPH || wait_op == tasg::opWaitMS || wait_op == tasg::opWaitLoadingStage))
				{
					const float bh = field_h;
					const char* unit = wait_op == tasg::opWaitPH ? "steps" : wait_op == tasg::opWaitMS ? "ms" : "stage";
					Label(c, MakeRect(inner.x0, y, W, bh), eFontSmall, kTextDim, "Count");
					const float count_x = inner.x0 + Snap(d.TextWidth(eFontSmall, "Count")) + grid_gap * 2;
					const SRect minus = { count_x, y, count_x + bh, y + bh };
					const SRect field = { minus.x1 + c.Px(kInspectorStepGap), y, minus.x1 + c.Px(kInspectorStepGap) + c.Px(kInspectorCountFieldW), y + bh };
					const SRect plus = { field.x1 + c.Px(kInspectorStepGap), y, field.x1 + c.Px(kInspectorStepGap) + bh, y + bh };
					s.ins_count_minus = minus; s.ins_count_plus = plus;
					float v = doc.items[wait].info.value;
					const float before = v;
					// At 0 minus has nothing to take, and a timer stops at one tick: disabled, with the reason as its tooltip.
					const float step = TimerTickCount(model, wait_op);     // a tick: spec 11.4, as the timer keys and the pip
					const bool timer = wait_op == tasg::opWaitPH || wait_op == tasg::opWaitMS;
					const bool at_zero = v < 1, at_floor = !at_zero && timer && v <= step;
					if (at_zero || at_floor) c.PushDisabled(at_zero ? kAtZeroReason : kAtOneTickReason);
					if (RepeatButton(c, minus, "count minus", eIconMinus) && v >= 1) v = timer ? CountMinusTick(v, step) : v > step ? v - step : 0.f;
					if (at_zero || at_floor) c.PopDisabled();
					const Id id = c.MakeId("count");
					bool dragged = false;
					if (NumberField(c, field, "count", v, kInspectorCountPerPx, 0, kInspectorCountMax, 0)) dragged = c.Active(id);
					if (c.Active(id)) any_drag = true;
					if (RepeatButton(c, plus, "count plus", eIconPlus)) v += step;
					// Holding minus or plus is one undo step, as a drag is.
					const bool repeating = c.Active(c.MakeId("count minus")) || c.Active(c.MakeId("count plus"));
					if (repeating) { any_drag = true; dragged = true; }
					// Convert (spec 11.4): a timer becomes a gate where the actor is on its tick; at the row's right
					// when the unit keeps its room beside it, else at the right of the label further down (never
					// on a row of its own: the inspector keeps the height it had before the button).
					float unit_x1 = inner.x1;
					if (wait_op != tasg::opWaitLoadingStage)
					{
						const float cw = Snap(d.TextWidth(eFontSmall, kConvertToGate) + c.Px(kPadX) * 4);
						const SRect convert = MakeRect(inner.x1 - cw, y, cw, bh);
						if (convert.x0 - grid_gap * 2 - plus.x1 >= ceilf(d.TextWidth(eFontSmall, unit)))
						{
							unit_x1 = convert.x0 - grid_gap;
							s.ins_convert = convert;
							if (Button(c, convert, kConvertToGate, kWidget, kText)) convert_node = node;
						}
						else convert_on_label = kConvertToGate;
					}
					Label(c, MakeRect(plus.x1 + grid_gap, y, unit_x1 - plus.x1 - grid_gap, bh), eFontSmall, kTextDim, unit);
					if (v != before) { edits.push_back(MakeEdit(eEditSetValue, wait, 0, 0, v)); if (dragged) edits_are_drag = true; }
					y += bh;
					trigger.y1 = y;
					y += gap;
				}
				else if (wait >= 0 && wait_op == tasg::opWaitLevelChange)
				{
					// The answer to the change-level box (design 2026-11-24-tas-levelchange-gate): one two-state
					// button, Yes or No, which flips the value; the edit is the plain number of the wait.
					const float bh = ButtonHeightAtLeast(c, field_h);
					const bool yes = doc.items[wait].info.value != 0.f;
					const SRect answer = Captioned(c, MakeRect(inner.x0, y, W, small_h + c.Px(kInspectorCaptionGap) + bh), "answer");
					RecordLiftControl("level change answer", answer);
					c.PushId("level change answer");
					if (Button(c, answer, yes ? "Yes" : "No", kWidget, kText)) edits.push_back(MakeEdit(eEditSetValue, wait, 0, 0, yes ? 0.f : 1.f));
					c.PopId();
					y += small_h + c.Px(kInspectorCaptionGap) + bh;
					trigger.y1 = y;
					y += gap;
				}
				else if (wait >= 0 && doc.items[wait].info.has_lift && wait_op != tasg::opWaitLiftExit)
				{
					// A lift token (design 2026-11-21-tas-elevator, 9): its arguments in captioned cells as the gate's
					// fields have them, in at most four lines (the primer's start y and liftaccel's ceiling y have a line of their own). Every change is the token's canonical text,
					// sent as eEditSetItem of the wait item; a text the grammar would drop is not sent (the field shows
					// the document's value again).
					const tasg::STokenInfo& token = doc.items[wait].info;
					const tasg::SLift& lift = token.lift;
					const float lift_h = ButtonHeightAtLeast(c, field_h);
					const float cell_h = small_h + c.Px(kInspectorCaptionGap) + lift_h;
					// Line by line: the whole width (a key set: its four buttons need the room) or two halves.
					const float half = Snap((W - grid_gap) * 0.5f);
					SRect full[4], left[4], right[4];
					for (int k = 0; k < 4; ++k)
					{
						const float y0 = y + (cell_h + grid_gap) * k;
						full[k] = MakeRect(inner.x0, y0, W, cell_h);
						left[k] = MakeRect(inner.x0, y0, half, cell_h);
						right[k] = MakeRect(inner.x0 + half + grid_gap, y0, inner.x1 - (inner.x0 + half + grid_gap), cell_h);
					}
					const float M = kInspectorMetresPerPx, P = kInspectorPositionMax;
					tasg::STokenInfo changed = token;
					bool asked = false, dragged = false;
					int lines = 1;
					if (wait_op >= tasg::opWaitVelHAbove && wait_op <= tasg::opWaitVelVBelow)
					{
						const SRect op_box = Captioned(c, left[0], "comparison");
						RecordLiftControl("lift op", op_box);
						c.PushId("lift op");
						if (Button(c, op_box, lift.cmp.c_str(), kWidget, kText))
						{
							changed.lift.cmp = NextAcceptedComparison(token);
							asked = true;
						}
						c.PopId();
						const SRect value_box = Captioned(c, right[0], "value m/s");
						RecordLiftControl("lift value", value_box);
						float v = lift.value;
						const bool horizontal = wait_op <= tasg::opWaitVelHBelow;      // velH: no speed below 0
						if (NumberField(c, value_box, "lift value", v, kInspectorSpeedPerPx, horizontal ? 0.f : -kInspectorSpeedMax, kInspectorSpeedMax, kEditDecimals))
						{ changed.lift.value = SnapToStep(v, kEditDecimals); asked = true; }
						if (c.Active(c.MakeId("lift value"))) dragged = true;
					}
					else if (wait_op == tasg::opWaitLiftTurn)
					{
						// liftturn (design 2026-12-04-tas-elevator-optimizations, 11): the yaw, and the optional key= as an
						// On/Off switch with its key set on the next line (switched on, it starts at back).
						const SRect yaw_box = Captioned(c, left[0], "yaw deg");
						RecordLiftControl("lift yaw", yaw_box);
						float yaw = lift.target;
						if (NumberField(c, yaw_box, "lift yaw", yaw, kInspectorDegreesPerPx, -360.f, 360.f, kEditDecimals)) { changed.lift.target = SnapToStep(yaw, kEditDecimals); asked = true; }
						if (c.Active(c.MakeId("lift yaw"))) dragged = true;
						const bool key_on = lift.turn_key != 0;
						const SRect on_box = Captioned(c, right[0], "key");
						RecordLiftControl("lift turn key on", on_box);
						c.PushId("lift turn key on");
						if (ToggleButton(c, on_box, key_on ? "On" : "Off", key_on, kCatTrigger))
						{
							changed.lift.turn_key = key_on ? 0u : 2u;     // back (SLift's key masks)
							asked = true;
						}
						c.PopId();
						if (!key_on) c.PushDisabled("Switch it on first");
						const unsigned turn_key = LiftKeySet(c, Captioned(c, full[1], "turn key"), "lift turn key", lift.turn_key);
						if (!key_on) c.PopDisabled();
						if (key_on && turn_key != lift.turn_key) { changed.lift.turn_key = turn_key; asked = true; }
						lines = 2;
					}
					else
					{
						const unsigned key = LiftKeySet(c, Captioned(c, full[0], "key"), "lift key", lift.key);
						if (key != lift.key) { changed.lift.key = key; asked = true; }
						if (wait_op == tasg::opLiftPrimer || wait_op == tasg::opLiftPrimerFast)
						{
							// Both primers (design 2026-12-04-tas-elevator-optimizations, 11): an edit keeps the function
							// (LiftEdit refuses a text of another one). liftprimerfast's lead is optional (off: the predicted
							// release; switched on, it starts at 18); liftprimer's lead 0 is not written.
							const bool fast = wait_op == tasg::opLiftPrimerFast;
							const unsigned opposite = LiftKeySet(c, Captioned(c, full[1], "opposite"), "lift opposite", lift.opposite);
							if (opposite != lift.opposite) { changed.lift.opposite = opposite; asked = true; }
							if (fast)
							{
								bool lead_active = false;
								float lead_v = lift.has_lead ? (float)lift.lead : 18.f;
								const int lead_r = LiftOptional(c, Captioned(c, left[2], "lead ticks"), "lift lead", "lift lead on", lift.has_lead, lead_v, kInspectorCountPerPx, 0, 100,
								                                lead_active, 0);
								if (lead_active) dragged = true;
								if (lead_r == 1) { changed.lift.has_lead = true; changed.lift.lead = 18; asked = true; }
								else if (lead_r == -1) { changed.lift.has_lead = false; changed.lift.lead = 0; asked = true; }
								else if (lead_r == 2) { changed.lift.lead = (int)floorf(lead_v + 0.5f); asked = true; }
							}
							static const char* const kNames[2] = { "lift lead", "lift extra" };
							static const char* const kCaptions[2] = { "lead ticks", "extra ticks" };
							for (int k = fast ? 1 : 0; k < 2; ++k)
							{
								const SRect box = Captioned(c, k == 0 ? left[2] : right[2], kCaptions[k]);
								RecordLiftControl(kNames[k], box);
								float v = (float)(k == 0 ? lift.lead : lift.extra);
								if (NumberField(c, box, kNames[k], v, kInspectorCountPerPx, 0, 100, 0))
								{
									(k == 0 ? changed.lift.lead : changed.lift.extra) = (int)floorf(v + 0.5f);
									asked = true;
								}
								if (c.Active(c.MakeId(kNames[k]))) dragged = true;
							}
							// start y (ruling S-61): off, no start= (the apex); switched on, it starts at 0.
							bool active = false;
							float start_y = lift.has_start ? lift.start_y : 0.f;
							const int start_r = LiftOptional(c, Captioned(c, left[3], "start y"), "lift start", "lift start on", lift.has_start, start_y, M, -P, P, active);
							if (active) dragged = true;
							if (start_r == 1) { changed.lift.has_start = true; changed.lift.start_y = 0.f; asked = true; }
							else if (start_r == -1) { changed.lift.has_start = false; asked = true; }
							else if (start_r == 2) { changed.lift.start_y = SnapToStep(start_y, kEditDecimals); asked = true; }
							lines = 4;
						}
						else if (wait_op == tasg::opLiftBounce)
						{
							// The count's field goes down to 0 so that a 0 reaches the grammar, which refuses it (1 to 500).
							const SRect count_box = Captioned(c, left[1], "count");
							RecordLiftControl("lift count", count_box);
							float count_v = (float)lift.count;
							if (NumberField(c, count_box, "lift count", count_v, kInspectorCountPerPx, 0, 500, 0)) { changed.lift.count = (int)floorf(count_v + 0.5f); asked = true; }
							if (c.Active(c.MakeId("lift count"))) dragged = true;
							// ceiling y (ruling S-73): off, no ceiling=; switched on, it starts at 0.
							bool ceiling_active = false;
							float ceiling_y = lift.has_ceiling ? lift.ceiling : 0.f;
							const int ceiling_r = LiftOptional(c, Captioned(c, right[1], "ceiling y"), "lift ceiling", "lift ceiling on", lift.has_ceiling, ceiling_y, M, -P, P, ceiling_active);
							if (ceiling_active) dragged = true;
							if (ceiling_r == 1) { changed.lift.has_ceiling = true; changed.lift.ceiling = 0.f; asked = true; }
							else if (ceiling_r == -1) { changed.lift.has_ceiling = false; asked = true; }
							else if (ceiling_r == 2) { changed.lift.ceiling = SnapToStep(ceiling_y, kEditDecimals); asked = true; }
							static const char* const kNames[2] = { "lift up", "lift down" };
							static const char* const kCaptions[2] = { "up m", "down m" };
							for (int k = 0; k < 2; ++k)
							{
								const SRect box = Captioned(c, k == 0 ? left[2] : right[2], kCaptions[k]);
								RecordLiftControl(kNames[k], box);
								float v = k == 0 ? lift.up : lift.down;
								if (NumberField(c, box, kNames[k], v, M, 0, P, kEditDecimals))
								{
									(k == 0 ? changed.lift.up : changed.lift.down) = SnapToStep(v, kEditDecimals);
									asked = true;
								}
								if (c.Active(c.MakeId(kNames[k]))) dragged = true;
							}
							lines = 3;
						}
						else if (wait_op == tasg::opWaitLiftAccel)
						{
							const SRect target_box = Captioned(c, left[1], lift.has_lazy ? "lazy height y" : "target y");
							RecordLiftControl("lift target", target_box);
							float target_y = lift.target;
							if (NumberField(c, target_box, "lift target", target_y, M, -P, P, kEditDecimals)) { changed.lift.target = SnapToStep(target_y, kEditDecimals); asked = true; }
							if (c.Active(c.MakeId("lift target"))) dragged = true;
							// floor, cap and final: off, the argument is not written (final off: the chain rule). Switched on,
							// floor and final start at the target, cap at 0.
							bool active = false;
							float floor_y = lift.has_floor ? lift.floor : lift.target;
							const int floor_r = LiftOptional(c, Captioned(c, right[1], "floor y"), "lift floor", "lift floor on", lift.has_floor, floor_y, M, -P, P, active);
							if (active) dragged = true;
							if (floor_r == 1) { changed.lift.has_floor = true; changed.lift.floor = lift.target; asked = true; }
							else if (floor_r == -1) { changed.lift.has_floor = false; asked = true; }
							else if (floor_r == 2) { changed.lift.floor = SnapToStep(floor_y, kEditDecimals); asked = true; }
							float cap = lift.has_cap ? lift.cap : 0.f;
							const int cap_r = LiftOptional(c, Captioned(c, left[2], "cap m/s"), "lift cap", "lift cap on", lift.has_cap, cap, kInspectorSpeedPerPx, 0, kInspectorSpeedMax, active);
							if (active) dragged = true;
							if (cap_r == 1) { changed.lift.has_cap = true; changed.lift.cap = 0.f; asked = true; }
							else if (cap_r == -1) { changed.lift.has_cap = false; asked = true; }
							else if (cap_r == 2) { changed.lift.cap = SnapToStep(cap, kEditDecimals); asked = true; }
							float final_y = lift.has_final ? lift.final_y : lift.target;
							const int final_r = LiftOptional(c, Captioned(c, right[2], "final y"), "lift final", "lift final on", lift.has_final, final_y, M, -P, P, active);
							if (active) dragged = true;
							if (final_r == 1) { changed.lift.has_final = true; changed.lift.final_y = lift.target; asked = true; }
							else if (final_r == -1) { changed.lift.has_final = false; asked = true; }
							else if (final_r == 2) { changed.lift.final_y = SnapToStep(final_y, kEditDecimals); asked = true; }
							// ceiling y (ruling S-73) in a line of its own: switched on, it starts at the target.
							float ceiling_y = lift.has_ceiling ? lift.ceiling : lift.target;
							const int ceiling_r = LiftOptional(c, Captioned(c, left[3], "ceiling y"), "lift ceiling", "lift ceiling on", lift.has_ceiling, ceiling_y, M, -P, P, active);
							if (active) dragged = true;
							if (ceiling_r == 1) { changed.lift.has_ceiling = true; changed.lift.ceiling = lift.target; asked = true; }
							else if (ceiling_r == -1) { changed.lift.has_ceiling = false; asked = true; }
							else if (ceiling_r == 2) { changed.lift.ceiling = SnapToStep(ceiling_y, kEditDecimals); asked = true; }
							// lazy (design 2026-12-04-tas-elevator-optimizations, 11) in the free cell beside the ceiling: on,
							// the target is written as lazyheight=; off, as the plain target again.
							const SRect lazy_box = Captioned(c, right[3], "lazy");
							RecordLiftControl("lift lazy", lazy_box);
							c.PushId("lift lazy");
							if (ToggleButton(c, lazy_box, lift.has_lazy ? "On" : "Off", lift.has_lazy, kCatTrigger)) { changed.lift.has_lazy = !lift.has_lazy; asked = true; }
							c.PopId();
							lines = 4;
						}
					}
					if (dragged) any_drag = true;
					if (asked)
					{
						std::string refused;
						if (LiftEdit(wait, token, changed, edits, refused)) { if (dragged) edits_are_drag = true; }
						else if (!refused.empty() && !dragged) PanelToast(f, "Not changed: " + refused, 3);
					}
					y += cell_h * lines + grid_gap * (lines - 1);
					trigger.y1 = y;
					y += gap;
				}
				else if (is_jump)
				{
					const float bh = ButtonHeightAtLeast(c, field_h);
					const float right = inner.x1;
					// The caption takes the room left of the controls (cut with an ellipsis when short).
					const float controls_w = jump->item_wait_after >= 0 ? bh * 2 + c.Px(kInspectorStepGap) * 2 + c.Px(kInspectorCountFieldW) : c.Px(kInspectorAddWaitW);
					Label(c, MakeRect(inner.x0, y, W - controls_w - grid_gap, bh), eFontSmall, kTextDim, "Ticks after landing");
					if (jump->item_wait_after >= 0)
					{
						const int item = jump->item_wait_after;
						const SRect plus = { right - bh, y, right, y + bh };
						const SRect field = { plus.x0 - c.Px(kInspectorStepGap) - c.Px(kInspectorCountFieldW), y, plus.x0 - c.Px(kInspectorStepGap), y + bh };
						const SRect minus = { field.x0 - c.Px(kInspectorStepGap) - bh, y, field.x0 - c.Px(kInspectorStepGap), y + bh };
						s.ins_count_minus = minus; s.ins_count_plus = plus;
						float v = doc.items[item].info.value;
						const float before = v;
						const float step = TimerTickCount(model, doc.items[item].info.opcode);
						const bool at_zero = v < 1, at_floor = !at_zero && v <= step;
						if (at_zero || at_floor) c.PushDisabled(at_zero ? kAtZeroReason : kAtOneTickReason);
						if (RepeatButton(c, minus, "wait minus", eIconMinus) && v >= 1) v = CountMinusTick(v, step);
						if (at_zero || at_floor) c.PopDisabled();
						const Id id = c.MakeId("wait after");
						bool dragged = false;
						if (NumberField(c, field, "wait after", v, kInspectorCountPerPx, 0, kInspectorCountMax, 0)) dragged = c.Active(id);
						if (c.Active(id)) any_drag = true;
						if (RepeatButton(c, plus, "wait plus", eIconPlus)) v += step;
						if (c.Active(c.MakeId("wait minus")) || c.Active(c.MakeId("wait plus"))) { any_drag = true; dragged = true; }
						if (v != before) { edits.push_back(MakeEdit(eEditSetValue, item, 0, 0, v)); if (dragged) edits_are_drag = true; }
					}
					else
					{
						const SRect add = { right - c.Px(kInspectorAddWaitW), y, right, y + bh };
						s.ins_add_wait = add;
						if (Button(c, add, "add wait")) edits.push_back(MakeEdit(eEditInsertNode, node, 0, 0, 0.f, "waitPH(4)"));
					}
					y += bh + gap;
				}
				if (!is_jump && node > 0) s.ins_trigger = trigger;

				// Separator, then the items as chips.
				Separator(c, MakeRect(inner.x0, y, W, 1));
				y += 1 + gap;
				std::vector<int> items;
				int first_landing = 0;
				ViewItems(model, *row, items, &first_landing);
				if (s.ins_edit_item >= 0 && s.ins_edit_revision != model.DocumentRevision()) s.ins_edit_item = -1;   // the document changed under the field
				bool edit_shown = false;
				for (size_t k = 0; k < items.size(); ++k) if (items[k] == s.ins_edit_item) edit_shown = true;
				if (!edit_shown) s.ins_edit_item = -1;
				const float chip_h = TextRowHeightAtLeast(c, c.Px(kChipH), eFontSmall), chip_gap = c.Px(kInspectorChipGap);
				for (int list = 0; list < (is_jump ? 2 : 1); ++list)
				{
					const char* caption = is_jump ? (list == 0 ? "At take-off" : "On landing") : node == 0 ? "At the start" : "When it triggers";   // the start has no trigger
					const int from = is_jump && list == 1 ? first_landing : 0, to = is_jump && list == 0 ? first_landing : (int)items.size();
					if (from >= to)
					{
						// An empty list is one line: its caption with "nothing" after it.
						Caption(c, MakeRect(inner.x0, y, W, small_h), caption);
						float cap_w = grid_gap * 2;
						for (const char* p = caption; *p; ++p) { const char ch = (char)toupper((unsigned char)*p); cap_w += d.TextWidth(eFontSmall, &ch, &ch + 1) + c.Px(kLetterSpacing); }
						cap_w = Snap(cap_w);
						Label(c, MakeRect(inner.x0 + cap_w, y, W - cap_w, small_h), eFontSmall, kTextOff, "nothing");
						// The row of its first chip is reserved: a value committed on the row adds that chip
						// without moving the controls below it (the play test's P17).
						y += small_h + chip_gap + chip_h + gap;
						continue;
					}
					Caption(c, MakeRect(inner.x0, y, W, small_h), caption);
					y += small_h + chip_gap;
					float x = inner.x0;
					int drop_before = -1; float drop_x = 0, drop_y = 0;
					for (int k = from; k < to; ++k)
					{
						const SItem& item = doc.items[items[k]];
						std::string text;
						Utf8ToCp1251(ItemChipText(item), text);
						const bool editing = s.ins_edit_item == items[k];
						if (editing)
						{
							// Free text (spec 11.3): the chip is a text field holding the token, a line of its own.
							if (x > inner.x0) { x = inner.x0; y += chip_h + chip_gap; }
							const SRect field = { inner.x0, y, inner.x1, y + chip_h };
							c.PushId("chip", items[k]);
							const Id field_id = c.MakeId("edit");
							if (s.ins_edit_focus) { c.SetFocus(field_id); s.ins_edit_focus = false; }
							else if (!c.Focused(field_id)) s.ins_edit_item = -1;               // Esc, or the focus went elsewhere
							std::string value = s.ins_edit_text;
							std::string shown;
							Utf8ToCp1251(item.info.text, shown);
							const bool committed = TextField(c, field, "edit", value, 200) && s.ins_edit_item >= 0;
							if (committed && value == shown) s.ins_edit_item = -1;                   // committed as shown: nothing is sent
							else if (committed)
							{
								std::string token;
								Cp1251ToUtf8(value, token);
								std::vector<SEdit> one(1, MakeEdit(eEditSetItem, items[k], 0, 0, 0.f, token));
								if (!EditChanges(doc, one[0]) || ApplyPanelEdits(f, one)) s.ins_edit_item = -1;
								else { s.ins_edit_text = value; s.ins_edit_focus = true; }            // refused: the toast says why, the field stays open
							}
							c.PopId();
							s.ins_chip_rects.push_back(field); s.ins_chip_items.push_back(items[k]);
							y += chip_h + chip_gap;
							continue;
						}
						float w = Snap(d.TextWidth(eFontSmall, text.c_str()) + c.Px(kChipPadX) + c.Px(kChipCloseW) + c.Px(kChipCloseGap));
						if (w > W) w = W;
						if (x > inner.x0 && x + w > inner.x1) { x = inner.x0; y += chip_h + chip_gap; }
						const SRect chip = { x, y, x + w, y + chip_h };
						s.ins_chip_rects.push_back(chip); s.ins_chip_items.push_back(items[k]);
						c.PushId("chip", items[k]);
						const Id body = c.MakeId(text.c_str());
						bool remove = false;
						const bool keeps = Cp1251Keeps(item.info.text);                         // a lossy token never opens: it would be written back changed
						const bool lossy_text = ItemIsFreeText(item) && !keeps;                  // drawn faded: it cannot be edited here
						const bool clicked = RemovableChip(c, chip, text.c_str(), ItemColor(item), remove, lossy_text ? kDisabledFade : 1.f);
						if (c.Pressed(body)) { s.ins_chip_down = true; s.ins_chip_item = items[k]; s.ins_chip_x = c.PressX(); s.ins_chip_y = c.PressY(); s.ins_chip_moved = false; }
						if (clicked && !s.ins_chip_moved && ItemIsFreeText(item) && !read_only && keeps)
						{
							s.ins_edit_item = items[k];
							Utf8ToCp1251(item.info.text, s.ins_edit_text);
							s.ins_edit_revision = model.DocumentRevision();
							s.ins_edit_focus = true;
						}
						else if (ItemIsFreeText(item) && c.Hot(body)) c.RequestTooltip(keeps ? "Click to write it" : kLossyTextReason);
						c.PopId();
						if (remove) edits.push_back(MakeEdit(eEditDeleteItem, items[k]));
						// Where a dragged chip of this list would go.
						if (s.ins_chip_down && s.ins_chip_moved && in.mouse_valid && in.mouse_y >= chip.y0 && in.mouse_y < chip.y1 && in.mouse_x >= chip.x0 - chip_gap && in.mouse_x < chip.x1)
						{
							const bool after = in.mouse_x >= (chip.x0 + chip.x1) * 0.5f;
							drop_before = after ? k + 1 : k; drop_x = after ? chip.x1 + chip_gap * 0.5f : chip.x0 - chip_gap * 0.5f; drop_y = chip.y0;
						}
						x += w + chip_gap;
					}
					y += chip_h;
					// Reordering inside the list: eEditMoveItem in the node that holds the list's items.
					bool dragged_here = false;
					for (int k = from; k < to; ++k) if (items[k] == s.ins_chip_item) dragged_here = true;
					if (s.ins_chip_down && dragged_here)
					{
						const float dx = in.mouse_x - s.ins_chip_x, dy = in.mouse_y - s.ins_chip_y, least = c.Px(kInspectorChipDragStart);
						if (in.mouse_valid && dx * dx + dy * dy > least * least) s.ins_chip_moved = true;
						if (drop_before >= 0 && !in.released[0])
						{
							const float line = c.Px(kInspectorDropLine);
							d.RoundRect(MakeRect(Snap(drop_x - line * 0.5f), drop_y, line, chip_h), line * 0.5f, kAccent);
						}
						if (in.released[0] || !in.down[0])
						{
							if (in.released[0] && s.ins_chip_moved && drop_before >= 0)
							{
								const int src = s.ins_chip_item;
								const int holder = is_jump ? (list == 0 ? jump->node : jump->node + 2) : node;
								const int dest_item = drop_before < to ? items[drop_before] : (drop_before > from ? items[drop_before - 1] + 1 : src);
								int position = dest_item - nodes[holder].first_item;
								if (src < dest_item) --position;
								if (dest_item != src && dest_item != src + 1) edits.push_back(MakeEdit(eEditMoveItem, src, holder, position));
							}
							s.ins_chip_down = false;
						}
					}
					y += gap;
				}
				if (s.ins_chip_down && !in.down[0] && !in.released[0]) s.ins_chip_down = false;

				// The key pad: W A S D as a cross, the other keys around it.
				{
					static const int kOps[10] = { tasg::opHoldForward, tasg::opHoldMoveLeft, tasg::opHoldBack, tasg::opHoldMoveRight, tasg::opHoldCrouch, tasg::opHoldWalk,
					                              tasg::opHoldAutosprint, tasg::opHoldJump, tasg::opHoldLeanLeft, tasg::opHoldLeanRight };
					static const char* const kLabels[10] = { "W", "A", "S", "D", "Crouch", "Walk", "Autosprint", "Jump hold", "Lean left", "Lean right" };
					const float key = ButtonHeightAtLeast(c, c.Px(kKeyPadKey)), kg = c.Px(kKeyPadGap), side_key = ButtonHeightAtLeast(c, c.Px(kKeyPadSmallH));
					const float cross_w = key * 3 + kg * 2, pad_h = key * 2 + kg;
					const float side_h = side_key * 3 + kg * 2;
					const float block_h = pad_h > side_h ? pad_h : side_h;
					const float cross_y = y + Snap((block_h - pad_h) * 0.5f), side_y = y + Snap((block_h - side_h) * 0.5f);
					SRect rects[10];
					rects[0] = MakeRect(inner.x0 + key + kg, cross_y, key, key);
					rects[1] = MakeRect(inner.x0, cross_y + key + kg, key, key);
					rects[2] = MakeRect(inner.x0 + key + kg, cross_y + key + kg, key, key);
					rects[3] = MakeRect(inner.x0 + (key + kg) * 2, cross_y + key + kg, key, key);
					// Crouch, Walk and Autosprint in a column at the right of the cross (as the mockup has
					// them), Jump hold and the leans in a row under both.
					const float sx = inner.x0 + cross_w + c.Px(kKeyPadSideGap);
					for (int k = 4; k < 7; ++k) rects[k] = MakeRect(sx, side_y + (side_key + kg) * (k - 4), inner.x1 - sx, side_key);
					const float row_y = y + block_h + kg, third = Snap((W - kg * 2) / 3.f);
					for (int k = 7; k < 10; ++k)
					{
						const float x0 = inner.x0 + (third + kg) * (k - 7);
						rects[k] = MakeRect(x0, row_y, k == 9 ? inner.x1 - x0 : third, side_key);
					}
					// A plain row's keys hold from that node on (RowKeyState, RowHoldEdits).
					const SNodeState keys = is_jump ? state : RowKeyState(doc, node);
					for (int k = 0; k < 10; ++k)
					{
						s.ins_keys[k] = rects[k];
						const bool on = (keys.holds & (1u << (kOps[k] - 1))) != 0;
						if (is_jump && kOps[k] == tasg::opHoldJump) { Button(c, rects[k], kLabels[k], kWidget, kText, false); continue; }   // refused on a take-off node
						if (ToggleButton(c, rects[k], kLabels[k], on, kCatKeys))
						{
							if (is_jump) edits.push_back(MakeEdit(eEditSetHold, target, kOps[k], on ? 0 : 1));
							else { std::vector<SEdit> row_edits; RowHoldEdits(doc, node, kOps[k], row_edits); edits.insert(edits.end(), row_edits.begin(), row_edits.end()); }
						}
					}
					y += block_h + kg + side_key + gap;
				}

				// The yaw dial with its value, the step buttons, pitch, yaw speed and pitch speed.
				{
					const SNode& tn = nodes[target];
					const int yaw_item = RowYawItem(doc, *row), pitch_item = LastFunction(doc, tn, tasg::opPitchAbsolute);     // the yaw the shell's keys edit too
					const bool sampled = row->reached && HasTick(model, row->tick);
					float yaw = sampled ? Wrap(model.Sample((size_t)row->tick).yaw * 180.f / kPi) : yaw_item >= 0 ? doc.items[yaw_item].info.value : 0.f;
					float pitch = sampled ? model.Sample((size_t)row->tick).pitch * 180.f / kPi : pitch_item >= 0 ? doc.items[pitch_item].info.value : 0.f;
					yaw = Round3(yaw); pitch = Round3(pitch);
					// The column at the right of the dial: the step buttons, pitch, yaw speed and pitch speed;
					// the dial is as high as the column when that is more than its own box.
					const float step_h = TextRowHeightAtLeast(c, c.Px(kInspectorStepH), eFontSmall), sg = c.Px(kInspectorStepGap);
					float box = c.Px(kInspectorDialBox);
					if (box > W * kInspectorDialShare) box = Snap(W * kInspectorDialShare);
					// The step buttons go under the dial, across the panel, when their text does not fit a
					// quarter of the column (small screens: the font does not shrink below kMinFontPx).
					const float column_w = inner.x1 - inner.x0 - box - c.Px(kInspectorDialGap);
					const bool steps_below = d.TextWidth(eFontSmall, "+0.1") + c.Px(kInspectorStepTextInset) * 2 > (column_w - sg * 3) / 4.f;
					const float column_h = (steps_below ? 0.f : step_h + sg) + field_h * 3 + sg * 2;
					const float block_h = box > column_h ? box : column_h;
					const float dial_y = y + Snap((block_h - box) * 0.5f);
					const SRect dial = { inner.x0, dial_y, inner.x0 + box, dial_y + box };
					const Id dial_id = c.MakeId("yaw dial");
					bool dial_drag = false;
					float dv = yaw;
					s.ins_dial = dial;
					if (Dial(c, dial, "yaw dial", dv, kCatLook, f.view ? f.view->angle_step : 0.f, dial_drag))
					{
						// Sent only when the value written changes: the pointer held still moves nothing.
						const float value = SnapToStep(dv, kEditDecimals);
						const float current = yaw_item >= 0 ? doc.items[yaw_item].info.value : SnapToStep(yaw, kEditDecimals);
						if (value != current) edits.push_back(FunctionEdit(yaw_item, target, "yaw", value));
						if (c.Active(dial_id)) edits_are_drag = true;
					}
					if (c.Active(dial_id)) any_drag = true;
					const float cx = dial.x1 + c.Px(kInspectorDialGap), cw = inner.x1 - cx;
					float cy = y + Snap((block_h - column_h) * 0.5f);
					static const char* const kSteps[4] = { "-1", "-0.1", "+0.1", "+1" };
					static const float kStepValues[4] = { -1.f, -0.1f, 0.1f, 1.f };
					const float steps_x = steps_below ? inner.x0 : cx, steps_y = steps_below ? y + block_h + sg : cy;
					const float bw = Snap(((steps_below ? W : cw) - sg * 3) / 4.f);
					for (int k = 0; k < 4; ++k)
					{
						const float x0 = steps_x + (bw + sg) * k;
						const SRect b = { x0, steps_y, k == 3 ? inner.x1 : x0 + bw, steps_y + step_h };
						s.ins_yaw_step[k] = b;
						if (StepButton(c, b, kSteps[k]))
						{
							const float from = yaw_item >= 0 ? doc.items[yaw_item].info.value : yaw;
							edits.push_back(FunctionEdit(yaw_item, target, "yaw", SnapToStep(Wrap(from + kStepValues[k]), kEditDecimals)));
						}
					}
					if (!steps_below) cy += step_h + sg;
					const Id pitch_id = c.MakeId("pitch");
					float pv = pitch;
					s.ins_look[0] = MakeRect(cx, cy, cw, field_h);
					if (NumberField(c, MakeRect(cx, cy, cw, field_h), "pitch", pv, kInspectorPitchPerPx, -kInspectorPitchMax, kInspectorPitchMax, kEditDecimals, "pitch"))
					{
						edits.push_back(FunctionEdit(pitch_item, target, "pitch", SnapToStep(pv, kEditDecimals)));
						if (c.Active(pitch_id)) edits_are_drag = true;
					}
					if (c.Active(pitch_id)) any_drag = true;
					cy += field_h + sg;

					// Yaw speed and pitch speed: the node's own item, else the value in force.
					const int ys_item = LastFunction(doc, tn, tasg::opYawSpeed), ps_item = LastFunction(doc, tn, tasg::opPitchSpeed);
					float ys = ys_item >= 0 ? doc.items[ys_item].info.value : state.yawspeed_set ? state.yawspeed : 0.f;
					float ps = ps_item >= 0 ? doc.items[ps_item].info.value : state.pitchspeed_set ? state.pitchspeed : 0.f;
					const Id ys_id = c.MakeId("yaw speed"), ps_id = c.MakeId("pitch speed");
					// Speeds are magnitudes: the replayer takes the absolute value.
					s.ins_look[1] = MakeRect(cx, cy, cw, field_h);
					if (NumberField(c, MakeRect(cx, cy, cw, field_h), "yaw speed", ys, kInspectorSpeedPerPx, 0, kInspectorSpeedMax, kEditDecimals, "yaw speed"))
					{ edits.push_back(FunctionEdit(ys_item, target, "yawspeed", SnapToStep(ys, kEditDecimals))); if (c.Active(ys_id)) edits_are_drag = true; }
					cy += field_h + sg;
					s.ins_look[2] = MakeRect(cx, cy, cw, field_h);
					if (NumberField(c, MakeRect(cx, cy, cw, field_h), "pitch speed", ps, kInspectorSpeedPerPx, 0, kInspectorSpeedMax, kEditDecimals, "pitch speed"))
					{ edits.push_back(FunctionEdit(ps_item, target, "pitchspeed", SnapToStep(ps, kEditDecimals))); if (c.Active(ps_id)) edits_are_drag = true; }
					if (c.Active(ys_id) || c.Active(ps_id)) any_drag = true;
					y += block_h + (steps_below ? sg + step_h : 0.f) + gap;
				}

				// The strafebot: from this node on (a plain row), or this jump's own (a jump row).
				{
					static const char* const kModes[4] = { "Off", "Auto", "Left", "Right" };
					int on = 0, side = 0;
					bool from_ambient = false;          // the console's value decides whether the bot runs (spec R8)
					if (is_jump) { bool run = false; JumpRunState(model, state, run, side, from_ambient); on = run ? 1 : 0; }
					else
					{
						// The state that holds after all of the node's tokens, the take-off run's too: a click writes
						// its token there (the document counts every token of the node as the node's own), and the
						// jumps after the node run with it. StateAtOwnEnd stops before the run, as the keys' state must.
						const SNodeState& after = states[node];
						on = after.strafebot >= 0 ? after.strafebot : ambient >= 0 ? (ambient & 1) : 0;
						side = after.strafebot_side >= 0 ? after.strafebot_side : ambient >= 0 ? ambient >> 1 : 0;
						from_ambient = after.strafebot < 0;
					}
					std::string bot_label;                  // built as UTF-8 and converted as the outline's titles are (the dot is one letter in the game)
					Utf8ToCp1251(from_ambient ? "Strafebot \xC2\xB7 " + AmbientStrafeText(model) : std::string("Strafebot"), bot_label);
					int selected = on ? (side == 1 ? 2 : side == 2 ? 3 : 1) : 0;
					float seg_w = 0;
					for (int k = 0; k < 4; ++k) { const float w = d.TextWidth(eFontSmall, kModes[k]) + c.Px(kInspectorSegmentPadX) * 2; if (w > seg_w) seg_w = w; }
					float total = Snap(seg_w * 4);
					const float label_w = Snap(d.TextWidth(eFontSmall, bot_label.c_str())) + grid_gap * 2;
					if (total > W - label_w) total = W - label_w;
					Label(c, MakeRect(inner.x0, y, W - total, field_h), eFontSmall, kText, bot_label.c_str());
					const int before = selected;
					PanelState().ins_strafebot_shown = selected;
					s.ins_strafebot = MakeRect(inner.x1 - total, y, total, field_h);
					Segmented(c, MakeRect(inner.x1 - total, y, total, field_h), kModes, 4, selected, selected == 0 ? kTextDim : kWorldBot);   // the bot's violet; Off is not lit
					if (selected != before)
					{
						const int b = selected > 0 ? 1 : 0, cside = selected == 2 ? 1 : selected == 3 ? 2 : 0;
						if (is_jump) edits.push_back(MakeEdit(eEditSetJumpStrafed, target, b, cside, 0.f, std::string(), ambient));
						else edits.push_back(MakeEdit(eEditSetStrafebot, node, b, b ? cside : -1, 0.f, std::string(), ambient));
					}
					y += field_h + gap;
				}

				// The label of a plain row; the Convert button of a gate or a timer at its left end when the
				// trigger's own rows have no room for it (spec 11.4: the button costs no row of its own).
				if (!is_jump && node > 0)
				{
					std::string label;
					Utf8ToCp1251(nodes[node].label, label);
					const std::string before = label;
					float label_w = W, label_x = inner.x0, row_h = field_h;
					if (convert_on_label)
					{
						// At the left end of the row, under the switch row's caption, which answers no click (a click a
						// row too high would land on the switch's segments: Q2 and Q3 of play test 2).
						const float cw = Snap(d.TextWidth(eFontSmall, convert_on_label) + c.Px(kPadX) * 4), bh = ButtonHeightAtLeast(c, field_h);
						const SRect convert = MakeRect(inner.x0, y, cw, bh);
						label_x = convert.x1 + grid_gap;
						label_w = inner.x1 - label_x;
						if (bh > row_h) row_h = bh;
						s.ins_convert = convert;
						if (Button(c, convert, convert_on_label, kWidget, kText)) convert_node = node;
					}
					s.ins_label = MakeRect(label_x, y, label_w, field_h);
					const bool lossy = !Cp1251Keeps(nodes[node].label);                 // shown, never written back
					if (lossy) c.PushDisabled(kLossyTextReason);
					const bool typed = TextField(c, MakeRect(label_x, y, label_w, field_h), "label", label, 64, "Label");
					if (lossy) c.PopDisabled();
					if (typed && !lossy && label != before)
					{
						std::string utf8;                                          // the document's strings are UTF-8
						Cp1251ToUtf8(label, utf8);
						edits.push_back(MakeEdit(eEditSetLabel, node, 0, 0, 0.f, utf8));
					}
					y += row_h + gap;
				}

				// Four numbers from the path: right after the content when everything fits, otherwise in a
				// band fixed to the panel's bottom (drawn after the scroll view), so they are always in view.
				s.ins_content_h = y + scroll - area.y0;
				if (numbers_fit)
				{
					Separator(c, MakeRect(inner.x0, y, W, sep));
					y += sep + gap;
					PathNumbers(c, inner.x0, y, W, num_caption, num_value);
				}

				if (read_only) { c.PopDisabled(); edits.clear(); any_drag = false; }
			}
			EndScroll(c);
			if (visible && !numbers_fit)
			{
				std::string disabled_reason;
				if (read_only)
				{
					Utf8ToCp1251(doc.read_only_reason.empty() ? std::string("The script is read-only") : "Read-only: " + doc.read_only_reason, disabled_reason);
					c.PushDisabled(disabled_reason.c_str());
				}
				const float y0 = band_y;
				Separator(c, MakeRect(area.x0, y0, Width(area), sep));
				PathNumbers(c, area.x0, y0 + sep + gap, Width(area), num_caption, num_value);
				if (read_only) c.PopDisabled();
			}

			// A tile of the palette released over the panel.
			if (drag && drag->active && in.released[0] && in.mouse_valid && Contains(r, in.mouse_x, in.mouse_y) && !read_only)
			{
				SEdit replace;
				if (Width(s.ins_trigger) > 0 && Contains(s.ins_trigger, in.mouse_x, in.mouse_y) && ElementReplaceWait(drag->element_id, doc, node, replace))
				{
					// Applied at once, so that the token the trigger already has says "Nothing changed" too.
					edits.clear();
					std::vector<SEdit> one(1, replace);
					ApplyPanelEdits(f, one);
				}
				else
				{
					// The way every other placing goes (ApplyElementOnNode): a jump on the start gets its lead.
					if (drag->element_id == eElRuler) PanelToast(f, kRulerPlaceText, 0);          // view state, not an edit of a row
					const int select = drag->element_id == eElRuler ? -2 : ApplyElementOnNode(f, drag->element_id, node);
					if (select != -2) edits.clear();
					if (select >= 0 && f.view) f.view->selected_nodes.assign(1, select);    // the new row becomes the selection (X5)
				}
			}
			else if (drag && drag->active && in.mouse_valid && Contains(r, in.mouse_x, in.mouse_y) && !read_only)
			{
				// Where the drop would go: the trigger's row for a trigger, else the whole panel.
				const bool on_trigger = ElementIsTrigger(drag->element_id) && Width(s.ins_trigger) > 0 && Contains(s.ins_trigger, in.mouse_x, in.mouse_y);
				const SRect target_rect = on_trigger ? Inset(s.ins_trigger, -c.Px(kInspectorDropLine) * 2) : Inset(r, c.Px(kInspectorDropLine));
				d.RoundRectLine(target_rect, c.Px(on_trigger ? kRadiusField : kRadiusPanel), c.Px(kInspectorDropLine), kAccent);
			}
			c.PopId();
		}
	}

	// Only edits that change something are sent (a control held still sends nothing).
	if (f.model)
	{
		std::vector<SEdit> changing;
		for (size_t i = 0; i < edits.size(); ++i) if (inspector_detail::EditChanges(f.model->Document(), edits[i])) changing.push_back(edits[i]);
		edits.swap(changing);
	}
	// A drag of a number or of the dial is one undo step, previewed interactively.
	if (any_drag && edits_are_drag && !edits.empty() && !s.ins_group_open && f.model)
	{
		f.model->BeginEditGroup();
		f.model->SetInteractive(true);
		s.ins_group_open = true;
		s.ins_group_refused = false;
	}
	if (!edits.empty() && f.model)
	{
		if (s.ins_group_open)
			for (size_t i = 0; i < edits.size(); ++i)
			{
				std::string error;
				if (!f.model->Apply(WithAmbient(*f.model, edits[i]), &error))
				{
					if (!s.ins_group_refused) PanelToast(f, error, 3);           // one toast per drag, not one per frame
					s.ins_group_refused = true;
					break;
				}
			}
		else
		{
			// Q2 of play test 2: a click on the strafebot switch of a plain row says how many later jumps
			// it changed (the document's +jump items from this node on, before and after the edit).
			int bot_node = -1, bot_on = 0;
			std::vector<char> jumps_before;
			for (size_t i = 0; i < edits.size(); ++i)
				if (edits[i].kind == eEditSetStrafebot) { bot_node = edits[i].a; bot_on = edits[i].b; }
			if (bot_node >= 0) JumpBotStates(*f.model, bot_node, jumps_before);
			if (ApplyPanelEdits(f, edits) && bot_node >= 0)
			{
				std::vector<char> jumps_after;
				JumpBotStates(*f.model, bot_node, jumps_after);
				const int changed = CountChangedJumps(jumps_before, jumps_after);
				if (changed > 0)
				{
					char text[96];
					sprintf(text, bot_on ? "Strafebot on from here: %d later jumps run with it" : "Strafebot off from here: %d later jumps run without it", changed);
					PanelToast(f, text, 0);
				}
			}
		}
	}
	if (s.ins_group_open && !any_drag && f.model)
	{
		f.model->EndEditGroup();
		f.model->SetInteractive(false);
		s.ins_group_open = false;
	}
	// Convert (spec 11.4): one edit, one undo step; a refusal says why in a toast.
	if (convert_node >= 0 && f.model && !s.ins_group_open)
	{
		SEdit e;
		std::string why;
		if (ConvertWaitEdit(*f.model, convert_node, e, why)) { std::vector<SEdit> one(1, e); ApplyPanelEdits(f, one); }
		else PanelToast(f, "Cannot convert: " + why, 3);      // an error: it stays as long as one (a click that did nothing is the worst answer)
	}
}

}
