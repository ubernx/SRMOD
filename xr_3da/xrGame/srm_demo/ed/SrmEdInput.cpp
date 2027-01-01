// The input of the demo editor (SrmEdHost.h). Part of SrmGameUnitEd.cpp.
//
// While the editor is open the receiver below is on top of the game's input stack (level, editor, console), so the game
// gets nothing. It gathers the events of a frame; InputFrame turns them into the shell's input. The pointer is the
// game's cursor, with its speed. While the right button looks, the pointer stands still and the raw counts go to the
// camera, as in the TAS editor.

#include "SrmEdHost.h"
#include "SrmEdKeys.h"
#include "../../../xr_input.h"
#include "../../../IInputReceiver.h"
#include "../../../XR_IOConsole.h"
#include "../../../IGame_Level.h"
#include "../../xr_level_controller.h"
#include "../../UICursor.h"
#include "../../ui_base.h"
#include "../../HUDManager.h"
#include "../../MainMenu.h"
#include "../../UI.h"
#include <dinput.h>

bool g_srm_ed_pointer = false;			// the pointer on the screen is the editor's (CMainMenu::Activate)

namespace srmd { namespace ed { namespace input_detail {

const u32 c_repeat_first_ms	= 350;
const u32 c_repeat_next_ms	= 40;

LPCSTR key_name(int dik)
{
	_keyboard* key = dik_to_ptr(dik, true);
	return key ? key->key_name : NULL;
}

srmui::ui::EKey editing_key(int dik)
{
	using namespace srmui::ui;
	switch (dik)
	{
	case DIK_LEFT:			return eKeyLeft;
	case DIK_RIGHT:			return eKeyRight;
	case DIK_UP:			return eKeyUp;
	case DIK_DOWN:			return eKeyDown;
	case DIK_HOME:			return eKeyHome;
	case DIK_END:			return eKeyEnd;
	case DIK_BACK:			return eKeyBackspace;
	case DIK_DELETE:		return eKeyDelete;
	case DIK_RETURN:
	case DIK_NUMPADENTER:	return eKeyEnter;
	case DIK_ESCAPE:		return eKeyEscape;
	case DIK_TAB:			return eKeyTab;
	case DIK_PRIOR:			return eKeyPageUp;
	case DIK_NEXT:			return eKeyPageDown;
	}
	return eKeyNone;
}

UINT virtual_key(int dik, HKL layout)
{
	return MapVirtualKeyEx((dik & 0x80) ? (0xE000 | UINT(dik & 0x7F)) : UINT(dik), 3 /* MAPVK_VSC_TO_VK_EX */, layout);
}

// Ctrl with the letter on the keyboard's layout, not its place: for the text fields.
srmui::ui::EKey shortcut_key(int dik)
{
	using namespace srmui::ui;
	switch (virtual_key(dik, GetKeyboardLayout(0)))
	{
	case 'A':	return eKeySelectAll;
	case 'C':	return eKeyCopy;
	case 'X':	return eKeyCut;
	case 'V':	return eKeyPaste;
	}
	return eKeyNone;
}

// The numpad with NumLock on types its digits, and '.' on every layout (VK_DECIMAL gives a comma on some, which a number
// field refuses). 0: nothing; -1: not one of these keys.
int numpad_character(int dik, bool types)
{
	if (dik < DIK_NUMPAD7 || dik > DIK_DECIMAL || dik == DIK_SUBTRACT || dik == DIK_ADD)
		return -1;
	return types ? "789-456+1230."[dik - DIK_NUMPAD7] : 0;
}

class CReceiver : public IInputReceiver
{
public:
	CReceiver() { Clear(); }

	void Clear()
	{
		ZeroMemory(m_held, sizeof(m_held));
		ZeroMemory(m_down, sizeof(m_down));
		m_capture = m_lost = m_away = false;
		m_repeat_dik = -1;
		m_repeat_next = m_click_time = 0;
		m_click_x = m_click_y = -1000.f;
		m_names.clear();
		ClearFrame();
	}

