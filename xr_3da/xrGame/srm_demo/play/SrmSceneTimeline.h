#pragma once

// Presentation state in paced demo time. Built once on the reader worker; a seek, a shutter
// sample and the mixer's look-ahead can then ask about different instants in any order.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include "../../../srm_demo/dev/SrmPresentation.h"
#include "../../../srm_demo/format/SrmIndex.h"
#include "../../../../xrSound/SrmMixerHost.h"

struct SSrmSegment;
struct SSrmCamSample;

namespace srmd { namespace play {

// Either the captured actor composite or the timing of a legacy grenade shock. Legacy
// Springboard proximity is evaluated at the same instant from the interval's world tracks.
struct SActorPp
{
	bool recorded = false;
	std::int64_t elapsed_us = -1;
	float factor = 0.f;
};

class CSceneTimeline
{
	struct SCues : IPresentationSink
	{
		std::vector<SPresentationCue> items;
		std::size_t damage = 0;
		bool Cue(const SPresentationCue& cue) override
		{
			// A long take can have many untyped hits. They must not crowd
			// out the movie, reload or camera transitions later in the file.
			if (cue.kind == PC_ACTOR_HIT || cue.kind == PC_TINNITUS) {
				if (damage >= 65536) return true;
				++damage;
			}
			else if (items.size() - damage >= 65536) return false;
			items.push_back(cue);
			return true;
		}

		// The sound update can follow several hits. Prefer the first typed
		// explosion; on older takes use the strongest hit in that update
		// rather than letting a small fragment replace the blast.
		const SPresentationCue* HitFor(std::size_t voice, std::size_t first) const
		{
			const SPresentationCue* hit = nullptr;
			for (std::size_t j = voice; j > first;) {
				const SPresentationCue& c = items[--j];
				if (items[voice].t_us - c.t_us > 100000) break;
				if (c.kind == PC_ACTOR_HIT && (!hit || c.id || (!hit->id && c.power >= hit->power)))
					hit = &c;
			}
			return hit;
		}
	};
	template<class T>
	struct SChange { std::uint64_t t_us; T value; };
	struct SPrompt { std::uint64_t t_us, end_us; };
	struct SBlast {
		std::uint64_t t_us;
		std::int64_t global_us;
		std::uint32_t epoch;
		float life;
		std::uint64_t end_us = UINT64_MAX;
	};
	static constexpr std::int64_t ShockUs = 6000000; // affects\tinnitus3a, lifetime of SndShockEffector
	std::vector<SChange<SMixScene>> m_sound;
	std::vector<SChange<std::int64_t>> m_blink;
	std::vector<SPrompt> m_prompts;
	std::vector<SBlast> m_blasts;
	std::vector<std::uint32_t> m_actor_pp_epochs;
	std::vector<SChange<std::uint32_t>> m_deaths;
	std::uint64_t m_pause_from_us = UINT64_MAX;

	// A paused movie can release its emitters before the last video frame. Keep the
	// soundtrack alone through that handoff, including a direct transition into credits.
	static bool Movie(const char* name)
	{
		return name && (!std::strncmp(name, "mov_", 4) || !std::strcmp(name, "credits_seq") ||
			!std::strcmp(name, "intro_logo") || !std::strcmp(name, "intro_game") || !std::strcmp(name, "end_logo") ||
			!std::strcmp(name, "x18_dream") || !std::strcmp(name, "radar_dream") || !std::strcmp(name, "yantar_dream"));
	}

	// sr_cutscene uses an absolute camera, not a UI sequence. Recognise the opening
	// key of pri_fly_to_aes at a real cut, allowing for the camera sampling period.
	template<class Cam, class Reader, class Segment>
	static bool Stadium(Reader& reader, const Segment& s, std::uint64_t t)
	{
		if (s.kind != SEG_LEVEL || _stricmp(s.level, "l11_pripyat"))
			return false;

		Cam cam;
		if (!reader.Camera(t, cam))
			return false;
		const float x = cam.pos.x - 31.4f, y = cam.pos.y - 3.17f, z = cam.pos.z - 280.12f;
		return x * x + y * y + z * z < 2.5f * 2.5f;
	}

