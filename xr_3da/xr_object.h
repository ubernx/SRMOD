#ifndef __XR_OBJECT_H__
#define __XR_OBJECT_H__

#include "ispatial.h"
#include "isheduled.h"
//#include "iinputreceiver.h"
#include "irenderable.h"
#include "icollidable.h"

// refs
class	ENGINE_API	IRender_Visual;
class	ENGINE_API	IRender_Sector;
class	ENGINE_API	IRender_ObjectSpecific;
class	ENGINE_API	CCustomHUD;
class	NET_Packet	;
class	CSE_Abstract;

//-----------------------------------------------------------------------------------------------------------
#define CROW_RADIUS	(30.f)
// tas_zone_crows (console, default 1): in lockstep an object whose TASCrowGated() is true (the anomaly zones, CCustomZone)
// gets UpdateCL only when vanilla crow mode would give it (CObjectList::Update). 0: every tick, the legacy lockstep
// behaviour, so that scripts verified before can be replayed as they were.
ENGINE_API extern BOOL		g_tas_zone_crows;
//-----------------------------------------------------------------------------------------------------------
//	CObject
//-----------------------------------------------------------------------------------------------------------
#pragma pack(push,4)
class	ENGINE_API						CObject :	
	public DLL_Pure,
	public ISpatial,
	public ISheduled,
	public IRenderable,
	public ICollidable	//,
	//public IInputReceiver,
	//public IEventReceiver
{
public:
	struct	SavedPosition
	{
		u32			dwTime;
		Fvector		vPosition;
	};
	union	ObjectProperties
	{
		struct 
		{
			u32	net_ID			:	16;
			u32	bActiveCounter	:	8;
			u32	bEnabled		:	1;
			u32	bVisible		:	1;
			u32	bDestroy		:	1;
			u32	net_Local		:	1;
			u32	net_Ready		:	1;
			u32 net_SV_Update	:	1;
			u32 crow			:	1;
			u32 tas_crow_due	:	1;	// tas_zone_crows: see TASCrowGated
		};
		u32	storage;
	};
private:
	// Some property variables
	ObjectProperties					Props;
	shared_str							NameObject;
	shared_str							NameSection;
	shared_str							NameVisual;
protected:
	// Parentness
	CObject*							Parent;

	// Geometric (transformation)
	svector<SavedPosition,4>			PositionStack;
public:
#ifdef DEBUG
	u32									dbg_update_cl;
#endif
	u32									dwFrame_UpdateCL;
	u32									dwFrame_AsCrow;

	// Crow-MODE
	// if (object_is_visible)
	// if (object_is_near)
	// if (object_is_crow_always)
		void							MakeMeCrow_internal	();
		void							MakeMeCrow			();
private:
		// The vanilla body of MakeMeCrow without the tas_zone_crows due mark (renderable_Render). Non-virtual.
		void							MakeMeCrow_vanilla	();
public:

	ICF	void							IAmNotACrowAnyMore	()					{
		Props.crow						= false	;
	}
	// tas_zone_crows: the mark of a gated object (TASCrowGated) that MakeMeCrow was called for it since its last update.
	ICF bool							TASCrowDue			()			const	{ return 0!=Props.tas_crow_due;	}
	ICF void							TASCrowClearDue		()					{ Props.tas_crow_due = 0;			}
	// The TAS editor's savestate puts the mark back (design 2026-12-06-tas-electra-prediction, E7).
	ICF void							TASCrowSetDue		(bool due)			{ Props.tas_crow_due = due ? 1 : 0;	}
	virtual BOOL						AlwaysTheCrow		()					{ return FALSE; }

	// Network
	ICF BOOL							Local				()			const	{ return Props.net_Local;	}
	ICF BOOL							Remote				()			const	{ return !Props.net_Local;	}
	ICF u16								ID					()			const	{ return Props.net_ID;		}
	ICF void							setID				(u16 _ID)			{ Props.net_ID = _ID;		}
	virtual BOOL						Ready				()					{ return Props.net_Ready;	}
	virtual float						shedule_Scale		()					{ return Device.vCameraPosition.distance_to(Position())/200.f; }
	virtual bool						shedule_Needed		()					{return processing_enabled();};

	// Parentness
	IC CObject*							H_Parent			()					{ return Parent;						}
	IC const CObject*					H_Parent			()			const	{ return Parent;						}
	CObject*							H_Root				()					{ return Parent?Parent->H_Root():this;	}
	const CObject*						H_Root				()			const	{ return Parent?Parent->H_Root():this;	}
	CObject*							H_SetParent			(CObject* O, bool just_before_destroy = false);

	// Geometry xform
	virtual void						Center				(Fvector& C) const;
	IC const Fmatrix&					XFORM				()			 const	{ VERIFY(_valid(renderable.xform));	return renderable.xform;	}
	ICF Fmatrix&						XFORM				()					{ return renderable.xform;			}
	virtual void						spatial_register	();
	virtual void						spatial_unregister	();
	virtual void						spatial_move		();
	void								spatial_update		(float eps_P, float eps_R);

	ICF Fvector&						Direction			() 					{ return renderable.xform.k;		}
	ICF const Fvector&					Direction			() 			const	{ return renderable.xform.k;		}
	ICF Fvector&						Position			() 					{ return renderable.xform.c;		}
	ICF const Fvector&					Position			() 			const	{ return renderable.xform.c;		}
	virtual float						Radius				()			const;
	virtual const Fbox&					BoundingBox			()			const;
	
	IC IRender_Sector*					Sector				()					{ return H_Root()->spatial.sector;	}
	IC IRender_ObjectSpecific*			ROS					()					{ return renderable_ROS();			}
	virtual BOOL						renderable_ShadowGenerate	()			{ return TRUE;						}
	virtual BOOL						renderable_ShadowReceive	()			{ return TRUE;						}

	// Accessors and converters
	ICF IRender_Visual*					Visual				()					{ return renderable.visual;			}
	ICF ICollisionForm*					CFORM				() const			{ return collidable.model;			}
	virtual		CObject*				dcast_CObject		()					{ return this;						}
	virtual		IRenderable*			dcast_Renderable	()					{ return this;						}
	virtual void						OnChangeVisual		()					{ }

	// Name management
	ICF shared_str						cName				()			const	{ return NameObject;				}
	void								cName_set			(shared_str N);
	ICF shared_str						cNameSect			()			const	{ return NameSection;				}
	void								cNameSect_set		(shared_str N);
	ICF shared_str						cNameVisual			()			const	{ return NameVisual;				}
	void								cNameVisual_set		(shared_str N);
	virtual	shared_str					shedule_Name		() const			{ return cName(); };
	
	// Properties
	void								processing_activate		();				// request	to enable	UpdateCL
	void								processing_deactivate	();				// request	to disable	UpdateCL
	bool								processing_enabled		()				{ return 0!=Props.bActiveCounter;	}

	void								setVisible			(BOOL _visible);
	ICF BOOL							getVisible			()			const	{ return Props.bVisible;			}
	void								setEnabled			(BOOL _enabled);
	ICF BOOL							getEnabled			()			const	{ return Props.bEnabled;			}
		void							setDestroy			(BOOL _destroy);
	ICF BOOL							getDestroy			()			const	{ return Props.bDestroy;			}
	ICF void							setLocal			(BOOL _local)		{ Props.net_Local = _local?1:0;		}
	ICF BOOL							getLocal			()			const	{ return Props.net_Local;			}
	ICF void							setSVU				(BOOL _svu)			{ Props.net_SV_Update	= _svu?1:0;	}
	ICF BOOL							getSVU				()			const	{ return Props.net_SV_Update;		}
	ICF void							setReady			(BOOL _ready)		{ Props.net_Ready = _ready?1:0;		}
	ICF BOOL							getReady			()			const	{ return Props.net_Ready;			}

	//---------------------------------------------------------------------
										CObject				();
	virtual								~CObject			();

	virtual void						Load				(LPCSTR section);
	
	// Update
	virtual void						shedule_Update		(u32 dt);							// Called by sheduler
	virtual void						renderable_Render	();

	virtual void						UpdateCL			();									// Called each frame, so no need for dt
	virtual BOOL						net_Spawn			(CSE_Abstract* data);
	virtual void						net_Destroy			();
	virtual void						net_Export			(NET_Packet& P) {};					// export to server
	virtual void						net_Import			(NET_Packet& P) {};					// import from server
	virtual	void						net_ImportInput		(NET_Packet& P)	{};
	virtual BOOL						net_Relevant		()				{ return FALSE; };	// relevant for export to server
	virtual void						net_MigrateInactive	(NET_Packet& P)	{ Props.net_Local = FALSE;		};
	virtual void						net_MigrateActive	(NET_Packet& P)	{ Props.net_Local = TRUE;		};
	virtual void						net_Relcase			(CObject*	 O) { };				// destroy all links to another objects

	// Position stack
	IC u32								ps_Size				()			const	{ return PositionStack.size(); }
	virtual	SavedPosition				ps_Element			(u32 ID)	const;
	virtual void						ForceTransform		(const Fmatrix& m)	{};

	// HUD
	virtual void						OnHUDDraw			(CCustomHUD* hud)	{};

	// Active/non active
	virtual void						OnH_B_Chield		();		// before
	virtual void						OnH_B_Independent	(bool just_before_destroy);
	virtual void						OnH_A_Chield		();		// after
	virtual void						OnH_A_Independent	();

public:
	virtual bool						register_schedule	() const {return true;}

	// tas_zone_crows. Lockstep turns crow mode off (CLevel::OnFrame) so that the set of objects updated does not depend
	// on rendering, and then every active object gets UpdateCL on every tick. An anomaly zone runs its state machine from
	// UpdateCL with the frame's dt, so in lockstep a zone far from the camera ran its cycle many times faster than in the
	// vanilla frame loop, where it is a crow only after its scheduled update or within CROW_RADIUS of the camera. A gated
	// object is updated in lockstep only when it is due: when MakeMeCrow was called for it since its last update, from
	// every source but the render (renderable_Render), whose calls depend on the view and the frame rate. The mark is the
	// last free bit of Props and this virtual is the last one declared, so CObject keeps its size and the slots of its
	// other virtuals; XR_3DA.exe and xrGame.dll must still be built and shipped together.
	virtual bool						TASCrowGated		() const {return false;}
};

#pragma pack(pop)

#endif //__XR_OBJECT_H__
