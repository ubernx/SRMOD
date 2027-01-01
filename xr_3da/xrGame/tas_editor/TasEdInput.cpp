#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include <dinput.h>
#include "TasEdInput.h"
#include "ui/TasEdShell.h"
#include "core/TasEdKeys.h"
#include "../../xr_input.h"
#include "../../IInputReceiver.h"
#include "../../xr_ioconsole.h"
#include "../../TASEditorHost.h"
#include "../xr_level_controller.h"
#include "../UICursor.h"
#include "../ui_base.h"
#include "../TasFrozenWindows.h"
#include "../Level.h"
#include "../HUDManager.h"
#include "../UI.h"
#include "../UIGameCustom.h"
#include "../MainMenu.h"

// The editor's input (spec 11.8, 15, amendments U2, U5). While a session is open the receiver below
// is on top of the input stack, in the order level, editor, console. The engine lets real input
// through the real-input block to it (TASInputSetExemptReceiver), and while it is set the level's
// activate and deactivate handlers press and release nothing. The receiver gathers events between
// two InputBuildFrame calls; synthetic events of the test driver are queued and merged there.
// The editor has its own pointer (plan 2026-12-03-tas-loot-live-vs-true, D1): from the first attach the live world's game
// cursor is kept apart (TasLiveCursorSessionBegin) and swapped into CUICursor only for the live world's frames, as the
// frozen world's is for frozen ticks (TasFrozenWindows.cpp); the real mouse never moves a game cursor. Outside those
// frames CUICursor holds the editor's pointer, which the editor shows and draws.

extern float g_tas_editor_ui_scale;      // tas_editor_ui_scale (TasEdAtlasTexture.cpp)

namespace
{
	using namespace tased;

	const u32 c_repeat_first_ms	= 350;
	const u32 c_repeat_next_ms	= 40;
	const int c_mouse_dik[3]	= { MOUSE_1, MOUSE_2, MOUSE_3 };
	const char* const c_key_file	= "tas_editor_keys.ltx";

	ui::EKey editing_key(int dik)
	{
		switch (dik)
		{
		case DIK_LEFT:			return ui::eKeyLeft;
		case DIK_RIGHT:			return ui::eKeyRight;
		case DIK_UP:			return ui::eKeyUp;
		case DIK_DOWN:			return ui::eKeyDown;
		case DIK_HOME:			return ui::eKeyHome;
		case DIK_END:			return ui::eKeyEnd;
		case DIK_BACK:			return ui::eKeyBackspace;
		case DIK_DELETE:		return ui::eKeyDelete;
		case DIK_RETURN:
		case DIK_NUMPADENTER:	return ui::eKeyEnter;
		case DIK_ESCAPE:		return ui::eKeyEscape;
		case DIK_TAB:			return ui::eKeyTab;
		case DIK_PRIOR:			return ui::eKeyPageUp;
		case DIK_NEXT:			return ui::eKeyPageDown;
		}
		return ui::eKeyNone;
	}

	// The shortcuts of a text area, with Ctrl held and no Alt (Right Alt with Ctrl is AltGr, which types).
	// They give no text (Translate types nothing while Ctrl is held), do not repeat, and are only entries of
	// SInput::keys: the editor's own bindings read the key names of SShellInput, which they do not touch.
	ui::EKey shortcut_key(int dik, bool shift)
	{
		// The letter of the key on the active layout, not its scan position: Ctrl+Z is the key labelled Z on QWERTZ.
		const UINT scan		= (dik & 0x80) ? (0xE000 | UINT(dik & 0x7F)) : UINT(dik);
		const UINT vk		= MapVirtualKeyEx(scan, 3 /* MAPVK_VSC_TO_VK_EX */, GetKeyboardLayout(0));
		switch (vk)
		{
		case 'A':				return ui::eKeySelectAll;
		case 'C':				return ui::eKeyCopy;
		case 'X':				return ui::eKeyCut;
		case 'V':				return ui::eKeyPaste;
		case 'Z':				return shift ? ui::eKeyRedo : ui::eKeyUndo;
		case 'Y':				return ui::eKeyRedo;
		case 'S':				return ui::eKeySave;
		}
		return ui::eKeyNone;
	}

