#pragma once

// The project browser of the TAS editor (spec 10.4, G1, G2, P8, P9, P11): a dialog of the engine's
// own UI, built in C++ from the widgets, textures and fonts of the hidden spawn dialog of the main
// menu (research map 05, section 2.2), without XML and without anything added to gamedata.
//
// Pages: the list of the projects with their status, the new-project wizard (TasEdBrowserWizard.cpp),
// the save picker and the progress of a start-state job. The browser lives in the main menu's holder;
// while a start-state job works in a level it lives in the HUD's holder, so that the settled position
// can be seen and accepted. While it is shown in the main menu the stock main-menu dialog is stopped,
// so that the stock keys (S, Q) are not reachable through it, and it is started again when the browser
// closes (P8). The browser is stopped before the menu closes and before any load or save it starts.
//
// An editing session opened from the browser returns to it: "tas_editor_close" ends the session and
// opens the browser in the main menu with the session's level still loaded (frozen by the main menu,
// as for every main-menu dialog). Leaving the browser from its first page then disconnects that level;
// a game of the user's that was running when the browser was opened is left alone.

namespace tased {

void BrowserOpen();                          // "tas_editor": from the main menu or from a running game
void BrowserClose();                         // back to the stock main menu (Esc on the first page)
bool BrowserIsOpen();

// The level a session opened from the browser left behind (the thawed world under the main menu) is
// not a running game of the user's (spec 21.3 W5): the wizard, the jobs and "tas_editor_new" refuse it
// as a base, and closing the main menu over it disconnects it. True while that level is loaded.
bool BrowserHoldsSessionLevel();
void BrowserDropSessionLevel();              // forgets it: a job or a session replaces the level now
void BrowserOnLevelDestroy();                // CLevel::~CLevel (through JobOnLevelDestroy): the level is gone
void BrowserLeaveForSession();               // "tas_editor_open" was accepted: a shown browser stops, a main menu over a level closes, the level is the session's

// TasEdSessionBoot.cpp: a plain "tas_editor_close" of the session opened from the browser for this
// script: the session ends and the browser opens again over its level (true), else false.
bool BrowserTakesClose(LPCSTR script_key);
void BrowserAdoptSession(LPCSTR script_key);    // the session of that script returns to the browser when it closes; NULL: it does not (fix round 2 of Task 14, M3)
void BrowserReturnFromSession();             // after that session ended in its level, from PlanFrame
void BrowserHoldForReturn();                 // before such a session gives the game back: the browser is shown again in the same call (BrowserReturnFromSession, BrowserOpen), so the srm demo owner stays held

// "tas_editor_browser <key <name> | select <script key> | page <name> | field <name> <value> |
// value <row> | button <name> | input <event> | console | numlock <on|off|real> | fits <column> <text> |
// dump | menukey <name>>" (TasEdConsole.cpp) and "@wait browser <page|closed>".
void BrowserCommand(LPCSTR args);
bool BrowserWait(LPCSTR argument);

}

#ifdef TASED_BROWSER_DIALOG
// The dialog itself, shared by TasEdBrowser.cpp and TasEdBrowserWizard.cpp only.
#include "../ui/UIDialogWnd.h"
#include "TasEdProjects.h"
#include "TasEdJobs.h"

class CUIStatic;
class CUI3tButton;
class CUIListWnd;
class CUIEditBox;
class CUIFrameWindow;
class CUIButton;

namespace tased {

enum EBrowserPage { ePageList = 0, ePageNew, ePageSaves, ePageJob };

class CBrowserDlg : public CUIDialogWnd {
public:
	CBrowserDlg();
	void            Build();
	virtual bool    OnKeyboard(int dik, EUIMessages keyboard_action);
	virtual void    SendMessage(CUIWindow* pWnd, s16 msg, void* pData = NULL);
	virtual void    Update();

	// Shared by the keys, the mouse and "tas_editor_browser".
	void            ShowPage(EBrowserPage page);
	EBrowserPage    Page() const { return m_page; }
	void            Refresh();                             // the projects read again, the current page filled again
	void            Click(CUIWindow* control);             // what a click on a button does
	bool            SelectKey(LPCSTR key);                 // a click on the row of that key (list or save picker)
	bool            SetField(LPCSTR name, LPCSTR value, string256& out_error);
	bool            WizardClick(LPCSTR name, string256& out_error);   // a click on the wizard's value of that row (type, level, start, arrival, save, base)
	CUI3tButton*    ButtonByName(LPCSTR name);
	bool            PointTarget(LPCSTR name, Frect& out);  // a shown button's rectangle, the list's scroll bar's, the selected row's (scrolled into view), or the scroll bar's at that row's height
	void            Dump();
	void            SetStatus(LPCSTR text);
	void            SetInfoLine(int line, LPCSTR text);    // an info line, cut with the ellipsis where it would run over the frame's edge
	void            RefreshNotice();                       // the line of saves a job set aside, read from the disk (list page)

	bool            m_from_session;                        // the level was left by a session that returned here
	bool            m_job_hud;                             // a job of the wizard runs in a level: shown in the HUD then
	bool            m_start_on_level;                      // the next FillList starts the level selector on the running game's level

private:
	// Construction (TasEdBrowser.cpp).
	CUIStatic*      MakeStatic(float x, float y, float w, float h, CGameFont* font, LPCSTR name);
	CUI3tButton*    MakeButton(float x, float y, float w, LPCSTR name, LPCSTR caption);
	CUIEditBox*     MakeEdit(float x, float y, float w, LPCSTR name);
	void            ClearRows();
	void            AddRow(LPCSTR c0, LPCSTR c1, LPCSTR c2, LPCSTR c3, bool grey, int data, bool warn = false);
	void            AddLine(LPCSTR text, LPCSTR shown, bool grey, int data);   // a row of one text over the whole width (the job's steps); the dump keeps text
	virtual void    Draw();                                // the backdrop over the whole screen, then the widgets
	int             SelectedRow() const;
	void            SetRowSelected(int row);

