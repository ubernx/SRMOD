#pragma once

// The field visitor of the actor savestate (spec 7.5, amendments K1, K2, K5, K9). Every captured class
// is described once, in one function SStateAccess::<Class>(CStateIO& io, <Class>& object), and that
// function is the only place its members are touched for all five modes:
//
//   capture   the field's bytes are appended to the blob;
//   check     the blob is read as a restore reads it and checked against the live structures (every
//             count, presence flag and size, every chunk boundary), nothing is written;
//   restore   the field is overwritten with the blob's bytes (only after a check found nothing);
//   compare   the field is read from two blobs and the first difference is named ("chunk.field");
//   hash      the field's normalized bytes are hashed (stamps relative to their clock);
//   normalized compare  the normalized bytes of two blobs are compared (each blob's stamps relative to
//             its own clocks), every difference is named ("chunk.field"): the same view as the hash,
//             for blobs of two loads;
//   describe  the field's name, kind and size are logged.
//
// The two compares name a field that a list repeats with its element number ("chunk.field[k]" for
// every repetition after the first), and a differing byte of a field split into pieces by its offset
// in the whole field.
//
// In check, compare, hash and describe the live object is never written; the visitor functions use
// the live object only for the type and size of a field. Values that decide the structure of the
// stream (counts, presence) go through Count, CountLive or CountMax, which work on a local variable
// and give every mode the value stored in the blob; CountLive and CountMax also check it against the
// live structure or a bound. A failed check stops the stream (Broken) and names the field
// ("chunk.field", Difference); from then on no field is read and Restoring() is false, so no setter
// ever runs with a value that was not read from the blob.
//
// A field is one of: plain data (Pod, Bytes), a pointer (Ptr: compared within one load, never hashed),
// a stamp of the logical clock (TimeMs, and Time64 for a 64-bit stamp of a clock that follows it),
// of the tick counter (Tick), of the physics step counter (Step) or of the frame counter (Frame:
// stored relative to the current frame, because the frame counter is never rewound). A stamp field
// that can hold "no stamp" names that value (the none argument): the normalized view keeps a none as
// it is, because a none minus the clock would differ in every load. Skip names a member that is
// deliberately not captured; the reason is a comment next to it.

// The captured classes, declared at global scope: an elaborated type specifier inside the namespace
// below would name tased::X in a unit that has not declared X before including this header.
struct dxBody;
struct dxGeomUserData;
class CPHObject;
class CPHIsland;
class CPHCharacter;
class CPHSimpleCharacter;
class CPHActorCharacter;
class CElevatorState;
class CPHMovementControl;
class CActor;
class CCameraBase;
class CEntityCondition;
class CActorCondition;
class CWound;
class CEntityAlive;
class CInventory;
class CHudItem;
class CWeaponHUD;
class CMaterialManager;
class CInventoryItem;
class CWeapon;
class CWeaponMagazined;
class CWeaponPistol;
class CWeaponShotgun;
class CWeaponMagazinedWGrenade;
class CRocketLauncher;
class CWeaponRPG7;
class CWeaponKnife;
class CWeaponBinoculars;
class CMissile;
class CGrenade;
class CBolt;
class CCartridge;
class CCameraManager;
class CCameraShotEffector;
class CEffectorZoomInertion;
class CEffectorBobbing;
class CEffectorFall;
class game_GameState;
class CALifeTimeManager;
class CPHShell;
class CPHElement;
class CPHGeometryOwner;
class CPHJoint;
struct dxJoint;
struct dxJointLimitMotor;
class CCharacterPhysicsSupport;
class ICollisionForm;
class CKinematics;
struct STasEdRagdollRamp;
struct STasEdPickBox;
class CCustomZone;
class CGameObject;

