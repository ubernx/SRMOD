// Lights, weather and particles of an open demo (SrmFx.h, design 2026-12-14-srm-demos, G.4, G.6). Part of SrmGameUnitPlay.cpp.

#include "SrmFx.h"
#include "SrmSession.h"
#include "../../../Environment.h"
#include "../../../render.h"
#include "../../../ParticleCustom.h"
#include "../../../srm_demo/SRMBoltShow.h"

ENGINE_API extern BOOL g_srm_rain_reset;			// Rain.cpp
ENGINE_API extern BOOL g_srm_flare_reset;			// xr_efflensflare.cpp

namespace srmd { namespace play {

namespace fx_detail {

const u64		c_jump_us		= 1000000;			// G.6: a longer way is a seek
const float		c_day			= 86400.f;
const u32		c_step_ms		= 33;
// A looped effect begins at most 6 s before the time. The 4 s of G.6 are too short: the particles of the game's fog and
// leaves live for 5 s, so a picture after a seek lacked the oldest ones.
const s64		c_looped_steps	= 182;
// Many sources of the game want more particles at a time than they may hold (the fog: 8 a second for 5 s, at most 18). Each goes
// on when a particle dies, so the ages depend on the whole past and no such window meets them. An effect that began in the take
// less than 20 s before is therefore simulated from its start, the latest ones first, as far as this many more steps reach. With
// an older one a part of its past would gain nearly nothing.
const u32		c_more_steps	= 8000;
const s64		c_level_us		= 3000000;			// the effects of the level itself begin up to 1.4 s after its segment
const s64		c_most_steps	= 606;				// 20 s: a one-shot effect that began before is over
const u64		c_rest_us		= 150000;			// while the time jumps or runs back no effect is built
const u32		c_fixed_ids		= 0x80000000;		// the effects of level.ps_static count from here

float seconds(u64 us)
{
	return float(u32(us / 1000000)) + float(u32(us % 1000000)) * 0.000001f;
}

// The light textures of the game are files: a name without one would end it in the loader.
bool texture_exists(LPCSTR name)
{
	string_path found;
	return name && name[0] && xr_strlen(name) < 64 && FS.exist(found, "$game_textures$", name, ".dds");
}

SSrmBoltShow	s_bolt;

Fmatrix matrix(const float (&m)[12])
{
	Fmatrix r;
	r.identity			();
	r.i.set				(m[0], m[1], m[2]);
	r.j.set				(m[3], m[4], m[5]);
	r.k.set				(m[6], m[7], m[8]);
	r.c.set				(m[9], m[10], m[11]);
	return r;
}

struct before_time
{
	bool operator()(const CEnvDescriptor* e, float t) const	{ return e->exec_time < t; }
};

// The two descriptors that CEnvironment::SelectEnvs takes for a time from nothing.
void pair_at(CEnvironment::EnvVec& envs, float t, CEnvDescriptor*& e0, CEnvDescriptor*& e1)
{
	const CEnvironment::EnvIt at = std::lower_bound(envs.begin(), envs.end(), t, before_time());
	e1	= at == envs.end() ? envs.front() : *at;
	e0	= at == envs.end() || at == envs.begin() ? envs.back() : *(at - 1);
}

// Starts a weather effect as the game does. SetWeatherFX divides by the way to the next descriptor, so a start at its very
// second is moved back.
void start_effect(CEnvironment& E, const shared_str& cycle, const shared_str& effect, float at, float factor)
{
	for (u32 i = 0; i < 3; ++i)
	{
		E.SetGameTime	(at, factor);
		E.SetWeather	(cycle, true);
		const float way	= E.Current[1]->exec_time - at;
		if (way < 0.f || way >= 1.f)
			break;
		at				= at >= 1.f ? at - 1.f : at + c_day - 1.f;
	}
	E.SetWeatherFX		(effect);
}

}	// namespace fx_detail

CFxScene& Effects()
{
	static CFxScene s_scene;
	return s_scene;
}

CFxScene::CFxScene() : m_lights_on(0), m_sky_s(0), m_last_us(0), m_world(false), m_fixed_read(false), m_wait(false), m_moved_us(0), m_epoch(0), m_drawn(0),
	m_steps(0), m_steps_us(0), m_parts(0)
{
}

void CFxScene::Clear()
{
	m_light.clear		();
	m_light_next.clear	();
	m_held.clear		();
	DropEffects			();
	m_fixed.clear		();
	m_fixed_read		= false;
	m_lights_on			= 0;
	m_world				= false;
	g_srm_bolt_show		= NULL;
	g_srm_rain_reset	= TRUE;						// the drops count on the clock of the demo
	g_srm_flare_reset	= FALSE;
	// The next game must not go on with a weather effect of the demo.
	CEnvironment* const E	= g_pGamePersistent ? &g_pGamePersistent->Environment() : NULL;
	if (E && E->bWFX && E->CurrentCycleName.size())
		E->SetWeather	(E->CurrentCycleName, true);
}

void CFxScene::Preload(LPCSTR light_texture)
{
	if (!fx_detail::texture_exists(light_texture))
		return;
	ref_light L			= ::Render->light_create();
	L->set_texture		(light_texture);
	m_held.push_back	(L);
}

void CFxScene::Sync(const SSrmInterval* iv, u64 t_us, s64 global_us)
{
	// Never one of the environment's own, which would come by chance.
	fx_detail::s_bolt.model	= -1;
	g_srm_bolt_show		= &fx_detail::s_bolt;
	if (!iv)
	{
		m_light.clear	();
		DropEffects		();
		m_lights_on		= 0;
		m_world			= false;
		return;
	}
	const bool jump		= !m_world || t_us < m_last_us || t_us - m_last_us > fx_detail::c_jump_us;
	// The flare of the sun runs on the shown time: while that stands it would keep what another view has left in it.
	// Not in a job: that shows the first sub-frame of every picture twice and stands while the encoder is busy. There a jump
	// alone does it, and a request that no picture has taken yet stays.
	g_srm_flare_reset	= jump || (g_srm_job ? g_srm_flare_reset : t_us == m_last_us);
	m_world				= true;
	m_last_us			= t_us;
	SyncLights			(*iv, t_us);
	SyncWeather			(*iv, t_us, jump);
	if (jump)
		g_srm_rain_reset	= TRUE;
	u32 bolt[8];
	if (const u32 bolts = BoltsAt(*iv, t_us, bolt, 8))
	{
		const SSrmBolt& b	= iv->bolt[bolt[bolts - 1]];
		SSrmBoltShow& s	= fx_detail::s_bolt;
		s.matrix		= fx_detail::matrix(b.matrix);
		s.life			= b.life;
		s.at			= fx_detail::seconds(t_us - b.t_us);
		if (_valid(s.matrix) && s.matrix.c.square_magnitude() < 1e10f && s.matrix.j.square_magnitude() < 1e10f && s.life > 0.01f)
			s.model		= int(b.model);
	}
	SyncEffects			(*iv, t_us, jump);			// last: it asks for other intervals, which ends this one
}

void CFxScene::Reset()
{
	m_light.clear		();							// with what the renderer knows of them: occlusion, the frame they were drawn in
	DropEffects			();
	m_wait				= false;
	m_world				= false;
}

void CFxScene::Show(const SSrmInterval* iv, u64 t_us)
{
	if (!iv)
		return;
	ShowLights			(*iv, t_us);

	// The environment has computed these two by itself: the wind from its own noise, the rain from the weather.
	const SSrmWeather* const w	= WeatherAt(*iv, t_us);
	if (!w)
		return;
	float wind = w->wind, rain = w->rain;
	const SSrmWeather* const n	= w + 1 < iv->weather + iv->weathers ? w + 1 : NULL;
	if (n && n->t_us > w->t_us && n->t_us - w->t_us <= 250000)
	{
		const float f	= fx_detail::seconds(t_us - w->t_us) / fx_detail::seconds(n->t_us - w->t_us);
		wind			+= (n->wind - wind) * f;
		rain			+= (n->rain - rain) * f;
	}
	CEnvironment& E		= g_pGamePersistent->Environment();
	E.wind_strength_factor		= clampr(wind, 0.f, 1.f);
	E.CurrentEnv.rain_density	= clampr(rain, 0.f, 1.f);
}

// -------------------------------------------------------------------------------------------------
// Lights
// -------------------------------------------------------------------------------------------------

void CFxScene::SyncLights(const SSrmInterval& iv, u64 t_us)
{
	m_light_next.clear	();
	u32 old				= 0;
	for (u32 i = 0; i < iv.lights; ++i)
	{
		const SSrmLightTrack& track	= iv.light[i];
		SSrmLightSample s;
		if (!Live(track.t0_us, track.t1_us, t_us) || !LightAt(iv, track, t_us, s) || m_light_next.size() >= kLiveLights)
			continue;
		const u32 type	= s.flags & LIF_TYPE;
		if (type > 1)
			continue;							// the sun belongs to the level; the game makes no other directional light
		while (old < m_light.size() && m_light[old].id < track.id)
			++old;
		if (old < m_light.size() && m_light[old].id == track.id && m_light[old].type == type)
		{
			m_light_next.push_back(m_light[old]);
			continue;
		}
		SLight n;
		n.id			= track.id;
		n.type			= type;
		n.texture		= 0;
		n.range			= -1.f;
		n.light			= ::Render->light_create();
		n.light->set_type	(type ? IRender_Light::SPOT : IRender_Light::POINT);
		m_light_next.push_back(n);
	}
	m_light.swap		(m_light_next);
	m_light_next.clear	();						// the last reference of a light takes it out of the world
}

void CFxScene::ShowLights(const SSrmInterval& iv, u64 t_us)
{
	m_lights_on			= 0;
	for (u32 i = 0, k = 0; i < m_light.size(); ++i)
	{
		SLight& l		= m_light[i];
		while (k < iv.lights && iv.light[k].id < l.id)
			++k;
		SSrmLightSample s;
		const bool on	= k < iv.lights && iv.light[k].id == l.id && Live(iv.light[k].t0_us, iv.light[k].t1_us, t_us) &&
						  LightAt(iv, iv.light[k], t_us, s) && (s.flags & LIF_ON) && s.range > 0.f;
		if (!on)
		{
			l.light->set_active	(false);
			continue;
		}
		++m_lights_on;
		if (s.texture != l.texture)
		{
			l.texture	= s.texture;
			LPCSTR const name	= s.texture ? Session().Reader().DictString(s.texture, NULL) : NULL;
			l.light->set_texture(fx_detail::texture_exists(name) ? name : NULL);
		}
		Fquaternion q;
		q.set			(s.rot[3], s.rot[0], s.rot[1], s.rot[2]);
		Fmatrix m;
		m.rotation		(q);					// rows: right, up, direction (E.6a)
		Fvector P;
		P.set			(s.pos[0], s.pos[1], s.pos[2]);
		l.light->set_shadow		(!!(s.flags & LIF_SHADOW));
		l.light->set_position	(P);
		l.light->set_rotation	(m.k, m.i);
		l.light->set_cone		(clampr(s.cone, 0.01f, deg2rad(120.f)));
		if (s.range != l.range)
		{
			// The light leaves out a change below a tenth: what is shown would depend on the pictures before.
			l.light->set_range	(s.range * 2.f + 1.f);
			l.light->set_range	(s.range);
			l.range		= s.range;
		}
		l.light->set_color		(clampr(s.colour[0], 0.f, 100.f), clampr(s.colour[1], 0.f, 100.f), clampr(s.colour[2], 0.f, 100.f));
		l.light->set_active		(true);
	}
}

// -------------------------------------------------------------------------------------------------
// Weather
// -------------------------------------------------------------------------------------------------

// The same time always gets the same pair of descriptors: the one that a forced SetWeather takes for the game time. It is asked
// for when the environment stands at another pair, and after a seek, which also starts the sun flare again.
void CFxScene::SyncWeather(const SSrmInterval& iv, u64 t_us, bool jump)
{
	using namespace fx_detail;
	const SSrmWeather* const w	= WeatherAt(iv, t_us);
	LPCSTR const name	= w ? Session().Reader().DictString(w->cycle, NULL) : NULL;
	if (!name || !name[0])
		return;
	CEnvironment& E		= g_pGamePersistent->Environment();
	const CEnvironment::EnvsMapIt cycle	= E.WeatherCycles.find(shared_str(name));
	if (cycle == E.WeatherCycles.end() || cycle->second.size() < 2)
		return;									// not of this installation: the weather stays

	// The clock of the sky between two samples, which come ten times a second while it runs. Equal ones are left out.
	const float factor	= clampr(w->time_factor, 0.f, 10000.f);
	const SSrmWeather* const n	= w + 1 < iv.weather + iv.weathers ? w + 1 : NULL;
	const float since	= seconds(_min(t_us - w->t_us, u64(10000000)));
	float run			= factor * _min(since, 0.2f);
	if (n && n->t_us > w->t_us)
	{
		const float gap	= seconds(n->t_us - w->t_us);
		float way		= n->game_time - w->game_time;
		if (way < -0.5f * c_day)
			way			+= c_day;
		if (way >= 0.f && way <= factor * gap * 1.5f + 1.f)
			run			= way * clampr(since / gap, 0.f, 1.f);
	}
	float now			= w->game_time + run;
	while (now >= c_day)
		now				-= c_day;

	m_sky_s				= u32(now);

	LPCSTR const effect	= w->effect ? Session().Reader().DictString(w->effect, NULL) : NULL;
	const CEnvironment::EnvsMapIt fx	= effect && effect[0] ? E.WeatherFXs.find(shared_str(effect)) : E.WeatherFXs.end();
	CEnvDescriptor *e0, *e1;
	if (fx != E.WeatherFXs.end() && fx->second.size() >= 4)
	{
		// The effect as the game has started it: wfx_time is what is left of it, so its beginning is known.
		start_effect	(E, cycle->first, fx->first, now, factor);
		float start		= now - clampr(E.wfx_time - (w->effect_time - run), 0.f, E.wfx_time);
		while (start < 0.f)
			start		+= c_day;
		start_effect	(E, cycle->first, fx->first, start, factor);
		E.SetGameTime	(now, factor);
		pair_at			(*E.CurrentWeather, now, E.Current[0], E.Current[1]);
		return;
	}
	E.SetGameTime		(now, factor);
	pair_at				(cycle->second, now, e0, e1);
	if (jump || E.bWFX || E.CurrentWeather != &cycle->second || E.Current[0] != e0 || E.Current[1] != e1)
		E.SetWeather	(cycle->first, true);
}

// -------------------------------------------------------------------------------------------------
// Particles
// -------------------------------------------------------------------------------------------------

CSrmEffect::CSrmEffect(u32 id, LPCSTR name, s64 play_us, bool fixed) : ISpatial(g_SpatialSpace), m_id(id), m_play_us(play_us), m_fixed(fixed),
	m_over(false), m_steps(0), m_event_us(_I64_MIN), m_met(false), m_placed(false)
{
	renderable.pROS_Allowed	= FALSE;
	renderable.visual	= ::Render->model_CreateParticles(name);
	renderable.xform.identity	();
	spatial.type		= STYPE_RENDERABLE;
	spatial.sphere.set	(Fvector().set(0.f, 0.f, 0.f), 0.f);
	m_particles			= smart_cast<IParticleCustom*>(renderable.visual);
	m_looped			= !(m_particles->GetTimeLimit() > 0.f);
}

CSrmEffect::~CSrmEffect()
{
	InWorld				(false);					// the visual goes with IRenderable
}

void CSrmEffect::InWorld(bool on)
{
	if (on && !spatial.node_ptr)
		spatial_register	();
	else if (!on && spatial.node_ptr)
		spatial_unregister	();
}

void CSrmEffect::renderable_Render()
{
	::Render->set_Transform	(&renderable.xform);
	::Render->add_Visual	(renderable.visual);
}

void CSrmEffect::Parent(const SSrmParent& parent)
{
	const Fmatrix m		= fx_detail::matrix(parent.matrix);
	Fvector v;
	v.set				(parent.velocity[0], parent.velocity[1], parent.velocity[2]);
	if (!_valid(m) || !_valid(v) || m.c.square_magnitude() > 1e10f || v.square_magnitude() > 1e8f || m.i.square_magnitude() > 1e4f ||
			m.j.square_magnitude() > 1e4f || m.k.square_magnitude() > 1e4f)
		return;									// the last one stands
	const bool local	= (parent.flags & EPF_XFORM) != 0;
	if (local)
		v.set			(0.f, 0.f, 0.f);
	m_particles->UpdateParent	(m, v, local);
	renderable.xform	= local ? m : Fidentity;
	m_placed			= true;
}

void CSrmEffect::RunFixed(const Fmatrix& matrix, u64 t_us, const u8 take_id[16])
{
	if (!m_met)
	{
		m_met			= m_placed = true;
		m_particles->UpdateParent	(matrix, Fvector().set(0.f, 0.f, 0.f), FALSE);
		m_particles->Play	();
	}
	Run					(NULL, NULL, t_us, take_id);
}

void CSrmEffect::Run(const SSrmInterval* iv, const SSrmEffectTrack* track, u64 t_us, const u8 take_id[16])
{
	if (track && !m_met)
	{
		// Where the simulation begins: the state of the file there. Before its first known place an effect stands at it.
		m_met			= true;
		const s64 from	= StepTime(m_steps);
		SSrmEffectState state;
		EffectAt		(*iv, *track, u64(_max(from, s64(track->t0_us))), state);
		const SSrmEffectEvent* const event	= iv->effect_event + track->ev_first;
		for (u32 i = 0; state.parent == u32(-1) && i < track->ev_count; ++i)
			if (event[i].kind == FX_PARENT && event[i].arg < iv->parents)
				state.parent	= event[i].arg;
		if (state.parent != u32(-1))
			Parent		(iv->parent[state.parent]);
		m_particles->Play	();
		// After a deferred stop the file says both: the effect plays until its last particle is gone.
		if ((state.flags & (EFF_PLAYING | EFF_STOPPING)) != EFF_PLAYING)
			m_particles->Stop	(TRUE);
		m_event_us		= _max(from, s64(track->t0_us));
	}
	for (const s64 last = StepsAt(t_us); m_steps < last && !m_over; ++m_steps)
	{
		if (track)
			Events		(*iv, *track, StepTime(m_steps));
		// The actions take numbers from the engine's generator and a sign from the one of the C library.
		const u32 seed	= ShowSeed(take_id, u64(m_steps) * 33333, m_id);
		::Random.seed	(s32(seed));
		srand			(seed);
		m_particles->OnFrame	(fx_detail::c_step_ms);
	}
	// What comes before the next step: the place of an effect that is simulated in its own space is that of the picture.
	if (track)
		Events			(*iv, *track, s64(t_us));
}

void CSrmEffect::Events(const SSrmInterval& iv, const SSrmEffectTrack& track, s64 until_us)
{
	const SSrmEffectEvent* e	= iv.effect_event + track.ev_first;
	const SSrmEffectEvent* const end	= e + track.ev_count;
	for (; e < end && s64(e->t_us) <= until_us; ++e)
	{
		if (s64(e->t_us) <= m_event_us)
			continue;
		if (e->kind == FX_PARENT && e->arg < iv.parents)
			Parent		(iv.parent[e->arg]);
		else if (e->kind == FX_STOP && s64(e->t_us) >= m_play_us)
			m_particles->Stop	(e->arg ? TRUE : FALSE);
	}
	m_event_us			= _max(m_event_us, until_us);
}

void CSrmEffect::Place()
{
	const Fsphere& s	= renderable.visual->vis.sphere;
	Fvector P;
	renderable.xform.transform_tiny(P, s.P);
	if (m_over || !m_placed || !m_particles->IsPlaying() || !_valid(P) || !_valid(s.R) || !(s.R >= 0.f) || s.R > 10000.f || P.square_magnitude() > 1e10f)
	{
		InWorld			(false);
		return;
	}
	if (!P.similar(spatial.sphere.P, 0.f) || s.R != spatial.sphere.R)
	{
		spatial.sphere.set	(P, s.R);
		spatial.type	|= STYPEFLAG_INVALIDSECTOR;
		spatial_move	();
	}
	InWorld				(true);
}

void CFxScene::DropEffects()
{
	for (u32 i = 0; i < m_effect.size(); ++i)
		xr_delete		(m_effect[i]);
	m_effect.clear		();
	m_drawn				= 0;
}

// The effects that stand in the level. The recorder leaves them out; here they begin with the level segment, as in the game.
void CFxScene::LoadFixed(s64 play_us)
{
	if (!m_fixed_read)
	{
		m_fixed_read	= true;
		string_path file;
		if (FS.exist(file, "$level$", "level.ps_static"))
		{
			IReader* F	= FS.r_open(file);
			u32 chunk	= 0;
			for (IReader* O = F->open_chunk_iterator(chunk); O; O = F->open_chunk_iterator(chunk, O))
			{
				string256 name;
				SFixed f;
				O->r_stringZ	(name, sizeof(name));
				if (O->elapsed() < int(sizeof(Fmatrix)))
					continue;
				O->r			(&f.matrix, sizeof(Fmatrix));
				f.matrix.c.y	+= 0.01f;				// as CLevel::Load_GameSpecific_After
				f.name			= name;
				if (CSrmSession::EffectExists(name))
					m_fixed.push_back(f);
			}
			FS.r_close	(F);
		}
	}
	for (u32 i = 0; i < m_fixed.size(); ++i)
		m_effect_next.push_back(xr_new<CSrmEffect>(fx_detail::c_fixed_ids + i, *m_fixed[i].name, play_us, true));
}

void CFxScene::SyncEffects(const SSrmInterval& iv, u64 t_us, bool jump)
{
	using namespace fx_detail;
	const u64 begin		= CPU::QPC();
	// A list that is dragged or runs back jumps in every picture: the effects come when the time rests. A job waits for nothing.
	if (jump && m_effect.size() && !g_srm_job)
	{
		m_wait			= true;
		m_moved_us		= begin;
	}
	if (m_wait && (begin - m_moved_us) * 1000000 / CPU::qpc_freq < c_rest_us)
	{
		for (u32 i = 0; i < m_effect.size(); ++i)
			m_effect[i]->InWorld(false);
		m_drawn			= 0;
		return;
	}
	m_wait				= false;

	SSrmSegment segment;
	const s64 level_us	= Session().LevelSegment(segment) ? s64(segment.t0_us) : 0;
	if (m_epoch != iv.epoch)
		DropEffects		();
	m_epoch				= iv.epoch;

	// The list of this time. An effect stays while it can go on from where it is: not back, not after another play event, and
	// a looped one not over a gap that its rebuild would leave out.
	m_effect_next.clear	();
	u32 old				= 0;
	for (u32 i = 0; i < iv.effects; ++i)
	{
		const SSrmEffectTrack& track	= iv.effect[i];
		if (!Live(track.t0_us, track.t1_us, t_us) || track.id >= c_fixed_ids)
			continue;
		SSrmEffectState state;
		EffectAt		(iv, track, t_us, state);
		if (state.play_us == _I64_MIN || state.play_us > s64(t_us))
			continue;
		while (old < m_effect.size() && m_effect[old]->m_id < track.id)
			++old;
		CSrmEffect* e	= old < m_effect.size() && m_effect[old]->m_id == track.id ? m_effect[old] : NULL;
		if (e && e->m_play_us == state.play_us && e->m_steps <= e->StepsAt(t_us) && (!e->m_looped || e->StepsAt(t_us) - e->m_steps <= c_looped_steps))
			m_effect[old++]	= NULL;
		else
		{
			u32 kind	= 0;
			LPCSTR const name	= Session().Reader().DictString(track.effect, &kind);
			if (kind != DK_PARTICLE || !CSrmSession::EffectExists(name))
				continue;							// told when the level was loaded
			e			= xr_new<CSrmEffect>(track.id, name, state.play_us, false);
		}
		m_effect_next.push_back(e);
	}
	bool fixed			= false;
	for (u32 i = 0; i < m_effect.size(); ++i)
	{
		CSrmEffect*& e	= m_effect[i];
		if (!e || !e->m_fixed)
			continue;
		if (!fixed && (e->m_play_us != level_us || e->m_steps > e->StepsAt(t_us) || e->StepsAt(t_us) - e->m_steps > c_looped_steps))
			break;									// all of them are of one time
		fixed			= true;
		m_effect_next.push_back(e);
		e				= NULL;
	}
	if (!fixed)
		LoadFixed		(level_us);
	for (u32 i = 0; i < m_effect.size(); ++i)
		xr_delete		(m_effect[i]);
	m_effect.swap		(m_effect_next);
	m_effect_next.clear	();

	// From the earliest step that is missing, one interval after the other: two of them stay decoded.
	SSrmDemoInfo info;
	Session().Reader().Info	(info);
	s64 from			= s64(t_us);
	u32 steps			= 0;
	xr_vector<std::pair<s64, u32> > recent;			// looped effects that were cut off: their start turned round, their place
	for (u32 i = 0; i < m_effect.size(); ++i)
	{
		CSrmEffect& e	= *m_effect[i];
		const s64 last	= e.StepsAt(t_us);
		if (!e.m_steps)
		{
			e.m_over	= !e.m_looped && last > c_most_steps;
			e.m_steps	= e.m_looped ? _max(last - c_looped_steps, s64(0)) : e.m_over ? last : 0;
			if (e.m_looped && !e.m_fixed && e.m_steps && last <= c_most_steps && e.m_play_us > level_us + c_level_us)
				recent.push_back	(std::make_pair(-e.m_play_us, i));
		}
	}
	std::sort			(recent.begin(), recent.end());
	s64 more			= c_more_steps;
	for (u32 i = 0; i < recent.size(); ++i)
	{
		s64& first		= m_effect[recent[i].second]->m_steps;
		if (first > more)
			break;
		more			-= first;
		first			= 0;
	}
	for (u32 i = 0; i < m_effect.size(); ++i)
	{
		CSrmEffect& e	= *m_effect[i];
		const s64 last	= e.StepsAt(t_us);
		if (e.m_over)
			continue;								// never shown: nothing has to be known of it
		if (e.m_steps < last)
		{
			steps		+= u32(last - e.m_steps);
			if (!e.m_fixed)
				from	= _min(from, e.StepTime(e.m_steps));
		}
		if (!e.m_fixed && e.Begun())
			from		= _min(from, e.EventTime());	// a stop behind the last picture may lie in the interval before
	}
	const CRandom saved	= ::Random;
	const u64 now_t0	= iv.t0_us;
	m_parts				= 0;
	for (u64 at = u64(_max(from, s64(0)));;)
	{
		const SSrmInterval* part = NULL;
		Session().Reader().Interval	(at, &part);
		++m_parts;
		if (!part || part->epoch != m_epoch)
		{
			if (at >= now_t0)
				break;
			at		= now_t0;					// before the first state of this epoch: what is known begins here
			continue;
		}
		const u64 to	= _min(t_us, part->t1_us - 1);
		for (u32 i = 0, k = 0; i < m_effect.size(); ++i)
		{
			CSrmEffect& e	= *m_effect[i];
			if (e.m_fixed)
				break;
			while (k < part->effects && part->effect[k].id < e.m_id)
				++k;
			// Not before the part that its first step lies in: the state there is what it begins with.
			if (!e.m_over && k < part->effects && part->effect[k].id == e.m_id && (e.Begun() || e.StepTime(e.m_steps) <= s64(to)))
				e.Run	(part, &part->effect[k], to, info.take_id);
		}
		if (part->t1_us > t_us)
			break;
		at			= part->t1_us;
	}
	for (u32 i = m_effect.size(); i-- && m_effect[i]->m_fixed; )
	{
		const SFixed& f	= m_fixed[m_effect[i]->m_id - c_fixed_ids];
		m_effect[i]->RunFixed	(f.matrix, t_us, info.take_id);
	}
	::Random		= saved;
	m_drawn				= 0;
	for (u32 i = 0; i < m_effect.size(); ++i)
	{
		m_effect[i]->Place	();
		m_drawn			+= m_effect[i]->spatial.node_ptr ? 1 : 0;
	}
	const u32 us		= u32((CPU::QPC() - begin) * 1000000 / CPU::qpc_freq);
	if (steps)
	{
		m_steps			= steps;
		m_steps_us		= us;
	}
}

}}
