#pragma once

#include "../../PostprocessAnimator.h"
#include "../../../Render.h"
#include "../../../srm_demo/dev/SrmReaderInterval.h"

namespace srmd { namespace play {

class CBlink
{
	// sr_cutscene.script starts effector 234 with the absolute camera. Its only
	// visible track is additive RGB. Evaluate the mounted asset without advancing
	// an effector's live clock or registering anything with the game's camera.
	class CAnimator : public CPostprocessAnimator
	{
	public:
		CAnimator() : CPostprocessAnimator(234, false) { Load("blink.ppe"); }

		SPPInfo::SColor Sample(float seconds)
		{
			Update(seconds);
			return m_EffectorParams.color_add;
		}
	};

	CAnimator* m_animator = nullptr;
	bool m_checked_asset = false;
	bool m_applied = false;

public:
	CBlink() = default;
	~CBlink() { xr_delete(m_animator); }
	CBlink(const CBlink&) = delete;
	CBlink& operator=(const CBlink&) = delete;

	void Show(const SSrmInterval* iv, u64 picture_us, s64 elapsed_us)
	{
		if (elapsed_us < 0 || elapsed_us >= 600000) {
			Clear();
			return;
		}

		// Earlier recorders sampled the level's camera manager instead of the
		// actor's and stored identity throughout this cut. Never add the two.
		float pp[16] = {};
		SPPInfo::SColor add;
		if (iv && PpAt(*iv, picture_us, pp) && (pp[13] || pp[14] || pp[15]))
			add.set(clampr(pp[13], 0.f, 1.f), clampr(pp[14], 0.f, 1.f), clampr(pp[15], 0.f, 1.f));
		else {
			if (!m_checked_asset) {
				m_checked_asset = true;
				if (FS.exist("$game_anims$", "blink.ppe"))
					m_animator = xr_new<CAnimator>();
			}
			if (!m_animator) {
				Clear();
				return;
			}
			add = m_animator->Sample(float(elapsed_us) * 0.000001f);
		}

		::Render->getTarget()->set_color_add(add);
		m_applied = true;
	}

	void Clear()
	{
		if (m_applied && ::Render) {
			if (IRender_Target* target = ::Render->getTarget())
				target->set_color_add(0);
		}
		m_applied = false;
	}
};

}} // namespace srmd::play
