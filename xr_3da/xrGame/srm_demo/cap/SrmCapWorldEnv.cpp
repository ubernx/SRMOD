// Lights and weather of the game capture (SrmCapWorld.h; spec D.4, D.5 "Lights", "Weather").

#include "stdafx.h"
#include "SrmCapWorld.h"

#include "../../../IGame_Persistent.h"
#include "../../../Environment.h"
#include "../../../ISpatial.h"
#include "../../../Render.h"

namespace srmd {
namespace cap {

namespace cap_env {		// helpers of this file (C.1: one unit, a namespace per file)
u32 s_weather_slot = ~0u;
u32 s_found_bytes = 0;			// of the list of lights
}

// The environment's game time: GetGameTime exists only in the editor build.
SRMD_CAP_ROB(RGameTime, CEnvironment, float, fGameTime)

// At the world tick: the non-static lights in a box of 150 m around the camera, through the renderer's own state
// (hook 30, IRender_Light::srm_get_state). The complete list: a light that is not listed is gone. Without the hook
// (SRM_DEMO_LIGHT_STATE undefined) no fact is written and the take has no lights.
void SampleLights(ISrmSampleOut& out)
{
#ifdef SRM_DEMO_LIGHT_STATE
	static xr_vector<ISpatial*> found;		// room for a busy place at once: no growth in the first ticks (L.4)
	if (found.capacity() < 512)
		found.reserve(512);
	cap_env::s_found_bytes = (u32)(found.capacity() * sizeof(ISpatial*));
	Fvector box;
	box.set(150.f, 150.f, 150.f);
	g_SpatialSpace->q_box(found, 0, STYPE_LIGHTSOURCE, Device.vCameraPosition, box);
	const u32 bytes = sizeof(SWfLightsHead) + kWfMaxLights * sizeof(SWfLight);
	u8* const buffer = (u8*)out.Reserve(WF_LIGHTS, bytes);
	if (!buffer)
		return;
	SWfLight* const list = (SWfLight*)(buffer + sizeof(SWfLightsHead));
	u32 n = 0, over = 0;
	for (u32 i = 0; i < found.size(); ++i) {
		IRender_Light* l = found[i]->dcast_Light();
		if (!l)
			continue;
		SSrmLightState st;
		l->srm_get_state(st);
		if (st.is_static)
			continue;
		// The file's types: 0 point, 1 spot, 2 directional. Other kinds of the renderer are not recorded.
		u8 type;
		if (st.type == IRender_Light::POINT)
			type = 0;
		else if (st.type == IRender_Light::SPOT)
			type = 1;
		else if (st.type == IRender_Light::DIRECT)
			type = 2;
		else
			continue;
		if (n >= kWfMaxLights) {
			++over;
			continue;
		}
		SWfLight& w = list[n++];
		memset(&w, 0, sizeof(w));
		// The light's address is its key: a light is never moved in memory while it lives.
		w.key = (u32)(size_t)l;
		w.type = type;
		w.flags = (u8)((st.active ? WLF_ON : 0) | (st.shadow ? WLF_SHADOW : 0));
		w.position[0] = st.position.x; w.position[1] = st.position.y; w.position[2] = st.position.z;
		w.direction[0] = st.direction.x; w.direction[1] = st.direction.y; w.direction[2] = st.direction.z;
		w.right[0] = st.right.x; w.right[1] = st.right.y; w.right[2] = st.right.z;
		w.range = st.range;
		w.cone = st.cone;
		w.colour[0] = st.color.r; w.colour[1] = st.color.g; w.colour[2] = st.color.b;
		w.texture_len = CopyName(st.texture, w.texture, kWfTextureMax);
	}
	SWfLightsHead h = { n, over };
	memcpy(buffer, &h, sizeof(h));
	out.Commit(sizeof(h) + n * sizeof(SWfLight));
#else
	(void)out;
#endif
}

u32 LightBytes() { return cap_env::s_found_bytes; }

// At most 10 times a second (D.4), and at the first tick of an epoch.
void SampleWeather(ISrmSampleOut& out, u32 time_global, bool first)
{
	u32& last = cap_env::s_weather_slot;
	const u32 slot = time_global / 100;
	if (!first && slot == last)
		return;
	last = slot;
	if (!g_pGamePersistent)
		return;
	CEnvironment& env = g_pGamePersistent->Environment();
	SWfWeather* w = (SWfWeather*)out.Reserve(WF_WEATHER, sizeof(SWfWeather));
	if (!w)
		return;
	memset(w, 0, sizeof(*w));
	w->cycle_len = CopyName(env.CurrentCycleName.c_str(), w->cycle, kWfTextureMax);
	if (env.bWFX) {
		w->effect_len = CopyName(env.CurrentWeatherName.c_str(), w->effect, kWfTextureMax);
		w->effect_time = env.wfx_time;
	}
	w->game_time = env.*Rob(RGameTime());
	w->time_factor = env.fTimeFactor;
	w->wind = env.wind_strength_factor;
	w->rain = env.CurrentEnv.rain_density;
	out.Commit(sizeof(SWfWeather));
}

}	// namespace cap
}	// namespace srmd