namespace tased {

class CStateIO;

// The friend of every captured class (one "friend struct tased::SStateAccess;" line in its header).
struct SStateAccess {
	// TasEdSavestatePhysics.cpp
	static void Body				(CStateIO& io, dxBody& body);
	static void PHObject			(CStateIO& io, CPHObject& object);
	static void Island				(CStateIO& io, CPHIsland& island);
	static void PHDisabling			(CStateIO& io, CPHCharacter& character);
	static void PHCharacter			(CStateIO& io, CPHCharacter& character);
	static void PHSimpleCharacter	(CStateIO& io, CPHSimpleCharacter& character);
	static void PHActorCharacter	(CStateIO& io, CPHActorCharacter& character);
	static void ElevatorState		(CStateIO& io, CElevatorState& state);
	static void GeomUserData		(CStateIO& io, dxGeomUserData& data);
	static void MovementControl		(CStateIO& io, CPHMovementControl& movement);
	// TasEdSavestateActor.cpp
	static void Actor				(CStateIO& io, CActor& actor);
	static void Camera				(CStateIO& io, CCameraBase& camera);
	static void EntityCondition		(CStateIO& io, CEntityCondition& condition);
	static void ActorCondition		(CStateIO& io, CActorCondition& condition);
	static void Wound				(CStateIO& io, CWound& wound);
	static void EntityAlive			(CStateIO& io, CEntityAlive& entity);
	static void Inventory			(CStateIO& io, CInventory& inventory);
	static void HudItem				(CStateIO& io, CHudItem& item);
	static void WeaponHud			(CStateIO& io, CWeaponHUD& hud);
	static void MaterialManager		(CStateIO& io, CMaterialManager& manager);
	static void ItemCondition		(CStateIO& io, CInventoryItem& item);
	static void ActorView			(CStateIO& io, CActor& actor);
	// The actor's drop torso motion is playing (m_bAnimTorsoPlayed; StateWorldCanCapture, design
	// 2026-12-05-tas-drop-prediction, D5).
	static bool ActorTorsoPlayed	(const CActor& actor);
	// After a restore: the drop torso blends the world played before it lose their end callback (StateFixupActor).
	static void ActorTorsoDropStale	(CActor& actor);
	// TasEdSavestateActor.cpp: the slot items' own state (design 2026-11-27-tas-fire-zoom-prediction, 4)
	static void SlotItem			(CStateIO& io, CInventoryItem& item);
	static void Weapon				(CStateIO& io, CWeapon& weapon);
	static void Magazine			(CStateIO& io, xr_vector<CCartridge>& magazine, bool launcher);
	static void WeaponMagazined		(CStateIO& io, CWeaponMagazined& weapon);
	static void WeaponPistol		(CStateIO& io, CWeaponPistol& weapon);
	static void WeaponShotgun		(CStateIO& io, CWeaponShotgun& weapon);
	static void WeaponWGrenade		(CStateIO& io, CWeaponMagazinedWGrenade& weapon);
	static void RocketLauncher		(CStateIO& io, CRocketLauncher& launcher);
	static void WeaponRPG7			(CStateIO& io, CWeaponRPG7& weapon);
	static void WeaponKnife			(CStateIO& io, CWeaponKnife& weapon);
	static void WeaponBinoculars	(CStateIO& io, CWeaponBinoculars& weapon);
	static void Missile				(CStateIO& io, CMissile& missile);
	static void Grenade				(CStateIO& io, CGrenade& grenade);
	static void Bolt				(CStateIO& io, CBolt& bolt);
	// TasEdSavestateActor.cpp: the actor's camera manager and the effectors a throw reads
	static void CameraManager		(CStateIO& io, CActor& actor);
	static void ShotEffector		(CStateIO& io, CCameraShotEffector& effector);
	static void ZoomInertion		(CStateIO& io, CEffectorZoomInertion& effector);
	static void Bobbing				(CStateIO& io, CEffectorBobbing& effector);
	static void FallEffector		(CStateIO& io, CEffectorFall& effector);
	// TasEdSavestateWorld.cpp
	static void GameTime			(CStateIO& io, game_GameState& game);
	static void AlifeTime			(CStateIO& io, CALifeTimeManager& t);
	// TasEdSavestateWorld.cpp: every level changer (the check state the replay gate levelchange(n) predicts from)
	static void LevelChangers		(CStateIO& io);
	// TasEdSavestateWorld.cpp: the predicted zones and the band of their strikes (design 2026-12-06-tas-electra-prediction, E7)
	static void Zones				(CStateIO& io, u32 next_tick_ms);
	// TasEdWorld.cpp: what the electra prediction reads of the actor's gates and of a zone's members
	static void ZoneGates			(CActorCondition& condition, float (&params)[8], bool (&latched)[3]);
	static CGameObject* ZoneLivingMember(CCustomZone& zone);
	// TasEdWorld.cpp: the ghost bolt members removed, the zone's state (design 2026-12-07-tas-electra-bolt)
	static void ZoneDropGhosts		(CCustomZone& zone);
	static u32 ZoneStateOf			(CCustomZone& zone);
	// TasEdSavestatePhysObjects.cpp: the frozen world's simulated shells (design 2026-11-27-tas-physics-prediction, 5)
	static void PhysShell			(CStateIO& io, CPHShell* shell);		// shell NULL: the blob alone (no live shell to check against)
	static void PhysElement			(CStateIO& io, CPHElement* element);
	static void GeometryOwner		(CStateIO& io, CPHGeometryOwner* owner);
	static void PhysJoint			(CStateIO& io, CPHJoint* joint);
	static void OdeJoint			(CStateIO& io, dxJoint* joint);
	static void JointLimitMotor		(CStateIO& io, dxJointLimitMotor* limot);
	static void PhysObjects			(CStateIO& io);							// the chunk physics_objects
	static void PhysOrder			(CStateIO& io);							// the simulated objects' order in CPHWorld::m_objects
	static void PhysFinish			();										// after a restore's visit: the order, the spatial moves, the dirty flags, the visuals
	// TasEdSavestatePhysObjects.cpp: a joined dead ragdoll (design 2026-12-01-tas-corpse-ragdoll-prediction, 5, 7, 8)
	static void RampRead			(CCharacterPhysicsSupport& support, STasEdRagdollRamp& out);	// the ramp state the frozen update writes
	static void RampWrite			(CCharacterPhysicsSupport& support, const STasEdRagdollRamp& in);
	static float RagdollResist		(CCharacterPhysicsSupport& support, bool& wounded);			// the joint resistance by the ramp's formula (the dump)
	static void PickBoxRead			(ICollisionForm& form, STasEdPickBox& out);					// bv_box, bv_sphere
	static void PickBoxWrite		(ICollisionForm& form, const STasEdPickBox& in);
	static void PinVisibox			(CKinematics& kinematics);									// UCalc_Visibox = 0 after the glue's bone refresh
	static int  ShellActiveCount	(CPHShell& shell);											// m_active_count (the dump)
};

enum EStateMode { eModeCapture = 0, eModeRestore, eModeCompare, eModeHash, eModeDescribe, eModeCheck, eModeNormCompare };

class CStateIO {
public:
	// capture: out is filled. check, restore: a is read. compare, normalized compare: a and b are read.
	// hash, describe: a is read.
	CStateIO(EStateMode mode, xr_vector<u8>* out, const u8* a, u32 a_size, const u8* b, u32 b_size)
		: m_mode(mode), m_out(out), m_a(a), m_a_size(a_size), m_b(b), m_b_size(b_size), m_pos_a(0), m_pos_b(0),
		  m_cosmetic(false), m_done(false), m_broken(false), m_hash(2166136261u),
		  m_fault_done(false), m_found(false), m_found_offset(0), m_found_size(0), m_differences(0),
		  m_listed_names(0), m_listed_count(0), m_listed_groups(0), m_group_count(0), m_base(0), m_chunk_index(0), m_last_name(0), m_last_chunk(0), m_last_occurrence(0),
		  m_same_field(false), m_marks(0)
	{
		m_chunk[0] = 0; m_diff[0] = 0; m_fault[0] = 0; m_fault_add[0] = 0; m_find[0] = 0; m_all[0] = 0; m_listed[0] = 0;
		ZeroMemory	(&m_ref_a, sizeof(m_ref_a));
		ZeroMemory	(&m_ref_b, sizeof(m_ref_b));
	}

