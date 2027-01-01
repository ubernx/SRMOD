#include "stdafx.h"
#pragma hdrstop

#include "xr_input.h"
#include "IInputReceiver.h"
#include "TASLockstep.h"
#include "xr_ioconsole.h"
#include "TASEditorHost.h"
#include "TASReplayer.h"
#include "TASTestTools.h"
#include "srm_demo/SRMDemo.h"

CInput *	pInput	= NULL;
IInputReceiver		dummyController;

ENGINE_API float	psMouseSens			= 1.f;
ENGINE_API float	psMouseSensScale	= 1.f;
ENGINE_API Flags32	psMouseInvert		= {FALSE};

#define MOUSEBUFFERSIZE			64
#define KEYBOARDBUFFERSIZE		64
#define _KEYDOWN(name,key)		( name[key] & 0x80 )

// ---------------------------------------------------------------------------------------------------------------------
// Test tools (TASTestTools.h; plan 2026-12-03-tas-loot-live-vs-true, part T). The queue is filled only by the game
// module's tas_test_input, which exists only with -tas_test: without it every path below sees an empty queue.
#define TAS_TEST_INPUT_EXTRA	32		// synthetic records one poll can take besides the device's buffer

static int	s_tas_test_flag		= -1;
BOOL TASTestFlag()
{
	if (s_tas_test_flag < 0)
	{
		s_tas_test_flag			= 0;
		LPCSTR const flag		= "-tas_test";
		const u32 n				= xr_strlen(flag);
		for (LPCSTR p = strstr(Core.Params, flag); p; p = strstr(p + n, flag))
		{
			const char after	= p[n];
			const char before	= (p == Core.Params) ? ' ' : p[-1];
			if ((after == 0 || after == ' ' || after == '\t') && (before == ' ' || before == '\t'))
			{
				s_tas_test_flag	= 1;
				break;
			}
		}
	}
	return s_tas_test_flag ? TRUE : FALSE;
}

struct STASTestInput { int when; u32 value; int device; u32 ofs; u32 data; };
static xr_vector<STASTestInput>	s_tas_test_input;

void TASTestInputQueue(int when, u32 value, int device, u32 ofs, u32 data)
{
	STASTestInput r;
	r.when		= when;
	r.value		= value;
	r.device	= device;
	r.ofs		= ofs;
	r.data		= data;
	s_tas_test_input.push_back(r);
}

u32 TASTestInputPending()
{
	return s_tas_test_input.size();
}

void TASTestInputClear()
{
	s_tas_test_input.clear();
}

// Synthetic keys and buttons whose last record was "down" (count per device). A device that cannot be read (a
// background test game) still runs its poll while one is held, so IR_OnKeyboardHold / IR_OnMouseHold reach the game
// as for a held real key. Only synthetic records change the counts: without -tas_test they stay 0.
static u8	s_tas_test_kb_down[256];
static u32	s_tas_test_kb_held		= 0;
static u8	s_tas_test_btn_down[3];
static u32	s_tas_test_btn_held		= 0;

static void tas_test_input_held(u8* down, u32& held, u32 index, bool is_down)
{
	if (down[index] && !is_down)		{ down[index] = 0; --held; }
	else if (!down[index] && is_down)	{ down[index] = 1; ++held; }
}

static bool tas_test_input_due(const STASTestInput& r)
{
	switch (r.when)
	{
	case eTASTestInputNow:			return true;
	case eTASTestInputFrame:		return Device.dwFrame >= r.value;
	case eTASTestInputScriptTick:	{ const int st = TASReplayerScriptTick(); return st >= 0 && u32(st) >= r.value; }
	}
	return false;
}

static bool tas_test_input_any_due(int device)
{
	if (s_tas_test_input.empty())
		return false;
	for (xr_vector<STASTestInput>::const_iterator it = s_tas_test_input.begin(); it != s_tas_test_input.end(); ++it)
		if (it->device == device && tas_test_input_due(*it))
			return true;
	return false;
}

