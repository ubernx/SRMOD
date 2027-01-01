#pragma once

// Lights, weather and particles of an open demo (design G.4, G.6). What is shown
// is a function of the demo time: lights and weather of the interval, one-shot effects of their start, looped ones of the last 4 s.
// Part of SrmGameUnitPlay.cpp; main thread only.

#include "../../../srm_demo/dev/SrmReaderInterval.h"

namespace srmd { namespace play {

// One particle effect. Its state is the number of the steps of 33 ms that were simulated since its play event: each has its own
// seed, the events of the file that lie before it, and nothing of the pictures.
class CSrmEffect : public ISpatial, public IRenderable
{
public:
	CSrmEffect		(u32 id, LPCSTR name, s64 play_us, bool fixed);
	virtual			~CSrmEffect();
	virtual IRenderable*	dcast_Renderable	()	{ return this; }
	virtual void	renderable_Render	();

	void			Parent		(const SSrmParent& parent);
	// The events of the file and the steps up to t_us.
	void			Run			(const SSrmInterval* iv, const SSrmEffectTrack* track, u64 t_us, const u8 take_id[16]);
	void			RunFixed	(const Fmatrix& matrix, u64 t_us, const u8 take_id[16]);	// an effect of the level
	void			Place		();					// where it is drawn, if at all
	void			InWorld		(bool on);
	bool			Begun		() const	{ return m_met; }
	s64				EventTime	() const	{ return m_event_us; }
	s64				StepTime	(s64 step) const	{ return m_play_us + step * 33000; }
	s64				StepsAt		(u64 t_us) const	{ return s64(t_us) < m_play_us ? 0 : (s64(t_us) - m_play_us) / 33000 + 1; }

	const u32		m_id;
	const s64		m_play_us;
	const bool		m_fixed;						// of level.ps_static
	bool			m_looped;
	bool			m_over;							// a one-shot effect whose start lies too far back
	s64				m_steps;						// the next one

private:
	IParticleCustom*	m_particles;
	s64				m_event_us;						// the events up to here were applied
	void			Events		(const SSrmInterval& iv, const SSrmEffectTrack& track, s64 until_us);
	bool			m_met, m_placed;
};

class CFxScene
{
public:
	CFxScene();
	// In PlanFrame, once the time is known. iv NULL: no world is shown, everything goes.
	void			Sync		(const SSrmInterval* iv, u64 t_us, s64 global_us);
	// In the show window, after the environment was updated and before the puppets are lit.
	void			Show		(const SSrmInterval* iv, u64 t_us);
	void			Clear		();
	// A light texture of the demo is loaded with the level; the light is kept.
	void			Preload		(LPCSTR light_texture);

	// The picture after this begins from nothing, and at once: no effect waits for the time to rest.
	void			Reset		();

	u32				Lights		() const	{ return m_lights_on; }
	u32				Sky			() const	{ return m_sky_s; }		// game time of the sky, seconds of the day
	u32				Drawn		() const	{ return m_drawn; }		// effects
	u32				Steps		() const	{ return m_steps; }		// of the last picture that had some to do
	u32				Steps_us	() const	{ return m_steps_us; }
	u32				Parts		() const	{ return m_parts; }		// intervals asked for by the effects of the last picture

private:
	struct SLight
	{
		u32			id, type, texture;				// texture: dictionary id of the one that is set
		float		range;							// as set
		ref_light	light;
	};

	void			SyncLights	(const SSrmInterval& iv, u64 t_us);
	void			ShowLights	(const SSrmInterval& iv, u64 t_us);
	void			SyncWeather	(const SSrmInterval& iv, u64 t_us, bool jump);
	void			SyncEffects	(const SSrmInterval& iv, u64 t_us, bool jump);
	void			LoadFixed	(s64 play_us);
	void			DropEffects	();

	xr_vector<SLight>	m_light, m_light_next;		// rising id
	xr_vector<ref_light>	m_held;					// one for each texture: they keep it and its shader loaded
	u32				m_lights_on, m_sky_s;
	u64				m_last_us;						// of the last Sync with a world
	bool			m_world;						// there was one

	xr_vector<CSrmEffect*>	m_effect, m_effect_next;	// rising id, those of the level behind
	struct SFixed { shared_str name; Fmatrix matrix; };
	xr_vector<SFixed>	m_fixed;					// level.ps_static
	bool			m_fixed_read, m_wait;
	u64				m_moved_us;						// real time of the last jump
	u32				m_epoch, m_drawn, m_steps, m_steps_us, m_parts;
};

CFxScene& Effects();

}}
