// Tracers and wallmarks of an open demo (SrmShots.h, design 2026-12-14-srm-demos, G.6). Part of SrmGameUnitPlay.cpp.

#include "SrmShots.h"
#include "SrmSession.h"
#include "../../tracer.h"
#include "../../../render.h"

namespace srmd { namespace play {

// Its shader and geometry are open to the bullet manager of the game only.
class CDemoTracer : public CTracer
{
public:
	ref_shader&		Shader		()	{ return sh_Tracer; }
	ref_geom&		Geometry	()	{ return sh_Geom; }
	bool			Coloured	() const	{ return !m_aColors.empty(); }
};

namespace shots_detail {

// The list of the marks is built anew every 10 s of the demo time, so the ageing of the renderer, which depends on the view,
// never gets further than that. An interval knows the marks from 300 s before its start on: with 290 s the list is the same
// whichever interval of these 10 s it is built from.
const u64		c_build_us		= 10000000;
const u64		c_reach_us		= 290000000;
const u32		c_more_marks	= 400;				// at most, after the newest 200 of the building
const u32		c_shaders		= 64;
const float		c_largest_mark	= 1.f;				// the renderer drops one of this radius, but only after it has cut it out
// The renderer packs every triangle near a large mark, up to 44 ms for one: a made file must not hold the player with hundreds.
const float		c_large_mark	= 0.3f;
const u32		c_large_old		= 40;				// in a building, the newest ones
const u32		c_large_marks	= 50;				// in all
const u32		c_bullets		= 512;				// in one picture

float seconds(u64 us)
{
	return float(u32(us / 1000000)) + float(u32(us % 1000000)) * 0.000001f;
}

bool is_large(const SSrmWallmark& mark)
{
	return mark.size > c_large_mark && mark.size < c_largest_mark;
}

// The triangle of the file has to be the one that was hit: another level.cform has another order.
bool near_triangle(const Fvector& P, const CDB::TRI& T, const Fvector* V)
{
	const Fvector &a = V[T.verts[0]], &b = V[T.verts[1]], &c = V[T.verts[2]];
	Fbox box;
	box.invalidate		();
	box.modify			(a);
	box.modify			(b);
	box.modify			(c);
	box.grow			(0.3f);
	if (!box.contains(P))
		return false;
	Fvector ab, ac, N;
	ab.sub				(b, a);
	ac.sub				(c, a);
	N.crossproduct		(ab, ac);
	const float size	= N.magnitude();
	if (!(size > 1e-8f))
		return false;								// it has no normal to put a mark on
	return _abs(N.dotproduct(Fvector().sub(P, a))) < 0.3f * size;
}

// The flight of CBulletManager::CalcBullet in one step: the air takes a part of the speed in every time step, the weight adds.
struct SFlight
{
	Fvector			from, velocity, fall;			// fall: the speed at which the air holds the weight
	float			step, air;