	void Key(int dik)
	{
		if (dik < 0 || dik >= CInput::COUNT_KB_BUTTONS)
			return;
		if (is_binded(kCONSOLE, dik))
		{
			if (Console)
				Console->Show();
			return;
		}
		m_held[dik] = true;
		if (dik == DIK_LSHIFT || dik == DIK_RSHIFT)
			m_shift = true;						// also when it is let go within the same frame
		if (dik == DIK_ESCAPE && Looking())
		{
			LetGo();							// this Esc only frees the mouse
			return;
		}
		// With Alt held a key is the system's or types a character, never a command: the Tab of Alt+Tab can come frames
		// before the focus goes. Asked here, not in Build: Alt may go up within the frame. Esc still cancels an Alt+drag.
		// Without a button down Alt+Esc is the system's, as Alt+Tab is.
		const bool alt = Alt() && dik != DIK_LMENU && dik != DIK_RMENU;
		const bool button = m_down[0] || m_down[1] || m_down[2];
		if (alt && dik == DIK_ESCAPE && !button)
			return;
		if (!alt || dik == DIK_ESCAPE)
			m_pressed_keys.push_back(dik);
		const srmui::ui::EKey key = editing_key(dik);
		if (alt && key == srmui::ui::eKeyTab)
			return;								// nor does it end a text field
		if (key != srmui::ui::eKeyNone)
		{
			PushEdit(key);
			if (key != srmui::ui::eKeyEscape && key != srmui::ui::eKeyEnter && key != srmui::ui::eKeyTab)
			{
				m_repeat_dik = dik;
				m_repeat_next = EditorRealMs() + c_repeat_first_ms;
			}
		}
		else if (Ctrl() && !Alt() && shortcut_key(dik) != srmui::ui::eKeyNone)
			PushEdit(shortcut_key(dik));
		Type(dik);
	}

	void Button(int b, bool down)
	{
		if (b < 0 || b > 2 || m_down[b] == down)
			return;
		m_down[b] = down;
		(down ? m_pressed : m_released)[b] = true;
		if (down && b == 1)
			m_dx = m_dy = 0.f;					// what came before the press moved the pointer, not the view
		if (down && b == 0)
		{
			float x, y;
			Pointer(x, y);
			const u32 now = EditorRealMs();
			m_double = now - m_click_time <= GetDoubleClickTime() && _abs(x - m_click_x) <= 4.f && _abs(y - m_click_y) <= 4.f;
			m_click_time = m_double ? 0 : now;
			m_click_x = x;
			m_click_y = y;
		}
	}

	// The right button looks from the press on; whether it was over the world the shell says after the frame of the press.
	bool Looking() const { return m_capture || (m_down[1] && m_pressed[1]); }

	void LetGo()
	{
		if (m_down[1])
		{
			m_down[1] = false;
			m_released[1] = true;
		}
		m_capture = false;
	}

	// The focus is lost or the console is on top: everything held is let go, a drag is cancelled by the next frame. The
	// keys pressed in this frame go too: the Tab of Alt+Tab would come without its Alt and hide the panels.
	void Lost()
	{
		LetGo();
		m_lost = m_lost || m_down[0] || m_down[2];
		ZeroMemory(m_held, sizeof(m_held));
		m_repeat_dik = -1;
		m_pressed_keys.clear();
		m_edit.clear();
		m_text.clear();
	}

	void Pointer(float& x, float& y) const
	{
		float ux = 0.f, uy = 0.f;
		if (CUICursor* cursor = Cursor())
			cursor->GetPos(ux, uy);
		x = float(iFloor(ux * float(Device.dwWidth) / UI_BASE_WIDTH + 0.5f));
		y = float(iFloor(uy * float(Device.dwHeight) / UI_BASE_HEIGHT + 0.5f));
	}

	void PointAt(float x, float y)
	{
		m_away = false;
		if (CUICursor* cursor = Cursor())
			cursor->SetPos(x * UI_BASE_WIDTH / float(Device.dwWidth), y * UI_BASE_HEIGHT / float(Device.dwHeight));
	}

