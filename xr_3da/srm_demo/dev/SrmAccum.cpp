// Adding up sub-frames (SrmAccum.h; design 2026-12-14-srm-demos, I.4, I.7). No engine header, no precompiled header.

#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string.h>

#include "SrmAccum.h"

namespace srmd
{

namespace
{

// The lower limits keep the logarithm of zero out of pow: some cards give no number for it. They are far below one step.
// The result is written at the nearest 8 bit code (code / 255), and the table is read at the code of what it reads, so a
// still picture comes out of any number of sub-frames as out of one, and the table pass reads the code the resolve wrote.
const char kPixel[] =
	"sampler s0:register(s0);sampler s1:register(s1);float4 sz:register(c0);float4 a:register(c1);\n"
	"float3 get(float2 t){return tex2Dlod(s0,float4(t*sz.xy,0,0)).rgb;}\n"
	"float3 code(float3 x){return floor(saturate(x)*255+.5)/255;}\n"
	"float one(float x){return (floor(saturate(x)*255+.5)+.5)/256;}\n"
	"float4 table(float3 c){return float4(tex2Dlod(s1,float4(one(c.r),.5,0,0)).r,tex2Dlod(s1,float4(one(c.g),.5,0,0)).g,tex2Dlod(s1,float4(one(c.b),.5,0,0)).b,1);}\n"
	"float4 add(float2 t:TEXCOORD0):COLOR{return float4(pow(max(get(t),1e-6),2.2)*a.x,1);}\n"
	"float4 flush(float2 t:TEXCOORD0):COLOR{return float4(get(t)*a.x,1);}\n"
	"float4 resolve(float2 t:TEXCOORD0):COLOR{return float4(code(pow(max(get(t),1e-14),1/2.2)),1);}\n"
	"float4 plain(float2 t:TEXCOORD0):COLOR{return float4(code(get(t)),1);}\n"
	"float4 direct(float2 t:TEXCOORD0):COLOR{return table(get(t));}\n";

// GammaLut(1, 1, 1) gives exactly this.
bool Identity(const unsigned char (*table)[256])
{
	for (unsigned c = 0; table && c < 3; c++)
		for (unsigned i = 0; i < 256; i++)
			if (table[c][i] != i)
				return false;
	return true;
}

const unsigned kReserveMib = 64;		// video memory that a sum has to leave; a table that is not the identity adds the final picture

const char kCannot[] = "the card cannot add up pictures of this size";

// Can the card draw into this format and blend there?
bool Blends(IDirect3DDevice9* device, D3DFORMAT format)
{
	IDirect3D9* d3d = NULL;
	D3DDEVICE_CREATION_PARAMETERS created;
	D3DDISPLAYMODE mode;
	const bool good = SUCCEEDED(device->GetDirect3D(&d3d)) && SUCCEEDED(device->GetCreationParameters(&created)) &&
		SUCCEEDED(device->GetDisplayMode(0, &mode)) &&
		SUCCEEDED(d3d->CheckDeviceFormat(created.AdapterOrdinal, created.DeviceType, mode.Format,
			D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING, D3DRTYPE_TEXTURE, format));
	if (d3d)
		d3d->Release();
	return good;
}

} // namespace

SAccumStep AccumStep(unsigned n, unsigned k, bool grouped)
{
	SAccumStep step = { 1.f / (float)n, k == 0, false, 0.f, false };
	if (grouped)
	{
		const unsigned start	= k - k % kAccumGroup;
		const unsigned size		= n - start < kAccumGroup ? n - start : kAccumGroup;
		step.weight			= 1.f / (float)size;
		step.first			= k == start;
		step.flush			= k + 1 == start + size;
		step.flush_weight	= (float)size / (float)n;
		step.flush_first	= start == 0;
	}
	return step;
}

CSrmAccum::CSrmAccum() : m_quad(NULL), m_w(0), m_h(0), m_subframes(0), m_count(0), m_added(0), m_mode(ACCUM_DIRECT), m_table(NULL), m_direct(NULL)
{
	memset(&m_sum, 0, sizeof(m_sum));
	memset(&m_group, 0, sizeof(m_group));
	memset(&m_result, 0, sizeof(m_result));
	memset(&m_final, 0, sizeof(m_final));
	memset(m_shader, 0, sizeof(m_shader));
}

const char* CSrmAccum::CreateSum(unsigned final_mib)
{
	IDirect3DDevice9* const device = m_quad->Device();
	const D3DFORMAT format = SumFormat();
	const bool grouped = AccumGrouped(m_subframes, m_mode);
	if (!Blends(device, format))
		return kCannot;
	// The call rounds to MiB and counts in 32 bits: more than 4 GiB comes as 4095. FP16 with its group target is no smaller
	// than FP32, so it is no way out of too little memory.
	const unsigned __int64 bytes = (unsigned __int64)m_w * m_h * (m_mode == ACCUM_FP32 || grouped ? 16 : 8);
	if ((device->GetAvailableTextureMem() >> 20) < (bytes >> 20) + kReserveMib + final_mib)
		return grouped ? "no video memory to add up pictures of this size: take a smaller size or at most 8 sub-frames" :
			"no video memory to add up pictures of this size: take a smaller size";
	if (!SrmCreateTarget(device, m_w, m_h, format, &m_sum.texture, &m_sum.surface))
		return kCannot;
	if (!grouped || SrmCreateTarget(device, m_w, m_h, format, &m_group.texture, &m_group.surface))
		return NULL;
	m_sum.surface->Release();
	m_sum.texture->Release();
	memset(&m_sum, 0, sizeof(m_sum));
	return kCannot;
}

bool CSrmAccum::Create(CSrmQuad& quad, unsigned w, unsigned h, D3DFORMAT picture, unsigned subframes, const unsigned char (*table)[256],
					   EAccumMode least, SrmPassError& error)
{
	Release();
	if (!w || !h || !subframes || !quad.Device())
	{
		strcpy_s(error, "nothing to add up");
		return false;
	}
	m_quad		= &quad;
	m_w			= w;
	m_h			= h;
	m_subframes	= m_count = subframes;
	m_mode		= ACCUM_DIRECT;
	error[0]	= 0;
	const bool tabled = !Identity(table);
	if (subframes > 1 || least != ACCUM_DIRECT)
	{
		// The final picture (4 bytes a pixel) is a second target beside the resolved one.
		const unsigned final_mib = tabled ? (unsigned)(((unsigned __int64)w * h * 4) >> 20) : 0;
		m_mode	= least == ACCUM_FP16 ? ACCUM_FP16 : ACCUM_FP32;
		const char* problem = CreateSum(final_mib);
		if (problem && m_mode == ACCUM_FP32)
		{
			m_mode	= ACCUM_FP16;
			problem	= CreateSum(final_mib);
		}
		if (problem)
			strcpy_s(error, problem);
	}
	static const char* const kEntry[kShaders] = { "add", "flush", "resolve", "plain", "direct" };
	for (int i = 0; i < kShaders && !error[0]; i++)
		m_shader[i] = quad.Shader(kPixel, kEntry[i], error);
	if (!error[0] && (!SrmCreateTarget(quad.Device(), w, h, picture, &m_result.texture, &m_result.surface) ||
			(tabled && !SrmCreateTarget(quad.Device(), w, h, picture, &m_final.texture, &m_final.surface))))
		strcpy_s(error, "no video memory for the finished picture");
	if (!error[0])
	{
		D3DLOCKED_RECT lock;
		if (SUCCEEDED(quad.Device()->CreateTexture(256, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &m_table, NULL)) &&
			SUCCEEDED(m_table->LockRect(0, &lock, NULL, 0)))
		{
			for (unsigned i = 0; i < 256; i++)
				((DWORD*)lock.pBits)[i] = table ? D3DCOLOR_XRGB(table[0][i], table[1][i], table[2][i]) : D3DCOLOR_XRGB(i, i, i);
			m_table->UnlockRect(0);
		}
		else
			strcpy_s(error, "no memory for the gamma table");
	}
	if (!error[0])
		return true;
	Release();
	return false;
}

void CSrmAccum::Release()
{
	STarget* const targets[] = { &m_sum, &m_group, &m_result, &m_final };
	for (int i = 0; i < 4; i++)
	{
		if (targets[i]->surface)
			targets[i]->surface->Release();
		if (targets[i]->texture)
			targets[i]->texture->Release();
		memset(targets[i], 0, sizeof(*targets[i]));
	}
	for (int i = 0; i < kShaders; i++)
	{
		if (m_shader[i])
			m_shader[i]->Release();
		m_shader[i] = NULL;
	}
	if (m_table)
		m_table->Release();
	m_table		= NULL;
	m_direct	= NULL;
	m_quad		= NULL;
	m_added		= m_count = m_subframes = 0;
	m_mode		= ACCUM_DIRECT;
}

bool CSrmAccum::Draw(IDirect3DPixelShader9* shader, IDirect3DTexture9* from, const STarget& to, float factor, bool first)
{
	const CSrmQuad::SDraw draw = { shader, from, m_w, m_h, m_table, to.surface, 0, 0, m_w, m_h, factor, !first };
	return m_quad->Draw(draw);
}

bool CSrmAccum::Count(unsigned subframes)
{
	if (!subframes || subframes > m_subframes)
		return false;
	m_count = subframes;
	return true;
}

bool CSrmAccum::Add(IDirect3DTexture9* colour, bool first)
{
	if (first)
		m_added = 0;
	if (!m_quad || !colour || m_added >= m_count)
		return false;
	const unsigned k = m_added++;
	if (m_mode == ACCUM_DIRECT)
	{
		m_direct = colour;
		return true;
	}
	const bool grouped		= AccumGrouped(m_count, m_mode);
	const SAccumStep step	= AccumStep(m_count, k, grouped);
	if (!Draw(m_shader[kAdd], colour, grouped ? m_group : m_sum, step.weight, step.first))
		return false;
	return !step.flush || Draw(m_shader[kFlush], m_group.texture, m_sum, step.flush_weight, step.flush_first);
}

bool CSrmAccum::Resolve(IDirect3DTexture9* sum)
{
	return m_quad && sum && Draw(m_shader[m_mode == ACCUM_DIRECT ? kPlain : kResolve], sum, m_result, 1.f, true);
}

bool CSrmAccum::Finish()
{
	return m_quad && (!m_final.surface || Draw(m_shader[kDirect], m_result.texture, m_final, 1.f, true));
}

} // namespace srmd
