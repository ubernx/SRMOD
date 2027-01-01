#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995).
#pragma warning(disable: 4995)
#define TASED_BROWSER_DIALOG
#include "TasEdBrowser.h"
#include "TasEdSaves.h"
#include "TasEdArrivals.h"
#include "../ui/UIStatic.h"
#include "../ui/UIButton.h"
#include "../ui/UI3tButton.h"
#include "../ui/UIEditBox.h"
#include "../ui/UIFrameWindow.h"
#include "../Level.h"

// The new-project wizard of the browser (spec 10.3, 10.4, P5 to P7, P9), one page in the browser's
// frame: the type, the level (levels present on disk), the start kind with its fields, the base game,
// the name. The defaults come from the running game and the last choices. Create checks the name
// first (a-z, 0-9, _; 1 to 40 characters; no existing key), then hands every answer to JobStart,
// which checks the rest before it writes anything.

namespace tased {

namespace {
	const char* const	c_log_prefix	= "[tas_editor]";
	const float			c_x0			= 251.5f;
	const float			c_y0			= 165.f;
	const float			c_row_y0		= 44.f;
	const float			c_row_step		= 36.f;

	u32 text_colour()	{ return color_argb(255, 216, 186, 140); }

	// The last choices, kept for the process.
	struct SWizard {
		bool		init;
		int			type;          // tasg::EScriptType
		int			reload;        // tasg::EScriptReload of a level script
		string64	level;
		int			start;         // EStartKind
		u32			arrival;       // the index in ArrivalList: several changers share a name
		string128	save;          // the existing save of eStartExistingSave
		string128	base;          // "" the running game, "*new" a new game, else a save
		string64	coords;        // "x,y,z,yaw"
	};
	SWizard						w;
	xr_vector<SLevelInfo>		s_levels;
	xr_vector<SArrival>			s_arrivals;

	const char* const c_kind_words[5] = { "arrival point", "existing save", "coordinates", "current position", "new game" };
	const char* const c_kind_names[5] = { "arrival", "save", "coords", "current", "newgame" };

	bool level_script()			{ return w.type == tasg::eScriptLevel; }

	// The running level by its name (l05_bar), as the wizard's level list and the job take it (P23: its
	// key, l05bar, is what scripts compare, not what the user reads).
	LPCSTR running_level()
	{
		static string64			name;
		name[0]					= 0;
		if (g_pGameLevel)
			strcpy_s			(name, sizeof(name), *Level().name());
		return name;
	}

	// The user's running game: a loaded level, but not the one a session left under the browser (W5).
	bool running_game()			{ return g_pGameLevel && !BrowserHoldsSessionLevel(); }

	bool kind_allowed(int kind)
	{
		// The reload types (plan 2026-11-27-tas-level-reload-types, 3): level_hardreload from an arrival point, level_reload also from a new game.
		if (level_script() && w.reload == tasg::eReloadHard)
			return kind == eStartArrival;
		if (level_script() && w.reload == tasg::eReloadSoft)
			return kind == eStartArrival || (kind == eStartNewGame && tasg::NormalizeLevelKey(w.level) == tasg::NormalizeLevelKey(JobNewGameLevel()));
		if (kind == eStartCurrentPosition)
			return running_game() && (!level_script() || tasg::NormalizeLevelKey(running_level()) == tasg::NormalizeLevelKey(w.level));
		if (!level_script())
			return kind == eStartExistingSave;
		// A new game starts on one level only (P21, manual 11.2).
		if (kind == eStartNewGame)
			return tasg::NormalizeLevelKey(w.level) == tasg::NormalizeLevelKey(JobNewGameLevel());
		return true;
	}

	// A start the type does not offer gives way to one it offers.
	void fix_start()
	{
		if (!kind_allowed(w.start))
			w.start = w.reload != tasg::eReloadNone ? eStartArrival : eStartExistingSave;
	}

	void read_levels()
	{
		s_levels.clear			();
		xr_vector<SLevelInfo>	all;
		LevelList				(all);
		for (u32 i = 0; i < all.size(); ++i)
			if (all[i].present_on_disk)
				s_levels.push_back(all[i]);
	}

	void read_arrivals()
	{
		s_arrivals.clear		();
		if (w.level[0])
			ArrivalList			(w.level, s_arrivals);
		if (w.arrival >= s_arrivals.size())
			w.arrival			= 0;
	}

