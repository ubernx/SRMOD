#pragma once

// The offline verifier of the srm demo system (design C.7.11, F.6,
// F.8). One entry for both fronts: srm_demo_verify.exe and, inside the game, srm_demos_verify and the editor's check
// panel. Both get the same report.
//
// The report lists facts found in a file. It never says that a run is valid; it has no word for that (R4).
//
// Plain structs only: the static library srm_demo_rules is linked into XR_3DA.exe, where no std:: type may cross.
// Nothing throws out of VerifyFile.

#include <stdint.h>

namespace srmd {

enum { VR_PASS, VR_UNKNOWN, VR_FINDING, VR_LISTED };

// The feature bits (SRMDemoFacts.h) of tools that move the actor or step the physics by themselves: editor session,
// prediction, savestate. A take that carries one of them says so in its TAS line. SrmDemoConsole.cpp
// compares both numbers with the names.
enum : uint32_t { kRuleWorldTools = 1u << 3 | 1u << 5 | 1u << 6 };
// The bit of a plug-in of the demo editor. It shows demos and does not play, so it explains nothing that a rule finds in a take.
enum : uint32_t { kRuleNoTool = 1u << 8 };

// policy_dir: folder with builds.txt, files_<id>.txt, cvars.txt, modules.txt, limits.txt; NULL: no policy (every
// threshold at its built-in value, no release key known).
// links_dir: folder with the other takes of the same process (X12); NULL: the folder of the file.
// cancel: any value but 0 stops the work at the next read. percent: 0 to 100, written while the work goes on. Both
// may be NULL.
struct SVerifyOptions { const wchar_t* policy_dir; const wchar_t* links_dir; volatile long* cancel; volatile long* percent; };

// One result of one rule. rule: "X12" and the like; result: VR_*; t_us: demo time the line is about, 0: none;
// text: what was found, without the rule number, plain ASCII.
struct SVerifyLine    { char rule[8]; int result; uint64_t t_us; char text[192]; };

// Line() gets every result of every rule, passes included, in the order of the rule table. Report() gets the whole
// report text of F.8 once, at the end, lines ended by '\n'.
struct IVerifyOut     { virtual void Line(const SVerifyLine& l) = 0; virtual void Report(const char* text) = 0;
                        protected: ~IVerifyOut() {} };

// 0: ran to the end (also for an altered file); 1: cannot read; 2: cancelled.
// Sets the x87 precision of the calling thread to 53 bits and restores it; call it from a worker thread in the game.
// With 1 the report says why in its first line; with 2 Report() is not called.
int VerifyFile(const wchar_t* path, const SVerifyOptions& options, IVerifyOut& out);

// The info text of srm_demos_info and srm_demo_verify info, one text for both fronts: the prologue (take id, process
// id, ordinal, bytes) and every HEAD tag, text tags line by line with control characters as '?'. Every line goes
// through out.Line (rule "", result VR_LISTED, t_us 0); Report() is not called. 0: printed; 1: cannot read (the last
// line says why). Reads the prologue and the HEAD block only (at most 16 KiB), through a handle that shares read,
// write and delete, so a running take can be read. Fast enough for the main thread.
int InfoFile(const wchar_t* path, IVerifyOut& out);

}	// namespace srmd
