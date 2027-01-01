// What srm_pure (SrmPure.h) does with settings and commands of the stock game.

#include "stdafx.h"
#include "../SrmPure.h"
#include "../srm_demo/SRMFrameHost.h"
#include "PhysicsCommon.h"
#include "PHWorld.h"
#include "Level.h"
#include "../CameraManager.h"

extern int g_dwEventDelay;				// console_commands.cpp, g_eventdelay

namespace
{
	const float	c_stock_step		= 0.01f;		// Physics.cpp, fixed_step
	const float	c_stock_frequency	= 100.f;		// what ph_frequency shows then

	void iterations_changed()
	{
		dWorldSetQuickStepNumIterations	(NULL, phIterations);
	}

	// SetStep starts the frame's rest anew, so it is called for a real change only.
	void frequency_apply(LPCSTR text)
	{
		const float step			= text ? 1.f / float(atof(text)) : c_stock_step;
		if (step != float(fixed_step))
			CPHWorld::SetStep		(step);
	}

	BOOL		s_weather_by_command	= FALSE;

	BOOL weather_active(char*, u32)
	{
		return g_pGameLevel && s_weather_by_command;
	}

	// A flight of the camera (demo_play) ends. The time keys are allowed in runs: the factor of the game time stays as it is.
	void after(BOOL on)
	{
		if (on && g_pGameLevel)
			Level().Cameras().RemoveCamEffector	(cefDemo);
	}

	BOOL test_flag_active(char*, u32)
	{
		return SRMTestFlag();
	}
}

// sv_setweather has set the weather, or the game's scripts have. They do it at every load, when the actor has come, and on a new day of
// the game; until then the weather of the command stays, also at srm_pure 1.
void SrmPureWeatherByCommand(BOOL by_command)
{
	s_weather_by_command			= by_command;
}

void SrmPureStockRegister()
{
	const float frequency			= c_stock_frequency;
	SSrmPureRow row_frequency		= { "ph_frequency", NULL, *(const u32*)&frequency, frequency_apply, SPR_TEXT, NULL };
	SSrmPureRow row_iterations		= { "ph_iterations", &phIterations, 18, NULL, 0, iterations_changed };
	SSrmPureRow row_event_delay		= { "g_eventdelay", &g_dwEventDelay, 0, NULL, 0, NULL };
	SrmPureAddRow					(row_frequency);
	SrmPureAddRow					(row_iterations);
	SrmPureAddRow					(row_event_delay);

	SrmPureAddBlocked				("sv_setenvtime", NULL);
	SrmPureAddBlocked				("sv_setweather", NULL);
	SrmPureAddBlocked				("demo_play", NULL);

	SrmPureAddFact					("-srm_test", test_flag_active);
	SrmPureAddFact					("weather set by hand (load a save)", weather_active, TRUE);

	SrmPureAddSwitch				(NULL, NULL, after);
}
