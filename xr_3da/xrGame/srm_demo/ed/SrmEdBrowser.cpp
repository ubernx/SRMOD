// The browser of the demo editor (SrmEdBrowser.h): files and worker threads, the dialog, showing and stopping it.
// Part of SrmGameUnitEd.cpp.

#include "SrmEdBrowser.h"
#include "SrmEdHost.h"
#include "SrmEdFacts.h"
#include "SrmEdImport.h"
#include "SrmEdImportJob.h"
#include "../play/SrmSession.h"
#include "../../ui/UIDialogWnd.h"
#include "../../ui/UI3tButton.h"
#include "../../ui/UIListWnd.h"
#include "../../ui/UIListItemEx.h"
#include "../../ui/UIEditBox.h"
#include "../../ui/UIFrameWindow.h"
#include "../../MainMenu.h"
#include "../../HUDManager.h"
#include "../../UI.h"
#include "../../Level.h"
#include "../../UICursor.h"
#include "../../game_base_space.h"
#include "../../../XR_IOConsole.h"
#include "../../../srm_demo/SRMDemo.h"
#include "../../../srm_demo/SRMDemoReader.h"
#include "../../../srm_demo/SRMDemoVerify.h"
#include "../../../srm_demo/format/SrmIndex.h"
#include "../../../srm_demo/format/SrmStructure.h"
#include "../../../srm_demo/dev/SrmTrueRta.h"
#include <dinput.h>
#include <process.h>
#include <shellapi.h>

// xrCore marks the C string and memory functions: a worker thread must not touch the engine's allocator, so a report's
// text lives on the C heap.
#pragma warning(push)
#pragma warning(disable : 4995)

#include "SrmEdBrowserText.h"