	// The system clipboard for the text area: Unicode text on the clipboard with "\r\n" line ends, Windows-1251
	// with '\n' in the widget.
	bool clipboard_get(std::string& out)
	{
		out.clear();
		if (!OpenClipboard(NULL))
			return false;
		bool ok				= false;
		if (HANDLE h = GetClipboardData(CF_UNICODETEXT))
			if (const wchar_t* wide = (const wchar_t*)GlobalLock(h))
			{
				const int n	= WideCharToMultiByte(1251, 0, wide, -1, NULL, 0, NULL, NULL);
				if (n > 1)
				{
					out.resize(size_t(n));
					WideCharToMultiByte(1251, 0, wide, -1, &out[0], n, NULL, NULL);
					out.resize(size_t(n - 1));
					ok		= true;
				}
				GlobalUnlock(h);
			}
		CloseClipboard		();
		for (size_t at = out.find("\r\n"); at != std::string::npos; at = out.find("\r\n", at))
			out.erase(at, 1);
		return ok;
	}

	void clipboard_set(const std::string& text)
	{
		std::string crlf;
		for (size_t i = 0; i < text.size(); ++i)
		{
			if (text[i] == '\n')
				crlf		+= '\r';
			crlf			+= text[i];
		}
		const int n			= MultiByteToWideChar(1251, 0, crlf.c_str(), int(crlf.size()), NULL, 0);
		HGLOBAL mem			= GlobalAlloc(GMEM_MOVEABLE, size_t(n + 1) * sizeof(wchar_t));
		if (!mem)
			return;
		wchar_t* wide		= (wchar_t*)GlobalLock(mem);
		if (!wide)
		{
			GlobalFree		(mem);
			return;
		}
		if (n > 0)
			MultiByteToWideChar(1251, 0, crlf.c_str(), int(crlf.size()), wide, n);
		wide[n]				= 0;
		GlobalUnlock		(mem);
		if (!OpenClipboard(NULL))
		{
			GlobalFree		(mem);
			return;
		}
		EmptyClipboard		();
		if (!SetClipboardData(CF_UNICODETEXT, mem))
			GlobalFree		(mem);
		CloseClipboard		();
	}

	LPCSTR key_name(int dik)
	{
		_keyboard* kb	= dik_to_ptr(dik, true);
		return kb ? kb->key_name : NULL;
	}

	// The numpad's scan codes (spec 11.8): with NumLock on and Shift up the digit keys type their
	// digits and the decimal key types '.' on every layout (VK_DECIMAL gives a comma on the German and
	// Russian layouts, which the number fields would refuse); with NumLock off or Shift down they are
	// navigation keys and type nothing. Returns the character, 0 for nothing, or -1 when the key is not
	// one of these and goes through the keyboard layout.
	int numpad_character(int dik, bool numlock, bool shift)
	{
		static const char digits[] = "789-456+1230.";       // scan codes 0x47 to 0x53
		if (dik < 0x47 || dik > 0x53 || dik == 0x4A || dik == 0x4E)
			return -1;
		return numlock && !shift ? digits[dik - 0x47] : 0;
	}

	// tas_editor_ui numlock <on|off|real> (a switch of the test driver): -1 takes the NumLock state
	// of the system; 0 or 1 force it, and synthetic key presses are then translated into text like
	// real ones, so that a test can drive the scan code to character decision.
	int					s_forced_numlock	= -1;
	std::string			s_typed;            // the text of the frames built since the receiver was attached (at most 64 characters), for the dump

	struct SSynthetic { int kind; int a; float x, y; std::string text; };
	enum { eSynMove = 0, eSynDown, eSynUp, eSynWheel, eSynKey, eSynKeyUp, eSynText };

	class CReceiver : public IInputReceiver
	{
	public:
		CReceiver() : m_cancel(0) { Clear(); }

		void Clear()
		{
			m_cancel			= 0;
			ZeroMemory			(m_key_held, sizeof(m_key_held));
			ZeroMemory			(m_down, sizeof(m_down));
			ClearFrame			();
			m_repeat_dik		= -1;
			m_repeat_next		= 0;
			m_last_click_time	= 0;
			m_last_click_x = m_last_click_y = -1000.f;
		}

		void ClearFrame()
		{
			ZeroMemory			(m_pressed, sizeof(m_pressed));
			ZeroMemory			(m_released, sizeof(m_released));
			m_double_click		= false;
			m_shift_seen		= false;
			m_dx = m_dy = m_wheel = 0.f;
			m_keys_pressed.clear();
			m_edit_keys.clear	();
			m_edit_key_at.clear	();
			m_text.clear		();
		}