	template<class T>
	static void Change(std::vector<SChange<T>>& track, std::uint64_t t, T value, T initial)
	{
		if (!track.empty() && track.back().t_us == t)
			track.pop_back();
		if ((track.empty() ? initial : track.back().value) != value)
			track.push_back({t, value});
	}

	void Scene(std::uint64_t t, bool loading, bool movie, std::int64_t blink, std::uint32_t first_voice)
	{
		// The stadium blink is visual only; gameplay audio continues through camera cuts.
		const EMixScene mode = loading ? MIX_SILENT : movie ? MIX_MOVIE : MIX_GAME;
		Change(m_sound, t, SMixScene{mode, mode == MIX_GAME ? first_voice : 0}, SMixScene{});
		Change(m_blink, t, blink, std::int64_t(-1));
	}

	void AddPrompt(std::uint64_t start, std::uint64_t end)
	{
		if (!m_prompts.empty() && start <= m_prompts.back().end_us)
			m_prompts.back().end_us = (std::max)(m_prompts.back().end_us, end);
		else
			m_prompts.push_back({start, end});
	}

	void AddBlast(const SPresentationCue& hit, std::int64_t global, std::uint32_t epoch)
	{
		// The controller ignores further blasts until the sound has finished.
		if (!m_blasts.empty() && m_blasts.back().epoch == epoch && hit.t_us < m_blasts.back().end_us &&
			global - m_blasts.back().global_us < ShockUs)
			return;
		// Old takes have the applied damage only, the closest available proxy
		// for the incoming power used by SndShockEffector::Start.
		const float power = (std::max)(0.1f, (std::min)(hit.power, 1.5f));
		m_blasts.push_back({hit.t_us, global, epoch, 4.f * power});
	}

	template<class T>
	static std::size_t After(const std::vector<T>& track, std::uint64_t t)
	{
		return std::upper_bound(track.begin(), track.end(), t,
			[](std::uint64_t time, const T& item) { return time < item.t_us; }) - track.begin();
	}

public:
	static constexpr std::uint32_t DialogGroup = 7;