	EStateMode	Mode		() const	{ return m_mode; }
	bool		Capturing	() const	{ return m_mode == eModeCapture; }
	bool		Restoring	() const	{ return m_mode == eModeRestore && !m_broken; }	// false from the first failed check on
	bool		Checking	() const	{ return m_mode == eModeCheck; }
	bool		Done		() const	{ return m_done; }			// compare: a difference was found
	bool		Broken		() const	{ return m_broken; }		// a blob ended early, or a check failed
	LPCSTR		Difference	() const	{ return m_diff; }			// "chunk.field" of the first difference or failed check
	u32			Differences	() const	{ return m_differences; }	// normalized compare: the number of differing fields
	LPCSTR		AllDifferences() const	{ return m_all; }			// normalized compare: their names, as many as fit
	// Normalized compare: the fields ("chunk.field") whose differences are listed apart and not counted
	// (the boot clocks of the editor's self-test E1); names points to count names that outlive the visit.
	// groups (0, or count numbers): the fields of one group number other than 0 must all differ by one
	// amount (a stamp, or a value of four or eight bytes; an equal one by 0): a field that differs by
	// another amount than the group's first counts as a difference, named
	// "<field>(<delta>)!=<the group's first field>(<delta>)".
	void		SetListed	(const char* const* names, u32 count, const u32* groups = 0)	{ m_listed_names = names; m_listed_count = count; m_listed_groups = groups; }
	LPCSTR		ListedDifferences() const	{ return m_listed; }	// the listed fields that differ, each with both values and by how much
	// Normalized compare, after the visit: each group's common offset goes into ListedDifferences
	// ("offset +<n> of <the group's first field>'s group").
	void		EndListed	()
	{
		for (u32 i = 0; i < m_group_count; ++i)
		{
			string256	item;
			_snprintf_s	(item, sizeof(item), _TRUNCATE, "offset %+I64d of %s's group", m_groups[i].delta, m_groups[i].first);
			AppendListed(item);
		}
		m_group_count	= 0;
	}
	u32			Hash		() const	{ return m_hash; }
	u32			Remaining	() const	{ return m_a_size - m_pos_a; }
	const u8*	Peek		() const	{ return m_a + m_pos_a; }	// the blob's bytes of the next field (check, restore)
	// A check failed: the stream stops here and the field is named.
	void		Fail		(LPCSTR name)
	{
		if (m_broken)
			return;
		m_broken	= true;
		Name		(m_diff, name);
	}
	// The test switch: "chunk.field" flips the lowest bit of that field after writing it; "chunk.field+=<amount>"
	// adds the amount instead (fix round 4 of Task 12: a fault the trace fields and the path hash see).
	void		SetFault	(LPCSTR field)
	{
		strcpy_s	(m_fault, sizeof(m_fault), field ? field : "");
		m_fault_add[0]	= 0;
		char* add	= strstr(m_fault, "+=");
		if (add)
		{
			strcpy_s(m_fault_add, sizeof(m_fault_add), add + 2);
			*add	= 0;
		}
	}
	bool		FaultDone	() const	{ return m_fault_done; }
	// describe: instead of logging, finds the first field named "chunk.field", in any case (its offset and size in the blob).
	void		SetFind		(LPCSTR field)	{ strcpy_s(m_find, sizeof(m_find), field ? field : ""); }
	bool		Found		(u32& offset, u32& size) const	{ offset = m_found_offset; size = m_found_size; return m_found; }
	// capture: a list of offsets in the output. With a list set, Mark() appends the offset the next field gets (the
	// output's current size); in every other mode and without a list it does nothing. Used only by
	// StateCaptureShellFlags (the start check's auto-disable flags, plan 2026-12-05, section 10).
	void		SetMarks	(xr_vector<u32>* marks)	{ m_marks = marks; }
	void		Mark		()
	{
		if (m_mode == eModeCapture && m_marks && m_out)
			m_marks->push_back((u32)m_out->size());
	}

