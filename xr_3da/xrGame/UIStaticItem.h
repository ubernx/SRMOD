#pragma once

#include "ui/uiabstract.h"
#include "uicustomitem.h"

void		CreateUIGeom		();
ref_geom	GetUIGeom			();
void		DestroyUIGeom		();

class CUIStaticItem: public IUISimpleTextureControl, public CUICustomItem
{
	ref_shader		hShader;
//	ref_geom		hGeom_fan;	
	Fvector2		iPos;
	u32				dwColor;
	int				iTileX;
	int				iTileY;
	float			iRemX;
	float			iRemY;
	int				alpha_ref;
	const u32*		pTileColours;
			void	RenderTiles		(FVF::TL*& pv, const Fvector2& pos, const Fvector2& size);
protected:
	typedef CUICustomItem inherited;
public:
	using CUICustomItem::SetOriginalRect;

#ifdef DEBUG
	shared_str	dbg_tex_name;
#endif
					CUIStaticItem	();
	virtual			~CUIStaticItem	();

			void	SetAlphaRef		(int val)											{alpha_ref=val;};
	virtual void	CreateShader	(const char* tex, const char* sh = "hud\\default");
	virtual void	SetShader		(const ref_shader& sh);
	virtual void	SetTextureColor	(u32 color)											{SetColor(color);}
	virtual u32		GetTextureColor	()											const	{return GetColor();}
	virtual	void	SetOriginalRect	(const Frect& r)									{iOriginalRect = r; uFlags|=flValidOriginalRect;}
	virtual void	SetOriginalRectEx(const Frect& r)									{iOriginalRect = r; uFlags|=flValidOriginalRect; SetRect(0,0,r.width(),r.height());}


	void			Init			(LPCSTR tex, LPCSTR sh, float left, float top, u32 align);
	
	
	
	void			Render			();
	void			Render			(float angle);

	IC void			SetTile			(int tile_x, int tile_y, float rem_x, float rem_y){iTileX=tile_x;iTileY=tile_y;iRemX=rem_x;iRemY=rem_y;}
	IC void			SetPos			(float left, float top)			{iPos.set(left,top);}
	IC void			SetPosX			(float left)					{iPos.x = left;}
	IC void			SetPosY			(float top)						{iPos.y = top;}

	IC float		GetPosX			()							{return iPos.x;}
	IC float		GetPosY			()							{return iPos.y;}

	IC void			SetColor		(u32 clr)					{dwColor= clr;}
	IC void			SetColor		(Fcolor clr)				{dwColor= clr.get();}
	IC u32			GetColor		() const					{return dwColor;}
	IC u32&			GetColorRef		()							{return dwColor;}
	IC ref_shader&	GetShader		()							{return hShader;}
	// The colours of the 13 x 15 tiles of SrmHudTint.h, which then take the place of the one quad; NULL: the quad. Only for a
	// plain sprite: not turned, mirrored or repeated. The demo recorder is told the quad either way.
	IC void			SetTileColours	(const u32* clr)			{pTileColours = clr;}
};

extern ENGINE_API BOOL g_bRendering; 

