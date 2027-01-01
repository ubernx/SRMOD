// The passes of a render job (SrmFramePass.h; design 2026-12-14-srm-demos, I.11). No engine header, no precompiled header.

#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#pragma warning(push)
#pragma warning(disable: 4201 4996 5033)
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <d3dx9shader.h>
#pragma warning(pop)

#include "SrmFramePass.h"

#pragma comment(lib, "d3dx9.lib")

namespace srmd
{

namespace
{

template <class T> void Drop(T*& object)
{
	if (object)
		object->Release();
	object = NULL;
}

// Pixel centres lie on whole coordinates in Direct3D 9, so the quad is shifted by half a pixel. c0 = width, height,
// 1 / width, 1 / height of the part that is drawn.
const char kVertex[] =
	"float4 d:register(c0);\n"
	"void main(float4 p:POSITION,out float4 o:POSITION,out float2 t:TEXCOORD0)\n"
	"{o=float4(p.x-d.z,p.y+d.w,0.5,1);t=float2(p.x*0.5+0.5,0.5-p.y*0.5)*d.xy;}\n";

ID3DXBuffer* Compile(const char* source, const char* entry, const char* profile, SrmPassError& error)
{
	ID3DXBuffer *code = NULL, *messages = NULL;
	const HRESULT hr = D3DXCompileShader(source, (UINT)strlen(source), NULL, NULL, entry, profile, 0, &code, &messages, NULL);
	if (FAILED(hr))
	{
		_snprintf_s(error, _TRUNCATE, "the shader %s does not compile (0x%08lX) %s", entry, (unsigned long)hr,
			messages ? (const char*)messages->GetBufferPointer() : "");
		Drop(code);
	}
	Drop(messages);
	return code;
}

} // namespace

// ---- the seam ----------------------------------------------------------------------------------------------------

CSrmFramePasses::CSrmFramePasses()
{
	memset(m_pass, 0, sizeof(m_pass));
	memset(m_count, 0, sizeof(m_count));
	memset(m_texture, 0, sizeof(m_texture));
	memset(m_surface, 0, sizeof(m_surface));
}

bool CSrmFramePasses::Add(ESrmPassSlot slot, ISrmFramePass* pass)
{
	if (!pass || m_count[slot] >= kMax)
		return false;
	m_pass[slot][m_count[slot]++] = pass;
	return true;
}

bool CSrmFramePasses::Init(IDirect3DDevice9* device, unsigned w, unsigned h, D3DFORMAT picture, D3DFORMAT sum, SrmPassError& error)
{
	for (int slot = 0; slot < SRM_PASS_SLOTS; slot++)
	{
		for (unsigned i = 0; i < m_count[slot] && i < 2; i++)
			if (!SrmCreateTarget(device, w, h, slot == SRM_PASS_SUM ? sum : picture, &m_texture[slot][i], &m_surface[slot][i]))
			{
				strcpy_s(error, "no video memory for the effects");
				Release();
				return false;
			}
		for (unsigned i = 0; i < m_count[slot]; i++)
			if (!m_pass[slot][i]->Init(device, w, h))
			{
				sprintf_s(error, "the effect %u of slot %d did not start", i, slot + 1);
				Release();
				return false;
			}
	}
	return true;
}

void CSrmFramePasses::Release()
{
	for (int slot = 0; slot < SRM_PASS_SLOTS; slot++)
	{
		for (unsigned i = 0; i < m_count[slot]; i++)
			m_pass[slot][i]->Release();
		for (int i = 0; i < 2; i++)
		{
			Drop(m_surface[slot][i]);
			Drop(m_texture[slot][i]);
		}
	}
}

void CSrmFramePasses::Clear()
{
	Release();
	memset(m_count, 0, sizeof(m_count));
}

IDirect3DTexture9* CSrmFramePasses::Run(ESrmPassSlot slot, SSrmPassContext& context, IDirect3DTexture9* colour)
{
	for (unsigned i = 0; i < m_count[slot] && colour; i++)
	{
		context.colour_in	= colour;
		context.colour_out	= m_surface[slot][i & 1];
		colour = m_pass[slot][i]->Run(context) ? m_texture[slot][i & 1] : NULL;
	}
	return colour;
}

// ---- tools of the passes -------------------------------------------------------------------------------------------

bool SrmCreateTarget(IDirect3DDevice9* device, unsigned w, unsigned h, D3DFORMAT format, IDirect3DTexture9** texture, IDirect3DSurface9** surface)
{
	*texture = NULL;
	*surface = NULL;
	if (FAILED(device->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, format, D3DPOOL_DEFAULT, texture, NULL)))
		return false;
	if (SUCCEEDED((*texture)->GetSurfaceLevel(0, surface)))
		return true;
	Drop(*texture);
	return false;
}

CSrmQuad::CSrmQuad() : m_device(NULL), m_vertex(NULL), m_state(NULL)
{
}

bool CSrmQuad::Create(IDirect3DDevice9* device, SrmPassError& error)
{
	Release();
	D3DCAPS9 caps;
	if (FAILED(device->GetDeviceCaps(&caps)) || caps.PixelShaderVersion < D3DPS_VERSION(3, 0) || caps.VertexShaderVersion < D3DVS_VERSION(3, 0))
	{
		strcpy_s(error, "the card has no shader model 3");
		return false;
	}
	ID3DXBuffer* code = Compile(kVertex, "main", "vs_3_0", error);
	if (!code)
		return false;
	const HRESULT hr = device->CreateVertexShader((const DWORD*)code->GetBufferPointer(), &m_vertex);
	Drop(code);
	if (FAILED(hr))
	{
		strcpy_s(error, "the card refuses the vertex shader");
		return false;
	}
	m_device = device;
	return true;
}