	// A chunk groups the fields of one area; a cosmetic chunk is restored but neither compared nor hashed.
	void BeginChunk(LPCSTR name, bool cosmetic)
	{
		strcpy_s		(m_chunk, sizeof(m_chunk), name);
		m_cosmetic		= cosmetic;
		++m_chunk_index;
		if (m_mode == eModeDescribe && !m_find[0])
			Msg			("[tas_editor] state chunk %s%s", name, cosmetic ? " (cosmetic)" : "");
	}

	template <class T> void Pod(LPCSTR name, T& value)		{ Field(name, &value, sizeof(T), eKindPod); }
	void Bytes(LPCSTR name, void* pointer, u32 size)		{ Field(name, pointer, size, eKindPod); }
	// A piece of a field split into several (base: where the piece begins in the whole field, so that the
	// normalized compare names a differing byte by its offset in the whole field).
	void Bytes(LPCSTR name, void* pointer, u32 size, u32 base)
	{
		m_base			= base;
		Field			(name, pointer, size, eKindPod);
		m_base			= 0;
	}
	template <class T> void Ptr(LPCSTR name, T*& value)		{ Field(name, &value, sizeof(T*), eKindPointer); }
	void TimeMs(LPCSTR name, u32& stamp)					{ Field(name, &stamp, sizeof(stamp), eKindTime); }
	void TimeMs(LPCSTR name, u32& stamp, u32 none)			{ Field(name, &stamp, sizeof(stamp), eKindTime, true, none); }
	void Time64(LPCSTR name, u64& stamp)					{ Field(name, &stamp, sizeof(stamp), eKindTime64); }
	void Tick(LPCSTR name, u64& stamp)						{ Field(name, &stamp, sizeof(stamp), eKindTick); }
	void Tick(LPCSTR name, u64& stamp, u64 none)			{ Field(name, &stamp, sizeof(stamp), eKindTick, true, none); }
	void Step(LPCSTR name, u64& stamp)						{ Field(name, &stamp, sizeof(stamp), eKindStep); }
	void Step(LPCSTR name, u64& stamp, u64 none)			{ Field(name, &stamp, sizeof(stamp), eKindStep, true, none); }
	// A stamp of the physics world's count of the steps lockstep scheduled (CPHWorld::m_tas_scheduled_steps),
	// and of the replayer's step clock (TASReplayPhysics): two more step counters, each with its own
	// reference (RefSched, RefReplayerStep).
	void SchedStep(LPCSTR name, u64& stamp, u64 none)		{ Field(name, &stamp, sizeof(stamp), eKindSched, true, none); }
	void ReplayerStep(LPCSTR name, u64& stamp)				{ Field(name, &stamp, sizeof(stamp), eKindReplayerStep); }
	void ReplayerStep(LPCSTR name, u64& stamp, u64 none)	{ Field(name, &stamp, sizeof(stamp), eKindReplayerStep, true, none); }
	void Frame(LPCSTR name, u32& stamp)
	{
		// Stored relative to the current frame: the frame counter is never rewound. The game compares
		// these stamps only with the current frame (equal or not; u32(-1) means none), and a time-sliced
		// session renders a varying number of frames per tick, so every earlier frame is stored as -1.
		s32 relative	= 0;
		if (m_mode == eModeCapture)
		{
			relative	= stamp == u32(-1) ? s32(0x80000000) : s32(stamp - Device.dwFrame);
			if (relative < 0 && relative != s32(0x80000000))
				relative = -1;
		}
		Field			(name, &relative, sizeof(relative), eKindPod);
		if (m_mode == eModeRestore && !m_broken)
			stamp		= relative == s32(0x80000000) ? u32(-1) : Device.dwFrame + u32(relative);
	}
	// The reference clocks of the normalized view (K2): plain fields that are not hashed themselves
	// and that later stamps are hashed relative to.
	void RefTime(LPCSTR name, u32& value)					{ Field(name, &value, sizeof(value), eKindRefTime); }
	void RefTick(LPCSTR name, u64& value)					{ Field(name, &value, sizeof(value), eKindRefTick); }
	void RefStep(LPCSTR name, u64& value)					{ Field(name, &value, sizeof(value), eKindRefStep); }
	void RefSched(LPCSTR name, u64& value)					{ Field(name, &value, sizeof(value), eKindRefSched); }
	void RefReplayerStep(LPCSTR name, u64& value)			{ Field(name, &value, sizeof(value), eKindRefReplayerStep); }
	// A value that decides the structure of the stream; count is a local variable. Every mode but
	// capture sets it from blob a; compare stops when blob b holds another value.
	void Count(LPCSTR name, u32& count)
	{
		u32 local		= count;
		Field			(name, &local, sizeof(local), eKindCount);
		count			= local;
	}
	// A count or presence flag that must equal the live structure's (live: the live value; in capture
	// it is what is stored). check and restore fail on another value and go on with the live one.
	void CountLive(LPCSTR name, u32& count, u32 live)
	{
		Count			(name, count);
		if ((m_mode == eModeCheck || m_mode == eModeRestore) && !m_broken && count != live)
		{
			Fail		(name);
			count		= live;
		}
	}
	// The size of a list in the blob: at most max, and at most one element per remaining byte. Every
	// mode but capture fails on a larger value and goes on with 0 (no loop or resize by a garbage count).
	void CountMax(LPCSTR name, u32& count, u32 max)
	{
		Count			(name, count);
		if (m_mode != eModeCapture && !m_broken && (count > max || count > Remaining()))
		{
			Fail		(name);
			count		= 0;
		}
	}
	// Compared within one load and restored, never hashed (like a pointer): ::Random, and members a run of
	// the local actor never writes, which hold what the load left (each with its reason).
	void Unhashed(LPCSTR name, void* pointer, u32 size)	{ Field(name, pointer, size, eKindPointer); }
	// An ODE vector (dVector3: four dReals): restored and compared within one load whole, hashed by its
	// three components. The fourth is padding that the copies of ODE and of the game leave as it happens
	// to be.
	template <class T> void Vec3(LPCSTR name, T (&v)[4])
	{
		Field			(name, &v[0], 3 * sizeof(T), eKindPod);
		m_same_field	= true;		// the second part of the same field: the same element number
		Field			(name, &v[3], sizeof(T), eKindPointer);
		m_same_field	= false;
	}
	void Skip(LPCSTR /*name*/)								{}

private:
	enum EKind { eKindPod, eKindPointer, eKindTime, eKindTick, eKindStep, eKindRefTime, eKindRefTick, eKindRefStep, eKindCount, eKindTime64,
		eKindSched, eKindRefSched, eKindReplayerStep, eKindRefReplayerStep };

