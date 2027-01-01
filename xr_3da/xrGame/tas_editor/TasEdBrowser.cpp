#include "stdafx.h"
#include <dinput.h>
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995).
#pragma warning(disable: 4995)
#define TASED_BROWSER_DIALOG
#include "TasEdBrowser.h"
#include "TasEdSession.h"
#include "TasEdSaves.h"
#include "TasEdArrivals.h"
#include "ui/TasUiDraw.h"
#include "../ui/UIStatic.h"
#include "../ui/UIButton.h"
#include "../ui/UI3tButton.h"
#include "../ui/UIListWnd.h"
#include "../ui/UIListItemEx.h"
#include "../ui/UIScrollBar.h"
#include "../ui/UIEditBox.h"
#include "../ui/UIFrameWindow.h"
#include "../MainMenu.h"
#include "../HUDManager.h"
#include "../UI.h"
#include "../Level.h"
#include "../UICursor.h"
#include "../xr_level_controller.h"
#include "../../xr_ioconsole.h"
#include "../../xr_input.h"
#include "../../IInputReceiver.h"
#include "../../TASLockstep.h"
#include "../../TASEditorHost.h"

// The project browser (TasEdBrowser.h): construction, the list page, the save picker, the job page,
// showing and stopping the dialog, and "tas_editor_browser". The wizard is TasEdBrowserWizard.cpp.

namespace tased {

// TasEdRender.h (it brings the world layer's headers, which this file's include paths do not reach).
const ui::SAtlas* RenderAtlas();
void Render2D(const ui::CDrawList& list);

namespace {
	const char* const	c_log_prefix	= "[tas_editor]";

	// The spawn dialog's frame (research map 05, section 2.2): 521 by 538 units at (251.5, 165), the
	// texture drawn from (-29, -19). Every widget is a child of the dialog, placed in absolute units.
	const float			c_x0			= 251.5f;
	const float			c_y0			= 165.f;
	const float			c_button_w		= 147.f;
	const float			c_button_h		= 48.f;
	const float			c_row_h			= 22.f;
	// The spawn dialog's one row of buttons sits on the frame's lower edge at y=408; the list page's
	// second row takes that place and its first row goes above it. The other pages have one row, at 408.
	const float			c_row2_y		= 408.f;
	const float			c_row1_y		= 356.f;
	// The notice under the frame (RefreshNotice): from y=462 to the screen's lower edge there is room for
	// seven lines of 17 units, so that the whole saves folder fits at 1024 by 768.
	const float			c_notice_lines	= 7.f;
	// The status column holds the longest status words with the mark ("read only syntax, active +1",
	// 165 units at 1024 by 768, where text is widest); the date needs 43 there, the type 49.
	const float			c_col[4]		= { 0.f, 153.f, 209.f, 382.f };   // name, type, status, date in a row of 429
	const float			c_col_w[4]		= { 151.f, 54.f, 171.f, 47.f };

	u32 text_colour()	{ return color_argb(255, 216, 186, 140); }
	u32 grey_colour()	{ return color_argb(255, 125, 115, 100); }
	u32 warn_colour()	{ return color_argb(255, 235, 140, 60); }

	CBrowserDlg*		s_dlg			= NULL;
	bool				s_in_hud		= false;     // shown in the HUD's holder (a job in a level), else the main menu's
	CUIDialogWnd*		s_stock			= NULL;      // the stock main-menu dialog the browser stopped
	string128			s_session_key	= "";        // the session opened from the browser returns to it

	CGameFont* font25()	{ return UI()->Font()->pFontLetterica25; }
	CGameFont* font18()	{ return UI()->Font()->pFontLetterica18Russian; }
	CGameFont* font16()	{ return UI()->Font()->pFontLetterica16Russian; }

	// The dialog is shown where the browser thinks it is. A main menu closed by someone else drops the
	// dialog without hiding it (research map 05, section 1.2): such a stale state is cleared here, and
	// the stock dialog it kept is forgotten (the menu may have freed it since).
	bool really_shown()
	{
		if (!s_dlg || !s_dlg->IsShown())
			return false;
		if (s_in_hud)
			return g_pGameLevel && HUD().GetUI() && HUD().GetUI()->MainInputReceiver() == s_dlg;
		return MainMenu() && MainMenu()->IsActive() && MainMenu()->MainInputReceiver() == s_dlg;
	}

	void sync()
	{
		if (s_dlg && s_dlg->IsShown() && !really_shown())
		{
			s_dlg->Hide				();
			s_stock					= NULL;
		}
	}

	// While the browser is shown in the HUD's holder (a job of the wizard in a level) this receiver is on
	// top of the input stack and is the engine's exempt receiver (TASInputSetExemptReceiver): the job
	// blocks real input for the level and the actor (CInput::tas_blocked), so without it the page got no
	// mouse move, click or key (P10). Everything goes to the browser; nothing reaches the level's own keys
	// (quick save, pause) or the actor. The console key opens the console on top, as over a session.
	class CHudInput : public IInputReceiver {
	public:
		bool m_on;
		CHudInput() : m_on(false) {}
		virtual void IR_OnKeyboardPress(int dik)
		{
			if (is_binded(kCONSOLE, dik))
			{
				Console->Show	();
				return;
			}
			if (really_shown())	s_dlg->IR_OnKeyboardPress(dik);
		}
		// Only while the dialog is in a holder: in the frame a level is destroyed, input still comes
		// before CShownWatch detaches this receiver, and the dialog is no longer shown then.
		virtual void IR_OnKeyboardRelease(int dik)	{ if (really_shown()) s_dlg->IR_OnKeyboardRelease(dik); }
		virtual void IR_OnKeyboardHold(int dik)		{ if (really_shown()) s_dlg->IR_OnKeyboardHold(dik); }
		virtual void IR_OnMousePress(int btn)		{ if (really_shown() && btn >= 0 && btn < 3) s_dlg->IR_OnKeyboardPress(c_mouse_dik[btn]); }
		virtual void IR_OnMouseRelease(int btn)		{ if (really_shown() && btn >= 0 && btn < 3) s_dlg->IR_OnKeyboardRelease(c_mouse_dik[btn]); }
		virtual void IR_OnMouseMove(int dx, int dy)	{ if (really_shown()) s_dlg->IR_OnMouseMove(dx, dy); }
		virtual void IR_OnMouseWheel(int direction)	{ if (really_shown()) s_dlg->IR_OnMouseWheel(direction); }
		virtual void IR_OnActivate()				{}

		// On top of the level (after a load the level captures itself above it), below a visible console.
		void Attach()
		{
			if (!pInput || (m_on && (pInput->CurrentIR() == this || pInput->CurrentIR() == static_cast<IInputReceiver*>(Console))))
				return;
			const bool console	= Console && Console->bVisible;
			if (console)
				Console->Hide	();
			if (m_on)
				IR_Release		();
			TASInputSetExemptReceiver(this);
			IR_Capture			();
			m_on				= true;
			if (console)
				Console->Show	();
		}
		void Detach()
		{
			if (!m_on)
				return;
			m_on				= false;
			if (pInput)
				IR_Release		();
			if (TASInputExemptReceiver() == this)
				TASInputSetExemptReceiver(NULL);
		}
	private:
		static const int c_mouse_dik[3];
	};
	const int CHudInput::c_mouse_dik[3]	= { MOUSE_1, MOUSE_2, MOUSE_3 };
	CHudInput			s_hud_input;

	// While the browser is shown, on every page and in both holders: the mod's overlays (speedometer,
	// timer, position, trace) are not drawn, through the switch a session uses for them (P13), and the
	// cursor is drawn (P10). In the HUD's holder the receiver above takes the input. A frame callback of
	// its own; what it set is given back once the browser is no longer shown.
	class CShownWatch : public pureFrame {
	public:
		bool m_on;
		bool m_overlays;
		CShownWatch() : m_on(false), m_overlays(false) {}
		void Start()
		{
			if (!m_on)
			{
				Device.seqFrame.Add(this, REG_PRIORITY_LOW);
				m_on			= true;
			}
			Apply				();
		}
		void Apply()
		{
			if (!m_overlays)
			{
				g_tas_editor_hide_overlays	= TRUE;
				m_overlays		= true;
			}
			if (UI() && !GetUICursor()->IsVisible())
				GetUICursor()->Show();
			if (s_in_hud)
				s_hud_input.Attach();
			else
				s_hud_input.Detach();
		}
		void GiveBack()
		{
			if (m_overlays)
			{
				g_tas_editor_hide_overlays	= FALSE;
				m_overlays		= false;
			}
			s_hud_input.Detach	();
			if (m_on)
			{
				Device.seqFrame.Remove(this);
				m_on			= false;
			}
		}
		virtual void OnFrame()
		{
			sync				();
			if (really_shown())
				Apply			();
			else
			{
				// Gone without BrowserClose (main_menu off, a load from the console, the level destroyed): the srm
				// demo owner is given back (TASEditorSetBrowserShown).
				GiveBack		();
				TASEditorSetBrowserShown(FALSE);
			}
		}
	};
	CShownWatch			s_shown_watch;

	// The browser tells the engine whether it is on screen: with a registered host that decides the srm demo owner
	// "tas_editor" (TASEditorHost.cpp, design 2026-12-14-srm-demos, C.3 point 4).
	void report_shown()
	{
		sync					();
		TASEditorSetBrowserShown(really_shown() ? TRUE : FALSE);
	}

	// Stops the dialog in its holder; in the main menu the stock dialog is started again (P8). A stop that hands the
	// game over in the same call (the browser shown again, a session or a job that registers its host) passes
	// handover and reports the outcome itself, so the srm demo owner is not freed between the two (no tiny take).
	void stop_dialog(bool handover = false)
	{
		sync					();
		s_shown_watch.GiveBack	();
		if (!handover)
			TASEditorSetBrowserShown(FALSE);
		if (!really_shown())
			return;
		if (s_in_hud)
			HUD().GetUI()->StartStopMenu(s_dlg, true);
		else
		{
			MainMenu()->StartStopMenu(s_dlg, true);
			if (s_stock && !s_stock->IsShown())
			{
				MainMenu()->StartStopMenu(s_stock, true);
				MainMenu()->ShowPPDraw(true);          // as the stock main_menu:Show(true) does when its sub-dialog closes
			}
		}
		s_stock					= NULL;
		s_in_hud				= false;
	}

	CBrowserDlg* dialog()
	{
		if (!s_dlg)
		{
			s_dlg				= xr_new<CBrowserDlg>();
			s_dlg->Build		();
		}
		return s_dlg;
	}

	// Shows the dialog in the main menu: the console is hidden first, the menu opened (it stops the
	// level), the stock dialog stopped and the browser started (P8).
	bool show_in_menu()
	{
		CBrowserDlg* d			= dialog();
		sync					();
		if (really_shown() && !s_in_hud)
		{
			report_shown		();
			return true;
		}
		if (really_shown())
			stop_dialog			(true);
		if (Console->bVisible)
			Console->Hide		();
		if (!MainMenu()->IsActive())
			MainMenu()->Activate(true);
		if (!MainMenu()->IsActive())
		{
			Msg					("%s error: the main menu cannot be opened now", c_log_prefix);
			FlushLog			();
			report_shown		();
			return false;
		}
		CUIDialogWnd* top		= MainMenu()->MainInputReceiver();
		Msg						("%s browser stock dialog %p is %s", c_log_prefix, top, top && top != d && top->IsShown() ? "stopped" : "not there to stop");
		if (top && top != d && top->IsShown())
		{
			s_stock				= top;
			MainMenu()->StartStopMenu(top, true);
			// The stock menu's shniaga magnifier is drawn after the dialogs: the stock main_menu:Show(false)
			// hides it when a sub-dialog (the spawn dialog) takes over, and so does the browser.
			MainMenu()->ShowPPDraw(false);
		}
		MainMenu()->StartStopMenu(d, true);
		s_in_hud				= false;
		s_shown_watch.Start		();
		report_shown			();
		return true;
	}

	// Shows the dialog over a running level (a job of the wizard there).
	bool show_in_hud()
	{
		CBrowserDlg* d			= dialog();
		sync					();
		if (really_shown())
		{
			report_shown		();
			return true;
		}
		if (!g_pGameLevel || !HUD().GetUI())
			return false;
		d->m_bWorkInPause		= true;
		HUD().GetUI()->StartStopMenu(d, true);
		s_in_hud				= true;
		s_shown_watch.Start		();
		report_shown			();
		return true;
	}

