#pragma once

// The read-back ring of a render job (design I.6). Engine header: include
// it after the engine's stdafx.h. Main thread only.
//
// Each slot is a target on the card and a system-memory surface of the same size. The copy of a frame is queued in the
// same frame and its surface is locked one frame later: the lock is what waits for the card, not the copy.
//
//   draw or StretchRect into Target();  Queue(frame);
//   while (Ready(last frame?))  if (Lock(frame)) { take the bytes; Unlock(); } else stop the job with an error (I.10)
// Going on after a failed Lock would leave the film one frame short, and its sound would not fit any more.
//
// A frame above 64 MiB gets one slot instead of two and is locked at once, because the address space has hardly room for
// two such blocks. That is slower, and the loop above is the same.

class CSrmReadback
{
public:
	struct SFrame { const u8* bytes; u32 pitch, frame; };

	static u32			FrameBytes	(u32 w, u32 h)	{ return w * h * 4; }		// of a format with 4 bytes per pixel

	bool				Create		(u32 w, u32 h, D3DFORMAT format);			// format: 4 bytes per pixel
	void				Release		();											// also before a device reset
	u32					Slots		() const		{ return m_slots; }
	IDirect3DSurface9*	Target		()				{ return m_slot[m_next].target; }
	bool				Queue		(u32 frame);
	// TRUE: Lock gives the oldest frame. drain: the last frame is in, hand out the rest.
	bool				Ready		(bool drain) const	{ return m_pending && (drain || m_pending == m_slots); }
	bool				Lock		(SFrame& out);								// FALSE: the device failed, the frame is lost, the job has to stop; no Unlock
	void				Unlock		();

private:
	struct SSlot { IDirect3DSurface9* target; IDirect3DSurface9* memory; u32 frame; };
	SSlot				m_slot[2];
	u32					m_slots, m_next, m_pending;
	// No constructor: objects are static (all zero) or cleared by Release.
};
