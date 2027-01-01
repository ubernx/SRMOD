#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdLiftZoneHost.h"
#include "TasEdRender.h"
// The core header includes a bare "TASScriptGrammar.h": the project gives this file the include directory of xr_3da.
#include "core/TasEdLiftZone.h"
#include "ui/TasEdLiftZoneDraw.h"
#include "../Level.h"
#include "../Actor.h"
#include "../GameMtlLib.h"
#include "../MainMenu.h"

// The elevator zone highlight's hooks and its cache (spec 11, 12, 14.3). See TasEdLiftZoneHost.h.
//
// The cache of the current level: one pass over the static mesh puts the candidates (R1 exactly flat
// and upward, R2 not passable and not excluded) into buckets of 16 m by 16 m by the plan position of
// their centroid. Every frame with the flag on builds the zones of the buckets within 80 m in plan of the
// eye, nearest bucket first, candidate by candidate until 8000 work units (about 6 ms) are used (a
// candidate with n intruders handed to BuildZone costs 150 + n + n*n/500; checked after every candidate, at
// least one candidate per frame, so the worst frame is about the budget plus one candidate). The frame that
// creates the cache builds nothing: the build starts in the next frame. The eye is the device's camera
// position in the world pass and in the editor's first person, and the editor camera's position in its
// other views (LiftZoneEditorWorld). A
// bucket can stop in the middle and go on in a later frame; it counts as built, and is drawn, only when its
// last candidate is done. The zones of built buckets within 80 m go into a kept list, nearest
// bucket first, up to 120000 triangle and 120000 line vertices (the editor's see-through outline counts
// its line vertices twice); the list is drawn as it is and rebuilt when the eye moved 2 m in plan or a
// bucket was built. The cache is freed when the flag goes off, in ~CLevel and when the static model's
// pointer or triangle count changes.
//
// One function builds the zone of one candidate (the intruder query and BuildZone): the cache's buckets
// use it, and "zone" uses it on the spot for its drawn= field, without the cache: for the hit triangle and the
// candidates at the point that can draw there (its copies and plane twins).
//
// A level's mesh can hold a model twice (spec 8.10). The core skips a copy of the floor among the intruders. Of the
// copies of one floor that are candidates, only the one with the smallest id keeps a zone: a candidate that finds a
// copy with a smaller id among the ids of its own query builds nothing and is counted (zonestats copies=).
//
// What it reads: GetStaticVerts, GetStaticTris, GetStaticModel with a private CDB::COLLIDER, GMLib,
// pSettings (the wheel radius), the device's camera, the level's name (and for "zone" without a
// position the actor's position). Nothing else. The stats of "zonebuild" alone read a clock: QueryPerformanceCounter,
// called directly inside the build step while the flag is on (no CTimer, so no engine counter changes); the
// budget never uses it.

bool TasEdSessionExists();

namespace
{
	using namespace tased;
	using namespace tased::liftzone;

	const char* const	c_log_prefix		= "[tas_editor]";
	const char* const	c_cache_prefix		= "[tas_lift_zone]";
	const float			c_bucket			= 16.f;		// metres, the bucket's side in plan
	const float			c_radius			= 80.f;		// metres in plan around the eye
	const u32			c_work_per_frame	= 8000;	// work units: about 6 ms of build per frame on l01_escape and l12_stancia (task rf)
	const u32			c_candidate_units	= 150;		// work units of a candidate's fixed cost: the box query, its filter, BuildZone's setup (task rf)
	const size_t		c_list_tri_vertices	= 120000;
	const size_t		c_list_line_vertices	= 120000;
	const float			c_rebuild_move		= 2.f;		// metres in plan: the kept list is rebuilt
	const float			c_default_wheel		= 0.35f;	// the wheel radius without the line ph_box0_size
	const float			c_ray_above			= 0.6f;		// "zone": the ray starts this far above the position
	const float			c_ray_length		= 3.f;		// and goes this far down
	const float			c_query_margin		= 0.01f;	// metres added to the boxes of the intruder queries
	// R2: materials that never hold a zone (spec 8.9: the exclusion list is empty). NULL ends the list,
	// so that an empty list compiles.
	const char* const	c_excluded_materials[] = { NULL };