	void base_words(string128& out)
	{
		if (!w.base[0])
			strcpy_s			(out, sizeof(out), running_game() && w.start != eStartCoordinates ? "the running game" : "choose a save");
		else if (!xr_strcmp(w.base, "*new"))
			strcpy_s			(out, sizeof(out), "a new game");
		else
			strcpy_s			(out, sizeof(out), w.base);
	}

	// Keeps only a-z, 0-9 and _ (P9); A-Z are typed as a-z (CapsLock or Shift). "dropped" counts the
	// characters left out.
	bool filter_name(LPCSTR text, string128& out, u32& dropped)
	{
		u32 n					= 0;
		dropped					= 0;
		for (LPCSTR c = text; *c && n + 1 < sizeof(out); ++c)
		{
			if ((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')
				out[n++]		= *c;
			else if (*c >= 'A' && *c <= 'Z')
				out[n++]		= char(*c - 'A' + 'a');
			else
				++dropped;
		}
		out[n]					= 0;
		return xr_strcmp(out, text) != 0;
	}
}

void CBrowserDlg::WizardBuild()
{
	static const char* const labels[eWizRows] = { "Type", "Level", "Start", "", "Base game" };
	for (int i = 0; i < eWizRows; ++i)
	{
		const float y			= c_row_y0 + c_row_step * i;
		m_wiz_label[i]			= MakeStatic(46, y, 150, 26, UI()->Font()->pFontLetterica18Russian, "wizard_label");
		m_wiz_label[i]->SetText	(labels[i]);
		m_wiz_value[i]			= xr_new<CUIButton>();
		m_wiz_value[i]->SetAutoDelete(true);
		m_wiz_value[i]->Init	(c_x0 + 170, c_y0 + y, 315, 26);
		m_wiz_value[i]->SetFont	(UI()->Font()->pFontLetterica18Russian);
		m_wiz_value[i]->SetTextColor(text_colour());
		m_wiz_value[i]->SetTextAlignment(CGameFont::alLeft);
		m_wiz_value[i]->SetWindowName("wizard_value");
		m_wiz_value[i]->SetMessageTarget(this);
		AttachChild				(m_wiz_value[i]);
	}
	const float coords_y		= c_row_y0 + c_row_step * eWizRows;
	m_wiz_coords_label			= MakeStatic(46, coords_y, 150, 26, UI()->Font()->pFontLetterica18Russian, "wizard_label");
	m_wiz_coords_label->SetText	("Position x,y,z,yaw");
	m_wiz_coords_frame			= xr_new<CUIFrameWindow>();
	m_wiz_coords_frame->SetAutoDelete(true);
	m_wiz_coords_frame->Init	("ui_frame_01", c_x0 + 170, c_y0 + coords_y - 3, 315, 32);
	AttachChild					(m_wiz_coords_frame);
	m_wiz_coords				= MakeEdit(178, coords_y + 2, 300, "coords");
	const float name_y			= coords_y + c_row_step + 8;
	m_wiz_name_label			= MakeStatic(46, name_y, 150, 26, UI()->Font()->pFontLetterica18Russian, "wizard_label");
	m_wiz_name_label->SetText	("Name");
	m_wiz_name_frame			= xr_new<CUIFrameWindow>();
	m_wiz_name_frame->SetAutoDelete(true);
	m_wiz_name_frame->Init		("ui_frame_01", c_x0 + 170, c_y0 + name_y - 3, 315, 32);
	AttachChild					(m_wiz_name_frame);
	m_wiz_name					= MakeEdit(178, name_y + 2, 300, "name");
	m_wiz_name->SetMaxCharCount	(40);
}

void CBrowserDlg::WizardDefaults()
{
	read_levels					();
	if (!w.init)
	{
		w.init					= true;
		w.type					= tasg::eScriptLevel;
		w.reload				= tasg::eReloadNone;
		w.start					= eStartExistingSave;
		w.arrival				= 0;
		w.save[0] = w.base[0] = w.coords[0] = 0;
		strcpy_s				(w.level, sizeof(w.level), s_levels.empty() ? "" : s_levels[0].name);
	}
	// The running game's level comes first.
	if (running_game())
		strcpy_s				(w.level, sizeof(w.level), running_level());
	fix_start					();
	read_arrivals				();
	m_wiz_name->SetText			("");
	m_wiz_coords->SetText		(w.coords);
}

void CBrowserDlg::WizardLevel(string64& out)
{
	strcpy_s					(out, sizeof(out), level_script() ? w.level : "");
}

bool CBrowserDlg::WizardArrival()
{
	return level_script() && w.start == eStartArrival;
}

// W0 (plan 2026-12-03-tas-loot-live-vs-true, 2): the job refuses a base game on the target level for these two types only.
bool CBrowserDlg::WizardRefusesSameLevelBase(string64& out_level)
{
	out_level[0]				= 0;
	if (!level_script() || w.start != eStartArrival || w.reload == tasg::eReloadNone)
		return false;
	strcpy_s					(out_level, sizeof(out_level), w.level);
	return true;
}

bool CBrowserDlg::WizardOwns(CUIWindow* control) const
{
	for (int i = 0; i < eWizRows; ++i)
		if (control == m_wiz_value[i])
			return true;
	return false;
}

// Shows the wizard's widgets on its page and fills the values; hides them on the other pages.
void CBrowserDlg::WizardShow()
{
	const bool on				= m_page == ePageNew;
	const bool coords			= on && w.start == eStartCoordinates;
	for (int i = 0; i < eWizRows; ++i)
	{
		m_wiz_label[i]->Show	(on);
		m_wiz_value[i]->Show	(on);
	}
	m_wiz_coords_label->Show	(coords);
	m_wiz_coords_frame->Show	(coords);
	m_wiz_coords->Show			(coords);
	// Without the position row the name takes its place, so that no empty band stands above the field.
	const float name_y			= c_row_y0 + c_row_step * eWizRows + (coords ? c_row_step + 8 : 0.f);
	m_wiz_name_label->SetWndPos	(c_x0 + 46, c_y0 + name_y);
	m_wiz_name_frame->SetWndPos	(c_x0 + 170, c_y0 + name_y - 3);
	m_wiz_name->SetWndPos		(c_x0 + 178, c_y0 + name_y + 2);
	m_wiz_name_label->Show		(on);
	m_wiz_name_frame->Show		(on);
	m_wiz_name->Show			(on);
	if (!on)
	{
		m_wiz_name->CaptureFocus(false);
		m_wiz_coords->CaptureFocus(false);
		return;
	}
	m_wiz_value[0]->SetText		(w.type == tasg::eScriptLevel ? (w.reload == tasg::eReloadHard ? "level_hardreload script" : w.reload == tasg::eReloadSoft ? "level_reload script" : "level script") : w.type == tasg::eScriptDefault ? "default script" : "extended script");
	m_wiz_value[1]->SetText		(w.level[0] ? w.level : "no level on disk");
	m_wiz_label[1]->Show		(level_script());
	m_wiz_value[1]->Show		(level_script());
	m_wiz_value[2]->SetText		(c_kind_words[w.start]);
	string128					base;
	base_words					(base);
	m_wiz_label[3]->Show		(false);
	m_wiz_value[3]->Show		(false);
	m_wiz_label[4]->Show		(false);
	m_wiz_value[4]->Show		(false);
	if (w.start == eStartArrival)
	{
		m_wiz_label[3]->SetText	("Arrival");
		if (s_arrivals.empty())
			m_wiz_value[3]->SetText("none into this level");
		else
		{
			const SArrival& a	= s_arrivals[w.arrival];
			string256			text;
			_snprintf_s			(text, sizeof(text), _TRUNCATE, "from %s (%s) at %.0f, %.0f", a.from_level, a.changer_name, a.position.x, a.position.z);
			m_wiz_value[3]->SetText(text);
		}
		m_wiz_value[4]->SetText	(base);
		m_wiz_label[3]->Show	(true);
		m_wiz_value[3]->Show	(true);
		m_wiz_label[4]->Show	(true);
		m_wiz_value[4]->Show	(true);
	}
	else if (w.start == eStartExistingSave)
	{
		m_wiz_label[3]->SetText	("Save");
		m_wiz_value[3]->SetText	(w.save[0] ? w.save : "choose a save");
		m_wiz_label[3]->Show	(true);
		m_wiz_value[3]->Show	(true);
	}
	else if (w.start == eStartCoordinates)
	{
		m_wiz_label[3]->SetText	("Base game");
		m_wiz_value[3]->SetText	(base);
		m_wiz_label[3]->Show	(true);
		m_wiz_value[3]->Show	(true);
	}
	// The name gets the focus from code (P9).
	SetKeyboardCapture			(m_wiz_name, true);
	m_wiz_name->CaptureFocus	(true);              // after the capture: taking it again drops the focus (UIWindow.cpp)
}

// A click on a value: the next choice, or the save picker.
void CBrowserDlg::WizardCycle(CUIWindow* control, int step)
{
	const int row				= int(std::find(m_wiz_value, m_wiz_value + eWizRows, control) - m_wiz_value);
	if (row == 0)
	{
		if (w.type == tasg::eScriptLevel && w.reload == tasg::eReloadNone)
			w.reload			= tasg::eReloadHard;
		else if (w.type == tasg::eScriptLevel && w.reload == tasg::eReloadHard)
			w.reload			= tasg::eReloadSoft;
		else if (w.type == tasg::eScriptLevel)
		{
			w.type				= tasg::eScriptDefault;
			w.reload			= tasg::eReloadNone;
		}
		else if (w.type == tasg::eScriptDefault)
			w.type				= tasg::eScriptExtended;
		else
		{
			w.type				= tasg::eScriptLevel;
			w.reload			= tasg::eReloadNone;
		}
		fix_start				();
	}
	else if (row == 1 && !s_levels.empty())
	{
		u32 index				= 0;
		for (u32 i = 0; i < s_levels.size(); ++i)
			if (!xr_strcmp(s_levels[i].name, w.level))
				index			= i;
		index					= (index + s_levels.size() + step) % s_levels.size();
		strcpy_s				(w.level, sizeof(w.level), s_levels[index].name);
		w.arrival				= 0;
		read_arrivals			();
		fix_start				();
	}
	else if (row == 2)
	{
		for (int i = 1; i <= 5; ++i)
		{
			const int kind		= (w.start + 5 + step * i) % 5;
			if (kind_allowed(kind))
			{
				w.start			= kind;
				break;
			}
		}
	}
	else if (row == 3 && w.start == eStartArrival && !s_arrivals.empty())
		w.arrival				= (w.arrival + s_arrivals.size() + step) % s_arrivals.size();
	else if (row == 3 && w.start == eStartExistingSave)
	{
		m_saves_for				= 0;
		ShowPage				(ePageSaves);
		return;
	}
	else if ((row == 3 && w.start == eStartCoordinates) || (row == 4 && w.start == eStartArrival))
	{
		// The base game in turn: the running game, a new game (arrival only), a save from the picker. A start
		// by coordinates needs a save (spec 10.3): its base is always chosen in the picker.
		const bool picker		= w.start == eStartCoordinates || (!w.base[0] && w.start != eStartArrival) || !xr_strcmp(w.base, "*new");
		if (picker)
		{
			m_saves_for			= 1;
			ShowPage			(ePageSaves);
			return;
		}
		strcpy_s				(w.base, sizeof(w.base), !w.base[0] ? "*new" : "");
	}
	ShowPage					(ePageNew);
}

// "tas_editor_browser value <row>": what a click on the value of that row does, for the rows the page
// shows: type, level (a level script), start, arrival (an arrival start), save (an existing save) and
// base (an arrival or a coordinates start).
bool CBrowserDlg::WizardClick(LPCSTR name, string256& out_error)
{
	int row						= -1;
	if (!xr_strcmp(name, "type"))
		row						= 0;
	else if (!xr_strcmp(name, "level") && level_script())
		row						= 1;
	else if (!xr_strcmp(name, "start"))
		row						= 2;
	else if (!xr_strcmp(name, "arrival") && w.start == eStartArrival)
		row						= 3;
	else if (!xr_strcmp(name, "save") && w.start == eStartExistingSave)
		row						= 3;
	else if (!xr_strcmp(name, "base") && w.start == eStartCoordinates)
		row						= 3;
	else if (!xr_strcmp(name, "base") && w.start == eStartArrival)
		row						= 4;
	if (m_page != ePageNew || row < 0 || !m_wiz_value[row]->IsShown())
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "the wizard shows no value '%s'", name);
		return false;
	}
	WizardCycle					(m_wiz_value[row], 1);
	return true;
}

bool CBrowserDlg::WizardSet(LPCSTR name, LPCSTR value, string256& out_error)
{
	if (m_page != ePageNew && xr_strcmp(name, "save") && xr_strcmp(name, "base"))
	{
		strcpy_s				(out_error, sizeof(out_error), "the wizard is not shown");
		return false;
	}
	if (!xr_strcmp(name, "type"))
	{
		const int type			= (!xr_strcmp(value, "level") || !xr_strcmp(value, "level_hardreload") || !xr_strcmp(value, "level_reload")) ? tasg::eScriptLevel
								: !xr_strcmp(value, "default") ? tasg::eScriptDefault
								: !xr_strcmp(value, "extended") ? tasg::eScriptExtended : tasg::eScriptInvalid;
		if (type == tasg::eScriptInvalid)
		{
			strcpy_s			(out_error, sizeof(out_error), "types are level, level_hardreload, level_reload, default and extended");
			return false;
		}
		w.type					= type;
		w.reload				= !xr_strcmp(value, "level_hardreload") ? tasg::eReloadHard : !xr_strcmp(value, "level_reload") ? tasg::eReloadSoft : tasg::eReloadNone;
		fix_start				();
	}
	else if (!xr_strcmp(name, "level"))
	{
		bool found				= false;
		for (u32 i = 0; i < s_levels.size(); ++i)
			found				= found || !xr_strcmp(s_levels[i].name, value);
		if (!found)
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "no level '%s' on disk", value);
			return false;
		}
		strcpy_s				(w.level, sizeof(w.level), value);
		w.arrival				= 0;
		read_arrivals			();
	}
	else if (!xr_strcmp(name, "start"))
	{
		int kind				= -1;
		for (int i = 0; i < 5; ++i)
			if (!xr_strcmp(c_kind_names[i], value))
				kind			= i;
		if (kind < 0 || !kind_allowed(kind))
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "start '%s' is not offered here", value);
			return false;
		}
		w.start					= kind;
	}
	else if (!xr_strcmp(name, "arrival"))
	{
		char* end				= 0;
		const unsigned long index = strtoul(value, &end, 10);
		if (!value[0] || !end || *end || index >= s_arrivals.size())
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "arrivals are chosen by index, 0 to %d", int(s_arrivals.size()) - 1);
			return false;
		}
		w.arrival				= u32(index);
	}
	else if (!xr_strcmp(name, "save"))
		strncpy_s				(w.save, sizeof(w.save), value, _TRUNCATE);          // the console's rest of the line can be longer (F2-M1)
	else if (!xr_strcmp(name, "base"))
		strncpy_s				(w.base, sizeof(w.base), !xr_strcmp(value, "running") ? "" : !xr_strcmp(value, "new") ? "*new" : value, _TRUNCATE);
	else if (!xr_strcmp(name, "coords"))
	{
		strncpy_s				(w.coords, sizeof(w.coords), value, _TRUNCATE);
		m_wiz_coords->SetText	(w.coords);
	}
	else if (!xr_strcmp(name, "name"))
	{
		// As a paste would: the text arrives unfiltered; Create checks it again (P9).
		m_wiz_name->SetText		(value);
		return true;
	}
	else
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "no field '%s': type, level, start, arrival, save, base, coords, name, newname", name);
		return false;
	}
	if (m_page == ePageNew)
	{
		// The typed name survives the refill of the page.
		string128				typed;
		strncpy_s				(typed, sizeof(typed), m_wiz_name->GetText(), _TRUNCATE);
		ShowPage				(ePageNew);
		m_wiz_name->SetText		(typed);
	}
	return true;
}

