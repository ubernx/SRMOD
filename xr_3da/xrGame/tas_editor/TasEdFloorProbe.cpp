#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdFloorProbe.h"
// The core header includes a bare "TASScriptGrammar.h": the project gives this file the include directory of xr_3da.
#include "core/TasEdLiftZone.h"
#include "../Level.h"
#include "../Actor.h"
#include "../GameMtlLib.h"

// The aids of the elevator zone experiment (design 8.2, 14.1, 14.2). They read the static collision
// mesh (GetStaticModel through a private CDB::COLLIDER, GetStaticVerts, GetStaticTris), the
// material library and the actor's position, and nothing else. Every number they print is measured
// on the mesh as the collider sees it: the corners in the mesh's order, so the normal is the engine's.

namespace
{
	const char* const	c_log_prefix	= "[tas_editor]";
	const float			c_ray_above		= 0.6f;		// the floor ray starts this far above the position
	const float			c_ray_length	= 3.f;		// and goes this far down
	const float			c_wheel			= 0.35f;	// the actor's wheel radius (design fact 6)
	const float			c_other_limit	= 2.f;		// "other" is at most this
	const float			c_min_ny		= 0.7f;		// a scanned triangle's unit normal has y above this
	const float			c_exact_inr		= 0.25f;	// the exact lines: inradius at least this
	const double		c_near_tilt		= 2e-3;		// the near lines: not exact, tilt below this
	const double		c_slope_low		= 0.02;		// the slope lines: tilt from this
	const double		c_slope_high	= 0.2;		// up to this
	const u32			c_exact_lines	= 40;
	const u32			c_near_lines	= 20;
	const u32			c_slope_lines	= 5;
	const u32			c_seam_lines	= 20;

	tased::SVec ToSVec(const Fvector& v) { tased::SVec s = { v.x, v.y, v.z }; return s; }

	tased::liftzone::STri TriOf(u32 id)
	{
		const CDB::TRI& tri		= Level().ObjectSpace.GetStaticTris()[id];
		const Fvector* verts	= Level().ObjectSpace.GetStaticVerts();
		tased::liftzone::STri t	= { ToSVec(verts[tri.verts[0]]), ToSVec(verts[tri.verts[1]]), ToSVec(verts[tri.verts[2]]) };
		return t;
	}

	SGameMtl* MaterialOf(u32 id) { return GMLib.GetMaterialByIdx((u16)Level().ObjectSpace.GetStaticTris()[id].material); }
	bool Passable(u32 id) { return !!MaterialOf(id)->Flags.is(SGameMtl::flPassable); }

	u32 FloatBits(float value)
	{
		u32 bits;
		memcpy(&bits, &value, sizeof(bits));
		return bits;
	}

	bool RefusedWithoutLevel()
	{
		if (g_pGameLevel && g_actor)
			return false;
		Msg("%s dev floor refused: no level", c_log_prefix);
		return true;
	}

	// The ids of the static triangles that touch the box (centre, half sizes), each once, in order.
	void BoxIds(const Fvector& center, const Fvector& half, xr_vector<u32>& out_ids)
	{
		CDB::COLLIDER	collider;
		collider.box_options(0);
		collider.box_query(Level().ObjectSpace.GetStaticModel(), center, half);
		out_ids.clear	();
		for (const CDB::RESULT* it = collider.r_begin(); it != collider.r_end(); ++it)
			out_ids.push_back((u32)it->id);
		std::sort		(out_ids.begin(), out_ids.end());
		out_ids.erase	(std::unique(out_ids.begin(), out_ids.end()), out_ids.end());
	}

	struct SScanTri { u32 id; float inr; double tilt; };
	bool larger_inradius(const SScanTri& a, const SScanTri& b) { return a.inr != b.inr ? a.inr > b.inr : a.id < b.id; }
	bool flatter(const SScanTri& a, const SScanTri& b) { return a.tilt != b.tilt ? a.tilt < b.tilt : a.id < b.id; }

