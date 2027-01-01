#pragma once

#include "customzone.h"
#include "script_export_space.h"

class CMosquitoBald : public CCustomZone
{
private:
	typedef	CCustomZone	inherited;
	friend struct tased::SStateAccess;	// the TAS editor's savestate (design 2026-12-06-tas-electra-prediction, E7)
public:
	CMosquitoBald(void);
	virtual ~CMosquitoBald(void);

	virtual void Load(LPCSTR section);
	virtual void Postprocess(f32 val);
	virtual bool EnableEffector() {return true;}


	virtual void Affect(SZoneObjectInfo* O);
	// TAS editor (design 2026-12-07-tas-electra-bolt, B3): Affect on a ghost bolt member of the frozen world.
	virtual void TasAffectGhost(SZoneObjectInfo* O);

protected:
	virtual bool BlowoutState();
	//для того чтобы blowout обновился один раз
	//после того как зона перключилась в другое состояние
	bool m_bLastBlowoutUpdate;

	DECLARE_SCRIPT_REGISTER_FUNCTION
};
add_to_type_list(CMosquitoBald)
#undef script_type_list
#define script_type_list save_type_list(CMosquitoBald)