// The import view of the browser (design "I. Import"): a mode of
// CBrowserDlg (SrmEdBrowser.cpp) that takes the place of the list of saved demos. The files and the worker are the shared
// import job (SrmEdImportJob.h); this file is the From line, the places, the list of the source's demos, the facts of the
// selected one, the progress and the keys. Part of SrmGameUnitEd.cpp, after SrmEdBrowser.cpp.

#include "../../../xr_input.h"

namespace srmd { namespace ed {

namespace browser_detail {

const char* const	c_place_name[c_places]		= { "downloads", "desktop", "documents", "public", "last" };
const char* const	c_place_caption[c_places]	= { "Downloads", "Desktop", "Documents", "Stock demos", "Last used" };

// The columns of the list of the source's demos: name, state, level, run, date, size. A unit is a pixel at 1024 x 768,
// where the letters are largest.
const float			c_imp_x[c_imp_cols]			= { 0.f, 140.f, 234.f, 342.f, 396.f, 444.f };
const float			c_imp_w[c_imp_cols]			= { 138.f, 94.f, 108.f, 52.f, 46.f, 66.f };
const u32			c_imp_second_ms				= 3000;		// the second Esc of a copy comes within this time

// The folders of Windows by their ids: SHGetKnownFolderPath is Vista's, and the engine's headers ask for the older
// interface, so it is fetched when it is needed.
const GUID c_id_downloads	= { 0x374DE290, 0x123F, 0x4565, { 0x91, 0x64, 0x39, 0xC4, 0x92, 0x5E, 0x46, 0x7B } };
const GUID c_id_desktop		= { 0xB4BFCC3A, 0xDB2C, 0x424C, { 0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41 } };
const GUID c_id_documents	= { 0xFDD39AD0, 0x238F, 0x46AF, { 0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7 } };
const GUID c_id_public_docs	= { 0xED4824AF, 0xDCE4, 0x45A8, { 0x81, 0xE2, 0xFC, 0x79, 0x65, 0x08, 0x36, 0x34 } };

typedef HRESULT (WINAPI *FnKnownFolderPath)(const GUID&, DWORD, HANDLE, PWSTR*);
typedef void (WINAPI *FnTaskMemFree)(LPVOID);

bool known_folder(const GUID& id, SPath& out)
{
	const HMODULE shell = LoadLibraryW(L"shell32.dll"), ole = LoadLibraryW(L"ole32.dll");
	const FnKnownFolderPath get = shell ? (FnKnownFolderPath)GetProcAddress(shell, "SHGetKnownFolderPath") : NULL;
	const FnTaskMemFree release = ole ? (FnTaskMemFree)GetProcAddress(ole, "CoTaskMemFree") : NULL;
	PWSTR path = NULL;
	bool ok = false;
	if (get && release && SUCCEEDED(get(id, 0, NULL, &path)) && path)
		ok = wcslen(path) + 1 <= size_t(c_path) && wcscpy_s(out.s, c_path, path) == 0;
	if (path && release)
		release(path);
	return ok;
}

bool is_folder(const wchar_t* path)
{
	const DWORD a = GetFileAttributesW(path);
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool imp_readable(const SImportRow& r)
{
	return FactsReadable(r.facts.open);
}

LPCSTR imp_state_text(const SImportRow& r)
{
	switch (r.state)
	{
	case eRowNew:			return "new";
	case eRowHere:			return "here already";
	case eRowNotDemo:		return "not a demo";
	case eRowBeingWritten:	return "being written";
	case eRowImported:		return "imported";
	default:				return "failed";
	}
}

// The level cell: the first level that the Saved list shows for the demo (its levels line), "menu" for a demo that
// really starts in the main menu. "..." until the time line is read.
void imp_level_text(const SFacts& f, string64& out)
{
	if (!f.indexed)
		strcpy_s(out, "...");
	else if (f.index_failed)
		out[0] = 0;
	else
		strcpy_s(out, f.levels.distinct[0] ? f.levels.distinct : "menu");
}

// The run as the list shows it: "12:34", "1:02:03", "no run", "..." until the time line is read (the run of a lockstep
// take is its true RTA, the one that the right side and the Saved list say).
void imp_run_text(const SFacts& f, string64& out)
{
	const SSrmDemoInfo& info = f.info;
	if (!f.indexed)
		strcpy_s(out, "...");
	else if (f.index_failed)
		out[0] = 0;
	else if (!f.run)
		strcpy_s(out, "no run");
	else if (!info.run_rta_us)
		strcpy_s(out, "a run");
	else
	{
		const u32 s = u32(info.run_rta_us / 1000000 % 60), m = u32(info.run_rta_us / 60000000 % 60), h = u32(info.run_rta_us / 3600000000ui64);
		if (h)
			sprintf_s(out, "%u:%02u:%02u", h, m, s);
		else
			sprintf_s(out, "%u:%02u", m, s);
	}
}

void imp_size_text(u64 size, string32& out)
{
	const u32 kb = u32((size + 1023) >> 10);
	if (kb < 1024)
		sprintf_s(out, "%u KB", kb);
	else if (kb < 1024 * 1024)
		sprintf_s(out, "%u.%u MB", kb >> 10, (kb & 1023) * 10 >> 10);
	else
		sprintf_s(out, "%u.%u GB", kb >> 20, (kb & 1048575) * 10 >> 20);
}

struct SImpCells { string256 text[c_imp_cols]; };

void imp_cells(const SImportRow& r, SImpCells& c)
{
	const bool good = imp_readable(r);
	string64 level, run;
	string32 date, size;
	imp_level_text(r.facts, level);
	imp_run_text(r.facts, run);
	short_date(r.date, date);
	imp_size_text(r.size, size);
	strncpy_s(c.text[0], r.name, _TRUNCATE);
	strcpy_s(c.text[1], imp_state_text(r));
	strcpy_s(c.text[2], good ? level : "");
	strcpy_s(c.text[3], good ? run : "");
	strcpy_s(c.text[4], date);
	strcpy_s(c.text[5], r.state == eRowFailed && !r.size ? "" : size);
}
u32 imp_colour(const SImportRow& r)
{
	switch (r.state)
	{
	case eRowNew:
	case eRowImported:		return text_colour();
	case eRowHere:
	case eRowNotDemo:		return grey_colour();
	default:				return warn_colour();
	}
}

// ---------------------------------------------------------------------------------------------
// Building and showing

void CBrowserDlg::ImportBuild()
{
	m_imp_list = MakeList(c_left + 10, c_pane_y + c_pad, c_list_w - 20, c_pane_h - 2 * c_pad, c_row_h, "import_list");
	m_imp_list->ShowSelectedItem(true);
	for (int i = 0; i < c_places; ++i)
	{
		m_imp_place[i] = MakeTextButton(c_right - 100, 33, 100, c_place_name[i]);
		m_imp_place[i]->SetText(c_place_caption[i]);
		m_imp_place[i]->SetTextAlignment(CGameFont::alCenter);
		m_imp_place_path[i].s[0] = 0;
	}
	m_imp_btn[0] = MakeButton(0, "import", "Import");
	m_imp_btn[1] = MakeButton(1, "import_all", "Import all");
	m_imp_btn[2] = MakeButton(eButtons - 1, "back", "Back");
	ImportHide();
}

// Only the view's own widgets go; the dialog shows its list again through ShowReport(false) and ShowTab.
void CBrowserDlg::ImportHide()
{
	m_imp_on = false;
	m_imp_facts.Stop();
	m_imp_list->Show(false);
	m_imp_list->Enable(false);
	for (int i = 0; i < c_places; ++i)
		m_imp_place[i]->Show(false);
	for (int i = 0; i < 3; ++i)
		m_imp_btn[i]->Show(false);
	m_btn[eClose]->Show(true);						// ShowReport keeps it shown for its Back
	m_caption->SetText("DEMOS");
	m_edit->SetWide(false);
}

// The places that exist, right-aligned on the row of the tabs. A place that does not exist is not shown.
void CBrowserDlg::ImportPlaces()
{
	wchar_t demos[kImpPath], unsaved[kImpPath];
	ImportOwnFolders(demos, unsaved);
	SPath found[c_places];
	bool ok[c_places] = { false, false, false, false, false };
	ok[0] = known_folder(c_id_downloads, found[0]);
	ok[1] = known_folder(c_id_desktop, found[1]);
	ok[2] = known_folder(c_id_documents, found[2]);
	if (known_folder(c_id_public_docs, found[3]))
		ok[3] = wcscat_s(found[3].s, c_path, L"\\STALKER-SHOC\\demos") == 0 && !ImpOwnFolder(found[3].s, demos, unsaved);
	wchar_t last[kImpPath];
	if (ImportLastFolder(last))
		ok[4] = wcscpy_s(found[4].s, c_path, last) == 0;
	float x = c_right;
	for (int i = c_places - 1; i >= 0; --i)
	{
		// The folders of Windows are taken to exist: asking a redirected one (OneDrive, a share) that does not answer would freeze
		// the game; the list reports a folder that cannot be read.
		m_imp_place_on[i] = ok[i] && (i < 3 || is_folder(found[i].s));
		m_imp_place_path[i] = found[i];
		m_imp_place[i]->Show(m_imp_place_on[i]);
		if (!m_imp_place_on[i])
			continue;
		const float w = text_width(font18(), c_place_caption[i]) + 22.f;
		x -= w;
		m_imp_place[i]->SetWndPos(c_x0 + x, c_y0 + 33.f);
		m_imp_place[i]->SetWidth(w);
		x -= 4.f;
	}
}

void CBrowserDlg::ImportOpen()
{
	if (m_opening)
	{
		SetStatus("A demo is being opened; Esc stops it.", true);
		return;
	}
	EndNameEdit();
	m_question = eNothing;
	// What the Saved tab was doing must not write into the view (Poll waits while it is shown).
	m_facts.Stop();
	m_check.Stop();
	m_shown_percent = -1;
	m_btn[eCheck]->SetText("Check");
	m_imp_on = true;
	m_imp_op = 0;
	m_imp_leave = m_imp_asked = m_imp_have = false;
	m_imp_mask = ~0u;
	m_imp_shown_progress = -1;
	m_imp_shown[0] = 0;
	m_imp_rows.clear();
	m_changed_time = Device.dwTimeContinual;

	m_caption->SetText("IMPORT");
	m_list->Show(false);
	m_list->Enable(false);
	for (int i = 0; i < 2; ++i)
		m_tab[i]->Show(false);
	m_counts->Show(false);
	for (int i = 0; i < eButtons; ++i)
		m_btn[i]->Show(false);
	ImportEmptyList();
	m_imp_list->Show(true);
	m_imp_list->Enable(true);
	for (int i = 0; i < 3; ++i)
		m_imp_btn[i]->Show(true);
	m_edit_label->SetText("From");
	m_edit_label->Show(true);
	m_edit_frame->Show(true);
	m_edit->SetWide(true);
	m_edit->SetText("");
	m_edit->Show(true);
	m_edit->Enable(true);
	FocusEdit();
	ImportPlaces();
	ImportInfo();
	ImportButtons();
	SetStatus("Click a place, or type or paste (Ctrl+V) a folder, then press Enter. Esc goes back.");
}

// Back: the saved demos again. select: the demo that the Saved tab selects first.
void CBrowserDlg::ImportLeave(LPCSTR select)
{
	ImportHide();
	ShowReport(false);
	ShowTab(false);
	if (select && select[0])
		SelectName(select);
}

// ---------------------------------------------------------------------------------------------
// The source and the list

// The field shows the source; the source itself stays a wide path (a text in the field is ANSI).
void CBrowserDlg::ImportShowSource(const SImpSource& source)
{
	char full[c_path];
	string256 fitted;
	narrow(source.folder, full, sizeof(full));
	fit_tail(font18(), full, m_edit->GetWidth() - 12.f, fitted);
	m_imp_source = source;
	m_imp_have = true;
	strcpy_s(m_imp_shown, fitted);
	m_edit->SetText(m_imp_shown);
}

// A refused source leaves no list: the rows, the right side and the selection go, so that Import and Import all cannot act on
// a folder that the field no longer names.
void CBrowserDlg::ImportClear()
{
	m_imp_facts.Stop();
	m_imp_rows.clear();
	ImportEmptyList();
	m_imp_list->SetSelectedItem(-1);
	ImportInfo();
	ImportButtons();
}

void CBrowserDlg::ImportEmptyList()
{
	EmptyList(m_imp_list);
	m_imp_cells.clear();							// the cells went with their items
}

void CBrowserDlg::ImportStart(const SImpSource& source)
{
	ImportShowSource(source);
	string256 why;
	if (!ImportList(source, eImportByView, why))
	{
		ImportClear();
		SetStatus(why, true);
		return;
	}
	m_imp_op = 1;
	m_imp_serial = ImportSerial();
	m_imp_list_id = ImportListId();
	m_imp_leave = m_imp_asked = false;
	ImportClear();
	char folder[c_path];
	string1024 text;
	narrow(source.folder, folder, sizeof(folder));
	_snprintf_s(text, _TRUNCATE, "Reading %s ...", folder);
	SetStatus(text);
}

// A path or a text as the source (Ctrl+V, a place, the field). path: a path that was cleaned already.
void CBrowserDlg::ImportFromText(const wchar_t* text, bool path)
{
	SImpSource source;
	const int parsed = path ? ImpResolve(text, source) : ImpParseSource(text, source);
	char shown[c_path];
	string1024 say;
	narrow(text, shown, sizeof(shown));
	switch (parsed)
	{
	case eImpSourceOk:
		ImportStart(source);
		return;
	case eImpSourceEmpty:
		ImportClear();
		SetStatus("There is no path to list: type or paste a folder, or click a place.", true);
		return;
	case eImpSourceTooLong:
		_snprintf_s(say, _TRUNCATE, "The path is too long (at most %d characters).", int(kImpPath) - 2);
		break;
	case eImpSourceNotDemo:
		_snprintf_s(say, _TRUNCATE, "%.700s is not a demo (*.srdm).", shown);
		break;
	default:
		_snprintf_s(say, _TRUNCATE, "%.700s does not exist.", shown);
		break;
	}
	ImportClear();
	SetStatus(say, true);
}

// Enter: the field is listed. The text that the field was given stands for the exact wide path.
void CBrowserDlg::ImportEnter()
{
	if (m_imp_op || ImportBusy())
	{
		SetStatus(m_imp_op == 2 ? "A copy is running; Esc twice stops it." : "A listing or an import runs; wait for it.", true);
		return;
	}
	const char* typed = m_edit->GetText();
	if (m_imp_have && !strcmp(typed, m_imp_shown))
	{
		ImportStart(m_imp_source);
		return;
	}
	wchar_t wide[kImpPath + 8];
	if (!MultiByteToWideChar(CP_ACP, 0, typed, -1, wide, kImpPath + 8))
		wide[0] = 0;
	ImportFromText(wide, false);
}

// Ctrl+V: files that were copied in Explorer (their folder is listed, the first of them selected), else a text.
void CBrowserDlg::ImportPaste()
{
	if (m_imp_op || ImportBusy())
	{
		SetStatus("A listing or an import runs; wait for it.", true);
		return;
	}
	if (!OpenClipboard(NULL))
	{
		SetStatus("The clipboard cannot be read now.", true);
		return;
	}
	wchar_t text[kImpPath + 64];
	text[0] = 0;
	bool got = false, path = false, too_long = false;
	if (IsClipboardFormatAvailable(CF_HDROP))
	{
		const HDROP drop = (HDROP)GetClipboardData(CF_HDROP);
		if (drop && DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0))
		{
			too_long = DragQueryFileW(drop, 0, NULL, 0) >= UINT(kImpPath);
			got = path = true;
			if (!too_long)
				DragQueryFileW(drop, 0, text, kImpPath);
		}
	}
	// Files that hold none (a drop of something else) fall back to the text that the clipboard may hold as well.
	if (!got && IsClipboardFormatAvailable(CF_UNICODETEXT))
	{
		const HANDLE h = GetClipboardData(CF_UNICODETEXT);
		const wchar_t* p = h ? (const wchar_t*)GlobalLock(h) : NULL;
		if (p)
		{
			wcsncpy_s(text, p, _TRUNCATE);							// the parser takes the first line
			GlobalUnlock(h);
			got = true;
		}
	}
	if (!got && IsClipboardFormatAvailable(CF_TEXT))
	{
		const HANDLE h = GetClipboardData(CF_TEXT);
		const char* p = h ? (const char*)GlobalLock(h) : NULL;
		if (p)
		{
			const int n = _min(int(strlen(p)), int(sizeof(text) / sizeof(text[0])) - 1);
			const int done = n ? MultiByteToWideChar(CP_ACP, 0, p, n, text, int(sizeof(text) / sizeof(text[0])) - 1) : 0;
			text[done] = 0;
			GlobalUnlock(h);
			got = true;
		}
	}
	CloseClipboard();
	if (too_long)
	{
		string1024 say;
		_snprintf_s(say, _TRUNCATE, "The path is too long (at most %d characters).", int(kImpPath) - 2);
		SetStatus(say, true);
		return;
	}
	if (!got)
	{
		SetStatus("The clipboard holds no files and no text: copy a folder or a demo in Explorer, or a path as text.", true);
		return;
	}
	ImportFromText(text, path);
}

// What Ctrl+V does with a text; the harness never writes the clipboard.
void CBrowserDlg::ImportPasteText(LPCSTR text)
{
	wchar_t wide[kImpPath + 8];
	if (!m_imp_on)
		Msg("! %s no import view is shown", c_log);
	else if (m_imp_op || ImportBusy())
		SetStatus("A listing or an import runs; wait for it.", true);
	else if (MultiByteToWideChar(CP_ACP, 0, text, -1, wide, kImpPath + 8))
		ImportFromText(wide, false);
}

// ---------------------------------------------------------------------------------------------
// The list

void CBrowserDlg::ImportFill()
{
	ImportEmptyList();
	int pick = -1;
	for (int i = 0; i < int(m_imp_rows.size()) && pick < 0; ++i)
		if (m_imp_rows[i].selected)
			pick = i;
	for (int i = 0; i < int(m_imp_rows.size()) && pick < 0; ++i)
		if (m_imp_rows[i].state == eRowNew)
			pick = i;
	if (pick < 0 && !m_imp_rows.empty())
		pick = 0;
	for (u32 i = 0; i < m_imp_rows.size(); ++i)
	{
		const SImportRow& r = m_imp_rows[i];
		SImpCells cells;
		imp_cells(r, cells);
		CUIListItemEx* item = xr_new<CUIListItemEx>();
		item->SetAutoDelete(true);
		m_imp_list->AddItem<CUIListItemEx>(item);
		for (int c = 0; c < c_imp_cols; ++c)
		{
			CUIStatic* s = xr_new<CUIStatic>();
			s->SetAutoDelete(true);
			s->Init(c_imp_x[c], 0, c_imp_w[c], c_row_h);
			s->SetFont(font16());
			s->SetTextColor(imp_colour(r));
			string256 fitted;
			fit_text(s->GetFont(), cells.text[c], c_imp_w[c] - 4.f, fitted);
			s->SetText(fitted);
			item->AttachChild(s);
			m_imp_cells.push_back(s);
		}
	}
	ImportSelect(pick);
}

// The cells of one row again, in place: the time line of the row was read.
void CBrowserDlg::ImportRowCells(int row)
{
	if (row < 0 || row >= int(m_imp_rows.size()) || (row + 1) * c_imp_cols > int(m_imp_cells.size()))
		return;
	SImpCells cells;
	imp_cells(m_imp_rows[row], cells);
	for (int c = 0; c < c_imp_cols; ++c)
	{
		string256 fitted;
		CUIStatic* const s = m_imp_cells[row * c_imp_cols + c];
		fit_text(s->GetFont(), cells.text[c], c_imp_w[c] - 4.f, fitted);
		s->SetText(fitted);
	}
}

void CBrowserDlg::ImportSelect(int row, bool scroll)
{
	for (int i = 0; i < m_imp_list->GetItemsCount(); ++i)
		m_imp_list->GetItem(i)->SendMessage(m_imp_list, s16(i == row ? LIST_ITEM_SELECT : LIST_ITEM_UNSELECT), NULL);
	m_imp_list->SetSelectedItem(row);
	if (scroll && row >= 0 && !m_imp_list->GetItem(row)->IsShown())
		m_imp_list->ScrollToPos(row);
	ImportSelectionChanged();
}

bool CBrowserDlg::ImportSelectName(LPCSTR name)
{
	string_path stem;
	strncpy_s(stem, name, _TRUNCATE);
	const size_t n = strlen(stem);
	if (n > 5 && !_stricmp(stem + n - 5, ".srdm"))
		stem[n - 5] = 0;
	for (u32 i = 0; i < m_imp_rows.size(); ++i)
		if (!_stricmp(m_imp_rows[i].name, stem))
		{
			ImportSelect(int(i));
			return true;
		}
	return false;
}

const SImportRow* CBrowserDlg::ImportSelected() const
{
	const int row = m_imp_list->GetSelectedItem();
	return row >= 0 && row < int(m_imp_rows.size()) ? &m_imp_rows[row] : NULL;
}

// The time line of a row is read on a worker, as the Saved list reads it for the selected demo (CFactsWorker, FactsRead), so that
// the levels, the length and the run of a demo are the same numbers in both. The selected row first, then the others one
// after the other; a row that was read stays read.
void CBrowserDlg::ImportSelectionChanged()
{
	ImportInfo();
	ImportButtons();
	const SImportRow* r = ImportSelected();
	if (r && imp_readable(*r) && !r->facts.indexed && m_imp_op != 2 && (!m_imp_facts.Running() || _wcsicmp(m_imp_facts.Path().s, r->path)))
	{
		SPath path;
		wcscpy_s(path.s, r->path);
		m_imp_facts.Start(path);
	}
}

void CBrowserDlg::ImportFacts()
{
	if (m_imp_facts.Finished())
	{
		for (u32 i = 0; i < m_imp_rows.size(); ++i)
			if (!_wcsicmp(m_imp_rows[i].path, m_imp_facts.Path().s))
			{
				m_imp_rows[i].facts = m_imp_facts.m_facts;
				ImportRowCells(int(i));
				if (int(i) == m_imp_list->GetSelectedItem())
					ImportInfo();
			}
	}
	// A copy waits for the disk: the next row is read when it has ended.
	if (m_imp_facts.Running() || m_imp_op)
		return;
	int next = m_imp_list->GetSelectedItem();
	if (next < 0 || next >= int(m_imp_rows.size()) || !imp_readable(m_imp_rows[next]) || m_imp_rows[next].facts.indexed)
	{
		next = -1;
		for (int i = 0; i < int(m_imp_rows.size()) && next < 0; ++i)
			if (imp_readable(m_imp_rows[i]) && !m_imp_rows[i].facts.indexed)
				next = i;
	}
	if (next >= 0)
	{
		SPath path;
		wcscpy_s(path.s, m_imp_rows[next].path);
		m_imp_facts.Start(path);
	}
}

// The right side: the facts of the selected row, those of the Saved list for a demo (InfoFacts).
void CBrowserDlg::ImportInfo()
{
	m_info_used = 0;
	m_counts->Show(false);
	const SImportRow* r = ImportSelected();
	if (r)
	{
		string1024 text;
		_snprintf_s(text, _TRUNCATE, "%s.srdm", r->name);
		InfoLine(text, text_colour());
		switch (r->state)
		{
		case eRowNew:
			if (r->base[0])
				_snprintf_s(text, _TRUNCATE, "new: Import copies it as %s", r->base);
			else if (r->facts.indexed)
			{
				// Nothing is left of its file name: the copy is named after its date, level and run (ImpCopyDemo).
				SImpTake take;
				FactsTake(r->facts, take);
				const wchar_t* file = wcsrchr(r->path, L'\\');
				char base[kImpBase];
				ImpBaseName(FactsReduceName, file ? file + 1 : r->path, take, base);
				_snprintf_s(text, _TRUNCATE, "new: Import copies it as %s", base);
			}
			else
				strcpy_s(text, "new: Import copies it under a name of its date, level and run");
			InfoLine(text, text_colour());
			break;
		case eRowHere:
			InfoLine("here already: a demo of this take and this size is in your demos; projects that are missing still come", grey_colour());
			break;
		case eRowNotDemo:
			InfoLine("not a demo: the file is no recording of this mod, or it is damaged", warn_colour());
			break;
		case eRowBeingWritten:
			InfoLine("being written by another program: try again when its recording has ended", warn_colour());
			break;
		case eRowImported:
			_snprintf_s(text, _TRUNCATE, "imported as %s%s", r->imported_as, r->done && r->projects ? ", with its projects" : "");
			InfoLine(text, text_colour());
			break;
		default:
			if (r->error == ERROR_FILENAME_EXCED_RANGE)
				InfoLine("failed: the path is too long for this game", warn_colour());
			else if (r->error)
			{
				_snprintf_s(text, _TRUNCATE, "failed: Windows error %u", r->error);
				InfoLine(text, warn_colour());
			}
			else
				InfoLine("failed: not enough free space on the disk of the demos folder", warn_colour());
			break;
		}
		if (imp_readable(*r))
		{
			if (r->facts.open == SRM_OPEN_VERSION)
				InfoLine("recorded by a newer version of the mod; it can be imported, not opened", warn_colour());
			// The lines of the Saved list: levels, length and run (from the time line, so the same numbers), recorded, build.
			InfoFacts(r->facts, false, r->date, r->size, 0);
			InfoLine(feature_status_line(r->facts), SRMDemoToolFeatures(r->facts.info.features) ? warn_colour() : text_colour());
		}
	}
	for (int i = m_info_used; i < c_info_lines; ++i)
		m_info[i]->SetText("");
}

// Import: the selected row, if it is new or here already (its projects). Import all: when something is listed that is.
void CBrowserDlg::ImportButtons()
{
	u32 mask = 0;
	if (!ImportBusy() && !m_imp_op)
	{
		const SImportRow* r = ImportSelected();
		if (r && (r->state == eRowNew || r->state == eRowHere))
			mask |= 1;
		for (u32 i = 0; i < m_imp_rows.size(); ++i)
			if (m_imp_rows[i].state == eRowNew || m_imp_rows[i].state == eRowHere)
				mask |= 2;
	}
	if (mask == m_imp_mask)
		return;
	m_imp_mask = mask;
	m_imp_btn[0]->Enable((mask & 1) != 0);
	m_imp_btn[1]->Enable((mask & 2) != 0);
}

// ---------------------------------------------------------------------------------------------
// Doing and ending

void CBrowserDlg::ImportDo(bool all)
{
	if (m_imp_op)
		return;
	if (ImportBusy())
	{
		SetStatus("An import or a listing runs; wait for it.", true);
		return;
	}
	if (m_imp_rows.empty())
	{
		SetStatus("Nothing is listed: click a place, or type a folder and press Enter.", true);
		return;
	}
	int row = -1;
	if (!all)
	{
		const SImportRow* r = ImportSelected();
		if (!r)
		{
			SetStatus("Select a demo in the list first.", true);
			return;
		}
		row = m_imp_list->GetSelectedItem();
		if (r->state != eRowNew && r->state != eRowHere)
		{
			SetStatus(r->state == eRowNotDemo ? "This file is not a demo; nothing is copied." : r->state == eRowBeingWritten ?
				"This file is being written by another program." : r->state == eRowImported ? "This demo was imported already." :
				"This file could not be copied.", true);
			return;
		}
	}
	else
	{
		bool any = false;
		for (u32 i = 0; i < m_imp_rows.size(); ++i)
			any = any || m_imp_rows[i].state == eRowNew || m_imp_rows[i].state == eRowHere;
		if (!any)
		{
			SetStatus("There is no new demo in the list.", true);
			return;
		}
	}
	string256 why;
	if (!ImportRows(row, m_imp_list_id, eImportByView, why))
	{
		SetStatus(why, true);
		return;
	}
	m_imp_op = 2;
	m_imp_serial = ImportSerial();
	m_imp_leave = m_imp_asked = false;
	m_imp_shown_progress = -1;
	SetStatus("Importing ... Esc twice stops it.");
	ImportButtons();
}

// The list or the import of this view has ended (the job counted it).
void CBrowserDlg::ImportFinished()
{
	const int op = m_imp_op;
	m_imp_op = 0;
	m_imp_asked = false;
	m_imp_shown_progress = -1;
	int count = 0;
	const SImportRow* rows = ImportListId() == m_imp_list_id ? ImportRowList(count) : NULL;
	if (rows && count)
	{
		// The time lines that were read stay read: the job holds the rows as the list made them.
		xr_vector<SImportRow> read;
		read.swap(m_imp_rows);
		m_imp_rows.assign(rows, rows + count);
		for (u32 i = 0; i < m_imp_rows.size(); ++i)
			for (u32 k = 0; k < read.size() && !m_imp_rows[i].facts.indexed; ++k)
				if (read[k].facts.indexed && !_wcsicmp(read[k].path, m_imp_rows[i].path))
					m_imp_rows[i].facts = read[k].facts;
	}
	else if (op == 1)
		m_imp_rows.clear();
	string1024 summary;
	strncpy_s(summary, ImportSummary(), _TRUNCATE);
	if (op == 1)
	{
		ImportFill();
		SetStatus(summary, ImportListResult() == -1);
		return;
	}
	// The first demo that came: the Saved tab selects it. Nothing came (all were here already, or Esc stopped it at the
	// first file): the view stays, with the states of its rows.
	char first[kImpBase];
	first[0] = 0;
	bool failed = false;
	for (u32 i = 0; i < m_imp_rows.size(); ++i)
	{
		failed = failed || m_imp_rows[i].state == eRowFailed;
		if (!first[0] && m_imp_rows[i].state == eRowImported && m_imp_rows[i].done)
			strcpy_s(first, m_imp_rows[i].imported_as);
	}
	// Only a failure is drawn as a warning: demos that were here already, or projects alone, are news.
	if (first[0] || m_imp_leave)
	{
		ImportLeave(first);
		SetStatus(summary, failed);
		return;
	}
	ImportFill();
	SetStatus(summary, failed);
}

// Esc and Back. A copy asks first; a second Esc within three seconds stops it, as the render job does.
void CBrowserDlg::ImportEsc()
{
	const u32 now = Device.dwTimeContinual;
	if (m_imp_op == 2)
	{
		if (m_imp_asked && now - m_imp_asked_time <= c_imp_second_ms)
		{
			ImportCancel();
			m_imp_leave = true;
			m_imp_asked = false;
			SetStatus("Stopping the import ...");
		}
		else
		{
			m_imp_asked = true;
			m_imp_asked_time = now;
			SetStatus("A copy is running. Esc again within 3 seconds stops it; the file that is being copied is removed.", true);
		}
		return;
	}
	if (m_imp_op == 1)
		ImportViewGone();
	m_imp_op = 0;
	ImportLeave(NULL);
}

void CBrowserDlg::ImportPoll()
{
	const u32 now = Device.dwTimeContinual;
	if (m_imp_op && ImportSerial() != m_imp_serial)
		ImportFinished();
	else if (m_imp_op == 2)
	{
		if (m_imp_asked && now - m_imp_asked_time > c_imp_second_ms)
		{
			m_imp_asked = false;
			m_imp_shown_progress = -1;
		}
		SImportProgress p;
		ImportProgress(p);
		// The question of a first Esc and the stop stay on the status line until they are answered or old.
		const long key = long(p.file) * 100000 + long(p.done * 10 >> 20);
		if (!m_imp_asked && !m_imp_leave && p.importing && key != m_imp_shown_progress)
		{
			m_imp_shown_progress = key;
			string1024 text;
			const u64 done = p.done * 10 >> 20, total = p.total * 10 >> 20;
			if (p.files && p.row >= 0 && p.row < int(m_imp_rows.size()))
				_snprintf_s(text, _TRUNCATE, "Importing file %d of %d: %s, %u.%u of %u.%u MB. Esc twice stops it.", p.file, p.files,
					m_imp_rows[p.row].name, u32(done / 10), u32(done % 10), u32(total / 10), u32(total % 10));
			else
				strcpy_s(text, "Importing ... Esc twice stops it.");
			SetStatus(text);
		}
	}
	if (m_imp_on)									// the view may have been left by the end of an import
		ImportFacts();
	ImportButtons();
}

// ---------------------------------------------------------------------------------------------
// Keys and buttons

void CBrowserDlg::ImportClick(CUIWindow* control)
{
	for (int i = 0; i < c_places; ++i)
		if (control == m_imp_place[i])
		{
			if (m_imp_op || ImportBusy())
				SetStatus("A listing or an import runs; wait for it.", true);
			else
				ImportFromText(m_imp_place_path[i].s, true);
			return;
		}
	if (control == m_imp_btn[0])
		ImportDo(false);
	else if (control == m_imp_btn[1])
		ImportDo(true);
	else if (control == m_imp_btn[2])
		ImportEsc();
}

// Every key is taken. Esc is Back, Enter lists the field, Ctrl+V pastes before the field sees the key, Up and Down move
// in the list; the other keys are the field's.
bool CBrowserDlg::ImportKey(int dik)
{
	if (dik == DIK_ESCAPE)
	{
		ImportEsc();
		return true;
	}
	if (m_imp_op == 2)
		return true;
	if ((dik == DIK_V) && (pInput->iGetAsyncKeyState(DIK_LCONTROL) || pInput->iGetAsyncKeyState(DIK_RCONTROL)))
	{
		ImportPaste();
		return true;
	}
	if (dik == DIK_RETURN || dik == DIK_NUMPADENTER)
	{
		ImportEnter();
		return true;
	}
	if ((dik == DIK_UP || dik == DIK_DOWN) && !m_imp_rows.empty())
	{
		const int count = int(m_imp_rows.size());
		ImportSelect((m_imp_list->GetSelectedItem() + (dik == DIK_UP ? count - 1 : 1)) % count);
		return true;
	}
	if (!m_edit->Focused())
		FocusEdit();
	CUIDialogWnd::OnKeyboard(dik, WINDOW_KEY_PRESSED);
	return true;
}

// ---------------------------------------------------------------------------------------------
// The harness

void CBrowserDlg::ImportDump()
{
	Msg("%s browser page=import level_loaded=%d op=%d busy=%d rows=%d covers_timer=%d owner=%s", c_log, g_pGameLevel ? 1 : 0, m_imp_op,
		ImportBusy() ? 1 : 0, int(m_imp_rows.size()), (g_srm_overlays_covered & SRM_COVER_BROWSER) ? 1 : 0,
		SRMDemoExclusiveOwner() ? SRMDemoExclusiveOwner() : "free");
	Msg("%s from %s", c_log, m_edit->GetText());
	string1024 places = "";
	for (int i = 0; i < c_places; ++i)
		if (m_imp_place[i]->IsShown())
			_snprintf_s(places + strlen(places), sizeof(places) - strlen(places), _TRUNCATE, "%s%s", places[0] ? " | " : "", c_place_caption[i]);
	Msg("%s places %s", c_log, places);
	for (u32 i = 0; i < m_imp_rows.size(); ++i)
	{
		SImpCells cells;
		imp_cells(m_imp_rows[i], cells);
		int cut = 0;
		for (int c = 0; c < c_imp_cols; ++c)
		{
			string256 fitted;
			fit_text(font16(), cells.text[c], c_imp_w[c] - 4.f, fitted);
			cut += strcmp(fitted, cells.text[c]) ? 1 : 0;
		}
		Msg("%s imp %s | %s | %s | %s | %s | %s | projects=%d selected=%d shown=%d cut=%d", c_log, cells.text[0], cells.text[1], cells.text[2],
			cells.text[3], cells.text[4], cells.text[5], m_imp_rows[i].projects, int(i) == m_imp_list->GetSelectedItem() ? 1 : 0,
			m_imp_list->GetItem(i)->IsShown() ? 1 : 0, cut);
	}
	for (int i = 0; i < m_info_used; ++i)
	{
		LPCSTR text = m_info[i]->GetText();
		Msg("%s info %s", c_log, text ? text : "");
		if (text && text_width(font16(), text) > m_info[0]->GetWidth())
			Msg("! %s info line too wide: %s", c_log, text);
	}
	Msg("%s status %s", c_log, m_status_text);
	for (int i = 0; i < 3; ++i)
		if (m_imp_btn[i]->IsShown())
			Msg("%s button %s caption=%s enabled=%d", c_log, *m_imp_btn[i]->WindowName(), m_imp_btn[i]->GetText(), m_imp_btn[i]->IsEnabled() ? 1 : 0);
}

}	// namespace browser_detail

}}
