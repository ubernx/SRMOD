#include "stdafx.h"
#include "uistaticitem.h"
#include "hudmanager.h"
#include "srm_demo/cap/SrmCap2D.h"
#include "../srm_demo/SrmHudTint.h"

ref_geom		hGeom_fan = NULL;	

void CreateUIGeom()
{
	hGeom_fan.create(FVF::F_TL, RCache.Vertex.Buffer(), 0);
}

void DestroyUIGeom()
{
	hGeom_fan = NULL;
}

ref_geom	GetUIGeom()
{
	return hGeom_fan;
}

CUIStaticItem::CUIStaticItem()
{    
	dwColor			= 0xffffffff;
	iTileX			= 1;
	iTileY			= 1;
	iRemX			= 0.0f;
	iRemY			= 0.0f;
	alpha_ref		= -1;
	hShader			= NULL;
	pTileColours	= NULL;
#ifdef DEBUG
	dbg_tex_name = NULL;
#endif
}

CUIStaticItem::~CUIStaticItem()
{
}

void CUIStaticItem::CreateShader(LPCSTR tex, LPCSTR sh)
{
	hShader.create(sh,tex);

#ifdef DEBUG
	dbg_tex_name = tex;
#endif
	uFlags &= !flValidRect;
}

void CUIStaticItem::SetShader(const ref_shader& sh)
{
	hShader = sh;
}

void CUIStaticItem::Init(LPCSTR tex, LPCSTR sh, float left, float top, u32 align)
{
	uFlags &= !flValidRect;

	CreateShader	(tex,sh);
	SetPos			(left,top);
	SetAlign		(align);
}

// The picture of the quad, texel by texel: the outer corners are those of CUICustomItem::Render, the inner ones lie on whole
// pixels, and a corner has the texture coordinates that the quad has at its place.
void CUIStaticItem::RenderTiles(FVF::TL*& pv, const Fvector2& pos, const Fvector2& size)
{
	using namespace srmd;
	CTexture*		T			= RCache.get_ActiveTexture(0);
	// The vertices stay the same for many frames: they are made anew when a colour, the sprite or the size of the picture changes.
	struct SPlace	{ Fvector2 pos, size, tex; Frect rect; };
	static SPlace	s_place		= {};
	static u32		s_colours	[kHudTintTiles];
	static FVF::TL	s_vertices	[6*kHudTintTiles];
	static u32		s_count		= 0;
	SPlace			place;
	place.pos					= pos;
	place.size					= size;
	place.tex.set				(float(T->get_Width()),float(T->get_Height()));
	place.rect					= iOriginalRect;
	if (!s_count || memcmp(&place,&s_place,sizeof(place)) || memcmp(pTileColours,s_colours,sizeof(s_colours))){
		s_place					= place;
		CopyMemory				(s_colours,pTileColours,sizeof(s_colours));
		float					x[kHudTintCols+1], u[kHudTintCols+1], y[kHudTintRows+1], v[kHudTintRows+1];
		for (int i=0; i<=kHudTintCols; ++i){
			const float d		= HudTintCorner(size.x,kHudTintCols,i);
			x[i]				= d+pos.x-0.5f;
			u[i]				= (iOriginalRect.x1+iOriginalRect.width()*(d/size.x))/place.tex.x;
		}
		for (int i=0; i<=kHudTintRows; ++i){
			const float d		= HudTintCorner(size.y,kHudTintRows,i);
			y[i]				= d+pos.y-0.5f;
			v[i]				= (iOriginalRect.y1+iOriginalRect.height()*(d/size.y))/place.tex.y;
		}
		FVF::TL*	to			= s_vertices;
		// Tiles of one colour that form a rectangle are drawn as one: fewer vertices.
		bool		done		[kHudTintTiles] = {};
		for (int r=0; r<kHudTintRows; ++r)
			for (int c=0; c<kHudTintCols; ++c){
				const int	first	= r*kHudTintCols+c;
				if (done[first])	continue;
				const u32	clr		= s_colours[first];
				int			w		= 1, h = 1;
				while (c+w<kHudTintCols && !done[first+w] && s_colours[first+w]==clr)	++w;
				for (bool same=true; r+h<kHudTintRows; ++h){
					for (int i=0; i<w; ++i){
						const int at	= first+h*kHudTintCols+i;
						same			= same && !done[at] && s_colours[at]==clr;
					}
					if (!same)		break;
				}
				for (int i=0; i<w*h; ++i)	done[first+i/w*kHudTintCols+i%w] = true;
				const int	e		= c+w, b = r+h;
				to->set			(x[c],y[r],clr,u[c],v[r]);	++to;
				to->set			(x[e],y[r],clr,u[e],v[r]);	++to;
				to->set			(x[e],y[b],clr,u[e],v[b]);	++to;
				to->set			(x[c],y[r],clr,u[c],v[r]);	++to;
				to->set			(x[e],y[b],clr,u[e],v[b]);	++to;
				to->set			(x[c],y[b],clr,u[c],v[b]);	++to;
			}
		s_count					= u32(to-s_vertices);
	}
	CopyMemory					(pv,s_vertices,s_count*sizeof(FVF::TL));
	pv							+= s_count;
}

