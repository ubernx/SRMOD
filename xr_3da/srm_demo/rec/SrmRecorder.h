#pragma once

// The recorder of the srm demo system, engine side (design C.7.5,
// D.1, D.6, D.7): the settings, the take machine and what its decisions do, the parts that hook into a take. Engine
// header: include it after the engine's stdafx.h. Main thread only, except where a function says otherwise.

#include "../SRMDemo.h"
#include "SrmWriter.h"
#include "../format/SrmSealedItems.h"

struct ISrmGameCapture;
class ENGINE_API IConsole_Command;

// The self-check of the hooks (D.3; SrmHooks.cpp) and its command srm_demos_selfcheck.
#if defined(DEBUG) || defined(MIXED) || defined(SRM_DEMO_SELFCHECK)
#define SRMD_HAS_SELFCHECK
#endif

namespace srmd {

struct SRecorderSettings { int autorecord, termination, autosave_min_s, keep_unsaved, unsaved_max_mb, min_free_mb,
                           max_take_mb, world_hz, ui_hz, rec_world, rec_ui, rec_sound, rec_input, rec_console,
                           indicator, chain_code, selfcheck; char challenge[64]; };
extern SRecorderSettings g_srm_rec;          // the console commands of P06 point at these
// The version of the privacy summary that the player has accepted (SrmNotice.h, HEAD tag 14); 0: none. While it is an old one
// no take starts by itself.
extern u32 g_srm_privacy_shown;

// Runs CTakeMachine and carries out the decision. 'name' goes with a save (srm_demos_savecurrent [name]).
void RecorderEvent (ETakeEvent e, const char* name_or_null);
// Any values while no writer exists: an empty status (also without old_file), 0 held takes, an empty path.
void RecorderStatus(SWriterStatus& writer, int& held_takes, wchar_t current_path[260]);

struct ISrmRecorderPart {                    // ledger, 2D sink, sound sink: main-thread callbacks
	virtual void TakeStart () = 0;
	virtual void TakeEnd   () = 0;
	virtual void FrameMove () = 0;           // inside hook 3
	virtual void Present   (u32 kind) = 0;   // inside hook 6
	virtual void EpochStart() = 0;
protected: ~ISrmRecorderPart() {}
};
void RecorderAddPart(ISrmRecorderPart* part);   // called from a static object of the part's own file; the list is built on first use

// ---------------------------------------------------------------------------------------------
// Between SrmRecorder.cpp, SrmHooks.cpp and SrmHead.cpp
// ---------------------------------------------------------------------------------------------

extern bool g_srm_take_open;                 // a take records; the hooks test it after g_srm_demo_on
extern uint8_t g_srm_take_id[16];            // of the newest take; the writer's status may still tell of the one before
extern u64 g_srm_take_qpc;                   // its start

// Hooks: once per frame and per load step, also without a take (writer events, decisions they ask for).
void RecorderPoll();
// Hook 14: the facts of a reset decide about the take that it ends (D.6); NULL: ask the timer.
void RecorderTimerFacts(const SSrmTimerFacts* facts_or_null);
// SrmDemoConsole.cpp: prints the privacy summary when autorecord 1 waits for the consent. At the start of the process, behind
// the configuration, and when autorecord 1 is typed.
void ConsentAsk();
// SrmIndicator.cpp: the same question on the picture of the main menu. Inside hook 6, without a take.
void NoticePresent();
// For the parts.
void RecorderEachPart(void (*call)(ISrmRecorderPart& part, u32 arg), u32 arg);

// SrmHooks.cpp: the start of a take (after its decision is queued) and the sampling at its end (before).
void HooksTakeStart(u64 qpc_start);
void HooksTakeEnd();
// The engine's running frame values for the base of the first F (FRAME ANCHOR).
void HooksFrameBase(u64 qpc);
// What the hooks know of the running game: SRMD_FEATURE_* as bits, and the bits of the time factor (hook 19).
u64 HooksFeatures();
u32 HooksTimeFactorBits();
// Status() of a command without what it applies to the device, for the few that do that (HooksStatusApplies); its length.
bool HooksStatusApplies(LPCSTR name);
u32 HooksStatus(IConsole_Command* c, char (&status)[256]);

// SrmSealedPart.cpp: what the end of a take and a snapshot need (in HooksTakeEnd), and the sample for WITNESS (when: CMomentRecords).
void SealedEnding();
bool SealedWitnessDue(u64 qpc);		// true once for every moment that the writer thread has chosen
void SealedWitness(ISrmGameCapture* capture, u64 qpc);
// SrmStatePart.cpp: the values of the running game up to an end or a snapshot; the end of the thread behind CODE, at most 0.2 s.
void StateEnding();
void StateStop();

// SrmHead.cpp: the tags 1, 2, 6, 7 and 9 to 14 of E.5. 0: no room (cannot happen with kMaxHead).
size_t BuildHead(uint8_t* out, size_t cap, u64 qpc_start, const SSrmTimerFacts& timer, bool take_has_run);
// The lines of the HEAD about build, machine and video, with the values of now where they can change, the command line
// and the challenge.
void HeadConditions(CSealedText& out);
// Once per process, before the first HEAD: what HEAD tag 9 says about fsgame.ltx.
void HeadPrepare();
// SrmLedger.cpp, once per process before the first take (main thread): the folders that the open hook and the writer
// thread need, copied from FS.
void LedgerPrepare();
// SrmLedger.cpp: what hook 17 (SRMDemoOnSaveWritten) does. The entry function is in SrmHooks.cpp with the others, so
// that its time is counted there.
void LedgerSaveWritten(LPCSTR name, const void* stored_bytes, u32 stored, u32 raw);
// SrmFileScanPart.cpp, once per process before the first frame (main thread): what the scan of the game's files has to know of FS.
void FileScanPrepare();
// SrmFileScanPart.cpp: a level loads, or no longer; the scan rests meanwhile. Main thread.
void FileScanLoading(bool on);
// SrmFileScanPart.cpp: CFileScan::Awake. Writer thread.
void FileScanAwake();
// SrmFileScanPart.cpp: ends the scan of the game's files. At most 0.2 s.
void FileScanStop();

}	// namespace srmd
