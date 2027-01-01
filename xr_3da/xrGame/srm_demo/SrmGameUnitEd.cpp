// A translation unit of the demo system inside xrGame.dll (design 2026-12-14-srm-demos, C.1): the engine layer of the demo editor and its browser (P27, P26b1, P26b2).
// It holds one #include line per game-side source file of ed/, so that the project file changes only once.
// A file of this unit keeps its helpers in a namespace of its own name, so that two files of one unit cannot
// collide. Uses the precompiled header.

#include "stdafx.h"

// xrCore marks names that the headers of the standard library use. Off for the whole unit: their templates are made at its end.
#pragma warning(disable : 4995)

#include "ed/SrmEdFacts.cpp"
#include "ed/SrmEdBrowser.cpp"
#include "ed/SrmEdImportJob.cpp"
#include "ed/SrmEdBrowserImport.cpp"
#include "ed/SrmEdRender.cpp"
#include "ed/SrmEdInput.cpp"
#include "ed/SrmEdHost.cpp"
#include "ed/SrmEdPluginLoad.cpp"
#include "ed/SrmEdStart.cpp"
#include "ed/SrmEdConsole.cpp"
#include "ed/SrmEdSessionModel.cpp"
