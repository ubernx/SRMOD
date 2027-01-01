#pragma once

// The 2D list of the recorder (design D.4, D.5, E.6, E.6a UI2D and
// DICT FONT): the pure half of the 2D sink and the UI2D encoder.
//
// Main thread (inside every 2D draw of the game): C2DListBuilder collects the commands of one presented frame in one
// buffer of 512 KiB and gives them to the ring in one push at the present. It merges text flushes that continue each
// other on one line, leaves out the console group unless asked, masks the text of edit controls and cuts at the
// limits of the format. CBlenderMap knows the blender of a shader, C2DRate decides which frames are logged.
//
// Writer thread: C2DEncoder turns the lists into UI2D records through C2DListState (slots per group, the run table
// of E.6a), resolves texture and font names through the dictionary and writes DICT FONT once per font, before its
// first text.
//
// Pure: standard library types only, nothing throws. Memory comes from malloc, once per process.

#include "../rec/SrmWriter.h"
#include "../rec/SrmEncEvidence.h"
#include "../format/SrmRecordsWorld.h"

namespace srmd {

// ---------------------------------------------------------------------------------------------
// Ring facts of the range RT_UI2D
// ---------------------------------------------------------------------------------------------

enum E2DFact
{
	UF_LIST = RT_UI2D + 1,		// SFact2DList and what follows it, see there
	UF_FONT						// SFact2DFont + name + texture name
};

enum
{
	k2DListBuffer = 512 << 10,	// the sink's buffer for one list (D.3)
	k2DTextures = 256,			// different textures in one list
	k2DVideos = 8,				// video textures in one list
	k2DBytes = 160 << 10,		// texts and texture names of one list
	k2DHeadRoom = 64 << 10,		// header and commands (1024 x 56 bytes)
	k2DTableRoom = k2DTextures * 8 + k2DVideos * 8,
	k2DVertices = (k2DListBuffer - k2DHeadRoom - k2DTableRoom - k2DBytes) / 20,	// of one list
	k2DFonts = 64,				// fonts that the sink and the encoder know at once
	k2DMaxText = 127,			// bytes of one text
	k2DGroupConsole = 15,
	k2DGroupOther = 16			// a command before the first Group of a list, or with a group out of range
};

// Payload of UF_LIST, in this order: SFact2DList, count x SFact2DCmd, texture_count x SFact2DName,
// video_count x SFact2DVideo, vertex_count x S2DVertex, 'bytes' bytes (texts and texture names).
struct SFact2DList
{
	uint16_t width, height;		// of the back buffer
	uint8_t kind, pad8;			// 0 frame, 1 LoadDraw, 2 load screen pump
	uint16_t refused;			// shaders that the full blender map refused since the list before: NOTE 1
	uint32_t count, vertex_count, texture_count, video_count, bytes;
	uint32_t cut;				// commands that the builder left out (limits): NOTE 5
};
struct SFact2DCmd
{
	uint8_t prim, group, blender, align;
	uint8_t flags, has_scissor;	// flags: F2D_VERTEX_COLOURS, F2D_MASKED
	uint16_t texture;			// 1 + index into the texture table, 0: none
	uint32_t font;				// serial of a UF_FONT of this take, 0: none
	uint32_t colour;
	uint32_t first_vertex, vertex_count;
	int32_t scissor[4];
	float text_height, text_scale;
	uint32_t text_at, text_len;	// in the bytes
};
struct SFact2DName { uint32_t at, len; };
struct SFact2DVideo { uint32_t texture; uint32_t time_ms; };	// texture as in SFact2DCmd

// Payload of UF_FONT: this struct, then name_len bytes of the font name and texture_len bytes of the texture name.
// The serial rises per take from 1 and is never given twice in a take; the sink sends a font again after a new epoch.
struct SFact2DFont
{
	uint32_t serial;
	uint16_t texture_width, texture_height;
	float line_height, interval_x, interval_y;	// texels; the font's vInterval
	uint16_t count, name_len, texture_len, pad;
	SFontGlyph glyph[kMaxGlyphs];
};

// ---------------------------------------------------------------------------------------------
// Main thread
// ---------------------------------------------------------------------------------------------

// The blender id of E.6 for a shader name: hud\default 0, hud\cursor 1, hud\movie 2, font 3, editor\wire 4,
// hud\fog_of_war 5, anything else and NULL B2D_OTHER. Case and the kind of slash do not matter.
uint8_t BlenderOf(const char* name);

// Shader pointer to blender id. Every shader that the resource manager hands out passes Set (hook 32), also when it
// is an old one; a shader that is not one of the six removes the entry at its address. So an address that a new
// shader reuses never keeps the blender of the old one, and nothing has to be cleared.
class CBlenderMap
{
public:
	CBlenderMap() { Clear(); }
	void Clear();
	void Set(const void* shader, const char* blender_name);
	uint8_t Get(const void* shader) const;		// B2D_OTHER when unknown
	uint32_t Size() const { return m_used; }
	uint32_t Refused() const { return m_refused; }	// shaders of the six that found no room

private:
	enum { kSlots = 4096, kMost = kSlots / 4 * 3 };	// a power of two; at most 3/4 of it used or removed
	struct SSlot { const void* key; uint8_t id; uint8_t state; };	// state 0 empty, 1 used, 2 removed
	uint32_t Home(const void* key) const;
	void Insert(const void* key, uint8_t id);	// into an empty slot; the key is not there
	void Compact();								// drops the removed ones
	SSlot m_slot[kSlots];
	SSlot m_keep[kMost];
	uint32_t m_used, m_dead, m_refused;
};

// Which presented frames are logged: at most hz per second on average (D.4), decided at a present for the frame
// that follows it. hz is limited to 10 to 240.
class C2DRate
{
public:
	void Reset() { m_gate.Reset(); }
	bool Next(uint64_t now_qpc, uint64_t qpc_frequency, int hz);

private:
	CRateGate m_gate;
};

// The commands of one presented frame. Begin starts a list, the draw calls add to it, Finish gives the payload of
// UF_LIST. A call that would go over a limit (1024 commands, 256 runs, the vertices and bytes of the buffer, the
// textures and videos of a list) leaves the command out and counts it in SFact2DList::cut.
class C2DListBuilder
{
public:
	C2DListBuilder();
	~C2DListBuilder();
	C2DListBuilder(const C2DListBuilder&) = delete;
	C2DListBuilder& operator=(const C2DListBuilder&) = delete;

