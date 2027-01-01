#pragma once

// What the demo browser and the editor of xrGame need of the exe beside the reader (design
// C.7.11, F.8, H.1): the verifier and the rule for demo names. Both are compiled once,
// into the exe; xrGame has no copy of the rules, the format or the recorder. Engine header: include it after the
// engine's stdafx.h.

#include "../../tools/srm_demo_verify/rules/SrmVerify.h"

// srmd::VerifyFile with the shipped policy folder beside XR_3DA.exe (none when it is missing); same results. Any
// thread but the main one: it reads the whole file. Calls nothing of the engine.
ENGINE_API int	SRMDemoVerify		(const wchar_t* path, volatile long* cancel, volatile long* percent, srmd::IVerifyOut& out);
// The name that srm_demos_savecurrent <text> would give a demo: [a-z0-9_-], at most 48 characters, without the
// extension. FALSE: nothing is left of the text. cap: size of out, at least 64.
ENGINE_API BOOL	SRMDemoReduceName	(LPCSTR text, char* out, u32 cap);
// Whether this build may load a plug-in of the demo editor: NULL, or a text that says why not. A build with a root key
// wants its signature beside the file, a developer build loads any. file: the open file; path gets its real path, by
// which it has to be loaded, cap characters (PluginCheck in rec/SrmRelease.h).
ENGINE_API LPCSTR	SRMDemoPluginRefused	(HANDLE file, wchar_t* path, u32 cap);
// The demo that the program which started the game named (-srm_demo and SRM_DEMO_PATH, rec/SrmStartFile.h). The variable was
// read and taken away when the console commands were registered. NULL: none. "": the text was no path of a demo.
ENGINE_API const wchar_t*	SRMDemoStartPath	();