static void tas_test_input_log(const DIDEVICEOBJECTDATA& d, int device, bool delivered)
{
	string128 what;
	if (device == eTASTestInputKeyboard)
		sprintf_s(what, sizeof(what), "key dik=%u %s", d.dwOfs, (d.dwData & 0x80) ? "down" : "up");
	else switch (d.dwOfs)
	{
	case DIMOFS_X:			sprintf_s(what, sizeof(what), "move x=%d", int(d.dwData));	break;
	case DIMOFS_Y:			sprintf_s(what, sizeof(what), "move y=%d", int(d.dwData));	break;
	case DIMOFS_Z:			sprintf_s(what, sizeof(what), "wheel z=%d", int(d.dwData));	break;
	case DIMOFS_BUTTON0:	sprintf_s(what, sizeof(what), "btn 0 %s", (d.dwData & 0x80) ? "down" : "up");	break;
	case DIMOFS_BUTTON1:	sprintf_s(what, sizeof(what), "btn 1 %s", (d.dwData & 0x80) ? "down" : "up");	break;
	case DIMOFS_BUTTON2:	sprintf_s(what, sizeof(what), "btn 2 %s", (d.dwData & 0x80) ? "down" : "up");	break;
	default:				sprintf_s(what, sizeof(what), "mouse ofs=%u data=%u", d.dwOfs, d.dwData);	break;
	}
	Msg("[tas_test] input %s st=%d f=%u g=%I64u delivered=%d", what, TASReplayerScriptTick(), Device.dwFrame, g_tas_tick, delivered ? 1 : 0);
}

// Appends the due records of the device to od[n..cap) in queue order and removes them from the queue.
static DWORD tas_test_input_take(DIDEVICEOBJECTDATA* od, DWORD n, DWORD cap, int device, u32 now)
{
	if (s_tas_test_input.empty())
		return n;
	for (xr_vector<STASTestInput>::iterator it = s_tas_test_input.begin(); it != s_tas_test_input.end() && n < cap; )
	{
		if (it->device != device || !tas_test_input_due(*it))
		{
			++it;
			continue;
		}
		DIDEVICEOBJECTDATA& d	= od[n++];
		ZeroMemory				(&d, sizeof(d));
		d.dwOfs					= it->ofs;
		d.dwData				= it->data;
		d.dwTimeStamp			= now;
		it						= s_tas_test_input.erase(it);
	}
	return n;
}

static bool g_exclusive	= true;
void on_error_dialog			(bool before)
{
	if (!pInput || !g_exclusive)
		return;

	pInput->exclusive_mode		(!before);
}

CInput::CInput						( BOOL bExclusive, int deviceForInit)
{
	g_exclusive							= !!bExclusive;

	Log("Starting INPUT device...");

	pDI 								=	NULL;
	pMouse								=	NULL;
	pKeyboard							=	NULL;

	//=====================Mouse
	mouse_property.mouse_dt				=	25;

	ZeroMemory							( mouseState,	sizeof(mouseState) );
	ZeroMemory							( KBState,		sizeof(KBState) );
	ZeroMemory							( timeStamp,	sizeof(timeStamp) );
	ZeroMemory							( timeSave,		sizeof(timeStamp) );
	ZeroMemory							( offs,			sizeof(offs) );

	//===================== Dummy pack
	iCapture	(&dummyController);

	if (!pDI) CHK_DX(DirectInput8Create( GetModuleHandle(NULL), DIRECTINPUT_VERSION, IID_IDirectInput8, (void**)&pDI, NULL ));

	// KEYBOARD
	if (deviceForInit & keyboard_device_key)
		CHK_DX(CreateInputDevice(
		&pKeyboard, 	GUID_SysKeyboard, 	&c_dfDIKeyboard,
		((bExclusive)?DISCL_EXCLUSIVE:DISCL_NONEXCLUSIVE) | DISCL_FOREGROUND,
		KEYBOARDBUFFERSIZE ));

	// MOUSE
	if (deviceForInit & mouse_device_key)
		CHK_DX(CreateInputDevice(
		&pMouse,		GUID_SysMouse,		&c_dfDIMouse,
		((bExclusive)?DISCL_EXCLUSIVE:DISCL_NONEXCLUSIVE) | DISCL_FOREGROUND | DISCL_NOWINKEY,
		MOUSEBUFFERSIZE ));

	Debug.set_on_dialog				(&on_error_dialog);

#ifdef ENGINE_BUILD
	Device.seqAppActivate.Add		(this);
	Device.seqAppDeactivate.Add		(this);
	Device.seqFrame.Add				(this, REG_PRIORITY_HIGH);
#endif
}