	// The reference clocks of one blob (K2), read from its own clock fields.
	struct SRefs { u32 time; u64 tick; u64 step; u64 sched; u64 replayer_step; };

	static bool IsRef(EKind kind)
	{
		return kind == eKindRefTime || kind == eKindRefTick || kind == eKindRefStep || kind == eKindRefSched || kind == eKindRefReplayerStep;
	}

	static void ReadRef(EKind kind, const u8* p, SRefs& refs)
	{
		if (kind == eKindRefTime)			CopyMemory(&refs.time, p, sizeof(refs.time));
		if (kind == eKindRefTick)			CopyMemory(&refs.tick, p, sizeof(refs.tick));
		if (kind == eKindRefStep)			CopyMemory(&refs.step, p, sizeof(refs.step));
		if (kind == eKindRefSched)			CopyMemory(&refs.sched, p, sizeof(refs.sched));
		if (kind == eKindRefReplayerStep)	CopyMemory(&refs.replayer_step, p, sizeof(refs.replayer_step));
	}

	// A stamp as the normalized view sees it: relative to its clock, a "none" as it is.
	static u64 NormalizedStamp(EKind kind, const u8* p, const SRefs& refs, bool has_none, u64 none)
	{
		u64 stamp	= 0;
		if (kind == eKindTime)
		{
			u32 value;
			CopyMemory	(&value, p, sizeof(value));
			if (has_none && value == u32(none))
				return	value;
			return		u32(value - refs.time);
		}
		CopyMemory	(&stamp, p, sizeof(stamp));
		if (has_none && stamp == none)
			return	stamp;
		if (kind == eKindTime64)		return stamp - u64(refs.time);
		if (kind == eKindTick)			return stamp - refs.tick;
		if (kind == eKindSched)			return stamp - refs.sched;
		if (kind == eKindReplayerStep)	return stamp - refs.replayer_step;
		return		stamp - refs.step;
	}

	static bool IsStamp(EKind kind)
	{
		return kind == eKindTime || kind == eKindTime64 || kind == eKindTick || kind == eKindStep || kind == eKindSched || kind == eKindReplayerStep;
	}

	void HashBytes(const void* p, u32 size)
	{
		const u8* bytes = (const u8*)p;
		for (u32 i = 0; i < size; ++i)
		{
			m_hash		^= bytes[i];
			m_hash		*= 16777619u;
		}
	}

	void Name(string128& out, LPCSTR name) const
	{
		sprintf_s		(out, sizeof(out), "%s.%s", m_chunk, name);
	}

	// The word (a whole item of a list separated by spaces) is in the list.
	static bool HasWord(LPCSTR list, LPCSTR word)
	{
		const size_t length	= xr_strlen(word);
		for (LPCSTR at = strstr(list, word); at; at = strstr(at + 1, word))
			if ((at == list || at[-1] == ' ') && (at[length] == 0 || at[length] == ' '))
				return true;
		return false;
	}

