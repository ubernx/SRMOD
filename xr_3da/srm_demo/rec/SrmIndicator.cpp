// The recording indicator and the chain code on screen (design D.7, F.7), the
// label that names what srm_pure 1 would switch off, and the notice of the main menu.
//
// The indicator with the label is a part of the recorder that draws inside hook 6: the scene is still open, the 2D list of the frame
// is closed. It fills rectangles with Clear, as the console draws its shadow: no shader, no font, no vertex buffer
// and no render state of the engine is touched, and nothing of it can reach the 2D sink.
// The notice is drawn at the same place of a frame without a take.
//
// The chain code is drawn by the speedrun timer's panel (hook P37 in SpeedrunTimer.cpp) as text in group 17, so it is on
// screen and in the demo. Main thread only.

#include "stdafx.h"

#include "../SRMDraw2D.h"
#include "SrmRecorder.h"
#include "SrmIndicator.h"
#include "SrmLabel.h"
#include "../SRMFrameHost.h"
#include "../crypto/SrmSeal.h"
#include "../format/SrmNotice.h"
#include "../../GameFont.h"
#include "../../IGame_Persistent.h"
#include "../../SrmPure.h"

extern ENGINE_API Fvector2 g_current_font_scale;

using namespace srmd;

namespace {

enum { kGroupTimer = 11, kGroupChainCode = 17, kCodeSeconds = 10, kPanelFrames = 100, kLabelAsks = 5 };

void Fill(const SPixelRect* rects, u32 count, D3DCOLOR colour)
{
	static_assert(sizeof(SPixelRect) == sizeof(D3DRECT), "a pixel rectangle is a D3DRECT");
	// A lost device fails here; the frame's own Present finds that out.
	HW.pDevice->Clear(count, (const D3DRECT*)rects, D3DCLEAR_TARGET, colour, 1.f, 0);
}

// A text in its box. The shape is made anew only when the text or the size of the picture changes.
class CTextBox
{
public:
	typedef void (*FShape)(const char* text, uint32_t width, uint32_t height, STextShape& out);
	explicit CTextBox(FShape shape) : m_shape(shape), m_width(0), m_height(0) {}
	void Changed() { m_width = 0; }
	void Draw(LPCSTR text)
	{
		if (m_width != Device.dwWidth || m_height != Device.dwHeight) {
			m_width = Device.dwWidth;
			m_height = Device.dwHeight;
			m_shape(text, m_width, m_height, m_out);
		}
		Fill(&m_out.box, 1, D3DCOLOR_XRGB(16, 16, 16));
		if (m_out.text_count)
			Fill(m_out.text, m_out.text_count, D3DCOLOR_XRGB(255, 200, 60));
	}
private:
	FShape m_shape;
	u32 m_width, m_height;
	STextShape m_out;
};

CTextBox s_label_box(LabelShape), s_notice_box(NoticeShape);

class CIndicator : public ISrmRecorderPart
{
public:
	CIndicator() : m_start(0), m_next(0), m_code_on(false), m_wait(0), m_label_next(0)
	{
		m_code[0] = 0;
		m_label[0] = 0;
		RecorderAddPart(this);
	}

	// The code of the newest seal, kept for 10 s; empty until the take has its first seal.
	LPCSTR Code()
	{
		const u64 now = RingStamp();
		if (now >= m_next) {
			SWriterStatus s;
			WriterStatus(s);
			// The writer may not have come to the start of this take yet and still tell of the one before.
			const bool ours = s.take_open && s.seals && !memcmp(s.take_id, g_srm_take_id, sizeof(g_srm_take_id));
			if (ours)
				ChainCode(s.chain, m_code);
			m_next = now + (ours ? kCodeSeconds * CPU::qpc_freq : CPU::qpc_freq / 10);
		}
		return m_code;
	}

	// The timer's panel is on screen, so the code has its place.
	void PanelDrawn() { m_wait = 0; }

	// --- ISrmRecorderPart

	virtual void TakeStart()
	{
		m_start = RingStamp();
		m_next = 0;
		m_code[0] = 0;
		m_code_on = false;
		m_wait = 0;
		m_label_next = 0;
		m_label[0] = 0;
	}

	virtual void TakeEnd() {}

	virtual void FrameMove() {}

