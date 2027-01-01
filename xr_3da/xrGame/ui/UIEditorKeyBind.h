#pragma once

#include "UILabel.h"
#include "UIOptionsItem.h"

class CUIColorAnimatorWrapper;

// A key box of the "TAS Editor" group on the Controls page (spec 15, G5, U6). It looks and captures
// like CUIEditKeyBind, but it reads and writes only the editor's own key table and its file
// (tas_editor/TasEdInput.h): it never runs a bind command and never touches a gameplay binding.
//
// The boxes are registered in the options group "key_binding", so that the dialog's open
// (SetCurrentValues) and Accept (SaveValues) reach them; Cancel needs nothing, because the table is
// changed only on Accept and the next open reads it again. The messages the gameplay boxes send to
// that group are ignored, and the editor boxes never send any: a key bound twice inside the editor
// group is moved between editor actions here, by the rule of the editor's table (a key belongs to
// one action of the actions with Ctrl or of those without). Esc, the console key and the mouse
// buttons the table refuses end the capture without a change.
class CUIEditorKeyBind : public CUILabel, public CUIOptionsItem
{
public:
					CUIEditorKeyBind		(int action, int slot);
	virtual			~CUIEditorKeyBind		();
	// options item
	virtual void	SetCurrentValue			();
	virtual void	SaveValue				();
	virtual	void	OnMessage				(const char* message);
	virtual bool	IsChanged				();

	// CUIWindow methods
	virtual void	Init					(float x, float y, float width, float height);
	virtual void	Update					();
	virtual bool	OnMouseDown				(int mouse_btn);
	virtual void	OnFocusLost				();
	virtual bool	OnKeyboard				(int dik, EUIMessages keyboard_action);
	// IUITextControl
	virtual void	SetText					(const char* text);

	// For the test commands (tas_editor_options, tas_editor_options_dump).
	static u32					RowCount	();
	static CUIEditorKeyBind*	Row			(u32 index);
	static CUIEditorKeyBind*	Find		(int action, int slot);
	int				Action					() const	{ return m_action; }
	int				Slot					() const	{ return m_slot; }
	LPCSTR			Key						() const	{ return m_key.c_str(); }		// the engine name of the key shown, "" for none
	bool			Editing					() const	{ return m_bEditMode; }

protected:
	void			Capture					(LPCSTR key_name);
	void			ShowKey					();
	void			EndEdit					();
	virtual void	InitTexture				(LPCSTR texture, bool horizontal = true);

	int				m_action;
	int				m_slot;
	xr_string		m_key;
	bool			m_bEditMode;
	bool			m_bChanged;

	CUIColorAnimatorWrapper*				m_pAnimation;
};

// Registers tas_editor_options and tas_editor_options_dump (called by TasEdRegisterConsoleCommands).
void UIEditorKeyBindRegisterConsoleCommands();