void CUIStaticItem::Render()
{
	VERIFY(g_bRendering);
	// установить обязательно перед вызовом CustomItem::Render() !!!
	VERIFY(hShader);
	RCache.set_Shader			(hShader);
	if(alpha_ref!=-1)
		CHK_DX(HW.pDevice->SetRenderState(D3DRS_ALPHAREF,alpha_ref));
	// convert&set pos
	Fvector2		bp;
	UI()->ClientToScreenScaled	(bp,float(iPos.x),float(iPos.y));
	bp.x						= (float)iFloor(bp.x);
	bp.y						= (float)iFloor(bp.y);

	// actual rendering
	u32							vOffset;
	Fvector2					pos;
	Fvector2					f_len;
	UI()->ClientToScreenScaled	(f_len, iVisRect.x2, iVisRect.y2 );

	int tile_x					= fis_zero(iRemX)?iTileX:iTileX+1;
	int tile_y					= fis_zero(iRemY)?iTileY:iTileY+1;
	int							x,y;
	if (!(tile_x&&tile_y))		return;
	// A sprite that the layout gives a colour keeps the quad: the table has no place for it.
	const bool tiles			= pTileColours && dwColor==0xffffffff && tile_x==1 && tile_y==1 && eMirrorMode==tmNone && f_len.x>0.f && f_len.y>0.f
								&& (uFlags&flValidRect) && (uFlags&flValidOriginalRect) && fis_zero(iVisRect.x1) && fis_zero(iVisRect.y1);
	const int max_v				= tiles?6*srmd::kHudTintTiles:8*tile_x*tile_y;
	// render
	FVF::TL* start_pv			= (FVF::TL*)RCache.Vertex.Lock	(max_v,hGeom_fan.stride(),vOffset);
	FVF::TL* pv					= start_pv;
	if (tiles)					RenderTiles(pv,bp,f_len);
	else for (x=0; x<tile_x; ++x){
		for (y=0; y<tile_y; ++y){
			pos.set				(bp.x+f_len.x*x,bp.y+f_len.y*y);
			inherited::Render	(pv,pos,dwColor);
		}
	}
	std::ptrdiff_t p_cnt		= (pv-start_pv)/3;						VERIFY((pv-start_pv)<=max_v);
	RCache.Vertex.Unlock		(u32(pv-start_pv),hGeom_fan.stride());
	// set scissor
	Frect clip_rect				= {iPos.x,iPos.y,iPos.x+iVisRect.x2*iTileX+iRemX,iPos.y+iVisRect.y2*iTileY+iRemY};
	UI()->PushScissor			(clip_rect);
	// set geom
	RCache.set_Geometry			(hGeom_fan);
	if (p_cnt!=0)RCache.Render	(D3DPT_TRIANGLELIST,vOffset,u32(p_cnt));
	if (g_srm_draw2d && p_cnt!=0)	SRMDemo2DTiles(hShader, iPos, iVisRect, iOriginalRect, eMirrorMode, f_len, tile_x, tile_y, dwColor);	// srm demo hook 22: sprite
	if(alpha_ref!=-1)
		CHK_DX(HW.pDevice->SetRenderState(D3DRS_ALPHAREF,0));
	UI()->PopScissor			();
}

void CUIStaticItem::Render(float angle)
{
	VERIFY						(g_bRendering);
	// установить обязательно перед вызовом CustomItem::Render() !!!
	VERIFY						(hShader);
	RCache.set_Shader			(hShader);
	if(alpha_ref!=-1)
		CHK_DX(HW.pDevice->SetRenderState(D3DRS_ALPHAREF,alpha_ref));
	// convert&set pos
	Fvector2		bp_ns;
	bp_ns.set		(iPos);
	// actual rendering
	u32		vOffset;
	FVF::TL* start_pv			= (FVF::TL*)RCache.Vertex.Lock	(32,hGeom_fan.stride(),vOffset);
	FVF::TL* pv					= start_pv;
	inherited::Render			(pv,bp_ns,dwColor,angle);
	// unlock VB and Render it as triangle LIST
	std::ptrdiff_t p_cnt		= pv-start_pv;
	if (g_srm_draw2d && p_cnt>2)	SRMDemo2DFan(hShader, start_pv, u32(p_cnt));	// srm demo hook 22: turned sprite
	RCache.Vertex.Unlock		(u32(p_cnt),hGeom_fan.stride());
	RCache.set_Geometry	 		(hGeom_fan);
	if (p_cnt>2) RCache.Render	(D3DPT_TRIANGLEFAN,vOffset,u32(p_cnt-2));
	if(alpha_ref!=-1)
		CHK_DX(HW.pDevice->SetRenderState(D3DRS_ALPHAREF,0));
}