	// While a job of the wizard runs in a level: shows the browser on its job page over the level once
	// the level is there and the main menu is closed. A frame callback of its own, outside the dialogs'
	// update and draw (P8).
	class CJobWatch : public pureFrame {
	public:
		bool m_on;
		CJobWatch() : m_on(false) {}
		void Start() { if (!m_on) { Device.seqFrame.Add(this, REG_PRIORITY_LOW); m_on = true; } }
		void StopWatch() { if (m_on) { Device.seqFrame.Remove(this); m_on = false; } }
		virtual void OnFrame()
		{
			if (really_shown())
			{
				if (!JobActive())
					StopWatch	();
				return;
			}
			if (!g_pGameLevel)
			{
				if (!JobActive())
					StopWatch	();
				return;
			}
			if (MainMenu()->IsActive() || SessionActive() || !Level().CurrentEntity())
				return;
			// The demo editor took the game while the watch waited: the TAS browser is not shown over it.
			if (TASEditorOtherOwner())
				return;
			if (show_in_hud())
			{
				s_dlg->m_job_hud	= true;
				s_dlg->ShowPage	(ePageJob);
			}
			if (!JobActive())
				StopWatch		();
		}
	};
	CJobWatch			s_watch;

	IGame_Level*		s_held_level	= NULL;     // the level a session left under the browser, while it is loaded

	// The main menu closed over the level a session left (the console's "main_menu off"): the level is
	// not handed to the player, it is disconnected. A frame callback of its own, like the job's watch.
	// A session or a job that replaces the level drops it first and is left alone.
	class CLeftLevelWatch : public pureFrame {
	public:
		bool m_on;
		CLeftLevelWatch() : m_on(false) {}
		void Start() { if (!m_on) { Device.seqFrame.Add(this, REG_PRIORITY_LOW); m_on = true; } }
		void StopWatch() { if (m_on) { Device.seqFrame.Remove(this); m_on = false; } }
		virtual void OnFrame()
		{
			if (!s_held_level || g_pGameLevel != s_held_level)
			{
				s_held_level	= NULL;
				StopWatch		();
				return;
			}
			// A session takes the level over (also one opened by the console's tas_editor_open, which
			// does not pass through the browser): what it leaves is decided by its close, so the level is
			// no longer the one the browser holds.
			if (SessionActive())
			{
				Msg				("%s browser: a session took the session's level over: it is not held any more", c_log_prefix);
				s_held_level	= NULL;
				if (s_dlg)
					s_dlg->m_from_session	= false;
				StopWatch		();
				return;
			}
			if ((MainMenu() && MainMenu()->IsActive()) || JobActive())
				return;
			Msg					("%s browser: the main menu was closed over the session's level: it is left", c_log_prefix);
			FlushLog			();
			s_held_level		= NULL;
			if (s_dlg)
				s_dlg->m_from_session	= false;
			s_session_key[0]	= 0;
			StopWatch			();
			Console->Execute	("disconnect");
		}
	};
	CLeftLevelWatch		s_left_watch;

	// A file time (UTC) as "<day> <month>" in local time.
	void format_date(const FILETIME& utc, string32& out)
	{
		FILETIME				local;
		SYSTEMTIME				st;
		FileTimeToLocalFileTime	(&utc, &local);
		FileTimeToSystemTime	(&local, &st);
		static const char* const months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
		_snprintf_s				(out, sizeof(out), _TRUNCATE, "%d %s", int(st.wDay), months[(st.wMonth + 11) % 12]);
	}

	void file_date(LPCSTR path, string32& out)
	{
		out[0]					= 0;
		WIN32_FILE_ATTRIBUTE_DATA	data;
		if (!path || !GetFileAttributesExA(path, GetFileExInfoStandard, &data))
			return;
		format_date				(data.ftLastWriteTime, out);
	}

	void unix_date(u32 seconds, string32& out)
	{
		// Seconds since 1970 (UTC) as a FILETIME: 100 ns units since 1601.
		const u64 ticks			= (u64(seconds) + 11644473600ull) * 10000000ull;
		FILETIME				ft;
		ft.dwLowDateTime		= u32(ticks);
		ft.dwHighDateTime		= u32(ticks >> 32);
		format_date				(ft, out);
	}

	LPCSTR type_name(int type, int reload)
	{
		if (type == tasg::eScriptLevel && reload == tasg::eReloadHard)
			return "hardreload";
		if (type == tasg::eScriptLevel && reload == tasg::eReloadSoft)
			return "reload";
		return type == tasg::eScriptLevel ? "level" : type == tasg::eScriptDefault ? "default" : type == tasg::eScriptExtended ? "extended" : "?";
	}

	void status_words(EProjectStatus status, string64& out)
	{
		strcpy_s				(out, sizeof(out), ProjectStatusName(status));
		for (char* c = out; *c; ++c)
			if (*c == '_')
				*c				= ' ';
	}

	bool openable(const SProject& p)
	{
		return p.status == eProjReady || p.status == eProjStartMismatch || p.status == eProjReadOnlySyntax;
	}

	bool needs_save(const SProject& p)
	{
		return p.status == eProjNoSave || p.status == eProjSaveMissing || p.status == eProjSaveInvalid || p.status == eProjWrongLevel;
	}

	bool wants_activation(const SProject& p)
	{
		return p.script.type == tasg::eScriptLevel && openable(p) && (!p.active || p.other_active[0]);
	}

	bool save_picture_exists(LPCSTR save)
	{
		string_path				path;
		string128				file;
		_snprintf_s				(file, sizeof(file), _TRUNCATE, "%s.dds", save);
		FS.update_path			(path, "$game_saves$", file);
		return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
	}

	// CUIStatic::SetElipsis does nothing in this engine (UIStatic.cpp, Elipsis is empty): a text wider
	// than its column is cut here and ends with "..", measured as CUIStatic::AdjustWidthToText does.
	void fit_text(CGameFont* font, LPCSTR text, float width, string128& out)
	{
		strncpy_s				(out, sizeof(out), text ? text : "", _TRUNCATE);
		for (int n = xr_strlen(out); n > 0; --n)
		{
			float len			= font->SizeOf_(out);
			UI()->ClientToScreenScaledWidth(len);
			if (len <= width)
				return;
			out[n - 1]			= 0;
			if (n >= 3)
			{
				out[n - 3]		= '.';
				out[n - 2]		= '.';
			}
		}
	}

	// The characters a key types with the keyboard layout in use (spec U5, as the session's fields do,
	// TasEdInput.cpp): ToUnicodeEx on the scan code, converted to Windows-1251, control characters left
	// out. -1 for the keys the edit box handles itself (moving, deleting, Enter, Esc, Shift): they go to
	// it. Ctrl or the left Alt down type nothing; the right Alt is AltGr. The numpad's digits and decimal
	// key type by NumLock and Shift, as TasEdInput.cpp's numpad_character decides (a copy: Translate and
	// numpad_character are private to that file; one shared function is a debt of the whole branch).
	// tas_editor_browser numlock <on|off|real>: the tests force the NumLock state; -1 reads the system's.
	int s_browser_numlock		= -1;
	int layout_text(int dik, bool shift, char* out, int out_size)
	{
		switch (dik)
		{
		case DIK_LEFT: case DIK_RIGHT: case DIK_UP: case DIK_DOWN: case DIK_HOME: case DIK_END:
		case DIK_BACK: case DIK_DELETE: case DIK_RETURN: case DIK_NUMPADENTER: case DIK_ESCAPE:
		case DIK_LSHIFT: case DIK_RSHIFT: case DIK_TAB:
			return -1;
		}
		const bool altgr		= pInput && pInput->iGetAsyncKeyState(DIK_RMENU);
		if (!altgr && pInput && (pInput->iGetAsyncKeyState(DIK_LCONTROL) || pInput->iGetAsyncKeyState(DIK_RCONTROL) || pInput->iGetAsyncKeyState(DIK_LMENU)))
			return 0;
		const bool numlock		= s_browser_numlock >= 0 ? s_browser_numlock == 1 : (GetKeyState(VK_NUMLOCK) & 1) != 0;
		if (dik >= 0x47 && dik <= 0x53 && dik != 0x4A && dik != 0x4E)
		{
			static const char digits[] = "789-456+1230.";       // scan codes 0x47 to 0x53
			if (!numlock || shift || out_size < 2)
				return 0;
			out[0]				= digits[dik - 0x47];
			out[1]				= 0;
			return 1;
		}
		HKL layout				= GetKeyboardLayout(0);
		const UINT scan			= (dik & 0x80) ? (0xE000 | UINT(dik & 0x7F)) : UINT(dik);
		const UINT vk			= MapVirtualKeyEx(scan, 3 /* MAPVK_VSC_TO_VK_EX */, layout);
		if (!vk)
			return -1;
		BYTE state[256];
		ZeroMemory				(state, sizeof(state));
		if (shift)
			state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
		if (altgr)
			state[VK_CONTROL] = state[VK_LCONTROL] = state[VK_MENU] = state[VK_RMENU] = 0x80;
		if (GetKeyState(VK_CAPITAL) & 1)
			state[VK_CAPITAL]	= 1;
		if (numlock)
			state[VK_NUMLOCK]	= 1;
		WCHAR wide[8];
		// Flag 4: the keyboard state of the system (dead keys) is not changed.
		const int count			= ToUnicodeEx(vk, UINT(dik), state, wide, 8, 4, layout);
		if (count <= 0)
			return 0;
		char narrow[16];
		const int bytes			= WideCharToMultiByte(1251, 0, wide, count, narrow, sizeof(narrow), NULL, NULL);
		int n					= 0;
		for (int i = 0; i < bytes && n + 1 < out_size; ++i)
			if ((unsigned char)narrow[i] >= 0x20 && narrow[i] != 0x7F)
				out[n++]		= narrow[i];
		out[n]					= 0;
		return n;
	}

	// The name a level key stands for (P23): a key drops the underscores of the level's name (the
	// replayer's tasg::NormalizeLevelKey), and the selector shows the name the rows and info lines write.
	// The running level's name, else a level of the game graph, else a project's save, else the key.
	// "levels" is the game graph's list (LevelList), read once per FillList.
	shared_str level_display_name(const shared_str& key, const xr_vector<SProject>& projects, const xr_vector<SLevelInfo>& levels)
	{
		if (!key.size())
			return key;
		if (g_pGameLevel && tasg::NormalizeLevelKey(*Level().name()) == *key)
			return Level().name();
		for (u32 i = 0; i < levels.size(); ++i)
			if (tasg::NormalizeLevelKey(levels[i].name) == *key)
				return shared_str(levels[i].name);
		for (u32 i = 0; i < projects.size(); ++i)
			if (projects[i].save.valid && tasg::NormalizeLevelKey(projects[i].save.level_name) == *key)
				return shared_str(projects[i].save.level_name);
		return key;
	}

	// "1 node", "2 nodes".
	LPCSTR nodes_word(u32 count)	{ return count == 1 ? "node" : "nodes"; }