	template<class Segment = SSrmSegment, class Cam = SSrmCamSample, class Reader>
	void Build(Reader& reader, volatile long* cancel)
	{
		m_sound.clear();
		m_blink.clear();
		m_prompts.clear();
		m_blasts.clear();
		m_actor_pp_epochs.clear();
		m_deaths.clear();
		m_pause_from_us = UINT64_MAX;
		SCues cues;
		reader.Presentation(cues, cancel);
		// Different streams in a group need not be interleaved by timestamp.
		std::stable_sort(cues.items.begin(), cues.items.end(),
			[](const SPresentationCue& a, const SPresentationCue& b) {
				if (a.t_us != b.t_us) return a.t_us < b.t_us;
				return a.kind == PC_ACTOR_HIT && b.kind != PC_ACTOR_HIT;
			});

		bool loading = false, paused = false, movie = false;
		bool menu_open = false, disconnected = false;
		std::uint32_t menu_voice = 0;
		std::int64_t blink = -1;
		Segment previous = {};
		std::size_t k = 0, first_hit = cues.items.size();
		for (std::uint32_t i = 0, n = reader.SegmentCount(); i < n && !(cancel && *cancel); ++i)
		{
			Segment s, next = {};
			reader.Segment(i, s);
			if (i + 1 < n) reader.Segment(i + 1, next);
			// A sleep gap is skipped by both players. The index reopens the same
			// segment after it without another sequence, camera or pause event.
			if (s.kind == SEG_GAP && i && previous.kind == next.kind && s.epoch == previous.epoch && s.epoch == next.epoch)
				continue;
			const bool world = s.kind == SEG_LEVEL || s.kind == SEG_SEQUENCE;
			const bool disconnects = i + 1 < n && next.kind == SEG_MENU && next.epoch != s.epoch;
			if (i && s.epoch != previous.epoch)
			{
				disconnected = s.kind == SEG_MENU;
				// A hard reload passes through SEG_MENU without activating the menu.
				// A terminal menu can have a new soundtrack even in a take without EVT_MENU.
				menu_open = disconnected && next.kind != SEG_LOADING;
				menu_voice = 0;
			}
			// The credits can return to the level for less than a frame while the
			// queued disconnect runs. Do not mix the old level back into that gap.
			const bool ending = movie && s.kind == SEG_LEVEL && disconnects && s.t1_us - s.t0_us <= 33334;
			if (!world || s.epoch != previous.epoch)
			{
				first_hit = cues.items.size();
				blink = -1;
				paused = movie = false;
				// Disconnect carries the old level's voices into the menu until the
				// emitters are stopped. A quickload opens a level epoch directly.
				loading = s.kind == SEG_LOADING ||
					(i && world && (previous.kind == SEG_LEVEL || previous.kind == SEG_SEQUENCE || previous.kind == SEG_LOADING));
			}
			if (s.kind != SEG_SEQUENCE) movie = false;
			const auto scene = [&](std::uint64_t t) {
				const bool menu = disconnected && s.kind == SEG_MENU;
				const bool waiting = menu && (!menu_open || !menu_voice);
				Scene(t, loading || ending || waiting, paused || movie, blink, menu ? menu_voice : 0);
			};
			scene(s.t0_us);
			std::uint64_t show = UINT64_MAX;
			for (; k < cues.items.size() && cues.items[k].t_us < s.t1_us && !(cancel && *cancel); ++k)
			{
				const SPresentationCue& cue = cues.items[k];
				const std::uint64_t t = cue.t_us;
				if (t < s.t0_us) continue;
				switch (cue.kind)
				{
				case PC_ACTOR_PP:
					m_actor_pp_epochs.push_back(s.epoch);
					continue;
				case PC_ACTOR_HIT:
					if (world && k < first_hit) first_hit = k;
					continue;
				case PC_ACTOR_DEATH:
					m_deaths.push_back({t, s.epoch});
					// CActor::Die removes the controller, even on a lethal blast
					// whose sound has yet to reach the sound thread.
					first_hit = cues.items.size();
					if (!m_blasts.empty() && m_blasts.back().epoch == s.epoch && m_blasts.back().end_us == UINT64_MAX)
						m_blasts.back().end_us = t;
					continue;
				case PC_TINNITUS:
					// Legacy hit types are all zero. Match the fresh positional actor
					// voice on the next sound update, but start at the actual hit.
					if (const SPresentationCue* hit = cues.HitFor(k, first_hit))
						AddBlast(*hit, reader.GlobalUs(hit->t_us), s.epoch);
					first_hit = cues.items.size();
					continue;
				case PC_LEVEL_PRECACHE: loading = true; break;
				case PC_LEVEL_READY: if (world) loading = false; break;
				case PC_SOUND_RUNNING: m_pause_from_us = t; break;
				case PC_MENU_ON: menu_open = true; break;
				case PC_MENU_OFF: menu_open = false; break;
				case PC_MENU_SOUND: menu_voice = cue.id; break;
				case PC_MOVIE_PAUSE: paused = true; break;
				case PC_MOVIE_RESUME: paused = false; break;
				case PC_INITIAL_MOVIE: movie = true; break;
				case PC_SEQUENCE_START: movie = Movie(reader.DictString(cue.id, nullptr)); break;
				case PC_SEQUENCE_STOP: movie = false; break;
				case PC_CAMERA_CUT:
					blink = Stadium<Cam>(reader, s, t) ? reader.GlobalUs(t) : -1;
					break;
				case PC_CHANGE_SHOW:
					if (world && show == UINT64_MAX) show = t;
					break;
				case PC_CHANGE_HIDE:
					if (show != UINT64_MAX)
					{
						// A TAS answer may take less than one output frame. A prompt immediately
						// followed by disconnect is also part of the picture held until LoadDraw.
						const bool departing = disconnects && s.t1_us - t <= 100000;
						const std::uint64_t end = departing ? s.t1_us :
							(std::max)(t, show + (std::min)(s.t1_us - show, std::uint64_t(33334)));
						AddPrompt(show, end);
					}
					show = UINT64_MAX;
					break;
				}
				scene(t);
			}
			// Disconnect can destroy a newly opened window. Never extend an unmatched
			// cue from a damaged recording over the rest of a level.
			if (show != UINT64_MAX && disconnects && s.t1_us - show <= 100000)
				AddPrompt(show, s.t1_us);
			previous = s;
		}
		std::sort(m_actor_pp_epochs.begin(), m_actor_pp_epochs.end());
	}