CInput::~CInput(void)
{
#ifdef ENGINE_BUILD
	Device.seqFrame.Remove			(this);
	Device.seqAppDeactivate.Remove	(this);
	Device.seqAppActivate.Remove	(this);
#endif
	//_______________________

	// Unacquire and release the device's interfaces
	if( pMouse ){
		pMouse->Unacquire();
		_RELEASE	(pMouse);
	}

	if( pKeyboard ){
		pKeyboard->Unacquire();
		_RELEASE	(pKeyboard);
	}

	_SHOW_REF	("Input: ",pDI);
	_RELEASE	(pDI);
}

//-----------------------------------------------------------------------------
// Name: CreateInputDevice()
// Desc: Create a DirectInput device.
//-----------------------------------------------------------------------------
HRESULT CInput::CreateInputDevice( LPDIRECTINPUTDEVICE8* device, GUID guidDevice, const DIDATAFORMAT* pdidDataFormat, u32 dwFlags, u32 buf_size )
{
	// Obtain an interface to the input device
//.	CHK_DX( pDI->CreateDeviceEx( guidDevice, IID_IDirectInputDevice8, (void**)device, NULL ) );
	CHK_DX( pDI->CreateDevice( guidDevice, /*IID_IDirectInputDevice8,*/ device, NULL ) );

	// Set the device data format. Note: a data format specifies which
	// controls on a device we are interested in, and how they should be
	// reported.
	CHK_DX((*device)->SetDataFormat( pdidDataFormat ) );

	// Set the cooperativity level to let DirectInput know how this device
	// should interact with the system and with other DirectInput applications.
	HRESULT _hr = (*device)->SetCooperativeLevel( Device.m_hWnd, dwFlags );
	if (FAILED(_hr) && (_hr==E_NOTIMPL)) Msg("! INPUT: Can't set coop level. Emulation???");
	else R_CHK(_hr);

	// setup the buffer size for the keyboard data
	DIPROPDWORD				dipdw;
	dipdw.diph.dwSize		= sizeof(DIPROPDWORD);
	dipdw.diph.dwHeaderSize = sizeof(DIPROPHEADER);
	dipdw.diph.dwObj		= 0;
	dipdw.diph.dwHow		= DIPH_DEVICE;
	dipdw.dwData			= buf_size;

	CHK_DX( (*device)->SetProperty( DIPROP_BUFFERSIZE, &dipdw.diph ) );

	return S_OK;
}

//-----------------------------------------------------------------------

void CInput::SetAllAcquire( BOOL bAcquire )
{
	if (pMouse)		bAcquire ? pMouse->Acquire() 	: pMouse->Unacquire();
	if (pKeyboard)	bAcquire ? pKeyboard->Acquire()	: pKeyboard->Unacquire();
}

void CInput::SetMouseAcquire( BOOL bAcquire )
{
	if (pMouse)		bAcquire ? pMouse->Acquire() : pMouse->Unacquire();
}
void CInput::SetKBDAcquire( BOOL bAcquire )
{
	if (pKeyboard)	bAcquire ? pKeyboard->Acquire()	: pKeyboard->Unacquire();
}
//-----------------------------------------------------------------------
bool CInput::tas_passthrough( int dik ) const
{
	return (dik==DIK_GRAVE) || (dik==DIK_F4) || (dik==DIK_LMENU) || (dik==DIK_RMENU) || (dik==DIK_ESCAPE);
}