		// An editing key, with the number of characters typed before it this frame (a text area replays both in order).
		void PushEditKey(int key)
		{
			m_edit_keys.push_back	(key);
			m_edit_key_at.push_back	(int(m_text.size()));
		}

		// Events, real or synthetic.
		void KeyDown(int dik, bool real)
		{
			if (dik < 0 || dik >= CInput::COUNT_KB_BUTTONS)
				return;
			if (is_binded(kCONSOLE, dik))
			{
				// The console key opens the console on top (spec 21.6 U2 hole 4).
				if (Console)	Console->Show();
				return;
			}
			m_key_held[dik]		= true;
			if (dik == DIK_LSHIFT || dik == DIK_RSHIFT)
				m_shift_seen	= true;			// a Shift pressed and let go within one frame still counts for it
			m_keys_pressed.push_back(dik);
			ui::EKey ek			= editing_key(dik);
			const bool ctrl_now	= m_key_held[DIK_LCONTROL] || m_key_held[DIK_RCONTROL];
			const bool shift_now	= m_key_held[DIK_LSHIFT] || m_key_held[DIK_RSHIFT] || m_shift_seen;
			// Notepad's older clipboard keys: Ctrl+Insert copies, Shift+Insert pastes, Shift+Delete cuts.
			if (dik == DIK_INSERT)
				ek				= ctrl_now ? ui::eKeyCopy : (shift_now ? ui::eKeyPaste : ui::eKeyNone);
			else if (dik == DIK_DELETE && shift_now && !ctrl_now)
				ek				= ui::eKeyCut;
			if (ek != ui::eKeyNone)
			{
				PushEditKey		(ek);
				// Only the keys that move in a text or delete in it repeat: the arrows, Home, End, PageUp, PageDown,
				// Backspace and Delete. Esc, Enter and Tab do not (Esc held would open the menu and close it again).
				if (ek != ui::eKeyEscape && ek != ui::eKeyEnter && ek != ui::eKeyTab && ek < ui::eKeySelectAll)
				{
					m_repeat_dik	= dik;
					m_repeat_next	= Device.dwTimeContinual + c_repeat_first_ms;
				}
			}
			else if ((m_key_held[DIK_LCONTROL] || m_key_held[DIK_RCONTROL]) && !m_key_held[DIK_LMENU] && !m_key_held[DIK_RMENU])
			{
				// A shortcut of the text area, once per press.
				const ui::EKey sk	= shortcut_key(dik, m_key_held[DIK_LSHIFT] || m_key_held[DIK_RSHIFT] || m_shift_seen);
				if (sk != ui::eKeyNone)
					PushEditKey	(sk);
			}
			if (real || s_forced_numlock >= 0)
				Translate		(dik);
		}

		void KeyUp(int dik)
		{
			if (dik < 0 || dik >= CInput::COUNT_KB_BUTTONS)
				return;
			m_key_held[dik]		= false;
			if (m_repeat_dik == dik)
				m_repeat_dik	= -1;
		}

		void Button(int b, bool down)
		{
			if (b < 0 || b > 2 || m_down[b] == down)
				return;
			m_down[b]			= down;
			if (!down)
			{
				m_released[b]	= true;
				return;
			}
			m_pressed[b]		= true;
			m_keys_pressed.push_back(c_mouse_dik[b]);
			if (b == 0)
			{
				int x, y;
				MousePixels		(x, y);
				const u32 now	= Device.dwTimeContinual;
				m_double_click	= now - m_last_click_time <= GetDoubleClickTime() && _abs(float(x) - m_last_click_x) <= 4.f && _abs(float(y) - m_last_click_y) <= 4.f;
				m_last_click_time	= m_double_click ? 0 : now;
				m_last_click_x	= float(x);
				m_last_click_y	= float(y);
			}
		}

		void Move(float dx, float dy)
		{
			m_dx				+= dx;
			m_dy				+= dy;
			// The cursor stays where it is while a key bound to Look is held.
			CUICursor* cursor	= UI() ? GetUICursor() : NULL;
			// While the frozen world's game cursor is swapped in (a frame that runs frozen ticks, TasFrozenWindows.cpp), the
			// real mouse moves the editor's pointer, which is set aside meanwhile.
			if (cursor && !LookHeld() && !TasFrozenCursorEditorMoveBy(dx, dy))
				cursor->MoveBy	(dx, dy);
		}

