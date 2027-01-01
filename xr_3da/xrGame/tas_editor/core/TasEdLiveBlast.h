#pragma once

// The live blasts of an editing session (design 2026-12-09-tas-grenade-stable, A1, A2): while a run records the path in a
// live world, every blast of the actor's own explosive on the actor is recorded (the run's cursor at the wave, the
// explosive's id, the effect and the centre the hit is built from); while a run compares its samples with the recorded path,
// the wave of the same cursor and id takes the recorded effect and centre in place of its own, so the re-run's hit packet is
// the recorded one, bit for bit. The session owns one store (records live in the session only: not in a checkpoint, the
// path cache or the project). Standard library only; tas_editor/TasEdSession.cpp uses it and
// xr_3da/tests/tas_live_blast_test.cpp tests it.

#include <stddef.h>
#include <vector>

namespace tased {

// One recorded blast on the actor: the run's cursor at the wave (tick), the explosive's id (item), the run that recorded or
// last replayed it (run: a counter the session raises at every takeover), the effect and the centre (world space) of the hit.
struct SLiveBlast { unsigned tick, item, run; float effect; float centre[3]; };

class CLiveBlasts
{
public:
	// The answers of Take.
	enum { eRecorded = 1, eReplayed = 2, eReplayedFallback = 3 };

	// A blast wave on the actor at the cursor tick of the explosive item, in the run run (A2). With compare (the run compares
	// its samples with the recorded path) and a record of (tick, item): effect and centre take the record's values, the record
	// becomes this run's, answer 2. With compare, no record of (tick, item) and exactly one record on that tick (round 2
	// ruling 5: that the explosive's id repeats across reloads is inferred, not measured) that another run made or last
	// replayed (a record this run already used belongs to another of this run's explosives): that record is used the same
	// way, its item goes to fallback_item (when given), answer 3, so the caller can log 'fallback item=<id>'. Else (no compare, or
	// nothing to replay) the given values are stored as this run's record of (tick, item), replacing one, answer 1.
	int Take(unsigned tick, unsigned item, unsigned run, bool compare, float& effect, float centre[3], unsigned* fallback_item = 0)
	{
		SLiveBlast* match = find(tick, item);
		if (compare && !match)
		{
			SLiveBlast* only = 0;
			unsigned on_tick = 0;
			for (size_t i = 0; i < m_list.size(); ++i)
				if (m_list[i].tick == tick) { only = &m_list[i]; ++on_tick; }
			if (on_tick == 1 && only->run != run)
			{
				replay(*only, run, effect, centre);
				if (fallback_item) *fallback_item = only->item;
				return eReplayedFallback;
			}
		}
		if (compare && match)
		{
			replay(*match, run, effect, centre);
			return eReplayed;
		}
		if (!match)
		{
			m_list.push_back(SLiveBlast());
			match = &m_list.back();
		}
		match->tick = tick; match->item = item; match->run = run; match->effect = effect;
		for (int k = 0; k < 3; ++k) match->centre[k] = centre[k];
		return eRecorded;
	}

	// The path is cut after sample index (CSession::TruncateFrom): records with tick > index go. A record with tick == index
	// was made in the frame before sample index and still belongs to the kept samples.
	void DropAfter(unsigned index)
	{
		size_t out = 0;
		for (size_t i = 0; i < m_list.size(); ++i) if (m_list[i].tick <= index) m_list[out++] = m_list[i];
		m_list.resize(out);
	}

	// A run's sample index differs and the run replaces the path from there (PushSample's difference branch, before its
	// TruncateFrom): records with tick == index that are not run's go; the replacing run keeps its own.
	void DropForeignAt(unsigned index, unsigned run)
	{
		size_t out = 0;
		for (size_t i = 0; i < m_list.size(); ++i)
			if (m_list[i].tick != index || m_list[i].run == run) m_list[out++] = m_list[i];
		m_list.resize(out);
	}

	// The path is recorded anew (CSession::ResetRun; TakeOver when the run's world is frozen from tick 0): all records go.
	void Clear() { m_list.clear(); }

	size_t Size() const { return m_list.size(); }

	// The record of (tick, item), null for none.
	const SLiveBlast* Find(unsigned tick, unsigned item) const
	{
		for (size_t i = 0; i < m_list.size(); ++i) if (m_list[i].tick == tick && m_list[i].item == item) return &m_list[i];
		return 0;
	}

private:
	SLiveBlast* find(unsigned tick, unsigned item)
	{
		for (size_t i = 0; i < m_list.size(); ++i) if (m_list[i].tick == tick && m_list[i].item == item) return &m_list[i];
		return 0;
	}
	static void replay(SLiveBlast& r, unsigned run, float& effect, float centre[3])
	{
		effect = r.effect;
		for (int k = 0; k < 3; ++k) centre[k] = r.centre[k];
		r.run = run;
	}

	std::vector<SLiveBlast> m_list;
};

}