	// Compare and normalized compare: how many fields of this name the chunk had before this one (the
	// element number of a field that a list repeats). A name is told by its pointer (names are string
	// literals or entries that outlive the visit); the second part of one field (Vec3) has the number of
	// the first.
	u32 Occurrence(LPCSTR name)
	{
		if (m_same_field && name == m_last_name && m_chunk_index == m_last_chunk)
			return		m_last_occurrence;
		const u32 mask	= c_seen_size - 1;
		if (m_seen.empty())
			m_seen.resize	(c_seen_size);
		u32 h			= (u32(size_t(name)) * 2654435761u ^ m_chunk_index * 40503u) & mask;
		u32 found		= 0;
		for (u32 probe = 0; probe < c_seen_size; ++probe, h = (h + 1) & mask)
		{
			SSeen& s	= m_seen[h];
			if (!s.name)
			{
				s.name	= name;
				s.chunk	= m_chunk_index;
				s.count	= 1;
				break;
			}
			if (s.name == name && s.chunk == m_chunk_index)
			{
				found	= s.count++;
				break;
			}
		}
		m_last_name			= name;
		m_last_chunk		= m_chunk_index;
		m_last_occurrence	= found;
		return				found;
	}

	// The index of the listed field (name as a field names it in its chunk), -1 when it is not listed.
	int ListedIndex(LPCSTR name) const
	{
		if (!m_listed_count)
			return -1;
		string128		full;
		Name			(full, name);
		for (u32 i = 0; i < m_listed_count; ++i)
			if (!xr_strcmp(m_listed_names[i], full))
				return (int)i;
		return -1;
	}

	void AppendListed(LPCSTR item)
	{
		if (xr_strlen(m_listed) + xr_strlen(item) + 2 < sizeof(m_listed))
		{
			if (m_listed[0])
				strcat_s	(m_listed, sizeof(m_listed), " ");
			strcat_s	(m_listed, sizeof(m_listed), item);
		}
	}

	// By how much b differs from a: a stamp as normalized, a value of four (signed 32 bits) or eight bytes.
	s64 StampDelta(EKind kind, const u8* pa, const u8* pb, bool has_none, u64 none) const
	{
		const u64 sa	= NormalizedStamp(kind, pa, m_ref_a, has_none, none);
		const u64 sb	= NormalizedStamp(kind, pb, m_ref_b, has_none, none);
		return			kind == eKindTime ? s64(s32(u32(sb) - u32(sa))) : s64(sb - sa);
	}
	static s64 RawDelta(const u8* pa, const u8* pb, u32 size)
	{
		if (size == 4)
		{
			u32 va, vb;
			CopyMemory	(&va, pa, 4);
			CopyMemory	(&vb, pb, 4);
			return		s64(s32(vb - va));
		}
		u64 va, vb;
		CopyMemory		(&va, pa, 8);
		CopyMemory		(&vb, pb, 8);
		return			s64(vb - va);
	}

	// Normalized compare: a field of a group of listed fields (SetListed) differs by delta. The group's
	// first field sets its offset; one that differs by another amount counts as a difference.
	void GroupDelta(u32 group, LPCSTR name, s64 delta)
	{
		string128		full;
		Name			(full, name);
		for (u32 i = 0; i < m_group_count; ++i)
			if (m_groups[i].group == group)
			{
				if (m_groups[i].delta != delta)
				{
					string128	pair;
					_snprintf_s	(pair, sizeof(pair), _TRUNCATE, "%s(%+I64d)!=%s(%+I64d)", full, delta, m_groups[i].first, m_groups[i].delta);
					CountDifference	(pair);
				}
				return;
			}
		if (m_group_count < c_groups)
		{
			SGroup& g	= m_groups[m_group_count++];
			g.group		= group;
			g.delta		= delta;
			strcpy_s	(g.first, sizeof(g.first), full);
		}
	}

	// Normalized compare: one more differing field (name), logged as located (the name with its values);
	// the first is the Difference, the names of all go into AllDifferences while they fit (a field that
	// differs again, as in a list, once). A listed field goes into ListedDifferences instead, with by how
	// much b differs from a (has_delta: a value of 4 or 8 bytes, or a stamp), and is not counted.
	void Differ(LPCSTR name, LPCSTR located, bool has_delta = false, s64 delta = 0)
	{
		string128		full;
		Name			(full, located);
		if (ListedIndex(name) >= 0)
		{
			string256	item;
			if (has_delta)
				sprintf_s	(item, sizeof(item), "%s (%+I64d)", full, delta);
			else
				strcpy_s	(item, sizeof(item), full);
			AppendListed	(item);
			return;
		}
		CountDifference	(full);
	}

	// Normalized compare: a counted difference, full its name with its values.
	void CountDifference(LPCSTR full)
	{
		if (!m_differences++)
			strcpy_s	(m_diff, sizeof(m_diff), full);
		if (HasWord(m_all, full))
			return;
		if (xr_strlen(m_all) + xr_strlen(full) + 2 < sizeof(m_all))
		{
			if (m_all[0])
				strcat_s	(m_all, sizeof(m_all), " ");
			strcat_s	(m_all, sizeof(m_all), full);
		}
	}

