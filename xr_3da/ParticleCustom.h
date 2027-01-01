//---------------------------------------------------------------------------
#ifndef ParticleCustomH
#define ParticleCustomH
//---------------------------------------------------------------------------
class ENGINE_API	IParticleCustom		: public IRender_Visual
{
public:
	// geometry-format
	ref_geom		geom;
public:
	virtual 		~IParticleCustom	(){;}

    virtual void 	OnDeviceCreate		()=0;
    virtual void 	OnDeviceDestroy		()=0;

    virtual void	UpdateParent		(const Fmatrix& m, const Fvector& velocity, BOOL bXFORM)=0;
	virtual void	OnFrame				(u32 dt)=0;

	virtual void	Play				()=0;
    virtual void	Stop				(BOOL bDefferedStop=TRUE)=0;
	virtual BOOL	IsPlaying			()=0;

    virtual u32		ParticlesCount		()=0;

	virtual float	GetTimeLimit		()=0;
    virtual BOOL	IsLooped			(){return GetTimeLimit()<0.f;}

	virtual const shared_str	Name		()=0;

	virtual IParticleCustom*	dcast_ParticleCustom	()				{ return this;	}

	// srm demos: the place given by the last UpdateParent, for effects that live already when a recording starts. After a
	// call without bXFORM only the position is kept (the actions took the turn in), so the matrix is a translation then.
	// TRUE: the call had bXFORM, the effect is simulated in the space of this matrix.
	virtual BOOL	SRMParticleParent	(Fmatrix& m) const	=0;
};

//---------------------------------------------------------------------------
#endif //ParticleCustomH
 