		void MoveTo(float x, float y)
		{
			CUICursor* cursor	= UI() ? GetUICursor() : NULL;
			if (!cursor)
				return;
			int ox, oy;
			MousePixels			(ox, oy);
			m_dx				+= x - float(ox);
			m_dy				+= y - float(oy);
			if (!TasFrozenCursorEditorSetPos(x * UI_BASE_WIDTH / float(Device.dwWidth), y * UI_BASE_HEIGHT / float(Device.dwHeight)))
				cursor->SetPos	(x * UI_BASE_WIDTH / float(Device.dwWidth), y * UI_BASE_HEIGHT / float(Device.dwHeight));
		}

		bool LookHeld() const;

		void Wheel(float notches)		{ m_wheel += notches; }
		void Text(const std::string& text)	{ m_text += text; }

		// A load starts, the application loses focus or the console takes the input: what is held is let
		// go, and a drag in progress is cancelled whole. The cancel is a flag of the shell's input of its
		// own (SShellInput::cancel_drag, 1 a focus loss or the console, 2 a reload), not a key: it stays
		// pending across the frames that are dropped while a boot loads the level and is delivered with
		// the first frame the shell gets (TakeCancel), where the shell cancels before any widget sees the
		// release.
		void CancelDrag(int reason)
		{
			bool any			= false;
			for (int b = 0; b < 3; ++b)
				if (m_down[b])
				{
					m_down[b]		= false;
					m_released[b]	= true;
					any				= true;
				}
			if (any && reason > m_cancel)
				m_cancel		= reason;
			ZeroMemory			(m_key_held, sizeof(m_key_held));
			m_repeat_dik		= -1;
		}

		int TakeCancel()
		{
			const int cancel	= m_cancel;
			m_cancel			= 0;
			return cancel;
		}

		void MousePixels(int& x, int& y) const
		{
			CUICursor* cursor	= UI() ? GetUICursor() : NULL;
			float ux = 0.f, uy = 0.f;
			if (cursor && !TasFrozenCursorEditorGetPos(ux, uy))
				cursor->GetPos	(ux, uy);
			x					= iFloor(ux * float(Device.dwWidth) / UI_BASE_WIDTH + 0.5f);
			y					= iFloor(uy * float(Device.dwHeight) / UI_BASE_HEIGHT + 0.5f);
		}

		void Build(SShellInput& out)
		{
			// Key repeat of the editing keys, on the continual clock.
			const u32 now		= Device.dwTimeContinual;
			if (m_repeat_dik >= 0 && m_key_held[m_repeat_dik])
			{
				const ui::EKey ek	= editing_key(m_repeat_dik);
				int guard			= 0;
				while (int(now - m_repeat_next) >= 0 && guard++ < 8)
				{
					PushEditKey		(ek);
					m_repeat_next	+= c_repeat_next_ms;
				}
				if (int(now - m_repeat_next) >= 0)
					m_repeat_next	= now + c_repeat_next_ms;      // after a stall the repeats do not catch up
			}

			ZeroMemory			(&out, sizeof(out));
			ui::SInput& in		= out.ui;
			int mx, my;
			MousePixels			(mx, my);
			in.mouse_x			= float(mx);
			in.mouse_y			= float(my);
			in.mouse_valid		= true;
			for (int b = 0; b < 3; ++b)
			{
				in.down[b]		= m_down[b];
				in.pressed[b]	= m_pressed[b];
				in.released[b]	= m_released[b];
			}
			in.double_click		= m_double_click;
			in.wheel			= m_wheel;
			in.ctrl				= m_key_held[DIK_LCONTROL] || m_key_held[DIK_RCONTROL];
			in.shift			= m_key_held[DIK_LSHIFT] || m_key_held[DIK_RSHIFT] || m_shift_seen;
			in.alt				= m_key_held[DIK_LMENU] || m_key_held[DIK_RMENU];
			for (u32 i = 0; i < m_edit_keys.size() && in.key_count < 8; ++i)
			{
				in.key_text_at[in.key_count]	= m_edit_key_at[i] < int(sizeof(in.text)) - 1 ? m_edit_key_at[i] : int(sizeof(in.text)) - 1;
				in.keys[in.key_count++]			= m_edit_keys[i];
			}
			strncpy_s			(in.text, sizeof(in.text), m_text.c_str(), _TRUNCATE);
			if (s_typed.size() < 64)
				s_typed			+= m_text.substr(0, 64 - s_typed.size());
			in.time				= double(now) * 0.001;
			in.screen_w			= float(Device.dwWidth);
			in.screen_h			= float(Device.dwHeight);
			in.scale			= float(Device.dwHeight) / 1080.f * g_tas_editor_ui_scale;

			for (u32 i = 0; i < m_keys_pressed.size() && out.keys_pressed_count < 8; ++i)
				if (LPCSTR name = key_name(m_keys_pressed[i]))
					out.keys_pressed[out.keys_pressed_count++]	= name;
			for (int dik = 0; dik < CInput::COUNT_KB_BUTTONS && out.keys_held_count < 16; ++dik)
				if (m_key_held[dik])
					if (LPCSTR name = key_name(dik))
						out.keys_held[out.keys_held_count++]	= name;
			for (int b = 0; b < 3 && out.keys_held_count < 16; ++b)
				if (m_down[b])
					if (LPCSTR name = key_name(c_mouse_dik[b]))
						out.keys_held[out.keys_held_count++]	= name;
			out.mouse_dx		= m_dx;
			out.mouse_dy		= m_dy;
			ClearFrame			();
		}