	void Field(LPCSTR field_name, void* value, u32 size, EKind kind, bool has_none = false, u64 none = 0)
	{
		if (m_done || m_broken)
			return;
		// In compare and normalized compare a field that a list repeats is named with its element number,
		// "name[k]" for every repetition after the first.
		LPCSTR name		= field_name;
		string128		element;
		if (m_mode == eModeCompare || m_mode == eModeNormCompare)
			if (const u32 k = Occurrence(field_name))
			{
				sprintf_s	(element, sizeof(element), "%s[%u]", field_name, k);
				name	= element;
			}
		switch (m_mode)
		{
		case eModeCapture:
		{
			const u8* p	= (const u8*)value;
			m_out->insert(m_out->end(), p, p + size);
			break;
		}
		case eModeCheck:
		{
			if (m_pos_a + size > m_a_size) { Fail(name); return; }
			if (kind == eKindCount)
				CopyMemory	(value, m_a + m_pos_a, size);
			m_pos_a		+= size;
			break;
		}
		case eModeRestore:
		{
			if (m_pos_a + size > m_a_size) { Fail(name); return; }
			if (kind == eKindCount)
				CopyMemory	(value, m_a + m_pos_a, size);
			else
			{
				CopyMemory	(value, m_a + m_pos_a, size);
				if (m_fault[0] && !m_fault_done)
				{
					string128	full;
					Name		(full, name);
					if (!xr_strcmp(full, m_fault))
					{
						// The test switch: the lowest bit of the field is flipped after writing it. An amount
						// with a decimal point is added to the first float of the field; any other amount to
						// the field as an integer of its size (8 or 4 bytes, else its first byte).
						if (!m_fault_add[0])
							*(u8*)value ^= 1;
						else if (strchr(m_fault_add, '.') && size >= 4)
							*(float*)value += (float)atof(m_fault_add);
						else if (size >= 8)
							*(s64*)value += _atoi64(m_fault_add);
						else if (size >= 4)
							*(s32*)value += atoi(m_fault_add);
						else
							*(u8*)value += (u8)atoi(m_fault_add);
						m_fault_done = true;
					}
				}
			}
			m_pos_a		+= size;
			break;
		}
		case eModeCompare:
		{
			if (m_pos_a + size > m_a_size || m_pos_b + size > m_b_size) { m_broken = true; Name(m_diff, name); return; }
			const u8* pa	= m_a + m_pos_a;
			const u8* pb	= m_b + m_pos_b;
			if (kind == eKindCount)
				CopyMemory	(value, pa, size);
			if (!m_cosmetic && memcmp(pa, pb, size))
			{
				m_done		= true;
				Name		(m_diff, name);
			}
			m_pos_a		+= size;
			m_pos_b		+= size;
			break;
		}
		case eModeHash:
		{
			if (m_pos_a + size > m_a_size) { Fail(name); return; }
			const u8* pa	= m_a + m_pos_a;
			m_pos_a		+= size;
			if (kind == eKindCount)
				CopyMemory	(value, pa, size);
			if (IsRef(kind))
			{
				ReadRef		(kind, pa, m_ref_a);
				return;
			}
			if (kind == eKindPointer || m_cosmetic)
				return;
			if (IsStamp(kind))
			{
				const u64 stamp	= NormalizedStamp(kind, pa, m_ref_a, has_none, none);
				HashBytes	(&stamp, sizeof(stamp));
			}
			else
				HashBytes	(pa, size);
			break;
		}
		case eModeNormCompare:
		{
			if (m_pos_a + size > m_a_size || m_pos_b + size > m_b_size)
			{
				// A blob ends early: the stream stops; a difference found before stays the first one.
				m_broken	= true;
				if (!m_differences)
					Name	(m_diff, name);
				return;
			}
			const u8* pa	= m_a + m_pos_a;
			const u8* pb	= m_b + m_pos_b;
			m_pos_a		+= size;
			m_pos_b		+= size;
			if (kind == eKindCount)
			{
				CopyMemory	(value, pa, size);
				if (memcmp(pa, pb, size))
				{
					// The two streams part here: nothing after it can be compared.
					Differ	(name, name);
					m_done	= true;
				}
				return;
			}
			if (IsRef(kind))
			{
				ReadRef		(kind, pa, m_ref_a);
				ReadRef		(kind, pb, m_ref_b);
				return;
			}
			if (kind == eKindPointer || m_cosmetic)
				return;
			// A listed field of a group: its delta, also when it is equal (by 0), against the group's offset.
			const int listed	= m_listed_groups ? ListedIndex(name) : -1;
			if (listed >= 0 && m_listed_groups[listed] && (IsStamp(kind) || size == 4 || size == 8))
				GroupDelta	(m_listed_groups[listed], name, IsStamp(kind) ? StampDelta(kind, pa, pb, has_none, none) : RawDelta(pa, pb, size));
			if (IsStamp(kind))
			{
				// A stamp is named with both normalized values, signed ("chunk.field=<a>/<b>").
				const u64 sa	= NormalizedStamp(kind, pa, m_ref_a, has_none, none);
				const u64 sb	= NormalizedStamp(kind, pb, m_ref_b, has_none, none);
				if (sa != sb)
				{
					string128	located;
					if (kind == eKindTime)
						sprintf_s	(located, sizeof(located), "%s=%d/%d", name, s32(u32(sa)), s32(u32(sb)));
					else
						sprintf_s	(located, sizeof(located), "%s=%I64d/%I64d", name, s64(sa), s64(sb));
					Differ	(name, located, true, StampDelta(kind, pa, pb, has_none, none));
				}
			}
			else if (memcmp(pa, pb, size) && (size == 4 || size == 8))
			{
				// A value of four or eight bytes is named with both values as hex words ("chunk.field=<a>/<b>").
				string128	located;
				if (size == 4)
				{
					u32 va, vb;
					CopyMemory	(&va, pa, 4);
					CopyMemory	(&vb, pb, 4);
					sprintf_s	(located, sizeof(located), "%s=%08X/%08X", name, va, vb);
				}
				else
				{
					u64 va, vb;
					CopyMemory	(&va, pa, 8);
					CopyMemory	(&vb, pb, 8);
					sprintf_s	(located, sizeof(located), "%s=%016I64X/%016I64X", name, va, vb);
				}
				Differ	(name, located, true, RawDelta(pa, pb, size));
			}
			else if (memcmp(pa, pb, size))
			{
				// Of a longer field the first differing byte is named too, with the bytes from there on of
				// both blobs ("chunk.field@offset=<a>/<b>", at most eight each).
				u32 at		= 0;
				while (at < size && pa[at] == pb[at])
					++at;
				if (size > 8)
				{
					string128	located;
					string32	hex_a, hex_b;
					hex_a[0]	= 0;
					hex_b[0]	= 0;
					for (u32 k = at; k < size && k < at + 8; ++k)
					{
						sprintf_s	(hex_a + 2 * (k - at), sizeof(hex_a) - 2 * (k - at), "%02X", pa[k]);
						sprintf_s	(hex_b + 2 * (k - at), sizeof(hex_b) - 2 * (k - at), "%02X", pb[k]);
					}
					sprintf_s	(located, sizeof(located), "%s@%u=%s/%s", name, m_base + at, hex_a, hex_b);
					Differ	(name, located);
				}
				else
					Differ	(name, name);
			}
			break;
		}
		case eModeDescribe:
		{
			if (m_pos_a + size > m_a_size) { Fail(name); return; }
			if (kind == eKindCount)
				CopyMemory	(value, m_a + m_pos_a, size);
			static const char* const kinds[] = { "pod", "pointer", "time", "tick", "step", "ref_time", "ref_tick", "ref_step", "count", "time64",
				"sched_step", "ref_sched_step", "replayer_step", "ref_replayer_step" };
			if (m_find[0])
			{
				string128	full;
				Name		(full, name);
				if (!m_found && !_stricmp(full, m_find))	// in any case: the developer console lowers its arguments
				{
					m_found			= true;
					m_found_offset	= m_pos_a;
					m_found_size	= size;
				}
			}
			else
				Msg		("[tas_editor] state field %s.%s %s size=%u offset=%u", m_chunk, name, kinds[kind], size, m_pos_a);
			m_pos_a		+= size;
			break;
		}
		}
	}

