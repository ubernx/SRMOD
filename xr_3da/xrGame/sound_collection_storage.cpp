////////////////////////////////////////////////////////////////////////////
//	Module 		: sound_collection_storage.cpp
//	Created 	: 13.10.2005
//  Modified 	: 13.10.2005
//	Author		: Dmitriy Iassenev
//	Description : sound collection storage
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "sound_collection_storage.h"
#include "object_broker.h"
#include "../TASLoadClock.h"

CSoundCollectionStorage	*g_sound_collection_storage = 0;

class collection_predicate {
private:
	typedef CSoundCollectionStorage::CSoundCollectionParams		CSoundCollectionParams;
	typedef CSoundCollectionStorage::SOUND_COLLECTION_PAIR		SOUND_COLLECTION_PAIR;

private:
	const CSoundCollectionParams *m_params;

public:
	IC			collection_predicate	(const CSoundCollectionParams &params)
	{
		m_params	= &params;
	}

	IC	bool	operator()				(const SOUND_COLLECTION_PAIR &pair) const
	{
		return		(*m_params == pair.first);
	}
};

// TAS (TASLoadClock.h, only with the replayer on): a collection's seed repeats, from a hash of its parameters
// instead of the real-time counter of its creation. The collections live for the whole process and are shared by
// every player with their parameters, so all of them are seeded again at the first use after a load's start:
// every creature adds its collections when it spawns, before any of them draws.
static u32 tas_collection_key(const CSoundCollectionStorage::CSoundCollectionParams &params)
{
	u32						hash = 2166136261u;
	LPCSTR					texts[2] = {params.m_sound_prefix.size() ? *params.m_sound_prefix : "",
		params.m_sound_player_prefix.size() ? *params.m_sound_player_prefix : ""};
	for (u32 t = 0; t < 2; ++t) {
		for (LPCSTR c = texts[t]; *c; ++c)
			hash			= (hash ^ u8(*c)) * 16777619u;
		hash				= (hash ^ 0xFFu) * 16777619u;
	}
	hash					= (hash ^ params.m_max_count) * 16777619u;
	hash					= (hash ^ u32(params.m_type)) * 16777619u;
	return					(hash);
}

static u32 s_tas_seeded_load	= 0;

CSoundCollectionStorage::~CSoundCollectionStorage	()
{
	delete_data				(m_objects);
}

void CSoundCollectionStorage::reseed					()
{
	OBJECTS::iterator		I = m_objects.begin(), E = m_objects.end();
	for ( ; I != E; ++I)
		(*I).second->seed	(u32(CPU::QPC() & 0xffffffff));
}

const CSoundCollectionStorage::SOUND_COLLECTION_PAIR&
CSoundCollectionStorage::object						(const CSoundCollectionParams &params)
{
	const bool				tas_seeds = !!TASLoadClockSeedsActive();
	if (tas_seeds && s_tas_seeded_load != TASLoadClockLoads()) {
		s_tas_seeded_load	= TASLoadClockLoads();
		OBJECTS::iterator	J = m_objects.begin(), E = m_objects.end();
		for ( ; J != E; ++J)
			(*J).second->seed	(tas_tick_seed(tas_collection_key((*J).first), c_tas_seed_stream_sound_collection));
	}

	OBJECTS::const_iterator	I = std::find_if(m_objects.begin(),m_objects.end(),collection_predicate(params));
	if (I != m_objects.end())
		return				(*I);

	m_objects.push_back		(std::make_pair(params,xr_new<CSoundCollection>(params)));
	if (tas_seeds)
		m_objects.back().second->seed	(tas_tick_seed(tas_collection_key(params), c_tas_seed_stream_sound_collection));
	return					(m_objects.back());
}