// The console is not game input: while it has focus every key and mouse event reaches it,
// so commands (tas_replayer_stop, tas_block_real_input 0, ...) can be typed during a replay.
// The same holds for the TAS editor's receiver (TASInputSetExemptReceiver), set only while an
// editor session is open.
bool CInput::tas_blocked( ) const
{
	if (!g_tas_block_real_input)	return false;
	if (cbStack.empty())			return true;
	IInputReceiver* exempt			= TASInputExemptReceiver();
	return cbStack.back() != (IInputReceiver*)Console && (!exempt || cbStack.back() != exempt);
}

IC bool CInput::deliver_key( int dik ) const
{
	return !tas_blocked() || tas_passthrough(dik);
}

void CInput::ReleaseAllRealInputs( )
{
	if (cbStack.empty())		return;
	for (int i = 0; i < COUNT_KB_BUTTONS; i++ )
		if (KBState[i] && !tas_passthrough(i))	cbStack.back()->IR_OnKeyboardRelease( i );
	for (int b = 0; b < COUNT_MOUSE_BUTTONS; b++ )
		if (mouseState[b])		cbStack.back()->IR_OnMouseRelease( b );
}

BOOL b_altF4 = FALSE;
void CInput::KeyUpdate	( )
{
	HRESULT						hr;
	DWORD dwElements			= KEYBOARDBUFFERSIZE;
	DIDEVICEOBJECTDATA			od[KEYBOARDBUFFERSIZE + TAS_TEST_INPUT_EXTRA];
	DWORD key					= 0;

	VERIFY(pKeyboard);

	// A device that cannot be read (a background test game) still takes the due synthetic records (-tas_test).
	hr = pKeyboard->GetDeviceData( sizeof(DIDEVICEOBJECTDATA), &od[0], &dwElements, 0 );
	if (( hr == DIERR_INPUTLOST )||( hr == DIERR_NOTACQUIRED )){
		hr = pKeyboard->Acquire();
		if ( hr != S_OK ) { if (!tas_test_input_any_due(eTASTestInputKeyboard) && !s_tas_test_kb_held) return; dwElements = 0; }
		else {
		hr = pKeyboard->GetDeviceData( sizeof(DIDEVICEOBJECTDATA), &od[0], &dwElements, 0 );
		if ( hr != S_OK ) { if (!tas_test_input_any_due(eTASTestInputKeyboard) && !s_tas_test_kb_held) return; dwElements = 0; }
		}
	}
	if (g_srm_demo_on)	SRMDemoOnDeviceData(0, od, sizeof(od[0]), SUCCEEDED(hr) ? dwElements : 0, hr);	// srm demo hook 11: keyboard records before any injection; a failed read left od unwritten
	const DWORD tas_dev_elements	= dwElements;
	dwElements					= tas_test_input_take(od, dwElements, KEYBOARDBUFFERSIZE + TAS_TEST_INPUT_EXTRA, eTASTestInputKeyboard, dwCurTime);
	if (dwElements > tas_dev_elements)	SRMDemoNoteFeature(SRMD_FEATURE_SYNTHETIC_INPUT, 0);	// a demo says that keys were injected (keyboard)

	for (u32 i = 0; i < dwElements; i++)
	{
		key					= od[i].dwOfs;
		KBState[key]		= od[i].dwData & 0x80;
		if (i >= tas_dev_elements)	{ tas_test_input_log(od[i], eTASTestInputKeyboard, deliver_key(key)); if (key < 256) tas_test_input_held(s_tas_test_kb_down, s_tas_test_kb_held, key, KBState[key] != 0); }
		if (g_srm_demo_on && deliver_key(key))	SRMDemoOnInputDelivered(KBState[key] ? 0 : 1, key, 0, 0);	// srm demo hook 12: key press or release
		if ( KBState[key] && deliver_key(key))	cbStack.back()->IR_OnKeyboardPress	( key );
		if (!KBState[key] && deliver_key(key))	cbStack.back()->IR_OnKeyboardRelease	( key );
	}
	if (g_srm_demo_on)	for (u32 i = 0; i < COUNT_KB_BUTTONS; i++)	if (KBState[i] && deliver_key(i))	SRMDemoOnInputDelivered(2, i, 0, 0);	// srm demo hook 12: key hold
	for (u32 i = 0; i < COUNT_KB_BUTTONS; i++ )
		if (KBState[i] && deliver_key(i)) cbStack.back()->IR_OnKeyboardHold( i );

	if(!b_altF4 && iGetAsyncKeyState(DIK_F4) && (iGetAsyncKeyState(DIK_RMENU) || iGetAsyncKeyState(DIK_LMENU)))
	{
		b_altF4				= TRUE;
		Engine.Event.Defer	("KERNEL:disconnect");
		Engine.Event.Defer	("KERNEL:quit");
	}
}

