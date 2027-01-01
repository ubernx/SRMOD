// The read-back ring (SrmReadback.h; design 2026-12-14-srm-demos, I.6).

#include "stdafx.h"

#include "SrmReadback.h"

namespace { const u32 kTwoSlotLimit = 64u << 20; }

bool CSrmReadback::Create(u32 w, u32 h, D3DFORMAT format)
{
	Release();
	m_slots		= FrameBytes(w, h) > kTwoSlotLimit ? 1 : 2;
	for (u32 i = 0; i < m_slots; ++i)
		if (FAILED(HW.pDevice->CreateRenderTarget(w, h, format, D3DMULTISAMPLE_NONE, 0, FALSE, &m_slot[i].target, NULL)) ||
				FAILED(HW.pDevice->CreateOffscreenPlainSurface(w, h, format, D3DPOOL_SYSTEMMEM, &m_slot[i].memory, NULL))) {
			Release();
			return false;
		}
	return true;
}

void CSrmReadback::Release()
{
	for (u32 i = 0; i < 2; ++i) {
		_RELEASE(m_slot[i].target);
		_RELEASE(m_slot[i].memory);
	}
	m_slots = m_next = m_pending = 0;
}

bool CSrmReadback::Queue(u32 frame)
{
	if (m_pending >= m_slots)
		return false;
	SSlot& slot	= m_slot[m_next];
	if (FAILED(HW.pDevice->GetRenderTargetData(slot.target, slot.memory)))
		return false;
	slot.frame	= frame;
	m_next		= (m_next + 1) % m_slots;
	++m_pending;
	return true;
}

bool CSrmReadback::Lock(SFrame& out)
{
	SSlot& slot	= m_slot[(m_next + m_slots - m_pending) % m_slots];
	D3DLOCKED_RECT rect;
	if (FAILED(slot.memory->LockRect(&rect, NULL, D3DLOCK_READONLY))) {
		--m_pending;			// the frame is lost: the caller's loop goes on with the next one
		return false;
	}
	out.bytes	= (const u8*)rect.pBits;
	out.pitch	= u32(rect.Pitch);
	out.frame	= slot.frame;
	return true;
}

void CSrmReadback::Unlock()
{
	m_slot[(m_next + m_slots - m_pending) % m_slots].memory->UnlockRect();
	--m_pending;
}
