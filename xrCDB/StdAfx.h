// stdafx.h : include file for standard system include files,
//  or project specific include files that are used frequently, but
//      are changed infrequently
//

#ifndef stdafxH
#define stdafxH
#pragma once

#include <xrCore.h>

#define ENGINE_API
#include "opcode.h"

// Loading-screen pump hook with a site name (g_load_pump_phase lives in xrCore; read by the exe-side hook for the [load_pump] log)
#define CDB_PUMP(name)	do { if (g_pLoadPumpHook) { g_load_pump_phase = name; g_pLoadPumpHook(); } } while (0)

// TODO: reference additional headers your program requires here

//{{AFX_INSERT_LOCATION}}
// Microsoft Visual C++ will insert additional declarations immediately before the previous line.

#endif // stdafxH
