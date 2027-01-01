// What stands for a missing file while a demo is open (srm_demo/SRMFrameHost.h, the design,
// G.5). A demo names models of the machine it was recorded on, and a model that is
// installed here can still name a texture or a file of motions that is not; each of the three ends the process in the
// engine's own loaders. They ask g_srm_soft_missing first (ModelPool.cpp and Texture.cpp of both renderers,
// SkeletonAnimated.cpp) and take what this file gives them.

#include "stdafx.h"

#include "../SRMFrameHost.h"
#include "../../fmesh.h"
#include "../../skeletoncustom.h"

ENGINE_API BOOL	g_srm_soft_missing	= FALSE;
ENGINE_API IRenderable*	g_srm_view_object	= NULL;		// the same player's (G.5)

namespace {

u32				s_count[SRM_MISSING_KINDS];

const u32		kTold		= 32;		// lines in the log per kind and demo; the rest is counted only

// A box of half a metre that stands on its origin: position, normal, texture coordinates, 4 vertices per side.
struct SBoxVertex { Fvector p, n; float u, v; };
const float		kBoxSide	= 0.5f;

}	// namespace

void SRMSoftMissingSet(BOOL on)
{
	ZeroMemory(s_count, sizeof(s_count));
	g_srm_soft_missing	= on;
}

u32 SRMMissingCount(u32 kind)
{
	return kind < SRM_MISSING_KINDS ? s_count[kind] : 0;
}

void SRMMissing(u32 kind, LPCSTR name)
{
	static LPCSTR const what[SRM_MISSING_KINDS]	= { "model", "texture", "file of motions" };
	static LPCSTR const now[SRM_MISSING_KINDS]	= { "a grey box stands for it", "it is grey", "its model does not move" };
	if (kind >= SRM_MISSING_KINDS)
		return;
	const u32 n			= ++s_count[kind];
	if (n <= kTold)
		Msg("! srm demo: the %s '%s' is not installed: %s%s", what[kind], name, now[kind],
			n == kTold ? " (further ones are only counted)" : "");
}

void SRMMissingModelWrite(IWriter& out)
{
	ogf_header h;
	ZeroMemory			(&h, sizeof(h));
	h.format_version	= xrOGF_FormatVersion;
	h.type				= MT_NORMAL;
	const float r		= kBoxSide * 0.5f;
	h.bb.min.set		(-r, 0.f, -r);
	h.bb.max.set		(r, kBoxSide, r);
	h.bs.c.set			(0.f, r, 0.f);
	h.bs.r				= r * 1.7321f;

	out.open_chunk		(OGF_HEADER);
	out.w				(&h, sizeof(h));
	out.close_chunk		();
	out.open_chunk		(OGF_TEXTURE);
	out.w_stringZ		(SRM_MISSING_NAME);		// no such texture is installed either: the grey one
	out.w_stringZ		("models\\model");
	out.close_chunk		();

	// Sides: the normal n, and two directions a and b of the side with a x b = n.
	static const float side[6][9] = {
		{ 1,0,0,	0,1,0,	0,0,1 },	{ -1,0,0,	0,0,1,	0,1,0 },
		{ 0,1,0,	0,0,1,	1,0,0 },	{ 0,-1,0,	1,0,0,	0,0,1 },
		{ 0,0,1,	1,0,0,	0,1,0 },	{ 0,0,-1,	0,1,0,	1,0,0 } };
	static const float corner[4][2] = { { -1,-1 }, { -1,1 }, { 1,1 }, { 1,-1 } };
	out.open_chunk		(OGF_VERTICES);
	out.w_u32			(D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1);
	out.w_u32			(24);
	for (u32 s = 0; s < 6; ++s)
		for (u32 c = 0; c < 4; ++c)
		{
			const float* f	= side[s];
			const float a	= corner[c][0], b = corner[c][1];
			SBoxVertex v;
			v.n.set		(f[0], f[1], f[2]);
			v.p.set		(f[0] + a * f[3] + b * f[6], f[1] + a * f[4] + b * f[7], f[2] + a * f[5] + b * f[8]);
			v.p.mul		(r);
			v.p.y		+= r;
			v.u			= a * 0.5f + 0.5f;
			v.v			= b * 0.5f + 0.5f;
			out.w		(&v, sizeof(v));
		}
	out.close_chunk		();
	out.open_chunk		(OGF_INDICES);
	out.w_u32			(36);
	for (u32 s = 0; s < 6; ++s)
	{
		static const u16 quad[6] = { 0, 1, 2, 0, 2, 3 };
		for (u32 i = 0; i < 6; ++i)
			out.w_u16	(u16(s * 4 + quad[i]));
	}
	out.close_chunk		();
}

void SRMMissingMotionsWrite(IWriter& out, const vecBones& bones)
{
	out.open_chunk		(OGF_S_SMPARAMS);
	out.w_u16			(xrOGF_SMParamsVersion);
	out.w_u16			(1);						// one part with every bone
	out.w_stringZ		("default");
	out.w_u16			(u16(bones.size()));
	for (u32 i = 0; i < bones.size(); ++i)
	{
		out.w_stringZ	(*bones[i]->name);
		out.w_u32		(i);
	}
	out.w_u16			(0);						// no motion
	out.close_chunk		();
	out.open_chunk		(OGF_S_MOTIONS);
	out.open_chunk		(0);
	out.w_u32			(0);
	out.close_chunk		();
	out.close_chunk		();
}

IDirect3DBaseTexture9* SRMMissingTexture(u32& msize)
{
	const u32 side		= 4;
	IDirect3DTexture9* T	= NULL;
	R_CHK				(HW.pDevice->CreateTexture(side, side, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &T, NULL));
	D3DLOCKED_RECT R;
	R_CHK				(T->LockRect(0, &R, NULL, 0));
	for (u32 y = 0; y < side; ++y)
		for (u32 x = 0; x < side; ++x)
			((u32*)((u8*)R.pBits + y * R.Pitch))[x]	= D3DCOLOR_ARGB(255, 128, 128, 128);
	R_CHK				(T->UnlockRect(0));
	msize				= side * side * 4;
	return T;
}
