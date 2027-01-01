// A translation unit of the demo system inside xrGame.dll (design 2026-12-14-srm-demos, C.1): the demo level, puppets, effects, scene and session of the player (P23a, P23c, P24).
// It holds one #include line per game-side source file of play/, so that the project file changes only once.
// A file of this unit keeps its helpers in a namespace of its own name, so that two files of one unit cannot
// collide. Uses the precompiled header.

#include "stdafx.h"

// xrCore marks names that the headers of the standard library use. Off for the whole unit: their templates are made at its end.
#pragma warning(disable : 4995)

#include "play/SrmSession.cpp"
#include "play/SrmZoneSpawn.cpp"
#include "play/SrmDemoLevel.cpp"
#include "play/SrmPuppets.cpp"
#include "play/SrmFx.cpp"
#include "play/SrmShots.cpp"
#include "play/SrmTestBones.cpp"
#include "play/SrmPlayConsole.cpp"
#include "play/SrmLiveOverlay.cpp"
#include "play/SrmEffectorWorld.cpp"
#include "play/SrmEffectorRuntime.cpp"

// The recorded texts of the overlays (SrmLiveOverlay.cpp).
#include "../../srm_demo/overlay/SrmPanelText.cpp"
// Pure code of the exe that the session uses as well (the seed of a picture): the exe exports none of it.
#include "../../srm_demo/crypto/SrmSha256.cpp"
// The scene at a time, from the decoded interval that the reader hands out (P23c).
#include "../../srm_demo/format/SrmCodec.cpp"
#include "../../srm_demo/format/SrmRecordsWorld.cpp"
#include "../../srm_demo/dev/SrmReaderInterval.cpp"
#include "../../srm_demo/dev/SrmPaceMap.cpp"		// the interval decoder maps its times through the demo's W
#include "../../srm_demo/dev/SrmTga.cpp"		// the pictures of srm_demos_test_bones