bool CInput::get_dik_name(int dik, LPSTR dest_str, int dest_sz)
{
	DIPROPSTRING keyname;
	keyname.diph.dwSize			= sizeof(DIPROPSTRING);
	keyname.diph.dwHeaderSize	= sizeof(DIPROPHEADER);
	keyname.diph.dwObj			= static_cast<DWORD>(dik);
	keyname.diph.dwHow			= DIPH_BYOFFSET; // DIPH_BYID; //DIPH_DEVICE;//
	HRESULT hr = pKeyboard->GetProperty(DIPROP_KEYNAME, &keyname.diph);
	if(FAILED(hr))
		return false;

	const wchar_t* wct			= keyname.wsz;
	if(0==wcslen(wct))
		return					false;

	size_t cnt					= wcstombs(dest_str, wct, dest_sz);
//.	Msg("dik_name for[%d], is w[%S] ch[%s]", dik, wct, dest_str);
	if(cnt==-1)
	{
		Msg("! cant convert dik_name for dik[%d], prop=[%S]", dik, wct);
		return					false;
	}
	return						(cnt!=-1);
}

BOOL CInput::iGetAsyncKeyState( int dik )
{
	return !!KBState[dik];
}

BOOL CInput::iGetAsyncBtnState( int btn )
{
	return !!mouseState[btn];
}