// Typing into a name field keeps only a-z, 0-9 and _ (P9).
void CBrowserDlg::WizardNameChanged(CUIEditBox* edit)
{
	if (edit != m_wiz_name && edit != m_edit)
		return;
	string128					filtered;
	u32							dropped;
	if (filter_name(edit->GetText(), filtered, dropped))
		edit->SetText			(filtered);
	if (dropped)
	{
		SetStatus				("Name: only a-z, 0-9 and _ can be typed; a character was left out.");
		Msg						("%s browser name dropped %u", c_log_prefix, dropped);
	}
}

void CBrowserDlg::WizardCreate()
{
	string128					name;
	strncpy_s					(name, sizeof(name), m_wiz_name->GetText(), _TRUNCATE);
	string256					why;
	if (!ProjectNameIsValid(name, why))
	{
		string256				text;
		_snprintf_s				(text, sizeof(text), _TRUNCATE, "Name: %s", why);
		SetStatus				(text);
		Msg						("%s browser refused the name '%s': %s", c_log_prefix, name, why);
		FlushLog				();
		SetKeyboardCapture		(m_wiz_name, true);
		m_wiz_name->CaptureFocus(true);              // after the capture: taking it again drops the focus (UIWindow.cpp)
		return;
	}
	strncpy_s					(w.coords, sizeof(w.coords), m_wiz_coords->GetText(), _TRUNCATE);
	SNewProject					r;
	ZeroMemory					(&r, sizeof(r));
	strcpy_s					(r.name, sizeof(r.name), name);
	r.script_type				= w.type;
	r.reload					= level_script() ? w.reload : tasg::eReloadNone;
	if (level_script())
		strcpy_s				(r.level_name, sizeof(r.level_name), w.level);
	r.start						= EStartKind(w.start);
	string256					error;
	switch (r.start)
	{
	case eStartArrival:
		if (s_arrivals.empty())
		{
			SetStatus			("No level changer leads into this level: choose another start.");
			return;
		}
		r.arrival				= s_arrivals[w.arrival];
		strcpy_s				(r.base_save, sizeof(r.base_save), w.base);
		break;
	case eStartExistingSave:
		if (!w.save[0])
		{
			SetStatus			("Choose the save the project starts from.");
			return;
		}
		strcpy_s				(r.base_save, sizeof(r.base_save), w.save);
		break;
	case eStartCoordinates:
		{
			// Four numbers and nothing after them: "1,2,3,4abc" and "1,2,3,4,5" are refused (F2-M14).
			int used			= -1;
			if (4 != sscanf(w.coords, "%f,%f,%f,%f%n", &r.position.x, &r.position.y, &r.position.z, &r.yaw_deg, &used) || used != int(xr_strlen(w.coords)))
			{
				SetStatus		("Type the position as x,y,z,yaw without spaces (yaw in degrees).");
				return;
			}
			if (!w.base[0])
			{
				SetStatus		("Choose the save the actor is moved in: a start by coordinates never moves the running game.");
				return;
			}
			strcpy_s			(r.base_save, sizeof(r.base_save), w.base);
		}
		break;
	case eStartNewGame:
		strcpy_s				(r.base_save, sizeof(r.base_save), "*new");
		break;
	default:
		break;
	}
	Msg							("%s browser create %s start=%s", c_log_prefix, name, c_kind_names[w.start]);
	FlushLog					();
	m_job_lines.clear			();
	m_job_mine					= true;
	strcpy_s					(m_selected_key, sizeof(m_selected_key), name);
	if (r.start == eStartExistingSave)
	{
		// A copy of a save: no game is loaded, the job ends at once and the browser stays.
		if (!JobStart(r, error))
		{
			SetStatus			(error);
			return;
		}
		string256				status;
		JobStatus				(status);
		m_job_lines.push_back	(shared_str(status));
		ShowPage				(ePageJob);
		return;
	}
	// Every other start loads or uses a game: the browser is stopped first (P8) and shown again over
	// the level while the job works there.
	BrowserStopForJob			();
	if (!JobStart(r, error))
	{
		BrowserShowInMenu		();
		ShowPage				(ePageNew);
		m_wiz_name->SetText		(name);
		SetStatus				(error);
		return;
	}
	BrowserJobStarted			(true);
}

void CBrowserDlg::WizardDump()
{
	Msg							("%s browser field type value=%s", c_log_prefix, m_wiz_value[0]->GetText());
	if (level_script())
		Msg						("%s browser field level value=%s", c_log_prefix, w.level);
	Msg							("%s browser field start value=%s", c_log_prefix, c_kind_names[w.start]);
	if (w.start == eStartArrival)
		Msg						("%s browser field arrival value=%u %s", c_log_prefix, w.arrival, m_wiz_value[3]->GetText());
	if (w.start == eStartExistingSave)
		Msg						("%s browser field save value=%s", c_log_prefix, w.save[0] ? w.save : "-");
	if (w.start == eStartArrival || w.start == eStartCoordinates)
		Msg						("%s browser field base value=%s", c_log_prefix, w.base[0] ? w.base : "running");
	if (w.start == eStartCoordinates)
		Msg						("%s browser field coords value=%s", c_log_prefix, m_wiz_coords->GetText());
	Msg							("%s browser field name value=%s", c_log_prefix, m_wiz_name->GetText());
}

}
