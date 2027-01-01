#pragma once

// Passes of a render job over a finished picture, and the seam for later effects and a ray tracing pass
// (design I.11).
//
// Direct3D 9 only: no engine header, no precompiled header, no allocation. Main thread only. The device is always the one
// that was given to Create or Init; nothing here holds a reference to it.
//
// One sub-frame of a job, inside ISrmVbbClient::OnVbbScene (SrmVirtualBB.h). With no pass registered Run gives back what it
// got, so the line costs nothing:
//
//   (at the start: the passes are registered before accum.Create, which gets AccumLeast(passes, ...). Without it slot P2 of a
//   job with one sub-frame would get the 8 bit picture in place of the sum)
//   quad.Begin();
//   accum.Add(passes.Run(SRM_PASS_SUBFRAME, ctx, colour), first);
//   if (accum.Full()) {
//       accum.Resolve(passes.Run(SRM_PASS_SUM, ctx, accum.Sum()));          without the gamma table
//       (quad.End, RCache.OnFrameEnd; the 2D list over accum.ResultSurface(); RCache.OnFrameEnd; quad.Begin)
//       accum.Finish();                                                       the table, over the 2D list too
//       (quad.End, RCache.OnFrameEnd; RCache.set_RT(accum.FinalSurface()), the TAS mark; RCache.OnFrameEnd; quad.Begin)
//       pack.Run(passes.Run(SRM_PASS_PICTURE, ctx, accum.Final()), target);
//   }
//   quad.End();
//   RCache.OnFrameEnd();  RCache.set_RT(HW.pBaseRT);  RCache.set_ZB(HW.pBaseZB);      RCache caches what the passes changed

#include <d3d9.h>

namespace srmd
{

typedef char SrmPassError[256];

// ---- the seam ----------------------------------------------------------------------------------------------------

struct SSrmPassLight;			// defined by the first package that fills the list
struct ISrmSceneGeometry;		// triangles of the scene for ray tracing; none in version 1

enum ESrmPassSlot
{
	SRM_PASS_SUBFRAME,			// P1: the world of one sub-frame, 8 bit, before it is added up. Depth, position and normal belong to it
	SRM_PASS_SUM,				// P2: once per output frame, the sum in linear light (floating point), before gamma.
								// It holds (code / 255)^2.2, the mean over the sub-frames; that is not the sRGB curve
	SRM_PASS_PICTURE,			// P3: the finished 8 bit picture, after its 2D list and the gamma table (and the mark)
	SRM_PASS_SLOTS
};

struct SSrmPassContext
{
	IDirect3DTexture9*	colour_in;				// set by CSrmFramePasses: read this one and write every pixel of the other
	IDirect3DSurface9*	colour_out;
	IDirect3DTexture9*	depth;					// INTZ; NULL when the card has none
	IDirect3DTexture9*	position;				// R2 "$user$position", in view space; NULL on R1
	IDirect3DTexture9*	normal;					// R2 "$user$normal"; NULL on R1
	IDirect3DTexture9*	exposure;				// one texel, the factor that R2 multiplied the picture with. NULL in version 1: the
												// renderer swaps two targets by a count of its own and tells nobody which is the last
	D3DMATRIX			view, projection;		// of this sub-frame, for row vectors
	D3DMATRIX			previous_view, previous_projection;		// of the sub-frame before; after a cut the same as above
	float				jitter_x, jitter_y;		// shift of the projection in pixels; 0 = none
	unsigned __int64	film_us;				// time in the film, not in the demo
	unsigned			subframe, subframes;	// k of N; in P2 and P3 the last one
	unsigned			seed;					// the same for the same sub-frame of the same job
	const SSrmPassLight* lights;				// NULL, 0 in version 1
	unsigned			light_count;
	ISrmSceneGeometry*	geometry;				// NULL in version 1
};

// A pass sets every state it needs and unbinds the textures it bound; the job puts the engine's states back afterwards.
struct ISrmFramePass
{
	virtual bool	Init	(IDirect3DDevice9* device, unsigned w, unsigned h) = 0;
	virtual bool	Run		(const SSrmPassContext& context) = 0;				// false: the job stops with an error
	virtual void	Release	() = 0;												// before a device reset and at the job's end; also after a failed Init
protected:
	~ISrmFramePass() {}
};

// The registered passes by slot, run in the order of Add. Has targets of its own only for slots that are used.
class CSrmFramePasses
{
public:
						CSrmFramePasses	();