	bool			Set			(const SSrmBullet& b)
	{
		step			= clampr(float(pSettings->r_u32("bullet_manager", "time_step")), 1.f, 1000.f) * 0.001f;
		air				= clampr(pSettings->r_float("bullet_manager", "air_resistance_k"), 0.001f, 0.5f / step);
		fall.set		(0.f, -pSettings->r_float("bullet_manager", "gravity_const") / air, 0.f);
		from.set		(b.pos[0], b.pos[1], b.pos[2]);
		velocity.set	(b.dir[0], b.dir[1], b.dir[2]);
		const float way	= velocity.magnitude();
		if (!_valid(from) || !_valid(velocity) || !(way > 0.5f && way < 2.f) || !(b.speed > 0.1f && b.speed < 10000.f))
			return false;
		velocity.mul	(b.speed / way);
		return true;
	}
	float			Left		(float t) const	{ return expf(logf(1.f - air * step) * t / step); }	// part of the speed after t
	void			At			(float t, Fvector& P, Fvector& V) const
	{
		const float left	= Left(t);
		Fvector own;
		own.sub			(velocity, fall);
		V.mad			(fall, own, left);
		P.mad			(from, fall, t);
		P.mad			(own, (1.f - left) / air);
	}
	// The time after which it is that far from the start, not counting its weight.
	float			After		(float way) const
	{
		const float left	= 1.f - way * air / velocity.magnitude();
		return left > 0.0001f ? logf(left) / logf(1.f - air * step) * step : 1000000.f;
	}
};

// Place and velocity of a bullet that lives at t_us.
bool flight_at(const SSrmBullet& b, u64 t_us, Fvector& P, Fvector& V)
{
	SFlight flight;
	if (!flight.Set(b))
		return false;
	// The game moves a new bullet by one step before it is drawn.
	float t				= _max(seconds(t_us - b.t0_us), flight.step);
	if (b.t1_us == u64(-1))
	{
		flight.At		(t, P, V);
		return true;
	}
	const float all		= _max(seconds(b.t1_us - b.t0_us), flight.step);
	const Fvector end	= { b.end[0], b.end[1], b.end[2] };
	const float way		= end.distance_to(flight.from);
	const float there	= flight.After(way);
	Fvector Q, W;
	flight.At			(_min(there, all), Q, W);
	if (Q.distance_to(end) < 1.5f + 0.01f * way)
	{
		// Straight to its end. The file learns of it up to two pictures late: until then it stays there.
		flight.At		(_min(t, there), P, V);
		return true;
	}
	// It was turned away from a wall, and the file does not say where: at the place from which it comes to its end in the time
	// that is left.
	float lo = 0.f, hi = all;
	for (u32 i = 0; i < 16; ++i)
	{
		const float mid	= 0.5f * (lo + hi);
		flight.At		(mid, Q, W);
		if (Q.distance_to(end) < W.magnitude() * (1.f - flight.Left(all - mid)) / flight.air)
			lo			= mid;
		else
			hi			= mid;
	}
	if (t <= lo)
	{
		flight.At		(t, P, V);
		return true;
	}
	flight.At			(lo, Q, W);
	const float rest	= 1.f - flight.Left(all - lo);
	const float done	= rest > 0.0001f ? clampr((1.f - flight.Left(t - lo)) / rest, 0.f, 1.f) : 1.f;
	V.sub				(end, Q);
	P.mad				(Q, V, done);
	V.normalize_safe	();
	V.mul				(W.magnitude() * flight.Left(t - lo));
	return true;
}

}	// namespace shots_detail

CShots& Shots()
{
	static CShots s_shots;
	return s_shots;
}

CShots::CShots() : m_tracer(NULL), m_built(false), m_told(false), m_epoch(0), m_marks(0), m_large(0), m_marks_us(0), m_tracers(0), m_base_us(0), m_until_us(0), m_newest_us(0)
{
}

void CShots::Wipe()
{
	if (m_marks)
		::Render->clear_static_wallmarks	();
	m_marks				= 0;
	m_large				= 0;
	m_built				= false;
}

void CShots::Clear()
{
	Wipe				();
	m_shader.clear		();
	xr_delete			(m_tracer);
	m_told				= false;
	m_tracers			= 0;
}

void CShots::Sync(const SSrmInterval* iv, u64 t_us)
{
	using namespace shots_detail;
	if (!iv)
	{
		m_tracers		= 0;
		Wipe			();
		return;
	}
	const u64 base		= t_us - t_us % c_build_us;
	const bool build	= !m_built || m_epoch != iv->epoch || m_base_us != base || (m_marks && m_newest_us > t_us);
	if (!build && t_us <= m_until_us)
		return;
	u32 at[kWallmarksShown];
	const u32 count		= WallmarksAt(*iv, t_us, at, 1);
	if (!build && (!count || iv->wallmark[at[0]].t_us <= m_until_us))
	{
		m_until_us		= t_us;						// nothing new, as nearly always
		return;
	}
	const u32 behind	= count ? at[0] + 1 : 0;		// the marks up to t_us
	const u64 begin		= CPU::QPC();
	const CRandom saved	= ::Random;
	const Fvector eye	= Device.vCameraPosition;
	if (build)
	{
		Wipe			();
		m_built			= true;
		m_epoch			= iv->epoch;
		m_base_us		= m_until_us = base;
		m_newest_us		= 0;
		const u32 old	= WallmarksAt(*iv, base, at, kWallmarksShown);
		u32 large = 0, large_from = old;				// the newest large ones begin here
		while (large_from && large < c_large_old)
			large		+= is_large(iv->wallmark[at[--large_from]]);
		for (u32 i = 0; i < old; ++i)
		{
			const SSrmWallmark& mark	= iv->wallmark[at[i]];
			if (mark.t_us + c_reach_us <= base)
				continue;
			if (i < large_from && is_large(mark))
				++m_marks;							// left out, counted as every other
			else
				Mark	(mark);
		}
	}
	u32 first			= behind;
	while (first && iv->wallmark[first - 1].t_us > m_until_us)
		--first;
	for (; first < behind && m_marks < kWallmarksShown + c_more_marks; ++first)
		Mark			(iv->wallmark[first]);
	m_until_us			= t_us;
	Device.vCameraPosition	= eye;
	::Random			= saved;
	if (build)
		m_marks_us		= u32((CPU::QPC() - begin) * 1000000 / CPU::qpc_freq);
}

void CShots::Mark(const SSrmWallmark& mark)
{
	using namespace shots_detail;
	++m_marks;										// also one that is refused: the count is one of the file
	m_newest_us			= mark.t_us;
	if (is_large(mark) && ++m_large > c_large_marks)
		return;
	CObjectSpace& space	= g_pGameLevel->ObjectSpace;
	if (!(mark.size > 0.001f && mark.size < c_largest_mark) || mark.triangle >= u32(space.GetStaticModel()->get_tris_count()))
		return;
	CDB::TRI* const T	= space.GetStaticTris() + mark.triangle;
	Fvector* const V	= space.GetStaticVerts();
	const Fvector P		= { mark.point[0], mark.point[1], mark.point[2] };
	if (!_valid(P) || !near_triangle(P, *T, V))
	{
		if (!m_told)
			Msg			("! srm_demos: a wallmark of the demo does not lie on its triangle: such marks are left out (another version of the level?)");
		m_told			= true;
		return;
	}
	u32 i				= 0;
	while (i < m_shader.size() && m_shader[i].texture != mark.texture)
		++i;
	if (i == m_shader.size())
	{
		if (i >= c_shaders)
			return;
		SMarkShader s;
		u32 kind		= 0;
		LPCSTR const name	= Session().Reader().DictString(mark.texture, &kind);
		s.texture		= mark.texture;
		s.good			= kind == DK_TEXTURE && fx_detail::texture_exists(name);
		if (s.good)
			s.shader.create	("effects\\wallmark", name);
		m_shader.push_back	(s);
	}
	if (!m_shader[i].good)
		return;
	Device.vCameraPosition	= P;					// the renderer refuses a mark 100 m from the view
	SSrmDemoInfo info;
	Session().Reader().Info	(info);
	::Random.seed		(s32(ShowSeed(info.take_id, mark.t_us, mark.triangle)));	// it turns the mark by chance
	::Render->add_StaticWallmark	(m_shader[i].shader, P, mark.size, T, V);
}

void CShots::Draw(const SSrmInterval* iv, u64 t_us)
{
	using namespace shots_detail;
	m_tracers			= 0;
	if (!iv)
		return;
	// The shape is that of CBulletManager::Render.
	const float step	= float(pSettings->r_u32("bullet_manager", "time_step")) * 0.001f;
	const float shortest	= pSettings->r_float("bullet_manager", "tracer_length_min");
	const float longest	= pSettings->r_float("bullet_manager", "tracer_length_max");
	const float thick	= pSettings->r_float("bullet_manager", "tracer_width");
	const Fvector& eye	= Device.vCameraPosition;
	FVF::LIT *verts = NULL, *start = NULL;
	u32 offset			= 0;
	for (u32 i = 0; i < iv->bullets && m_tracers < c_bullets && iv->bullet[i].t0_us <= t_us; ++i)
	{
		const SSrmBullet& b	= iv->bullet[i];
		Fvector P, D;
		if (!(b.flags & 1) || !Live(b.t0_us, b.t1_us, t_us) || !flight_at(b, t_us, P, D))
			continue;
		float length	= D.magnitude() * step;
		if (!_valid(P) || !_valid(length) || length < shortest || P.square_magnitude() > 1e10f)
			continue;
		length			= _min(length, longest);
		D.normalize		();
		Fvector to;
		to.sub			(eye, P);
		const float along	= clampr(to.dotproduct(D), 0.f, length);
		const float apart	= clampr(to.distance_to(Fvector().mul(D, along)), 0.3f, 1.f);	// thinner near the eye
		if (eye.distance_to_sqr(P) < length * length)
			length		= eye.distance_to(P) - 0.3f;
		if (!verts)
		{
			if (!m_tracer)
				m_tracer	= xr_new<CDemoTracer>();
			if (!m_tracer->Coloured())
				return;
			start = verts	= (FVF::LIT*)RCache.Vertex.Lock(c_bullets * 8, m_tracer->Geometry()->vb_stride, offset);
		}
		Fvector middle;
		middle.mad		(P, D, -length * 0.5f);
		const FVF::LIT* const before	= verts;
		m_tracer->Render	(verts, P, middle, D, length, thick * apart, u8(b.colour));
		m_tracers		+= verts != before ? 1 : 0;
	}
	if (!verts)
		return;
	const u32 count		= u32(verts - start);
	RCache.Vertex.Unlock	(count, m_tracer->Geometry()->vb_stride);
	if (!count)
		return;
	RCache.set_CullMode	(CULL_NONE);
	RCache.set_xform_world	(Fidentity);
	RCache.set_Shader	(m_tracer->Shader());
	RCache.set_Geometry	(m_tracer->Geometry());
	RCache.Render		(D3DPT_TRIANGLELIST, offset, 0, count, 0, count / 2);
	RCache.set_CullMode	(CULL_CCW);
}

}}
