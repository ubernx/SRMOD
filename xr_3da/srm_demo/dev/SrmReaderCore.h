#pragma once

// Reader core of a .srdm file (design C.7.10, E.7, E.8, E.11, E.12,
// G.4): what the browser, the player and the editor ask of a demo, and the groups and blocks that the interval decoder
// (SrmReaderInterval) reads. The engine side (SrmReaderFront.cpp) wraps both into ISrmDemoReader.
//
// A demo is hostile input. Every length and count passes the limits of E.12 before it is used, nothing is allocated
// from a count that was not checked, and the reader never holds more than 256 MiB: the core's share is what the two
// cached intervals and one that is being decoded leave (kIntervalMemory). Records of the unsealed tail that
// are later than last_seal_us + 1.5 s are not used by any query and are counted in tail_dropped (E.11).
//
// Pure: standard library only, nothing throws. An object belongs to one thread at a time: Index and Check run on a
// worker thread while nobody else calls the object.
//
// Query times are file time except for Presentation cues. The pace map W of a lockstep take (SrmPaceMap.h) is built by Index (and by
// Check through Index) and given by Pace(); the engine side maps every time it hands out through it. The decoded
// interval maps its own times (IIntervalSource::PaceMap).

#include "../format/SrmContainer.h"
#include "../format/SrmIndex.h"
#include "../format/SrmRecordsWorld.h"
#include "SrmOverlayTrack.h"
#include "SrmPaceMap.h"
#include "SrmPresentation.h"
#include "SrmReaderInterval.h"

namespace srmd {

// Results of Open and Index; the numbers are those of SRM_OPEN_* (C.7.10).
enum { RO_OK = 0, RO_IO = 1, RO_NOT_SRDM = 2, RO_VERSION = 3, RO_LIMIT = 4 };

// The core also leaves room for the overlay track (SrmOverlayTrack.h).
enum { kReaderMemory = (256u << 20) - 3 * uint32_t(kIntervalMemory) - uint32_t(kOverlayMemory), kTailUs = 1500000 };
enum { kReaderFonts = 64, kReaderVideos = 8 };	// the recorder writes a font once and at most 8 videos per list

// Where the time line came from.
enum EReaderSource { RS_NONE = 0, RS_INDEX = 1, RS_SCAN = 2 };

struct SReaderInfo
{
	// The fields of SSrmDemoInfo (C.7.10).
	uint8_t take_id[16];
	uint32_t ordinal;
	uint64_t length_us;
	uint64_t file_bytes;
	uint32_t checked;			// 0: Check has not run; the fields below then come from an unchecked INDEX or the scan
	uint32_t state;				// ST_* of SrmStructure.h; before Check: ST_CLOSED when the file has INDEX, END and trailer
	uint32_t end_reason;
	uint64_t last_seal_us;
	uint32_t tail_blocks;
	uint32_t flavour;
	uint64_t features;
	uint32_t head_signature;	// meaningful only when checked
	char build[64];				// "<branch> <first 12 digits of the commit> <config>" of HEAD tag 2
	char first_level[64];		// after Index
	char recorded_utc[24];		// "yyyy-mm-dd hh:mm:ss UTC" of HEAD tag 6
	uint64_t run_rta_us;
	uint32_t run_state;
	uint32_t fullscreen;		// HEAD tag 11: only then the gamma ramp acted on the player's picture
	float gamma, brightness, contrast;	// as Device.Gamma held them; 1, 1, 1 when the file has no good numbers

	// Beyond C.7.10.
	uint32_t source;			// EReaderSource
	uint32_t playable;			// 0: HEAD or a FRAME block is newer than this reader (E.11): no picture, no g(t)
	uint32_t tail_dropped;		// tail blocks and records later than last_seal_us + 1.5 s
	uint32_t skipped;			// damaged blocks, and blocks and records that were refused
	uint32_t pace_dropped;		// 1: the take has lockstep, but its W did not fit the reader's memory: file time is shown
};

struct SReaderSegment { uint32_t kind, epoch; uint64_t t0_us, t1_us; char level[64]; char save[64]; };
struct SReaderMark { uint64_t t_us; uint32_t kind, arg, unsealed; char text[96]; };
struct SReaderCam
{
	uint64_t t_us;
	float pos[3];
	float rot[4];				// x, y, z, w
	float fov, aspect, znear, zfar;
	uint32_t flags;				// ECamFlag of the sample at or before t
	float hud[3];				// what the first person model moves by in the space of this camera (CAM TURN), metres
};

// Which turn of a tool's view (E.6a CAM TURN) the camera shows: the one that was drawn, none (the game's own camera), or the
// tool's view whether it was drawn or not. A sample without a TURN has none either way.
enum ECamTurnShown { CTS_DRAWN = 0, CTS_NONE = 1, CTS_VIEW = 2 };

// A film on a sprite of the 2D list (UI2D VIDEO): the texture and the video time the engine gave it.
struct SReaderVideo { uint32_t texture; uint32_t time_ms; };

class CReaderCore : public IIntervalSource, public IOverlayNames
{
public:
	CReaderCore();
	~CReaderCore();

