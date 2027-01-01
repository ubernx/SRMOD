// NV12 on the card (SrmPack.h; design 2026-12-14-srm-demos, I.7). No engine header, no precompiled header.

#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string.h>

#include "SrmColour.h"
#include "SrmPack.h"

namespace srmd
{

namespace
{

// px gives 8 bit codes as whole numbers. Luma: (sum + 16.5 * 2^15) / 2^15. Chroma: (sum over four pixels + 2^16) / 2^17 + 128;
// the offset 128 is added last because the sum with it would need 25 bits.
// In memory a texel is blue, green, red, alpha: Y0 Y1 Y2 Y3 and U0 V0 U1 V1.
const char kPixel[] =
	"sampler s0:register(s0);float4 sz:register(c0);\n"
	"float3 px(float x,float y){return floor(tex2Dlod(s0,float4((x+.5)*sz.x,(y+.5)*sz.y,0,0)).rgb*255+.5);}\n"
	"float lum(float x,float y){return floor((dot(px(x,y),float3(5983,20127,2032))+540672)/32768);}\n"
	"float2 chr(float x,float y){float3 c=px(x,y)+px(x+1,y)+px(x,y+1)+px(x+1,y+1);\n"
	"return floor((float2(dot(c,float3(-3298,-11094,14392)),dot(c,float3(14392,-13072,-1320)))+65536)/131072)+128;}\n"
	"float4 luma(float2 t:TEXCOORD0):COLOR{float2 i=floor(t);i.x*=4;return float4(lum(i.x+2,i.y),lum(i.x+1,i.y),lum(i.x,i.y),lum(i.x+3,i.y))/255;}\n"
	"float4 chroma(float2 t:TEXCOORD0):COLOR{float2 i=floor(t)*float2(4,2);float2 p=chr(i.x,i.y),q=chr(i.x+2,i.y);return float4(q.x,p.y,p.x,q.y)/255;}\n";

} // namespace

bool PackTargetSize(unsigned w, unsigned h, unsigned& texels, unsigned& rows)
{
	if (w > (unsigned)kColourMaxSide || h > (unsigned)kColourMaxSide || w % 4 || !Nv12SizeOk((int)w, (int)h))
		return false;
	texels	= (unsigned)PackTexelsPerRow((int)w);
	rows	= h / 2 * 3;
	return true;
}

CSrmPack::CSrmPack() : m_quad(NULL), m_w(0), m_h(0), m_texels(0), m_luma(NULL), m_chroma(NULL)
{
}

bool CSrmPack::Create(CSrmQuad& quad, unsigned w, unsigned h, SrmPassError& error)
{
	Release();
	unsigned rows = 0;
	if (!quad.Device() || !PackTargetSize(w, h, m_texels, rows))
	{
		strcpy_s(error, "this size cannot be a video picture");
		return false;
	}
	m_quad	= &quad;
	m_w		= w;
	m_h		= h;
	if ((m_luma = quad.Shader(kPixel, "luma", error)) != NULL && (m_chroma = quad.Shader(kPixel, "chroma", error)) != NULL)
		return true;
	Release();
	return false;
}

void CSrmPack::Release()
{
	if (m_luma)
		m_luma->Release();
	if (m_chroma)
		m_chroma->Release();
	m_luma = m_chroma = NULL;
	m_quad = NULL;
}

bool CSrmPack::Run(IDirect3DTexture9* colour, IDirect3DSurface9* target)
{
	if (!m_quad)
		return false;
	CSrmQuad::SDraw draw = { m_luma, colour, m_w, m_h, NULL, target, 0, 0, m_texels, m_h, 1.f, false };
	if (!m_quad->Draw(draw))
		return false;
	draw.shader	= m_chroma;
	draw.y		= m_h;
	draw.h		= m_h / 2;
	return m_quad->Draw(draw);
}

} // namespace srmd
