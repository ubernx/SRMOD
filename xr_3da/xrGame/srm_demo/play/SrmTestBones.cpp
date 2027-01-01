// srm_demos_test_bones (design J, L.2 "blend_30hz", "seek_purity",
// "playback_shot"): the bones of the game as they were drawn, kept while a take is recorded, against those of the puppets
// at the same demo times. Only with -srm_test. Part of SrmGameUnitPlay.cpp.
//
//   srm_demos_test_bones live <frames> <step> [shot]   in a game: the next <frames> pictures, each <step>-th one; shot: the
//                                                      pictures too, <shot><i>.tga
//   srm_demos_test_bones compare [shot]                in a demo of that time, in the same process
//   srm_demos_test_bones                               in a demo: the hash of all puppets as they stand

#include "SrmPuppets.h"
#include "SrmSession.h"
#include "../../Level.h"
#include "../../Actor.h"
#include "../../Inventory.h"
#include "../../HudItem.h"
#include "../../WeaponHUD.h"
#include "../../game_object_space.h"
#include "../../../xr_object.h"
#include "../../../xr_object_list.h"
#include "../../../IGame_Persistent.h"
#include "../../../environment.h"
#include "../../../srm_demo/dev/SrmTga.h"

namespace srmd { namespace play { namespace bones_detail {

const u32	c_objects	= 512, c_frames = 10;
const float	c_radius	= 30.f, c_limit = 0.01f;

struct SLive { shared_str visual; Fmatrix xform; u64 mask; u32 bones; Fmatrix bone[kMaxBones]; u32 looks; u8 look_at[kMaxSpins]; Fmatrix look[kMaxSpins]; };
// hud: the first person model, xform in the space of the camera; its bones are 0 without one.
struct SFrame { u32 global_ms; bool ticked; Fvector camera, direction; xr_vector<SLive> list; SLive hud; };

class CTestBones : public pureRender
{
public:
	CTestBones() : m_want(0), m_at(0), m_wait(0), m_tick(0), m_playing(false), m_picture(false) { m_shot[0] = 0; }