	LPCSTR c_game_warning	= "Opening a project loads its save; the current game is not saved";
	LPCSTR c_config_note	= "is in the game's config folder: the editor keeps its changes in a copy of the same name in its own folder and never writes the file itself.";
	LPCSTR c_config_refusal ="is in the game's config folder: the editor never writes there";
	LPCSTR c_config_delete	= "remove the file there yourself to delete it";
	LPCSTR c_config_rename	= "Duplicate makes a copy under another name";
	const u32 c_delete_confirm_ms = 500;      // the press that confirms Delete comes this long after the question at least
}

CBrowserDlg* BrowserDialog() { return s_dlg; }

// The name fields of the browser and the wizard: a key types what the keyboard layout gives it (P22,
// spec U5); the stock edit box reads the US table. Editing keys (Left, Right, Backspace, Delete, Enter,
// Esc, Shift) stay the box's own.
class CLayoutEdit : public CUIEditBox {
public:
	virtual bool OnKeyboard(int dik, EUIMessages keyboard_action)
	{
		if (m_bInputFocus && keyboard_action == WINDOW_KEY_PRESSED)
		{
			const bool shift	= m_bShift || (pInput && (pInput->iGetAsyncKeyState(DIK_LSHIFT) || pInput->iGetAsyncKeyState(DIK_RSHIFT)));
			char text[16];
			const int n			= layout_text(dik, shift, text, sizeof(text));
			if (n >= 0)
			{
				for (int i = 0; i < n; ++i)
					AddChar		(text[i]);
				if (n > 0)
					GetMessageTarget()->SendMessage(this, EDIT_TEXT_CHANGED, NULL);
				return true;
			}
		}
		return CUIEditBox::OnKeyboard(dik, keyboard_action);
	}
};

// ---------------------------------------------------------------------------------------------
// Construction.

CBrowserDlg::CBrowserDlg() : m_from_session(false), m_job_hud(false), m_start_on_level(false), m_page(ePageList), m_level(0), m_name_edit(0), m_saves_for(0), m_job_mine(false), m_delete_armed_time(0),
	m_primary_page(ePageList), m_primary_time(0), m_page_time(0)
{
	m_selected_key[0] = m_delete_armed[0] = m_name_edit_key[0] = m_saves_project[0] = m_status_text[0] = m_notice_text[0] = 0;
	m_primary_caption[0]	= 0;
}

CUIStatic* CBrowserDlg::MakeStatic(float x, float y, float w, float h, CGameFont* font, LPCSTR name)
{
	CUIStatic* s			= xr_new<CUIStatic>();
	s->SetAutoDelete		(true);
	s->Init					(c_x0 + x, c_y0 + y, w, h);
	s->SetFont				(font);
	s->SetTextColor			(text_colour());
	s->SetWindowName		(name);
	AttachChild				(s);
	return s;
}

CUI3tButton* CBrowserDlg::MakeButton(float x, float y, float w, LPCSTR name, LPCSTR caption)
{
	CUI3tButton* b			= xr_new<CUI3tButton>();
	b->SetAutoDelete		(true);
	b->Init					(c_x0 + x, c_y0 + y, w, c_button_h);
	b->InitTexture			("ui_button_main01");
	b->SetText				(caption);
	b->SetFont				(font25());
	b->SetTextAlignment		(CGameFont::alCenter);
	b->SetWindowName		(name);
	b->SetMessageTarget		(this);
	AttachChild				(b);
	return b;
}

CUIEditBox* CBrowserDlg::MakeEdit(float x, float y, float w, LPCSTR name)
{
	CUIEditBox* e			= xr_new<CLayoutEdit>();
	e->SetAutoDelete		(true);
	e->Init					(c_x0 + x, c_y0 + y, w, c_row_h);
	e->SetFont				(font18());
	e->SetTextColor			(text_colour());
	e->SetMaxCharCount		(60);
	e->SetWindowName		(name);
	e->SetMessageTarget		(this);
	AttachChild				(e);
	return e;
}

void CBrowserDlg::Build()
{
	Init					(0, 0, 1024, 768);
	m_frame					= xr_new<CUIStatic>();
	m_frame->SetAutoDelete	(true);
	m_frame->InitTexture	("ui\\ui_options_menu_static");
	m_frame->SetTextureOffset(-29, -19);
	m_frame->Init			(c_x0, c_y0, 521, 538);
	AttachChild				(m_frame);

	m_caption				= MakeStatic(36, -7, 250, 50, font25(), "caption");
	m_caption->SetText		("TAS EDITOR");
	m_caption->SetTextColor	(0xffffffff);                          // the spawn dialog's caption is white
	m_level_sel				= xr_new<CUIButton>();
	m_level_sel->SetAutoDelete(true);
	m_level_sel->Init		(c_x0 + 250, c_y0 + 33, 235, 24);   // below the frame's border band, above the list
	m_level_sel->SetFont	(font18());
	m_level_sel->SetTextColor(text_colour());
	m_level_sel->SetTextAlignment(CGameFont::alRight);
	m_level_sel->SetWindowName("level");
	m_level_sel->SetMessageTarget(this);
	AttachChild				(m_level_sel);

	m_list_frame			= xr_new<CUIFrameWindow>();
	m_list_frame->SetAutoDelete(true);
	m_list_frame->Init		("ui_frame_01", c_x0 + 36, c_y0 + 58, 449, 138);
	AttachChild				(m_list_frame);
	m_list					= xr_new<CUIListWnd>();
	m_list->SetAutoDelete	(true);
	m_list->Init			(c_x0 + 46, c_y0 + 66, 429, 122);
	m_list->SetItemHeight	(c_row_h);
	m_list->EnableScrollBar	(true);
	m_list->ShowSelectedItem(true);
	m_list->SetWindowName	("list");
	m_list->SetMessageTarget(this);
	AttachChild				(m_list);

	m_picture				= MakeStatic(36, 202, 88, 66, font16(), "picture");
	m_picture->SetStretchTexture(true);
	for (int i = 0; i < 4; ++i)
		m_info[i]			= MakeStatic(132, 200 + 17.f * i, 353, 17, font16(), "info");
	// The name field lies below the fourth info line (which ends at y=268) with a gap, and above the status
	// line (y=304): its frame is 30 units high, from y=271 (Q15).
	m_edit_label			= MakeStatic(36, 275, 96, c_row_h, font18(), "edit_label");
	m_edit_frame			= xr_new<CUIFrameWindow>();
	m_edit_frame->SetAutoDelete(true);
	m_edit_frame->Init		("ui_frame_01", c_x0 + 132, c_y0 + 271, 353, 30);
	AttachChild				(m_edit_frame);
	m_edit					= MakeEdit(140, 275, 338, "newname");
	m_status				= MakeStatic(36, 304, 449, 34, font16(), "status");
	m_status->SetTextComplexMode(true);
	m_notice				= MakeStatic(36, 462, 449, 17.f * c_notice_lines, font16(), "notice");
	m_notice->SetTextComplexMode(true);
	m_notice->SetTextColor	(warn_colour());
	m_notice->Show			(false);

	m_btn[0]				= MakeButton(36, c_row1_y, c_button_w, "primary", "Open");
	m_btn[1]				= MakeButton(187, c_row1_y, c_button_w, "new", "New");
	m_btn[2]				= MakeButton(338, c_row1_y, c_button_w, "back", "Back");
	m_btn[3]				= MakeButton(36, c_row2_y, c_button_w, "duplicate", "Duplicate");
	m_btn[4]				= MakeButton(187, c_row2_y, c_button_w, "rename", "Rename");
	m_btn[5]				= MakeButton(338, c_row2_y, c_button_w, "delete", "Delete");
	WizardBuild				();
}

// The browser covers the whole screen (P24): nothing of the stock menu beside its frame, nothing of a
// level behind it. The backdrop is the editor's panel colour, opaque, drawn through the editor's 2D
// renderer before the widgets; the dialog's window is the whole screen already, so nothing beside the
// frame can be clicked either.
void CBrowserDlg::Draw()
{
	if (const ui::SAtlas* atlas = RenderAtlas())
	{
		ui::CDrawList		list(atlas);
		const ui::SRect		screen = { 0.f, 0.f, float(Device.dwWidth), float(Device.dwHeight) };
		list.Rect			(screen, ui::kPanelFill | 0xFF000000);
		Render2D			(list);
	}
	CUIDialogWnd::Draw		();
}

// ---------------------------------------------------------------------------------------------
// Rows.

void CBrowserDlg::ClearRows()
{
	m_list->RemoveAll		();
	m_rows.clear			();
	m_row_grey.clear		();
	m_row_cells.clear		();
}

void CBrowserDlg::AddRow(LPCSTR c0, LPCSTR c1, LPCSTR c2, LPCSTR c3, bool grey, int data, bool warn)
{
	CUIListItemEx* item		= xr_new<CUIListItemEx>();
	item->SetAutoDelete		(true);
	m_list->AddItem<CUIListItemEx>(item);
	LPCSTR texts[4]			= { c0, c1, c2, c3 };
	for (int c = 0; c < 4; ++c)
	{
		CUIStatic* s		= xr_new<CUIStatic>();
		s->SetAutoDelete	(true);
		s->Init				(c_col[c], 0, c_col_w[c], c_row_h);
		s->SetFont			(c == 0 ? font18() : font16());
		s->SetTextColor		(grey ? grey_colour() : (warn && c == 2) ? warn_colour() : text_colour());
		string128			fitted;
		fit_text			(s->GetFont(), texts[c], c_col_w[c] - 4.f, fitted);
		s->SetText			(fitted);
		item->AttachChild	(s);
	}
	for (int c = 0; c < 4; ++c)
		m_row_cells.push_back(shared_str(texts[c] ? texts[c] : ""));
	m_rows.push_back		(data);
	m_row_grey.push_back	(grey);
}

void CBrowserDlg::AddLine(LPCSTR text, LPCSTR shown, bool grey, int data)
{
	CUIListItemEx* item		= xr_new<CUIListItemEx>();
	item->SetAutoDelete		(true);
	m_list->AddItem<CUIListItemEx>(item);
	CUIStatic* s			= xr_new<CUIStatic>();
	s->SetAutoDelete		(true);
	s->Init					(0, 0, c_col[3] + c_col_w[3], c_row_h);
	s->SetFont				(font18());
	s->SetTextColor			(grey ? grey_colour() : text_colour());
	string128				fitted;
	fit_text				(s->GetFont(), shown ? shown : text, c_col[3] + c_col_w[3] - 4.f, fitted);
	s->SetText				(fitted);
	item->AttachChild		(s);
	m_row_cells.push_back	(shared_str(text ? text : ""));
	for (int c = 1; c < 4; ++c)
		m_row_cells.push_back(shared_str(""));
	m_rows.push_back		(data);
	m_row_grey.push_back	(grey);
}

int CBrowserDlg::SelectedRow() const
{
	const int row			= m_list->GetSelectedItem();
	return (row >= 0 && row < int(m_rows.size())) ? row : -1;
}

void CBrowserDlg::SetRowSelected(int row)
{
	for (int i = 0; i < m_list->GetItemsCount(); ++i)
		m_list->GetItem(i)->SendMessage(m_list, s16(i == row ? LIST_ITEM_SELECT : LIST_ITEM_UNSELECT), NULL);
	m_list->SetSelectedItem	(row);
	if (row >= 0)
		m_list->ScrollToPos	(row);
}

// ---------------------------------------------------------------------------------------------
// Pages.

namespace {
	// A text for a static of that many lines. A text that does not fit them and holds a path loses the
	// beginning of that path, not the end of the text (P23): the file's name stays.
	void fit_lines(CUIStatic* s, LPCSTR text, float lines, string1024& shown)
	{
		strncpy_s			(shown, sizeof(shown), text, _TRUNCATE);
		const char* drive	= strstr(text, ":\\");
		if (!drive || drive == text)
			return;
		const int start		= int(drive - text) - 1;
		const int length	= xr_strlen(text);
		// The cut stays inside the path: it ends at the path's last backslash (before a second path, if any),
		// so that the text after the path is never cut.
		const char* next	= strstr(drive + 2, ":\\");
		const char* limit	= next ? next : text + length;
		const char* last	= drive + 1;
		for (const char* p = drive + 1; p < limit; ++p)
			if (*p == '\\')
				last		= p;
		const int max_cut	= int(last - text) - start - 3;
		// The lines of the static's width, less what wrapping at word ends loses.
		const float room	= lines * s->GetWidth() * 0.9f;
		for (int cut = 0; cut <= max_cut && start + cut < length - 8; cut += 2)
		{
			if (cut)
				_snprintf_s	(shown, sizeof(shown), _TRUNCATE, "%.*s...%s", start, text, text + start + cut + 3);
			float width		= s->GetFont()->SizeOf_(shown);
			UI()->ClientToScreenScaledWidth(width);
			if (width <= room)
				break;
		}
	}
}

namespace {
	// Keys separated by spaces or commas (the lists of the projects) as names separated by a comma and a space.
	std::string comma_names(LPCSTR spaced)
	{
		std::string out;
		for (LPCSTR p = spaced; *p; ++p)
		{
			if (*p == ' ' || *p == ',')
			{
				if (!out.empty() && out[out.size() - 1] != ' ')
					out += ", ";
			}
			else
				out += *p;
		}
		while (out.size() >= 2 && out.compare(out.size() - 2, 2, ", ") == 0)
			out.erase(out.size() - 2);
		return out;
	}
}

// An info line is one line of its static's width: a longer text ends with the ellipsis the list's cells
// have (fit_text), never running over the frame's right edge.
void CBrowserDlg::SetInfoLine(int line, LPCSTR text)
{
	string128				fitted;
	fit_text				(m_info[line]->GetFont(), text, m_info[line]->GetWidth() - 4.f, fitted);
	m_info[line]->SetText	(*shared_str(fitted));
}

// The status line has two lines (fit_lines). The dump keeps the whole text, up to its buffer: a longer
// text (statuses join keys, save names and errors) is cut, never refused.
void CBrowserDlg::SetStatus(LPCSTR text)
{
	strncpy_s				(m_status_text, sizeof(m_status_text), text ? text : "", _TRUNCATE);
	m_status->SetTextColor	(text_colour());
	string1024				shown;
	fit_lines				(m_status, m_status_text, 2.f, shown);
	m_status->SetText		(shown);
}

// The line under the buttons of the list (below the frame: the list page has no free room inside it, and
// a notice there is not mistaken for a row's status): saves a job set aside, a save with every numbered name
// taken, a way back that waits (TasEdJobs.h, JobSetAsideNotice), read
// from the disk each time the list is shown, so it stays while such a file lies in the saves folder and
// goes with the last one. No row's status replaces it. The editor never renames or deletes those files.
void CBrowserDlg::RefreshNotice()
{
	if (m_page != ePageList || !JobSetAsideNotice(m_notice_text))
		m_notice_text[0]	= 0;
	string1024				shown;
	fit_lines				(m_notice, m_notice_text, c_notice_lines, shown);
	m_notice->SetText		(shown);
	m_notice->Show			(m_notice_text[0] != 0);
}

void CBrowserDlg::ShowPage(EBrowserPage page)
{
	m_page					= page;
	m_delete_armed[0]		= 0;
	m_name_edit				= 0;
	SetKeyboardCapture		(m_edit, false);
	m_edit->CaptureFocus	(false);
	const bool list			= page == ePageList;
	const bool rows			= page != ePageNew;
	m_list_frame->Show		(rows);
	m_list->Show			(rows);
	m_level_sel->Show		(list);
	m_picture->Show			(list);
	for (int i = 0; i < 4; ++i)
	{
		// The job page shows no save picture: its facts start at the list's left edge.
		const float x		= page == ePageJob ? 36.f : 132.f;
		m_info[i]->SetWndRect(c_x0 + x, c_y0 + 200 + 17.f * i, 485.f - x, 17.f);
		m_info[i]->Show		(list);
	}
	m_edit_label->Show		(false);
	m_edit_frame->Show		(false);
	m_edit->Show			(false);
	for (int i = 0; i < 6; ++i)
	{
		m_btn[i]->Show		(i < 3 || list);
		m_btn[i]->Enable	(i < 3 || list);
	}
	for (int i = 0; i < 3; ++i)
		m_btn[i]->SetWndPos	(c_x0 + 36 + 151.f * i, c_y0 + (list ? c_row1_y : c_row2_y));
	RefreshNotice			();
	WizardShow				();
	switch (page)
	{
	case ePageList:
		m_caption->SetText	("TAS EDITOR");
		m_btn[1]->SetText	("New");
		m_btn[2]->SetText	("Back");
		FillList			();
		break;
	case ePageNew:
		m_caption->SetText	("NEW PROJECT");
		m_btn[0]->SetText	("Create");
		m_btn[1]->Show		(false);
		m_btn[2]->SetText	("Back");
		for (int i = 3; i < 6; ++i)
			m_btn[i]->Show	(false);
		SetStatus			("Choose the type, the level, the start and a name (a-z, 0-9, _).");
		break;
	case ePageSaves:
		m_caption->SetText	("CHOOSE A SAVE");
		m_btn[0]->SetText	("Choose");
		m_btn[1]->Show		(false);
		m_btn[2]->SetText	("Back");
		for (int i = 3; i < 6; ++i)
			m_btn[i]->Show	(false);
		FillSaves			();
		break;
	case ePageJob:
		m_caption->SetText	("NEW PROJECT");
		m_btn[0]->SetText	("Accept");
		m_btn[1]->SetText	("Cancel");
		m_btn[2]->SetText	("Back");
		for (int i = 3; i < 6; ++i)
			m_btn[i]->Show	(false);
		FillJob				();
		break;
	}
}

void CBrowserDlg::Refresh()
{
	if (m_page == ePageList || m_page == ePageSaves || m_page == ePageJob)
		ShowPage			(m_page);
}

// The list page: the level selector holds "" (all levels), the current level of a running game, and
// every level that has a level script.
void CBrowserDlg::FillList()
{
	ProjectList				(m_projects);
	shared_str current		= m_levels.empty() ? shared_str("") : m_levels[m_level];
	if (m_start_on_level)
	{
		// The selector starts on the running game's level, else on all levels.
		current				= g_pGameLevel ? shared_str(tasg::NormalizeLevelKey(*Level().name()).c_str()) : shared_str("");
		m_start_on_level	= false;
	}
	m_levels.clear			();
	m_levels.push_back		(shared_str(""));
	if (g_pGameLevel)
		m_levels.push_back	(shared_str(tasg::NormalizeLevelKey(*Level().name()).c_str()));
	for (u32 i = 0; i < m_projects.size(); ++i)
	{
		const SProject& p	= m_projects[i];
		if (p.script.type != tasg::eScriptLevel || !p.script.level_key[0])
			continue;
		if (std::find(m_levels.begin(), m_levels.end(), shared_str(p.script.level_key)) == m_levels.end())
			m_levels.push_back(shared_str(p.script.level_key));
	}
	m_level					= 0;
	for (u32 i = 0; i < m_levels.size(); ++i)
		if (m_levels[i] == current)
			m_level			= i;
	m_level_names.clear		();
	xr_vector<SLevelInfo>	graph_levels;
	LevelList				(graph_levels);
	for (u32 i = 0; i < m_levels.size(); ++i)
		m_level_names.push_back(level_display_name(m_levels[i], m_projects, graph_levels));
	m_level_sel->SetText	(*shared_str(make_string("< level: %s >", m_levels[m_level].size() ? *m_level_names[m_level] : "all levels").c_str()));

	ClearRows				();
	int select				= -1;
	for (u32 i = 0; i < m_projects.size(); ++i)
	{
		const SProject& p	= m_projects[i];
		if (m_levels[m_level].size() && p.script.type == tasg::eScriptLevel && m_levels[m_level] != shared_str(p.script.level_key))
			continue;
		string64			status;
		status_words		(p.status, status);
		if (p.active && p.script.type == tasg::eScriptLevel)
			strcat_s		(status, sizeof(status), ", active");
		// The mark of a project that does not start alone: how many other scripts start with it.
		if (p.active && p.also_starts_count)
			strcat_s		(status, sizeof(status), *shared_str(make_string(" +%u", p.also_starts_count).c_str()));
		// A file of the editor's own folder that replaces a file of the config folder of the same key.
		if (p.script.overrides)
			strcat_s		(status, sizeof(status), p.override_older ? ", override, older" : ", override");
		string32			date;
		file_date			(p.script.path, date);
		if (!xr_strcmp(p.script.key, m_selected_key))
			select			= int(m_rows.size());
		AddRow				(p.script.key, type_name(p.script.type, p.script.reload), status, date, false, int(i), p.override_older);
	}
	if (select < 0 && !m_rows.empty())
		select				= 0;
	SetRowSelected			(select);
	ListSelectionChanged	();
}

const SProject* CBrowserDlg::SelectedProject() const
{
	if (m_page != ePageList)
		return NULL;
	const int row			= SelectedRow();
	return row < 0 ? NULL : &m_projects[m_rows[row]];
}

// The info under the list, the primary button and the status line follow the selected row.
void CBrowserDlg::ListSelectionChanged()
{
	m_delete_armed[0]		= 0;
	const SProject* p		= SelectedProject();
	if (m_name_edit && (!p || xr_strcmp(p->script.key, m_name_edit_key)))
	{
		// A name typed for one project never renames or copies another (F2-M12): a click on another row
		// closes the field.
		m_name_edit			= 0;
		SetKeyboardCapture	(m_edit, false);
		m_edit->CaptureFocus(false);
		m_edit_label->Show	(false);
		m_edit_frame->Show	(false);
		m_edit->Show		(false);
	}
	for (int i = 0; i < 4; ++i)
		m_info[i]->SetText	("");
	m_picture->InitTexture	("ui\\ui_noise");
	if (!p)
	{
		m_selected_key[0]	= 0;
		m_btn[0]->SetText	("Open");
		m_btn[0]->Enable	(false);
		for (int i = 3; i < 6; ++i)
			m_btn[i]->Enable(false);
		SetStatus			(m_projects.empty() ? "No scripts yet: New makes one." : "No script on this level: the level selector shows the others.");
		NotePrimary			();
		return;
	}
	strcpy_s				(m_selected_key, sizeof(m_selected_key), p->script.key);
	const bool config		= p->script.root == 0;
	if (p->save.name[0] && p->save.valid)
	{
		if (save_picture_exists(p->save.name))
			m_picture->InitTexture(p->save.name);
		m_info[0]->SetText	(*shared_str(make_string("Save %s (%s)", p->save.name, p->save.level_name).c_str()));
	}
	else
		m_info[0]->SetText	(*shared_str(make_string("Save %s", p->save.name[0] ? p->save.name : "none").c_str()));
	m_info[1]->SetText		(*shared_str(make_string("%u %s, %s script%s", p->node_count, nodes_word(p->node_count), type_name(p->script.type, p->script.reload), config ? " in the config folder" : "").c_str()));
	if (p->script.overrides)
	{
		// The first line names the file this one hides (its end, when the path is long); the save moves to the second.
		const size_t length		= strlen(p->hidden_path);
		const char* tail		= length > 48 ? p->hidden_path + length - 45 : p->hidden_path;
		m_info[0]->SetText		(*shared_str(make_string("Override of %s%s", length > 48 ? "..." : "", tail).c_str()));
		m_info[1]->SetText		(*shared_str(make_string("%s, %u %s, %s script", p->save.name[0] ? p->save.name : "no save", p->node_count, nodes_word(p->node_count), type_name(p->script.type, p->script.reload)).c_str()));
	}
	if (p->has_stored_verify)
	{
		// A verification stored while the game outside replays without lockstep holds for the lockstep replay only.
		const char* const verified	= p->stored_lockstep_only ? "Verified (lockstep only)" : "Verified";
		m_info[2]->SetText	(p->stored_finish_seconds >= 0 ? *shared_str(make_string("%s, finish %.2f s", verified, p->stored_finish_seconds).c_str()) : verified);
	}
	else
		m_info[2]->SetText	("Not verified");
	// Spec 7.7: the other scripts the autostart would start with this one are named (outside the
	// editor they all run); without them, which project is the active one for its start.
	if (p->also_starts[0] && (p->active || p->script.type != tasg::eScriptLevel))
		SetInfoLine			(3, make_string(p->active ? "Active; also starts with it: %s" : "Not active; made active, it would start with: %s", comma_names(p->also_starts).c_str()).c_str());
	else if (p->also_starts[0])
	{
		// A level script that is not active: Make active switches the other level scripts of its start
		// off (ProjectSetActive), so only the scripts of the other kinds would still start with it.
		string256			off, stay;
		off[0] = stay[0]	= 0;
		string256			names;
		strcpy_s			(names, sizeof(names), p->also_starts);
		char* context		= NULL;
		for (char* key = strtok_s(names, " ", &context); key; key = strtok_s(NULL, " ", &context))
		{
			bool level		= false;
			for (u32 i = 0; i < m_projects.size(); ++i)
				if (!xr_strcmp(m_projects[i].script.key, key))
					level	= m_projects[i].script.type == tasg::eScriptLevel;
			char* list		= level ? off : stay;
			if (list[0])
				strcat_s	(list, sizeof(off), ", ");
			strcat_s		(list, sizeof(off), key);
		}
		if (off[0] && stay[0])
			SetInfoLine		(3, make_string("Not active; from its start now start: %s. Make active switches %s off", comma_names(p->also_starts).c_str(), off).c_str());
		else if (off[0])
			SetInfoLine		(3, make_string("Not active; from its start now start: %s, which Make active switches off", off).c_str());
		else
			SetInfoLine		(3, make_string("Not active; made active, it would start with: %s", stay).c_str());
	}
	else if (p->script.type == tasg::eScriptLevel)
		SetInfoLine			(3, (p->other_active[0] ? make_string("%s; also active from this start: %s", p->active ? "Active" : "Not active", comma_names(p->other_active).c_str())
							: std::string(p->active ? "Active: it starts by itself from its save" : "Not active: it does not start by itself")).c_str());

	// The primary button.
	LPCSTR caption			= "Open";
	bool enabled			= openable(*p);
	if (needs_save(*p))
	{
		caption				= "Assign save";
		enabled				= true;
	}
	else if (p->status == eProjStartMismatch)
		caption				= "Fix start";
	else if (wants_activation(*p))
		caption				= "Make active";
	m_btn[0]->SetText		(caption);
	m_btn[0]->Enable		(enabled);
	NotePrimary				();
	m_btn[3]->Enable		(true);
	m_btn[4]->Enable		(!config && !p->script.overrides);   // an override keeps its name
	m_btn[5]->Enable		(!config);

	// The status line: what the selected script needs.
	string256				text;
	if (p->status == eProjStartMismatch)
		_snprintf_s			(text, sizeof(text), _TRUNCATE, "%s. Fix start moves the zone to the save's position; Enter opens it as it is.", p->status_text);
	else if (p->status_text[0])
		strcpy_s			(text, sizeof(text), p->status_text);
	else if (g_pGameLevel && !m_from_session)
		strcpy_s			(text, sizeof(text), c_game_warning);
	else if (!xr_strcmp(caption, "Make active"))
		strcpy_s			(text, sizeof(text), "Make active switches the other level scripts of this start off; Enter opens it as it is.");
	else if (p->script.overrides)
		strcpy_s			(text, sizeof(text), "Enter opens, Delete removes the override, Duplicate copies it under another name, Esc leaves.");
	else
		strcpy_s			(text, sizeof(text), "Enter opens, Delete removes, F2 renames, Esc leaves.");
	// The note of a config-folder row only where the line would not say why the row is not ready.
	if (config && !p->status_text[0])
		_snprintf_s			(text, sizeof(text), _TRUNCATE, "%s %s", p->script.key, c_config_note);
	// A script of the config folder that has no save yet is the user's first case (bar.ltx): its line says what
	// it lacks and then the note, because Assign save is the first thing it needs (Q18).
	else if (config && needs_save(*p))
		_snprintf_s			(text, sizeof(text), _TRUNCATE, "%s; its changes of this config-folder file go to a copy of the same name in the editor's own folder.", p->status_text);
	// Opening replaces a running game whatever else the line says: the warning is kept (P8).
	if (g_pGameLevel && !m_from_session && !strstr(text, c_game_warning))
	{
		string256			joined;
		_snprintf_s			(joined, sizeof(joined), _TRUNCATE, "%s %s.", text, c_game_warning);
		strcpy_s			(text, sizeof(text), joined);
	}
	SetStatus				(text);
	if (p->override_older && !strncmp(text, "older than the file it hides", 28))
		m_status->SetTextColor(warn_colour());
}

void CBrowserDlg::CycleLevel(int step)
{
	if (m_levels.empty())
		return;
	// FillList keeps the level it finds by name.
	m_level					= (m_level + m_levels.size() + step) % m_levels.size();
	m_selected_key[0]		= 0;
	FillList				();
}

// The primary button does what its caption says.
void CBrowserDlg::Primary()
{
	const SProject* p		= SelectedProject();
	if (!p)
		return;
	if (needs_save(*p))
	{
		m_saves_for			= 2;
		strcpy_s			(m_saves_project, sizeof(m_saves_project), p->script.key);
		ShowPage			(ePageSaves);
		return;
	}
	if (p->status == eProjStartMismatch)
	{
		string256			error;
		string128			key;
		strcpy_s			(key, sizeof(key), p->script.key);
		if (!ProjectFixStartZone(key, error))
		{
			SetStatus		(error);
			return;
		}
		Msg					("%s browser fixed start %s", c_log_prefix, key);
		FlushLog			();
		FillList			();
		SetStatus			(*shared_str(make_string("%s: the start zone is now a small box around the actor of its save.", key).c_str()));
		return;
	}
	if (wants_activation(*p))
	{
		string256			error;
		string128			key;
		strcpy_s			(key, sizeof(key), p->script.key);
		if (!ProjectSetActive(key, error))
		{
			SetStatus		(error);
			return;
		}
		Msg					("%s browser activated %s", c_log_prefix, key);
		FlushLog			();
		FillList			();
		SetStatus			(*shared_str(make_string("%s is active; the other level scripts of its start are off.", key).c_str()));
		return;
	}
	OpenSelected			();
}

// Enter and a double click open the selected script as it is (a script that needs a save gets the
// save picker); "Make active" is the primary button's own action.
void CBrowserDlg::EnterRow()
{
	const SProject* p		= SelectedProject();
	if (!p)
		return;
	if (needs_save(*p))
		Primary				();
	else
		OpenSelected		();
}

// Opening replaces a running game (spec 10.4): the browser is stopped first, and a main menu over a
// level is closed before the session loads the save (P8).
void CBrowserDlg::OpenSelected()
{
	const SProject* p		= SelectedProject();
	if (!p)
		return;
	if (!openable(*p))
	{
		SetStatus			(p->status_text[0] ? p->status_text : "This script cannot be opened.");
		return;
	}
	string128				key;
	strcpy_s				(key, sizeof(key), p->script.key);
	stop_dialog				(true);                  // the session registers its host in RequestOpen
	if (g_pGameLevel && MainMenu()->IsActive())
		Console->Execute	("main_menu off");
	string256				error;
	if (!Session().RequestOpen(key, error))
	{
		Msg					("%s error: %s", c_log_prefix, error);
		FlushLog			();
		show_in_menu		();
		SetStatus			(error);
		return;
	}
	report_shown			();                      // not shown; the session's host holds the game now
	strcpy_s				(s_session_key, sizeof(s_session_key), key);
	m_from_session			= false;
	s_held_level			= NULL;
	Msg						("%s browser opens %s", c_log_prefix, key);
	FlushLog				();
}

void CBrowserDlg::DeleteSelected()
{
	const SProject* p		= SelectedProject();
	if (!p)
		return;
	if (p->script.root == 0)
	{
		SetStatus			(*shared_str(make_string("%s %s; %s.", p->script.key, c_config_refusal, c_config_delete).c_str()));
		return;
	}
	// The question is answered only by a press half a second or more after it appeared: the second
	// click of a double click, or a bouncing mouse switch, shows it again (F2-I2).
	const u32 now			= Device.dwTimeContinual;
	if (xr_strcmp(m_delete_armed, p->script.key) || now - m_delete_armed_time < c_delete_confirm_ms)
	{
		m_delete_armed_time	= now;
		string128			key;
		strcpy_s			(key, sizeof(key), p->script.key);
		if (p->script.overrides)
			SetStatus		(*shared_str(make_string("Press Delete again to remove the override %s; the file of the config folder stays and will be listed again", key).c_str()));
		else
			SetStatus		(*shared_str(make_string("Press Delete again to remove %s", key).c_str()));
		strcpy_s			(m_delete_armed, sizeof(m_delete_armed), key);
		return;
	}
	string128				key;
	strcpy_s				(key, sizeof(key), p->script.key);
	string256				error;
	string128				save;
	strcpy_s				(save, sizeof(save), p->save.name);
	m_delete_armed[0]		= 0;
	if (!ProjectDelete(key, error))
	{
		// The script may be gone although the operation failed (a recovery copy or the save stayed):
		// the list is read again, so that no row of a deleted script stays.
		Msg					("%s error: %s", c_log_prefix, error);
		FlushLog			();
		FillList			();
		SetStatus			(error);
		return;
	}
	Msg						("%s browser deleted %s", c_log_prefix, key);
	FlushLog				();
	m_selected_key[0]		= 0;
	FillList				();
	// ProjectDelete removes only a tas_ save that no other script names: say what happened.
	if (!save[0])
		SetStatus			(*shared_str(make_string("%s was removed.", key).c_str()));
	else if (SaveExists(save))
		SetStatus			(*shared_str(make_string("%s was removed; its save %s was kept.", key, save).c_str()));
	else
		SetStatus			(*shared_str(make_string("%s was removed with its project save.", key).c_str()));
}

void CBrowserDlg::TakeBackDelete()
{
	if (!m_delete_armed[0])
		return;
	m_delete_armed[0]		= 0;
	SetStatus				("Nothing was deleted.");
}

// The second press of a double click on the primary button (or on the list) lands after the first one
// changed the caption or the page: it must not act on what it now shows (the I2 ruling's half second,
// applied to the primary button and the list's double click). Noted in ListSelectionChanged, at every
// frame (Update) and before a click is judged, so ShowPage needs no call of its own.
void CBrowserDlg::NotePrimary()
{
	LPCSTR caption			= m_btn[0]->GetText() ? m_btn[0]->GetText() : "";
	const u32 now			= Device.dwTimeContinual;
	if (m_primary_page != m_page)
		m_page_time			= now;
	if (m_primary_page != m_page || xr_strcmp(m_primary_caption, caption))
		m_primary_time		= now;
	m_primary_page			= m_page;
	strncpy_s				(m_primary_caption, sizeof(m_primary_caption), caption, _TRUNCATE);
}

bool CBrowserDlg::TooSoon(bool page_only)
{
	NotePrimary				();
	if (Device.dwTimeContinual - (page_only ? m_page_time : m_primary_time) >= c_delete_confirm_ms)
		return false;
	Msg						("%s browser %s too soon after the %s changed: nothing done", c_log_prefix, page_only ? "double click" : "primary", page_only ? "page" : "caption or the page");
	FlushLog				();
	// Only the status of what the button or the row now does.
	if (m_page == ePageList)
		ListSelectionChanged();
	else if (m_page == ePageSaves)
		SavesSelectionChanged();
	return true;
}

// Rename (F2) and Duplicate ask for the new name in the line above the status line.
void CBrowserDlg::StartNameEdit(bool rename)
{
	const SProject* p		= SelectedProject();
	if (!p)
		return;
	if (rename && p->script.root == 0)
	{
		SetStatus			(*shared_str(make_string("%s %s; %s.", p->script.key, c_config_refusal, c_config_rename).c_str()));
		return;
	}
	if (rename && p->script.overrides)
	{
		// An override keeps the key of the file it hides (ProjectRename refuses it): said at F2, before a name is typed.
		SetStatus			(*shared_str(make_string("%s is the override of a file of the game's config folder and keeps its name; %s.", p->script.key, c_config_rename).c_str()));
		return;
	}
	m_name_edit				= rename ? 1 : 2;
	strcpy_s				(m_name_edit_key, sizeof(m_name_edit_key), p->script.key);
	m_edit_label->SetText	(rename ? "Rename to" : "Copy as");
	m_edit_label->Show		(true);
	m_edit_frame->Show		(true);
	m_edit->Show			(true);
	m_edit->SetText			(rename ? p->script.key : *shared_str(make_string("%s_copy", p->script.key).c_str()));
	SetKeyboardCapture		(m_edit, true);
	m_edit->CaptureFocus	(true);              // after the capture: taking it again drops the focus (UIWindow.cpp)
	SetStatus				("Type the new name (a-z, 0-9, _), Enter confirms, Esc goes back.");
}

void CBrowserDlg::CommitNameEdit()
{
	if (!m_name_edit)
		return;
	string128				name;
	strncpy_s				(name, sizeof(name), m_edit->GetText(), _TRUNCATE);
	string256				error;
	const bool rename		= m_name_edit == 1;
	const bool ok			= rename ? ProjectRename(m_name_edit_key, name, error) : ProjectDuplicate(m_name_edit_key, name, error);
	if (!ok)
	{
		SetStatus			(error);
		SetKeyboardCapture	(m_edit, true);
		m_edit->CaptureFocus(true);              // after the capture: taking it again drops the focus (UIWindow.cpp)
		return;
	}
	Msg						("%s browser %s %s %s", c_log_prefix, rename ? "renamed" : "duplicated", m_name_edit_key, name);
	FlushLog				();
	string128				old_key;
	strcpy_s				(old_key, sizeof(old_key), m_name_edit_key);
	strcpy_s				(m_selected_key, sizeof(m_selected_key), name);
	ShowPage				(ePageList);
	// A copy that names the original's save (missing or unreadable) says so: ProjectDuplicate's note.
	SetStatus				(*shared_str((error[0] && !rename ? make_string("%s was copied to %s; %s.", old_key, name, error)
								: make_string(rename ? "%s is now %s." : "%s was copied to %s.", old_key, name)).c_str()));
}

// ---------------------------------------------------------------------------------------------
// The save picker: the user's saves (project saves left out, P11), on the level the choice needs;
// the quicksave, the autosave and unreadable saves greyed with the reason.

void CBrowserDlg::FillSaves()
{
	SaveList				(m_saves, false);
	string64				level;
	level[0]				= 0;
	if (m_saves_for == 2)
	{
		for (u32 i = 0; i < m_projects.size(); ++i)
			if (!xr_strcmp(m_projects[i].script.key, m_saves_project) && m_projects[i].script.type == tasg::eScriptLevel)
				strcpy_s	(level, sizeof(level), m_projects[i].script.level_key);
	}
	else if (m_saves_for == 0 || !WizardArrival())
		WizardLevel			(level);                   // the wizard's level of a level script, else empty
	// The base game of an arrival is a save on any level (the one the actor arrives from, as a rule): no
	// filter then (F2-I3). A base game is loaded by the job, never copied into the project.
	const bool base			= m_saves_for == 1;
	// The level is named as everywhere else (l05_bar), not by its key (l05bar).
	string64				level_shown;
	strcpy_s				(level_shown, sizeof(level_shown), level);
	if (level[0])
	{
		xr_vector<SLevelInfo>	graph_levels;
		LevelList			(graph_levels);
		const shared_str key(tasg::NormalizeLevelKey(level).c_str());
		const shared_str shown	= level_display_name(key, m_projects, graph_levels);
		if (shown != key)
			strncpy_s		(level_shown, sizeof(level_shown), *shown, _TRUNCATE);
	}
	ClearRows				();
	for (u32 i = 0; i < m_saves.size(); ++i)
	{
		const SSaveInfo& s	= m_saves[i];
		// The wizard holds the level's name (l05_bar), a script its key (l05bar): both are compared as keys.
		if (level[0] && s.valid && tasg::NormalizeLevelKey(s.level_name) != tasg::NormalizeLevelKey(level))
			continue;
		string32			date;
		unix_date			(s.file_time, date);
		string256			same_level;
		const bool same		= !s.refused_source && SaveRefusedAsBase(s, same_level);
		const bool grey		= !s.valid || s.refused_source || same;
		AddRow				(s.name, s.valid ? s.level_name : "-", s.refused_source ? "not usable" : same ? "target level" : s.valid ? "" : "unreadable", date, grey, int(i));
	}
	SetRowSelected			(m_rows.empty() ? -1 : 0);
	// An empty picker for a base game says what a base game is too (the base picker of an arrival has no level filter).
	SetStatus				(m_rows.empty() && base && !level[0] ? "You have no saves: the base game is one of your saves, loaded by the job and not copied into the project."
							: m_rows.empty() ? *shared_str(make_string(base ? "None of your saves is on %s: the base game is loaded by the job and not copied into the project." : "None of your saves is on %s.", level[0] ? level_shown : "any level").c_str())
							: *shared_str(make_string(base ? "Your saves%s%s: the base game is loaded by the job and not copied into the project."
								: "Your saves%s%s; the project gets its own copy.", level[0] ? " on " : "", level_shown).c_str()));
	m_btn[0]->Enable		(!m_rows.empty());
}

// W0 (plan 2026-12-03-tas-loot-live-vs-true, 2): in the base picker of a level_hardreload or level_reload arrival, a save
// on the target level is greyed with the job's refusal sentence (a plain level arrival takes it, with a warning).
bool CBrowserDlg::SaveRefusedAsBase(const SSaveInfo& s, string256& out_sentence)
{
	out_sentence[0]			= 0;
	string64				level;
	if (m_saves_for != 1 || !s.valid || !WizardRefusesSameLevelBase(level) || !level[0]
		|| tasg::NormalizeLevelKey(s.level_name) != tasg::NormalizeLevelKey(level))
		return false;
	_snprintf_s				(out_sentence, sizeof(out_sentence), _TRUNCATE, "base save '%s' is already on '%s': an arrival starts on another level; use a save from before the level changer", s.name, level);
	return true;
}

// A greyed save gives its reason in the status line as soon as its row is selected (the brief).
void CBrowserDlg::SavesSelectionChanged()
{
	const int row			= SelectedRow();
	if (row < 0)
		return;
	const SSaveInfo& s		= m_saves[m_rows[row]];
	string256				same_level;
	if (s.refused_source)
	{
		string256			sentence;
		SaveRefusedSentence	(s.name, sentence);
		SetStatus			(sentence);
	}
	else if (SaveRefusedAsBase(s, same_level))
		SetStatus			(same_level);
	else if (!s.valid)
		SetStatus			(*shared_str(make_string("%s cannot be used: %s", s.name, s.problem).c_str()));
	else
		SetStatus			(*shared_str(make_string(m_saves_for == 1 ? "%s: Choose makes it the base game the job loads." : "%s: Choose gives the project its own copy.", s.name).c_str()));
}

void CBrowserDlg::ChooseSave()
{
	const int row			= SelectedRow();
	if (row < 0)
		return;
	const SSaveInfo& s		= m_saves[m_rows[row]];
	if (s.refused_source)
	{
		string256			sentence;
		SaveRefusedSentence	(s.name, sentence);
		SetStatus			(sentence);
		return;
	}
	if (!s.valid)
	{
		SetStatus			(*shared_str(make_string("%s cannot be used: %s", s.name, s.problem).c_str()));
		return;
	}
	string256				same_level;
	if (SaveRefusedAsBase(s, same_level))
	{
		SetStatus			(same_level);
		return;
	}
	string128				name;
	strcpy_s				(name, sizeof(name), s.name);
	if (m_saves_for == 2)
	{
		string256			error;
		if (!ProjectAssignSave(m_saves_project, name, error))
		{
			SetStatus		(error);
			return;
		}
		Msg					("%s browser assigned %s to %s", c_log_prefix, name, m_saves_project);
		FlushLog			();
		strcpy_s			(m_selected_key, sizeof(m_selected_key), m_saves_project);
		ShowPage			(ePageList);
		SetStatus			(*shared_str(make_string("%s now starts from a copy of %s.", m_saves_project, name).c_str()));
		return;
	}
	string256				ignored;
	WizardSet				(m_saves_for == 0 ? "save" : "base", name, ignored);
	ShowPage				(ePageNew);
}

// ---------------------------------------------------------------------------------------------
// The job page: the job's status lines as steps.

void CBrowserDlg::FillJob()
{
	ClearRows				();
	// A step is one line over the whole list. The acceptance step names its numbers below the list, one
	// fact per line, where they are never cut (P10).
	static const char c_accept_step[] = "waiting for acceptance:";
	for (u32 i = 0; i < m_job_lines.size(); ++i)
	{
		LPCSTR line			= *m_job_lines[i];
		const bool accept	= !strncmp(line, c_accept_step, sizeof(c_accept_step) - 1);
		AddLine				(line, accept ? "waiting for acceptance: the numbers are below" : NULL, i + 1 < m_job_lines.size(), int(i));
	}
	SetRowSelected			(m_rows.empty() ? -1 : int(m_rows.size()) - 1);
	string128				facts[4];
	const bool judged		= JobAcceptanceFacts(facts);
	for (int i = 0; i < 4; ++i)
	{
		m_info[i]->Show		(judged);
		m_info[i]->SetText	(judged ? facts[i] : "");
	}
	const bool active		= JobActive();
	m_btn[0]->Enable		(JobWaitsForAcceptance());
	m_btn[1]->Enable		(active);
	m_btn[2]->Enable		(!active);
	string256				status;
	JobStatus				(status);
	if (JobWaitsForAcceptance())
		SetStatus			("Accept saves the settled position as the project's start; Cancel ends the job.");
	else if (active)
		SetStatus			("The job runs; Cancel ends it and gives the game back.");
	else
		SetStatus			(!xr_strcmp(status, "done") ? "The project is ready: Back shows it in the list." : status);
}

// Back from the job page, by the button or Esc: after a job in a level the list is shown in the main
// menu over that level, not over the running level.
void CBrowserDlg::JobBack()
{
	if (s_in_hud)
	{
		stop_dialog			(true);
		show_in_menu		();
	}
	// The list after a job shows the new project selected: a selector on another level goes to the level of
	// the project (the wizard left its name in m_selected_key), or the project would be filtered out (Q11).
	// The level is written into m_levels[m_level] as the level wanted: FillList rebuilds m_levels and reads
	// that entry back by name, so the entry is only a hint for the next FillList.
	if (m_selected_key[0] && !m_levels.empty() && m_levels[m_level].size())
	{
		xr_vector<SProject>	projects;
		ProjectList			(projects);
		for (u32 i = 0; i < projects.size(); ++i)
			if (!xr_strcmp(projects[i].script.key, m_selected_key) && projects[i].script.type == tasg::eScriptLevel && projects[i].script.level_key[0])
				m_levels[m_level]	= shared_str(projects[i].script.level_key);
	}
	ShowPage				(ePageList);
}

void CBrowserDlg::UpdateJob()
{
	string256				status;
	JobStatus				(status);
	if (!status[0])
		return;
	const bool waits		= JobWaitsForAcceptance();
	if (m_job_lines.empty() || xr_strcmp(*m_job_lines.back(), status) || m_btn[0]->IsEnabled() != waits || m_btn[2]->IsEnabled() == JobActive())
	{
		if (m_job_lines.empty() || xr_strcmp(*m_job_lines.back(), status))
			m_job_lines.push_back(shared_str(status));
		FillJob				();
	}
}

void CBrowserDlg::Update()
{
	CUIDialogWnd::Update	();
	NotePrimary				();
	if (m_page == ePageJob)
		UpdateJob			();
}

// ---------------------------------------------------------------------------------------------
// Input. Keys act on press (P8); every key is taken, so no key of the stock menu is reached.

bool CBrowserDlg::OnKeyboard(int dik, EUIMessages keyboard_action)
{
	if (keyboard_action != WINDOW_KEY_PRESSED)
	{
		CUIDialogWnd::OnKeyboard(dik, keyboard_action);
		return true;
	}
	CUIEditBox* focused		= smart_cast<CUIEditBox*>(m_pKeyboardCapturer);
	if (dik == DIK_ESCAPE)
	{
		// Esc goes back one page, also from a name field (P9), and closes from the first page.
		if (focused)
		{
			focused->CaptureFocus(false);
			SetKeyboardCapture(focused, false);
		}
		if (m_page == ePageList && m_delete_armed[0])
			TakeBackDelete	();                  // Esc answers the question of Delete with no; the browser stays
		else if (m_page == ePageList && m_name_edit)
			ShowPage		(ePageList);
		else if (m_page == ePageList)
			BrowserClose	();
		else if (m_page == ePageSaves)
			ShowPage		(m_saves_for == 2 ? ePageList : ePageNew);
		else if (m_page == ePageJob && JobActive())
			SetStatus		("The job runs; Cancel ends it and gives the game back.");
		else if (m_page == ePageJob)
			JobBack			();
		else
			ShowPage		(ePageList);
		return true;
	}
	if (focused)
	{
		CUIDialogWnd::OnKeyboard(dik, keyboard_action);
		return true;
	}
	// A mouse press is a key press here (CHudInput, the stock dialog holder): the press that starts a click
	// on the Delete button must not take back the question that the button's last click asked, or the
	// button asks again at every click and never removes (Q5). A press anywhere else still does.
	bool keeps_question		= dik == DIK_DELETE;
	if (dik >= MOUSE_1 && dik <= MOUSE_3)
	{
		Frect				button;
		Fvector2			pos = GetUICursor()->GetPos();
		keeps_question		= m_page == ePageList && PointTarget("delete", button) && button.in(pos);
	}
	if (!keeps_question)
		TakeBackDelete			();
	switch (dik)
	{
	case DIK_RETURN:
	case DIK_NUMPADENTER:
		if (m_page == ePageList)		EnterRow();
		else if (m_page == ePageSaves)	ChooseSave();
		else if (m_page == ePageNew)	WizardCreate();
		else if (m_page == ePageJob)
		{
			// Enter does what the page's first enabled button does: Accept while the job waits, Back
			// once it has ended.
			string256		error;
			if (JobWaitsForAcceptance())
			{
				if (!JobAccept(error))
					SetStatus	(error);
			}
			else if (!JobActive())
				JobBack		();
		}
		break;
	case DIK_UP:
	case DIK_DOWN:
		if (m_page == ePageList || m_page == ePageSaves)
		{
			const int count	= int(m_rows.size());
			int row			= SelectedRow();
			if (count)
			{
				row			= row < 0 ? 0 : (row + (dik == DIK_UP ? count - 1 : 1)) % count;
				SetRowSelected(row);
				if (m_page == ePageList)
					ListSelectionChanged();
				else
					SavesSelectionChanged();
			}
		}
		break;
	case DIK_LEFT:
	case DIK_RIGHT:
		if (m_page == ePageList)
			CycleLevel		(dik == DIK_LEFT ? -1 : 1);
		break;
	case DIK_DELETE:
		if (m_page == ePageList)
			DeleteSelected	();
		break;
	case DIK_F2:
		if (m_page == ePageList)
			StartNameEdit	(true);
		break;
	default:
		CUIDialogWnd::OnKeyboard(dik, keyboard_action);
		break;
	}
	return true;
}

void CBrowserDlg::Click(CUIWindow* control)
{
	if (control != m_btn[5])
		TakeBackDelete			();
	if (control == m_level_sel)
	{
		CycleLevel			(1);
		return;
	}
	if (WizardOwns(control))
	{
		WizardCycle			(control, 1);
		return;
	}
	const int b				= int(std::find(m_btn, m_btn + 6, control) - m_btn);
	if (b >= 6 || (b == 0 && TooSoon(false)))
		return;
	switch (m_page)
	{
	case ePageList:
		if (b == 0)			Primary();
		else if (b == 1)	{ WizardDefaults(); ShowPage(ePageNew); }
		else if (b == 2)	BrowserClose();
		else if (b == 3)	StartNameEdit(false);
		else if (b == 4)	StartNameEdit(true);
		else if (b == 5)	DeleteSelected();
		break;
	case ePageNew:
		if (b == 0)			WizardCreate();
		else if (b == 2)	ShowPage(ePageList);
		break;
	case ePageSaves:
		if (b == 0)			ChooseSave();
		else if (b == 2)	ShowPage(m_saves_for == 2 ? ePageList : ePageNew);
		break;
	case ePageJob:
		{
			string256		error;
			if (b == 0 && !JobAccept(error))		SetStatus(error);
			else if (b == 1 && !JobCancel(error))	SetStatus(error);
				else if (b == 2)
				JobBack		();
		}
		break;
	}
}

void CBrowserDlg::SendMessage(CUIWindow* pWnd, s16 msg, void* pData)
{
	if (msg == BUTTON_CLICKED && pWnd != m_list)
		Click				(pWnd);
	else if (pWnd == m_list && msg == LIST_ITEM_CLICKED)
	{
		if (m_page == ePageList)
			ListSelectionChanged();
		else if (m_page == ePageSaves)
			SavesSelectionChanged();
	}
	else if (pWnd == m_list && msg == WINDOW_LBUTTON_DB_CLICK)
	{
		// The engine raises the list's double click for two quick presses anywhere in its rectangle, the
		// scroll bar and the empty part below the rows included (CUIWindow::OnMouse): it acts only when the
		// pointer is over a shown row and that row is the selected one. The rows leave the scroll bar's
		// width out (CUIListWnd::Init).
		const int row			= SelectedRow();
		bool on_row				= false;
		if (row >= 0 && m_list->GetItem(row)->IsShown())
		{
			Frect				item, list;
			m_list->GetItem(row)->GetAbsoluteRect(item);
			m_list->GetAbsoluteRect(list);
			Fvector2 pos		= GetUICursor()->GetPos();
			on_row				= item.in(pos) && list.in(pos);
		}
		Msg						("%s browser double click %s the selected row", c_log_prefix, on_row ? "on" : "outside");
		if (!on_row || TooSoon(true))
			return;
		if (m_page == ePageList)		EnterRow();
		else if (m_page == ePageSaves)	ChooseSave();
	}
	else if (msg == EDIT_TEXT_CHANGED)
		WizardNameChanged	(smart_cast<CUIEditBox*>(pWnd));
	else if (msg == EDIT_TEXT_COMMIT)
	{
		if (pWnd == m_edit)
			CommitNameEdit	();
		else if (m_page == ePageNew)
			WizardCreate	();
	}
}

bool CBrowserDlg::SelectKey(LPCSTR key)
{
	for (u32 row = 0; row < m_rows.size(); ++row)
	{
		LPCSTR name			= m_page == ePageList ? m_projects[m_rows[row]].script.key : m_page == ePageSaves ? m_saves[m_rows[row]].name : "";
		if (!xr_strcmp(name, key))
		{
			// What a click on the row does: the list selects it and tells the dialog.
			m_list->SendMessage(m_list->GetItem(int(row)), BUTTON_CLICKED, NULL);
			return true;
		}
	}
	return false;
}

bool CBrowserDlg::SetField(LPCSTR name, LPCSTR value, string256& out_error)
{
	if (!xr_strcmp(name, "newname"))
	{
		if (!m_edit->IsShown())
		{
			strcpy_s		(out_error, sizeof(out_error), "no name is asked for");
			return false;
		}
		m_edit->SetText		(value);
		return true;
	}
	return WizardSet		(name, value, out_error);
}

CUI3tButton* CBrowserDlg::ButtonByName(LPCSTR name)
{
	for (int i = 0; i < 6; ++i)
		if (!xr_strcmp(*m_btn[i]->WindowName(), name) || !_stricmp(m_btn[i]->GetText() ? m_btn[i]->GetText() : "", name))
			return m_btn[i];
	return NULL;
}

// "tas_editor_browser input point <name>": a shown button, "scrollbar" (the middle of the list's scroll
// bar, while it is shown), "row" (the middle of the selected row, scrolled into view as a user would) or
// "scrollrow" (the scroll bar at the selected row's height).
bool CBrowserDlg::PointTarget(LPCSTR name, Frect& out)
{
	if (!xr_strcmp(name, "scrollrow"))
	{
		// The scroll bar at the height of the selected row: the row's width leaves the scroll bar out.
		Frect				bar, row;
		if (!PointTarget("row", row) || !PointTarget("scrollbar", bar))
			return false;
		out.set				(bar.x1, row.y1, bar.x2, row.y2);
		return true;
	}
	if (!xr_strcmp(name, "scrollbar"))
	{
		for (WINDOW_LIST::const_iterator it = m_list->GetChildWndList().begin(); it != m_list->GetChildWndList().end(); ++it)
			if (smart_cast<CUIScrollBar*>(*it) && (*it)->IsShown())
			{
				(*it)->GetAbsoluteRect(out);
				return true;
			}
		return false;
	}
	if (!xr_strcmp(name, "row"))
	{
		const int row			= SelectedRow();
		if (row < 0 || !m_list->IsShown())
			return false;
		if (!m_list->GetItem(row)->IsShown())
			m_list->ScrollToPos	(row);
		m_list->GetItem(row)->GetAbsoluteRect(out);
		return true;
	}
	CUI3tButton* b				= ButtonByName(name);
	if (!b || !b->IsShown())
		return false;
	b->GetAbsoluteRect			(out);
	return true;
}

void CBrowserDlg::Dump()
{
	static const char* const pages[4] = { "list", "new", "saves", "job" };
	Msg						("%s browser page=%s holder=%s level_loaded=%d level=%s session=%d", c_log_prefix, pages[m_page], s_in_hud ? "hud" : "menu",
							g_pGameLevel ? 1 : 0, m_page == ePageList && !m_levels.empty() && m_levels[m_level].size() ? *m_levels[m_level] : "all", SessionActive() ? 1 : 0);
	if (m_page != ePageNew)
		for (u32 row = 0; row < m_rows.size(); ++row)
		{
			// The full texts: a cell may show them cut to its column.
			LPCSTR c[4];
			for (int n = 0; n < 4; ++n)
				c[n]		= m_row_cells[row * 4 + n].size() ? *m_row_cells[row * 4 + n] : "";
			Msg				("%s browser row %s | %s | %s | %s | grey=%d selected=%d", c_log_prefix, c[0], c[1], c[2], c[3], m_row_grey[row] ? 1 : 0, int(row) == SelectedRow() ? 1 : 0);
		}
	if (m_page == ePageList)
		Msg					("%s browser selector %s", c_log_prefix, m_level_sel->GetText() ? m_level_sel->GetText() : "");
	if (m_page == ePageList || m_page == ePageJob)
		for (int i = 0; i < 4; ++i)
			if (m_info[i]->IsShown())
				Msg			("%s browser info %d %s", c_log_prefix, i, m_info[i]->GetText() ? m_info[i]->GetText() : "");
	Msg						("%s browser screen cursor=%d overlays_hidden=%d", c_log_prefix, GetUICursor()->IsVisible() ? 1 : 0, g_tas_editor_hide_overlays ? 1 : 0);
	if (m_page == ePageNew)
		WizardDump			();
	if (m_edit->IsShown())
	{
		Msg					("%s browser field newname value=%s", c_log_prefix, m_edit->GetText());
		// Where the field's frame and the last info line lie (the dialog's units): they must not overlap.
		Frect				info, frame;
		m_info[3]->GetAbsoluteRect(info);
		m_edit_frame->GetAbsoluteRect(frame);
		Msg					("%s browser field layout info_bottom=%.0f frame_top=%.0f frame_bottom=%.0f", c_log_prefix, info.y2, frame.y1, frame.y2);
	}
	Msg						("%s browser status %s", c_log_prefix, m_status_text);
	if (m_notice->IsShown())
		Msg					("%s browser notice %s", c_log_prefix, m_notice_text);
	for (int i = 0; i < 6; ++i)
		if (m_btn[i]->IsShown())
			Msg				("%s browser button %s caption=%s enabled=%d", c_log_prefix, *m_btn[i]->WindowName(), m_btn[i]->GetText(), m_btn[i]->IsEnabled() ? 1 : 0);
	Msg						("%s browser stock shown=%d", c_log_prefix, s_stock && s_stock->IsShown() ? 1 : 0);
	Msg						("%s browser dump end", c_log_prefix);
	FlushLog				();
}

// ---------------------------------------------------------------------------------------------
// The entry points.

void BrowserOpen()
{
	sync					();
	if (SessionActive())
	{
		Msg					("%s error: an editing session is open; tas_editor_close ends it (a session opened from the browser returns to it)", c_log_prefix);
		FlushLog			();
		report_shown		();
		return;
	}
	// The demo editor holds the game: no TAS browser then (design 2026-12-14-srm-demos, C.3). Being shown holds the
	// srm demo owner "tas_editor" (show_in_menu, show_in_hud report it).
	LPCSTR srm_owner		= TASEditorOtherOwner();
	if (srm_owner)
	{
		Msg					("%s error: %s holds the game", c_log_prefix, srm_owner);
		FlushLog			();
		report_shown		();
		return;
	}
	CBrowserDlg* d			= dialog();
	if (JobActive() && g_pGameLevel && !MainMenu()->IsActive())
	{
		if (show_in_hud())
		{
			d->m_job_hud	= true;
			d->ShowPage		(ePageJob);
		}
		else
			report_shown	();
		return;
	}
	const bool returning	= s_session_key[0] != 0 && BrowserHoldsSessionLevel();
	if (!show_in_menu())
		return;
	d->m_from_session		= returning;
	d->m_job_hud			= false;
	d->m_start_on_level		= true;
	if (!returning)
		s_session_key[0]	= 0;
	// The list page reads the saves a job set aside from the disk (RefreshNotice).
	d->ShowPage				(ePageList);
	Msg						("%s browser open%s", c_log_prefix, g_pGameLevel ? " over a level" : "");
	FlushLog				();
}

void BrowserClose()
{
	sync					();
	if (!s_dlg)
		return;
	const bool suspended	= s_dlg->m_from_session && BrowserHoldsSessionLevel();
	stop_dialog				();
	s_dlg->m_from_session	= false;
	s_session_key[0]		= 0;
	s_held_level			= NULL;
	Msg						("%s browser closed%s", c_log_prefix, suspended ? ": the session's level is left" : "");
	FlushLog				();
	// The level a session left behind is not a game of the user's: leaving the browser ends it.
	if (suspended)
		Console->Execute	("disconnect");
}

bool BrowserHoldsSessionLevel()
{
	return s_held_level && g_pGameLevel == s_held_level;
}

void BrowserDropSessionLevel()
{
	s_held_level			= NULL;
}

void BrowserOnLevelDestroy()
{
	s_held_level			= NULL;
}

void BrowserLeaveForSession()
{
	sync					();
	if (!s_dlg || !really_shown())
	{
		// Without the browser, a main menu over a running game is closed as well (F2-M9), so that the
		// session's boot runs in the level's frames, as after the browser's own Open.
		if (g_pGameLevel && MainMenu()->IsActive() && !BrowserHoldsSessionLevel())
			Console->Execute("main_menu off");
		return;
	}
	stop_dialog				();
	s_dlg->m_from_session	= false;
	s_held_level			= NULL;
	if (g_pGameLevel && MainMenu()->IsActive())
		Console->Execute	("main_menu off");
	Msg						("%s browser left for a session opened by the console", c_log_prefix);
	FlushLog				();
}

bool BrowserIsOpen()
{
	sync					();
	return really_shown();
}

bool BrowserTakesClose(LPCSTR script_key)
{
	if (!s_session_key[0] || xr_strcmp(s_session_key, script_key) || !g_pGameLevel)
	{
		s_session_key[0]	= 0;
		return false;
	}
	return true;
}

void BrowserAdoptSession(LPCSTR script_key)
{
	if (script_key && script_key[0])
		strcpy_s			(s_session_key, sizeof(s_session_key), script_key);
	else
		s_session_key[0]	= 0;
}

// Called by TasEdSessionBoot.cpp before a session that comes back to the browser gives the game back: the srm demo
// owner is not freed between the session's end and the browser's return (BrowserReturnFromSession or BrowserOpen
// report what came of it).
void BrowserHoldForReturn()
{
	TASEditorSetBrowserShown(TRUE);
}

// Called by TasEdSessionBoot.cpp after the session ended in its level (from the frame loop's
// PlanFrame, outside every dialog's update and draw).
void BrowserReturnFromSession()
{
	if (!show_in_menu())
		return;
	s_dlg->m_from_session	= true;
	s_dlg->m_job_hud		= false;
	s_dlg->m_start_on_level	= true;
	s_dlg->ShowPage			(ePageList);
	s_held_level			= g_pGameLevel;
	if (s_held_level)
		s_left_watch.Start	();
	Msg						("%s browser open over the session's level", c_log_prefix);
	FlushLog				();
}

void BrowserJobStarted(bool needs_game)
{
	if (needs_game)
		s_watch.Start		();
	report_shown			();                      // the job's host holds the game while the browser is away
}

void BrowserStopForJob()
{
	stop_dialog				(true);                  // the wizard reports the outcome: BrowserJobStarted or BrowserShowInMenu
}

bool BrowserShowInMenu()
{
	return show_in_menu		();
}

namespace {
	struct SKeyName { const char* name; int dik; };
	const SKeyName c_keys[] = {
		{ "enter", DIK_RETURN }, { "esc", DIK_ESCAPE }, { "delete", DIK_DELETE }, { "f2", DIK_F2 }, { "up", DIK_UP }, { "down", DIK_DOWN },
		{ "left", DIK_LEFT }, { "right", DIK_RIGHT }, { "backspace", DIK_BACK }, { "space", DIK_SPACE }, { "minus", DIK_MINUS },
		{ "lshift", DIK_LSHIFT }, { "s", DIK_S }, { "q", DIK_Q },
		{ "a", DIK_A }, { "b", DIK_B }, { "c", DIK_C }, { "d", DIK_D }, { "e", DIK_E }, { "f", DIK_F }, { "g", DIK_G }, { "h", DIK_H },
		{ "i", DIK_I }, { "j", DIK_J }, { "k", DIK_K }, { "l", DIK_L }, { "m", DIK_M }, { "n", DIK_N }, { "o", DIK_O }, { "p", DIK_P },
		{ "r", DIK_R }, { "t", DIK_T }, { "u", DIK_U }, { "v", DIK_V }, { "w", DIK_W }, { "x", DIK_X }, { "y", DIK_Y }, { "z", DIK_Z },
		{ "0", DIK_0 }, { "1", DIK_1 }, { "2", DIK_2 }, { "3", DIK_3 }, { "4", DIK_4 }, { "5", DIK_5 }, { "6", DIK_6 }, { "7", DIK_7 },
		{ "8", DIK_8 }, { "9", DIK_9 },
		{ "numpad0", DIK_NUMPAD0 }, { "numpad1", DIK_NUMPAD1 }, { "numpad2", DIK_NUMPAD2 }, { "numpad3", DIK_NUMPAD3 }, { "numpad4", DIK_NUMPAD4 },
		{ "numpad5", DIK_NUMPAD5 }, { "numpad6", DIK_NUMPAD6 }, { "numpad7", DIK_NUMPAD7 }, { "numpad8", DIK_NUMPAD8 }, { "numpad9", DIK_NUMPAD9 },
		{ "decimal", DIK_DECIMAL },
	};