	// Prologue, HEAD and, when the file ends in a trailer, INDEX and END. Fast: for the browser. 'in' must live until
	// Close. RO_VERSION: the container or HEAD is newer; Info and Check still work, nothing plays.
	uint32_t Open(ISrmByteSource& in);
	// Worker thread. Builds the time line from the file's INDEX, or by a scan of a file without one. RO_IO also after a
	// cancel (any value but 0); RO_LIMIT when the file needs more than the reader's memory.
	uint32_t Index(volatile long* cancel, volatile long* percent);
	// Worker thread. CheckStructure (P01d). After a result other than ST_CLOSED a time line from the file's INDEX is
	// thrown away and the file is scanned: a reader never uses an INDEX that is not proven.
	uint32_t Check(volatile long* cancel, volatile long* percent);

	void Info(SReaderInfo& out) const { out = m_info; }
	// What an overlay track needs of HEAD, after Open. False: the file has no readable HEAD, or nothing of it plays.
	bool OverlayHead(SOverlayHead& out) const { out = m_overlay_head; return m_info.playable && out.frequency; }

	uint32_t SegmentCount() const { return m_seg_count; }
	bool Segment(uint32_t i, SReaderSegment& out) const;		// false: no such segment, out is zero
	uint32_t MarkCount() const { return m_mark_count; }
	bool Mark(uint32_t i, SReaderMark& out) const;

	// NULL for an unknown id (*kind 0) and for an entry whose name is outside the character set of its kind (*kind is
	// that kind): it exists but resolves to nothing. kind may be NULL.
	const char* DictString(uint32_t id, uint32_t* kind) const override;

	// g(t), the recorded engine time in microseconds (G.4): linear between the F records, the value of the nearest
	// one outside them, and held across a restart of dwTimeGlobal. 0 without frames.
	// Optional frame_dt: the recorded fTimeDelta of the frame containing t, in seconds.
	int64_t GlobalUs(uint64_t t_us, float* frame_dt = nullptr);
	// The camera at t: position, fov, aspect and planes linear, orientation by slerp; the earlier sample holds across
	// a cut and up to the end of the segment. False before the first sample and outside a level segment; a sequence over a
	// level (its segment names the level) counts as one. turn: ECamTurnShown; each sample is turned first, then the two are
	// interpolated.
	bool Camera(uint64_t t_us, SReaderCam& out, uint32_t turn = CTS_DRAWN);
	// The widest span about t, at most reach (held to a second) to each side, in which Camera answers and no cut lies: a
	// kernel over the camera stays inside it. A cut belongs to the span behind it. False, and t to t, where Camera is.
	bool CameraSpan(uint64_t t_us, uint64_t reach_us, uint64_t& t0_us, uint64_t& t1_us);
	// The last complete 2D list at or before t; valid until the next call of List2D, Index, Check or Close.
	bool List2D(uint64_t t_us, S2DList& out);
	// The time of the first LIST record in [t0, t1) whose list holds a command of one of 'groups' (bit n: group n): when the
	// recorded game presented a picture of those there. UINT64_MAX: none. Reads the 2D blocks from the key group at or before
	// t0; the position of List2D stays.
	uint64_t FirstList(uint64_t t0_us, uint64_t t1_us, uint32_t groups);
	// The films of the list that the last List2D call gave. Returns their count, at most kReaderVideos.
	uint32_t Videos(SReaderVideo out[kReaderVideos]) const;
	// The time of the record that completed the list the last List2D call gave (at or before the t asked for).
	uint64_t List2DTime() const { return m_2d_list_t; }
	// The DICT FONT record of a font. False: none, or its texture is no texture of the dictionary. 'out' points into the
	// core and is valid until the next call of Index, Check or Close.
	bool Font(uint32_t dict_font, SDictFontView& out) const;
	// W of the time line: the identity unless the take has the lockstep feature. Valid until the next Index, Check or Close.
	const CPaceMap& Pace() const { return m_pace; }
	// Worker thread, after Index. Cues carry paced time.
	void Presentation(IPresentationSink& sink, volatile long* cancel);

	// IIntervalSource: the groups of the time line and their blocks without SEAL, for the interval decoder. A damaged
	// place in front of a block counts as a block that BlockHead does not know. BlockPayload has a buffer of its own, so
	// its payload outlives calls of FrameGlobalMs.
	uint32_t Groups() override { return m_info.playable ? m_ngrp : 0; }
	bool Group(uint32_t g, SIvGroup& out) override;
	bool BlockHead(uint32_t g, uint32_t i, SIvBlock& head) override;
	bool BlockPayload(uint32_t g, uint32_t i, const uint8_t*& payload, uint32_t& n) override;
	uint64_t CutUs() override;
	int64_t FrameGlobalMs(uint64_t t_us) override;
	uint32_t DictKind(uint32_t id) override { return id && id <= m_dict_n ? m_dict[id].kind : 0; }
	const CPaceMap* PaceMap() override { return m_pace.IsIdentity() ? nullptr : &m_pace; }