void CInput::MouseUpdate( )
{
	HRESULT hr;
	DWORD dwElements	= MOUSEBUFFERSIZE;
	DIDEVICEOBJECTDATA	od[MOUSEBUFFERSIZE + TAS_TEST_INPUT_EXTRA];

	VERIFY(pMouse);

	// A device that cannot be read (a background test game) still takes the due synthetic records (-tas_test).
	hr = pMouse->GetDeviceData( sizeof(DIDEVICEOBJECTDATA), &od[0], &dwElements, 0 );
	if (( hr == DIERR_INPUTLOST )||( hr == DIERR_NOTACQUIRED )){
		hr = pMouse->Acquire();
		if ( hr != S_OK ) { if (!tas_test_input_any_due(eTASTestInputMouse) && !s_tas_test_btn_held) return; dwElements = 0; }
		else {
		hr = pMouse->GetDeviceData( sizeof(DIDEVICEOBJECTDATA), &od[0], &dwElements, 0 );
		if ( hr != S_OK ) { if (!tas_test_input_any_due(eTASTestInputMouse) && !s_tas_test_btn_held) return; dwElements = 0; }
		}
	};
	if (g_srm_demo_on)	SRMDemoOnDeviceData(1, od, sizeof(od[0]), SUCCEEDED(hr) ? dwElements : 0, hr);	// srm demo hook 11: mouse records before any injection; a failed read left od unwritten
	const DWORD tas_dev_elements	= dwElements;
	dwElements			= tas_test_input_take(od, dwElements, MOUSEBUFFERSIZE + TAS_TEST_INPUT_EXTRA, eTASTestInputMouse, dwCurTime);
	if (dwElements > tas_dev_elements)	SRMDemoNoteFeature(SRMD_FEATURE_SYNTHETIC_INPUT, 0);	// a demo says that keys were injected (mouse)
	for (DWORD t = tas_dev_elements; t < dwElements; ++t)
	{
		tas_test_input_log(od[t], eTASTestInputMouse, !tas_blocked());
		if (od[t].dwOfs >= DIMOFS_BUTTON0 && od[t].dwOfs <= DIMOFS_BUTTON2)
			tas_test_input_held(s_tas_test_btn_down, s_tas_test_btn_held, od[t].dwOfs - DIMOFS_BUTTON0, (od[t].dwData & 0x80) != 0);
	}
	BOOL				mouse_prev[COUNT_MOUSE_BUTTONS];

	mouse_prev[0]		= mouseState[0];
	mouse_prev[1]		= mouseState[1];
	mouse_prev[2]		= mouseState[2];

	offs[0] = offs[1] = offs[2] = 0;
	for (u32 i = 0; i < dwElements; i++){
		if (g_srm_demo_on && !tas_blocked() && od[i].dwOfs >= DIMOFS_BUTTON0 && od[i].dwOfs <= DIMOFS_BUTTON2)	SRMDemoOnInputDelivered((od[i].dwData & 0x80) ? 3 : 4, od[i].dwOfs - DIMOFS_BUTTON0, 0, 0);	// srm demo hook 12: mouse button
		switch (od[i].dwOfs){
		case DIMOFS_X:	offs[0]	+= od[i].dwData; timeStamp[0] = od[i].dwTimeStamp;	break;
		case DIMOFS_Y:	offs[1]	+= od[i].dwData; timeStamp[1] = od[i].dwTimeStamp;	break;
		case DIMOFS_Z:	offs[2]	+= od[i].dwData; timeStamp[2] = od[i].dwTimeStamp;	break;
		case DIMOFS_BUTTON0:
			if ( od[i].dwData & 0x80 )	{ mouseState[0] = TRUE;				if (!tas_blocked()) cbStack.back()->IR_OnMousePress(0);		}
			if ( !(od[i].dwData & 0x80)){ mouseState[0] = FALSE;			if (!tas_blocked()) cbStack.back()->IR_OnMouseRelease(0);	}
			break;
		case DIMOFS_BUTTON1:
			if ( od[i].dwData & 0x80 )	{ mouseState[1] = TRUE;				if (!tas_blocked()) cbStack.back()->IR_OnMousePress(1);		}
			if ( !(od[i].dwData & 0x80)){ mouseState[1] = FALSE;			if (!tas_blocked()) cbStack.back()->IR_OnMouseRelease(1);	}
			break;
		case DIMOFS_BUTTON2:
			if ( od[i].dwData & 0x80 )	{ mouseState[2] = TRUE;				if (!tas_blocked()) cbStack.back()->IR_OnMousePress(2);		}
			if ( !(od[i].dwData & 0x80)){ mouseState[2] = FALSE;			if (!tas_blocked()) cbStack.back()->IR_OnMouseRelease(2);	}
			break;
		}
	}

	if (g_srm_demo_on && !tas_blocked())	for (u32 b = 0; b < 3; b++)	if (mouseState[b] && mouse_prev[b])	SRMDemoOnInputDelivered(5, b, 0, 0);	// srm demo hook 12: mouse hold
	if (mouseState[0] && mouse_prev[0])
	{
		if (!tas_blocked()) cbStack.back()->IR_OnMouseHold(0);

	}

	if (mouseState[1] && mouse_prev[1])		
	{
		if (!tas_blocked()) cbStack.back()->IR_OnMouseHold(1);
	}

	if (mouseState[2] && mouse_prev[2])		
	{
		if (!tas_blocked()) cbStack.back()->IR_OnMouseHold(2);
	}
	if ( dwElements ){
		if (g_srm_demo_on && !tas_blocked())	{ if (offs[0] || offs[1]) SRMDemoOnInputDelivered(6, 0, offs[0], offs[1]); if (offs[2]) SRMDemoOnInputDelivered(7, 0, offs[2], 0); }	// srm demo hook 12: move, wheel
		if ((offs[0] || offs[1]) && !tas_blocked()) cbStack.back()->IR_OnMouseMove	( offs[0], offs[1] );
		if (offs[2] && !tas_blocked())			cbStack.back()->IR_OnMouseWheel	( offs[2] );
	} else {
		if (timeStamp[1] && ((dwCurTime-timeStamp[1])>=mouse_property.mouse_dt))	{ timeStamp[1] = 0; if (!tas_blocked()) cbStack.back()->IR_OnMouseStop(DIMOFS_Y, 0); }
		if (timeStamp[0] && ((dwCurTime-timeStamp[0])>=mouse_property.mouse_dt))	{ timeStamp[0] = 0; if (!tas_blocked()) cbStack.back()->IR_OnMouseStop(DIMOFS_X, 0); }
	}
}