	SVec ToSVec(const Fvector& v) { SVec s = { v.x, v.y, v.z }; return s; }

	STri TriOf(u32 id)
	{
		const CDB::TRI& tri		= Level().ObjectSpace.GetStaticTris()[id];
		const Fvector* verts	= Level().ObjectSpace.GetStaticVerts();
		STri t					= { ToSVec(verts[tri.verts[0]]), ToSVec(verts[tri.verts[1]]), ToSVec(verts[tri.verts[2]]) };
		return t;
	}

	SGameMtl* MaterialOf(u32 id) { return GMLib.GetMaterialByIdx((u16)Level().ObjectSpace.GetStaticTris()[id].material); }
	bool Passable(u32 id) { return !!MaterialOf(id)->Flags.is(SGameMtl::flPassable); }

	bool Excluded(u32 id)
	{
		const SGameMtl* material = MaterialOf(id);
		for (u32 i = 0; c_excluded_materials[i]; ++i)
			if (!xr_strcmp(*material->m_Name, c_excluded_materials[i]))
				return true;
		return false;
	}

	// R1 and R2.
	bool Candidate(u32 id, const STri& t) { return ExactFlatUp(t) && !Passable(id) && !Excluded(id); }

	// The numbers of the classifier with the wheel radius of the actor's section: the smaller of x and z
	// of ph_box0_size (half sizes), 0.35 without the line.
	SZoneParams Params()
	{
		SZoneParams p		= DefaultZoneParams();
		p.wheel_radius		= c_default_wheel;
		if (pSettings->line_exist("actor", "ph_box0_size"))
		{
			const Fvector size	= pSettings->r_fvector3("actor", "ph_box0_size");
			p.wheel_radius	= _min(size.x, size.z);
		}
		return p;
	}

	// The non-passable triangles of the static mesh in the box (centre, half sizes) but skip, each once, in
	// ascending id order. lower: how many of them have an id below skip (BuildZone's lower); NULL when not wanted.
	void QueryOthers(CDB::COLLIDER& collider, const Fvector& center, const Fvector& half, u32 skip, xr_vector<u32>& ids, xr_vector<STri>& out, size_t* lower)
	{
		collider.box_options(0);
		collider.box_query	(Level().ObjectSpace.GetStaticModel(), center, half);
		ids.clear			();
		for (const CDB::RESULT* it = collider.r_begin(); it != collider.r_end(); ++it)
			ids.push_back	((u32)it->id);
		std::sort			(ids.begin(), ids.end());
		ids.erase			(std::unique(ids.begin(), ids.end()), ids.end());
		out.clear			();
		size_t below		= 0;
		for (u32 i = 0; i < ids.size(); ++i)
			if (ids[i] != skip && !Passable(ids[i]))
			{
				out.push_back(TriOf(ids[i]));
				if (ids[i] < skip)
					++below;
			}
		if (lower)
			*lower			= below;
	}