	void Live(u32 frames, u32 step, LPCSTR shot)
	{
		m_frame.clear	();
		m_want			= _min(frames, c_frames);
		m_step			= _max(step, u32(1));
		m_wait			= m_step;
		m_playing		= false;
		strcpy_s		(m_shot, shot);
		Device.seqRender.Add(this, REG_PRIORITY_LOW - 2000);
	}
	void Compare(LPCSTR shot)
	{
		m_playing		= true;
		m_picture		= false;
		m_at			= 0;
		strcpy_s		(m_shot, shot);
		Device.seqRender.Remove(this);
		Device.seqRender.Add(this, REG_PRIORITY_LOW - 2000);
		Go				();
	}
	virtual void OnRender()
	{
		if (m_playing)	After();
		else			Sample();
	}
	void Hash();

private:
	void Picture(u32 i)
	{
		if (!m_shot[0])
			return;
		// The screenshot of the engine needs a full screen: the back buffer as it stands, without what is drawn later.
		string_path file;
		string128 name;
		_snprintf_s(name, _TRUNCATE, "%s%u.tga", m_shot, i);
		FS.update_path(file, "$screenshots$", name);
		IDirect3DSurface9 *back = NULL, *copy = NULL;
		D3DSURFACE_DESC desc;
		D3DLOCKED_RECT rect;
		if (SUCCEEDED(HW.pDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) && SUCCEEDED(back->GetDesc(&desc)) &&
			SUCCEEDED(HW.pDevice->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &copy, NULL)) &&
			SUCCEEDED(HW.pDevice->GetRenderTargetData(back, copy)) && SUCCEEDED(copy->LockRect(&rect, NULL, D3DLOCK_READONLY)))
		{
			wchar_t wide[MAX_PATH];
			if (MultiByteToWideChar(CP_ACP, 0, file, -1, wide, MAX_PATH) && !WriteTga24(wide, (const u8*)rect.pBits, rect.Pitch, desc.Width, desc.Height))
				Msg("! srm_demos_test_bones: no picture '%s'", file);
			copy->UnlockRect();
		}
		_RELEASE(copy);
		_RELEASE(back);
	}
	void Sample()
	{
		if (!g_pGameLevel || !g_pGameLevel->bReady)
			return;
		// Every second picture is one in which the recorder (30 ticks per second) takes no sample of the world.
		const u32 tick	= u32(u64(Device.dwTimeGlobal) * 30 / 1000);
		const bool sampled = tick != m_tick;
		m_tick			= tick;
		if (m_wait > 1)
			--m_wait;
		else if (sampled == !(m_frame.size() & 1))
			m_wait		= 0;
		if (m_wait)
			return;
		m_wait			= m_step;
		m_frame.push_back(SFrame());
		SFrame& f		= m_frame.back();
		f.global_ms		= Device.dwTimeGlobal;
		f.ticked		= sampled;			// by the rule of the recorder (SRMDemoOnSamplePoint)
		f.camera		= Device.vCameraPosition;
		f.direction		= Device.vCameraDirection;
		for (u32 i = 0; i < g_pGameLevel->Objects.o_count() && f.list.size() < c_objects; ++i)
		{
			CObject* const O	= g_pGameLevel->Objects.o_get_by_iterator(i);
			CKinematics* const K = O && O->Visual() ? PKinematics(O->Visual()) : NULL;
			// What was drawn in this picture has the bones of this time; nothing is calculated here.
			if (!K || !SSrmSkelAccess::Drawn(K) || O->XFORM().c.distance_to(f.camera) > c_radius)
				continue;
			f.list.push_back(SLive());
			SLive& s	= f.list.back();
			s.visual	= O->cNameVisual();
			s.xform		= O->XFORM();
			s.mask		= K->LL_GetBonesVisible();
			s.bones		= _min(u32(K->LL_BoneCount()), u32(kMaxBones));
			s.looks		= 0;
			for (u32 b = 0; b < s.bones; ++b)
			{
				s.bone[b] = K->LL_GetTransform(u16(b));
				// The turns of the look as drawn, asked for as the recorder does (SrmCapWorld.cpp, Spins).
				CBoneInstance I = K->LL_GetBoneInstance(u16(b));
				if (!I.Callback || I.Callback_overwrite || I.Callback_type != bctCustom || s.looks >= kMaxSpins)
					continue;
				I.mTransform.identity();
				I.Callback(&I);
				s.look_at[s.looks] = u8(b);
				s.look[s.looks++] = I.mTransform;
			}
		}
		// The first person model, as the recorder finds it (SrmCapWorldHud.cpp).
		f.hud.bones		= 0;
		CActor* const A	= Actor();
		PIItem const item = A && Level().CurrentEntity() == A && A->HUDview() ? A->inventory().ActiveItem() : NULL;
		CHudItem* const H = item ? item->cast_hud_item() : NULL;
		CWeaponHUD* const model = H && H->GetHUDmode() ? H->GetHUD() : NULL;
		CKinematics* const K = model && !model->IsHidden() && !item->IsHidden() && model->Visual() ? PKinematics(model->Visual()) : NULL;
		if (K && SSrmSkelAccess::Drawn(K))
		{
			f.hud.xform.mul_43(Device.mView, model->Transform());
			f.hud.mask	= K->LL_GetBonesVisible();
			f.hud.bones	= _min(u32(K->LL_BoneCount()), u32(kMaxBones));
			for (u32 b = 0; b < f.hud.bones; ++b)
				f.hud.bone[b] = K->LL_GetTransform(u16(b));
		}
		Msg				("srm_demos_test_bones: live %u global=%u objects=%u hud=%u", m_frame.size() - 1, f.global_ms, f.list.size(), f.hud.bones);
		Picture			(m_frame.size() - 1);
		if (m_frame.size() >= m_want)
			Device.seqRender.Remove(this);
	}
	void Go()
	{
		if (m_at >= m_frame.size() || !Session().Showing())
		{
			Device.seqRender.Remove(this);
			Msg			("srm_demos_test_bones: compared %u frames", m_at);
			return;
		}
		// The first demo time with that engine time, in the last level of the take: the clock begins anew with a level, so the menu
		// before it can hold the same value.
		const s64 g		= s64(m_frame[m_at].global_ms) * 1000;
		u64 lo = 0, hi	= Session().Length();
		for (u32 k = 0; k < Session().Reader().SegmentCount(); ++k)
		{
			SSrmSegment s;
			Session().Reader().Segment(k, s);
			if (s.kind == srmd::SEG_LEVEL)
				lo		= s.t0_us;
		}
		while (lo < hi)
		{
			const u64 mid = (lo + hi) / 2;
			if (Session().Reader().GlobalUs(mid) < g)
				lo		= mid + 1;
			else
				hi		= mid;
		}
		Session().SetSpeed(0.f);
		Session().Seek	(lo);
		m_wait			= m_shot[0] ? 120 : 4;	// the exposure of R2 follows the light of that time
	}
	void After();