	void Build(const srmui::SKeyTable& keys, bool drag, SEdFrameIn& in)
	{
		if (m_lost && !drag)
			ReleaseAll();						// nothing to cancel: an Esc would open the menu
		const u32 now = EditorRealMs();
		if (m_repeat_dik >= 0 && m_held[m_repeat_dik])
		{
			const srmui::ui::EKey key = editing_key(m_repeat_dik);
			const bool arrow = key == srmui::ui::eKeyLeft || key == srmui::ui::eKeyRight || key == srmui::ui::eKeyUp || key == srmui::ui::eKeyDown;
			for (int n = 0; n < 4 && int(now - m_repeat_next) >= 0; ++n, m_repeat_next += c_repeat_next_ms)
			{
				PushEdit(key);
				if (arrow && !Alt())
					m_pressed_keys.push_back(m_repeat_dik);		// a held arrow goes on stepping frames
			}
			if (int(now - m_repeat_next) >= 0)
				m_repeat_next = now + c_repeat_next_ms;			// after a stall nothing is made up for
		}

		srmui::ui::SInput& ui = in.ui;
		Pointer(ui.mouse_x, ui.mouse_y);
		ui.mouse_valid = !m_away;
		for (int b = 0; b < 3; ++b)
		{
			ui.down[b]		= m_down[b];
			ui.pressed[b]	= m_pressed[b];
			ui.released[b]	= m_released[b];
		}
		ui.double_click	= m_double;
		ui.wheel		= m_wheel;
		ui.ctrl			= Ctrl();
		ui.shift		= m_shift || m_held[DIK_LSHIFT] || m_held[DIK_RSHIFT];
		ui.alt			= Alt();
		for (u32 i = 0; i < m_edit.size() && ui.key_count < 8; ++i)
		{
			ui.key_text_at[ui.key_count]	= _min(m_edit[i].text_at, int(sizeof(ui.text)) - 1);
			ui.keys[ui.key_count++]			= m_edit[i].key;
		}
		strncpy_s(ui.text, sizeof(ui.text), m_text.c_str(), _TRUNCATE);

		m_names.clear();
		if (m_lost)
			m_names.push_back("kESCAPE");		// cancels the drag while its button is still down; the next frame lets it go
		else
			for (u32 i = 0; i < m_pressed_keys.size(); ++i)
				if (LPCSTR name = key_name(m_pressed_keys[i]))
					m_names.push_back(name);
		in.key_down		= m_names.empty() ? NULL : &m_names[0];
		in.key_count	= int(m_names.size());

		const char* held[16];
		int count = 0;
		for (int dik = 0; dik < CInput::COUNT_KB_BUTTONS && count < 16; ++dik)
			if (m_held[dik])
				if (LPCSTR name = key_name(dik))
					held[count++] = name;
		EdHeldFromKeys(keys, held, count, ui.alt, ui.ctrl, ui.shift, in.held);
		in.held.look	= m_down[1];
		in.raw_dx		= m_dx;
		in.raw_dy		= m_dy;
		ClearFrame();
		if (m_lost)
			ReleaseAll();
	}

	void Capture(bool on)		{ m_capture = on && m_down[1]; }
	bool Captured() const		{ return m_capture; }
	void Away(bool away)		{ m_away = away; }

	virtual void IR_OnKeyboardPress(int dik)		{ Key(dik); }
	virtual void IR_OnKeyboardRelease(int dik)
	{
		if (dik < 0 || dik >= CInput::COUNT_KB_BUTTONS)
			return;
		m_held[dik] = false;
		if (m_repeat_dik == dik)
			m_repeat_dik = -1;
	}
	virtual void IR_OnKeyboardHold(int)				{}
	virtual void IR_OnMousePress(int btn)			{ Button(btn, true); }
	virtual void IR_OnMouseRelease(int btn)			{ Button(btn, false); }
	virtual void IR_OnMouseHold(int)				{}
	virtual void IR_OnMouseMove(int x, int y)
	{
		m_away = false;
		m_dx += float(x);
		m_dy += float(y);
		CUICursor* cursor = Cursor();
		if (cursor && !Looking())
			cursor->MoveBy(float(x), float(y));
	}
	virtual void IR_OnMouseStop(int, int)			{}
	virtual void IR_OnMouseWheel(int direction)		{ m_wheel += float(direction) / float(WHEEL_DELTA); }
	virtual void IR_OnActivate()					{}
	virtual void IR_OnDeactivate()					{ Lost(); }

	static CUICursor* Cursor()		{ return UI() ? GetUICursor() : NULL; }

private:
	bool Ctrl() const				{ return m_held[DIK_LCONTROL] || m_held[DIK_RCONTROL]; }
	bool Alt() const				{ return m_held[DIK_LMENU] || m_held[DIK_RMENU]; }

	void ReleaseAll()
	{
		m_lost = false;
		for (int b = 0; b < 3; ++b)
			if (m_down[b])
			{
				m_down[b] = false;
				m_released[b] = true;
			}
	}

	void ClearFrame()
	{
		ZeroMemory(m_pressed, sizeof(m_pressed));
		ZeroMemory(m_released, sizeof(m_released));
		m_double = m_shift = false;
		m_dx = m_dy = m_wheel = 0.f;
		m_pressed_keys.clear();
		m_edit.clear();
		m_text.clear();
	}

	// With the number of characters typed before it, so that a field can replay both in order.
	void PushEdit(int key)
	{
		SEdit e = { key, int(m_text.size()) };
		m_edit.push_back(e);
	}

