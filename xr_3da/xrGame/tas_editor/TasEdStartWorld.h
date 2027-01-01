#pragma once

// The game module's reader of the start world (plan 2026-12-03-tas-loot-live-vs-true, W1, W2). Read-only: it looks at
// the running level's objects, their server entities, the actor and the console, and changes nothing. The editor calls
// it at the top of CSession::OnAutostartPoint of a prediction boot; the true run's start check (engine) reaches
// TasStartWorldRead through an IGame_Level virtual. Key formats: core/TasEdStartWorld.h.

#include <string>
#include <vector>
#include "../../TASStartWorld.h"

// The objects named in names[0 .. count-1] (out has count entries, filled in the same order), the actor and start_env.
// A name no online object has reads found = false. env gets the start_env text of the console values as they are now
// (FormatStartEnv); env may be NULL. FALSE without a level (out, actor and env are then cleared).
bool TasStartWorldRead(const char* const* names, unsigned count, STASStartObject* out, STASStartActor& actor, char* env, unsigned env_size);

// Every online object of the level that has a server entity, with P and S where it has them, in the level's object order:
// the editor's capture at boot, from which a Save lists the objects its prediction used. runtime and duplicate are set as
// TasStartWorldRead sets them.
void TasStartWorldCapture(std::vector<STASStartObject>& out);

// The (name, raw value) pairs of start_env as the console holds them now; ui_aspect from the device.
void TasStartWorldEnvValues(std::vector<std::pair<std::string, std::string> >& out);

// tas_test_shell_flag (0..255, default 0; a harness switch registered only with -tas_test, never saved; plan 2026-12-05
// section 10): a value other than 0 is written into every auto-disable flag byte of the reader's captured COPY of a shell
// that is asleep, before S is hashed (191 = BF reproduces a never-set flag, 1 a set one). The game's memory is never written.
extern int g_tas_test_shell_flag;