	// The possible intruders of a floor triangle (spec 7.2, step 2): its plan box grown by r, the heights
	// from h - e to h + 2r - e. lower: as QueryOthers.
	void Intruders(CDB::COLLIDER& collider, u32 id, const STri& floor, const SZoneParams& p, xr_vector<u32>& ids, xr_vector<STri>& out, size_t& lower)
	{
		const float r		= p.wheel_radius, e = Sink(p), h = floor.a.y;
		const float x0		= _min(floor.a.x, _min(floor.b.x, floor.c.x)) - r, x1 = _max(floor.a.x, _max(floor.b.x, floor.c.x)) + r;
		const float z0		= _min(floor.a.z, _min(floor.b.z, floor.c.z)) - r, z1 = _max(floor.a.z, _max(floor.b.z, floor.c.z)) + r;
		const float y0		= h - e, y1 = h + 2.f * r - e;
		Fvector center, half;
		center.set			((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f);
		half.set			((x1 - x0) * 0.5f + c_query_margin, (y1 - y0) * 0.5f + c_query_margin, (z1 - z0) * 0.5f + c_query_margin);
		QueryOthers			(collider, center, half, id, ids, out, &lower);
	}

	// True when a copy of the candidate id (triangle t; SameFace) with a smaller id is itself a candidate: that copy
	// draws the zone (spec 7.2, step 7). ids: the sorted ids of the candidate's own intruder query, which holds every
	// triangle that touches the floor's box, so every copy.
	bool LowerCopy(u32 id, const STri& t, const xr_vector<u32>& ids)
	{
		for (u32 i = 0; i < ids.size() && ids[i] < id; ++i)
		{
			const STri other	= TriOf(ids[i]);
			if (SameFace(t, other) && Candidate(ids[i], other))
				return true;
		}
		return false;
	}

	// The zone of the candidate id (triangle t): its possible intruders from the collider's box query into
	// others (ids is scratch), then BuildZone. Returns the work units of n intruders: 150 + n + n*n/500
	// (task rf: the fixed cost of 150 units makes a frame at the budget cost about 6 ms both on l01_escape and on
	// the light candidates of l12_stancia, which cost about 1.8 times the time of l01 candidates with as many
	// intruders; BuildZone's work per intruder grows with the pieces and lines the earlier ones cut, task p1fix).
	// copy (the cache and "zone" both pass it): set when a copy of t with a smaller id is a candidate. The
	// zone is then left empty, because that copy draws it (spec 7.2, step 7). The units are the same either way.
	// BuildZone gets the count of intruders with a smaller id (the query's order is ascending id), so the overlap
	// with a plane twin is drawn by the triangle with the smaller id.
	u32 build_candidate(CDB::COLLIDER& collider, u32 id, const STri& t, const SZoneParams& p, xr_vector<u32>& ids, xr_vector<STri>& others, SZoneMesh& mesh, bool* copy)
	{
		size_t lower		= 0;
		Intruders			(collider, id, t, p, ids, others, lower);
		const u64 n			= others.size();
		const u32 units		= u32(c_candidate_units + n + n * n / 500);
		if (copy)
		{
			*copy			= LowerCopy(id, t, ids);
			if (*copy)
			{
				mesh.y			= t.a.y;
				mesh.tris.clear	();
				mesh.lines.clear();
				mesh.pieces		= 0;
				mesh.overflow	= false;
				return			units;
			}
		}
		BuildZone			(t, others.empty() ? NULL : &others[0], others.size(), lower, p, mesh);
		return				units;
	}

	struct SBucket
	{
		int bx, bz;
		xr_vector<u32> ids;					// the candidates
		u32 next;							// the index of the next candidate to build
		bool built;							// every candidate is built
		xr_vector<SZoneMesh> zones;			// the zones of the built candidates that kept a piece
	};

	struct SCache
	{
		CDB::MODEL*				model;
		int						tri_count;
		shared_str				level;
		SZoneParams				params;
		xr_vector<SBucket>		buckets;
		u32						candidates, built, pieces, dropped;
		u32						copies;				// built candidates without a zone: a copy with a smaller id draws it
		CDB::COLLIDER			collider;
		xr_vector<u32>			query_ids;
		xr_vector<STri>			others;
		CWorldDrawList			kept;
		bool					kept_valid, kept_see_through;
		bool					kept_cut;			// the last emit left out zones of built buckets within 80 m
		float					kept_x, kept_z;
		// The build's cost since the cache was created ("zonebuild"): the frames that built at least one
		// candidate, their work units and QPC ticks, the worst frame's ticks, the largest work of one frame, the
		// largest units of one candidate, the slowest candidate's ticks.
		u32						build_frames, build_units, build_max_units, build_max_cand_units;
		u64						build_ticks, build_max_ticks, build_max_cand_ticks;
	};

	SCache*			s_cache			= NULL;
	CWorldDrawList	s_editor_list;					// LiftZoneEditorWorld's list: the shell's list and the zones
	u32				s_post_frame	= u32(-1);		// the device frame the post-process hook drew

	// The list handed to the renderer last (spec 14.3): who handed it, its counts, the device frame.
	struct SFrameStats { const char* path; u32 tris, lines, frame; bool valid; };
	SFrameStats		s_frame			= { "none", 0, 0, 0, false };
	float			s_eye_x			= 0.f;			// the plan position of the eye of the last collect_kept call
	float			s_eye_z			= 0.f;

	void NoteFrame(const char* path, const CWorldDrawList& list)
	{
		s_frame.path	= path;
		s_frame.tris	= u32((list.Tris(false).size() + list.Tris(true).size()) / 3);
		s_frame.lines	= u32((list.Lines(false).size() + list.Lines(true).size()) / 2);
		s_frame.frame	= Device.dwFrame;
		s_frame.valid	= true;
	}

	void release_cache()
	{
		xr_delete		(s_cache);
	}

	// The flag went off with a cache: the cache and the editor's list, with its memory, not only its vertices.
	// (Not in release_cache: ensure_cache calls that while LiftZoneEditorWorld fills the editor's list.)
	void release_off()
	{
		release_cache	();
		s_editor_list	= CWorldDrawList();
	}

	void create_cache(CDB::MODEL* model)
	{
		s_cache					= xr_new<SCache>();
		SCache& c				= *s_cache;
		c.model					= model;
		c.tri_count				= model->get_tris_count();
		c.level					= Level().name();
		c.params				= Params();
		c.candidates			= c.built = c.pieces = c.dropped = c.copies = 0;
		c.kept_valid			= false;
		c.kept_see_through		= false;
		c.kept_cut				= false;
		c.kept_x				= c.kept_z = 0.f;
		c.build_frames			= c.build_units = c.build_max_units = c.build_max_cand_units = 0;
		c.build_ticks			= c.build_max_ticks = c.build_max_cand_ticks = 0;
		xr_vector<std::pair<std::pair<int, int>, u32> > keyed;
		for (int id = 0; id < c.tri_count; ++id)
		{
			const STri t		= TriOf((u32)id);
			if (!Candidate((u32)id, t))
				continue;
			const float cx		= (t.a.x + t.b.x + t.c.x) / 3.f, cz = (t.a.z + t.b.z + t.c.z) / 3.f;
			keyed.push_back		(std::make_pair(std::make_pair(iFloor(cx / c_bucket), iFloor(cz / c_bucket)), (u32)id));
		}
		std::sort				(keyed.begin(), keyed.end());      // by bucket, then by triangle
		for (u32 i = 0; i < keyed.size(); ++i)
		{
			if (c.buckets.empty() || c.buckets.back().bx != keyed[i].first.first || c.buckets.back().bz != keyed[i].first.second)
			{
				c.buckets.push_back(SBucket());
				c.buckets.back().bx		= keyed[i].first.first;
				c.buckets.back().bz		= keyed[i].first.second;
				c.buckets.back().next	= 0;
				c.buckets.back().built	= false;
			}
			c.buckets.back().ids.push_back(keyed[i].second);
		}
		c.candidates			= (u32)keyed.size();
		Msg						("%s %s: %u exactly flat triangles of %d", c_cache_prefix, *c.level, c.candidates, c.tri_count);
	}

	// The cache of the current level; NULL without a level or with an empty static mesh. created: the cache
	// was created in this call.
	SCache* ensure_cache(bool& created)
	{
		created					= false;
		CDB::MODEL* model		= Level().ObjectSpace.GetStaticModel();
		if (s_cache && (s_cache->model != model || s_cache->tri_count != model->get_tris_count()))
			release_cache		();
		if (!s_cache && model->get_tris_count() > 0)
		{
			create_cache		(model);
			created				= true;
		}
		return s_cache;
	}

	// The stats clock of "zonebuild": QPC ticks, read directly.
	u64 StatsTicks()
	{
		LARGE_INTEGER now;
		QueryPerformanceCounter	(&now);
		return					(u64)now.QuadPart;
	}

	// The plan distance from (x, z) to the bucket's square.
	float bucket_distance(const SBucket& b, float x, float z)
	{
		const float x0 = b.bx * c_bucket, z0 = b.bz * c_bucket;
		const float dx = x < x0 ? x0 - x : (x > x0 + c_bucket ? x - x0 - c_bucket : 0.f);
		const float dz = z < z0 ? z0 - z : (z > z0 + c_bucket ? z - z0 - c_bucket : 0.f);
		return _sqrt(dx * dx + dz * dz);
	}

	// The buckets within c_radius of (x, z) in plan, nearest first; built selects built or unbuilt ones.
	void near_buckets(const SCache& c, float x, float z, bool built, xr_vector<std::pair<float, u32> >& out)
	{
		out.clear				();
		for (u32 i = 0; i < c.buckets.size(); ++i)
		{
			if (c.buckets[i].built != built)
				continue;
			const float d		= bucket_distance(c.buckets[i], x, z);
			if (d <= c_radius)
				out.push_back	(std::make_pair(d, i));
		}
		std::sort				(out.begin(), out.end());
	}

	// Builds the bucket's next candidate and keeps its result; returns its work units.
	u32 build_next(SCache& c, SBucket& b)
	{
		const u32 id			= b.ids[b.next++];
		SZoneMesh mesh;
		bool copy				= false;
		const u64 start			= StatsTicks();
		const u32 units			= build_candidate(c.collider, id, TriOf(id), c.params, c.query_ids, c.others, mesh, &copy);
		const u64 ticks			= StatsTicks() - start;
		c.build_max_cand_ticks	= _max(c.build_max_cand_ticks, ticks);
		c.build_max_cand_units	= _max(c.build_max_cand_units, units);
		if (copy)
			++c.copies;
		else if (mesh.overflow)
			++c.dropped;
		else if (mesh.tris.size() >= 3)
		{
			c.pieces			+= mesh.pieces;
			b.zones.push_back	(mesh);
		}
		return units;
	}

	// Builds candidates of the buckets near (x, z), nearest bucket first, until the frame's work is used: the
	// budget is checked after every candidate (at least one per frame), so a bucket can stop in the middle and
	// go on in the next frame. A bucket is built (and drawn) only when its last candidate is done. True when a
	// bucket was finished.
	bool build_step(SCache& c, float x, float z)
	{
		xr_vector<std::pair<float, u32> > due;
		near_buckets			(c, x, z, false, due);
		if (due.empty())
			return false;
		const u64 start			= StatsTicks();
		u32 work				= 0;
		bool finished			= false;
		for (u32 i = 0; i < due.size() && work < c_work_per_frame; ++i)
		{
			SBucket& b			= c.buckets[due[i].second];
			while (b.next < b.ids.size() && work < c_work_per_frame)
				work			+= build_next(c, b);
			if (b.next == b.ids.size())
			{
				b.built			= true;
				++c.built;
				finished		= true;
			}
		}
		const u64 ticks			= StatsTicks() - start;
		++c.build_frames;
		c.build_units			+= work;
		c.build_ticks			+= ticks;
		c.build_max_ticks		= _max(c.build_max_ticks, ticks);
		c.build_max_units		= _max(c.build_max_units, work);
		return finished;
	}

	void refresh_kept(SCache& c, float x, float z, bool see_through_outline, bool built)
	{
		const float dx			= x - c.kept_x, dz = z - c.kept_z;
		if (c.kept_valid && !built && c.kept_see_through == see_through_outline && dx * dx + dz * dz < c_rebuild_move * c_rebuild_move)
			return;
		c.kept.Clear			();
		c.kept_valid			= true;
		c.kept_see_through		= see_through_outline;
		c.kept_cut				= false;
		c.kept_x				= x;
		c.kept_z				= z;
		SLiftZoneBudget budget	= { c_list_tri_vertices, c_list_line_vertices };
		xr_vector<std::pair<float, u32> > near_built;
		near_buckets			(c, x, z, true, near_built);
		for (u32 i = 0; i < near_built.size(); ++i)
		{
			const SBucket& b	= c.buckets[near_built[i].second];
			for (u32 k = 0; k < b.zones.size(); ++k)
				if (!AppendLiftZone(c.kept, b.zones[k], see_through_outline, budget))
				{
					c.kept_cut	= true;
					return;
				}
		}
	}

	void append_list(CWorldDrawList& to, const CWorldDrawList& from)
	{
		if (to.VertexCount() == 0)
		{
			to					= from;
			return;
		}
		for (int pass = 0; pass < 2; ++pass)
		{
			const bool see_through	= pass == 1;
			const std::vector<SWorldVertex>& tris = from.Tris(see_through);
			for (size_t i = 0; i + 2 < tris.size(); i += 3)
			{
				const SVec a = { tris[i].x, tris[i].y, tris[i].z }, b = { tris[i + 1].x, tris[i + 1].y, tris[i + 1].z }, c = { tris[i + 2].x, tris[i + 2].y, tris[i + 2].z };
				to.Tri			(see_through, a, b, c, tris[i].color);
			}
			const std::vector<SWorldVertex>& lines = from.Lines(see_through);
			for (size_t i = 0; i + 1 < lines.size(); i += 2)
			{
				const SVec a = { lines[i].x, lines[i].y, lines[i].z }, b = { lines[i + 1].x, lines[i + 1].y, lines[i + 1].z };
				to.Line			(see_through, a, b, lines[i].color);
			}
		}
	}

	// Builds what is due and returns the cache's kept list around the eye's plan position x, z; NULL with the
	// flag off or without a level (or a level whose static mesh is empty).
	const CWorldDrawList* collect_kept(float x, float z, bool see_through_outline)
	{
		if (!g_tas_highlight_elevator_zone || !g_pGameLevel)
			return NULL;
		s_eye_x					= x;
		s_eye_z					= z;
		bool created;
		SCache* c				= ensure_cache(created);
		if (!c)
			return NULL;
		if (created)			// this frame read the level's triangles: the build starts in the next frame
			return				&c->kept;
		const bool built		= build_step(*c, x, z);
		refresh_kept			(*c, x, z, see_through_outline, built);
		return					&c->kept;
	}

	void draw_world()
	{
		const CWorldDrawList* kept	= collect_kept(Device.vCameraPosition.x, Device.vCameraPosition.z, false);
		if (!kept)
			return;
		RenderWorldStandalone	(*kept, false, true);
		NoteFrame				("world", *kept);
	}
}

void TasLiftZoneRenderPostProcess()
{
	if (!g_tas_highlight_elevator_zone) { if (s_cache) release_off(); return; }
	if (!g_pGameLevel || (MainMenu() && MainMenu()->IsActive()) || tased::DemoActive() || TasEdSessionExists()) return;
	draw_world				();
	s_post_frame			= Device.dwFrame;
}

void TasLiftZoneRenderLevelTail()
{
	if (!g_tas_highlight_elevator_zone) { if (s_cache) release_off(); return; }
	if (!g_pGameLevel || (MainMenu() && MainMenu()->IsActive()) || tased::DemoActive() || TasEdSessionExists()) return;
	if (s_post_frame == Device.dwFrame)
		return;
	draw_world				();
}

void TasLiftZoneLevelDestroy()
{
	if (!g_tas_highlight_elevator_zone && !s_cache) return;
	release_off				();						// the cache, and the editor's list with its memory
}

namespace tased {

bool LiftZoneCollect(CWorldDrawList& list, float x, float z, bool see_through_outline)
{
	const CWorldDrawList* kept	= collect_kept(x, z, see_through_outline);
	if (!kept)
		return false;
	append_list				(list, *kept);
	return true;
}

const CWorldDrawList* LiftZoneEditorWorld(const CWorldDrawList* world, const SVec* eye)
{
	if (!g_tas_highlight_elevator_zone) return world;
	s_editor_list.Clear		();
	if (world) s_editor_list = *world;
	const float x			= eye ? eye->x : Device.vCameraPosition.x;
	const float z			= eye ? eye->z : Device.vCameraPosition.z;
	if (LiftZoneCollect(s_editor_list, x, z, true))
		NoteFrame			("editor", s_editor_list);
	return					&s_editor_list;
}

void LiftZoneDevZone(const Fvector* at)
{
	if (!g_pGameLevel || (!at && !g_actor))
	{
		Msg("%s dev zone refused: no level", c_log_prefix);
		return;
	}
	const Fvector		pos = at ? *at : g_actor->Position();
	Fvector				origin, down;
	origin.set			(pos.x, pos.y + c_ray_above, pos.z);
	down.set			(0.f, -1.f, 0.f);
	CDB::COLLIDER		collider;
	collider.ray_options(0);
	collider.ray_query	(Level().ObjectSpace.GetStaticModel(), origin, down, c_ray_length);
	// The nearest non-passable hit on an upward triangle (engine normal y above 0): the reversed copy of a
	// two-sided floor is never the answer.
	const CDB::RESULT*	hit = 0;
	for (const CDB::RESULT* it = collider.r_begin(); it != collider.r_end(); ++it)
	{
		if (Passable((u32)it->id) || !Upward(TriOf((u32)it->id), 0.f))
			continue;
		if (!hit || it->range < hit->range)
			hit			= it;
	}
	if (!hit)
	{
		Msg("%s zone pos=%.3f,%.3f,%.3f in=0 tri=none exact=0 drawn=0", c_log_prefix, pos.x, pos.y, pos.z);
		return;
	}
	const u32			id = (u32)hit->id;   // copied: the box queries below reuse the collider's results
	const STri			t = TriOf(id);
	const bool			exact = ExactFlatUp(t);
	bool				in = false, drawn = false;
	if (exact && !Excluded(id))
	{
		// The foot on the triangle under the position; the others around the wheel's centre above it.
		const SZoneParams	p = Params();
		const float			r = p.wheel_radius, e = Sink(p);
		const SVec			foot = { pos.x, t.a.y, pos.z };
		Fvector				center, half;
		center.set			(pos.x, t.a.y + r - e, pos.z);
		half.set			(r + c_query_margin, r + c_query_margin, r + c_query_margin);
		xr_vector<u32>		ids;
		xr_vector<STri>		others;
		QueryOthers			(collider, center, half, id, ids, others, NULL);
		in					= CleanPoint(foot, t, others.empty() ? NULL : &others[0], others.size(), p);
		// drawn: what the cache draws at the point, built here (the cache is not read or written). The zones that
		// can hold it: the hit triangle's and those of the candidates of the box query that are copies of it
		// (SameFace) or exactly flat upward triangles at its float height whose plan holds the point (plane twins
		// draw the overlap by id). Each is built with the cache's copy flag, so a candidate whose lower copy draws
		// keeps none, as in the cache.
		const SPlan			plan = { pos.x, pos.z };
		xr_vector<u32>		holders;
		holders.push_back	(id);
		for (u32 i = 0; i < ids.size(); ++i)
		{
			if (ids[i] == id)
				continue;
			const STri		other = TriOf(ids[i]);
			if (!Candidate(ids[i], other))
				continue;
			bool			holds = SameFace(t, other);
			if (!holds && other.a.y == t.a.y)
			{
				TPoly		shape(3);
				shape[0].x	= other.a.x; shape[0].z = other.a.z;
				shape[1].x	= other.b.x; shape[1].z = other.b.z;
				shape[2].x	= other.c.x; shape[2].z = other.c.z;
				MakeCcw		(shape);
				holds		= PointInConvex(shape, plan, 0.f);
			}
			if (holds)
				holders.push_back(ids[i]);
		}
		SZoneMesh			mesh;
		for (u32 k = 0; k < holders.size() && !drawn; ++k)
		{
			bool			copy = false;
			build_candidate	(collider, holders[k], TriOf(holders[k]), p, ids, others, mesh, &copy);
			for (size_t i = 0; i + 2 < mesh.tris.size() && !drawn; i += 3)
			{
				const TPoly	fill(mesh.tris.begin() + i, mesh.tris.begin() + i + 3);
				if (!(PolyArea(fill) > 0))
					continue;	// a fan triangle without area (collinear corners of a piece): nothing is drawn there
				drawn		= PointInConvex(fill, plan, 0.f);
			}
		}
	}
	Msg("%s zone pos=%.3f,%.3f,%.3f in=%d tri=%u exact=%d drawn=%d", c_log_prefix, pos.x, pos.y, pos.z, in ? 1 : 0, id, exact ? 1 : 0, drawn ? 1 : 0);
}

// QPC ticks as "<ms>.<hundredths>", in integers (no x87 mode change).
static void FormatMs(u64 ticks, string32& out)
{
	LARGE_INTEGER			frequency;
	QueryPerformanceFrequency(&frequency);
	const u64 hundredths	= ticks * 100000 / (u64)frequency.QuadPart;
	sprintf_s				(out, sizeof(out), "%u.%02u", u32(hundredths / 100), u32(hundredths % 100));
}

void LiftZoneDevBuild()
{
	if (!s_cache)
	{
		Msg("%s zonebuild cache=none", c_log_prefix);
		return;
	}
	const SCache&		c = *s_cache;
	string32			ms, max_ms, max_cand_ms;
	FormatMs			(c.build_ticks, ms);
	FormatMs			(c.build_max_ticks, max_ms);
	FormatMs			(c.build_max_cand_ticks, max_cand_ms);
	Msg("%s zonebuild frames=%u units=%u ms=%s max_ms=%s max_units=%u max_cand_units=%u max_cand_ms=%s", c_log_prefix, c.build_frames, c.build_units,
		ms, max_ms, c.build_max_units, c.build_max_cand_units, max_cand_ms);
}

void LiftZoneDevStats()
{
	// The list of the last rendered frame: none when no list was handed to the renderer in the last two
	// device frames.
	const bool			recent = s_frame.valid && Device.dwFrame - s_frame.frame <= 2;
	// near: the buckets within 80 m in plan of the eye, and how many of them are built. The eye is the one the
	// zones were last built around when that list is recent (the editor camera in the editor's views other than
	// first person), else the device's camera position now.
	const float			eye_x = recent ? s_eye_x : Device.vCameraPosition.x;
	const float			eye_z = recent ? s_eye_z : Device.vCameraPosition.z;
	u32					near_built = 0, near_all = 0;
	if (s_cache)
	{
		xr_vector<std::pair<float, u32> > in_range;	// not "near": windef.h defines it
		near_buckets	(*s_cache, eye_x, eye_z, true, in_range);
		near_built		= (u32)in_range.size();
		near_buckets	(*s_cache, eye_x, eye_z, false, in_range);
		near_all		= near_built + (u32)in_range.size();
	}
	Msg("%s zonestats flag=%d cache=%s candidates=%u buckets=%u/%u pieces=%u dropped=%u path=%s frame_tris=%u frame_lines=%u near=%u/%u cut=%d copies=%u", c_log_prefix,
		g_tas_highlight_elevator_zone ? 1 : 0, s_cache ? *s_cache->level : "none", s_cache ? s_cache->candidates : 0,
		s_cache ? s_cache->built : 0, s_cache ? (u32)s_cache->buckets.size() : 0, s_cache ? s_cache->pieces : 0, s_cache ? s_cache->dropped : 0,
		recent ? s_frame.path : "none", recent ? s_frame.tris : 0, recent ? s_frame.lines : 0, near_built, near_all,
		s_cache && s_cache->kept_cut ? 1 : 0, s_cache ? s_cache->copies : 0);
}

}
