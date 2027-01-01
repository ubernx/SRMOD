#include "stdafx.h"
#include "TasEdDevHost.h"
#include "../../TASEditorHost.h"
#include "../../TASReplayer.h"
#include "../../TASLockstep.h"
#include "TasEdWorld.h"
#include "TasEdPhysics.h"
#include "TasEdJobs.h"
#include "../level_changer.h"
#include "../level.h"
#include "../autosave_manager.h"
#include "TasEdContactDump.h"
#include "TasEdMeshFlags.h"
#include "TasEdSideContact.h"
#include "TasEdFloorProbe.h"
#include "TasEdLiftZoneHost.h"
#include "../Actor.h"
#include "../CustomZone.h"
#include "../script_zone.h"
#include "../space_restrictor.h"
#include "../entity_alive.h"
#include "../PhysicsShellHolder.h"
#include "../PhysicsShell.h"
#include "../clsid_game.h"
#include "../../xr_collide_form.h"
#include "../InventoryOwner.h"
#include "../Inventory.h"
#include "../inventory_item.h"
#include "../WeaponAmmo.h"
#include "../Weapon.h"

extern xr_vector<CLevelChanger*> g_lchangers;     // level_changer.cpp: the level changers of the level

// From TASReplayerEditor.h, declared here alone: that header brings the C++ standard library, whose
// <cmath> warns against the deprecation pragmas of the precompiled header.
ENGINE_API BOOL TASEdSessionActive();
// tas_editor/TasEdSession.cpp, for the same reason.
bool TasEdSessionExists();
void TasEdSessionPerturb(u32 tick, bool every);
void TasEdSessionForeignStop(u32 tick);
void TasEdSessionDevSaveAbsent(bool absent);
bool TasEdSessionLevelChange(LPCSTR changer_name);
// tas_editor/TasEdSelftest.cpp.
void TasEdSelftestPerturbState(LPCSTR field);
// tas_editor/TasEdView.cpp and TasEdFrontendUnit.cpp: the editor's changer shapes for "changer_shapes".
namespace tased { void ViewDevDumpChangers(const char* prefix); }
void TasEdWorldLayerDevDumpChangers(const char* prefix);

namespace
{
	const char* const c_log_prefix = "[tas_editor]";

	class CTasEdDevHost : public ITASEditorHost
	{
	public:
		u32		m_ticks;			// batch length, 0 off
		u32		m_batch_left;		// ticks left in the current batch
		u32		m_hold_total;		// length of the current hold
		u32		m_hold_left;		// hold frames still to come
		BOOL	m_hold_started;
		BOOL	m_hold_report;		// the hold is over and has not been reported yet
		u64		m_tick_before;
		BOOL	m_cam;
		Fvector	m_cam_offset;
		BOOL	m_was_running;		// a replayer program ran at the last plan
		u32		m_batches;			// tick batches, ticks run in them and renders from the offset camera
		u32		m_batch_ticks;		// since the last "dev run done" line
		u32		m_cam_renders;
		BOOL	m_frozen_set;		// "frozen" was given: the world mode of the next programs
		BOOL	m_frozen;			// frozen (TRUE) or live (FALSE) while a program runs
		BOOL	m_frozen_active;	// this host froze the world for the running program
		u32		m_frozen_ticks;		// frozen ticks, suppressed Lua calls, dropped events and notices of the program
		u32		m_lua_suppressed;
		u32		m_events_dropped;
		u32		m_notices;
		u32		m_ph_skipped;		// physics objects skipped in the loops of the step, summed over the program's ticks
		u32		m_lua_gate[eTasLuaGateCount];	// suppressed Lua calls per gate
		BOOL	m_contacts;			// the contact diagnostic is on

		CTasEdDevHost() : m_ticks(0), m_batch_left(0), m_hold_total(0), m_hold_left(0), m_hold_started(FALSE),
			m_hold_report(FALSE), m_tick_before(0), m_cam(FALSE), m_was_running(FALSE), m_batches(0),
			m_batch_ticks(0), m_cam_renders(0), m_frozen_set(FALSE), m_frozen(FALSE), m_frozen_active(FALSE),
			m_frozen_ticks(0), m_lua_suppressed(0), m_events_dropped(0), m_notices(0), m_ph_skipped(0), m_contacts(FALSE)
		{
			m_cam_offset.set(0.f, 0.f, 0.f);
			for (u32 g = 0; g < eTasLuaGateCount; ++g)	m_lua_gate[g] = 0;
		}

		BOOL Busy() const
		{
			return (m_ticks || m_hold_left || m_hold_report || m_cam || m_frozen_set || m_frozen_active || m_contacts || TasEdContactDumpOn()) ? TRUE : FALSE;
		}