	bool				Add			(ESrmPassSlot slot, ISrmFramePass* pass);	// before Init; false: the slot is full
	bool				Any			(ESrmPassSlot slot) const	{ return m_count[slot] != 0; }
	// picture: format of the pair's colour. sum: format of the accumulation (CSrmAccum::SumFormat).
	bool				Init		(IDirect3DDevice9* device, unsigned w, unsigned h, D3DFORMAT picture, D3DFORMAT sum, SrmPassError& error);
	void				Release		();			// the passes stay registered
	void				Clear		();			// Release, and forgets them
	// The picture after all passes of the slot; colour itself when there is none, NULL when a pass failed.
	IDirect3DTexture9*	Run			(ESrmPassSlot slot, SSrmPassContext& context, IDirect3DTexture9* colour);

private:
	enum				{ kMax = 4 };
	ISrmFramePass*		m_pass[SRM_PASS_SLOTS][kMax];
	unsigned			m_count[SRM_PASS_SLOTS];
	IDirect3DTexture9*	m_texture[SRM_PASS_SLOTS][2];
	IDirect3DSurface9*	m_surface[SRM_PASS_SLOTS][2];
};

// ---- tools of the passes -------------------------------------------------------------------------------------------

// A texture that can be drawn into.
bool					SrmCreateTarget	(IDirect3DDevice9* device, unsigned w, unsigned h, D3DFORMAT format, IDirect3DTexture9** texture, IDirect3DSurface9** surface);

// Draws one pixel shader (ps_3_0) over a rectangle and leaves the device as it was.
class CSrmQuad
{
public:
							CSrmQuad	();

	bool					Create		(IDirect3DDevice9* device, SrmPassError& error);
	void					Release		();
	IDirect3DDevice9*		Device		() const	{ return m_device; }

	// Compiled from a string in the binary; NULL and the reason in error when that fails.
	IDirect3DPixelShader9*	Shader		(const char* source, const char* entry, SrmPassError& error) const;

	// Around one or more passes. The device is PUREDEVICE: only a state block can keep its states.
	bool					Begin		();
	// Every state as before; the targets are not a state, the caller binds them again.
	void					End			();

	struct SDraw
	{
		IDirect3DPixelShader9*	shader;
		IDirect3DTexture9*		source;				// sampler 0, point filter
		unsigned				source_w, source_h;
		IDirect3DTexture9*		table;				// sampler 1, point filter, or NULL
		IDirect3DSurface9*		target;
		unsigned				x, y, w, h;			// part of the target
		float					factor;
		bool					add;				// target += result; else target = result
	};
	// The shader gets TEXCOORD0 = the pixel's centre in the part (0.5, 0.5 for the first one), c0.xy = 1 / source size and
	// c1.x = factor.
	bool					Draw		(const SDraw& draw);

private:
	IDirect3DDevice9*		m_device;
	IDirect3DVertexShader9*	m_vertex;
	IDirect3DStateBlock9*	m_state;
};

} // namespace srmd

// The part of the context that comes from the engine (dev/SrmPassContext.cpp, exe only): depth, position, normal and the
// matrices, the previous ones from the call before. Once per sub-frame, inside OnVbbScene. cut: no sub-frame before this one
// belongs to the same shot. The rest of the context is zeroed and is the job's to fill.
void					SRMPassContextFill	(srmd::SSrmPassContext& context, bool cut);
