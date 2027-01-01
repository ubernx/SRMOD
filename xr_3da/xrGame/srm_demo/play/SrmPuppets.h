#pragma once

// The puppets of an open demo (design G.4, G.5): every character, monster,
// weapon, item, door and body that the demo holds at the shown time, and the first person model. A puppet is a model in
// the spatial database without anything of a game object; where it stands and how its bones lie is a function of the
// file and the time alone. Main thread only. Include it after the engine's stdafx.h.
//
// Frame phase: Sync makes and deletes them. Show window, before the level is drawn: Show places, poses and lights them.
// Everything that comes from the file is checked against the model of this installation before it reaches the engine.

#include "../../../ISpatial.h"
#include "../../../IRenderable.h"
#include "../../../SkeletonAnimated.h"
#include "../../../srm_demo/dev/SrmReaderInterval.h"

namespace srmd { namespace play {

// What one skeleton shows.
struct SPoseInput
{
	u64				mask;
	u32				root;				// u32(-1): as the model has it
	u32				has_mask;
	u32				blends, spins, bones;
	SBlendState		blend[kMaxBlends];
	SSrmSpin		spin[kMaxSpins];
	SSrmBone		bone[kMaxBones];
};

// The skeleton of one model, posed from a SPoseInput (G.5, Posing). The bones keep pointers into this object, so it
// must live as long as the model is drawn.
class CPuppetSkeleton
{
public:
	CPuppetSkeleton() : m_visual(NULL), m_posed(false) {}
	void			Attach		(IRender_Visual* visual);	// a model that was just made
	// In the show window. The same input again costs nothing but two time stamps.
	void			Pose		(const SPoseInput& in);
	static u32		Dropped		()		{ return s_dropped; }	// blends, spins and bones that do not fit their model

private:
	struct SMatrix	{ Fmatrix m; u32 right; };

	CPuppetSkeleton	(const CPuppetSkeleton&);
	void operator=	(const CPuppetSkeleton&);
	static void		OnSpin		(CBoneInstance* B);
	static void		OnBone		(CBoneInstance* B);

	IRender_Visual*	m_visual;
	bool			m_posed;
	SPoseInput		m_last;
	SMatrix			m_spin[kMaxSpins];
	xr_vector<SMatrix>	m_bone;			// made once at full size: the bones point into it
	u8				m_spin_at[kMaxSpins], m_bone_at[kMaxBones];		// the bones that have a callback
	u32				m_spins, m_bones;
	static u32		s_dropped;
};

class CSrmPuppet : public ISpatial, public IRenderable
{
public:
	CSrmPuppet		(u32 id, u32 visual_dict, u32 cls, u32 flags, IRender_Visual* visual);

	virtual IRenderable*	dcast_Renderable			()	{ return this; }
	virtual void			renderable_Render			();
	virtual BOOL			renderable_ShadowGenerate	()	{ return m_flags & PUF_CASTS_SHADOW ? TRUE : FALSE; }
	virtual BOOL			renderable_ShadowReceive	()	{ return m_flags & PUF_RECEIVES_SHADOW ? TRUE : FALSE; }

	void			Place		();					// the sphere follows matrix and model
	void			InWorld		(bool on);

	const u32		m_id, m_visual_dict, m_class, m_flags;
	u32				m_parent;						// id of the puppet it hangs on, 0: none
	bool			m_shown;						// it has a place at the shown time and may be drawn
	bool			m_lit;
	xr_vector<CSrmPuppet*>	m_children;				// of the shown time
	CPuppetSkeleton	m_skeleton;
};

class CPuppetScene
{
public:
	CPuppetScene();
	// Frame phase. iv NULL: no world is shown, all puppets go (into the model pool).
	void			Sync		(const SSrmInterval* iv, u64 t_us);
	// Show window, after the camera and the clocks were set. camera: where the recorded camera stands when its view is
	// shown, NULL: another view, in which the body of the actor is seen and the first person model is not. hud_shift: what
	// the first person model moves by in the space of the camera, for a turn of the recorded view (E.6a CAM TURN); NULL:
	// nothing.
	void			Show		(const SSrmInterval* iv, u64 t_us, s64 global_us, const Fvector* camera, const Fvector* hud_shift);
	void			Clear		();					// before the model pool is cleared, and when the demo closes

	// What the file says of a skeleton at a time.
	static void		Input		(const SSrmInterval& iv, const SSrmPuppetTrack& track, u64 t_us, s64 global_us, SPoseInput& in);

	const xr_vector<CSrmPuppet*>&	List	() const	{ return m_list; }		// rising id
	CSrmPuppet*		Find		(u32 id) const;
	u32				Shown		() const	{ return m_shown; }
	bool			HudShown	() const	{ return m_hud_shown; }
	IRender_Visual*	HudVisual	() const	{ return m_hud_shown ? m_hud : NULL; }
	const Fmatrix&	HudRelative	() const	{ return m_hud_relative; }	// in the space of the camera
	u32				Pose_us		() const	{ return m_pose_us; }
	u32				Light_us	() const	{ return m_light_us; }	// of the last picture that had something to light

private:
	static void		OnHudDraw	(u32 pass);
	void			DrawHud		(u32 pass);
	void			SyncHud		(const SSrmInterval& iv, u64 t_us);
	void			ShowHud		(const SSrmInterval& iv, u64 t_us, s64 global_us, const Fvector* shift);
	void			DropHud		();
	void			PlaceChild	(CSrmPuppet& p, const SAttachment& a);

	xr_vector<CSrmPuppet*>	m_list, m_next;
	CSrmPuppet*		m_actor;
	bool			m_first_person;
	u32				m_shown;
	u64				m_last_us;						// the time shown last
	u32				m_pose_us, m_light_us;
	SPoseInput		m_input;

	IRender_Visual*	m_hud;
	u32				m_hud_dict;
	bool			m_hud_shown;
	Fmatrix			m_hud_relative;					// in the space of the camera
	Fmatrix			m_hud_matrix;
	CPuppetSkeleton	m_hud_skeleton;
	float			m_hud_fov;						// of the player, below 0: not taken
};

CPuppetScene& Puppets();

}}