		virtual ETASEdFramePlan PlanFrame()
		{
			// The engine runs every frame of a precache as a pass frame: a hold waits for its end.
			if (m_hold_left && 0 == Device.dwPrecacheFrame)
			{
				if (!m_hold_started)
				{
					m_hold_started	= TRUE;
					m_tick_before	= g_tas_tick;
				}
				if (0 == --m_hold_left)
					m_hold_report	= TRUE;
				return eTASEdHold;
			}
			if (m_hold_report)
			{
				m_hold_report		= FALSE;
				m_hold_started		= FALSE;
				Msg("%s dev hold done frames=%u tick_before=%I64u tick_after=%I64u", c_log_prefix, m_hold_total, m_tick_before, g_tas_tick);
				FlushLog();
				UpdateSession();
			}
			// The end of a program is reported with what the host did during it, as test evidence.
			const BOOL running		= TASReplayerIsRunning();
			// The contact dump: armed while a program runs, its ring written to the log when one ends.
			TasEdContactDumpFrame	(running);
			if (m_was_running && !running && (m_ticks || m_cam))
			{
				Msg("%s dev run done batches=%u batch_ticks=%u cam_renders=%u", c_log_prefix, m_batches, m_batch_ticks, m_cam_renders);
				FlushLog();
				m_batches = m_batch_ticks = m_cam_renders = 0;
			}
			// The world mode: frozen from the first tick planned after a program starts, until it ends.
			if (m_was_running && !running && m_frozen_set)
			{
				if (m_frozen_active)
				{
					TasEdPhysReset		();     // design 2026-11-27-tas-physics-prediction, 4.3
					TasEdWorldSetFrozen	(false);
				}
				m_frozen_active		= FALSE;
				g_tas_world_count	= FALSE;
				Msg("%s dev frozen ticks=%u lua_suppressed=%u events_dropped=%u notices=%x sched_skipped=%u objects_skipped=%u ph_skipped=%u others_updated=%u lua=%u/%u/%u/%u/%u/%u/%u",
					c_log_prefix, m_frozen_ticks, m_lua_suppressed, m_events_dropped, m_notices,
					g_tas_world_counters.sched_skipped, g_tas_world_counters.objects_skipped, m_ph_skipped, g_tas_world_counters.others_updated,
					m_lua_gate[eTasLuaBinder], m_lua_gate[eTasLuaTasks], m_lua_gate[eTasLuaConditions], m_lua_gate[eTasLuaBorders],
					m_lua_gate[eTasLuaEffectors], m_lua_gate[eTasLuaItems], m_lua_gate[eTasLuaUse]);
				FlushLog();
			}
			if (!m_was_running && running && m_frozen_set)
			{
				STasEdTickWorld		stale;
				TasEdWorldTakeTick	(stale);
				m_frozen_ticks = m_lua_suppressed = m_events_dropped = m_notices = m_ph_skipped = 0;
				for (u32 g = 0; g < eTasLuaGateCount; ++g)	m_lua_gate[g] = 0;
				g_tas_world_counters.sched_skipped = g_tas_world_counters.objects_skipped = g_tas_world_counters.others_updated = 0;
				g_tas_world_count	= TRUE;
				m_frozen_active		= m_frozen;
				if (m_frozen)
				{
					TasEdPhysFreezeBegin	(false);     // design 2026-11-27-tas-physics-prediction, 4.1, 4.5; not a prediction start (design 2026-12-11-tas-cnpp-pipe-climb, A3)
					TasEdWorldSetFrozen	(true);
				}
			}
			m_was_running			= running;
			if (m_ticks && running && 0 == Device.dwPrecacheFrame)
			{
				m_batch_left		= m_ticks;
				++m_batches;
				return eTASEdTicks;
			}
			m_batch_left			= 0;
			return eTASEdPass;
		}

		virtual BOOL AfterTick()
		{
			// A live program of "frozen 0" is counted too: its counters must stay zero.
			if (g_tas_world_count || (m_contacts && TASReplayerIsRunning()))
			{
				STasEdTickWorld		w;
				TasEdWorldTakeTick	(w);
				if (g_tas_world_count)
				{
					++m_frozen_ticks;
					m_lua_suppressed	+= w.lua_suppressed;
					m_events_dropped	+= w.events_dropped;
					m_notices			|= w.notices;
					m_ph_skipped		+= w.ph_skipped;
					for (u32 g = 0; g < eTasLuaGateCount; ++g)	m_lua_gate[g] += w.lua_gate[g];
				}
				// The contact diagnostic: every tick that touched something other than the ground.
				if (m_contacts && (w.notices || (w.contact & ~u32(eContactGround))))
				{
					Msg("%s dev contact tick=%I64u contact=%x notices=%x object=%s", c_log_prefix, g_tas_tick, w.contact, w.notices, w.object_name[0] ? w.object_name : "-");
					FlushLog();
				}
			}
			if (m_batch_left)
			{
				--m_batch_left;
				++m_batch_ticks;
			}
			return (m_batch_left > 0 && TASReplayerIsRunning()) ? TRUE : FALSE;
		}