	EStateMode			m_mode;
	xr_vector<u8>*		m_out;
	const u8*			m_a;
	u32					m_a_size;
	const u8*			m_b;
	u32					m_b_size;
	u32					m_pos_a, m_pos_b;
	string64			m_chunk;
	bool				m_cosmetic;
	bool				m_done;
	bool				m_broken;
	string128			m_diff;
	u32					m_hash;
	SRefs				m_ref_a;		// hash, normalized compare: the reference clocks of blob a
	SRefs				m_ref_b;		// normalized compare: of blob b
	string128			m_fault;
	string32			m_fault_add;	// the amount of "chunk.field+=<amount>", empty: the lowest bit is flipped
	bool				m_fault_done;
	string128			m_find;
	bool				m_found;
	u32					m_found_offset;
	u32					m_found_size;
	u32					m_differences;
	string1024			m_all;
	const char* const*	m_listed_names;	// normalized compare: SetListed
	u32					m_listed_count;
	const u32*			m_listed_groups;	// their group numbers, 0 when none (SetListed)
	string1024			m_listed;
	// GroupDelta: the offset of each group of listed fields seen so far, set by its first field.
	struct SGroup { u32 group; s64 delta; string128 first; };
	enum { c_groups = 8 };
	SGroup				m_groups[c_groups];
	u32					m_group_count;
	u32					m_base;			// Bytes with a base: where the piece begins in its field
	// Occurrence: the names the chunks had so far (compare modes only; an open hash table).
	struct SSeen { const char* name; u32 chunk; u32 count; SSeen() : name(0), chunk(0), count(0) {} };
	enum { c_seen_size = 2048 };
	xr_vector<SSeen>	m_seen;
	u32					m_chunk_index;
	const char*			m_last_name;
	u32					m_last_chunk;
	u32					m_last_occurrence;
	bool				m_same_field;
	xr_vector<u32>*		m_marks;		// capture: SetMarks
};

}
