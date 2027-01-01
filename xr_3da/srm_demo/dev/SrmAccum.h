#pragma once

// Motion blur of a render job: the sub-frames of one output frame are added up in linear light and turned into an 8 bit
// picture; the gamma table comes last, over the 2D list as well (design
// I.4, I.7).
//
// Direct3D 9 only, as SrmFramePass.h. With one sub-frame nothing is added up: the resolve reads the picture itself.
//
// FP32 is exact. FP16 is the choice for a card that cannot blend FP32, or has no room for it with up to 8 sub-frames (from 9 on
// FP16 takes as much memory, so there a sum that does not fit is refused): some cards round down when they
// blend, and after 64 additions the picture would be up to 5 levels too dark (spike S2). Groups of 8 that are added up
// themselves keep it within one level.

#include "SrmFramePass.h"

namespace srmd
{

const unsigned	kAccumGroup		= 8;

enum EAccumMode { ACCUM_DIRECT, ACCUM_FP32, ACCUM_FP16 };		// DIRECT: no sum

// What happens with sub-frame k of n. The picture goes into the group target when there are groups, else into the sum.
struct SAccumStep
{
	float	weight;				// of this picture
	bool	first;				// it replaces what is in the target
	bool	flush;				// the group is full: add it to the sum
	float	flush_weight;
	bool	flush_first;		// it replaces the sum
};
inline bool		AccumGrouped	(unsigned n, EAccumMode mode)	{ return mode == ACCUM_FP16 && n > kAccumGroup; }
SAccumStep		AccumStep		(unsigned n, unsigned k, bool grouped);

// least of CSrmAccum::Create for the passes of a job, which are registered before: a pass of slot P2 works on linear light, so
// it needs a sum even with one sub-frame. fp16: sums in FP16 also where the card could do FP32.
inline EAccumMode AccumLeast(const CSrmFramePasses& passes, bool fp16)
{
	return fp16 ? ACCUM_FP16 : passes.Any(SRM_PASS_SUM) ? ACCUM_FP32 : ACCUM_DIRECT;
}

class CSrmAccum
{
public:
						CSrmAccum	();

	// picture: format of the pair's colour and of the result. table: rows red, green, blue as from GammaLut, NULL = neutral.
	// least: from AccumLeast. ACCUM_FP32 asks for a sum even with one sub-frame (a pass of slot P2 needs one), ACCUM_FP16 for FP16 as well
	// (tests); ACCUM_DIRECT leaves the choice here. false: error says why, and nothing is left.
	bool				Create		(CSrmQuad& quad, unsigned w, unsigned h, D3DFORMAT picture, unsigned subframes,
									 const unsigned char (*table)[256], EAccumMode least, SrmPassError& error);
	void				Release		();
	EAccumMode			Mode		() const	{ return m_mode; }
	D3DFORMAT			SumFormat	() const	{ return m_mode == ACCUM_FP32 ? D3DFMT_A32B32G32R32F : D3DFMT_A16B16G16R16F; }

	// All between quad.Begin and quad.End. first: SRM_FRAME_SUBFRAME_FIRST, a new output frame; one that was not finished
	// is dropped.
	bool				Add			(IDirect3DTexture9* colour, bool first);
	// How many sub-frames the next output frame has, at most the count given to Create: before the Add with first.
	bool				Count		(unsigned subframes);
	bool				Full		() const	{ return m_added == m_count && m_added; }
	IDirect3DTexture9*	Sum			() const	{ return m_mode == ACCUM_DIRECT ? m_direct : m_sum.texture; }		// until the next Add
	// Sum(), or what the passes of slot P2 made of it. The result has no table yet: each channel is the code that the table
	// is read at, so the identity table changes nothing.
	bool				Resolve		(IDirect3DTexture9* sum);
	// The result through the table into the final picture, after the 2D list was drawn onto the result. Nothing to do when
	// the table is the identity: then the final picture is the result.
	bool				Finish		();

	// The last resolved picture; it stays until the next Resolve.
	IDirect3DTexture9*	Result		() const	{ return m_result.texture; }
	IDirect3DSurface9*	ResultSurface	() const	{ return m_result.surface; }
	// The last finished picture; it stays until the next Finish.
	IDirect3DTexture9*	Final		() const	{ return m_final.texture ? m_final.texture : m_result.texture; }
	IDirect3DSurface9*	FinalSurface	() const	{ return m_final.surface ? m_final.surface : m_result.surface; }

private:
	struct STarget { IDirect3DTexture9* texture; IDirect3DSurface9* surface; };

	const char*			CreateSum	(unsigned final_mib);		// NULL, or why there is no sum in m_mode; final_mib: the final picture to leave room for
	bool				Draw		(IDirect3DPixelShader9* shader, IDirect3DTexture9* from, const STarget& to, float factor, bool first);

	CSrmQuad*			m_quad;
	unsigned			m_w, m_h, m_subframes, m_count, m_added;		// m_subframes: the most, m_count: of this output frame
	EAccumMode			m_mode;
	STarget				m_sum, m_group, m_result, m_final;		// m_final: only for a table that is not the identity
	IDirect3DTexture9*	m_table;
	IDirect3DTexture9*	m_direct;			// not ours
	enum				{ kAdd, kFlush, kResolve, kPlain, kDirect, kShaders };		// kDirect: the table pass
	IDirect3DPixelShader9* m_shader[kShaders];
};

} // namespace srmd
