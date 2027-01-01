////////////////////////////////////////////////////////////////////////////
//	Module 		: script_sound_inline.h
//	Created 	: 06.02.2004
//  Modified 	: 06.02.2004
//	Author		: Dmitriy Iassenev
//	Description : XRay Script sound class inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

// Without a sound device (OpenAL could not open one) a sound has no handle, and a sound that is not
// playing has no feedback and no parameters. The accessors below then answer 0 or do nothing instead
// of reading through a NULL pointer: a script binder that calls them catches the access violation
// and drops itself, and an actor saved without its binder gives a save that cannot be loaded.

IC	u32	CScriptSound::Length				()
{
	VERIFY					(m_sound._handle());
	return					(m_sound._handle() ? m_sound._handle()->length_ms() : 0);
}

IC	void CScriptSound::Play					(CScriptGameObject *object)
{
	Play					(object,0.f,0);
}

IC	void CScriptSound::Play					(CScriptGameObject *object, float delay)
{
	Play					(object,delay,0);
}
		
IC	void CScriptSound::PlayAtPos			(CScriptGameObject *object, const Fvector &position)
{
	PlayAtPos				(object,position,0.f,0);
}

IC	void CScriptSound::PlayAtPos			(CScriptGameObject *object, const Fvector &position, float delay)
{
	PlayAtPos				(object,position,delay,0);
}

IC	void CScriptSound::SetMinDistance		(const float fMinDistance)
{
	VERIFY				(m_sound._handle());
	m_sound.set_range(fMinDistance,GetMaxDistance());
}

IC	void CScriptSound::SetMaxDistance		(const float fMaxDistance)
{
	VERIFY				(m_sound._handle());
	m_sound.set_range(GetMinDistance(),fMaxDistance);
}

IC	const float	CScriptSound::GetFrequency	() const
{
	VERIFY				(m_sound._handle());
	const CSound_params	*params = m_sound.get_params();
	return				(params ? params->freq : 0.f);
}

IC	const float CScriptSound::GetMinDistance() const
{
	VERIFY				(m_sound._handle());
	const CSound_params	*params = m_sound.get_params();
	return				(params ? params->min_distance : 0.f);
}

IC	const float CScriptSound::GetMaxDistance() const
{
	VERIFY				(m_sound._handle());
	const CSound_params	*params = m_sound.get_params();
	return				(params ? params->max_distance : 0.f);
}

IC	const float	CScriptSound::GetVolume		() const
{
	VERIFY				(m_sound._handle());
	const CSound_params	*params = m_sound.get_params();
	return				(params ? params->volume : 0.f);
}

IC	bool CScriptSound::IsPlaying			() const
{
	VERIFY				(m_sound._handle());
	return				(!!m_sound._feedback());
}

IC	void CScriptSound::Stop					()
{
	VERIFY				(m_sound._handle());
	m_sound.stop		();
}

IC	void CScriptSound::StopDeffered			()
{
	VERIFY				(m_sound._handle());
	m_sound.stop_deffered();
}

IC	void CScriptSound::SetPosition			(const Fvector &position)
{
	VERIFY				(m_sound._handle());
	if (m_sound._feedback())
		m_sound.set_position(position);
}

IC	void CScriptSound::SetFrequency			(float frequency)
{
	VERIFY				(m_sound._handle());
	m_sound.set_frequency(frequency);
}

IC	void CScriptSound::SetVolume			(float volume)
{
	VERIFY				(m_sound._handle());
	m_sound.set_volume	(volume);
}

IC	const CSound_params *CScriptSound::GetParams	()
{
	VERIFY				(m_sound._handle());
	return				(m_sound.get_params());
}

IC	void CScriptSound::SetParams			(CSound_params *sound_params)
{
	VERIFY				(m_sound._handle());
	m_sound.set_params	(sound_params);
}
