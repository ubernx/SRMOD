// A translation unit of the demo system inside xrGame.dll (design 2026-12-14-srm-demos, C.1): everything of the demo editor and
// of the film clock that needs no engine, with the stub model of the harness. No precompiled header, /std:c++17, because the
// numbers of the project files go through <charconv>. The test tool's tests/srm_ui_pages/ed_unit.cpp has the same list, except ed/SrmEdImport.cpp.

#include "ed/SrmEdTimeline.cpp"
#include "ed/SrmEdProject.cpp"
#include "ed/SrmEdCamera.cpp"
#include "ed/SrmEdPathEdit.cpp"
#include "ed/SrmEdGizmo.cpp"
#include "ed/SrmEdKeys.cpp"
#include "ed/SrmEdCommands.cpp"
#include "ed/SrmEdPanels.cpp"
#include "ed/SrmEdRenderDlg.cpp"
#include "ed/SrmEdCheck.cpp"
#include "ed/SrmEdPlugin.cpp"
#include "ed/SrmEdShell.cpp"
#include "ed/SrmEdStubModel.cpp"

// The film clock of a render job (P31): the same rules.
#include "play/SrmFilm.cpp"

// The client of the encoder process, for the probe of the render dialog: the exe exports none of it. Last, because it
// includes windows.h.
#include "../../srm_demo/dev/SrmEncClient.cpp"

// The files of the import of demos: Win32 as well, so after windows.h too.
#include "ed/SrmEdImport.cpp"
