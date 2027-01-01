// The console commands of the demo editor (design J), registered by
// SRMEdRegisterCommands(), which CCC_RegisterCommands (console_commands.cpp) calls. Part of SrmGameUnitEd.cpp.

#include "SrmEdBrowser.h"
#include "SrmEdHost.h"
#include "SrmEdImportJob.h"
#include "../play/SrmSession.h"
#include "../../../XR_IOConsole.h"
#include "../../../xr_ioc_cmd.h"

namespace {

class CCC_SrmEditor : public IConsole_Command
{
public:
	CCC_SrmEditor(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args)	{ srmd::ed::BrowserOpen(args); }
	virtual void Info(TInfo& I)			{ strcpy_s(I, "[file]: the browser of the recorded demos, or a demo in it"); }
};

class CCC_SrmKeysReset : public IConsole_Command
{
public:
	CCC_SrmKeysReset(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR)		{ srmd::ed::KeysReset(); }
	virtual void Save(IWriter*)			{}
	virtual void Info(TInfo& I)			{ strcpy_s(I, "writes demos\\srm_demos_keys.ltx with the default keys of the demo editor"); }
};

// srm_demos_import <file or folder>: the demos of another PC into demos\ (SrmEdImportJob.h). A path keeps its letters.
class CCC_SrmImport : public IConsole_Command
{
public:
	CCC_SrmImport(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; bLowerCaseArgs = FALSE; }
	virtual void Execute(LPCSTR args)	{ srmd::ed::ImportConsole(args); }
	virtual void Save(IWriter*)			{}
	virtual void Info(TInfo& I)			{ strcpy_s(I, "<file or folder>: copies demos of another PC into demos\\, with their projects; never replaces a file"); }
};

// Harness only: srm_demos_test_browser dump | select <name> | point <control> | click | double | key <name> |
// text <value> | paste <path> (what Ctrl+V does with a text; the clipboard itself is never written). The pointer, a click and a key go through the main menu's input receiver, as real ones do. A button
// takes the pointer in the next frame: a click comes at least one frame after the point.
class CCC_SrmTestBrowser : public IConsole_Command
{
public:
	CCC_SrmTestBrowser(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args)	{ srmd::ed::BrowserTest(args); }
	virtual void Info(TInfo& I)			{ strcpy_s(I, "for the test harness"); }
};

// Harness only, with -srm_test: the editor's shell over a model without a player (TestShell, SrmEdHost.cpp).
class CCC_SrmTestShell : public IConsole_Command
{
public:
	CCC_SrmTestShell(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args)	{ srmd::ed::TestShell(args); }
	virtual void Save(IWriter*)			{}
	virtual void Info(TInfo& I)			{ strcpy_s(I, "for the test harness"); }
};

}

void SRMEdRegisterCommands()
{
	CMD1(CCC_SrmEditor,			"srm_demos_editor");
	CMD1(CCC_SrmKeysReset,		"srm_demos_keys_reset");
	CMD1(CCC_SrmImport,			"srm_demos_import");
	CMD1(CCC_SrmTestBrowser,	"srm_demos_test_browser");
	CMD4(CCC_Float,				"srm_demos_editor_ui_scale",	&g_srm_demos_editor_ui_scale, 0.5f, 3.f);
	CMD4(CCC_Integer,			"srm_demos_shotpath_limit",	&g_srm_demos_shotpath_limit, 0, 4096);
	if (SRMTestFlag())
		CMD1(CCC_SrmTestShell,	"srm_demos_test_shell");
	srmd::ed::StartDemoWatch();
	srmd::play::PlayRegisterCommands();		// the player's (play/SrmPlayConsole.cpp)
}
