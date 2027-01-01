#ifndef XR_3DA_TAS_TEST_TOOLS_H_INCLUDED
#define XR_3DA_TAS_TEST_TOOLS_H_INCLUDED
#pragma once

// Test tools of the TAS harness (plan 2026-12-03-tas-loot-live-vs-true, part T). Nothing here acts in a game started
// without the command-line flag -tas_test: the game module registers tas_test_nohit and tas_test_input only with it,
// and the input queue below stays empty without them.

ENGINE_API BOOL		TASTestFlag();		// -tas_test is on the command line (a whole token)

// Synthetic DirectInput records, fed through CInput::KeyUpdate / MouseUpdate as if the device had buffered them, so
// every consumer (the game, the editor, tas_block_real_input) sees them exactly as device input.
enum ETASTestInputWhen
{
	eTASTestInputNow		= 0,	// the next poll of the device
	eTASTestInputFrame		= 1,	// the first poll whose Device.dwFrame >= value (absolute frame)
	eTASTestInputScriptTick	= 2,	// the first poll while a program runs whose script tick (TASReplayerScriptTick) >= value
};
enum ETASTestInputDevice
{
	eTASTestInputKeyboard	= 0,	// ofs = DIK code, data = 0x80 down / 0 up
	eTASTestInputMouse		= 1,	// ofs = DIMOFS_X/Y/Z (data = signed delta) or DIMOFS_BUTTON0..2 (data = 0x80 down / 0 up)
};
ENGINE_API void		TASTestInputQueue	(int when, u32 value, int device, u32 ofs, u32 data);
ENGINE_API u32		TASTestInputPending	();		// records not yet delivered
ENGINE_API void		TASTestInputClear	();

// The per-tick event hook of the game module (tas_event_log, xrGame TasEventLog.cpp): called by CRenderDevice::FrameMove
// right after the TAS trace sample, only while set; the game module sets it only while tas_event_log is 1.
ENGINE_API extern void	(*g_tas_event_tick_cb)();

#endif // XR_3DA_TAS_TEST_TOOLS_H_INCLUDED