		virtual BOOL RenderCamera(STASEdRenderCamera& out)
		{
			if (!m_cam)
				return FALSE;
			++m_cam_renders;
			out.position.add	(Device.vCameraPosition, m_cam_offset);
			out.direction		= Device.vCameraDirection;
			out.top				= Device.vCameraTop;
			out.right			= Device.vCameraRight;
			out.fov_deg			= Device.fFOV;
			out.aspect			= Device.fASPECT;
			return TRUE;
		}

		virtual void AfterRender()
		{
		}

		// The session is on while any of the three modes is.
		void UpdateSession()
		{
			if (Busy())
			{
				TASEditorSetHost		(this);
				g_tas_editor_session	= TRUE;
			}
			else
			{
				g_tas_editor_session	= FALSE;
				TASEditorSetHost		(NULL);
			}
		}
	};

	CTasEdDevHost s_dev_host;

	// The class of an object as the notices of the frozen world see it, or 0 for none of them.
	LPCSTR notice_class(CObject* object)
	{
		if (smart_cast<CCustomZone*>(object))			return "anomaly";
		if (smart_cast<CLevelChanger*>(object))			return "changer";
		if (smart_cast<CScriptZone*>(object))			return "script_zone";
		CSpaceRestrictor* restrictor					= smart_cast<CSpaceRestrictor*>(object);
		if (restrictor)
		{
			CInifile* ini								= restrictor->spawn_ini();
			return (ini && ini->section_exist("logic")) ? "script_zone" : 0;
		}
		if (object->CLS_ID == CLSID_OBJECT_BREAKABLE)	return "breakable";
		if (smart_cast<CEntityAlive*>(object))			return "character";
		CPhysicsShellHolder* holder						= smart_cast<CPhysicsShellHolder*>(object);
		if (holder && !holder->H_Parent() && holder->PPhysicsShell() && holder->PPhysicsShell()->isActive())
			return "shell";
		return 0;
	}

	struct SDevObject { float dist; CObject* object; LPCSTR kind; };
	bool dev_object_nearer(const SDevObject& a, const SDevObject& b) { return a.dist < b.dist; }

	void TasEdDevListObjects(float radius)
	{
		xr_vector<SDevObject>	found;
		const Fvector&			from = g_actor->Position();
		for (u32 i = 0; i < Level().Objects.o_count(); ++i)
		{
			CObject* object		= Level().Objects.o_get_by_iterator(i);
			if (!object || object == g_actor)
				continue;
			const float dist	= object->Position().distance_to(from);
			LPCSTR kind			= dist <= radius ? notice_class(object) : 0;
			if (!kind)
				continue;
			SDevObject			entry = { dist, object, kind };
			found.push_back		(entry);
		}
		std::sort				(found.begin(), found.end(), dev_object_nearer);
		for (u32 i = 0; i < found.size(); ++i)
		{
			const Fvector& p	= found[i].object->Position();
			Msg("%s object class=%s name=%s section=%s pos=%.3f,%.3f,%.3f dist=%.2f", c_log_prefix, found[i].kind,
				*found[i].object->cName(), *found[i].object->cNameSect(), p.x, p.y, p.z, found[i].dist);
		}
		Msg("%s objects end count=%u radius=%.1f actor=%.3f,%.3f,%.3f", c_log_prefix, (u32)found.size(), radius, from.x, from.y, from.z);
	}

