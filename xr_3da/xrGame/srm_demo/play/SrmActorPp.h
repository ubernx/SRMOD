#pragma once

#include "SrmSceneTimeline.h"
#include "SrmZonePp.h"
#include "../../CameraEffector.h"
#include "../../PostprocessAnimator.h"
#include "../../../Render.h"
#include "../../../srm_demo/dev/SrmReaderInterval.h"

namespace srmd { namespace play {

class CActorPp
{
	// Use the game's cyclic PPE, without adding an effector to the camera or
	// starting another sound. The recorded voice and volume already play.
	class CAnimator : public CPostprocessAnimator
	{
	public:
		explicit CAnimator(LPCSTR file) : CPostprocessAnimator(effHit, true) { Load(file); }

		void Sample(float seconds, float factor, SPPInfo& pp)
		{
			Update(f_length > 0.f && seconds > f_length ? fmodf(seconds, f_length) : seconds);
			pp = pp_zero;
			BlendPP(pp, factor);
		}
	};

	CAnimator* m_shock = nullptr;
	CAnimator* m_zone = nullptr;
	bool m_checked_shock = false, m_checked_zone = false;
	SZoneProfile m_springboards, m_radiation;
	u32 m_zone_level = UINT32_MAX;
	bool m_applied = false;

	static bool Recorded(const SSrmInterval* iv, u64 picture_us, SPPInfo& pp)
	{
		float v[16];
		if (!iv || !ActorPpAt(*iv, picture_us, v))
			return false;
		// CAM_PP is the final composite. Keep the signs through interpolation;
		// the target takes the magnitude. Bound file values before color packing
		// and the renderer's texture-size and noise clock calculations.
		for (int i = 0; i < 13; ++i)
			if (!BitsFinite(FloatBits(v[i]))) return false;
		pp.blur = clampr(v[0], 0.f, 1.f);
		pp.gray = clampr(v[1], 0.f, 1.f);
		pp.duality.set(clampr(v[2], -1.f, 1.f), clampr(v[3], -1.f, 1.f));
		pp.noise.intensity = clampr(v[4], 0.f, 1.f);
		pp.noise.grain = clampr(v[5], EPS_L, 1000.f);
		pp.noise.fps = clampr(_abs(v[6]), 0.f, 1000.f);
		for (int i = 7; i < 13; ++i)
			v[i] = clampr(v[i], 0.f, 1.f);
		pp.color_base.set(v[7], v[8], v[9]);
		pp.color_gray.set(v[10], v[11], v[12]);
		return true;
	}

	// CBlink owns additive RGB. Neither stock actor effect adds colour on that track.
	static void Apply(IRender_Target* target, SPPInfo& pp)
	{
		target->set_duality_h(pp.duality.h);
		target->set_duality_v(pp.duality.v);
		target->set_blur(pp.blur);
		target->set_gray(pp.gray);
		target->set_noise(pp.noise.intensity);
		target->set_noise_scale(pp.noise.grain);
		target->set_noise_fps(pp.noise.fps);
		target->set_color_base(pp.color_base);
		target->set_color_gray(pp.color_gray);
	}

public:
	CActorPp() = default;
	~CActorPp() { xr_delete(m_shock); xr_delete(m_zone); }
	CActorPp(const CActorPp&) = delete;
	CActorPp& operator=(const CActorPp&) = delete;

	void PrepareZones();
	void SetLevel(LPCSTR level);

	void Show(const SSrmInterval* iv, u64 picture_us, const SActorPp& state, float dt, const ISrmDemoReader& reader)
	{
		SPPInfo pp = pp_identity;
		if (state.recorded) {
			if (!Recorded(iv, picture_us, pp))
				return Clear();
		}
		else {
			bool active = false;
			if (state.elapsed_us >= 0) {
				if (!m_checked_shock) {
					m_checked_shock = true;
					if (FS.exist("$game_anims$", "snd_shock.ppe"))
						m_shock = xr_new<CAnimator>("snd_shock.ppe");
				}
				if (m_shock) {
					m_shock->Sample(float(state.elapsed_us) * 0.000001f, state.factor, pp);
					active = true;
				}
			}
			// A seek into a sequence or a new epoch on an already loaded level can skip preload.
			if (iv && !m_checked_zone) PrepareZones();
			if (iv && m_zone) {
				ZonesAt(*iv, picture_us, dt, reader, m_zone_level, m_springboards, m_radiation, [&](float factor) {
					// All radiation.ppe keys are constant over the cycle. Accumulate
					// each contribution relative to identity as CCameraManager does.
					SPPInfo zone;
					m_zone->Sample(0.f, factor, zone);
					pp += zone;
					pp -= pp_identity;
					active = true;
				});
			}
			if (!active) return Clear();
		}
		Apply(::Render->getTarget(), pp);
		m_applied = true;
	}

	void Clear()
	{
		if (m_applied && ::Render) {
			if (IRender_Target* target = ::Render->getTarget())
				Apply(target, pp_identity);
		}
		m_applied = false;
	}
};

}} // namespace srmd::play
