#pragma once

// Driver of the unattended in-game tests (tools/tas_harness.py). It executes the test file
// $app_data_root$\tas_tests\<name>.txt, one line per frame at most. TasTestDriver.cpp
// describes the file format.

void TasTestDriverStart(LPCSTR name);        // console: tas_autotest <name>
void TasTestDriverOnFrame();                 // first statement of CGamePersistent::OnFrame
bool TasTestDriverActive();
// Extension point for later tasks: a wait named "editor <state>" asks this function.
typedef bool (*TasTestWaitFn)(LPCSTR argument);
void TasTestDriverRegisterWait(LPCSTR directive_name, TasTestWaitFn fn);