	xr_vector<SFrame>	m_frame;
	u32				m_want, m_step, m_at, m_wait, m_tick;
	bool			m_playing, m_picture;
	string64		m_shot;
};

float bone_error(const Fmatrix& a, const Fmatrix& b)
{
	// The place, and what a turn does 10 cm away.
	return _max(a.c.distance_to(b.c), 0.1f * _max(a.i.distance_to(b.i), _max(a.j.distance_to(b.j), a.k.distance_to(b.k))));
}

const SSrmPuppetTrack* track_of(const SSrmInterval& iv, u32 id)
{
	for (u32 k = 0; k < iv.puppets; ++k)
		if (iv.puppet[k].id == id)
			return &iv.puppet[k];
	return NULL;
}

float angle_of(const Fquaternion& a, const Fquaternion& b)
{
	const float d = _abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
	return rad2deg(2.f * acosf(d < 1.f ? d : 1.f));
}

// Between two ticks the turns of the look that were drawn must lie on the way from one SPINS to the next. By how many
// degrees the worst of them is off that way; 0 where the interval has no next one.
float look_detour(const SSrmInterval& iv, const SSrmPuppetTrack& track, u64 t, const SLive& s)
{
	const SSrmPuppetEvent* const a = EventAt(iv, track, SPE_SPINS, t);
	const SSrmPuppetEvent* const end = iv.event + track.event_first + track.event_count;
	const SSrmPuppetEvent* b = a;
	while (b && ++b < end && b->kind != SPE_SPINS)
		;
	if (!b || b >= end)
		return 0.f;
	float worst = 0.f;
	const SSrmSpinList& la = iv.spin_list[a->index];
	const SSrmSpinList& lb = iv.spin_list[b->index];
	for (u32 k = 0; k < s.looks; ++k)
		for (u32 i = 0; i < la.count; ++i)
			for (u32 j = 0; j < lb.count; ++j)
			{
				const SSrmSpin& x = iv.spins[la.first + i];
				const SSrmSpin& y = iv.spins[lb.first + j];
				if (x.bone != s.look_at[k] || y.bone != x.bone || y.side != x.side)
					continue;
				Fquaternion from, to, live;
				from.set(x.rot[3], x.rot[0], x.rot[1], x.rot[2]);
				to.set	(y.rot[3], y.rot[0], y.rot[1], y.rot[2]);
				live.set(s.look[k]);
				worst	= _max(worst, angle_of(from, live) + angle_of(live, to) - angle_of(from, to));
			}
	return worst;
}

// At a world tick the file holds what was drawn: the bones of its records, with the clock of the frame.
void pose_at_tick(CSrmPuppet& p, const SSrmInterval& iv, const SSrmPuppetTrack& track, u64 sampled, s64 e)
{
	static SPoseInput in;
	CPuppetScene::Input(iv, track, sampled, e, in);
	p.m_skeleton.Pose(in);
}

// The bones once more with the turns of the look that were drawn. The game turns it in steps, when the object is updated; a
// step between two ticks is recorded at the second one, and the reader goes there evenly: 30 samples per second cannot say
// more. What is left then is the fault of blends, bones and places.
void pose_with_look(CSrmPuppet& p, const SSrmInterval& iv, const SSrmPuppetTrack& track, u64 t, s64 e, const SLive& s)
{
	static SPoseInput in;
	CPuppetScene::Input(iv, track, t, e, in);
	for (u32 i = 0; i < in.spins; ++i)
		for (u32 k = 0; k < s.looks; ++k)
			if (s.look_at[k] == in.spin[i].bone)
			{
				Fquaternion q;
				q.set	(s.look[k]);
				in.spin[i].rot[0] = q.x; in.spin[i].rot[1] = q.y; in.spin[i].rot[2] = q.z; in.spin[i].rot[3] = q.w;
			}
	p.m_skeleton.Pose(in);
}

// How far the bones that are shown lie from those with the look of the SPINS before t and of the next one. The game turns the
// look in one step somewhere between the two, and no record tells when: the live pose is at most that far away.
float look_step(CSrmPuppet& p, CKinematics* K, const SSrmInterval& iv, const SSrmPuppetTrack& track, u64 t, s64 e, const SLive& s)
{
	static SPoseInput in;
	static Fmatrix shown[kMaxBones];
	const SSrmPuppetEvent* const a = EventAt(iv, track, SPE_SPINS, t);
	const SSrmPuppetEvent* const end = iv.event + track.event_first + track.event_count;
	const SSrmPuppetEvent* b = a;
	while (b && ++b < end && b->kind != SPE_SPINS)
		;
	if (!b || b >= end)
		return 0.f;
	const u32 count		= _min(_min(s.bones, u32(K->LL_BoneCount())), u32(kMaxBones));
	for (u32 k = 0; k < count; ++k)
		shown[k]		= K->LL_GetTransform(u16(k));
	float worst			= 0.f;
	for (u32 side = 0; side < 2; ++side)
	{
		CPuppetScene::Input(iv, track, t, e, in);
		const SSrmSpinList& l = iv.spin_list[side ? b->index : a->index];
		for (u32 i = 0; i < in.spins; ++i)
			for (u32 k = 0; k < l.count; ++k)
				if (iv.spins[l.first + k].bone == in.spin[i].bone && iv.spins[l.first + k].side == in.spin[i].side)
					in.spin[i] = iv.spins[l.first + k];
		p.m_skeleton.Pose(in);
		for (u32 k = 0; k < count; ++k)
			if (s.mask & K->LL_GetBonesVisible() & (u64(1) << k))
				worst	= _max(worst, bone_error(shown[k], K->LL_GetTransform(u16(k))));
	}
	return worst;
}

float worst_bone(const SLive& s, CKinematics* K)
{
	float worst			= 0.f;
	for (u32 b = 0; b < s.bones && b < K->LL_BoneCount(); ++b)
		if (s.mask & K->LL_GetBonesVisible() & (u64(1) << b))
			worst		= _max(worst, bone_error(s.bone[b], K->LL_GetTransform(u16(b))));
	return worst;
}

// The frame begins at its F record; what the recorder samples in it (camera, hands, the world at a tick) has one later
// stamp, some milliseconds behind. That stamp, or t when the frame has none. tick: the frame had a world tick; false
// when the interval does not hold it.
u64 sample_time(const SSrmInterval& iv, u64 t, bool& tick)
{
	const u64* next = std::lower_bound(iv.tick_us, iv.tick_us + iv.ticks, t);
	const u64 world = next < iv.tick_us + iv.ticks && *next < iv.t1_us ? *next : u64(-1);
	tick = tick && world != u64(-1);
	if (tick)
		return world;
	for (u32 i = 0; i < iv.hud_xs; ++i)
		if (iv.hud_x[i].t_us >= t)
			return iv.hud_x[i].t_us < world ? iv.hud_x[i].t_us : t;
	return t;
}

// Is t in the gap between two world ticks in which a key group begins (one in 4 seconds)? Only for the report: such a picture is
// judged like every other.
bool at_edge(const SSrmInterval& iv, u64 t)
{
	bool before = false, behind = false;
	for (u32 i = 0; i < iv.ticks; ++i)
	{
		const u64 w		= iv.tick_us[i];
		if (w <= iv.t0_us || w >= iv.t1_us)
			continue;
		before			|= w <= t;
		behind			|= w > t;
	}
	return !before || !behind;
}

// The time of the camera record of the frame that begins at t: the recorder takes the camera just before the picture is
// drawn, up to some milliseconds behind the F record and the world. The reader goes evenly between two records, so the
// camera of the live picture stands at the time of its record alone, unless the actor rests; then the first time is taken.
u64 camera_time(const SFrame& f, u64 t, float& off)
{
	u64 result			= t;
	off					= flt_max;
	for (u64 at = t; at <= t + 40000; at += 100)
	{
		SSrmCamSample c;
		if (!Session().Reader().Camera(at, c))
			continue;
		Fmatrix m;
		m.rotation		(c.rot);
		const float now	= c.pos.distance_to(f.camera) + m.k.distance_to(f.direction);
		if (now < off - 0.0001f)
		{
			off			= now;
			result		= at;
		}
	}
	return result;
}

void CTestBones::After()
{
	if (!Session().WorldShown() || --m_wait)
		return;
	if (m_picture)
	{
		m_picture		= false;
		Picture			(m_at++);
		Go				();
		return;
	}
	const SFrame& f		= m_frame[m_at];
	const SSrmInterval* const iv = Session().Interval();
	const u64 t			= Session().Time();
	const s64 e			= Session().GlobalUs();
	u32 matched = 0, missing = 0, ragdoll = 0, gap = 0, bones = 0, over = 0, root_over = 0, ended = 0, look = 0, look_off = 0, roots = 0, held = 0;
	float worst = 0.f, worst_root = 0.f, worst_drawn = 0.f, held_worst = 0.f, detour = 0.f;
	xr_vector<std::pair<CSrmPuppet*, float> > hung;
	u32 between = 0, guessed = 0, guessed_far = 0, look_far = 0;
	float guessed_worst = 0.f, step_worst = 0.f;
	string256 at; at[0] = 0;
	xr_vector<CSrmPuppet*> used, unsteady;		// unsteady: this one, or what it hangs on, stands off by a step of the game
	bool tick			= f.ticked;
	const u64 sampled	= iv ? sample_time(*iv, t, tick) : t;
	const bool edge		= iv && !tick && at_edge(*iv, t);
	for (u32 i = 0; iv && i < f.list.size(); ++i)
	{
		const SLive& s	= f.list[i];
		// The puppet with this model that stands nearest.
		CSrmPuppet* p	= NULL;
		float best		= 2.f;
		for (u32 k = 0; k < Puppets().List().size(); ++k)
		{
			CSrmPuppet* const q	= Puppets().List()[k];
			u32 kind		= 0;
			LPCSTR name		= Session().Reader().DictString(q->m_visual_dict, &kind);
			const float d	= q->renderable.xform.c.distance_to(s.xform.c);
			if (q->m_shown && name && !_stricmp(name, *s.visual) && d < best && std::find(used.begin(), used.end(), q) == used.end())
			{
				best		= d;
				p			= q;
			}
		}
		CKinematics* const K = p ? PKinematics(p->renderable.visual) : NULL;
		if (!K)
		{
			++missing;
			Msg			("srm_demos_test_bones:   no puppet for %s at %.2f,%.2f,%.2f", *s.visual, VPUSH(s.xform.c));
			continue;
		}
		used.push_back	(p);
		const SSrmPuppetTrack* const track = track_of(*iv, p->m_id);
		if (track->bone_count && iv->bone_sample[track->bone_first].t_us > iv->t0_us && t < iv->bone_sample[track->bone_first].t_us + 1000000)
		{
			++ragdoll;
			continue;
		}
		const SSrmBlendState* const u = iv->blend_state + track->blend_first;
		u32 n			= 0;
		while (n < track->blend_count && u[n].u_us <= e)
			++n;
		if (n && n < track->blend_count && u[n].u_us - u[n - 1].u_us > 66000)
		{
			++gap;					// his pose is not judged, so what hangs on him is not either
			unsteady.push_back(p);
			continue;
		}
		ended			+= n && n == track->blend_count;
		// His blends of this very time are in the file, or the reader finds them between two records.
		const bool recorded = !n || n == track->blend_count || e - u[n - 1].u_us < 1000 || u[n].u_us - e < 1000;
		between			+= !recorded;
		++matched;
		// The recorder takes animations and look of a puppet at a tick only when that finds the animations moved on: without such a
		// record his look lies between two records at this tick too.
		bool taken		= false;
		for (u32 k = 0; k < track->blend_count && tick && !taken; ++k)
			taken		= u[k].t_us == sampled;
		const u64 at_us	= tick ? sampled : t;
		float mine		= 0.f, drawn = 0.f;
		u32 mine_bone	= 0;
		bool aside		= false;		// the game turned the look away and back between two ticks: no record tells
		if (taken)
			pose_at_tick(*p, *iv, *track, sampled, e);
		else
		{
			if (tick)
				pose_at_tick(*p, *iv, *track, sampled, e);
			const float d = look_detour(*iv, *track, at_us, s);
			detour		= _max(detour, d);
			if (d > 1.f)
			{
				aside	= true;
				++look_off;
				Msg		("srm_demos_test_bones:   the look is %.2f degrees off its way: %s", d, *s.visual);
			}
		}
		u32 wide			= 0;
		float step		= 0.f;
		for (u32 pass = 0; pass < (taken ? 1u : 2u) && (!pass || mine > c_limit); ++pass)
		{
			if (pass)
			{
				++look;
				drawn	= mine;
				mine	= 0.f;
				step	= look_step(*p, K, *iv, *track, at_us, e, s);
				step_worst = _max(step_worst, step);
				pose_with_look(*p, *iv, *track, at_us, e, s);
			}
			for (u32 b = 0; b < s.bones && b < K->LL_BoneCount(); ++b)
			{
				if (!(s.mask & K->LL_GetBonesVisible() & (u64(1) << b)))
					continue;
				const float d = bone_error(s.bone[b], K->LL_GetTransform(u16(b)));
				bones	+= !pass;
				wide	+= d > c_limit && (taken || pass);
				if (d > mine)
				{
					mine = d;
					mine_bone = b;
				}
			}
		}
		if (wide && !recorded)
		{
			// A cycle that came and went between two records leaves no trace in the file.
			++guessed;
			guessed_worst = _max(guessed_worst, mine);
			unsteady.push_back(p);
			// With the look as it was drawn, and with that and the animations of the record before and of the next one.
			const s64 when[3] = { e, u[n - 1].u_us, u[n].u_us };
			float other[3];
			for (u32 k = 0; k < 3; ++k)
			{
				pose_with_look(*p, *iv, *track, at_us, when[k], s);
				other[k] = worst_bone(s, K);
			}
			Msg			("srm_demos_test_bones:   %.1f mm between two records of his animations, %.1f with the look as it was drawn, %.1f with the record before, %.1f with "
				"the next: id %u bone %s %s, gap %d, since %d", mine * 1000.f, other[0] * 1000.f, other[1] * 1000.f, other[2] * 1000.f, p->m_id,
				K->LL_BoneName_dbg(u16(mine_bone)), *s.visual, int(u[n].u_us - u[n - 1].u_us), int(e - u[n - 1].u_us));
			guessed_far	+= mine > _max(other[1], other[2]) + c_limit;
		}
		else
			over		+= wide;
		look_far		+= !wide && !aside && drawn > step + c_limit;
		if (!aside)
			worst_drawn	= _max(worst_drawn, _max(drawn, mine));
		if (mine > worst)
		{
			worst		= mine;
			_snprintf_s	(at, _TRUNCATE, "%s bone %u id %u", *s.visual, mine_bone, p->m_id);
		}
		if (drawn > 0.f)
			Msg			("srm_demos_test_bones:   %.1f mm, %.1f mm with the look as it was drawn: %s bone %s, class %u, bones %u, parent %u, gap %d, since %d",
				drawn * 1000.f, mine * 1000.f, *s.visual, K->LL_BoneName_dbg(u16(mine_bone)), p->m_class, track->bone_count, p->m_parent,
				n && n < track->blend_count ? int(u[n].u_us - u[n - 1].u_us) : -1, n ? int(e - u[n - 1].u_us) : -1);
		float speed		= 0.f;
		for (u32 k = 1; k < track->x_count; ++k)
		{
			const SSrmXSample* const x = iv->x + track->x_first + k;
			if (x->t_us <= t && k + 1 < track->x_count || x->t_us <= x[-1].t_us)
				continue;
			Fvector a, b;
			a.set		(x[-1].pos[0], x[-1].pos[1], x[-1].pos[2]);
			b.set		(x->pos[0], x->pos[1], x->pos[2]);
			speed		= a.distance_to(b) / (float(x->t_us - x[-1].t_us) * 0.000001f);
			break;
		}
		// What hangs on a character goes with his hands: his fault is counted once, with him. The list of the game does not
		// hold him first, so the things come in a second round.
		const bool off	= best > 0.01f + speed * 0.01f;
		if (off || drawn > c_limit)
			unsteady.push_back(p);
		if (p->m_parent)
			hung.push_back(std::make_pair(p, best));
		else
		{
			++roots;
			root_over	+= off;
			worst_root	= _max(worst_root, best);
			if (off)
				Msg		("srm_demos_test_bones:   root %.1f mm at %.2f m/s: %s", best * 1000.f, speed, *s.visual);
		}
	}
	for (u32 i = 0; i < hung.size(); ++i)
	{
		CSrmPuppet* const holder = Puppets().Find(hung[i].first->m_parent);
		if (std::find(unsteady.begin(), unsteady.end(), holder) != unsteady.end())
			continue;
		++held;
		held_worst		= _max(held_worst, hung[i].second);
		if (hung[i].second > c_limit)
			Msg			("srm_demos_test_bones:   %.1f mm: the thing %u on %u", hung[i].second * 1000.f, hung[i].first->m_id, hung[i].first->m_parent);
	}
	// The first person model: its bones, and its place at the stamp of its record.
	float hud_worst = 0.f, hud_place = 0.f;
	CKinematics* const H = Puppets().HudVisual() ? PKinematics(Puppets().HudVisual()) : NULL;
	for (u32 b = 0; H && b < f.hud.bones && b < H->LL_BoneCount(); ++b)
		if (f.hud.mask & H->LL_GetBonesVisible() & (u64(1) << b))
			hud_worst	= _max(hud_worst, bone_error(f.hud.bone[b], H->LL_GetTransform(u16(b))));
	float pos[3], rot[4];
	if (H && f.hud.bones && MoveAt(iv->hud_x, iv->hud_xs, sampled, pos, rot))
	{
		Fmatrix m;
		puppet_detail::Matrix(rot, pos, m);
		hud_place		= bone_error(f.hud.xform, m);
	}
	Msg					("srm_demos_test_bones: hud %u live=%u shown=%u same_mask=%u worst=%.2f place=%.2f look_off=%u detour=%.2f", m_at, f.hud.bones ? 1 : 0,
		H ? 1 : 0, H && H->LL_GetBonesVisible() == f.hud.mask ? 1 : 0, hud_worst * 1000.f, hud_place * 1000.f, look_off, detour);
	Msg					("srm_demos_test_bones: frame %u t=%u global=%u matched=%u between=%d missing=%u ragdoll=%u gap=%u last=%u look=%u bones=%u over=%u "
		"worst=%.2f root_over=%u root_worst=%.2f drawn_worst=%.2f roots=%u held=%u held_worst=%.2f (%s)", m_at, u32(t / 1000), u32(e / 1000), matched, tick ? 0 : 1, missing, ragdoll, gap, ended, look, bones, over,
		worst * 1000.f, root_over, worst_root * 1000.f, worst_drawn * 1000.f, roots, held, held_worst * 1000.f, at);
	Msg					("srm_demos_test_bones: rest %u between=%u guessed=%u guessed_worst=%.2f look_far=%u step_worst=%.2f guessed_far=%u edge=%u", m_at, between, guessed,
		guessed_worst * 1000.f, look_far, step_worst * 1000.f, guessed_far, edge ? 1 : 0);
	if (m_shot[0])
	{
		// The picture belongs to the camera of its frame.
		float off;
		const u64 camera = camera_time(f, t, off);
		Msg				("srm_demos_test_bones: picture %u at the camera record, %u us behind the frame (the world %u us), off by %.2f mm or mrad", m_at,
			u32(camera - t), u32(sampled - t), off * 1000.f);
		Session().Seek	(camera);
		m_wait			= 4;
		m_picture		= true;
		return;
	}
	++m_at;
	Go					();
}

void CTestBones::Hash()
{
	u64 h				= 14695981039346656037ull;
	u32 bones			= 0;
	const auto add		= [&h](const void* p, u32 n) { for (u32 i = 0; i < n; ++i) h = (h ^ ((const u8*)p)[i]) * 1099511628211ull; };
	const xr_vector<CSrmPuppet*>& list = Puppets().List();
	for (u32 i = 0; i < list.size(); ++i)
	{
		if (!list[i]->m_shown)
			continue;
		add				(&list[i]->m_id, 4);
		add				(&list[i]->renderable.xform, sizeof(Fmatrix));
		CKinematics* const K = PKinematics(list[i]->renderable.visual);
		for (u32 b = 0; K && b < K->LL_BoneCount(); ++b, ++bones)
			add			(&K->LL_GetTransform(u16(b)), sizeof(Fmatrix));
	}
	// The first person model too, with the matrices that are drawn: they tell of a hidden part that still shows.
	CKinematics* const H = Puppets().HudVisual() ? PKinematics(Puppets().HudVisual()) : NULL;
	if (H)
		add				(&Puppets().HudRelative(), sizeof(Fmatrix));
	for (u32 b = 0; H && b < H->LL_BoneCount(); ++b)
	{
		add				(&H->LL_GetTransform(u16(b)), sizeof(Fmatrix));
		add				(&H->LL_GetTransform_R(u16(b)), sizeof(Fmatrix));
	}
	Msg					("srm_demos_test_bones: hash=%08x%08x t=%u puppets=%u bones=%u", u32(h >> 32), u32(h), u32(Session().Time() / 1000),
		Puppets().Shown(), bones);
}

CTestBones& TestBones()
{
	static CTestBones s_test;
	return s_test;
}

}	// namespace bones_detail

void TestBonesCommand(LPCSTR args)
{
	using namespace bones_detail;
	string64 verb, shot;
	verb[0] = shot[0] = 0;
	u32 frames = 0, step = 0;
	if (sscanf(args, "live %u %u %40s", &frames, &step, shot) >= 2 && frames && !Session().Owns())
		TestBones().Live(frames, step, shot);
	else if (sscanf(args, "%40s %40s", verb, shot) >= 1 && !xr_strcmp(verb, "compare") && Session().Showing())
		TestBones().Compare(shot);
	else if (!verb[0] && Session().Showing())
		TestBones().Hash();
	else
		Msg("! srm_demos_test_bones: live <frames> <step> [shot] in a game; compare [shot], or nothing, in a demo");
}

}}
