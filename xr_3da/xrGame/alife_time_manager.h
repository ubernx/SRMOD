////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_time_manager.h
//	Created 	: 05.01.2003
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife time manager class
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "object_interfaces.h"
#include "alife_space.h"

namespace tased { struct SStateAccess; }

class CALifeTimeManager {
	friend struct tased::SStateAccess;
private:
	ALife::_TIME_ID					m_game_time;
	float							m_time_factor;
	float							m_normal_time_factor;
	u32								m_start_time;

private:
	ALife::_TIME_ID					m_start_game_time;

public:
									CALifeTimeManager		(LPCSTR		section);
	virtual							~CALifeTimeManager		();
	virtual void					save					(IWriter	&memory_stream);
	virtual void					load					(IReader	&file_stream);
			void					init					(LPCSTR		section);
	IC		void					set_time_factor			(float		time_factor);
	IC		ALife::_TIME_ID			game_time				() const;
	IC		float					time_factor				() const;
	IC		float					normal_time_factor		() const;
	// TAS: the logical clock jumped from old_time to new_time without game ticks (at lockstep
	// entry, after a load or when lockstep is switched on). An anchor taken after old_time counts as taken at old_time, and the anchor
	// moves with the clock, so the jump adds no game time.
	IC		void					tas_on_clock_jump		(u32 old_time, u32 new_time)
	{
		// As game_GameState::tas_on_clock_jump: an anchor after old_time counts as taken at
		// old_time. A clock that jumps backwards moves the anchor back instead of wrapping the
		// unsigned difference; an anchor that would go below zero stays at zero.
		if (m_start_time > old_time)
			m_start_time			= old_time;
		if (new_time >= old_time)
			m_start_time			+= new_time - old_time;
		else
			m_start_time			= m_start_time > old_time - new_time ? m_start_time - (old_time - new_time) : 0;
	}
};

#include "alife_time_manager_inline.h"