	// "inventory <id>": the client inventory of one inventory owner (a corpse, a stalker, the actor: id 0 in
	// single player), one line per item with id, section and slot, the rounds of an ammo box and the magazine,
	// scope and condition of a weapon (a test aid for tas_radar_exo_loot).
	void TasEdDevListInventory(u16 id)
	{
		CObject*			object = Level().Objects.net_Find(id);
		CInventoryOwner*	owner = smart_cast<CInventoryOwner*>(object);
		if (!owner)
		{
			Msg("%s dev inventory id=%u not found", c_log_prefix, (u32)id);
			return;
		}
		const TIItemContainer&	items = owner->inventory().m_all;
		Msg("%s dev inventory id=%u name=%s count=%u", c_log_prefix, (u32)id, *object->cName(), (u32)items.size());
		for (TIItemContainer::const_iterator it = items.begin(); it != items.end(); ++it)
		{
			CInventoryItem*	item = *it;
			string256		extra;
			extra[0]		= 0;
			if (CWeaponAmmo* ammo = smart_cast<CWeaponAmmo*>(item))
				sprintf_s(extra, sizeof(extra), " rounds=%u", (u32)ammo->m_boxCurr);
			else if (CWeapon* weapon = smart_cast<CWeapon*>(item))
				sprintf_s(extra, sizeof(extra), " mag=%d scope=%d cond=%.2f", weapon->GetAmmoElapsed(), weapon->IsScopeAttached() ? 1 : 0, weapon->GetCondition());
			Msg("  id=%u section=%s slot=%d%s", (u32)item->object().ID(), *item->object().cNameSect(), (int)item->GetSlot(), extra);
		}
	}

	// "changer_shapes": per level changer object its transform, its shapes in local space, the world
	// shapes exactly as CCF_Shape::ContactSphere builds them (Q.mul_43(XFORM, T), unit cube corners of
	// +-0.5), then the editor's boxes of it (TasEdView.cpp) and the world layer's copy.
	void TasEdDevDumpChangerShapes()
	{
		if (!g_pGameLevel)
		{
			Msg("%s lcdump refused: no level", c_log_prefix);
			tased::ViewDevDumpChangers(c_log_prefix);
			TasEdWorldLayerDevDumpChangers(c_log_prefix);
			return;
		}
		u32		objects = 0;
		for (u32 i = 0; i < Level().Objects.o_count(); ++i)
		{
			CLevelChanger* changer	= smart_cast<CLevelChanger*>(Level().Objects.o_get_by_iterator(i));
			if (!changer)
				continue;
			++objects;
			const char*		name = *changer->cName();
			const Fmatrix&	X = changer->XFORM();
			Fvector			xyz;
			X.getXYZ		(xyz);
			Msg("%s lcdump obj name=%s id=%u level=%p levelname=%s destroy=%d enabled=%d in_lchangers=%d", c_log_prefix, name,
				(u32)changer->ID(), g_pGameLevel, *Level().name(), changer->getDestroy() ? 1 : 0, changer->getEnabled() ? 1 : 0,
				std::find(g_lchangers.begin(), g_lchangers.end(), changer) != g_lchangers.end() ? 1 : 0);
			Msg("%s lcdump xform name=%s i=%.3f,%.3f,%.3f j=%.3f,%.3f,%.3f k=%.3f,%.3f,%.3f c=%.3f,%.3f,%.3f xyz=%.3f,%.3f,%.3f", c_log_prefix,
				name, X.i.x, X.i.y, X.i.z, X.j.x, X.j.y, X.j.z, X.k.x, X.k.y, X.k.z, X.c.x, X.c.y, X.c.z, xyz.x, xyz.y, xyz.z);
			CCF_Shape*		shape = dynamic_cast<CCF_Shape*>(changer->CFORM());
			if (!shape)
			{
				Msg("%s lcdump shape name=%s none (form %p is not a CCF_Shape)", c_log_prefix, name, changer->CFORM());
				continue;
			}
			xr_vector<CCF_Shape::shape_def>& shapes = shape->Shapes();
			for (u32 k = 0; k < shapes.size(); ++k)
			{
				if (shapes[k].type == 0)
				{
					const Fsphere&	T = shapes[k].data.sphere;
					Fvector			P;
					X.transform_tiny(P, T.P);
					Msg("%s lcdump shape name=%s idx=%u type=sphere P=%.3f,%.3f,%.3f R=%.3f", c_log_prefix, name, k, T.P.x, T.P.y, T.P.z, T.R);
					Msg("%s lcdump game name=%s idx=%u type=sphere c=%.3f,%.3f,%.3f R=%.3f", c_log_prefix, name, k, P.x, P.y, P.z, T.R);
				}
				else if (shapes[k].type == 1)
				{
					const Fmatrix&	T = shapes[k].data.box;
					Fmatrix			Q;
					Q.mul_43		(X, T);
					Msg("%s lcdump shape name=%s idx=%u type=box i=%.3f,%.3f,%.3f j=%.3f,%.3f,%.3f k=%.3f,%.3f,%.3f c=%.3f,%.3f,%.3f", c_log_prefix,
						name, k, T.i.x, T.i.y, T.i.z, T.j.x, T.j.y, T.j.z, T.k.x, T.k.y, T.k.z, T.c.x, T.c.y, T.c.z);
					Msg("%s lcdump game name=%s idx=%u type=box c=%.3f,%.3f,%.3f hx=%.3f,%.3f,%.3f hy=%.3f,%.3f,%.3f hz=%.3f,%.3f,%.3f", c_log_prefix,
						name, k, Q.c.x, Q.c.y, Q.c.z, Q.i.x * 0.5f, Q.i.y * 0.5f, Q.i.z * 0.5f, Q.j.x * 0.5f, Q.j.y * 0.5f, Q.j.z * 0.5f,
						Q.k.x * 0.5f, Q.k.y * 0.5f, Q.k.z * 0.5f);
				}
				else
					Msg("%s lcdump shape name=%s idx=%u type=%d unknown", c_log_prefix, name, k, shapes[k].type);
			}
		}
		Msg("%s lcdump counts objects=%u lchangers=%u level=%p", c_log_prefix, objects, (u32)g_lchangers.size(), g_pGameLevel);
		for (u32 i = 0; i < g_lchangers.size(); ++i)
			Msg("%s lcdump lchanger idx=%u name=%s ptr=%p", c_log_prefix, i, *g_lchangers[i]->cName(), g_lchangers[i]);
		tased::ViewDevDumpChangers		(c_log_prefix);
		TasEdWorldLayerDevDumpChangers	(c_log_prefix);
		Msg("%s lcdump end", c_log_prefix);
	}
}