	bool Init();				// allocates the buffer once; false: no memory, every call then does nothing
	// A new list: group 16, no scissor, no mask. console: group 15 is recorded too (srm_demos_record_console).
	void Begin(bool console);

	void Group(uint32_t group);				// holds until changed inside the list; out of range: 16
	void Scissor(const int32_t* ltrb_or_null);	// left, top, right, bottom in pixels
	void TextMask(bool on);
	// True while commands are left out anyway (console group without the console): skip the work before a call.
	bool Skipping() const { return m_skip; }

	// The list's index of a texture (1 + its place in the table), found by key; the name is copied the first time.
	// 0: no key, or the table is full (the command then draws without a texture and is not counted).
	uint16_t Texture(const void* key, const char* name);

	void Quad(uint8_t blender, uint16_t texture, const S2DVertex& left_top, const S2DVertex& right_bottom, uint32_t colour);
	void QuadRot(uint8_t blender, uint16_t texture, const S2DVertex corner[4]);
	// glyph_xyz: the font's table of 256 x { u, v, width } in texels (CGameFont::TCMap). It and interval_x give the
	// end of the text, so that a text that starts there on the same line in the same font, colour, height and scale
	// joins this one (the speedometer and the timer draw one character per call). Only left-aligned texts join.
	void Text(uint32_t font, uint16_t texture, float x, float y, float height, float scale, uint32_t colour,
	          uint32_t align, const char* text, const float* glyph_xyz, float interval_x);
	void Tris(uint8_t blender, uint16_t texture, const S2DVertex* v, uint32_t count);	// 3 per triangle
	void Lines(uint8_t blender, const S2DVertex* v, uint32_t count);					// 2 per line
	void Video(uint16_t texture, uint32_t time_ms);
	void Cut(uint32_t n) { m_cut += n; }		// commands that the caller had to leave out
	// Shaders that CBlenderMap refused since the last list that reached the ring; they draw as B2D_OTHER. The list
	// carries at most 65535 of them.
	void Refused(uint32_t n) { m_refused = n; }