	int key_code(LPCSTR name)
	{
		for (u32 i = 0; i < sizeof(c_keys) / sizeof(c_keys[0]); ++i)
			if (!_stricmp(c_keys[i].name, name))
				return c_keys[i].dik;
		return 0;
	}

	// "tas_editor_browser input ...": an event as the engine's input delivers a real one (CInput's
	// KeyUpdate and MouseUpdate): to the receiver on top of the input stack, and dropped while the
	// real-input block is set unless that receiver is the console or the exempt receiver (the keys of
	// CInput::tas_passthrough always pass). The two rules are copies of CInput::tas_blocked and
	// CInput::tas_passthrough (Xr_input.cpp, about lines 152-171): a change there must be made here too.
	enum { eRealKeyPress = 0, eRealKeyRelease, eRealMousePress, eRealMouseRelease, eRealMouseMove };
	bool real_event(int kind, int code, int dx = 0, int dy = 0)
	{
		IInputReceiver* top		= pInput ? pInput->CurrentIR() : NULL;
		const bool key			= kind == eRealKeyPress || kind == eRealKeyRelease;
		const bool passthrough	= key && (code == DIK_GRAVE || code == DIK_F4 || code == DIK_LMENU || code == DIK_RMENU || code == DIK_ESCAPE);
		const bool blocked		= g_tas_block_real_input && top != static_cast<IInputReceiver*>(Console) && top != TASInputExemptReceiver();
		if (!top || (blocked && !passthrough))
		{
			Msg					("%s browser input dropped: %s", c_log_prefix, top ? "the real-input block is set" : "no input receiver");
			return false;
		}
		switch (kind)
		{
		case eRealKeyPress:		top->IR_OnKeyboardPress(code); break;
		case eRealKeyRelease:	top->IR_OnKeyboardRelease(code); break;
		case eRealMousePress:	top->IR_OnMousePress(code); break;
		case eRealMouseRelease:	top->IR_OnMouseRelease(code); break;
		case eRealMouseMove:	top->IR_OnMouseMove(dx, dy); break;
		}
		return true;
	}

