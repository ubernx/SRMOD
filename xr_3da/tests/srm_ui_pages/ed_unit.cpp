// No page: compiles the demo editor's parts that the pages ed_*.cpp draw. A unit of its own, because the names of the
// speed map and of the toolkit's camera collide in one, and the tool's main has windows.h with its macros.
// One line for each source file of xrGame/srm_demo/ed.
#include "xrGame/srm_ui/SrmSpeedMap.inl"
#include "xrGame/srm_ui/SrmCamPath.inl"
#include "xrGame/srm_demo/ed/SrmEdTimeline.cpp"
#include "xrGame/srm_demo/ed/SrmEdProject.cpp"
#include "xrGame/srm_demo/ed/SrmEdCamera.cpp"
#include "xrGame/srm_demo/ed/SrmEdPathEdit.cpp"
#include "xrGame/srm_demo/ed/SrmEdGizmo.cpp"
#include "xrGame/srm_demo/ed/SrmEdKeys.cpp"
#include "xrGame/srm_demo/ed/SrmEdCommands.cpp"
#include "xrGame/srm_demo/ed/SrmEdPanels.cpp"
#include "xrGame/srm_demo/ed/SrmEdRenderDlg.cpp"
#include "xrGame/srm_demo/ed/SrmEdCheck.cpp"
#include "xrGame/srm_demo/ed/SrmEdPlugin.cpp"
#include "xrGame/srm_demo/ed/SrmEdShell.cpp"
#include "xrGame/srm_demo/ed/SrmEdStubModel.cpp"
