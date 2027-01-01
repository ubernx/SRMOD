// Definitions of SrmUiContext.h. Compiled once per program, after SrmUiDraw.inl: by the game
// module through SrmUiUnit.cpp, by a standalone tool through its only source file.

#include <math.h>
#include <string.h>
#include "SrmUiContext.h"

namespace srmui { namespace ui {

namespace context_detail {

const unsigned kFnvOffset = 2166136261u, kFnvPrime = 16777619u;

inline unsigned HashBytes(unsigned seed, const char* text)
{
	unsigned h = seed;
	for (const unsigned char* p = (const unsigned char*)text; p && *p; ++p) { h ^= *p; h *= kFnvPrime; }
	return h;
}

inline unsigned HashInt(unsigned seed, int value)
{
	unsigned h = seed;
	for (int i = 0; i < 4; ++i) { h ^= (unsigned)(value >> (i * 8)) & 0xFF; h *= kFnvPrime; }
	return h;
}

inline bool InAny(const std::vector<SRect>& rects, float x, float y)
{
	for (size_t i = 0; i < rects.size(); ++i) if (Contains(rects[i], x, y)) return true;
	return false;
}

}   // namespace context_detail

CContext::CContext()
	: m_atlas(0), m_hot(0), m_hot_last(0), m_active(0), m_focus(0), m_focus_next(0), m_press_candidate(0), m_pressed(0), m_click(0),
	  m_active_seen(false), m_focus_seen(false), m_world_press(false), m_keys_used(false), m_focus_pending(false), m_press_double(false),
	  m_press_x(0), m_press_y(0), m_hot_since(0), m_frame(0)
{
	memset(&m_input, 0, sizeof(m_input));
	m_input.scale = 1;
	m_state.edit_caret = 0; m_state.edit_all = false; m_state.edit_fresh = false; m_state.edit_since = 0; m_state.edit_scroll = 0;
	m_state.drag_x = m_state.drag_y = 0; m_state.drag_value = 0; m_state.drag_moved = false; m_state.drag_cx = m_state.drag_cy = 0;
	m_state.wheel_used = false; m_state.overlay_layer = false;
}

void CContext::BeginFrame(const SInput& input, const SAtlas* atlas)
{
	m_input = input;
	if (!(m_input.scale > 0)) m_input.scale = 1;
	if (m_input.key_count < 0) m_input.key_count = 0;
	if (m_input.key_count > 8) m_input.key_count = 8;
	m_input.text[sizeof(m_input.text) - 1] = 0;
	m_atlas = atlas;
	m_draw.SetAtlas(atlas); m_overlay.SetAtlas(atlas);
	m_draw.Clear(); m_overlay.Clear();
	m_ids.clear();
	m_hot = 0;
	m_press_candidate = 0;
	m_active_seen = m_focus_seen = false;
	m_keys_used = false;
	m_blocks.clear(); m_overlay_blocks.clear();
	m_tooltip.clear();
	m_disabled.clear(); m_disabled_from.clear();
	m_state.scrolls.clear(); m_state.clips.clear(); m_state.scroll_views.clear();
	m_state.wheel_used = false; m_state.overlay_layer = false;
	++m_frame;
	// A press that no widget took last frame belongs to the world until it is let go.
	if (!m_input.down[0]) m_world_press = false;
}

void CContext::EndFrame()
{
	// The pointer's widget changed: tooltips wait from now.
	if (m_hot != m_hot_last) m_hot_since = m_input.time;
	m_hot_last = m_hot;
	// A widget that was not drawn this frame cannot stay active or focused.
	if (m_active && (!m_active_seen || !m_input.down[0])) m_active = 0;
	if (m_focus && !m_focus_seen) m_focus = 0;
	// The press of this frame goes to the widget that was hot when it came (the last to ask).
	// A press and its release in one frame (a long frame while the simulation runs) is a click that
	// its widget reports on the next frame.
	m_pressed = 0; m_click = 0;
	if (m_input.pressed[0] && !m_active && m_press_candidate)
	{
		m_pressed = m_press_candidate;
		if (m_input.down[0]) m_active = m_press_candidate;
		else m_click = m_press_candidate;
		m_press_x = m_input.mouse_x; m_press_y = m_input.mouse_y; m_press_double = m_input.double_click;
	}
	if (m_input.pressed[0] && !m_active && !m_press_candidate && !MouseTaken() && m_input.mouse_valid) m_world_press = true;
	// A focus asked for in this frame takes effect now.
	if (m_focus_pending)
	{
		m_focus_pending = false;
		if (m_focus_next != m_focus)                  // only a real change starts a fresh edit
		{
			m_focus = m_focus_next;
			m_state.edit_fresh = m_focus != 0;        // the field fills its text on its next call
		}
	}
	m_blocks_last.swap(m_blocks);
	m_overlay_blocks_last.swap(m_overlay_blocks);
	// Animations that were not asked for this frame are forgotten.
	for (std::map<Id, SAnimation>::iterator it = m_animations.begin(); it != m_animations.end(); )
	{
		if (it->second.frame != m_frame) m_animations.erase(it++);
		else ++it;
	}
}

const SInput& CContext::Input() const { return m_input; }
float CContext::Scale() const { return m_input.scale; }
float CContext::Px(float reference_pixels) const { return Snap(reference_pixels * m_input.scale); }
CDrawList& CContext::Draw() { return m_draw; }
CDrawList& CContext::Overlay() { return m_overlay; }

Id CContext::MakeId(const char* label, int index)
{
	using namespace context_detail;
	unsigned h = m_ids.empty() ? kFnvOffset : m_ids.back();
	h = HashBytes(h, label);
	h = HashInt(h, index);
	return h ? h : 1;                                  // 0 is no widget
}

void CContext::PushId(const char* scope, int index) { m_ids.push_back(MakeId(scope, index)); }
void CContext::PopId() { if (!m_ids.empty()) m_ids.pop_back(); }

bool CContext::Hot(Id id) const { return id && m_hot == id; }
bool CContext::Active(Id id) const { return id && m_active == id; }
bool CContext::Focused(Id id) const { return id && m_focus == id; }

void CContext::SetFocus(Id id)
{
	if (m_focus_pending ? m_focus_next == id : m_focus == id) return;    // already focused: the open edit stays
	m_focus_next = id; m_focus_pending = true;        // at the end of the frame
}

// Clears the focus now; a focus asked for in this frame still follows at its end.
void CContext::ClearAnimations() { m_animations.clear(); m_hot_since = 0; }

void CContext::ClearFocus() { m_focus = 0; m_state.edit_fresh = false; }

bool CContext::PointerIn(const SRect& r) const
{
	using namespace context_detail;
	if (!m_input.mouse_valid) return false;
	const float x = m_input.mouse_x, y = m_input.mouse_y;
	if (!Contains(r, x, y)) return false;
	if (!m_state.clips.empty() && !Contains(m_state.clips.back(), x, y)) return false;
	if (!m_state.overlay_layer && InAny(m_overlay_blocks_last, x, y)) return false;      // under a popup
	return true;
}

bool CContext::Behave(Id id, const SRect& r, bool& out_hovered, bool& out_held)
{
	const bool inside = PointerIn(r);
	if (!m_disabled.empty())
	{
		if (m_active == id) m_active = 0;
		if (m_focus == id) { m_focus = 0; m_state.edit_fresh = false; }
		if (m_focus_pending && m_focus_next == id) m_focus_pending = false;
		if (m_click == id) m_click = 0;
		out_hovered = false; out_held = false;
		if (inside && !m_world_press && m_active == 0) { m_hot = id; m_tooltip = m_disabled.back(); }
		return false;
	}
	if (m_active == id) m_active_seen = true;
	if (m_focus == id) m_focus_seen = true;
	out_hovered = inside && !m_world_press && (m_active == 0 || m_active == id);
	if (out_hovered) m_hot = id;
	if (out_hovered && m_input.pressed[0] && m_active == 0) m_press_candidate = id;      // the last one wins, as for hot
	out_held = m_active == id && m_input.down[0];
	bool clicked = false;
	if (m_click && m_click == id) { clicked = true; m_click = 0; }       // the quick click of the last frame
	if (m_active == id && !m_input.down[0])
	{
		clicked = m_input.released[0] && inside;
		m_active = 0;
	}
	return clicked;
}

void CContext::BlockMouse(const SRect& r) { m_blocks.push_back(r); }
void CContext::BlockOverlay(const SRect& r) { m_overlay_blocks.push_back(r); m_blocks.push_back(r); }

bool CContext::MouseTaken() const
{
	using namespace context_detail;
	if (m_active) return true;
	if (m_click) return true;                         // a quick click of this frame: consumed by its widget
	if (!m_input.mouse_valid) return false;
	return InAny(m_blocks, m_input.mouse_x, m_input.mouse_y) || InAny(m_blocks_last, m_input.mouse_x, m_input.mouse_y);
}

bool CContext::PointerOverPanel() const
{
	using namespace context_detail;
	if (!m_input.mouse_valid) return false;
	return InAny(m_blocks, m_input.mouse_x, m_input.mouse_y) || InAny(m_blocks_last, m_input.mouse_x, m_input.mouse_y);
}

bool CContext::KeysTaken() const { return m_focus != 0 || m_keys_used || (m_focus_pending && m_focus_next != 0); }
void CContext::UseKeys() { m_keys_used = true; }
bool CContext::AnyActive() const { return m_active != 0; }
void CContext::CancelPress()
{
	m_active = 0; m_click = 0; m_pressed = 0;
	m_world_press = m_input.down[0];                  // the rest of the press belongs to nothing (Behave gives no hover while it lasts)
}

float CContext::Animate(Id id, float target, float seconds)
{
	std::map<Id, SAnimation>::iterator it = m_animations.find(id);
	if (it == m_animations.end())
	{
		SAnimation fresh = { target, target, target, m_input.time, seconds, m_frame };
		m_animations[id] = fresh;
		return target;
	}
	SAnimation& a = it->second;
	a.frame = m_frame;
	if (target != a.to)
	{
		a.from = a.value; a.to = target; a.start = m_input.time; a.seconds = seconds;
	}
	float t = a.seconds > 0 ? (float)((m_input.time - a.start) / a.seconds) : 1.f;
	if (t >= 1 - 1e-5f) t = 1;
	if (t < 0) t = 0;
	const float eased = 1 - (1 - t) * (1 - t);                        // ease-out
	a.value = a.from + (a.to - a.from) * eased;
	if (t == 1) a.value = a.to;
	return a.value;
}

void CContext::RequestTooltip(const char* text) { m_tooltip = text ? text : ""; }

SToolkitState& CContext::Toolkit() { return m_state; }

void CContext::PushDisabled(const char* reason)
{
	m_disabled.push_back(reason ? reason : "");
	m_disabled_from.push_back(m_draw.Vertices().size());
}

void CContext::PopDisabled()
{
	if (m_disabled.empty()) return;
	const size_t from = m_disabled_from.back();
	m_disabled.pop_back(); m_disabled_from.pop_back();
	if (m_disabled.empty()) m_draw.FadeFrom(from, kDisabledFade);       // nested scopes are dimmed once
}

bool CContext::Disabled() const { return !m_disabled.empty(); }
bool CContext::Pressed(Id id) const { return id && m_pressed == id; }
float CContext::PressX() const { return m_press_x; }
float CContext::PressY() const { return m_press_y; }
bool CContext::PressDouble() const { return m_press_double; }
const std::string& CContext::TooltipText() const { return m_tooltip; }
double CContext::HotSince() const { return m_hot == m_hot_last ? m_hot_since : m_input.time; }
Id CContext::HotId() const { return m_hot; }

}}