namespace srmd { namespace ed {

namespace browser_detail {

const char* const	c_log		= "[srm_editor]";
const char* const	c_owner		= "srm_demos_browser";		// neutral: the recorder goes on (OwnerChange, SrmTakeMachine.cpp)

// Units of the 1024 x 768 screen. The frame is the one of the spawn dialog, 521 wide there, made c_wide wider: the
// texture is drawn in three parts, of which the middle one is stretched.
const float		c_wide			= 420.f;
const float		c_x0			= 251.5f - c_wide * 0.5f;
const float		c_y0			= 165.f;
const float		c_tex_x			= -29.f, c_tex_y = -19.f;	// where the texture's corner lies in the frame
const float		c_tex_w			= 570.f, c_tex_h = 480.f;	// the part of the texture that holds the frame
const float		c_cut0			= 130.f, c_cut1 = 350.f;	// the stretched part: only the ribbed plate, no ornament
const float		c_left			= 36.f, c_right = 485.f + c_wide;
const float		c_button_step	= (c_right - c_left) / 7.f, c_button_y = 408.f;
const float		c_button_w		= c_button_step + 5.f, c_button_h = 48.f;	// the ends of neighbours touch, as on the spawn dialog
const float		c_pane_y		= 58.f, c_pane_h = 258.f, c_pad = 8.f;
const float		c_list_w		= 563.f, c_info_x = 605.f;
const float		c_row_h			= 22.f, c_line_h = 17.f;
const float		c_edit_y		= 319.f, c_status_y = 354.f;
// Name, state, TAS, date. At 1024 x 768 a unit is one pixel and the letters are largest: there a name of 48 characters
// needs about 300 units in the 16 font, a chip 60, a date 43.
enum { c_cols = 4 };
const float		c_col[c_cols]	= { 0.f, 336.f, 408.f, 480.f };
const float		c_col_w[c_cols]	= { 334.f, 70.f, 70.f, 47.f };
enum { c_info_lines = 14, c_status_lines = 3 };

const u32		c_confirm_ms	= 500;		// a press that confirms comes at least this long after the question
const u32		c_rescan_ms		= 1000;		// the folders are compared with the list this often

u32 text_colour()	{ return color_argb(255, 216, 186, 140); }
u32 grey_colour()	{ return color_argb(255, 125, 115, 100); }
u32 warn_colour()	{ return color_argb(255, 235, 140, 60); }

CGameFont* font25()	{ return UI()->Font()->pFontLetterica25; }
CGameFont* font18()	{ return UI()->Font()->pFontLetterica18Russian; }
CGameFont* font16()	{ return UI()->Font()->pFontLetterica16Russian; }

float text_width(CGameFont* font, LPCSTR text)
{
	float width = font->SizeOf_(text);
	UI()->ClientToScreenScaledWidth(width);
	return width;
}

// A text longer than its column ends with "..".
void fit_text(CGameFont* font, LPCSTR text, float width, string256& out)
{
	strncpy_s(out, sizeof(out), text, _TRUNCATE);
	for (int n = xr_strlen(out); n > 0 && text_width(font, out) > width; --n)
	{
		out[n - 1] = 0;
		if (n >= 3)
			out[n - 3] = out[n - 2] = '.';
	}
}

// A path as a field shows it: too wide, it loses its beginning (the end of a path is what tells folders apart).
void fit_tail(CGameFont* font, LPCSTR text, float width, string256& out)
{
	const int n = xr_strlen(text);
	for (int from = _max(0, n - 250);; ++from)
	{
		if (from)
			_snprintf_s(out, sizeof(out), _TRUNCATE, "..%s", text + from);
		else
			strncpy_s(out, sizeof(out), text, _TRUNCATE);
		if (from >= n || text_width(font, out) <= width)
			return;
	}
}
// Breaks a text into lines of that width, at blanks where there is one. A font draws at most 127 characters of a
// text (CGameFont::String), so no line is longer.
void wrap_text(CGameFont* font, LPCSTR text, float width, xr_vector<shared_str>& out)
{
	while (*text)
	{
		string128 line;
		int n = 0, blank = 0;
		for (; text[n] && n < int(sizeof(line)) - 1; ++n)
		{
			line[n] = text[n];
			line[n + 1] = 0;
			if (n && text_width(font, line) > width)
				break;
			if (text[n] == ' ')
				blank = n;
		}
		if (text[n] && blank)
			n = blank;
		line[n] = 0;
		out.push_back(shared_str(line));
		text += n;
		while (*text == ' ')
			++text;
	}
}

void demo_time(u64 us, bool milliseconds, string64& out)
{
	const u32 ms = u32(us / 1000 % 1000), s = u32(us / 1000000 % 60), m = u32(us / 60000000 % 60), h = u32(us / 3600000000ui64);
	if (!milliseconds)
		sprintf_s(out, sizeof(out), "%u:%02u:%02u", h, m, s);
	else if (h)
		sprintf_s(out, sizeof(out), "%u:%02u:%02u.%03u", h, m, s, ms);
	else
		sprintf_s(out, sizeof(out), "%u:%02u.%03u", m, s, ms);
}

// ---------------------------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------------------------

enum { c_path = MAX_PATH * 2 };

struct SPath { wchar_t s[c_path]; };

// SFacts, what the reader says about a file, is SrmEdFacts.h's: the import view shows the same facts.

struct SReport
{
	int				result;				// of SRMDemoVerify; -1: not checked
	int				count[4];			// lines per VR_*
	char			first[256];			// the first finding: "X6 position step ..."
	char*			text;				// the whole report (malloc)
};

struct SDemo
{
	SPath			path;
	string_path		name;				// the file without folder and extension, as the list shows it
	u64				size, mtime;
	bool			unsaved;			// in demos\_unsaved
	bool			recording;			// a take that a recorder writes now, of this process or another one
	SFacts			facts;
	SReport			report;
	char			date[24];			// "yyyy-mm-dd hh:mm:ss" in UTC, the order of the list
};

bool readable(const SDemo& demo)
{
	return demo.facts.open == SRM_OPEN_OK || demo.facts.open == SRM_OPEN_VERSION;
}

void narrow(const wchar_t* text, char* out, int cap)
{
	if (!WideCharToMultiByte(CP_ACP, 0, text, -1, out, cap, NULL, NULL))
		strcpy_s(out, cap, "?");
}

bool demos_folder(bool unsaved, SPath& out)
{
	string_path folder;
	FS.update_path(folder, "$app_data_root$", unsaved ? "demos\\_unsaved" : "demos");
	return MultiByteToWideChar(CP_ACP, 0, folder, -1, out.s, c_path) != 0;
}

// The recorder of this or another process writes to it.
bool in_use(const SPath& path)
{
	const HANDLE h = CreateFileW(path.s, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return GetLastError() == ERROR_SHARING_VIOLATION;
	CloseHandle(h);
	return false;
}

void list_folder(bool unsaved, xr_vector<SDemo>& out)
{
	SPath folder, pattern;
	if (!demos_folder(unsaved, folder) || _snwprintf_s(pattern.s, _TRUNCATE, L"%s\\*.srdm*", folder.s) < 0)
		return;
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW(pattern.s, &d);
	if (find == INVALID_HANDLE_VALUE)
		return;
	do
	{
		const size_t stem = EdStemLength(d.cFileName);
		if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !stem || wcslen(folder.s) + wcslen(d.cFileName) + 2 > c_path)
			continue;
		out.push_back(SDemo());
		SDemo& demo = out.back();
		ZeroMemory(&demo, sizeof(demo));
		_snwprintf_s(demo.path.s, _TRUNCATE, L"%s\\%s", folder.s, d.cFileName);
		const bool part = wcslen(d.cFileName) > stem + 5;		// ".srdm.part"
		d.cFileName[stem] = 0;
		narrow(d.cFileName, demo.name, sizeof(demo.name));
		demo.size = u64(d.nFileSizeHigh) << 32 | d.nFileSizeLow;
		demo.mtime = u64(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime;
		demo.unsaved = unsaved;
		demo.recording = unsaved && part && in_use(demo.path);
		// The folder's entry of a file that is being written may name an old size.
		WIN32_FILE_ATTRIBUTE_DATA now;
		if (demo.recording && GetFileAttributesExW(demo.path.s, GetFileExInfoStandard, &now))
			demo.size = u64(now.nFileSizeHigh) << 32 | now.nFileSizeLow;
		demo.report.result = -1;
	}
	while (FindNextFileW(find, &d));
	FindClose(find);
}

// A running take grows all the time: what is known of it stays until its end, when the recorder renames it. One that is
// no demo yet, or never will be, is read again when it has grown.
bool same_file(const SDemo& known, const SDemo& now)
{
	if (_wcsicmp(known.path.s, now.path.s) || known.recording != now.recording)
		return false;
	return now.recording ? readable(known) || known.size == now.size : known.size == now.size && known.mtime == now.mtime;
}

bool newer_first(const SDemo* a, const SDemo* b)
{
	const int order = strcmp(a->date, b->date);
	return order ? order > 0 : strcmp(a->name, b->name) < 0;
}

// Prologue, HEAD and the end of the file: fast enough for the main thread and for every row.
void read_head(SDemo& demo)
{
	ISrmDemoReader* reader = SRMDemoReaderCreate();
	demo.facts.open = reader->Open(demo.path.s);
	if (readable(demo))
		FactsSummary(*reader, demo.facts);
	reader->Release();
	if (demo.facts.info.recorded_utc[0])
		strncpy_s(demo.date, demo.facts.info.recorded_utc, 19);
	else
	{
		const FILETIME ft = { DWORD(demo.mtime), DWORD(demo.mtime >> 32) };
		SYSTEMTIME st;
		if (FileTimeToSystemTime(&ft, &st))
			sprintf_s(demo.date, "%04u-%02u-%02u %02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
	}
}

// A date "yyyy-mm-dd hh:mm:ss" in UTC as local time.
bool local_date(const char* date, SYSTEMTIME& out)
{
	int y, mo, d, h, mi, s;
	if (sscanf(date, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6)
		return false;
	SYSTEMTIME utc;
	ZeroMemory(&utc, sizeof(utc));
	utc.wYear = WORD(y);	utc.wMonth = WORD(mo);	utc.wDay = WORD(d);
	utc.wHour = WORD(h);	utc.wMinute = WORD(mi);	utc.wSecond = WORD(s);
	return SystemTimeToTzSpecificLocalTime(NULL, &utc, &out) && out.wMonth >= 1 && out.wMonth <= 12;
}

// The date of a demo in local time.
bool local_date(const SDemo& demo, SYSTEMTIME& out)
{
	return local_date(demo.date, out);
}

// "5 Dec": the date column of a list.
void short_date(const char* date, string32& out)
{
	static const char* const months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	SYSTEMTIME at;
	out[0] = 0;
	if (local_date(date, at))
		sprintf_s(out, "%d %s", int(at.wDay), months[at.wMonth - 1]);
}

// Projects of a take: demos\projects\<take id, 8 hex>_<name>.srproj (H.8).
int project_count(const SDemo& demo)
{
	SPath folder, pattern;
	const u8* id = demo.facts.info.take_id;
	if (!demos_folder(false, folder) ||
		_snwprintf_s(pattern.s, _TRUNCATE, L"%s\\projects\\%02x%02x%02x%02x_*.srproj", folder.s, id[0], id[1], id[2], id[3]) < 0)
		return 0;
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW(pattern.s, &d);
	if (find == INVALID_HANDLE_VALUE)
		return 0;
	int count = 0;
	do
		++count;
	while (FindNextFileW(find, &d));
	FindClose(find);
	return count;
}

// ---------------------------------------------------------------------------------------------
// Worker threads. A worker touches its job object only and calls nothing of the engine but the reader and the
// verifier; the main thread reads the result after Finished().
// ---------------------------------------------------------------------------------------------

class CWorker
{
public:
	CWorker() : m_cancel(0), m_percent(0), m_thread(NULL) { m_path.s[0] = 0; }

	bool			Running() const	{ return m_thread != NULL; }
	const SPath&	Path() const	{ return m_path; }
	long			Percent() const	{ return m_percent; }

	bool Start(const SPath& path)
	{
		Stop();
		m_path = path;
		m_cancel = m_percent = 0;
		m_thread = HANDLE(_beginthreadex(NULL, 0, Entry, this, 0, NULL));
		return m_thread != NULL;
	}
	// True once, when the work is done.
	bool Finished()
	{
		if (!m_thread || WaitForSingleObject(m_thread, 0) != WAIT_OBJECT_0)
			return false;
		CloseHandle(m_thread);
		m_thread = NULL;
		return true;
	}
	void Cancel()	{ InterlockedExchange(&m_cancel, 1); }
	// Reader and verifier look at the flag before every read, and the verifier before every block that it unpacks. The wait has no
	// limit: the thread runs code of this DLL.
	void Stop()
	{
		if (!m_thread)
			return;
		Cancel();
		WaitForSingleObject(m_thread, INFINITE);
		CloseHandle(m_thread);
		m_thread = NULL;
	}

protected:
	virtual void	Work() = 0;
	SPath			m_path;
	volatile long	m_cancel, m_percent;

private:
	static unsigned __stdcall Entry(void* self)
	{
		((CWorker*)self)->Work();
		return 0;
	}
	HANDLE			m_thread;
};

// The time line of the selected file: from its INDEX, or by a scan when it was never closed.
class CFactsWorker : public CWorker
{
public:
	SFacts	m_facts;

protected:
	virtual void Work()
	{
		SFacts& f = m_facts;
		ZeroMemory(&f, sizeof(f));
		ISrmDemoReader* reader = SRMDemoReaderCreate();
		f.open = reader->Open(m_path.s);
		if (FactsReadable(f.open))
			FactsRead(*reader, &m_cancel, &m_percent, f);
		f.indexed = true;
		reader->Release();
	}
};

class CCheckWorker : public CWorker, private IVerifyOut
{
public:
	CCheckWorker() { m_report.text = NULL; }
	// The report goes to the caller, with its text.
	SReport Take()
	{
		const SReport r = m_report;
		m_report.text = NULL;
		return r;
	}

protected:
	virtual void Work()
	{
		free(m_report.text);
		ZeroMemory(&m_report, sizeof(m_report));
		m_report.result = SRMDemoVerify(m_path.s, &m_cancel, &m_percent, *this);
	}
	virtual void Line(const SVerifyLine& l)
	{
		if (l.result < 0 || l.result > 3)
			return;
		if (l.result == VR_FINDING && !m_report.count[VR_FINDING])
			_snprintf_s(m_report.first, _TRUNCATE, "%.8s %s", l.rule, l.text);
		++m_report.count[l.result];
	}
	virtual void Report(const char* text)
	{
		free(m_report.text);
		m_report.text = _strdup(text);
	}

private:
	SReport	m_report;
};

// ---------------------------------------------------------------------------------------------
// The dialog
// ---------------------------------------------------------------------------------------------

enum EButton { eOpen, eCheck, eName, eDelete, eFolder, eImport, eClose, eButtons };
enum EQuestion { eNothing, eAskDelete, eAskOpen };

// The one-line field of the new name and of the import view's From line. There it takes a path of up to 259 characters
// (the base class stops at the width of the box) and shows the tail of a text that is wider than the box, with ".." before
// it, as the view shows a listed source (fit_tail).
class CPathEdit : public CUIEditBox
{
public:
	CPathEdit() : m_wide(false) {}
	void	SetWide(bool wide)	{ m_wide = wide; }
	bool	Focused() const		{ return m_bInputFocus; }
	virtual void Draw()
	{
		LPCSTR const text = m_lines.GetText();
		string256 tail;
		if (m_wide)
			fit_tail(GetFont(), text, GetWidth() - 12.f, tail);
		if (!m_wide || !strcmp(tail, text))
		{
			CUIEditBox::Draw();
			return;
		}
		// The line draws its own text: it holds the tail while it is drawn, with the cursor in it. A text is at most 259 long.
		string512 whole;
		strcpy_s(whole, text);
		const int length = int(xr_strlen(whole)), shown = int(xr_strlen(tail));
		const int cursor = m_lines.m_iCursorPos, skip = length - (shown - 2);
		m_lines.SetText(tail);
		m_lines.m_iCursorPos = _max(0, _min(cursor - skip + 2, shown));
		CUIEditBox::Draw();
		m_lines.SetText(whole);
		m_lines.m_iCursorPos = cursor;
	}
protected:
	virtual void AddChar(char c)
	{
		if (!m_wide)
		{
			CUIEditBox::AddChar(c);
			return;
		}
		if (xr_strlen(m_lines.GetText()) >= 259)
			return;
		m_lines.AddCharAtCursor(c);
		m_lines.ParseText();
	}
private:
	bool	m_wide;
};

enum { c_places = 5, c_imp_cols = 6 };

class CBrowserDlg : public CUIDialogWnd
{
public:
	CBrowserDlg();
	void			Build();
	virtual bool	OnKeyboard(int dik, EUIMessages keyboard_action);
	virtual void	SendMessage(CUIWindow* pWnd, s16 msg, void* pData = NULL);
	virtual void	Draw();

	void			Opened();						// after it was shown: the first tab, the folders read
	void			Poll();							// every frame while it is shown
	void			StopWork();						// no worker outlives the dialog's time on screen
	bool			SelectName(LPCSTR name);		// on either tab, as given or with ".srdm"
	void			OpenSelected();
	void			OpenPath(const wchar_t* path);	// of any file; its levels are looked at by the session
	void			SetStatus(LPCSTR text, bool warn = false);
	void			HandOver()	{ m_opening = false; }	// the session goes on with the demo

	// For the harness.
	bool			PointAt(LPCSTR control, Frect& out);
	bool			SetEditText(LPCSTR text);
	void			Dump();
	void			ImportPasteText(LPCSTR text);	// what Ctrl+V does with a text, for the harness (it never writes the clipboard)

private:
	CUIStatic*		MakeStatic(float x, float y, float w, float h, CGameFont* font, LPCSTR name);
	CUIButton*		MakeTextButton(float x, float y, float w, LPCSTR name);
	CUIFrameWindow*	MakeFrame(float x, float y, float w, float h);
	CUIListWnd*		MakeList(float x, float y, float w, float h, float row_h, LPCSTR name);
	CUI3tButton*	MakeButton(int slot, LPCSTR name, LPCSTR caption);

	bool			Scan();							// the folders against m_demos; true: something changed
	void			FillRows(bool keep_place = false);	// keep_place: the list was only read again, so it must not scroll
	void			EmptyList(CUIListWnd* list);
	void			Select(int row, bool scroll = true);
	void			SelectionChanged();
	SDemo*			Selected();
	SDemo*			Find(const SPath& path);
	void			FillInfo();
	void			InfoFacts(const SFacts& f, bool recording, const char* date, u64 bytes, int projects);	// levels, length, run, recorded, build
	void			InfoLine(LPCSTR text, u32 colour, int keep_free = 0);
	void			ShowTab(bool unsaved);
	void			ShowReport(bool show);
	void			SelectedStatus();				// what can be done with the selected file
	void			Click(CUIWindow* control);
	bool			Confirmed(EQuestion question, LPCSTR text);
	void			TakeBack();
	bool			Busy(const SDemo& demo);		// recorded or checked just now: says so
	void			Check();
	void			StartNameEdit();
	void			FocusEdit();
	void			CommitNameEdit();
	void			EndNameEdit();
	void			DeleteSelected();
	void			OpenFolder();

	// The import view (SrmEdBrowserImport.cpp): a mode of this dialog that takes the place of the list of saved demos.
	void			ImportBuild();
	void			ImportOpen();					// the Import button
	void			ImportHide();					// the view's widgets away, nothing else (the dialog opens)
	void			ImportLeave(LPCSTR select);		// Back: the Saved tab again, with that demo selected (NULL: as the tab leaves it)
	void			ImportPlaces();
	void			ImportClick(CUIWindow* control);
	bool			ImportKey(int dik);
	void			ImportEsc();
	void			ImportPoll();
	void			ImportPaste();
	void			ImportFromText(const wchar_t* text, bool path);
	void			ImportStart(const SImpSource& source);
	void			ImportEnter();
	void			ImportDo(bool all);
	void			ImportFill();
	void			ImportSelect(int row, bool scroll = true);
	bool			ImportSelectName(LPCSTR name);
	void			ImportSelectionChanged();
	void			ImportFacts();					// the time lines of the rows, one worker
	void			ImportRowCells(int row);
	void			ImportEmptyList();
	void			ImportClear();					// no rows, no selection: a refused source
	const SImportRow*	ImportSelected() const;
	void			ImportInfo();
	void			ImportButtons();
	void			ImportShowSource(const SImpSource& source);
	void			ImportDump();
	void			ImportFinished();

	CUIStatic*		m_caption;
	CUIFrameWindow*	m_list_frame;
	CUIListWnd*		m_list;
	CUIFrameWindow*	m_info_frame;
	CUIStatic*		m_info[c_info_lines];
	CUIButton*		m_counts;						// the line "Findings ..." of a checked demo and the one below: opens the report
	CUIFrameWindow*	m_report_frame;
	CUIListWnd*		m_report_list;
	CUIButton*		m_tab[2];						// saved, unsaved
	CUIStatic*		m_edit_label;
	CUIFrameWindow*	m_edit_frame;
	CPathEdit*		m_edit;
	CUIStatic*		m_status[c_status_lines];
	CUI3tButton*	m_btn[eButtons];

	// The import view.
	bool				m_imp_on;
	int					m_imp_op;					// what this view started and waits for: 0 nothing, 1 a list, 2 an import
	u32					m_imp_serial;				// ImportSerial() when it started
	u32					m_imp_list_id;				// the list that the rows belong to
	bool				m_imp_leave;				// leave for the Saved tab when the import has ended (Esc stopped it)
	bool				m_imp_asked;				// the first Esc of a copy was said
	u32					m_imp_asked_time;
	u32					m_imp_mask;					// the enabled buttons as last set
	long				m_imp_shown_progress;
	bool				m_imp_have;					// m_imp_source is the one that the field shows
	SImpSource			m_imp_source;
	char				m_imp_shown[c_path];		// the text that the field was given: another text was typed
	xr_vector<SImportRow>	m_imp_rows;				// the last list, as the job holds it
	CUIListWnd*			m_imp_list;
	xr_vector<CUIStatic*>	m_imp_cells;				// the cells of the rows, c_imp_cols per row, in place (they belong to their items)
	CFactsWorker		m_imp_facts;				// the time line of a row, for the selected one first
	CUIButton*			m_imp_place[c_places];
	SPath				m_imp_place_path[c_places];
	bool				m_imp_place_on[c_places];
	CUI3tButton*		m_imp_btn[3];				// Import, Import all, Back

	xr_vector<SDemo>	m_demos;					// of both folders; a report text belongs to its entry
	xr_vector<int>		m_rows;						// per row of the list: index into m_demos
	xr_vector<SPath>	m_row_paths;				// per row as it is shown, also while m_demos is already read again
	bool			m_unsaved;						// the tab
	bool			m_report_page;
	SPath			m_selected;						// kept while the list is read again
	int				m_info_used;
	EQuestion		m_question;
	u32				m_question_time;
	u32				m_changed_time;					// tab, page or the caption of Check changed: the second press of a double click does nothing
	u32				m_scan_time;
	bool			m_opening;						// the session reads the chosen demo
	bool			m_naming;
	SPath			m_name_of;						// the file that gets the name
	string256		m_name_default;					// the offered name: taken as it is when it was not changed
	string1024		m_status_text;
	CFactsWorker	m_facts;
	CCheckWorker	m_check;
	long			m_shown_percent;
};

CBrowserDlg::CBrowserDlg() : m_unsaved(false), m_report_page(false), m_info_used(0), m_question(eNothing), m_question_time(0),
	m_changed_time(0), m_scan_time(0), m_opening(false), m_naming(false), m_shown_percent(-1), m_imp_on(false), m_imp_op(0),
	m_imp_serial(0), m_imp_list_id(0), m_imp_leave(false), m_imp_asked(false), m_imp_asked_time(0), m_imp_mask(0),
	m_imp_shown_progress(-1), m_imp_have(false)
{
	m_selected.s[0] = m_name_of.s[0] = 0;
	m_name_default[0] = m_status_text[0] = 0;
	m_imp_shown[0] = 0;
	ZeroMemory(&m_imp_source, sizeof(m_imp_source));
	ZeroMemory(m_imp_place_on, sizeof(m_imp_place_on));
}

CUIStatic* CBrowserDlg::MakeStatic(float x, float y, float w, float h, CGameFont* font, LPCSTR name)
{
	CUIStatic* s = xr_new<CUIStatic>();
	s->SetAutoDelete(true);
	s->Init(c_x0 + x, c_y0 + y, w, h);
	s->SetFont(font);
	s->SetTextColor(text_colour());
	s->SetWindowName(name);
	AttachChild(s);
	return s;
}

CUIButton* CBrowserDlg::MakeTextButton(float x, float y, float w, LPCSTR name)
{
	CUIButton* b = xr_new<CUIButton>();
	b->SetAutoDelete(true);
	b->Init(c_x0 + x, c_y0 + y, w, c_row_h);
	b->SetFont(font18());
	b->SetTextColor(text_colour());
	b->SetWindowName(name);
	b->SetMessageTarget(this);
	AttachChild(b);
	return b;
}

CUIFrameWindow* CBrowserDlg::MakeFrame(float x, float y, float w, float h)
{
	CUIFrameWindow* f = xr_new<CUIFrameWindow>();
	f->SetAutoDelete(true);
	f->Init("ui_frame_01", c_x0 + x, c_y0 + y, w, h);
	AttachChild(f);
	return f;
}

CUIListWnd* CBrowserDlg::MakeList(float x, float y, float w, float h, float row_h, LPCSTR name)
{
	CUIListWnd* l = xr_new<CUIListWnd>();
	l->SetAutoDelete(true);
	l->Init(c_x0 + x, c_y0 + y, w, h);
	l->SetItemHeight(row_h);
	l->EnableScrollBar(true);
	l->SetWindowName(name);
	l->SetMessageTarget(this);
	AttachChild(l);
	return l;
}

void CBrowserDlg::Build()
{
	// The whole screen, so that nothing beside the frame can be clicked.
	Init(0, 0, 1024, 768);
	const float cuts[4] = { 0.f, c_cut0, c_cut1, c_tex_w };
	for (int i = 0; i < 3; ++i)
	{
		// Each part reaches one unit under the next one: the places are rounded to pixels and would leave a seam.
		const float w = cuts[i + 1] - cuts[i] + (i < 2 ? 1.f : 0.f);
		CUIStatic* part = xr_new<CUIStatic>();
		part->SetAutoDelete(true);
		part->InitTexture("ui\\ui_options_menu_static");
		part->SetOriginalRect(cuts[i], 0.f, w, c_tex_h);
		part->SetStretchTexture(true);
		part->Init(c_x0 + c_tex_x + cuts[i] + (i == 2 ? c_wide : 0.f), c_y0 + c_tex_y, w + (i == 1 ? c_wide : 0.f), c_tex_h);
		AttachChild(part);
	}
	CUIStatic* caption = m_caption = MakeStatic(36, -7, 250, 50, font25(), "caption");
	caption->SetText("DEMOS");
	caption->SetTextColor(0xffffffff);

	m_tab[0] = MakeTextButton(c_right - 230, 33, 100, "saved");
	m_tab[1] = MakeTextButton(c_right - 120, 33, 120, "unsaved");
	for (int i = 0; i < 2; ++i)
		m_tab[i]->SetTextAlignment(CGameFont::alRight);

	m_list_frame = MakeFrame(c_left, c_pane_y, c_list_w, c_pane_h);
	m_list = MakeList(c_left + 10, c_pane_y + c_pad, c_list_w - 20, c_pane_h - 2 * c_pad, c_row_h, "list");
	m_list->ShowSelectedItem(true);

	m_info_frame = MakeFrame(c_info_x, c_pane_y, c_right - c_info_x, c_pane_h);
	for (int i = 0; i < c_info_lines; ++i)
		m_info[i] = MakeStatic(c_info_x + 10, c_pane_y + c_pad + c_line_h * i, c_right - c_info_x - 20, c_line_h, font16(), "info");
	m_counts = MakeTextButton(c_info_x + 10, c_pane_y, c_right - c_info_x - 20, "report");
	m_counts->SetHeight(c_line_h * 2);
	m_counts->SetVTextAlignment(valTop);
	m_counts->SetFont(font16());
	m_counts->SetTextAlignment(CGameFont::alLeft);

	m_report_frame = MakeFrame(c_left, c_pane_y, c_right - c_left, c_pane_h);
	m_report_list = MakeList(c_left + 10, c_pane_y + c_pad, c_right - c_left - 20, c_pane_h - 2 * c_pad, c_line_h, "report_lines");

	m_edit_label = MakeStatic(c_left, c_edit_y + 4, 96, c_row_h, font18(), "edit_label");
	m_edit_frame = MakeFrame(c_left + 96, c_edit_y, c_right - c_left - 96, 30);
	m_edit = xr_new<CPathEdit>();
	m_edit->SetAutoDelete(true);
	m_edit->Init(c_x0 + c_left + 104, c_y0 + c_edit_y + 4, c_right - c_left - 112, c_row_h);
	m_edit->SetFont(font18());
	m_edit->SetTextColor(text_colour());
	m_edit->SetMaxCharCount(80);
	m_edit->SetWindowName("name");
	m_edit->SetMessageTarget(this);
	AttachChild(m_edit);

	for (int i = 0; i < c_status_lines; ++i)
		m_status[i] = MakeStatic(c_left, c_status_y + c_line_h * i, c_right - c_left, c_line_h, font16(), "status");

	static const char* const names[eButtons] = { "open", "check", "rename", "delete", "folder", "import", "close" };
	static const char* const captions[eButtons] = { "Open", "Check", "Rename", "Delete", "Folder", "Import", "Close" };
	for (int i = 0; i < eButtons; ++i)
		m_btn[i] = MakeButton(i, names[i], captions[i]);
	ImportBuild();
}

// One of the buttons of the bottom row, which is divided into c_button_step units.
CUI3tButton* CBrowserDlg::MakeButton(int slot, LPCSTR name, LPCSTR caption)
{
	CUI3tButton* b = xr_new<CUI3tButton>();
	b->SetAutoDelete(true);
	b->Init(c_x0 + c_left + c_button_step * slot, c_y0 + c_button_y, c_button_w, c_button_h);
	b->InitTexture("ui_button_main01");
	CUI_IB_Static& back = b->m_background;
	CUIStatic* const states[4] = { back.GetE(), back.GetD(), back.GetT(), back.GetH() };
	for (int k = 0; k < 4; ++k)
		if (states[k])
			states[k]->SetStretchTexture(true);			// narrower than the texture
	b->SetText(caption);
	b->SetFont(font25());
	b->SetTextAlignment(CGameFont::alCenter);
	b->SetWindowName(name);
	b->SetMessageTarget(this);
	AttachChild(b);
	return b;
}

// Nothing of the stock menu and nothing of a level beside the frame.
void CBrowserDlg::Draw()
{
	CHK_DX(HW.pDevice->Clear(0, NULL, D3DCLEAR_TARGET, color_argb(255, 14, 17, 22), 1.f, 0));
	CUIDialogWnd::Draw();
}

// ---------------------------------------------------------------------------------------------
// The list

bool CBrowserDlg::Scan()
{
	m_scan_time = Device.dwTimeContinual;
	xr_vector<SDemo> found;
	list_folder(false, found);
	list_folder(true, found);
	bool changed = found.size() != m_demos.size();
	xr_vector<u8> kept(m_demos.size(), 0);
	for (u32 i = 0; i < found.size(); ++i)
	{
		u32 k = 0;
		while (k < m_demos.size() && !same_file(m_demos[k], found[i]))
			++k;
		if (k < m_demos.size())
		{
			// What is known of an unchanged file stays, its report with it.
			const u64 size = found[i].size, mtime = found[i].mtime;
			found[i] = m_demos[k];
			found[i].size = size;
			found[i].mtime = mtime;
			kept[k] = 1;
		}
		else
		{
			read_head(found[i]);
			changed = true;
		}
	}
	for (u32 k = 0; k < m_demos.size(); ++k)
		if (!kept[k])
			free(m_demos[k].report.text);
	m_demos.swap(found);
	return changed;
}

LPCSTR flavour_chip(const SDemo& demo)
{
	return SRMDemoToolFeatures(demo.facts.info.features) ? "TAS used" : (demo.facts.info.flavour & SRMD_FLAVOUR_TAS_CAPABLE) ? "TAS build" : "";
}

// What the right side says of TAS before a check. A file that is not closed, or whose time line cannot be read, may hold more
// than is known of it.
LPCSTR feature_status_line(const SFacts& f)
{
	return TasLine(SRMDemoToolFeatures(f.info.features) != 0, (f.info.flavour & SRMD_FLAVOUR_TAS_CAPABLE) != 0, f.info.state == ST_CLOSED && !f.index_failed);
}

LPCSTR state_chip(const SDemo& demo)
{
	return demo.recording ? "recording" : readable(demo) && demo.facts.info.state == ST_NOT_CLOSED ? "not closed" : "";
}

// CUIListWnd::RemoveAll makes the list forget that its scroll box holds the mouse, but not this dialog, which would go
// on sending every press to the list: the release of the button ends the hold only through the box.
void CBrowserDlg::EmptyList(CUIListWnd* list)
{
	if (GetMouseCapturer() == list)
		SetCapture(list, false);
	list->RemoveAll();
}

void CBrowserDlg::FillRows(bool keep_place)
{
	xr_vector<const SDemo*> order;
	u32 unsaved = 0, waiting = 0;
	for (u32 i = 0; i < m_demos.size(); ++i)
	{
		unsaved += m_demos[i].unsaved ? 1 : 0;
		waiting += m_demos[i].unsaved && !m_demos[i].recording ? 1 : 0;
		if (m_demos[i].unsaved == m_unsaved)
			order.push_back(&m_demos[i]);
	}
	std::sort(order.begin(), order.end(), newer_first);

	// A list that was read again stays where it was scrolled to: the row on top stays on top, also when a new demo
	// came in above it.
	const int scroll = m_list->GetListPosition();
	SPath top;
	top.s[0] = 0;
	if (scroll > 0 && scroll < int(m_row_paths.size()))
		top = m_row_paths[scroll];
	EmptyList(m_list);
	m_rows.clear();
	m_row_paths.clear();
	int select = -1, place = scroll;
	for (u32 i = 0; i < order.size(); ++i)
	{
		const SDemo& demo = *order[i];
		const bool good = readable(demo);
		if (!_wcsicmp(demo.path.s, m_selected.s))
			select = int(i);
		if (!_wcsicmp(demo.path.s, top.s))
			place = int(i);
		string32 date;
		short_date(demo.date, date);
		LPCSTR texts[c_cols] = { demo.name, state_chip(demo), good ? flavour_chip(demo) : "", date };

		CUIListItemEx* item = xr_new<CUIListItemEx>();
		item->SetAutoDelete(true);
		m_list->AddItem<CUIListItemEx>(item);
		for (int c = 0; c < c_cols; ++c)
		{
			CUIStatic* s = xr_new<CUIStatic>();
			s->SetAutoDelete(true);
			s->Init(c_col[c], 0, c_col_w[c], c_row_h);
			s->SetFont(font16());
			s->SetTextColor(!good && !demo.recording ? grey_colour() : c == 2 && SRMDemoToolFeatures(demo.facts.info.features) ? warn_colour() : text_colour());
			string256 fitted;
			fit_text(s->GetFont(), texts[c], c_col_w[c] - 4.f, fitted);
			s->SetText(fitted);
			item->AttachChild(s);
		}
		m_rows.push_back(int(order[i] - &m_demos[0]));
		m_row_paths.push_back(demo.path);
	}
	if (place > 0 && place < int(m_rows.size()))
		m_list->ScrollToPos(place);

	m_tab[0]->SetText(m_unsaved ? "Saved" : "[ Saved ]");
	string64 tab;
	sprintf_s(tab, sizeof(tab), m_unsaved ? "[ Unsaved %u ]" : "Unsaved %u", unsaved);
	m_tab[1]->SetText(tab);
	// The brackets mark the tab that is shown. The colour says that ended takes wait to be saved.
	m_tab[1]->SetTextColor(waiting ? warn_colour() : text_colour());
	m_btn[eName]->SetText(m_unsaved ? "Save" : "Rename");
	// Select() alone would scroll to the selected row, away from what the player looks at.
	Select(select < 0 && !m_rows.empty() ? 0 : select, !keep_place || select < 0);
}

void CBrowserDlg::Select(int row, bool scroll)
{
	for (int i = 0; i < m_list->GetItemsCount(); ++i)
		m_list->GetItem(i)->SendMessage(m_list, s16(i == row ? LIST_ITEM_SELECT : LIST_ITEM_UNSELECT), NULL);
	m_list->SetSelectedItem(row);
	if (scroll && row >= 0 && !m_list->GetItem(row)->IsShown())
		m_list->ScrollToPos(row);
	SelectionChanged();
}

SDemo* CBrowserDlg::Selected()
{
	const int row = m_list->GetSelectedItem();
	return row >= 0 && row < int(m_rows.size()) ? &m_demos[m_rows[row]] : NULL;
}

SDemo* CBrowserDlg::Find(const SPath& path)
{
	for (u32 i = 0; i < m_demos.size(); ++i)
		if (!_wcsicmp(m_demos[i].path.s, path.s))
			return &m_demos[i];
	return NULL;
}

void CBrowserDlg::SelectionChanged()
{
	const SDemo* demo = Selected();
	const bool same = demo && !_wcsicmp(demo->path.s, m_selected.s);
	if (!same)
	{
		// A typed name, a question and the last status belong to the file that was selected before.
		EndNameEdit();
		m_question = eNothing;
	}
	if (demo)
		m_selected = demo->path;
	else
		m_selected.s[0] = 0;
	const bool good = demo && readable(*demo);
	if (good && !demo->facts.indexed && !demo->recording)
	{
		if (!m_facts.Running() || _wcsicmp(m_facts.Path().s, demo->path.s))
			m_facts.Start(demo->path);
	}
	else
		m_facts.Stop();
	const bool ended = demo && !demo->recording;
	m_btn[eOpen]->Enable(good && ended);
	m_btn[eCheck]->Enable(ended || m_check.Running());			// "Stop" while a check runs
	m_btn[eName]->Enable(good && demo->facts.indexed);			// the offered name holds level and run
	m_btn[eDelete]->Enable(ended);
	FillInfo();
	if (!same)
		SelectedStatus();
}

void CBrowserDlg::SelectedStatus()
{
	const SDemo* demo = Selected();
	if (!demo)
		SetStatus(m_unsaved ? "No unsaved demos." : "No saved demos yet: srm_demos_record 1 starts a recording, srm_demos_savecurrent saves it.");
	else if (demo->recording)
		SetStatus("This demo is being recorded. srm_demos_record 0 ends the recording; then it can be checked, saved or deleted.");
	else if (demo->unsaved)
		SetStatus("An unsaved demo: Save moves it to the saved ones. Old unsaved demos are removed by later recordings. Enter opens, Delete removes, Esc leaves.");
	else
		SetStatus("Enter opens, F2 renames, Delete removes, Esc leaves. Check reads the whole file and lists what it finds.");
}

// ---------------------------------------------------------------------------------------------
// The right side

// keep_free: so many lines at the end stay free for what follows.
void CBrowserDlg::InfoLine(LPCSTR text, u32 colour, int keep_free)
{
	xr_vector<shared_str> lines;
	wrap_text(font16(), text, m_info[0]->GetWidth() - 4.f, lines);
	for (u32 i = 0; i < lines.size() && m_info_used < c_info_lines - keep_free; ++i, ++m_info_used)
	{
		m_info[m_info_used]->SetText(*lines[i]);
		m_info[m_info_used]->SetTextColor(colour);
	}
}

// The facts of a demo as lines of the right side: the levels, length and run, when it was recorded and how big, the build. The
// Saved list and the import view both show a demo through this, so that they say the same. date: UTC, "yyyy-mm-dd hh:mm:ss".
void CBrowserDlg::InfoFacts(const SFacts& f, bool recording, const char* date, u64 bytes, int projects)
{
	const SSrmDemoInfo& info = f.info;
	string1024 text;
	if (recording)
		InfoLine("being recorded now", text_colour());
	else if (f.index_failed)
		InfoLine("the time line cannot be read", warn_colour());
	else
	{
		// At most two lines of levels: their end is cut, so that the other facts stay visible. How much two lines
		// hold depends on where the blanks are.
		LPCSTR all = !f.indexed ? "reading the time line ..." : f.levels.shown[0] ? f.levels.shown : "no level, main menu only";
		const float width = m_info[0]->GetWidth() - 4.f;
		string256 levels;
		xr_vector<shared_str> lines;
		for (int tenths = 20; tenths == 20 || (tenths >= 10 && lines.size() > 2); --tenths)
		{
			fit_text(font16(), all, width * tenths / 10.f, levels);
			lines.clear();
			wrap_text(font16(), levels, width, lines);
		}
		InfoLine(levels, text_colour());
	}
	string64 length, run;
	demo_time(info.length_us, false, length);
	demo_time(info.run_rta_us, true, run);
	if (!f.indexed && info.state == ST_NOT_CLOSED)
		strcpy_s(text, "length not known yet");
	else if (!f.indexed && (info.features & (u64(1) << SRMD_FEATURE_LOCKSTEP)))	// the summary holds real time: demo time comes with the time line
		strcpy_s(text, f.run ? "length ...    run ..." : "length ...");
	else if (f.run && !info.run_rta_us)
		_snprintf_s(text, _TRUNCATE, "length %s    a run, its time is not known", length);		// a file without END
	else if (f.run)
		_snprintf_s(text, _TRUNCATE, "length %s    run %s%s", length, run, f.finished ? ", finished" : "");
	else
		_snprintf_s(text, _TRUNCATE, "length %s    no run", length);
	// Length and run come from the time line.
	if (!recording && !f.index_failed)
		InfoLine(text, text_colour());
	SYSTEMTIME at;
	if (local_date(date, at))
	{
		const u32 kb = u32((bytes + 1023) >> 10);
		string64 size = "", used = "";
		if (!recording)
			sprintf_s(size, sizeof(size), kb < 1024 ? ", %u KB" : ", %u.%u MB", kb < 1024 ? kb : kb >> 10, (kb & 1023) * 10 >> 10);
		if (projects)
			sprintf_s(used, sizeof(used), ", %d project%s", projects, projects == 1 ? "" : "s");
		_snprintf_s(text, _TRUNCATE, "recorded %04u-%02u-%02u %02u:%02u%s%s", at.wYear, at.wMonth, at.wDay,
			at.wHour, at.wMinute, size, used);
		InfoLine(text, text_colour());
	}
	_snprintf_s(text, _TRUNCATE, "build %s", info.build[0] ? info.build : "not named");
	InfoLine(text, text_colour());
}

void CBrowserDlg::FillInfo()
{
	m_info_used = 0;
	m_counts->Show(false);
	const SDemo* demo = Selected();
	string1024 text;
	if (demo)
	{
		const SFacts& f = demo->facts;
		const SSrmDemoInfo& info = f.info;
		if (f.open != SRM_OPEN_OK)
			InfoLine(f.open == SRM_OPEN_NOT_SRDM ? "This file is not a demo." : f.open == SRM_OPEN_VERSION ?
				"Recorded by a newer version of the mod." : "The file cannot be read.", warn_colour());
		if (readable(*demo))
			InfoFacts(f, demo->recording, demo->date, demo->size, project_count(*demo));
		const SReport& r = demo->report;
		if (r.result >= 0 && r.text)
		{
			// The first lines of the report: File, Signatures, TAS. Runs of blanks become one.
			LPCSTR p = r.text;
			for (int line = 0; line < 3 && *p; ++line)
			{
				int n = 0;
				for (; *p && *p != '\n'; ++p)
					if (n + 1 < int(sizeof(text)) && !(*p == ' ' && n && text[n - 1] == ' '))
						text[n++] = *p;
				text[n] = 0;
				if (*p)
					++p;
				InfoLine(text, line == 0 && strncmp(text, "File consistent", 15) ? warn_colour() : text_colour(), 2);
			}
			if (r.result == 0 && m_info_used < c_info_lines)
			{
				// Two lines, both inside the button: at 1024 x 768 the pane is too narrow for one.
				string256 counts;
				const u32 colour = r.count[VR_FINDING] ? warn_colour() : 0xffffffff;
				_snprintf_s(text, _TRUNCATE, "Findings %d   Listed %d   Unknown %d", r.count[VR_FINDING], r.count[VR_LISTED], r.count[VR_UNKNOWN]);
				fit_text(font16(), text, m_counts->GetWidth(), counts);
				m_counts->SetText(counts);
				m_counts->SetTextColor(colour);
				m_counts->SetWndPos(c_x0 + c_info_x + 10, c_y0 + c_pane_y + c_pad + c_line_h * m_info_used);
				m_counts->Show(!m_report_page);
				m_info[m_info_used++]->SetText("");
				InfoLine("> the whole report", colour);
				InfoLine(r.first, warn_colour());
			}
		}
		else if (readable(*demo))
		{
			// A file that is not closed, or whose time line cannot be read, may hold more than is known of it.
			InfoLine(feature_status_line(f), SRMDemoToolFeatures(info.features) ? warn_colour() : text_colour());
			InfoLine(info.state == ST_NOT_CLOSED && !demo->recording ? "not checked; the recording was not closed" : "not checked", grey_colour());
		}
	}
	for (int i = m_info_used; i < c_info_lines; ++i)
		m_info[i]->SetText("");
}

void CBrowserDlg::SetStatus(LPCSTR text, bool warn)
{
	strncpy_s(m_status_text, text, _TRUNCATE);
	xr_vector<shared_str> lines;
	wrap_text(font16(), m_status_text, m_status[0]->GetWidth() - 4.f, lines);
	for (u32 i = 0; i < c_status_lines; ++i)
	{
		m_status[i]->SetText(i < lines.size() ? *lines[i] : "");
		m_status[i]->SetTextColor(warn ? warn_colour() : text_colour());
	}
}

// ---------------------------------------------------------------------------------------------
// Pages

void CBrowserDlg::ShowTab(bool unsaved)
{
	EndNameEdit();
	m_question = eNothing;
	m_unsaved = unsaved;
	m_selected.s[0] = 0;
	m_changed_time = Device.dwTimeContinual;
	Scan();
	FillRows();
	SelectedStatus();
}

void CBrowserDlg::ShowReport(bool show)
{
	const SDemo* demo = Selected();
	if (show && (!demo || !demo->report.text))
		return;
	EndNameEdit();
	m_report_page = show;
	m_changed_time = Device.dwTimeContinual;
	m_list_frame->Show(!show);
	m_list->Show(!show);
	m_list->Enable(!show);
	m_info_frame->Show(!show);
	for (int i = 0; i < c_info_lines; ++i)
		m_info[i]->Show(!show);
	for (int i = 0; i < 2; ++i)
		m_tab[i]->Show(!show);
	m_report_frame->Show(show);
	m_report_list->Show(show);
	m_report_list->Enable(show);
	for (int i = 0; i < eClose; ++i)
		m_btn[i]->Show(!show);
	m_btn[eClose]->SetText(show ? "Back" : "Close");
	EmptyList(m_report_list);
	if (show)
	{
		xr_vector<shared_str> lines;
		for (LPCSTR p = demo->report.text; *p; )
		{
			const size_t n = strcspn(p, "\n");
			xr_vector<char> line;
			line.assign(p, p + n);
			line.push_back(0);
			wrap_text(font16(), &line[0], m_report_list->GetItemWidth() - 4.f, lines);
			p += n + (p[n] ? 1 : 0);
		}
		for (u32 i = 0; i < lines.size(); ++i)
		{
			CUIListItemEx* item = xr_new<CUIListItemEx>();
			item->SetAutoDelete(true);
			m_report_list->AddItem<CUIListItemEx>(item);
			CUIStatic* s = xr_new<CUIStatic>();
			s->SetAutoDelete(true);
			s->Init(0, 0, m_report_list->GetItemWidth(), c_line_h);
			s->SetFont(font16());
			s->SetTextColor(text_colour());
			s->SetText(*lines[i]);
			item->AttachChild(s);
		}
		string1024 text;
		_snprintf_s(text, _TRUNCATE, "The report on %s. Esc goes back.", demo->name);
		SetStatus(text);
	}
	else
		SelectedStatus();
	FillInfo();
}

void CBrowserDlg::Opened()
{
	ImportHide();
	ShowReport(false);
	ShowTab(false);
}

void CBrowserDlg::StopWork()
{
	if (m_opening)
	{
		m_opening = false;
		play::Session().Close("stopped in the browser");
	}
	ImportViewGone();								// a copy that the view started; one of the console goes on
	m_imp_op = 0;
	m_facts.Stop();
	m_check.Stop();
	m_imp_facts.Stop();
	m_shown_percent = -1;
	m_btn[eCheck]->SetText("Check");
	EndNameEdit();
	m_question = eNothing;
}

void CBrowserDlg::Poll()
{
	if (m_imp_on)
		ImportPoll();
	// Not under a typed name, a question or the report: the list waits.
	const bool idle = !m_naming && m_question == eNothing && !m_report_page && !m_opening && !m_imp_on;
	if (m_opening)
	{
		u32 percent;
		string1024 text;
		if (!play::Session().Reading(percent))
		{
			m_opening = false;
			_snprintf_s(text, _TRUNCATE, "%s cannot be opened: %s.", play::Session().Name(), play::Session().Why());
			SetStatus(text, true);
		}
		else if (m_shown_percent != long(percent))
		{
			m_shown_percent = long(percent);
			_snprintf_s(text, _TRUNCATE, "Opening %s: %u %%. Esc stops it.", play::Session().Name(), percent);
			SetStatus(text);
		}
	}
	// Nor are the rows made anew under a scroll box that the player holds. The worker's result waits.
	const bool held = GetMouseCapturer() == m_list;
	if (!held && !m_imp_on && m_facts.Finished())
		if (SDemo* demo = Find(m_facts.Path()))
		{
			demo->facts = m_facts.m_facts;
			FillRows(true);
		}
	if (!m_imp_on && m_check.Finished())
	{
		const SReport report = m_check.Take();
		m_shown_percent = -1;
		m_btn[eCheck]->SetText("Check");
		m_changed_time = Device.dwTimeContinual;
		SDemo* demo = Find(m_check.Path());
		string1024 text;
		if (demo && report.result != 2)
		{
			free(demo->report.text);
			demo->report = report;
			_snprintf_s(text, _TRUNCATE, report.result ? "%s could not be read." :
				"%s was checked: the right side shows the main lines, a click on the counts opens the whole report.", demo->name);
			Msg("%s checked %s: result %d, findings %d, listed %d, unknown %d", c_log, demo->name, report.result, report.count[VR_FINDING],
				report.count[VR_LISTED], report.count[VR_UNKNOWN]);
		}
		else
		{
			free(report.text);
			strcpy_s(text, demo ? "The check was stopped." : "The file that was checked is no longer there.");
		}
		if (idle)
			SetStatus(text, report.result == 1);
		SelectionChanged();
	}
	else if (idle && m_check.Running() && m_check.Percent() != m_shown_percent)
	{
		m_shown_percent = m_check.Percent();
		const SDemo* demo = Find(m_check.Path());
		string1024 text;
		_snprintf_s(text, _TRUNCATE, "Checking %s: %d %%", demo ? demo->name : "", int(m_shown_percent));
		SetStatus(text);
	}
	// A take that the recorder begins or closes, or a file that another program moved.
	if (idle && !held && Device.dwTimeContinual - m_scan_time >= c_rescan_ms && Scan())
		FillRows(true);
}

bool CBrowserDlg::SelectName(LPCSTR name)
{
	if (m_imp_on)
		return ImportSelectName(name);
	string_path stem;
	strncpy_s(stem, name, _TRUNCATE);
	const size_t n = strlen(stem);
	if (n > 5 && !_stricmp(stem + n - 5, ".srdm"))
		stem[n - 5] = 0;
	for (u32 i = 0; i < m_demos.size(); ++i)
		if (!_stricmp(m_demos[i].name, stem))
		{
			const SPath path = m_demos[i].path;
			if (m_demos[i].unsaved != m_unsaved)
				ShowTab(!m_unsaved);
			for (u32 row = 0; row < m_rows.size(); ++row)
				if (!_wcsicmp(m_demos[m_rows[row]].path.s, path.s))
					Select(int(row));
			return true;
		}
	return false;
}

// ---------------------------------------------------------------------------------------------
// What the buttons do

// A question that the same action answers with yes, at least half a second later: the second click of a double click
// asks again.
bool CBrowserDlg::Confirmed(EQuestion question, LPCSTR text)
{
	const u32 now = Device.dwTimeContinual;
	if (m_question == question && now - m_question_time >= c_confirm_ms)
	{
		m_question = eNothing;
		return true;
	}
	m_question = question;
	m_question_time = now;
	SetStatus(text, true);
	return false;
}

void CBrowserDlg::TakeBack()
{
	if (m_question == eNothing)
		return;
	m_question = eNothing;
	SetStatus("Nothing was done.");
}

bool CBrowserDlg::Busy(const SDemo& demo)
{
	if (m_opening)
		SetStatus("A demo is being opened; Esc stops it.", true);
	else if (m_check.Running() && !_wcsicmp(m_check.Path().s, demo.path.s))
		SetStatus("This demo is being checked; Stop ends the check.", true);
	else if (demo.unsaved && in_use(demo.path))
		SetStatus("This demo is still being recorded.", true);
	else
		return false;
	return true;
}

void stop_dialog();

void CBrowserDlg::OpenSelected()
{
	const SDemo* demo = Selected();
	if (!demo || !readable(*demo) || Busy(*demo))
		return;
	// One of its levels is enough (G.1): the parts on the others show their 2D picture only.
	LPCSTR const levels = demo->facts.levels.distinct;
	bool installed = !*levels;
	for (LPCSTR level = levels; *level && !installed; level += strlen(level) + 1)
	{
		string_path file, found;
		_snprintf_s(file, _TRUNCATE, "%s\\level", level);
		installed = !!FS.exist(found, "$game_levels$", file);
	}
	if (!installed)
	{
		string1024 text;
		_snprintf_s(text, _TRUNCATE, "%s needs the level %s, which is not installed.", demo->name, levels);
		SetStatus(text, true);
		return;
	}
	if (g_pGameLevel && !Confirmed(eAskOpen, "This ends the current game. Unsaved progress is lost. Open again to go on, Esc to stay."))
		return;
	// The file is read while the browser stays; a file that cannot be played is told here (Poll). Then the session takes the
	// game over and the browser goes (BrowserHandOver).
	m_shown_percent = -1;
	if (EditorOpenDemo(demo->path.s, demo->name, c_owner))
		m_opening = true;
	else
		SetStatus(play::Session().Why(), true);
}

void CBrowserDlg::OpenPath(const wchar_t* path)
{
	if (!path[0])
	{
		Msg("! %s the demo that was named is not opened: no full path of a .srdm file", c_log);
		SetStatus("The demo that was named is not opened: it needs the full path of a .srdm file.", true);
		return;
	}
	const wchar_t* const slash = wcsrchr(path, L'\\');
	string_path name;
	narrow(slash ? slash + 1 : path, name, sizeof(name));
	const size_t n = strlen(name);
	if (n > 5 && !_stricmp(name + n - 5, ".srdm"))
		name[n - 5] = 0;
	m_shown_percent = -1;
	if (EditorOpenDemo(path, name, c_owner))
		m_opening = true;
	else
		SetStatus(play::Session().Why(), true);
}

void CBrowserDlg::Check()
{
	if (m_check.Running())
	{
		if (Device.dwTimeContinual - m_changed_time >= c_confirm_ms)
			m_check.Cancel();
		return;
	}
	const SDemo* demo = Selected();
	if (!demo || Busy(*demo))
		return;
	if (!m_check.Start(demo->path))
	{
		SetStatus("The check could not start.", true);
		return;
	}
	m_shown_percent = -1;
	m_changed_time = Device.dwTimeContinual;
	m_btn[eCheck]->SetText("Stop");
}

// Rename, and Save for an unsaved demo: both move the file into demos\ under the typed name.
void CBrowserDlg::StartNameEdit()
{
	const SDemo* demo = Selected();
	if (!demo || !readable(*demo) || Busy(*demo) || !demo->facts.indexed)
		return;
	strncpy_s(m_name_default, demo->name, _TRUNCATE);
	if (demo->unsaved)
	{
		// The name srm_demos_savecurrent gives: date (it is the file's name), first level, run (D.6). A file that was put
		// there by hand may have any name.
		string64 taken;
		if (!PlainName(demo->name))
			strcpy_s(m_name_default, SRMDemoReduceName(demo->name, taken, sizeof(taken)) ? taken : "demo");
		string64 run = "norun", level;
		const u32 run_s = u32(demo->facts.info.run_rta_us / 1000000);
		if (demo->facts.run)
			sprintf_s(run, "%u-%02u", run_s / 60, run_s % 60);
		if (!SRMDemoReduceName(demo->facts.info.first_level, level, sizeof(level)))
			strcpy_s(level, "menu");
		string256 base;
		strcpy_s(base, m_name_default);
		if (!demo->facts.index_failed)
			_snprintf_s(m_name_default, _TRUNCATE, "%.150s_%s_%s", base, level, run);
	}
	m_question = eNothing;
	m_naming = true;
	m_name_of = demo->path;
	m_edit_label->SetText(demo->unsaved ? "Save as" : "Rename to");
	m_edit_label->Show(true);
	m_edit_frame->Show(true);
	m_edit->Show(true);
	m_edit->Enable(true);
	m_edit->SetText(m_name_default);
	FocusEdit();
	SetStatus("Type the name (a-z, 0-9, _ and -, at most 48 characters). Enter confirms, Esc goes back.");
}

void CBrowserDlg::FocusEdit()
{
	SetKeyboardCapture(m_edit, true);
	m_edit->CaptureFocus(true);						// after the capture: taking it again drops the focus
}

void CBrowserDlg::EndNameEdit()
{
	m_naming = false;
	if (m_imp_on)
		return;										// the field is the import view's From line then
	SetKeyboardCapture(m_edit, false);
	m_edit->CaptureFocus(false);
	m_edit_label->Show(false);
	m_edit_frame->Show(false);
	m_edit->Show(false);
	m_edit->Enable(false);
}

void CBrowserDlg::CommitNameEdit()
{
	SDemo* demo = m_naming ? Find(m_name_of) : NULL;
	if (!demo)
	{
		EndNameEdit();
		return;
	}
	const bool was_unsaved = demo->unsaved;
	string256 base;
	string1024 text;
	if (!strcmp(m_edit->GetText(), m_name_default))
	{
		if (!was_unsaved)
		{
			EndNameEdit();
			SelectedStatus();
			return;
		}
		strcpy_s(base, m_name_default);
	}
	else if (!SRMDemoReduceName(m_edit->GetText(), base, sizeof(base)))
	{
		SetStatus("A name needs at least one letter or digit (a-z, 0-9).", true);
		FocusEdit();
		return;
	}
	string_path old_name;
	strcpy_s(old_name, demo->name);
	// demos\<base>.srdm, or <base>_2.srdm and so on; never replaces a file (D.6).
	SPath to, folder;
	to.s[0] = 0;
	const u32 error = demos_folder(false, folder) ? EdMoveToFree(demo->path.s, folder.s, base, to.s, c_path) : ERROR_INVALID_NAME;
	EndNameEdit();
	if (error)
	{
		_snprintf_s(text, _TRUNCATE, "%s could not be %s: Windows error %u.", old_name, was_unsaved ? "saved" : "renamed", error);
		SetStatus(text, true);
		Msg("! %s %s", c_log, text);
		return;
	}
	// The entry goes with the file, so its facts and its report are kept.
	demo->path = to;
	demo->unsaved = false;
	wchar_t* name = wcsrchr(to.s, L'\\') + 1;
	name[EdStemLength(name)] = 0;
	narrow(name, demo->name, sizeof(demo->name));
	_snprintf_s(text, _TRUNCATE, was_unsaved ? "%s was saved as %s." : "%s is now %s.", old_name, demo->name);
	if (!was_unsaved)
		m_selected = demo->path;
	Scan();
	FillRows();
	SetStatus(text);
	Msg("%s %s", c_log, text);
}

void CBrowserDlg::DeleteSelected()
{
	const SDemo* demo = Selected();
	if (!demo || Busy(*demo))
		return;
	string1024 text;
	_snprintf_s(text, _TRUNCATE, "Press Delete again to remove %s for good.", demo->name);
	if (!Confirmed(eAskDelete, text))
		return;
	m_facts.Stop();
	const bool done = DeleteFileW(demo->path.s) != 0;
	const u32 error = done ? 0 : GetLastError();
	if (done)
		_snprintf_s(text, _TRUNCATE, "%s was removed.", demo->name);
	else
		_snprintf_s(text, _TRUNCATE, "%s could not be removed: Windows error %u.", demo->name, error);
	if (done)
	{
		// The row beside the removed one is selected next, not the first of the list.
		const int row = m_list->GetSelectedItem(), next = row + 1 < int(m_rows.size()) ? row + 1 : row - 1;
		if (next >= 0)
			m_selected = m_demos[m_rows[next]].path;
	}
	Scan();
	FillRows();
	SetStatus(text, !done);
	Msg("%s%s %s", done ? "" : "! ", c_log, text);
}

void CBrowserDlg::OpenFolder()
{
	SPath folder;
	if (!demos_folder(m_unsaved, folder) || GetFileAttributesW(folder.s) == INVALID_FILE_ATTRIBUTES)
		SetStatus("The folder does not exist yet: nothing was recorded.", true);
	else if (INT_PTR(ShellExecuteW(NULL, L"open", folder.s, NULL, NULL, SW_SHOWNORMAL)) <= 32)
		SetStatus("The folder could not be opened.", true);
}

// ---------------------------------------------------------------------------------------------
// Input

void CBrowserDlg::Click(CUIWindow* control)
{
	if (m_imp_on)
	{
		ImportClick(control);
		return;
	}
	const int b = int(std::find(m_btn, m_btn + int(eButtons), control) - m_btn);
	const bool soon = Device.dwTimeContinual - m_changed_time < c_confirm_ms;
	if (m_report_page)
	{
		if (b == eClose && !soon)
			ShowReport(false);
		return;
	}
	if (!(b == eDelete && m_question == eAskDelete) && !(b == eOpen && m_question == eAskOpen))
		TakeBack();
	if (control == m_tab[0] || control == m_tab[1])
	{
		ShowTab(control == m_tab[1]);
		return;
	}
	if (control == m_counts)
	{
		ShowReport(true);
		return;
	}
	if (m_naming)
	{
		if (b == eName)
		{
			CommitNameEdit();
			return;
		}
		// Every other button leaves the name field.
		EndNameEdit();
		SelectedStatus();
	}
	switch (b)
	{
	case eOpen:		if (!soon)	OpenSelected();	break;
	case eCheck:	Check();					break;
	case eName:		StartNameEdit();			break;
	case eDelete:	DeleteSelected();			break;
	case eFolder:	OpenFolder();				break;
	case eImport:	if (!soon)	ImportOpen();	break;
	case eClose:	if (!soon)	BrowserClose();	break;
	}
}

void CBrowserDlg::SendMessage(CUIWindow* pWnd, s16 msg, void* pData)
{
	if (msg == BUTTON_CLICKED && pWnd != m_list && pWnd != m_report_list && pWnd != m_imp_list)
		Click(pWnd);
	else if (pWnd == m_imp_list && msg == LIST_ITEM_CLICKED)
		ImportSelectionChanged();
	else if (pWnd == m_list && msg == LIST_ITEM_CLICKED)
	{
		// The click of a double click comes after it: on the demo that the question is about it is no answer.
		const SDemo* demo = Selected();
		if (m_question != eAskOpen || !demo || _wcsicmp(demo->path.s, m_selected.s))
			TakeBack();
		SelectionChanged();
	}
	else if (pWnd == m_list && msg == WINDOW_LBUTTON_DB_CLICK)
	{
		// The list sends this for two quick presses anywhere in it, its scroll bar included: only the selected row counts.
		const int row = m_list->GetSelectedItem();
		if (m_report_page || row < 0 || !m_list->GetItem(row)->IsShown() || Device.dwTimeContinual - m_changed_time < c_confirm_ms)
			return;
		Frect item, list;
		m_list->GetItem(row)->GetAbsoluteRect(item);
		m_list->GetAbsoluteRect(list);
		Fvector2 at = GetUICursor()->GetPos();
		if (item.in(at) && list.in(at))
			OpenSelected();
	}
	else if (pWnd == m_edit && msg == EDIT_TEXT_COMMIT)
	{
		if (m_imp_on)
			ImportEnter();
		else
			CommitNameEdit();
	}
}

// Every key is taken, so that none reaches the stock menu.
bool CBrowserDlg::OnKeyboard(int dik, EUIMessages keyboard_action)
{
	if (keyboard_action != WINDOW_KEY_PRESSED || (dik >= MOUSE_1 && dik <= MOUSE_3))
	{
		CUIDialogWnd::OnKeyboard(dik, keyboard_action);
		return true;
	}
	if (m_imp_on)
		return ImportKey(dik);
	if (dik == DIK_ESCAPE)
	{
		if (m_report_page)
			ShowReport(false);
		else if (m_naming)
		{
			EndNameEdit();
			SelectedStatus();
		}
		else if (m_question != eNothing)
			TakeBack();
		else if (m_opening)
		{
			m_opening = false;
			play::Session().Close("stopped in the browser");
			SetStatus("The opening was stopped.");
		}
		else
			BrowserClose();
		return true;
	}
	if (m_report_page)
	{
		if (dik == DIK_UP || dik == DIK_DOWN)
			m_report_list->OnMouse(0, 0, dik == DIK_UP ? WINDOW_MOUSE_WHEEL_UP : WINDOW_MOUSE_WHEEL_DOWN);
		return true;
	}
	if (m_naming)
	{
		CUIDialogWnd::OnKeyboard(dik, keyboard_action);
		return true;
	}
	const bool enter = dik == DIK_RETURN || dik == DIK_NUMPADENTER;
	if (!(dik == DIK_DELETE && m_question == eAskDelete) && !(enter && m_question == eAskOpen))
		TakeBack();
	if (enter)
		OpenSelected();
	else if (dik == DIK_DELETE)
		DeleteSelected();
	else if (dik == DIK_F2)
		StartNameEdit();
	else if ((dik == DIK_UP || dik == DIK_DOWN) && !m_rows.empty())
	{
		const int count = int(m_rows.size());
		Select((m_list->GetSelectedItem() + (dik == DIK_UP ? count - 1 : 1)) % count);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// The harness

bool CBrowserDlg::PointAt(LPCSTR control, Frect& out)
{
	CUIWindow* w = NULL;
	if (!xr_strcmp(control, "row") && m_imp_on && m_imp_list->GetSelectedItem() >= 0)
		w = m_imp_list->GetItem(m_imp_list->GetSelectedItem());
	else if (!xr_strcmp(control, "row") && m_list->IsShown() && m_list->GetSelectedItem() >= 0)
		w = m_list->GetItem(m_list->GetSelectedItem());
	// A name may belong to a control of each page ("import" is a button of the list and of the view): the shown one counts.
	CUIWindow* const named[] = { m_btn[0], m_btn[1], m_btn[2], m_btn[3], m_btn[4], m_btn[5], m_btn[6], m_imp_btn[0], m_imp_btn[1],
		m_imp_btn[2], m_tab[0], m_tab[1], m_imp_place[0], m_imp_place[1], m_imp_place[2], m_imp_place[3], m_imp_place[4] };
	for (u32 i = 0; i < sizeof(named) / sizeof(named[0]); ++i)
		if (!xr_strcmp(*named[i]->WindowName(), control) && (!w || named[i]->IsShown()))
			w = named[i];
	if (!xr_strcmp(control, "report"))
		w = m_counts;
	if (!xr_strcmp(control, "from") && m_imp_on)
		w = m_edit;
	if (!w || !w->IsShown())
		return false;
	w->GetAbsoluteRect(out);
	return true;
}

bool CBrowserDlg::SetEditText(LPCSTR text)
{
	if (m_naming || m_imp_on)
		m_edit->SetText(text);
	return m_naming || m_imp_on;
}

void CBrowserDlg::Dump()
{
	if (m_imp_on)
	{
		ImportDump();
		return;
	}
	Msg("%s browser page=%s tab=%s level_loaded=%d checking=%d covers_timer=%d owner=%s", c_log, m_report_page ? "report" : "list",
		m_unsaved ? "unsaved" : "saved", g_pGameLevel ? 1 : 0, m_check.Running() ? 1 : 0, (g_srm_overlays_covered & SRM_COVER_BROWSER) ? 1 : 0, SRMDemoExclusiveOwner() ? SRMDemoExclusiveOwner() : "free");
	for (u32 row = 0; row < m_rows.size(); ++row)
	{
		const SDemo& d = m_demos[m_rows[row]];
		string256 fitted;
		fit_text(font16(), d.name, c_col_w[0] - 4.f, fitted);
		Msg("%s row %s | %s | %s | state=%u selected=%d shown=%d cut=%d", c_log, d.name, state_chip(d), flavour_chip(d), d.facts.info.state,
			int(row) == m_list->GetSelectedItem() ? 1 : 0, m_list->GetItem(row)->IsShown() ? 1 : 0, strcmp(fitted, d.name) ? 1 : 0);
	}
	for (int i = 0; i < m_info_used; ++i)
	{
		const bool counts = m_counts->IsShown() && fsimilar(m_counts->GetWndPos().y, m_info[i]->GetWndPos().y);
		LPCSTR text = counts ? m_counts->GetText() : m_info[i]->GetText();
		Msg("%s info %s", c_log, text ? text : "");
		if (text && text_width(font16(), text) > m_info[0]->GetWidth())
			Msg("! %s info line too wide: %s", c_log, text);
	}
	if (m_naming)
		Msg("%s field %s", c_log, m_edit->GetText());
	Msg("%s tabs %s | %s", c_log, m_tab[0]->GetText(), m_tab[1]->GetText());
	Msg("%s status %s", c_log, m_status_text);
	for (int i = 0; i < eButtons; ++i)
		if (m_btn[i]->IsShown())
			Msg("%s button %s caption=%s enabled=%d", c_log, *m_btn[i]->WindowName(), m_btn[i]->GetText(), m_btn[i]->IsEnabled() ? 1 : 0);
}

// ---------------------------------------------------------------------------------------------
// Showing and stopping
// ---------------------------------------------------------------------------------------------

CBrowserDlg*	s_dlg	= NULL;			// built at the first open, kept to the end of the process
CUIDialogWnd*	s_stock	= NULL;			// the stock main-menu dialog that the browser stopped

bool really_shown()
{
	return s_dlg && s_dlg->IsShown() && MainMenu() && MainMenu()->IsActive() && MainMenu()->MainInputReceiver() == s_dlg;
}

// A main menu that someone else closed drops the dialog without hiding it, and may have freed the stock one.
void sync()
{
	if (s_dlg && s_dlg->IsShown() && !really_shown())
	{
		s_dlg->Hide();
		s_stock = NULL;
	}
}

void free_owner()
{
	LPCSTR owner = SRMDemoExclusiveOwner();
	if (owner && !xr_strcmp(owner, c_owner))
		SRMDemoExclusiveSet(NULL);
}

// Runs while the browser is shown, outside the dialogs' own update: the workers' results, the folders, the cursor.
// When the browser is gone without BrowserClose (main_menu off, a load from the console) it gives the owner back.
class CWatch : public pureFrame, public pureAppEnd
{
public:
	CWatch() : m_on(false) {}
	void Start()
	{
		if (m_on)
			return;
		m_on = true;
		g_srm_overlays_covered |= SRM_COVER_BROWSER;
		Device.seqFrame.Add(this, REG_PRIORITY_LOW);
		Device.seqAppEnd.Add(this);
	}
	void Stop()
	{
		if (m_on)
		{
			m_on = false;
			g_srm_overlays_covered &= ~SRM_COVER_BROWSER;
			Device.seqFrame.Remove(this);
			Device.seqAppEnd.Remove(this);
		}
		if (s_dlg)
			s_dlg->StopWork();
		free_owner();
	}
	virtual void OnFrame()
	{
		sync();
		if (!really_shown())
		{
			Msg("%s browser gone with the main menu", c_log);
			Stop();
			return;
		}
		if (!GetUICursor()->IsVisible())
			GetUICursor()->Show();
		s_dlg->Poll();
	}
	virtual void OnAppEnd()
	{
		if (s_dlg)
			s_dlg->StopWork();
	}
private:
	bool	m_on;
};
CWatch			s_watch;

void stop_dialog()
{
	sync();
	if (really_shown())
	{
		MainMenu()->StartStopMenu(s_dlg, true);
		if (s_stock && !s_stock->IsShown())
		{
			MainMenu()->StartStopMenu(s_stock, true);
			MainMenu()->ShowPPDraw(true);			// the magnifier of the stock menu, as main_menu:Show(true) does
		}
	}
	s_stock = NULL;
	s_watch.Stop();
}

bool show_in_menu()
{
	if (Console->bVisible)
		Console->Hide();
	if (!MainMenu()->IsActive())
		MainMenu()->Activate(true);
	if (!MainMenu()->IsActive())
		return false;
	if (!s_dlg)
	{
		s_dlg = xr_new<CBrowserDlg>();
		s_dlg->Build();
	}
	CUIDialogWnd* top = MainMenu()->MainInputReceiver();
	if (top && top->IsShown())
	{
		s_stock = top;
		MainMenu()->StartStopMenu(top, true);
		MainMenu()->ShowPPDraw(false);
	}
	MainMenu()->StartStopMenu(s_dlg, true);
	s_watch.Start();
	return true;
}

int key_code(LPCSTR name)
{
	static const struct { const char* name; int dik; } keys[] = {
		{ "enter", DIK_RETURN }, { "esc", DIK_ESCAPE }, { "delete", DIK_DELETE }, { "f2", DIK_F2 }, { "up", DIK_UP }, { "down", DIK_DOWN },
		{ "s", DIK_S }
	};
	for (u32 i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
		if (!xr_strcmp(keys[i].name, name))
			return keys[i].dik;
	return 0;
}

// A press and a release where the cursor is, through the main menu's receiver.
void mouse_click()
{
	MainMenu()->IR_OnMousePress(0);
	MainMenu()->IR_OnMouseRelease(0);
}

}	// namespace browser_detail

// The names of browser_detail stay out of the files that follow in SrmGameUnitEd.cpp.
bool BrowserIsOpen()
{
	using namespace browser_detail;
	sync();
	return really_shown();
}

void BrowserOpen(LPCSTR file)
{
	using namespace browser_detail;
	sync();
	if (!really_shown())
	{
		LPCSTR refused = NULL;
		string256 holds;
		LPCSTR owner = SRMDemoExclusiveOwner();
		if (owner && xr_strcmp(owner, c_owner))
		{
			_snprintf_s(holds, _TRUNCATE, "%s holds the game", owner);
			refused = holds;
		}
		else if (!g_loading_events.empty())
			refused = "a level is being loaded";
		else if (g_pGameLevel && GameID() != GAME_SINGLE)
			refused = "not in a multiplayer game";
		// Neutral for the recorder: a running take goes on until a demo is opened.
		else if (!SRMDemoExclusiveSet(c_owner))
			refused = "the game is in use";
		else if (!show_in_menu())
		{
			free_owner();
			refused = "the main menu cannot be opened now";
		}
		if (refused)
		{
			Msg("! srm_demos_editor: %s", refused);
			return;
		}
		Msg("%s browser open%s", c_log, g_pGameLevel ? " over a level" : "");
		s_dlg->Opened();
	}
	if (file && file[0])
	{
		if (s_dlg->SelectName(file))
			s_dlg->OpenSelected();
		else
		{
			string1024 text;
			_snprintf_s(text, _TRUNCATE, "There is no demo %s.", file);
			s_dlg->SetStatus(text, true);
		}
	}
}

void BrowserOpenPath(const wchar_t* path)
{
	using namespace browser_detail;
	BrowserOpen(NULL);								// says why when it cannot
	if (really_shown())
		s_dlg->OpenPath(path);
}

void BrowserClose()
{
	using namespace browser_detail;
	sync();
	if (!really_shown())
		return;
	stop_dialog();
	Msg("%s browser closed", c_log);
}

void BrowserHandOver()
{
	using namespace browser_detail;
	if (s_dlg)
		s_dlg->HandOver();
	BrowserClose();
}

void BrowserBack(LPCSTR name, LPCSTR why)
{
	using namespace browser_detail;
	string_path known;							// both may be the session's own
	string1024 text;
	strcpy_s(known, name);
	_snprintf_s(text, _TRUNCATE, "%s was closed: %s.", name, why);
	const bool told = xr_strcmp(why, "by the user") != 0;
	BrowserOpen(NULL);
	if (!really_shown())
		return;
	s_dlg->SelectName(known);
	if (told)
		s_dlg->SetStatus(text, true);
}

void BrowserTest(LPCSTR args)
{
	using namespace browser_detail;
	string64 verb;
	string_path what;
	verb[0] = what[0] = 0;
	sscanf(args, "%63s %255[^\n]", verb, what);			// a file name may hold blanks
	if (!BrowserIsOpen())
	{
		Msg("%s browser closed, owner=%s covers_timer=%d", c_log, SRMDemoExclusiveOwner() ? SRMDemoExclusiveOwner() : "free",
			(g_srm_overlays_covered & SRM_COVER_BROWSER) ? 1 : 0);
		return;
	}
	Frect at;
	if (!xr_strcmp(verb, "dump"))
		s_dlg->Dump();
	else if (!xr_strcmp(verb, "select"))
	{
		if (!s_dlg->SelectName(what))
			Msg("! %s no demo %s", c_log, what);
	}
	else if (!xr_strcmp(verb, "text"))
	{
		if (!s_dlg->SetEditText(what))
			Msg("! %s no name is asked for", c_log);
	}
	else if (!xr_strcmp(verb, "paste"))
		s_dlg->ImportPasteText(what);
	else if (!xr_strcmp(verb, "key") && key_code(what))
	{
		MainMenu()->IR_OnKeyboardPress(key_code(what));
		MainMenu()->IR_OnKeyboardRelease(key_code(what));
	}
	else if (!xr_strcmp(verb, "point") && s_dlg->PointAt(what, at))
	{
		GetUICursor()->SetPos((at.x1 + at.x2) * 0.5f, (at.y1 + at.y2) * 0.5f);
		MainMenu()->IR_OnMouseMove(0, 0);
	}
	else if (!xr_strcmp(verb, "click") || !xr_strcmp(verb, "double"))
	{
		mouse_click();
		if (!xr_strcmp(verb, "double"))
			mouse_click();
	}
	else
		Msg("! srm_demos_test_browser %s: dump | select <name> | point <control> | click | double | key <name> | text <value> | paste <path>", args);
}

}}

#pragma warning(pop)
