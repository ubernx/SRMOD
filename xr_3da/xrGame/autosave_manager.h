////////////////////////////////////////////////////////////////////////////
//	Module 		: autosave_manager.h
//	Created 	: 04.11.2004
//  Modified 	: 04.11.2004
//	Author		: Dmitriy Iassenev
//	Description : Autosave manager
////////////////////////////////////////////////////////////////////////////

#pragma once

class CAutosaveManager : public ISheduled {
private:
	typedef ISheduled inherited;

private:
	u32				m_autosave_interval;
	u32				m_last_autosave_time;
	u32				m_delay_autosave_interval;
	u32				m_not_ready_count;

public:
						CAutosaveManager		();
	virtual				~CAutosaveManager		();
	virtual	shared_str	shedule_Name			() const		{ return shared_str("autosave_manager"); };
	virtual	void		shedule_Update			(u32 dt);
	virtual float		shedule_Scale			();
	virtual bool		shedule_Needed			()				{return true;};

public:
	IC		u32		autosave_interval		() const;
	IC		u32		last_autosave_time		() const;
	IC		u32		not_ready_count			() const;
	IC		void	inc_not_ready			();
	IC		void	dec_not_ready			();
	IC		void	update_autosave_time	();
	IC		void	delay_autosave			();
	IC		bool	ready_for_autosave		();
	// A test aid of the TAS editor's dev host ("tas_editor_dev autosave_due"): the autosave is due at once.
			void	tas_make_due			()				{ m_last_autosave_time = Device.dwTimeGlobal - m_autosave_interval - 1; }
};

#include "autosave_manager_inline.h"