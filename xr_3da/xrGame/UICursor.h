#ifndef __XR_UICURSOR_H__
#define __XR_UICURSOR_H__
#pragma once

#include "UIStaticItem.h"

class CUICursor:public pureRender
{
	ref_shader		hShader;
	bool			bVisible;
	bool			bHoldMode;
	Fvector2		vPos;
	Fvector2		vPrevPos;
	Fvector2		vHoldPos;

	CUIStaticItem	m_si;	
	float			m_fSensitivity;
public:
					CUICursor		();
	virtual			~CUICursor		();
	virtual void	OnRender		();
	void			HoldMode		(bool b);
	Fvector2		GetPosDelta		();
	IC void			SetPos			(float x, float y)
	{
		vPos.x = 2.0f*x/UI_BASE_WIDTH - 1.0f;
		vPos.y = 2.0f*y/UI_BASE_HEIGHT - 1.0f;

		if (vPos.x < -1) vPos.x = -1;
		if (vPos.x > 1) vPos.x = 1;
		if (vPos.y < -1) vPos.y = -1;
		if (vPos.y > 1) vPos.y = 1;
	}
	IC void			GetPos			(float& x, float& y)
	{
		x = (vPos.x + 1.0f)*UI_BASE_WIDTH/2.0f;
		y = (vPos.y + 1.0f)*UI_BASE_HEIGHT/2.0f;
	}
	IC Fvector2		GetPos			()
	{
		Fvector2 pt;
		GetPos(pt.x, pt.y);
		return pt;
	}
	void			MoveBy			(float dx, float dy);

	bool			IsVisible		() {return bVisible;}
	// The raw position (-1..1) and the visibility, for the TAS editor's frozen game cursor (TasFrozenWindows.cpp).
	void			TasRawGet		(Fvector2& p, bool& v) const	{ p = vPos; v = bVisible; }
	void			TasRawSet		(const Fvector2& p, bool v)		{ vPos = p; bVisible = v; }
	void			Show			() {bVisible = true;}
	void			Hide			() {bVisible = false;}


	void SetSensitivity(float sens) {m_fSensitivity = sens;}
	float GetSensitivity() {return m_fSensitivity;}

public:
	typedef fastdelegate::FastDelegate1<Fvector2>	CURSOR_MOVE_EVENT;
	CURSOR_MOVE_EVENT				m_cursor_move_event;
	void			SetMoveReceiver(CURSOR_MOVE_EVENT cb){m_cursor_move_event = cb;};

};

#endif //__XR_UICURSOR_H__