	// An edge of an exact triangle in plan order (p before q by x, then z): two triangles share it
	// when both ends are equal as floats.
	struct SEdge { tased::SVec p, q; u32 tri; };
	bool plan_before(const tased::SVec& a, const tased::SVec& b) { return a.x != b.x ? a.x < b.x : a.z < b.z; }
	bool edge_before(const SEdge& a, const SEdge& b)
	{
		if (plan_before(a.p, b.p)) return true;
		if (plan_before(b.p, a.p)) return false;
		if (plan_before(a.q, b.q)) return true;
		if (plan_before(b.q, a.q)) return false;
		return a.tri < b.tri;
	}
	bool same_edge(const SEdge& a, const SEdge& b) { return a.p.x == b.p.x && a.p.z == b.p.z && a.q.x == b.q.x && a.q.z == b.q.z; }

	struct SSeam { u32 tri, tri2; tased::SVec p, q; float length; };
	bool longer(const SSeam& a, const SSeam& b)
	{
		if (a.length != b.length) return a.length > b.length;
		return a.tri != b.tri ? a.tri < b.tri : a.tri2 < b.tri2;
	}

	void PrintTri(LPCSTR kind, const SScanTri& s)
	{
		const tased::liftzone::STri t = TriOf(s.id);
		Msg("%s floorscan %s tri=%u inr=%.3f tilt=%.3e mtl=%s v=%.4f,%.4f,%.4f;%.4f,%.4f,%.4f;%.4f,%.4f,%.4f", c_log_prefix, kind,
			s.id, s.inr, s.tilt, *MaterialOf(s.id)->m_Name, t.a.x, t.a.y, t.a.z, t.b.x, t.b.y, t.b.z, t.c.x, t.c.y, t.c.z);
	}
}

void TasEdFloorProbeFloor(const Fvector* at)
{
	using namespace tased::liftzone;
	if (RefusedWithoutLevel())
		return;
	const Fvector		pos = at ? *at : g_actor->Position();
	Fvector				origin, down;
	origin.set			(pos.x, pos.y + c_ray_above, pos.z);
	down.set			(0.f, -1.f, 0.f);
	CDB::COLLIDER		collider;
	collider.ray_options(0);
	collider.ray_query	(Level().ObjectSpace.GetStaticModel(), origin, down, c_ray_length);
	const CDB::RESULT*	hit = 0;
	for (const CDB::RESULT* it = collider.r_begin(); it != collider.r_end(); ++it)
	{
		if (Passable((u32)it->id))
			continue;
		if (!hit || it->range < hit->range)
			hit			= it;
	}
	if (!hit)
	{
		Msg("%s floor pos=%.3f,%.3f,%.3f none", c_log_prefix, pos.x, pos.y, pos.z);
		return;
	}
	const u32			id = (u32)hit->id;
	const STri			t = TriOf(id);
	SGameMtl*			material = MaterialOf(id);

	// The wheel's centre over the position, with the position's height put on the triangle's plane.
	Fvector				center;
	center.set			(pos.x, origin.y - hit->range + c_wheel, pos.z);
	const tased::SVec	c = ToSVec(center);
	float				other = c_other_limit;
	xr_vector<u32>		ids;
	BoxIds				(center, Fvector().set(c_other_limit, c_other_limit, c_other_limit), ids);
	for (u32 i = 0; i < ids.size(); ++i)
	{
		if (ids[i] == id || Passable(ids[i]))
			continue;
		const STri		other_tri = TriOf(ids[i]);
		if (PlaneSide(c, other_tri) < 0.f)
			continue;
		const float		d = PointTriDistance(c, other_tri);
		if (d < other)
			other		= d;
	}

	Msg("%s floor pos=%.3f,%.3f,%.3f tri=%u y=%08X %08X %08X exact=%d tilt=%.3e mtl=%s flags=%x edge=%.4f other=%.4f", c_log_prefix,
		pos.x, pos.y, pos.z, id, FloatBits(t.a.y), FloatBits(t.b.y), FloatBits(t.c.y), ExactFlatUp(t) ? 1 : 0, Tilt(t),
		*material->m_Name, material->Flags.get(), PlanEdgeDistance(ToSVec(pos), t), other);
}

