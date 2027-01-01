#pragma once

// The level of an open demo (design G.2): a CLevel with collision, HUD
// object, renderer level and environment, and without server, client game, ALife, AI maps, the Lua level process, the
// physics world, an actor or any CObject. It is a CLevel because Level() casts g_pGameLevel without a check. The session
// (SrmSession.h) makes it and says what it shows. Include it after the engine's stdafx.h.

#include "../../Level.h"
#include "../../../IInputReceiver.h"

class CSrmDemoLevel : public CLevel
{
public:
	virtual BOOL	net_Start				(LPCSTR op_server, LPCSTR op_client);	// op_server: the level's name
	virtual void	net_Stop				();
	virtual void	net_Update				()						{}
	virtual void	net_Load				(LPCSTR)				{}
	virtual void	net_Save				(LPCSTR)				{}
	virtual void	Send					(NET_Packet&, u32, u32)	{}
	virtual void	OnMessage				(void*, u32)			{}

	// The static effects of the level (level.ps_static) belong to the effects of the player (G.6, P24).
	virtual BOOL	Load_GameSpecific_Before()						{ return TRUE; }
	virtual BOOL	Load_GameSpecific_After	()						{ return TRUE; }

	virtual void	OnEvent					(EVENT, u64, u64)		{}
	virtual void	OnFrame					()						{}		// the session has the frame
	virtual void	OnRender				();

	virtual void	IR_OnKeyboardPress		(int dik);
	virtual void	IR_OnKeyboardRelease	(int)					{}
	virtual void	IR_OnKeyboardHold		(int)					{}
	virtual void	IR_OnMousePress			(int)					{}
	virtual void	IR_OnMouseRelease		(int)					{}
	virtual void	IR_OnMouseHold			(int)					{}
	virtual void	IR_OnMouseMove			(int, int)				{}
	virtual void	IR_OnMouseStop			(int, int)				{}
	virtual void	IR_OnMouseWheel			(int)					{}
	virtual void	IR_OnActivate			()						{}

private:
	bool xr_stdcall	start_load				();
	bool xr_stdcall	start_scene				();
	bool xr_stdcall	start_done				();
};

// Draws a demo that has no level segment and takes its keys: both are the level's otherwise.
class CSrmDemoStage : public pureRender, public IInputReceiver
{
public:
	void			Start					();
	void			Stop					();
	virtual void	OnRender				();
	virtual void	IR_OnKeyboardPress		(int dik);
};
