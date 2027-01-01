#pragma once

// The render job of the open demo, the game's side (design I): which demo
// time, camera, 2D list and sound every picture of a film gets. The exe's side is srm_demo/SRMRenderJob.h. While a job
// runs, its host stands in front of the session (CSrmSession::SetFront). Include it after the engine's stdafx.h. Main
// thread only.

#include "../ed/SrmEdTypes.h"

namespace srmd { namespace play {

// Starts the render of one range. False: why says it in one line and nothing has changed. The swap of the back buffer and
// the encoder come in the next frames; what goes wrong there ends the job and stands in RenderState and in the log.
// The file name begins with the take_name of the project.
bool RenderStart		(const ed::SEdProject& project, int range, const ed::SEdRenderParams& params, string256& why);
// The file is closed with what it has.
void RenderCancel		(LPCSTR why);
bool RenderRunning		();
void RenderState		(ed::SEdJob& out);
LPCSTR RenderFile		();							// what the last job wrote into demos\renders\, "" before the first one

// From the session: the demo closes (everything of the job is given back at once), and its keys. True: the key was the job's.
void RenderSessionGoes	();
bool RenderKey			(int dik);

void RenderRegisterCommands();

// srm_demos_test_gamma (harness only): jobs with the gamma "as recorded" take these numbers, also for a take recorded in a
// window, and write their table into the log. off: the recorded ones again.
void RenderTestGamma	(bool on, float gamma, float brightness, float contrast);

}}