		// IInputReceiver
		virtual void IR_OnKeyboardPress(int dik)		{ KeyDown(dik, true); }
		virtual void IR_OnKeyboardRelease(int dik)		{ KeyUp(dik); }
		virtual void IR_OnKeyboardHold(int)				{}
		virtual void IR_OnMousePress(int btn)			{ Button(btn, true); }
		virtual void IR_OnMouseRelease(int btn)			{ Button(btn, false); }
		virtual void IR_OnMouseHold(int)				{}
		virtual void IR_OnMouseMove(int x, int y)		{ Move(float(x), float(y)); }
		virtual void IR_OnMouseStop(int, int)			{}
		virtual void IR_OnMouseWheel(int direction)		{ Wheel(float(direction) / float(WHEEL_DELTA)); }
		virtual void IR_OnActivate()					{}
		virtual void IR_OnDeactivate()					{ CancelDrag(1); }

	private:
		// The characters of a real key: ToUnicodeEx on the scan code with the keyboard layout in use,
		// converted to Windows-1251. Ctrl or the left Alt down type nothing; the right Alt is AltGr.
		// The numpad's digits and decimal key are decided by numpad_character; an extended key (DIK
		// with bit 0x80) is mapped as the scan code 0xE0 xx, so that the numpad's slash types '/' and
		// the navigation keys, which have no character, type nothing.
		void Translate(int dik)
		{
			const bool altgr	= m_key_held[DIK_RMENU];
			if (!altgr && (m_key_held[DIK_LCONTROL] || m_key_held[DIK_RCONTROL] || m_key_held[DIK_LMENU]))
				return;
			const bool shift	= m_key_held[DIK_LSHIFT] || m_key_held[DIK_RSHIFT];
			const bool numlock	= s_forced_numlock >= 0 ? s_forced_numlock == 1 : (GetKeyState(VK_NUMLOCK) & 1) != 0;
			const int numpad	= numpad_character(dik, numlock, shift);
			if (numpad >= 0)
			{
				if (numpad > 0)
					m_text		+= char(numpad);
				return;
			}
			HKL layout			= GetKeyboardLayout(0);
			const UINT scan		= (dik & 0x80) ? (0xE000 | UINT(dik & 0x7F)) : UINT(dik);
			const UINT vk		= MapVirtualKeyEx(scan, 3 /* MAPVK_VSC_TO_VK_EX */, layout);
			if (!vk)
				return;
			BYTE state[256];
			ZeroMemory			(state, sizeof(state));
			if (shift)
				state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
			if (altgr)
				state[VK_CONTROL] = state[VK_LCONTROL] = state[VK_MENU] = state[VK_RMENU] = 0x80;
			if (GetKeyState(VK_CAPITAL) & 1)
				state[VK_CAPITAL] = 1;
			if (numlock)
				state[VK_NUMLOCK] = 1;
			WCHAR wide[8];
			// Flag 4: the keyboard state of the system (dead keys) is not changed.
			const int count		= ToUnicodeEx(vk, UINT(dik), state, wide, 8, 4, layout);
			if (count <= 0)
				return;
			char narrow[16];
			const int bytes		= WideCharToMultiByte(1251, 0, wide, count, narrow, sizeof(narrow), NULL, NULL);
			for (int i = 0; i < bytes; ++i)
			{
				const unsigned char c	= (unsigned char)narrow[i];
				if (c >= 0x20 && c != 0x7F)
					m_text		+= narrow[i];
			}
		}