void TasEdDevHostCommand(LPCSTR args)
{
	// "perturb <tick> [every]" is for the session: its next run, live or frozen, turns the actor's camera
	// yaw by 0.001 rad once, after the sample of that tick (a test aid for the comparison); with "every"
	// every run does, by 0.001 rad times the number of the run, so that no two runs agree.
	// "changer <name>" reports a level change request as the level changer of that name would (a test aid
	// for the cut of level changes during a session).
	// "perturb_state <chunk.field>" is for the editor's self-test: its next E1 flips the lowest bit of that
	// field in the reload's start capture before it compares, and that self-test ends after E1 (a test aid:
	// a field outside the boot clocks must fail E1); "-" clears it, and so does the session's end.
	{
		string256	word, field;
		if (args && sscanf(args, "%255s %255s", word, field) == 2 && !xr_strcmp(word, "perturb_state"))
		{
			if (!TasEdSessionExists())
				Msg("%s dev perturb_state refused: no editor session", c_log_prefix);
			else
			{
				TasEdSelftestPerturbState(field);
				Msg("%s dev perturb_state %s", c_log_prefix, field);
			}
			FlushLog();
			return;
		}
	}
	// "zone_radius_offset <metres>": a test aid for the electra prediction's cut-off (design 2026-12-06-tas-electra-prediction,
	// Z2/Z4): every stand-in radius of a predicted strike moves by that much from the next freeze on (latched like
	// tas_editor_predict_zones), so a route's strike can be put into the may-strike or may-miss band. Not saved; 0 is the
	// prediction as designed.
	{
		string256	word;
		float		value = 0.f;
		if (args && sscanf(args, "%255s %f", word, &value) == 2 && !xr_strcmp(word, "zone_radius_offset"))
		{
			TasEdWorldSetZoneRadiusOffset(value);
			Msg("%s dev zone_radius_offset %.4f (from the next freeze)", c_log_prefix, TasEdWorldZoneRadiusOffset());
			FlushLog();
			return;
		}
	}
	{
		string256	word, extra;
		u32			tick = 0;
		extra[0]	= 0;
		const int	read = args ? sscanf(args, "%255s %u %255s", word, &tick, extra) : 0;
		if (read >= 2 && !xr_strcmp(word, "perturb"))
		{
			const bool every	= read == 3 && !xr_strcmp(extra, "every");
			if (!TasEdSessionExists())
				Msg("%s dev perturb refused: no editor session", c_log_prefix);
			else
			{
				TasEdSessionPerturb(tick, every);
				Msg("%s dev perturb %u%s", c_log_prefix, tick, every ? " every" : "");
			}
			FlushLog();
			return;
		}
		// "stop_program <tick>": the session's next frozen run stops the replayer's program after the sample
		// of that tick, as a console command or a key the session did not ask for would (a test aid for the
		// horizon "program stopped at tick N").
		if (read == 2 && !xr_strcmp(word, "stop_program"))
		{
			if (!TasEdSessionExists())
				Msg("%s dev stop_program refused: no editor session", c_log_prefix);
			else
			{
				TasEdSessionForeignStop(tick);
				Msg("%s dev stop_program %u", c_log_prefix, tick);
			}
			FlushLog();
			return;
		}
		// "autosave_due": the level's autosave manager owes its autosave at once (a test aid for the guard
		// that postpones it while a session is open).
		if (read == 1 && !xr_strcmp(word, "autosave_due"))
		{
			// Only for a session's guard (F2-M7): without one the engine would write the user's autosave.
			if (!g_pGameLevel || !TasEdSessionExists())
				Msg("%s dev autosave_due refused: %s", c_log_prefix, g_pGameLevel ? "no editor session" : "no level");
			else
			{
				Level().autosave_manager().tas_make_due();
				Msg("%s dev autosave_due", c_log_prefix);
			}
			FlushLog();
			return;
		}
		// "save_absent <0|1>": the session's save looks absent to the check before a reload (a test aid for the
		// refusal of a reset, a live run and a close in the level whose save was deleted).
		if (read == 2 && !xr_strcmp(word, "save_absent"))
		{
			TasEdSessionDevSaveAbsent(tick != 0);
			Msg("%s dev save_absent %u", c_log_prefix, tick ? 1 : 0);
			FlushLog();
			return;
		}
		// "precache": the precache counter, whether its light exists and whether a session owns the frame, also
		// without a session (a test aid for the end of a precache a session gave back).
		if (read == 1 && !xr_strcmp(word, "precache"))
		{
			Msg("%s dev precache=%u light=%d owns_frame=%d session=%d", c_log_prefix, Device.dwPrecacheFrame,
				TASEditorPrecacheLightAlive() ? 1 : 0, g_tas_editor_owns_frame ? 1 : 0, TasEdSessionExists() ? 1 : 0);
			FlushLog();
			return;
		}
		// "job_restless <0|1>": the rest test of a start-state job never passes (a test aid for its tick limit).
		if (read == 2 && !xr_strcmp(word, "job_restless"))
		{
			tased::JobDevRestless(tick != 0);
			Msg("%s dev job_restless %u", c_log_prefix, tick ? 1 : 0);
			FlushLog();
			return;
		}
		// "job_putback_fail <0|1>": every way back of a start-state job inside the process fails as if the file
		// were held open by another program (a test aid for the retry after the job's end).
		if (read == 2 && !xr_strcmp(word, "job_putback_fail"))
		{
			tased::JobDevPutBackFails(tick != 0);
			Msg("%s dev job_putback_fail %u", c_log_prefix, tick ? 1 : 0);
			FlushLog();
			return;
		}
		// "objects <radius>": the objects of the notice classes within that many metres of the actor, nearest
		// first, with class, name, section, position and distance (a test aid to find places for the notices):
		// moving physics shells, characters, breakable objects, anomalies, level changers and script zones.
		if (read == 2 && !xr_strcmp(word, "objects"))
		{
			if (!g_pGameLevel || !g_actor)
				Msg("%s dev objects refused: no level", c_log_prefix);
			else
				TasEdDevListObjects((float)tick);
			FlushLog();
			return;
		}
		// "inventory <id>": the items of one inventory owner, without an editor session (TasEdDevListInventory).
		if (read == 2 && !xr_strcmp(word, "inventory"))
		{
			if (!g_pGameLevel)
				Msg("%s dev inventory refused: no level", c_log_prefix);
			else if (tick > 0xffff)
				Msg("%s dev inventory refused: id %u above 65535", c_log_prefix, tick);
			else
				TasEdDevListInventory((u16)tick);
			FlushLog();
			return;
		}
		// "floor [<x> <y> <z>]": one line about the first non-passable triangle of the static mesh under that
		// position, or under the actor (spec 14.1). "floorscan <radius>" (1 to 100 m): the floor triangles around
		// the actor by class, with the data to choose spots (spec 14.2). Aids of the elevator zone experiment.
		{
			string256	floor_word;
			float		x = 0.f, y = 0.f, z = 0.f;
			char		floor_tail = 0;
			const int	floor_read = args ? sscanf(args, "%255s %f %f %f %c", floor_word, &x, &y, &z, &floor_tail) : 0;
			// "zone [<x> <y> <z>]" (spec 14.3) reads its position as "floor" does. A rest that is neither empty
			// nor three numbers is refused (one word alone reads as 1 and must not probe the actor).
			string256	rest;
			const bool	bare = floor_read == 1 && sscanf(args, "%*s %255s", rest) != 1;
			if (floor_read >= 1 && (!xr_strcmp(floor_word, "floor") || !xr_strcmp(floor_word, "zone")))
			{
				const bool	zone = !xr_strcmp(floor_word, "zone");
				if (bare || floor_read == 4)
				{
					Fvector	at;
					at.set	(x, y, z);
					if (zone)
						tased::LiftZoneDevZone(bare ? 0 : &at);
					else
						TasEdFloorProbeFloor(bare ? 0 : &at);
				}
				else
					Msg("%s dev %s refused: usage %s [<x> <y> <z>]", c_log_prefix, floor_word, floor_word);
				FlushLog();
				return;
			}
			if (bare && !xr_strcmp(floor_word, "zonestats"))
			{
				tased::LiftZoneDevStats();
				FlushLog();
				return;
			}
			if (bare && !xr_strcmp(floor_word, "zonebuild"))
			{
				tased::LiftZoneDevBuild();
				FlushLog();
				return;
			}
			if (floor_read >= 1 && !xr_strcmp(floor_word, "floorscan"))
			{
				if (floor_read == 2 && x >= 1.f && x <= 100.f)
					TasEdFloorProbeScan(x);
				else
					Msg("%s dev floorscan refused: usage floorscan <radius 1 to 100>", c_log_prefix);
				FlushLog();
				return;
			}
		}
		string256	name;
		name[0]		= 0;
		// "changer_shapes": every level changer's real geometry beside the editor's boxes of it, to find
		// where the drawn box and the game's contact test part (the changer's transform and shapes, the
		// box CCF_Shape::ContactSphere tests, the editor's cached and freshly made shapes, the world
		// layer's copy). Works with or without a session; nothing is rebuilt.
		if (args && 1 == sscanf(args, "%255s %255s", word, name) && !xr_strcmp(word, "changer_shapes"))
		{
			TasEdDevDumpChangerShapes();
			FlushLog();
			return;
		}
		// "changer" alone prints the level changers of the level: name, centre and radius of the bounding sphere.
		if (args && 1 == sscanf(args, "%255s %255s", word, name) && !xr_strcmp(word, "changer"))
		{
			for (u32 i = 0; i < g_lchangers.size(); ++i)
			{
				Fvector	center;
				g_lchangers[i]->Center(center);
				Msg("%s changer name=%s center=%.3f,%.3f,%.3f radius=%.3f", c_log_prefix, *g_lchangers[i]->cName(),
					center.x, center.y, center.z, g_lchangers[i]->Radius());
			}
			Msg("%s changers end count=%u", c_log_prefix, (u32)g_lchangers.size());
			FlushLog();
			return;
		}
		if (args && 2 == sscanf(args, "%255s %255s", word, name) && !xr_strcmp(word, "changer"))
		{
			Msg("%s dev changer %s", c_log_prefix, name);
			if (!TasEdSessionLevelChange(name))
				Msg("%s dev changer refused: no editor session", c_log_prefix);
			FlushLog();
			return;
		}
	}
	if (TASEdSessionActive() || TasEdSessionExists())
	{
		Msg("%s dev host refused: an editor session is active", c_log_prefix);
		return;
	}
	string256	mode;
	mode[0]		= 0;
	float		a = 0.f, b = 0.f, c = 0.f;
	const int	read = args ? sscanf(args, "%255s %f %f %f", mode, &a, &b, &c) : 0;
	// The demo editor holds the game: no frame mode then; "off" still ends them (design 2026-12-14-srm-demos, C.3).
	if (TASEditorOtherOwner() && (read < 1 || xr_strcmp(mode, "off")))
	{
		Msg("%s dev host refused: %s holds the game", c_log_prefix, TASEditorOtherOwner());
		return;
	}

	if (read >= 1 && !xr_strcmp(mode, "off"))
	{
		s_dev_host.m_ticks			= 0;
		s_dev_host.m_hold_left		= 0;
		s_dev_host.m_hold_started	= FALSE;
		s_dev_host.m_hold_report	= FALSE;
		s_dev_host.m_cam			= FALSE;
		s_dev_host.m_frozen_set		= FALSE;
		if (s_dev_host.m_frozen_active)
		{
			TasEdPhysReset			();     // design 2026-11-27-tas-physics-prediction, 4.3
			TasEdWorldSetFrozen		(false);
		}
		s_dev_host.m_frozen_active	= FALSE;
		s_dev_host.m_contacts		= FALSE;
		TasEdContactDumpSet			(FALSE, 0, 0);
		g_tas_triflags_poison		= FALSE;
		g_tas_sidecontact_poison_from	= -1;
		g_tas_sidecontact_poison_to		= -1;
		g_tas_world_count			= FALSE;
		Msg("%s dev off", c_log_prefix);
	}
	// The counts are bounded before they become u32 (F2-M7): a million ticks per frame or frames held.
	else if (read == 2 && !xr_strcmp(mode, "ticks") && a >= 0.f && a <= 1000000.f)
	{
		s_dev_host.m_ticks			= u32(a);
		Msg("%s dev ticks %u", c_log_prefix, s_dev_host.m_ticks);
	}
	else if (read == 2 && !xr_strcmp(mode, "hold") && a >= 1.f && a <= 1000000.f)
	{
		s_dev_host.m_hold_total		= u32(a);
		s_dev_host.m_hold_left		= u32(a);
		s_dev_host.m_hold_started	= FALSE;
		s_dev_host.m_hold_report	= FALSE;
		Msg("%s dev hold %u precache=%u", c_log_prefix, s_dev_host.m_hold_total, Device.dwPrecacheFrame);
	}
	else if (read == 2 && !xr_strcmp(mode, "frozen") && (a == 0.f || a == 1.f))
	{
		s_dev_host.m_frozen_set		= TRUE;
		s_dev_host.m_frozen			= (a == 1.f) ? TRUE : FALSE;
		Msg("%s dev frozen %u", c_log_prefix, s_dev_host.m_frozen ? 1 : 0);
	}
	else if (read == 2 && !xr_strcmp(mode, "contacts") && (a == 0.f || a == 1.f))
	{
		s_dev_host.m_contacts		= (a == 1.f) ? TRUE : FALSE;
		Msg("%s dev contacts %u", c_log_prefix, s_dev_host.m_contacts ? 1 : 0);
	}
	else if ((read == 2 || read == 4) && !xr_strcmp(mode, "contactdump") && (a == 0.f || a == 1.f) && (read == 2 || (b >= 0.f && c >= b)))
	{
		const u64 from				= (read == 4) ? u64(b) : 0;
		const u64 to				= (read == 4) ? u64(c) : u64(-1);
		TasEdContactDumpSet			((a == 1.f) ? TRUE : FALSE, from, to);
		Msg("%s dev contactdump %u window=%I64u..%I64u", c_log_prefix, (a == 1.f) ? 1 : 0, from, to);
	}
	else if (read == 2 && !xr_strcmp(mode, "triflags") && (a == 0.f || a == 1.f))
	{
		g_tas_triflags				= int(a);
		Msg("%s dev triflags %d", c_log_prefix, g_tas_triflags);
	}
	else if (read == 2 && !xr_strcmp(mode, "triflags_poison") && (a == 0.f || a == 1.f))
	{
		g_tas_triflags_poison		= (a == 1.f) ? TRUE : FALSE;
		Msg("%s dev triflags_poison %u", c_log_prefix, g_tas_triflags_poison ? 1 : 0);
	}
	else if (read == 2 && !xr_strcmp(mode, "sidecontact") && (a == 0.f || a == 1.f))
	{
		g_tas_sidecontact			= int(a);
		Msg("%s dev sidecontact %d", c_log_prefix, g_tas_sidecontact);
	}
	else if (read == 3 && !xr_strcmp(mode, "sidecontact_poison") && (a < 0.f || b >= a))
	{
		g_tas_sidecontact_poison_from	= (a < 0.f) ? -1 : s64(a);
		g_tas_sidecontact_poison_to		= (a < 0.f) ? -1 : s64(b);
		if (g_tas_sidecontact_poison_from < 0)
			Msg("%s dev sidecontact_poison off", c_log_prefix);
		else
			Msg("%s dev sidecontact_poison %I64d %I64d", c_log_prefix, g_tas_sidecontact_poison_from, g_tas_sidecontact_poison_to);
	}
	else if (read == 4 && !xr_strcmp(mode, "cam"))
	{
		s_dev_host.m_cam			= TRUE;
		s_dev_host.m_cam_offset.set	(a, b, c);
		Msg("%s dev cam %.3f %.3f %.3f", c_log_prefix, a, b, c);
	}
	else
	{
		Msg("%s dev usage: tas_editor_dev <off | ticks <k> | hold <frames> | cam <dx> <dy> <dz> | frozen <0|1> | contacts <0|1> | perturb <tick> [every] | perturb_state <chunk.field|-> | stop_program <tick> | changer <name> | objects <radius> | floor [<x> <y> <z>] | floorscan <radius> | zone [<x> <y> <z>] | zonestats | zonebuild | precache | autosave_due | save_absent <0|1> | job_restless <0|1> | contactdump <0|1> [<from_tick> <to_tick>] | triflags <0|1> | triflags_poison <0|1> | sidecontact <0|1> | sidecontact_poison <from_tick> <to_tick>>", c_log_prefix);
		return;
	}
	s_dev_host.UpdateSession();
}