	void real_input(CBrowserDlg* d, LPCSTR args)
	{
		string256				verb, what;
		verb[0] = what[0]		= 0;
		sscanf					(args, "%255s %255s", verb, what);
		if (!xr_strcmp(verb, "point"))
		{
			// The cursor on the centre of the button (or of the scroll bar, or of the selected row), then a
			// move of nothing, as the options dialog's driver does.
			Frect				r;
			if (!d->PointTarget	(what, r))
			{
				Msg				("%s error: nothing to point at: '%s' is not shown on this page (a button, the list's scroll bar or its selected row)", c_log_prefix, what);
				return;
			}
			GetUICursor()->SetPos((r.x1 + r.x2) * 0.5f, (r.y1 + r.y2) * 0.5f);
			if (real_event		(eRealMouseMove, 0))
				Msg				("%s browser input point %s %.0f %.0f", c_log_prefix, what, (r.x1 + r.x2) * 0.5f, (r.y1 + r.y2) * 0.5f);
		}
		else if (!xr_strcmp(verb, "move"))
		{
			// A relative move as CInput's MouseUpdate delivers one; the log names where the cursor is after it.
			int dx = 0, dy = 0;
			sscanf				(args, "%*s %d %d", &dx, &dy);
			if (real_event		(eRealMouseMove, 0, dx, dy))
			{
				const Fvector2 pos	= GetUICursor()->GetPos();
				Msg				("%s browser input move %d %d cursor %.0f %.0f", c_log_prefix, dx, dy, pos.x, pos.y);
			}
		}
		else if (!xr_strcmp(verb, "click"))
		{
			Msg					("%s browser input click", c_log_prefix);
			if (real_event		(eRealMousePress, 0))
				real_event		(eRealMouseRelease, 0);
		}
		else if (!xr_strcmp(verb, "key") && key_code(what))
		{
			Msg					("%s browser input key %s", c_log_prefix, what);
			if (real_event		(eRealKeyPress, key_code(what)))
				real_event		(eRealKeyRelease, key_code(what));
		}
		else
			Msg					("%s error: tas_editor_browser input point <button|scrollbar|row|scrollrow> | move <dx> <dy> | click | key <name>", c_log_prefix);
	}
}

void BrowserCommand(LPCSTR args)
{
	sync					();
	string256				verb, first, error;
	verb[0] = first[0] = error[0] = 0;
	int						used = 0;
	if (args)
		sscanf				(args, "%255s %255s%n", verb, first, &used);
	LPCSTR rest				= "";
	if (args && first[0] && used > 0)
	{
		// The value of "field <name> <value>" is the rest of the line, spaces included.
		LPCSTR p			= args + used;
		while (*p == ' ')
			++p;
		rest				= p;
	}
	if (!xr_strcmp(verb, "menukey"))
	{
		// A synthetic key for the main menu's own receiver (the spawn dialog's screenshot: key S).
		const int dik		= key_code(first);
		if (!dik || !MainMenu()->IsActive())
			Msg				("%s error: menukey needs a key name and the main menu", c_log_prefix);
		else
		{
			MainMenu()->IR_OnKeyboardPress(dik);
			MainMenu()->IR_OnKeyboardRelease(dik);
			Msg				("%s browser menukey %s", c_log_prefix, first);
		}
		FlushLog			();
		return;
	}
	if (!really_shown() && !xr_strcmp(verb, "dump"))
	{
		Msg					("%s browser closed level_loaded=%d menu=%d", c_log_prefix, g_pGameLevel ? 1 : 0, MainMenu()->IsActive() ? 1 : 0);
		Msg					("%s browser screen cursor=%d overlays_hidden=%d", c_log_prefix, GetUICursor()->IsVisible() ? 1 : 0, g_tas_editor_hide_overlays ? 1 : 0);
		FlushLog			();
		return;
	}
	if (!really_shown())
	{
		Msg					("%s error: the browser is not open (tas_editor opens it)", c_log_prefix);
		FlushLog			();
		return;
	}
	CBrowserDlg* d			= s_dlg;
	if (!xr_strcmp(verb, "dump"))
	{
		d->Dump				();
		return;
	}
	if (!xr_strcmp(verb, "input"))
		real_input			(d, args + strlen("input"));
	else if (!xr_strcmp(verb, "fits"))
	{
		// "fits <column 0-3> <text>": does the text fit that column of a list row uncut (the tests' measure).
		const int column	= atoi(first);
		if (column < 0 || column > 3)
			Msg				("%s error: columns are 0 to 3", c_log_prefix);
		else
		{
			string128		fitted;
			CGameFont* font	= column == 0 ? font18() : font16();
			fit_text		(font, rest, c_col_w[column] - 4.f, fitted);
			float width		= font->SizeOf_(rest);
			UI()->ClientToScreenScaledWidth(width);
			Msg				("%s browser fits %d %d %s (%.0f of %.0f)", c_log_prefix, column, xr_strcmp(fitted, rest) ? 0 : 1, rest, width, c_col_w[column] - 4.f);
		}
	}
	else if (!xr_strcmp(verb, "infoline"))
	{
		// "infoline <text>": the text as the fourth info line (cut as every info line is); "dump" shows what stands there.
		LPCSTR text			= args + strlen("infoline");
		while (*text == ' ')
			++text;
		d->SetInfoLine		(3, text);
		Msg					("%s browser infoline set", c_log_prefix);
	}
	else if (!xr_strcmp(verb, "numlock"))
	{
		s_browser_numlock	= !xr_strcmp(first, "on") ? 1 : !xr_strcmp(first, "off") ? 0 : -1;
		Msg					("%s browser numlock %s", c_log_prefix, s_browser_numlock < 0 ? "real" : first);
	}
	else if (!xr_strcmp(verb, "console"))
	{
		// What the console key does over the page and what it does again in the console.
		Console->Show		();
		Console->Hide		();
		Msg					("%s browser console shown and hidden", c_log_prefix);
	}
	else if (!xr_strcmp(verb, "key"))
	{
		const int dik		= key_code(first);
		if (!dik)
			Msg				("%s error: unknown key '%s'", c_log_prefix, first);
		else
		{
			// The dialog's own receiver functions, as the holder calls them for a real key.
			Msg				("%s browser key %s", c_log_prefix, first);
			d->IR_OnKeyboardPress(dik);
			if (really_shown())
				d->IR_OnKeyboardRelease(dik);
		}
	}
	else if (!xr_strcmp(verb, "select"))
	{
		if (!d->SelectKey(first))
			Msg				("%s error: no row '%s' on this page", c_log_prefix, first);
		else
			Msg				("%s browser select %s", c_log_prefix, first);
	}
	else if (!xr_strcmp(verb, "page"))
	{
		static const char* const pages[4] = { "list", "new", "saves", "job" };
		int page			= -1;
		for (int i = 0; i < 4; ++i)
			if (!xr_strcmp(pages[i], first))
				page		= i;
		// Only the ways the page's own controls go (F2-M5): "new" is New of the list (on the job page that
		// button is Cancel), "saves" from the wizard is a click on its save; nothing while a job runs.
		if (page < 0)
			Msg				("%s error: pages are list, new, saves and job", c_log_prefix);
		else if (JobActive())
			Msg				("%s error: a job runs: its page stays until it ends (Cancel ends it)", c_log_prefix);
		else if (page == ePageNew && d->Page() != ePageList)
			Msg				("%s error: the wizard is reached from the list", c_log_prefix);
		else if (page == ePageNew)
			d->Click		(d->ButtonByName("new"));
		else if (page == ePageSaves && d->Page() == ePageNew)
		{
			if (!d->WizardClick("save", error))
				Msg			("%s error: %s", c_log_prefix, error);
		}
		else if (page == ePageSaves && d->Page() != ePageSaves)
			Msg				("%s error: the save picker is reached from the wizard's save or base, or from Assign save", c_log_prefix);
		else
			d->ShowPage		(EBrowserPage(page));
	}
	else if (!xr_strcmp(verb, "value"))
	{
		if (!d->WizardClick	(first, error))
			Msg				("%s error: %s", c_log_prefix, error);
		else
			Msg				("%s browser value %s", c_log_prefix, first);
	}
	else if (!xr_strcmp(verb, "field"))
	{
		if (!d->SetField(first, rest, error))
			Msg				("%s error: %s", c_log_prefix, error);
		else
			Msg				("%s browser field %s %s", c_log_prefix, first, rest);
	}
	else if (!xr_strcmp(verb, "button"))
	{
		CUI3tButton* b		= d->ButtonByName(first);
		if (!b || !b->IsShown())
			Msg				("%s error: no button '%s' on this page", c_log_prefix, first);
		else if (!b->IsEnabled())
			Msg				("%s browser button %s is disabled", c_log_prefix, first);
		else
		{
			Msg				("%s browser button %s", c_log_prefix, first);
			// What a click does: the button tells its message target.
			b->GetMessageTarget()->SendMessage(b, BUTTON_CLICKED, NULL);
		}
	}
	else
		Msg					("%s error: tas_editor_browser key <name> | select <key> | page <name> | field <name> <value> | value <row> | button <name> | input <event> | console | numlock <on|off|real> | fits <column> <text> | dump | menukey <name>", c_log_prefix);
	FlushLog				();
}

bool BrowserWait(LPCSTR argument)
{
	sync					();
	static const char* const pages[4] = { "list", "new", "saves", "job" };
	if (argument && !xr_strcmp(argument, "closed"))
		return !really_shown();
	return really_shown() && argument && !xr_strcmp(argument, pages[s_dlg->Page()]);
}

}
