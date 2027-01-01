// The one translation unit of the demo system inside xrGame.dll: it holds one #include line per
// game-side source file, so that the project file changes only once. Uses the precompiled header.

#include "stdafx.h"

// The capture of the recorder (P18, P20) and the 2D hooks of the game's UI (P19b). Every file keeps its helpers in a
// namespace of its own.
#include "cap/SrmCapWorld.cpp"
#include "cap/SrmCapWorldEnv.cpp"
#include "cap/SrmCapWorldHud.cpp"
#include "cap/SrmCapActor.cpp"
#include "cap/SrmCapParams.cpp"
#include "cap/SrmCapFx.cpp"
#include "cap/SrmCapEvents.cpp"
#include "cap/SrmCap2D.cpp"