	void Close();

private:
	CReaderCore(const CReaderCore&);
	CReaderCore& operator=(const CReaderCore&);

	struct SBlk { uint64_t offset, t_us; uint8_t type, version, mark, flags; };	// mark: MK_* bits; flags: of the header
	// t_us: of its first block, as INDEX has it. start_us: of its earliest one. The first block is often a DICT or an EVT block
	// whose first record came up to a second after the group began.
	struct SGrp { uint64_t t_us, start_us; uint32_t first, count, epoch; uint16_t flags, streams; };
	struct SDictSlot { uint32_t at, n; uint8_t kind, ok; };
	struct SFont { uint32_t id, at, n; };						// its record in m_font_rec
	struct SPt { uint64_t t_us; uint32_t tg, dt_bits; };
	struct SCamPt { uint64_t t_us; SCamRec c; SCamTurn turn; };		// turn: of the TURN that follows the C, else all 0
	struct SGroupCache { uint32_t group; SPt* f; uint32_t nf, f_cap; SCamPt* c; uint32_t nc, c_cap; };
	struct SPending;
	class CProgress;

	enum { MK_DAMAGE_BEFORE = 1, MK_TAIL = 2 };
	enum { kCacheGroups = 4, kSearchGroups = 8, kSpanReachUs = 1000000 };

	// Memory
	bool Grow(void*& p, uint32_t& cap, uint64_t need, size_t item);
	void Free(void*& p, uint32_t& cap, size_t item);
	bool Raw(uint32_t n);

	// Open
	void ReadHead(const uint8_t* p, size_t n);
	bool TryIndexAtEnd();
	void Reset();
	void DropTimeLine();

	// Index
	uint32_t FromIndex(volatile long* cancel, volatile long* percent);
	uint32_t Scan(volatile long* cancel, volatile long* percent);
	bool AddBlock(uint64_t offset, const SBlockHeader& h, uint8_t mark);
	uint32_t TimeLine();
	bool LoadDict();
	void Summarise();
	uint32_t BuildPace(volatile long* cancel);

	// Blocks
	bool ReadBlock(uint32_t index, uint8_t*& payload, uint32_t& n);
	bool InCut(uint32_t block, uint64_t t_us) const;
	uint32_t GroupAt(uint64_t t_us) const;
	uint32_t BlockOf(uint32_t group, uint32_t i) const;			// index into m_blk, kNone for a damaged place
	uint32_t BlockAt(uint64_t offset) const;
	const SGroupCache* Decoded(uint32_t group);
	bool SegmentAt(uint64_t t_us, SIndexSegment& out) const;
	void Name(uint32_t id, char* out, size_t cap) const;

	ISrmByteSource* m_in;
	uint64_t m_size;
	CBlockScanner m_scan;
	CInflater m_z;
	SPrologue m_prologue;
	uint64_t m_frequency;
	SOverlayHead m_overlay_head;
	SReaderInfo m_info;
	uint64_t m_memory;
	bool m_index_at_end;		// INDEX, END and trailer stand at the end; m_view holds that INDEX
	uint64_t m_index_offset;
	uint64_t m_cut_from, m_cut;	// tail records in [m_cut_from, m_cut] are used (E.11)

	uint8_t* m_index;			// INDEX payload, from the file or from the scan
	uint32_t m_index_cap;
	CIndexView m_view;
	bool m_have_view;

	SBlk* m_blk; uint32_t m_nblk, m_blk_cap;
	SGrp* m_grp; uint32_t m_ngrp, m_grp_cap;
	uint32_t* m_segs; uint32_t m_seg_count, m_seg_cap;		// indices of usable segments of m_view
	uint32_t* m_marks; uint32_t m_mark_count, m_mark_cap;
	SDictSlot* m_dict; uint32_t m_dict_n, m_dict_cap;		// by id; 0 is unused
	char* m_text; uint32_t m_text_n, m_text_cap;
	SFont m_font[kReaderFonts]; uint32_t m_fonts;
	uint8_t* m_font_rec; uint32_t m_font_rec_n, m_font_rec_cap;
	uint8_t* m_iv; uint32_t m_iv_cap;						// the payload given to the interval decoder
	uint8_t* m_raw; uint32_t m_raw_cap;						// one inflated payload

	SGroupCache m_cache[kCacheGroups];
	uint32_t m_cache_next;

	// The 2D list: where the slot table stands.
	C2DListState m_2d;
	bool m_2d_valid, m_2d_have;
	uint32_t m_2d_key, m_2d_group, m_2d_block, m_2d_rec;
	uint64_t m_2d_t, m_2d_list_t;
	uint8_t* m_2d_buf; uint32_t m_2d_cap, m_2d_n, m_2d_buf_block;
	SReaderVideo m_video[kReaderVideos]; uint32_t m_videos;	// of the last LIST record

	CPaceMap m_pace;										// its knots count in m_memory
};

}	// namespace srmd