	// The payload of UF_LIST; valid until the next Begin. Null without memory.
	const uint8_t* Finish(uint16_t width, uint16_t height, uint8_t kind, uint32_t& size);

	uint32_t Count() const { return m_count; }
	uint32_t Cuts() const { return m_cut; }

private:
	SFact2DCmd* NewCmd(uint8_t prim, uint8_t blender, uint16_t texture, uint32_t vertices, uint32_t bytes);
	void Chunks(uint8_t prim, uint8_t blender, uint16_t texture, const S2DVertex* v, uint32_t count, uint32_t step,
	            uint32_t most);

	uint8_t* m_buf;
	SFact2DCmd* m_cmd;
	SFact2DName* m_tex;
	SFact2DVideo* m_video;
	S2DVertex* m_vtx;
	char* m_bytes;
	const void* m_tex_key[k2DTextures];
	uint32_t m_count, m_tex_count, m_video_count, m_vtx_count, m_byte_count, m_cut, m_runs;
	uint32_t m_refused;
	uint32_t m_group;
	bool m_console, m_skip, m_mask, m_scissor_on;
	bool m_done;				// Finish moved the parts together: nothing more until Begin
	uint32_t m_finished_size;
	int32_t m_scissor[4];
	// The text that a next one may join: index of the last command if it is such a text, else ~0.
	uint32_t m_join;
	float m_join_end;			// where it ends in x
};

// ---------------------------------------------------------------------------------------------
// Writer thread
// ---------------------------------------------------------------------------------------------

class C2DEncoder : public ISrmStreamEncoder
{
public:
	C2DEncoder();
	~C2DEncoder();
	C2DEncoder(const C2DEncoder&) = delete;
	C2DEncoder& operator=(const C2DEncoder&) = delete;

	void TakeStart(CGroupOut& out) override;
	void Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out) override;
	void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) override {}
	void Key(uint64_t t_us, CGroupOut& out) override;
	void Epoch(uint32_t epoch, CGroupOut& out) override;
	void Idle(uint64_t t_us, CGroupOut& out) override;
	void TakeEnd(CGroupOut&) override {}

	// For the tests.
	uint32_t Lists() const { return m_lists; }			// lists written since TakeStart (Key included)
	uint32_t FontsWritten() const { return m_written_count; }

private:
	struct SFont
	{
		uint32_t serial, font, texture, hash;
		SDictFont record;		// items point at glyph
		SFontGlyph glyph[kMaxGlyphs];
		uint32_t age;
	};
	struct SWritten { uint32_t font, hash; };

	bool Memory();
	void FontFact(const SFact2DFont& f, const char* name, const char* texture, uint64_t t_us, CGroupOut& out);
	uint32_t FontOf(uint32_t serial, uint64_t t_us, CGroupOut& out);	// dict id; writes FONT first; 0: none
	bool Written(uint32_t font, uint32_t hash, bool& other_table) const;
	void List(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void Emit(const S2DList& list, bool full, uint64_t t_us, CGroupOut& out);
	float Finite(float v);

	C2DListState m_state;
	bool m_have;				// m_state holds a list that the file has too
	S2DCmd* m_cmd;
	S2DVertex* m_vtx;
	uint8_t* m_out;
	uint32_t* m_tex_id;
	SFont* m_font;
	uint32_t m_font_count, m_font_age, m_last_font;
	SWritten m_written[256];
	uint32_t m_written_count;
	uint32_t m_cut, m_replaced, m_lists;
};

}	// namespace srmd
