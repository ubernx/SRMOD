#pragma once
#include "UIWindow.h"
#include "UILabel.h"
#include "UIListWnd.h"
#include "UIFrameWindow.h"
#include "UIEditBox.h"

class CUIXml;
class CUIScrollView;

class CUIKeyBinding : public CUIWindow 
{
public:
					CUIKeyBinding			();
	virtual			~CUIKeyBinding			();
	void			InitFromXml				(CUIXml& xml_doc, LPCSTR path);

	// For the test commands of the TAS editor's group (UIEditorKeyBind.cpp): the page built last,
	// its group titles in the order of its rows, and scrolling a row to the top or a group to the
	// middle of the view.
	static CUIKeyBinding*	Current			();
	void			DumpGroups				();
	bool			ScrollToRow				(CUIWindow* item, bool centre = false);
	bool			ScrollToGroup			(LPCSTR title);
#ifdef DEBUG
	void			CheckStructure			(CUIXml& xml_doc);
	bool			IsActionExist			(LPCSTR action, CUIXml& xml_doc);
#endif
protected:
	void			FillUpList				(CUIXml& xml_doc, LPCSTR path);

	CUILabel		m_header[3];
	CUIFrameWindow	m_frame;
	CUIScrollView*	m_scroll_wnd;
	xr_vector<CUIStatic*>	m_groups;		// the group titles, in the order of the rows
};