		bool				m_key_held[CInput::COUNT_KB_BUTTONS];
		bool				m_down[3], m_pressed[3], m_released[3];
		bool				m_double_click;
		bool				m_shift_seen;		// a Shift went down during the frame being built
		u32					m_last_click_time;
		float				m_last_click_x, m_last_click_y;
		float				m_dx, m_dy, m_wheel;
		std::vector<int>	m_keys_pressed;      // DIKs and MOUSE_x of this frame, in order
		std::vector<int>	m_edit_keys;         // ui::EKey values with repeats
		std::vector<int>	m_edit_key_at;       // per key: the length of m_text when it came
		std::string			m_text;
		int					m_repeat_dik;
		u32					m_repeat_next;
		int					m_cancel;            // a drag cancelled from outside, not yet delivered (SShellInput::cancel_drag)
	};

	CReceiver				s_receiver;
	bool					s_attached			= false;
	bool					s_cursor_saved		= false;
	bool					s_cursor_was_visible	= false;
	bool					s_keys_loaded		= false;
	SKeyTable				s_keys;
	std::vector<SSynthetic>	s_synthetic;
	std::string				s_last_action		= "-";

	void key_file_path(string_path& out)
	{
		FS.update_path		(out, "$app_data_root$", c_key_file);
	}

	// The console key comes from the game's own binding of the console action; it is set into the
	// table before the defaults or the file are applied.
	void load_keys()
	{
		const int dik		= get_action_dik(kCONSOLE);
		LPCSTR console		= dik ? key_name(dik) : NULL;
		s_keys.console_key	= console ? console : "kGRAVE";
		string_path			path;
		key_file_path		(path);
		std::string			text;
		if (FILE* f = fopen(path, "rb"))
		{
			char			buffer[4096];
			size_t			got;
			while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0)
				text.append	(buffer, got);
			fclose			(f);
		}
		ParseKeys			(text, s_keys);
		s_keys_loaded		= true;
	}

	void apply(const SSynthetic& e)
	{
		switch (e.kind)
		{
		case eSynMove:		s_receiver.MoveTo(e.x, e.y); break;
		case eSynDown:		s_receiver.Button(e.a, true); break;
		case eSynUp:		s_receiver.Button(e.a, false); break;
		case eSynWheel:		s_receiver.Wheel(e.x); break;
		case eSynKey:		s_receiver.KeyDown(e.a, false); break;
		case eSynKeyUp:		s_receiver.KeyUp(e.a); break;
		case eSynText:		s_receiver.Text(e.text); break;
		}
	}

	bool is_level_on_top()
	{
		return pInput && g_pGameLevel && pInput->CurrentIR() == static_cast<IInputReceiver*>(g_pGameLevel);
	}

	// A key or button bound to Look in the editor's table is held.
	bool CReceiver::LookHeld() const
	{
		const SKeyTable& keys	= InputKeys();
		for (int slot = 0; slot < 2; ++slot)
		{
			const std::string& name	= keys.key[eActLook][slot];
			_keyboard* kb		= name.empty() ? NULL : keyname_to_ptr(name.c_str());
			if (!kb)
				continue;
			for (int b = 0; b < 3; ++b)
				if (kb->dik == c_mouse_dik[b] && m_down[b])
					return true;
			if (kb->dik >= 0 && kb->dik < CInput::COUNT_KB_BUTTONS && m_key_held[kb->dik])
				return true;
		}
		return false;
	}
}