	virtual void Present(u32 kind)
	{
		if (!kind) {
			WatchPanel();
			AskLabel();
		}
		if (m_label[0])
			s_label_box.Draw(m_label);
		if (!g_srm_rec.indicator)
			return;
		SIndicatorShape shape;
		IndicatorShape(Device.dwWidth, Device.dwHeight, (RingStamp() - m_start) / CPU::qpc_freq, shape);
		Fill(&shape.box, 1, D3DCOLOR_XRGB(16, 16, 16));
		Fill(shape.dot, shape.dot_count, D3DCOLOR_XRGB(230, 30, 30));
		Fill(shape.text, shape.text_count, D3DCOLOR_XRGB(220, 220, 220));
	}

	virtual void EpochStart() {}

private:
	// F.7 promises a code on screen, and the panel draws it: one line when the code was switched on, or the take began with
	// it, and no panel came in the next frames. Only presented game frames count: while the window is not active nothing
	// is drawn at all.
	void WatchPanel()
	{
		const bool on = g_srm_rec.chain_code != 0;
		if (on != m_code_on) {
			m_code_on = on;
			m_wait = on ? kPanelFrames : 0;
		} else if (m_wait && !--m_wait)
			Msg("! srm_demos_chain_code: the code is drawn beside the speedrun timer, and no timer was drawn (srm_timer 1 shows it)");
	}

	// What is in effect changes rarely, so it is asked five times per second. Not while a level loads (kind 1 and 2): the game
	// objects that are asked are being made then, and the label stays as it was.
	void AskLabel()
	{
		const u64 now = RingStamp();
		if (now < m_label_next)
			return;
		m_label_next = now + CPU::qpc_freq / kLabelAsks;
		LPCSTR names[kLabelNames];
		char text[kLabelText];
		u32 until_load = 0;
		const u32 total = SrmPureActive(names, kLabelNames, &until_load);
		LabelText(SrmPureOn() != FALSE, names, total, until_load, text);
		if (strcmp(text, m_label)) {
			strcpy_s(m_label, text);
			s_label_box.Changed();
		}
	}

	u64 m_start, m_next;
	char m_code[kChainCodeLength + 1];
	bool m_code_on;
	u32 m_wait;				// presented frames until the line of WatchPanel; 0: the panel was drawn, or it is said
	u64 m_label_next;
	char m_label[kLabelText];	// empty: no label
};

CIndicator s_indicator;

}	// namespace

void srmd::NoticePresent()
{
	// A demo that plays or renders, the list of the demos and an editor have an owner.
	if (SRMDemoExclusiveOwner() || g_srm_frame_host || !g_pGamePersistent || !g_pGamePersistent->m_pMainMenu || !g_pGamePersistent->m_pMainMenu->IsActive())
		return;
	static char text[1024];
	if (!text[0])
		for (u32 i = 0; i < kNoticeLines; ++i) {
			if (i)
				strcat_s(text, " ");
			strcat_s(text, NoticeLine(i, SealKeyIsDevelopment()));
		}
	s_notice_box.Draw(text);
}

// Called by the timer's panel after its flush, so that nothing is queued in the font, with size and scale set. 'left' and
// 'right' are the edges of the panel, 'y' its first row below the headings. Without room on both sides the code goes to
// the edge of the screen, over the end of the rows.
void SRMDemoDrawChainCode(CGameFont& font, float left, float right, float y)
{
	if (!g_srm_take_open || !g_srm_rec.chain_code)
		return;
	s_indicator.PanelDrawn();
	LPCSTR code = s_indicator.Code();
	if (!code[0])
		return;
	const float width = font.SizeOf_(code) * g_current_font_scale.x, gap = 0.5f * font.CurrentHeight_();
	float x = right + gap;
	if (x + width > float(Device.dwWidth))
		x = left - gap - width;
	if (x < 0.f)
		x = _max(0.f, float(Device.dwWidth) - width);
	if (g_srm_draw2d)
		g_srm_draw2d->Group(kGroupChainCode);
	font.SetColor(0xFFFFFFFF);
	font.SetAligment(CGameFont::alLeft);
	font.Out(x, y, "%s", code);
	font.OnRender();
	if (g_srm_draw2d)
		g_srm_draw2d->Group(kGroupTimer);
}
