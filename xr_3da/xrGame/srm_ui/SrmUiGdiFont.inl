// Definitions of SrmUiGdiFont.h. Compiled once per program.

#include <windows.h>
#include <math.h>
#include <vector>
#include "SrmUiGdiFont.h"

namespace srmui { namespace ui {

namespace gdi_detail {

const int kCodePage = 1251;             // the text encoding of the engine and of the scripts
const int kGreyLevels = 64;             // GGO_GRAY8_BITMAP gives coverage from 0 to 64
const int kFineX = 4;                   // a glyph is rasterised this many times wider than it is drawn

inline int Floor(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }     // a / b rounded down, b positive

class CGdiGlyphSource : public IGlyphSource
{
public:
	CGdiGlyphSource() : m_dc(0), m_font(0), m_stock_font(0), m_size(0), m_ascent(0)
	{
		m_face[0] = 0;
		for (int i = 0; i < 256; ++i) m_weight[i] = (unsigned char)(powf((float)i / 255.f, 1.f / kTextGamma) * 255.f + 0.5f);
	}
	virtual ~CGdiGlyphSource()
	{
		if (m_dc && m_stock_font) SelectObject(m_dc, m_stock_font);
		if (m_font) DeleteObject(m_font);
		if (m_dc) DeleteDC(m_dc);
	}
	bool Init(const wchar_t* face, const wchar_t* fallback)
	{
		m_dc = CreateCompatibleDC(NULL);
		if (!m_dc) return false;
		const wchar_t* chosen = (face && Installed(face)) ? face : (fallback ? fallback : face);
		if (!chosen) return false;
		lstrcpynW(m_face, chosen, LF_FACESIZE);
		return true;
	}
	virtual bool Metrics(int pixel_size, int& ascent, int& descent, int& line_height)
	{
		TEXTMETRICW metrics;
		if (!Select(pixel_size) || !GetTextMetricsW(m_dc, &metrics)) return false;
		ascent = metrics.tmAscent; descent = metrics.tmDescent; line_height = metrics.tmHeight + metrics.tmExternalLeading;
		return true;
	}
	virtual bool Rasterize(int pixel_size, unsigned char cp1251, SGlyphBitmap& out)
	{
		if (!Select(pixel_size)) return false;
		const char narrow = (char)cp1251;
		wchar_t wide[2] = { 0, 0 };
		if (MultiByteToWideChar(kCodePage, MB_ERR_INVALID_CHARS, &narrow, 1, wide, 2) != 1) return false;    // not a character of the code page
		// Grey levels straight from the outline: the result does not depend on the user's font
		// smoothing setting and is never ClearType. The glyph is rasterised kFineX times wider than
		// it is drawn and the columns are averaged. At its true width GDI would fit every stem to
		// whole pixels, which makes 13 px semibold thin and 15 px fat; stretched, stems keep their
		// weight to a quarter of a pixel, while heights are still fitted to whole pixel rows.
		const MAT2 stretch = { { 0, kFineX }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
		GLYPHMETRICS glyph;
		DWORD bytes = GetGlyphOutlineW(m_dc, wide[0], GGO_GRAY8_BITMAP, &glyph, 0, NULL, &stretch);
		if (bytes == GDI_ERROR) return false;
		out.advance = Floor(glyph.gmCellIncX + kFineX / 2, kFineX);
		out.x_offset = out.y_offset = 0;
		out.width = out.height = 0;
		out.coverage.clear();
		if (bytes == 0) return true;                                          // a blank: only the advance
		m_buffer.resize(bytes);
		if (GetGlyphOutlineW(m_dc, wide[0], GGO_GRAY8_BITMAP, &glyph, bytes, &m_buffer[0], &stretch) == GDI_ERROR) return false;
		const int fine_w = (int)glyph.gmBlackBoxX, height = (int)glyph.gmBlackBoxY;
		const int pitch = (fine_w + 3) & ~3;                                  // rows are padded to four bytes
		if (fine_w <= 0 || height <= 0 || (DWORD)(pitch * height) > bytes) return true;
		// Fine column x of the bitmap is left + x fine columns right of the pen.
		const int left = glyph.gmptGlyphOrigin.x;
		const int first = Floor(left, kFineX), last = Floor(left + fine_w - 1, kFineX);
		out.width = last - first + 1; out.height = height;
		out.x_offset = first; out.y_offset = m_ascent - glyph.gmptGlyphOrigin.y;
		m_sum.assign((size_t)out.width * height, 0);
		for (int y = 0; y < height; ++y)
			for (int x = 0; x < fine_w; ++x)
			{
				int level = m_buffer[(size_t)y * pitch + x];
				if (level > kGreyLevels) level = kGreyLevels;
				m_sum[(size_t)y * out.width + (Floor(left + x, kFineX) - first)] += level;
			}
		// Coverage becomes alpha through the curve of kTextGamma. The renderers blend display
		// values, not light, which makes light text on a dark panel thinner than its outline:
		// half-covered pixels come out too dark. The curve gives the face its weight back, as the
		// text renderers of browsers do. Dark text on a light fill becomes slightly heavier by it.
		out.coverage.resize(m_sum.size());
		const int full = kGreyLevels * kFineX;
		for (size_t i = 0; i < m_sum.size(); ++i) out.coverage[i] = m_weight[(m_sum[i] * 255 + full / 2) / full];
		return true;
	}

private:
	HFONT Create(const wchar_t* face, int pixel_size) const
	{
		LOGFONTW font;
		ZeroMemory(&font, sizeof(font));
		font.lfHeight = -pixel_size;                                          // negative: the height of the characters, not of the cell
		font.lfWeight = FW_SEMIBOLD;
		font.lfCharSet = DEFAULT_CHARSET;
		font.lfOutPrecision = OUT_TT_ONLY_PRECIS;                             // outlines are needed
		font.lfQuality = ANTIALIASED_QUALITY;
		font.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
		lstrcpynW(font.lfFaceName, face, LF_FACESIZE);
		return CreateFontIndirectW(&font);
	}
	// GDI silently substitutes a face it does not have; the name of what it selected tells.
	bool Installed(const wchar_t* face) const
	{
		HFONT font = Create(face, 16);
		if (!font) return false;
		wchar_t actual[LF_FACESIZE] = { 0 };
		HGDIOBJ before = SelectObject(m_dc, font);
		GetTextFaceW(m_dc, LF_FACESIZE, actual);
		SelectObject(m_dc, before);
		DeleteObject(font);
		return lstrcmpiW(actual, face) == 0;
	}
	bool Select(int pixel_size)
	{
		if (!m_dc || pixel_size < 1) return false;
		if (m_font && m_size == pixel_size) return true;
		HFONT font = Create(m_face, pixel_size);
		if (!font) return false;
		HGDIOBJ before = SelectObject(m_dc, font);
		if (!m_stock_font) m_stock_font = before;
		if (m_font) DeleteObject(m_font);
		m_font = font; m_size = pixel_size;
		TEXTMETRICW metrics;
		m_ascent = GetTextMetricsW(m_dc, &metrics) ? metrics.tmAscent : pixel_size;
		return true;
	}

	HDC m_dc;
	HFONT m_font;
	HGDIOBJ m_stock_font;               // what the device context held before the first font
	int m_size, m_ascent;
	wchar_t m_face[LF_FACESIZE];
	std::vector<unsigned char> m_buffer;
	std::vector<int> m_sum;
	unsigned char m_weight[256];        // coverage to alpha
};

}   // namespace gdi_detail

IGlyphSource* CreateGdiGlyphSource(const wchar_t* face, const wchar_t* fallback)
{
	gdi_detail::CGdiGlyphSource* source = new gdi_detail::CGdiGlyphSource();
	if (!source->Init(face, fallback))
	{
		delete source;
		return 0;
	}
	return source;
}

void DestroyGlyphSource(IGlyphSource* source)
{
	delete source;
}

}}