void CSrmQuad::Release()
{
	Drop(m_state);
	Drop(m_vertex);
	m_device = NULL;
}

IDirect3DPixelShader9* CSrmQuad::Shader(const char* source, const char* entry, SrmPassError& error) const
{
	if (!m_device)
	{
		strcpy_s(error, "no device for the shader");
		return NULL;
	}
	ID3DXBuffer* code = Compile(source, entry, "ps_3_0", error);
	if (!code)
		return NULL;
	IDirect3DPixelShader9* shader = NULL;
	if (FAILED(m_device->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &shader)))
	{
		_snprintf_s(error, _TRUNCATE, "the card refuses the shader %s", entry);
		shader = NULL;
	}
	Drop(code);
	return shader;
}

// A new block every time: a kept one would hold references to the engine's textures between two frames.
bool CSrmQuad::Begin()
{
	Drop(m_state);
	return m_device && SUCCEEDED(m_device->CreateStateBlock(D3DSBT_ALL, &m_state));
}

void CSrmQuad::End()
{
	if (m_state)
		m_state->Apply();
	Drop(m_state);
}

bool CSrmQuad::Draw(const SDraw& draw)
{
	IDirect3DDevice9* const d = m_device;
	if (!d || !draw.shader || !draw.source || !draw.target)
		return false;
	d->SetTexture(0, NULL);							// it may be the target of this pass
	d->SetTexture(1, NULL);
	for (DWORD i = 1; i < 4; i++)
		d->SetRenderTarget(i, NULL);				// a card with fewer targets refuses, which is as good
	if (FAILED(d->SetRenderTarget(0, draw.target)))
		return false;
	d->SetDepthStencilSurface(NULL);
	const D3DVIEWPORT9 part = { draw.x, draw.y, draw.w, draw.h, 0.f, 1.f };
	if (FAILED(d->SetViewport(&part)))
		return false;

	static const struct { D3DRENDERSTATETYPE state; DWORD value; } kStates[] = {
		{ D3DRS_ZENABLE, D3DZB_FALSE }, { D3DRS_ZWRITEENABLE, FALSE }, { D3DRS_STENCILENABLE, FALSE }, { D3DRS_ALPHATESTENABLE, FALSE },
		{ D3DRS_CULLMODE, D3DCULL_NONE }, { D3DRS_FILLMODE, D3DFILL_SOLID }, { D3DRS_SCISSORTESTENABLE, FALSE },
		{ D3DRS_CLIPPLANEENABLE, 0 }, { D3DRS_FOGENABLE, FALSE }, { D3DRS_DITHERENABLE, FALSE }, { D3DRS_COLORWRITEENABLE, 15 },
		{ D3DRS_SRGBWRITEENABLE, FALSE }, { D3DRS_SEPARATEALPHABLENDENABLE, FALSE }, { D3DRS_SRCBLEND, D3DBLEND_ONE },
		{ D3DRS_DESTBLEND, D3DBLEND_ONE }, { D3DRS_BLENDOP, D3DBLENDOP_ADD } };
	for (unsigned i = 0; i < sizeof(kStates) / sizeof(kStates[0]); i++)
		d->SetRenderState(kStates[i].state, kStates[i].value);
	d->SetRenderState(D3DRS_ALPHABLENDENABLE, draw.add);

	static const struct { D3DSAMPLERSTATETYPE state; DWORD value; } kSampler[] = {
		{ D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP }, { D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP }, { D3DSAMP_MINFILTER, D3DTEXF_POINT },
		{ D3DSAMP_MAGFILTER, D3DTEXF_POINT }, { D3DSAMP_MIPFILTER, D3DTEXF_NONE }, { D3DSAMP_MIPMAPLODBIAS, 0 },
		{ D3DSAMP_MAXMIPLEVEL, 0 }, { D3DSAMP_SRGBTEXTURE, 0 } };
	for (DWORD s = 0; s < 2; s++)
		for (unsigned i = 0; i < sizeof(kSampler) / sizeof(kSampler[0]); i++)
			d->SetSamplerState(s, kSampler[i].state, kSampler[i].value);
	d->SetTexture(0, draw.source);
	d->SetTexture(1, draw.table);

	const float part_size[4]	= { (float)draw.w, (float)draw.h, 1.f / (float)draw.w, 1.f / (float)draw.h };
	const float constants[8]	= { 1.f / (float)draw.source_w, 1.f / (float)draw.source_h, 0, 0, draw.factor, 0, 0, 0 };
	const float corners[12]		= { -1, 1, 0, 1, 1, 0, -1, -1, 0, 1, -1, 0 };
	d->SetFVF(D3DFVF_XYZ);
	d->SetVertexShader(m_vertex);
	d->SetPixelShader(draw.shader);
	d->SetVertexShaderConstantF(0, part_size, 1);
	d->SetPixelShaderConstantF(0, constants, 2);
	const bool good = SUCCEEDED(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, corners, sizeof(float) * 3));
	d->SetTexture(0, NULL);
	d->SetTexture(1, NULL);
	return good;
}

} // namespace srmd