	// The characters of a key on the keyboard's layout, in Windows-1251. Ctrl or the left Alt type nothing, the right Alt is
	// AltGr.
	void Type(int dik)
	{
		const bool altgr = m_held[DIK_RMENU];
		if (!altgr && (Ctrl() || m_held[DIK_LMENU]))
			return;
		const bool shift = m_held[DIK_LSHIFT] || m_held[DIK_RSHIFT];
		const bool numlock = (GetKeyState(VK_NUMLOCK) & 1) != 0;
		const int numpad = numpad_character(dik, numlock && !shift);
		if (numpad >= 0)
		{
			if (numpad)
				m_text += char(numpad);
			return;
		}
		HKL layout = GetKeyboardLayout(0);
		const UINT key = virtual_key(dik, layout);
		if (!key)
			return;
		BYTE state[256];
		ZeroMemory(state, sizeof(state));
		if (shift)
			state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
		if (altgr)
			state[VK_CONTROL] = state[VK_LCONTROL] = state[VK_MENU] = state[VK_RMENU] = 0x80;
		state[VK_CAPITAL] = BYTE(GetKeyState(VK_CAPITAL) & 1);
		state[VK_NUMLOCK] = numlock ? 1 : 0;
		WCHAR wide[8];
		const int n = ToUnicodeEx(key, UINT(dik), state, wide, 8, 4 /* the system's dead keys stay as they are */, layout);
		char narrow[16];
		const int bytes = n > 0 ? WideCharToMultiByte(1251, 0, wide, n, narrow, sizeof(narrow), NULL, NULL) : 0;
		for (int i = 0; i < bytes; ++i)
			if (u8(narrow[i]) >= 0x20 && u8(narrow[i]) != 0x7F)
				m_text += narrow[i];
	}

	struct SEdit { int key, text_at; };

	bool				m_held[CInput::COUNT_KB_BUTTONS];
	bool				m_down[3], m_pressed[3], m_released[3];
	bool				m_double, m_shift;
	bool				m_capture;			// the shell looks: the mouse is its own
	bool				m_lost;				// the next frame cancels the drag
	bool				m_away;
	u32					m_click_time;
	float				m_click_x, m_click_y;
	float				m_dx, m_dy, m_wheel;
	std::vector<int>	m_pressed_keys;		// DIK codes, in order
	std::vector<SEdit>	m_edit;
	std::string			m_text;
	std::vector<const char*>	m_names;	// what in.key_down points to
	int					m_repeat_dik;
	u32					m_repeat_next;
};

CReceiver			s_receiver;
bool				s_attached		= false;

// On top of everything but the console, which is hidden and shown again for it, as the main menu does.
void capture()
{
	const bool console = Console && Console->bVisible;
	if (console)
		Console->Hide();
	if (s_attached)
		s_receiver.IR_Release();
	s_receiver.IR_Capture();
	s_attached = true;
	if (console)
		Console->Show();
}

}	// namespace input_detail

void InputAttach()
{
	using namespace input_detail;
	if (s_attached || !pInput)
		return;
	s_receiver.Clear();
	capture();
	if (CUICursor* cursor = CReceiver::Cursor())
		cursor->Show();
	g_srm_ed_pointer = true;
}

void InputDetach()
{
	using namespace input_detail;
	if (!s_attached)
		return;
	s_attached = g_srm_ed_pointer = false;
	if (pInput)
		s_receiver.IR_Release();
	s_receiver.Clear();
	// Nothing under the editor needs a pointer: it would stand in the film and in the next game. A main menu over it does. Such a
	// menu must not bring the editor's pointer back when it closes, as the demo may be gone by then: g_srm_ed_pointer.
	CUICursor* cursor = CReceiver::Cursor();
	if (cursor && !(MainMenu() && MainMenu()->IsActive()))
		cursor->Hide();
}

void InputFrame(const srmui::SKeyTable& keys, bool drag, SEdFrameIn& in)
{
	using namespace input_detail;
	if (s_attached && pInput && g_pGameLevel && pInput->CurrentIR() == static_cast<IInputReceiver*>(g_pGameLevel))
		capture();								// a level that was loaded put itself on top
	CUICursor* cursor = CReceiver::Cursor();
	if (cursor && !cursor->IsVisible() && pInput && pInput->CurrentIR() == &s_receiver)
		cursor->Show();							// a dialog that closed hid it
	s_receiver.Build(keys, drag, in);
}

void InputCapture(bool on)			{ input_detail::s_receiver.Capture(on); }
bool InputCaptured()				{ return input_detail::s_receiver.Captured(); }
void InputPointAt(float x, float y)	{ input_detail::s_receiver.PointAt(x, y); }
void InputPointerAway(bool away)	{ input_detail::s_receiver.Away(away); }

}}
