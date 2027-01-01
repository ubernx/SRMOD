#pragma once

// The check panel of the demo editor (spec H.1, F.8, H.10.3): CMD_CHECK starts the model's check on its worker thread,
// the panel shows that it runs, then the verifier's report line by line. Pure. It emits CMD_CHECK and closes itself
// with CMD_ESCAPE. The text never judges a run (R4): it lists what the file holds.

#include "SrmEdPanels.h"

namespace srmd { namespace ed {

// The colour of a report line by its first word: findings amber, listed lines violet, unknown grey, the rest plain.
srmui::ui::Color EdCheckLineColour(const char* line, size_t n);
void EdCheckPanel(SEdPanelIn& f, const srmui::ui::SRect& screen);

}}
