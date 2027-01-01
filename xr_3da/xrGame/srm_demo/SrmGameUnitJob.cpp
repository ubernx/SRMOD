// A translation unit of the demo system inside xrGame.dll (design 2026-12-14-srm-demos, C.1): the game side of a render job (P31).
// It holds one #include line per source file of the render job's game side (play/SrmPlayRender.cpp, P31), so that the
// project file changes only once.
// A file of this unit keeps its helpers in a namespace of its own name, so that two files of one unit cannot
// collide. Uses the precompiled header.

#include "stdafx.h"

// xrCore marks names that the headers of the standard library use. Off for the whole unit: their templates are made at its end.
#pragma warning(disable : 4995)

#include "play/SrmPlayRender.cpp"
