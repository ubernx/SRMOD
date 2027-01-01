#pragma once

#include "../Effector.h"

// приседание после падения
namespace tased { struct SStateAccess; }
class CEffectorFall : public CEffectorCam
{
	friend struct tased::SStateAccess;
	float	fPower;
	float	fPhase;
public:
	virtual	BOOL	Process(Fvector &p, Fvector &d, Fvector &n, float& fFov, float& fFar, float& fAspect);

	CEffectorFall(float power, float life_time=1);
	virtual ~CEffectorFall();
};