namespace tased {

void InputAttach()
{
	if (!pInput)
		return;
	TASInputSetExemptReceiver	(&s_receiver);
	ui::SetClipboardHooks		(clipboard_get, clipboard_set);      // the text area's copy and paste go to the system clipboard
	if (!s_keys_loaded)
		load_keys				();
	// The editor's pointer is shown, never a game cursor swapped in for a frame.
	TasFrozenCursorSwapOut		();
	CUICursor* cursor			= UI() ? GetUICursor() : NULL;
	if (cursor && !s_cursor_saved)
	{
		s_cursor_was_visible	= cursor->IsVisible();
		s_cursor_saved			= true;
		TasLiveCursorSessionBegin	();     // D1: the game's cursor as the session found it, kept apart from here on
	}
	if (cursor)
		cursor->Show			();
	if (!s_attached)
	{
		s_synthetic.clear		();     // events posted while no receiver was attached belong to nobody
		s_typed.clear			();
	}
	if (s_attached && pInput->CurrentIR() == &s_receiver)
		return;
	// Level, editor, console: a visible console is hidden and shown again on top (as CMainMenu does).
	const bool console			= Console && Console->bVisible;
	if (console)
		Console->Hide			();
	if (s_attached)
		s_receiver.IR_Release	();     // from the middle of the stack: removed without callbacks
	s_receiver.IR_Capture		();
	s_attached					= true;
	if (console)
		Console->Show			();
}

void InputDetach()
{
	if (s_attached && pInput)
		s_receiver.IR_Release	();
	s_attached					= false;
	TASInputSetExemptReceiver	(NULL);
	// D1: the game's cursor goes on from where the game left it (its position), not from the editor's pointer.
	TasLiveCursorSessionEnd		();
	CUICursor* cursor			= UI() ? GetUICursor() : NULL;
	// The cursor as it was before the session; and hidden when the session ends in a running level
	// without the main menu ("tas_editor_close stay" of a session opened under the main menu): the game
	// shows it again where it needs one (a dialog, the main menu).
	const bool level_runs		= g_pGameLevel && !(MainMenu() && MainMenu()->IsActive());
	if (cursor && ((s_cursor_saved && !s_cursor_was_visible) || level_runs))
		cursor->Hide			();
	s_cursor_saved				= false;
	s_keys_loaded				= false;
	s_synthetic.clear			();
	s_receiver.Clear			();
	s_last_action				= "-";
	s_typed.clear				();
	s_forced_numlock			= -1;       // a forced NumLock state of the tests ends with the session
}

void InputBuildFrame(SShellInput& out, bool acted)
{
	// The editor's own frame works on its pointer: a game cursor a takeover swapped in during this frame's requests goes
	// out (PlanFrame swaps the world's in again after the requests).
	TasFrozenCursorSwapOut		();
	// After a load the level captures itself on top of the editor: the editor goes back on top.
	if (s_attached && is_level_on_top())
		InputAttach				();
	// A dialog of the game that opened and closed during the session (inventory, PDA, talk) hid the
	// shared cursor in CDialogHolder::StopMenu: it is shown again while the editor is on top. The
	// editor never writes its own position into it (scripts set it before their clicks).
	if (InputKeysTaken())
	{
		CUICursor* cursor		= UI() ? GetUICursor() : NULL;
		if (cursor && !cursor->IsVisible())
			cursor->Show		();
	}
	for (u32 i = 0; i < s_synthetic.size(); ++i)
		apply					(s_synthetic[i]);
	s_synthetic.clear			();
	s_receiver.Build			(out);
	// The action of the key pressed last (the dump's last_action); the shell carries the actions out.
	// A frame that is dropped acts on nothing.
	for (int i = 0; acted && i < out.keys_pressed_count; ++i)
	{
		const int action		= ActionForKey(InputKeys(), out.keys_pressed[i], out.ui.ctrl);
		s_last_action			= action >= 0 ? ActionInfo(EEditorAction(action)).id : "-";
	}
}

void InputPostSynthetic(LPCSTR event_text)
{
	string256 verb, a, b;
	verb[0] = a[0] = b[0]		= 0;
	if (!event_text || sscanf(event_text, "%255s %255s %255s", verb, a, b) < 1)
		return;
	SSynthetic e;
	e.kind = -1; e.a = 0; e.x = e.y = 0.f;
	if (!_stricmp(verb, "move"))			{ e.kind = eSynMove; e.x = float(atof(a)); e.y = float(atof(b)); }
	else if (!_stricmp(verb, "down"))	{ e.kind = eSynDown; e.a = atoi(a); }
	else if (!_stricmp(verb, "up"))		{ e.kind = eSynUp; e.a = atoi(a); }
	else if (!_stricmp(verb, "wheel"))	{ e.kind = eSynWheel; e.x = float(atof(a)); }
	else if (!_stricmp(verb, "key") || !_stricmp(verb, "keyup"))
	{
		_keyboard* kb			= a[0] ? keyname_to_ptr(a) : NULL;
		if (!kb)
		{
			Msg					("[tas_editor] error: unknown key '%s'", a);
			return;
		}
		e.kind					= _stricmp(verb, "key") ? eSynKeyUp : eSynKey;
		e.a						= kb->dik;
		// The mouse buttons by name are buttons.
		for (int i = 0; i < 3; ++i)
			if (kb->dik == c_mouse_dik[i])
			{
				e.kind			= e.kind == eSynKey ? eSynDown : eSynUp;
				e.a				= i;
			}
	}
	else if (!_stricmp(verb, "text"))
	{
		LPCSTR rest				= strstr(event_text, verb) + xr_strlen(verb);
		if (*rest == ' ')
			++rest;
		e.kind					= eSynText;
		e.text					= rest;
	}
	if (e.kind < 0)
	{
		Msg						("[tas_editor] error: unknown input event '%s'", event_text);
		return;
	}
	s_synthetic.push_back		(e);
}

const SKeyTable& InputKeys()
{
	if (!s_keys_loaded)
		load_keys				();
	return s_keys;
}

bool InputSaveKeys()
{
	string_path path;
	key_file_path				(path);
	const std::string text		= WriteKeys(InputKeys());
	// Written beside the file and moved over it (F2-M20): a write that fails part way leaves the old
	// file whole, not a cut one whose missing actions the next load would take from the defaults.
	string_path temp;
	_snprintf_s					(temp, sizeof(temp), _TRUNCATE, "%s.tmp", path);
	FILE* f						= fopen(temp, "wb");
	if (!f)
		return false;
	bool ok						= fwrite(text.data(), 1, text.size(), f) == text.size();
	ok							= (fclose(f) == 0) && ok;
	ok							= ok && MoveFileExA(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
	if (!ok)
		DeleteFileA				(temp);
	return ok;
}

void InputResetKeys()
{
	InputKeys					();
	DefaultKeys					(s_keys);
	if (InputSaveKeys())
		Msg						("[tas_editor] keys default");
	else
		Msg						("[tas_editor] error: cannot write the key file");
}

bool InputBindKey(LPCSTR action_id, int slot, LPCSTR name, string256& out_error)
{
	out_error[0]				= 0;
	InputKeys					();
	int action					= -1;
	for (int a = 0; a < eActCount; ++a)
		if (action_id && !_stricmp(action_id, ActionInfo(EEditorAction(a)).id))
			action				= a;
	if (action < 0)
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "unknown action '%s'", action_id ? action_id : "");    // a long typed id is cut, never fatal (F2-M2)
		return false;
	}
	if (slot < 0 || slot > 1)
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "slot %d, wanted 0 or 1", slot);
		return false;
	}
	const bool clear			= !name || !name[0] || !_stricmp(name, "none");
	BindKey						(s_keys, EEditorAction(action), slot, clear ? "" : name);
	const std::string& got		= s_keys.key[action][slot];
	if (clear ? !got.empty() : _stricmp(got.c_str(), name) != 0)
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "key '%s' refused for %s", name, action_id);
		return false;
	}
	if (!InputSaveKeys())
	{
		strcpy_s				(out_error, sizeof(out_error), "cannot write the key file");
		return false;
	}
	return true;
}