void TasEdFloorProbeScan(float radius)
{
	using namespace tased::liftzone;
	if (RefusedWithoutLevel())
		return;
	const Fvector		pos = g_actor->Position();
	const tased::SVec	p = ToSVec(pos);
	xr_vector<u32>		ids;
	BoxIds				(pos, Fvector().set(radius, radius, radius), ids);

	u32					tris = 0;
	xr_vector<SScanTri>	exact, near_flat, slope;
	xr_vector<SEdge>	edges;
	for (u32 i = 0; i < ids.size(); ++i)
	{
		const u32		id = ids[i];
		if (Passable(id))
			continue;
		const STri		t = TriOf(id);
		if (!Upward(t, c_min_ny) || PointTriDistance(p, t) > radius)
			continue;
		++tris;
		const SScanTri	s = { id, Inradius(t), Tilt(t) };
		if (ExactFlatUp(t))
		{
			if (s.inr >= c_exact_inr)
				exact.push_back(s);
			const tased::SVec corners[3] = { t.a, t.b, t.c };
			for (int k = 0; k < 3; ++k)
			{
				const tased::SVec& u = corners[k];
				const tased::SVec& v = corners[(k + 1) % 3];
				SEdge	e = { plan_before(v, u) ? v : u, plan_before(v, u) ? u : v, id };
				edges.push_back(e);
			}
		}
		else if (s.tilt < c_near_tilt)
			near_flat.push_back(s);
		if (s.tilt >= c_slope_low && s.tilt <= c_slope_high)
			slope.push_back(s);
	}
	std::sort			(exact.begin(), exact.end(), larger_inradius);
	std::sort			(near_flat.begin(), near_flat.end(), flatter);
	std::sort			(slope.begin(), slope.end(), larger_inradius);

	// Seams: an edge that two exact triangles of one height share.
	xr_vector<SSeam>	seams;
	std::sort			(edges.begin(), edges.end(), edge_before);
	for (u32 i = 0; i < edges.size(); ++i)
		for (u32 j = i + 1; j < edges.size() && same_edge(edges[i], edges[j]); ++j)
		{
			if (edges[i].tri == edges[j].tri || edges[i].p.y != edges[j].p.y)
				continue;
			const float	dx = edges[i].q.x - edges[i].p.x, dz = edges[i].q.z - edges[i].p.z;
			SSeam		seam = { edges[i].tri, edges[j].tri, edges[i].p, edges[i].q, _sqrt(dx * dx + dz * dz) };
			seams.push_back(seam);
		}
	std::sort			(seams.begin(), seams.end(), longer);

	Msg("%s floorscan r=%.1f tris=%u exact=%u near=%u slope=%u", c_log_prefix, radius, tris, (u32)exact.size(), (u32)near_flat.size(), (u32)slope.size());
	for (u32 i = 0; i < exact.size() && i < c_exact_lines; ++i)
		PrintTri		("exact", exact[i]);
	for (u32 i = 0; i < near_flat.size() && i < c_near_lines; ++i)
		PrintTri		("near", near_flat[i]);
	for (u32 i = 0; i < slope.size() && i < c_slope_lines; ++i)
		PrintTri		("slope", slope[i]);
	for (u32 i = 0; i < seams.size() && i < c_seam_lines; ++i)
		Msg("%s floorscan seam tri=%u tri2=%u p=%.4f,%.4f,%.4f q=%.4f,%.4f,%.4f", c_log_prefix, seams[i].tri, seams[i].tri2,
			seams[i].p.x, seams[i].p.y, seams[i].p.z, seams[i].q.x, seams[i].q.y, seams[i].q.z);
	Msg("%s floorscan end", c_log_prefix);
}
