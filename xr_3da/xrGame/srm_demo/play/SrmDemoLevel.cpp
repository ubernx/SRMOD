// The level of an open demo (SrmDemoLevel.h, design 2026-12-14-srm-demos, G.2). Part of SrmGameUnitPlay.cpp.

#include "SrmDemoLevel.h"
#include "SrmEffectorRuntime.h"
#include "SrmSession.h"
#include "../../MainMenu.h"
#include "../../../x_ray.h"
#include "../../../resourcemanager.h"
#include "../../../IGame_Persistent.h"
#include "../../../environment.h"
#include "../../../render.h"

// As CLevel's: the loading runs as events of its own, one per iteration of Run, with the loading screen between them. Not
// called: PreStart and Start of the persistent game (they would prefetch every object and model), the HUD's Load (the
// interface of an actor), OnConnected, the AI maps, the Lua level process, the physics world.
BOOL CSrmDemoLevel::net_Start(LPCSTR op_server, LPCSTR)
{
	pApp->LoadBegin				();				// ended by start_done
	net_start_result_total		= TRUE;
	m_name						= op_server;	// Load needs it
	g_loading_events.push_back	(LOADING_EVENT(this, &CSrmDemoLevel::start_load));
	g_loading_events.push_back	(LOADING_EVENT(this, &CSrmDemoLevel::start_scene));
	g_loading_events.push_back	(LOADING_EVENT(this, &CSrmDemoLevel::start_done));
	return TRUE;
}

bool CSrmDemoLevel::start_load()
{
	const int id				= pApp->Level_ID(*m_name);
	net_start_result_total		= id >= 0 && Load(u32(id));
	return true;
}

// What the demo names is made while the textures are still deferred: they come with those of the level.
bool CSrmDemoLevel::start_scene()
{
	if (!net_start_result_total)
		return true;
	if (!srmd::play::Session().LevelPreload())
		return false;							// again in the next iteration
	g_pGamePersistent->LoadTitle				("st_loading_textures");
	Device.Resources->DeferredLoad				(FALSE);
	Device.Resources->DeferredUpload			();
	LL_CheckTextures							();
	return true;
}

bool CSrmDemoLevel::start_done()
{
	pApp->LoadEnd				();
	pApp->destroy_loading_shaders	();
	if (!net_start_result_total)
	{
		srmd::play::Session().Close	("its level cannot be loaded");
		return true;
	}
	Device.Resources->DestroyNecessaryTextures	();
	Memory.mem_compact			();
	// A known light for a demo without a weather of this installation: noon, and the clock of the sky stands.
	CEnvironment& environment	= g_pGamePersistent->Environment();
	environment.SetGameTime		(12.f * 3600.f, 0.f);
	const CEnvironment::EnvsMapIt cycle	= environment.WeatherCycles.find(shared_str("default"));
	if (cycle != environment.WeatherCycles.end())
		environment.SetWeather	(cycle->first, true);
	else if (environment.CurrentCycleName.size())
		environment.SetWeather	(environment.CurrentCycleName, true);
	srmd::play::Session().LevelReady	();
	return true;
}

// Never CLevel's: it asks for the client game.
void CSrmDemoLevel::net_Stop()
{
	srmd::EffectorStop();
	// Level models such as meshes\brkbl#3 are found by name only: the next level would get those of this one. When
	// something stood for a missing file, everything in the pool goes, so that no later game meets it.
	const bool replaced			= SRMMissingCount(SRM_MISSING_MODEL) || SRMMissingCount(SRM_MISSING_TEXTURE) ||
								  SRMMissingCount(SRM_MISSING_MOTIONS);
	srmd::play::Session().LevelGoes	();			// also the frame host
	::Render->models_Clear		(replaced);
	::Render->clear_static_wallmarks	();
	IGame_Level::net_Stop		();
}

static void clear_black()
{
	CHK_DX						(HW.pDevice->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF000000, 1.f, 0));
}

void CSrmDemoLevel::OnRender()
{
	if (srmd::play::Session().WorldShown())
	{
		srmd::play::Session().ShowScene	();
		g_srm_effectors_opaque = srmd::EffectorOpaque;
		IGame_Level::OnRender	();
		g_srm_effectors_opaque = NULL;
		srmd::play::Session().ShowShots	();		// where CLevel draws its bullets
		srmd::EffectorFrame();
	}
	else
		clear_black				();
	srmd::play::Session().DrawLists	();
}

void CSrmDemoLevel::IR_OnKeyboardPress(int dik)
{
	srmd::play::Session().Key	(dik);
}

// -------------------------------------------------------------------------------------------------

void CSrmDemoStage::Start()
{
	Device.seqRender.Add		(this);
	IR_Capture					();
}

void CSrmDemoStage::Stop()
{
	IR_Release					();
	Device.seqRender.Remove		(this);
}

void CSrmDemoStage::OnRender()
{
	if (MainMenu()->IsActive())
		return;
	clear_black					();
	srmd::play::Session().DrawLists	();
}

void CSrmDemoStage::IR_OnKeyboardPress(int dik)
{
	srmd::play::Session().Key	(dik);
}
