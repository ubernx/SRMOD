#include "stdafx.h"
#include "console_registrator.h"

#include "script_space.h"
#include "../xr_ioconsole.h"
#include "../srm_demo/SRMDemo.h"

using namespace luabind;

CConsole*	console()
{
	return Console;
}

int get_console_integer(CConsole* c, LPCSTR cmd)
{
	int val=0,min=0,max=0;
	c->GetInteger ( cmd, val, min, max);
	return val;
}

float get_console_float(CConsole* c, LPCSTR cmd)
{
	float val=0,min=0,max=0;
	c->GetFloat ( cmd, val, min, max);
	return val;
}

bool get_console_bool(CConsole* c, LPCSTR cmd)
{
	BOOL val;
	val = c->GetBool (cmd, val);
	return !!val;
}

// srm demo hook 10: a command of a script. execute_script sets the origin of a configuration file itself.
void execute_console_command(CConsole* c, LPCSTR cmd)
{
	const u32 srm_origin = SRMDemoConsoleOrigin(3);	// srm demo hook 10: a script
	c->Execute	(cmd);
	SRMDemoConsoleOrigin(srm_origin);	// srm demo hook 10: end of the script's command
}

#pragma optimize("s",on)
void console_registrator::script_register(lua_State *L)
{
	module(L)
	[
		def("get_console",					&console),
		class_<CConsole>("CConsole")
		.def("execute",						&execute_console_command)
		.def("execute_script",				&CConsole::ExecuteScript)
		.def("show",						&CConsole::Show)
		.def("hide",						&CConsole::Hide)
//		.def("save",						&CConsole::Save)
		.def("get_string",					&CConsole::GetString)
		.def("get_integer",					&get_console_integer)
		.def("get_bool",					&get_console_bool)
		.def("get_float",					&get_console_float)
		.def("get_token",					&CConsole::GetToken)
//		.def("",				&CConsole::)

	];
}