	// The list page.
	void            FillList();
	void            ListSelectionChanged();
	const SProject* SelectedProject() const;
	void            Primary();
	void            EnterRow();
	void            OpenSelected();
	void            DeleteSelected();
	void            TakeBackDelete();                      // Esc and every other action take the question of Delete back
	void            NotePrimary();                         // after a caption or a page was set: a change restarts the half second
	bool            TooSoon(bool page_only);               // a click less than half a second after that change: only the status is shown
	void            StartNameEdit(bool rename);
	void            CommitNameEdit();
	void            CycleLevel(int step);
	// The save picker.
	void            FillSaves();
	void            ChooseSave();
	void            SavesSelectionChanged();
	// The job page.
	void            FillJob();
	void            UpdateJob();
	void            JobBack();
	// The wizard (TasEdBrowserWizard.cpp).
	void            WizardBuild();
	void            WizardLevel(string64& out);            // the wizard's level for a level script, else empty
	bool            WizardArrival();                       // the wizard's start is an arrival: its base game stands on another level
	bool            WizardRefusesSameLevelBase(string64& out_level);   // W0: a level_hardreload or level_reload arrival; out_level = the wizard's level
	bool            SaveRefusedAsBase(const SSaveInfo& s, string256& out_sentence);   // W0: the picker's base save stands on that level (the job's refusal sentence)
	void            WizardDefaults();
	void            WizardShow();
	void            WizardCycle(CUIWindow* control, int step);
	bool            WizardSet(LPCSTR name, LPCSTR value, string256& out_error);
	void            WizardCreate();
	void            WizardDump();
	bool            WizardOwns(CUIWindow* control) const;
	void            WizardNameChanged(CUIEditBox* edit);

	EBrowserPage    m_page;
	// Widgets in the spawn dialog's frame; positions are absolute UI units (1024 by 768).
	CUIStatic*      m_frame;
	CUIStatic*      m_caption;
	CUIButton*      m_level_sel;
	CUIFrameWindow* m_list_frame;
	CUIListWnd*     m_list;
	CUIStatic*      m_picture;
	CUIStatic*      m_info[4];
	CUIStatic*      m_status;
	CUIStatic*      m_notice;                              // under the buttons: saves a job set aside (RefreshNotice)
	CUIStatic*      m_edit_label;
	CUIFrameWindow* m_edit_frame;
	CUIEditBox*     m_edit;
	CUI3tButton*    m_btn[6];                              // row 1: primary, new, back; row 2: duplicate, rename, delete

	// The wizard's widgets (one page): each row is a label and a button that cycles, or an edit box.
	enum { eWizRows = 5 };
	CUIStatic*      m_wiz_label[eWizRows];
	CUIButton*      m_wiz_value[eWizRows];
	CUIStatic*      m_wiz_name_label;
	CUIFrameWindow* m_wiz_name_frame;
	CUIEditBox*     m_wiz_name;
	CUIStatic*      m_wiz_coords_label;
	CUIFrameWindow* m_wiz_coords_frame;
	CUIEditBox*     m_wiz_coords;

	// The data of the pages.
	xr_vector<SProject>   m_projects;
	xr_vector<int>        m_rows;                          // per row: the index into m_projects or m_saves
	xr_vector<bool>       m_row_grey;
	xr_vector<shared_str> m_row_cells;                    // per row its four texts, uncut
	xr_vector<SSaveInfo>  m_saves;
	xr_vector<shared_str> m_levels;                        // the level selector: "" is all levels; level keys (l05bar), as scripts compare them
	xr_vector<shared_str> m_level_names;                   // per key the level's name as the rows and info lines write it (l05_bar)
	u32                   m_level;
	string128             m_selected_key;                  // kept across a refresh
	string128             m_delete_armed;                  // "Press Delete again": the key, else empty
	u32                   m_delete_armed_time;             // Device.dwTimeContinual when that question appeared
	// The primary button and the list's double click count only half a second after what they act on
	// changed (the second press of a double click never acts on a new caption or a new page).
	string64              m_primary_caption;               // the primary button's caption when last noted
	EBrowserPage          m_primary_page;                  // the page when last noted
	u32                   m_primary_time;                  // Device.dwTimeContinual of the last change of either
	u32                   m_page_time;                     // Device.dwTimeContinual of the last change of the page
	int                   m_name_edit;                     // 0 none, 1 rename, 2 duplicate
	string128             m_name_edit_key;
	int                   m_saves_for;                     // the save picker chooses for: 0 the wizard's save, 1 the wizard's base game, 2 Assign save
	string128             m_saves_project;
	string256             m_status_text;
	string1024            m_notice_text;                   // the notice's whole text, for the dump
	xr_vector<shared_str> m_job_lines;                     // the job's status lines as steps
	bool                  m_job_mine;                      // the job was started from this wizard
};

CBrowserDlg* BrowserDialog();                              // NULL before the first open
// TasEdJobs.cpp, for the job page: the facts to judge before Accept, one per line (requested point,
// settled point, yaw, distance moved); false unless the job waits for acceptance.
bool JobAcceptanceFacts(string128 out_lines[4]);
LPCSTR JobNewGameLevel();                                  // TasEdJobs.cpp: the level a new game starts on, the only one the wizard offers "new game" for
void BrowserJobStarted(bool needs_game);                   // a job of the wizard started: shown over its level when it needs one
void BrowserStopForJob();                                  // the browser is stopped before a job loads a game (P8)
bool BrowserShowInMenu();                                  // shown again in the main menu (a job that was refused)

}
#endif