void InputCancelDrag(bool reload)
{
	s_receiver.CancelDrag		(reload ? 2 : 1);
}

int InputTakeCancel()
{
	return s_receiver.TakeCancel();
}

void InputDevDeactivate()
{
	s_receiver.IR_OnDeactivate	();
}

bool InputKeysTaken()
{
	return s_attached && pInput && pInput->CurrentIR() == &s_receiver;
}

void InputMouse(int& x, int& y)
{
	s_receiver.MousePixels		(x, y);
}

LPCSTR InputLastAction()
{
	return s_last_action.c_str();
}

bool InputCursorVisible()
{
	bool swapped_vis			= false;
	if (TasFrozenCursorEditorVisible(swapped_vis))
		return swapped_vis;         // the editor's pointer, set aside while a game cursor is swapped in
	CUICursor* cursor			= UI() ? GetUICursor() : NULL;
	return cursor && cursor->IsVisible();
}

LPCSTR InputTypedText()
{
	return s_typed.c_str();
}

void InputForceNumLock(int state)
{
	s_forced_numlock			= state < 0 ? -1 : (state ? 1 : 0);
}

bool InputDevToggleInventory()
{
	if (!g_pGameLevel)
		return false;
	CUI* ui						= HUD().GetUI();
	CUIGameCustom* game			= ui ? ui->UIGame() : NULL;
	const int dik				= get_action_dik(kINVENTORY);
	return game && dik && game->IR_OnKeyboardPress(dik);
}

}