//-------------------------------------------------------
void CInput::iCapture(IInputReceiver *p)
{
	VERIFY(p);
	if (pMouse) 	MouseUpdate();
    if (pKeyboard) 	KeyUpdate();

    // change focus
	if (!cbStack.empty())
		cbStack.back()->IR_OnDeactivate();
	cbStack.push_back(p);
	cbStack.back()->IR_OnActivate();

	// prepare for _new_ controller
	ZeroMemory			( timeStamp,	sizeof(timeStamp) );
	ZeroMemory			( timeSave,		sizeof(timeStamp) );
	ZeroMemory			( offs,			sizeof(offs) );
}

void CInput::iRelease(IInputReceiver *p)
{
	if (p == cbStack.back())
	{
		cbStack.back()->IR_OnDeactivate();
		cbStack.pop_back();
		IInputReceiver * ir = cbStack.back();
		ir->IR_OnActivate();
	}else{// we are not topmost receiver, so remove the nearest one
		u32 cnt = cbStack.size();
		for(;cnt>0;--cnt)
			if( cbStack[cnt-1] == p ){
				xr_vector<IInputReceiver*>::iterator it = cbStack.begin();
				std::advance	(it,cnt-1);
				cbStack.erase	(it);
				break;
			}
	}
}

void CInput::OnAppActivate		(void)
{
	if (CurrentIR())
		CurrentIR()->IR_OnActivate();

	SetAllAcquire	( true );
	ZeroMemory		( mouseState,	sizeof(mouseState) );
	ZeroMemory		( KBState,		sizeof(KBState) );
	ZeroMemory		( timeStamp,	sizeof(timeStamp) );
	ZeroMemory		( timeSave,		sizeof(timeStamp) );
	ZeroMemory		( offs,			sizeof(offs) );
}

void CInput::OnAppDeactivate	(void)
{
	if (CurrentIR())
		CurrentIR()->IR_OnDeactivate();

	SetAllAcquire	( false );
	ZeroMemory		( mouseState,	sizeof(mouseState) );
	ZeroMemory		( KBState,		sizeof(KBState) );
	ZeroMemory		( timeStamp,	sizeof(timeStamp) );
	ZeroMemory		( timeSave,		sizeof(timeStamp) );
	ZeroMemory		( offs,			sizeof(offs) );
}

void CInput::OnFrame			(void)
{
	Device.Statistic->Input.Begin			();
	dwCurTime		= Device.TimerAsync_MMT	();
	static BOOL s_prev_block		= FALSE;
	if (g_tas_block_real_input && !s_prev_block)	ReleaseAllRealInputs	();
	s_prev_block	= g_tas_block_real_input;
	if (pKeyboard)	KeyUpdate				();
	if (pMouse)		MouseUpdate				();
	Device.Statistic->Input.End				();
}

IInputReceiver*	 CInput::CurrentIR()
{
	if(cbStack.size())
		return cbStack.back();
	else
		return NULL;
}

void CInput::exclusive_mode			(const bool &exclusive)
{
	pKeyboard->SetCooperativeLevel	(
		Device.m_hWnd, 
		(exclusive ? DISCL_EXCLUSIVE : DISCL_NONEXCLUSIVE) | DISCL_FOREGROUND
	);

	pMouse->SetCooperativeLevel		(
		Device.m_hWnd, 
		(exclusive ? DISCL_EXCLUSIVE : DISCL_NONEXCLUSIVE) | DISCL_FOREGROUND | DISCL_NOWINKEY
	);
}