	SMixScene SoundScene(std::uint64_t t, std::uint64_t& until) const
	{
		const std::size_t i = After(m_sound, t);
		until = i < m_sound.size() ? m_sound[i].t_us : UINT64_MAX;
		return i ? m_sound[i - 1].value : SMixScene{};
	}

	std::uint64_t PauseFromUs() const { return m_pause_from_us; }

	std::int64_t BlinkUs(std::uint64_t picture, std::int64_t global) const
	{
		const std::size_t i = After(m_blink, picture);
		const std::int64_t start = i ? m_blink[i - 1].value : -1;
		return start >= 0 && global >= start ? global - start : -1;
	}

	bool RecordedActorPp(std::uint32_t epoch) const
	{
		return std::binary_search(m_actor_pp_epochs.begin(), m_actor_pp_epochs.end(), epoch);
	}

	bool ActorDead(std::uint64_t picture, std::uint32_t epoch) const
	{
		const std::size_t i = After(m_deaths, picture);
		return i && m_deaths[i - 1].value == epoch;
	}

	SActorPp ActorPp(std::uint64_t picture, std::int64_t global, std::uint32_t epoch, float frame_dt) const
	{
		// Recorded PP is authoritative even at a zero crossing and after it
		// returns to neutral. Older recorders wrote identity for the whole level.
		if (RecordedActorPp(epoch))
			return {true};
		const std::size_t i = After(m_blasts, picture);
		if (!i) return {};
		const SBlast& blast = m_blasts[i - 1];
		const std::int64_t elapsed = global - blast.global_us;
		if (epoch != blast.epoch || picture >= blast.end_us || elapsed < 0 || elapsed >= ShockUs) return {};

		// SndShockEffector::GetFactor, then the animator's step towards 1.
		// The step belongs to the captured frame, not the editor or shutter.
		const float q = (std::max)(0.f, (blast.life - float(elapsed) * 0.000001f) / 8.f);
		const float factor = (std::min)(1.f, q + frame_dt * (1.f - q));
		return factor > 0.0001f ? SActorPp{false, elapsed, factor} : SActorPp{};
	}

	bool Prompt(std::uint64_t picture) const
	{
		const std::size_t i = After(m_prompts, picture);
		return i && picture < m_prompts[i - 1].end_us;
	}

	// A take that missed a window may have recorded the same box at another
	// changer. Only look inside confirmed windows, with bounded work on open.
	template<class Reader>
	std::uint64_t PromptExample(Reader& reader, volatile long* cancel) const
	{
		for (std::size_t i = 0; i < m_prompts.size() && i < 32 && !(cancel && *cancel); ++i)
		{
			const SPrompt& p = m_prompts[i];
			const auto t = reader.FirstList(p.t_us, (std::min)(p.end_us, p.t_us + 100000), 1u << DialogGroup);
			if (t != UINT64_MAX) return t;
		}
		return UINT64_MAX;
	}
};

}}
