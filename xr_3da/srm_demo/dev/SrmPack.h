#pragma once

// BGRA to NV12 on the card for a render job: BT.709, limited range, each chroma sample the mean of its 2x2 block
// (design I.7). Direct3D 9 only, as SrmFramePass.h.
//
// The target is A8R8G8B8, PackTexelsPerRow(w) wide and h * 3 / 2 high: the rows of luma, below them the rows of chroma. Its
// bytes, read back, are one whole NV12 picture whose stride is the pitch of the surface, as CSrmEncClient::Video takes it.
//
// The shader counts in whole numbers with the factors of BgraToNv12 (SrmColour.cpp); every step fits into the 24 bits of a
// float, so the bytes are those of BgraToNv12 without its gamma table (srm_frame_pass_test). Whoever changes the factors
// there changes them here.

#include "SrmFramePass.h"

namespace srmd
{

// Size of the target; false when the picture cannot be packed (width a multiple of 4, height of 2).
bool	PackTargetSize	(unsigned w, unsigned h, unsigned& texels, unsigned& rows);

class CSrmPack
{
public:
							CSrmPack	();

	bool					Create		(CSrmQuad& quad, unsigned w, unsigned h, SrmPassError& error);
	void					Release		();
	bool					Run			(IDirect3DTexture9* colour, IDirect3DSurface9* target);		// between quad.Begin and quad.End

private:
	CSrmQuad*				m_quad;
	unsigned				m_w, m_h, m_texels;
	IDirect3DPixelShader9	*m_luma, *m_chroma;
};

} // namespace srmd
