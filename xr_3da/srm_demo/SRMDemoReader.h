// Reader of a .srdm demo for the browser, the player and the editor (design
// C.7.10). Engine side: include it after the engine headers (stdafx). The work is done by the pure reader core
// (dev/SrmReaderCore); this interface only carries engine types.
//
// One reader object belongs to one thread at a time. Index and Check read the whole file: call them from a worker
// thread and touch the object from nowhere else until they return. A demo is hostile input: every limit of E.12
// holds, the reader never holds more than 256 MiB, and records of the unsealed tail later than the last seal + 1.5 s
// are never used.
//
// Every time of this interface is demo time: paced time (dev/SrmPaceMap.h), in which the in-game stretches of a lockstep
// take last as long as the game time they advanced, while loads, menus and pauses keep their real length. For a take
// without lockstep it is file time, the QPC microseconds of the file (spec E.1), which the file itself always holds.
#ifndef SRM_DEMO_READER_H
#define SRM_DEMO_READER_H
#pragma once

#include "format/SrmRecordsWorld.h"
#include "dev/SrmPresentation.h"
#include "overlay/SrmOverlayState.h"

typedef srmd::S2DList SSrm2DList;			// as in SRMDraw2D.h

enum { SRM_OPEN_OK, SRM_OPEN_IO, SRM_OPEN_NOT_SRDM, SRM_OPEN_VERSION, SRM_OPEN_LIMIT };

struct SSrmDemoInfo {
	u8 take_id[16]; u32 ordinal; u64 length_us; u64 file_bytes;
	u32 checked;                               // 0: Check() has not run; the fields below then come from an unchecked INDEX
	u32 state;                                 // ST_* of C.7.4
	u32 end_reason; u64 last_seal_us; u32 tail_blocks;
	u32 flavour; u64 features; u32 head_signature;
	char build[64], first_level[64], recorded_utc[24]; u64 run_rta_us; u32 run_state;
	u32 playable;                              // 0: HEAD or a FRAME block is newer than this reader (E.11): do not play it. Valid after Index
	u32 fullscreen; float gamma, brightness, contrast;	// of the recorded game when the take began (HEAD tag 11)
	u32 pace_dropped;                          // 1: a lockstep take whose pace map did not fit: it plays in file time. After Index
};
struct SSrmSegment   { u32 kind; u32 epoch; u64 t0_us, t1_us; char level[64]; char save[64]; };   // 0 menu, 1 loading, 2 level, 3 sequence, 4 gap
struct SSrmMark      { u64 t_us; u32 kind; u32 arg; u32 unsealed; char text[96]; };
// rot: turned as SRMDemoViewTurnSource says (E.6a CAM TURN); hud: what the first person model moves by then, in the space
// of this camera.
struct SSrmCamSample { u64 t_us; Fvector pos; Fquaternion rot; float fov, aspect, znear, zfar; u32 flags; Fvector hud; };

struct SSrmVideo { u32 texture; u32 time_ms; };	// a film on a sprite of the 2D list: dict texture, video time

struct SSrmInterval;						// the decoded key interval (dev/SrmReaderInterval.h, P23b)

struct ISrmDemoReader {
	virtual u32  Open        (const wchar_t* path) = 0;                 // prologue, HEAD, trailer: fast, for the browser
	virtual u32  Index       (volatile long* cancel, volatile long* percent) = 0;   // worker thread: load INDEX, or scan a file without END
	virtual u32  Check       (volatile long* cancel, volatile long* percent) = 0;   // worker thread: CheckStructure; sets checked and state
	virtual void Info        (SSrmDemoInfo& out) const = 0;
	virtual u32  SegmentCount() const = 0;
	virtual void Segment     (u32 i, SSrmSegment& out) const = 0;
	virtual u32  MarkCount   () const = 0;
	virtual void Mark        (u32 i, SSrmMark& out) const = 0;
	virtual LPCSTR DictString(u32 id, u32* kind) const = 0;             // NULL: unknown id
	virtual s64  GlobalUs    (u64 t_us, float* frame_dt = nullptr) const = 0; // g(t) in us (G.4), optionally recorded fTimeDelta in s
	virtual BOOL Camera      (u64 t_us, SSrmCamSample& out) = 0;        // interpolated; FALSE outside a rendered level frame
	virtual BOOL CameraSpan  (u64 t_us, u64 reach_us, u64& t0_us, u64& t1_us) = 0;	// about t, where Camera answers and no cut lies; FALSE as Camera
	virtual BOOL List2D      (u64 t_us, SSrm2DList& out) = 0;           // the list at or before t; valid until the next call
	virtual u64  FirstList   (u64 t0_us, u64 t1_us, u32 groups) = 0;    // time of the first list in [t0, t1) with a command of groups (bit n: group n); ~0: none
	virtual u32  Videos      (SSrmVideo out[8]) = 0;                    // the films of the list that the last List2D gave; their count
	virtual const float* FontTable(u32 dict_font) = 0;                  // of DICT FONT, as srmd::FontTable fills it; NULL: none
	// Puppets, lights, effects, voices of the key interval that holds t: srmd::IV_OK, IV_NONE (no key group at or before
	// t, *out NULL) or IV_LIMIT (*out is cut short). Two intervals stay decoded: *out is dead after two further calls
	// for other intervals, and after Index, Check and Close.
	virtual u32  Interval    (u64 t_us, struct SSrmInterval const** out) = 0;
	virtual void Close       () = 0;
	virtual void Release     () = 0;
	// Demo (paced) time of a file time and back, after Index; ~0 passes. PacedUs rounds down; FileUs gives the largest file
	// time whose demo time is at or before paced_us. W has no jumps: it rises with the file time everywhere.
	virtual u64  PacedUs     (u64 file_us) const = 0;
	virtual u64  FileUs      (u64 paced_us) const = 0;
	// The time of the list that the last List2D gave: of its record, at or before the time asked for.
	virtual u64  List2DTime  () const = 0;
	// Worker thread, after Index. Streams cues in paced time; false from the sink stops the scan.
	virtual void Presentation(srmd::IPresentationSink& sink, volatile long* cancel) = 0;
	// The live overlays (dev/SrmOverlayTrack.h). OverlayBuild: worker thread, after Index (and again after a later Index
	// or Check); 0, 1 after a cancel, 4 without memory. The functions below it answer FALSE before it.
	virtual u32  OverlayBuild(volatile long* cancel) = 0;
	virtual BOOL OverlayAt   (u64 t_us, srmd::SOverlayState& out) = 0;	// timer, splits, speed and position at t
	virtual BOOL CvarAt      (u64 t_us, LPCSTR name, LPSTR out, u32 cap) = 0;	// the recorded status text; FALSE: not known
	// The splits of the configuration at t; rows that the take never showed come from 'game' (SRMOverlayTable) or are "?".
	virtual BOOL OverlayTable(u64 t_us, const srmd::STimerTable& game, srmd::STimerTable& out) = 0;
	// Dictionary ids of the font and texture of the take's overlays (crosshair: of the distance text); FALSE: it has none.
	virtual BOOL OverlayFont (BOOL crosshair, u32& font, u32& texture) = 0;
	// For a FINISH or TIMER_RESET mark at mark_t_us: where the RTA that the run ends with was taken (zero + RTA); ~0: none.
	virtual u64  OverlayTakenUs(u64 mark_t_us) = 0;
	virtual BOOL OverlaySize (u32& width, u32& height) = 0;		// the recorded picture of HEAD; after Open
protected: ~ISrmDemoReader() {}
};
ENGINE_API ISrmDemoReader* SRMDemoReaderCreate();

#endif
