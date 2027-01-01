#include "stdafx.h"
#include "TasEventLog.h"
#include "Actor.h"
#include "ActorCondition.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "InventoryOwner.h"
#include "WeaponAmmo.h"
#include "Weapon.h"
#include "Level.h"
#include "HUDManager.h"
#include "UI.h"
#include "UIGameSP.h"
#include "UICursor.h"
#include "ui_base.h"
#include "UIDialogHolder.h"
#include "ui/UIDialogWnd.h"
#include "ui/UICellItem.h"
#include "ui/UIInventoryUtilities.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "Hit.h"
#include "PhysicsShellHolder.h"
#include "../TASReplayer.h"
#include "../TASLockstep.h"
#include "../TASEditorHost.h"
#include "../TASTestTools.h"
#include "tas_editor/TasEdSession.h"
#include <typeinfo>

// See TasEventLog.h. Everything here only reads game state; nothing changes what the game does.

int		g_tas_event_log		= 0;
int		g_tas_test_nohit	= 0;

int TasEventTick()
{
	if (g_tas_world_frozen)
		return tased::SessionActive() ? (int)tased::Session().RunCursor() : -1;
	return TASReplayerScriptTick();
}

static LPCSTR tas_event_world()
{
	if (g_tas_world_frozen)		return "fz";
	if (g_tas_editor_session)	return "lv";
	if (TASReplayerIsRunning())	return "tr";
	return "hp";
}

void TasEventLineAt(int st, const char* body)
{
	if (!g_tas_event_log)
		return;
	Msg("[tas_event] st=%d %s | w=%s f=%u g=%I64u", st, body, tas_event_world(), Device.dwFrame, g_tas_tick);
}

void TasEventLine(const char* body)
{
	TasEventLineAt(TasEventTick(), body);
}

// ------------------------------------------------------------------------------------------------------------ names
static LPCSTR obj_name(CObject* o)
{
	return o ? *o->cName() : "-";
}

static LPCSTR owner_name(CObject* o)
{
	if (!o)
		return "-";
	return (g_actor && o == static_cast<CObject*>(g_actor)) ? "actor" : *o->cName();
}

static void window_name(CUIWindow* w, string256& out)
{
	if (!w)
	{
		strcpy_s(out, sizeof(out), "-");
		return;
	}
	CUICellItem* cell			= smart_cast<CUICellItem*>(w);
	if (cell && cell->m_pData)
	{
		PIItem item				= (PIItem)cell->m_pData;
		sprintf_s				(out, sizeof(out), "cell:%s:%u", *item->object().cNameSect(), (u32)item->object().ID());
		return;
	}
	LPCSTR special				= 0;
	if (g_pGameLevel && HUD().GetUI())
	{
		CUIGameSP* sp			= smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame());
		if (sp)
		{
			if (w == (CUIWindow*)sp->UICarBodyMenu)			special = "carbody";
			else if (w == (CUIWindow*)sp->InventoryMenu)	special = "inventory";
			else if (w == (CUIWindow*)sp->PdaMenu)			special = "pda";
			else if (w == (CUIWindow*)sp->TalkMenu)			special = "talk";
		}
	}
	if (special)
	{
		strcpy_s				(out, sizeof(out), special);
		return;
	}
	LPCSTR cls					= typeid(*w).name();
	if (!strncmp(cls, "class ", 6))
		cls						+= 6;
	const shared_str n			= w->WindowName();
	sprintf_s					(out, sizeof(out), "%s%s%s", cls, n.size() ? ":" : "", n.size() ? *n : "");
}

// The deepest shown window under the point (absolute UI coordinates); children drawn last are on top.
static CUIWindow* window_at(CUIWindow* w, float x, float y)
{
	CUIWindow::WINDOW_LIST& l	= w->GetChildWndList();
	for (CUIWindow::WINDOW_LIST::reverse_iterator it = l.rbegin(); it != l.rend(); ++it)
	{
		CUIWindow* c			= *it;
		if (!c->IsShown())
			continue;
		Frect r;				c->GetAbsoluteRect(r);
		if (x >= r.x1 && x < r.x2 && y >= r.y1 && y < r.y2)
			return				window_at(c, x, y);
	}
	return w;
}

static void cursor_now(float& x, float& y, bool& vis)
{
	x = y = 0.f;
	vis							= false;
	CUICursor* c				= GetUICursor();
	if (!c)
		return;
	Fvector2 p					= c->GetPos();
	x							= p.x;
	y							= p.y;
	vis							= c->IsVisible();
}

// ------------------------------------------------------------------------------------------------------------ inventory
static int item_rounds(PIItem item)
{
	if (CWeaponAmmo* a = smart_cast<CWeaponAmmo*>(item))
		return a->m_boxCurr;
	if (CWeapon* w = smart_cast<CWeapon*>(item))
		return w->GetAmmoElapsed();
	return 0;
}

static u32 fnv_str(u32 h, LPCSTR s)
{
	for (; *s; ++s)
	{
		h ^= (u8)*s;
		h *= 16777619u;
	}
	return h;
}

static u32 items_hash(const TIItemContainer& items)
{
	u32 h = 2166136261u;
	for (TIItemContainer::const_iterator it = items.begin(); it != items.end(); ++it)
	{
		string128 one;
		sprintf_s(one, sizeof(one), "%s:%d;", *(*it)->object().cNameSect(), item_rounds(*it));
		h = fnv_str(h, one);
	}
	return h;
}

static void bag_sorted(const CInventory& inv, TIItemContainer& out)
{
	out = inv.m_ruck;
	std::sort(out.begin(), out.end(), InventoryUtilities::GreaterRoomInRuck);
}

unsigned TasEventInventoryHash(const CInventory& inv)
{
	return items_hash(inv.m_all);
}

unsigned TasEventBagHash(const CInventory& inv)
{
	TIItemContainer bag;
	bag_sorted(inv, bag);
	return items_hash(bag);
}

void TasEventCondAt(int st)
{
	if (!g_tas_event_log || !g_actor)
		return;
	CActor* a					= g_actor;
	const CInventory& inv		= a->inventory();
	string512 b;
	sprintf_s(b, sizeof(b), "cond health=%.7f power=%.7f weight=%.4f items=%u belt=%u invhash=%08X bag=%08X",
		a->GetfHealth(), a->conditions().GetPower(), inv.TotalWeight(), (u32)inv.m_all.size(), (u32)inv.m_belt.size(),
		TasEventInventoryHash(inv), TasEventBagHash(inv));
	TasEventLineAt(st, b);
}

void TasEventCond()
{
	const int st = TasEventTick();
	if (st >= 0)
		TasEventCondAt(st);
}

// The engine's per-tick hook (device.cpp, right after the trace sample): the true run and the editor's live run. Frozen
// ticks call TasEventCondAt from the editor's code.
static void tas_event_tick()
{
	if (!g_tas_event_log || g_tas_world_frozen || !g_actor || !TASLockstepAdvancedThisFrame())
		return;
	const int st = TASReplayerScriptTick();
	if (st >= 0)
		TasEventCondAt(st);
}

void TasEventSetLog(int on)
{
	g_tas_event_log				= on ? 1 : 0;
	g_tas_event_tick_cb			= on ? &tas_event_tick : NULL;
}

// ------------------------------------------------------------------------------------------------------------ sites
void TasEventUse(CObject* usable, CObject* person, CObject* invbox, CObject* ray, bool lshift)
{
	string512 b;
	sprintf_s(b, sizeof(b), "use usable=%s person=%s invbox=%s ray=%s lshift=%d", obj_name(usable), obj_name(person), obj_name(invbox),
		obj_name(ray), lshift ? 1 : 0);
	TasEventLine(b);
}

void TasEventDialog(CDialogHolder* holder, CUIDialogWnd* dlg, bool open)
{
	string256 n;				window_name(dlg, n);
	float x, y;					bool vis;
	cursor_now					(x, y, vis);
	const bool level			= g_pGameLevel && HUD().GetUI() && holder == static_cast<CDialogHolder*>(HUD().GetUI());
	string512 b;
	sprintf_s(b, sizeof(b), "%s %s holder=%s cur=%.1f,%.1f vis=%d", open ? "open" : "close", n, level ? "level" : "other", x, y, vis ? 1 : 0);
	TasEventLine(b);
}

void TasEventPress(CUIDialogWnd* dlg, int dik, bool press, float x, float y, bool took)
{
	string256 n;				window_name(dlg, n);
	string256 at;				window_name(window_at(dlg, x, y), at);
	const int btn				= dik == MOUSE_1 ? 1 : dik == MOUSE_2 ? 2 : 3;
	string1024 b;
	sprintf_s(b, sizeof(b), "%s btn=%d cur=%.1f,%.1f win=%s at=%s took=%d", press ? "press" : "release", btn, x, y, n, at, took ? 1 : 0);
	TasEventLine(b);
}

void TasEventDbClick(CUIWindow* w, unsigned last, unsigned now, bool db)
{
	if (!db && !smart_cast<CUICellItem*>(w))
		return;
	string256 n;				window_name(w, n);
	string512 b;
	sprintf_s(b, sizeof(b), "dbclick %s gap=%u clock=%u result=%s", n, now - last, now, db ? "db" : "no");
	TasEventLine(b);
}

void TasEventTransfer(u16 from_id, u16 to_id, u16 what_id)
{
	CObject* o					= Level().Objects.net_Find(what_id);
	string512 b;
	sprintf_s(b, sizeof(b), "transfer %s id=%u from=%s to=%s", o ? *o->cNameSect() : "-", (u32)what_id,
		owner_name(Level().Objects.net_Find(from_id)), owner_name(Level().Objects.net_Find(to_id)));
	TasEventLine(b);
}

void TasEventOwnership(const char* what, CObject* owner, CObject* item, const char* result)
{
	string512 b;
	sprintf_s(b, sizeof(b), "%s %s id=%u by=%s result=%s", what, item ? *item->cNameSect() : "-", item ? (u32)item->ID() : 0xffffu,
		owner_name(owner), result);
	TasEventLine(b);
}

static LPCSTR place_name(int p)
{
	switch (p)
	{
	case eItemPlaceSlot:	return "slot";
	case eItemPlaceBelt:	return "belt";
	case eItemPlaceRuck:	return "ruck";
	default:				return "none";
	}
}

void TasEventItemPlace(CInventoryOwner* owner, CInventoryItem* item, int from, int to)
{
	if (!g_actor || !owner || !item || smart_cast<CActor*>(owner) != g_actor)
		return;
	string256 b;
	sprintf_s(b, sizeof(b), "place %s id=%u %s->%s slot=%u", *item->object().cNameSect(), (u32)item->object().ID(), place_name(from),
		place_name(to), item->GetSlot());
	TasEventLine(b);
}

static void actor_physics_pos(Fvector& p)
{
	p.set(0.f, 0.f, 0.f);
	if (!g_actor)
		return;
	CCharacterPhysicsSupport* s	= g_actor->character_physics_support();
	if (s && s->movement())
		s->movement()->GetCharacterPosition(p);
	else
		p.set(g_actor->Position());
}

void TasEventDropBegin(Fvector& actor_pos)
{
	actor_physics_pos(actor_pos);
}

void TasEventDropEnd(CObject* owner, CObject* item, const Fvector& before)
{
	Fvector after;				actor_physics_pos(after);
	const Fvector ip			= item ? item->Position() : Fvector().set(0.f, 0.f, 0.f);
	string512 b;
	sprintf_s(b, sizeof(b), "drop %s id=%u by=%s item=%.6f,%.6f,%.6f actor_disp=%.6f,%.6f,%.6f", item ? *item->cNameSect() : "-",
		item ? (u32)item->ID() : 0xffffu, owner_name(owner), ip.x, ip.y, ip.z, after.x - before.x, after.y - before.y, after.z - before.z);
	TasEventLine(b);
}

void TasEventBag(const CInventory& inv)
{
	TIItemContainer bag;
	bag_sorted(inv, bag);
	static string2048 order;
	order[0]					= 0;
	for (TIItemContainer::const_iterator it = bag.begin(); it != bag.end(); ++it)
	{
		string128 one;
		sprintf_s(one, sizeof(one), "%s%s:%d", order[0] ? "," : "", *(*it)->object().cNameSect(), item_rounds(*it));
		if (xr_strlen(order) + xr_strlen(one) + 1 >= sizeof(order))
			break;
		strcat_s(order, sizeof(order), one);
	}
	static string4096 b;
	sprintf_s(b, sizeof(b), "bag fp=%08X n=%u order=%s", items_hash(bag), (u32)bag.size(), order[0] ? order : "-");
	TasEventLine(b);
}

static float section_float(const char* section, const char* line)
{
	return section && section[0] && pSettings->section_exist(section) && pSettings->line_exist(section, line) ? pSettings->r_float(section, line) : 0.f;
}

void TasEventNadeTake(u16 item_id, const char* section, const Fvector& pos)
{
	Fvector actor				= g_actor ? g_actor->Position() : Fvector().set(0.f, 0.f, 0.f);
	float yaw = 0.f, pitch = 0.f, bank = 0.f;
	if (g_actor)
		g_actor->XFORM().getHPB(yaw, pitch, bank);
	Fvector vel;				vel.set(0.f, 0.f, 0.f);
	CCharacterPhysicsSupport* s	= g_actor ? g_actor->character_physics_support() : 0;
	if (s && s->movement())
		s->movement()->GetCharacterVelocity(vel);
	const Fvector& cam			= Device.vCameraPosition;
	const int frags				= section && section[0] && pSettings->section_exist(section) && pSettings->line_exist(section, "frags") ? pSettings->r_s32(section, "frags") : 0;
	string512 b;
	sprintf_s(b, sizeof(b), "nade take item=%u sect=%s pos=%.4f %.4f %.4f actor=%.4f %.4f %.4f yaw=%.5f vel=%.4f %.4f %.4f cam=%.4f %.4f %.4f frags=%d frags_r=%.2f blast=%.3f blast_r=%.2f impulse=%.1f",
		(u32)item_id, section ? section : "-", pos.x, pos.y, pos.z, actor.x, actor.y, actor.z, yaw, vel.x, vel.y, vel.z, cam.x, cam.y, cam.z, frags,
		section_float(section, "frags_r"), section_float(section, "blast"), section_float(section, "blast_r"), section_float(section, "blast_impulse"));
	TasEventLine(b);
}

void TasEventNadeSched(unsigned due, unsigned next, float d, bool hand)
{
	string128 b;
	sprintf_s(b, sizeof(b), "nade sched due=%u next=%u d=%.4f hand=%d", due, next, d, hand ? 1 : 0);
	TasEventLine(b);
}

void TasEventNadeFuse(int throw_st, unsigned destroy, unsigned now)
{
	string128 b;
	sprintf_s(b, sizeof(b), "nade fuse throw=%d destroy=%u now=%u", throw_st, destroy, now);
	TasEventLine(b);
}

void TasEventNadeGone()
{
	TasEventLine("nade gone");
}

void TasEventNadeItem(u16 item_id, unsigned due, unsigned next, float d, bool act, bool proc, bool hud, int xf, int moved,
	const Fvector* before, const Fvector* after, const Fvector* rec, const char* tail)
{
	string32 xs;
	if (xf < 0)
		strcpy_s(xs, sizeof(xs), "-");
	else
		sprintf_s(xs, sizeof(xs), "%d", xf);
	// A place the frozen model does not know prints '-' (the live line always has both places).
	string128 rs, bs, as;
	const Fvector* v[3] = { rec, before, after };
	char* out[3] = { rs, bs, as };
	for (int i = 0; i < 3; ++i)
	{
		if (v[i])
			sprintf_s(out[i], sizeof(rs), "%.4f %.4f %.4f", v[i]->x, v[i]->y, v[i]->z);
		else
			strcpy_s(out[i], sizeof(rs), "-");
	}
	string512 b;
	sprintf_s(b, sizeof(b), "nade item id=%u due=%u next=%u d=%.4f act=%d proc=%d hud=%d xf=%s moved=%d pos=%s -> %s rec=%s%s",
		(u32)item_id, due, next, d, act ? 1 : 0, proc ? 1 : 0, hud ? 1 : 0, xs, moved, bs, as, rs,
		tail ? tail : "");
	TasEventLine(b);
}

void TasEventNadeExplode(const Fvector& before, const Fvector& after, float size, unsigned n, const char* list)
{
	string1024 b;
	sprintf_s(b, sizeof(b), "nade explode pos=%.4f %.4f %.4f -> %.4f %.4f %.4f size=%.4f n=%u list=%s", before.x, before.y, before.z, after.x, after.y,
		after.z, size, n, list && list[0] ? list : "-");
	TasEventLine(b);
}

void TasEventNadeBlast(const char* obj, unsigned slot, unsigned n, float effect)
{
	string256 b;
	sprintf_s(b, sizeof(b), "nade blast obj=%s slot=%u n=%u effect=%.4f", obj ? obj : "-", slot, n, effect);
	TasEventLine(b);
}

void TasEventNadeBlastActor(unsigned slot, unsigned n, float effect, const Fvector& box_min, const Fvector& box_max, const Fvector& centre,
	const Fvector& local, bool inside, bool crouch, const char* item, float power, float impulse, const Fvector& dir, const Fvector& pos,
	float vanilla, bool stable, int replay, unsigned in_hash)
{
	// Design 2026-12-09-tas-grenade-stable, S14: the fields between dir= and pos= (parsers anchor on pos= at the end).
	u32 e_bits = 0;
	CopyMemory(&e_bits, &effect, sizeof(e_bits));
	string1024 b;
	sprintf_s(b, sizeof(b), "nade blast obj=actor slot=%u n=%u effect=%.4f box=%.4f %.4f %.4f %.4f %.4f %.4f centre=%.4f %.4f %.4f local=%.4f %.4f %.4f "
		"inside=%d crouch=%d item=%s power=%.4f impulse=%.4f dir=%.4f %.4f %.4f vanilla=%.4f stable=%d replay=%d e=%08X dirc=%04X in=%08X "
		"pos=%.4f %.4f %.4f", slot, n, effect, box_min.x, box_min.y, box_min.z,
		box_max.x, box_max.y, box_max.z, centre.x, centre.y, centre.z, local.x, local.y, local.z, inside ? 1 : 0, crouch ? 1 : 0,
		item && item[0] ? item : "-", power, impulse, dir.x, dir.y, dir.z, vanilla, stable ? 1 : 0, replay, e_bits, (u32)pvCompress(dir), in_hash,
		pos.x, pos.y, pos.z);
	TasEventLine(b);
}

void TasEventNadeHit(float power, float impulse, bool ground, float health_a, float health_b, float stamina_a, float stamina_b, unsigned short hdir)
{
	string256 b;
	sprintf_s(b, sizeof(b), "nade hit power=%.4f impulse=%.4f ground=%d health %.6f -> %.6f stamina %.6f -> %.6f hdir=%04X", power, impulse, ground ? 1 : 0,
		health_a, health_b, stamina_a, stamina_b, (u32)hdir);
	TasEventLine(b);
}

// The live explosion of the actor's own grenade (the vanilla CExplosive::Explode and ExplodeWaveProcessObject): Begin keeps
// the position before the box and the list, End writes the line with the position after it; the blast lines count the slot
// from the list size the explosion had (a few explosions remembered by their object's id).
namespace
{
	struct SNadeLive { u16 weapon; u32 n; };
	SNadeLive	s_nade_live[8];
	u32			s_nade_live_next	= 0;
	bool		s_nade_begin		= false;
	Fvector		s_nade_begin_pos;
	u32			s_nade_begin_n		= 0;
	string512	s_nade_begin_list;

	bool nade_initiator_actor(u16 initiator)
	{
		return g_actor && initiator == g_actor->ID();
	}
}

void TasEventNadeExplodeBegin(u16 initiator, const Fvector& pos, const xr_vector<CPhysicsShellHolder*>& list)
{
	s_nade_begin				= nade_initiator_actor(initiator);
	if (!s_nade_begin)
		return;
	s_nade_begin_pos			= pos;
	s_nade_begin_n				= (u32)list.size();
	s_nade_begin_list[0]		= 0;
	for (u32 i = 0; i < list.size() && i < 8; ++i)
	{
		string128 one;
		CObject* o				= list[i];
		sprintf_s(one, sizeof(one), "%s%s", i ? "," : "", owner_name(o));
		if (xr_strlen(s_nade_begin_list) + xr_strlen(one) + 1 >= sizeof(s_nade_begin_list))
			break;
		strcat_s(s_nade_begin_list, sizeof(s_nade_begin_list), one);
	}
}

void TasEventNadeExplodeEnd(u16 initiator, u16 weapon, const Fvector& pos, const Fvector& size)
{
	if (!s_nade_begin || !nade_initiator_actor(initiator))
		return;
	s_nade_begin				= false;
	SNadeLive& e				= s_nade_live[s_nade_live_next++ % (sizeof(s_nade_live) / sizeof(s_nade_live[0]))];
	e.weapon					= weapon;
	e.n							= s_nade_begin_n;
	TasEventNadeExplode			(s_nade_begin_pos, pos, size.x, s_nade_begin_n, s_nade_begin_list);
}

void TasEventNadeBlastLive(u16 initiator, u16 weapon, CPhysicsShellHolder* obj, const Fvector& centre, const Fvector& expl_pos, float effect, float hit,
	float impulse, float up_throw, unsigned remaining, float vanilla, bool stable, int replay, const Fbox* stable_box, bool stable_inside, unsigned in_hash)
{
	if (!obj || !nade_initiator_actor(initiator))
		return;
	u32 n						= remaining;
	for (u32 i = 0; i < sizeof(s_nade_live) / sizeof(s_nade_live[0]); ++i)
		if (s_nade_live[i].weapon == weapon && s_nade_live[i].n >= remaining)
			n					= s_nade_live[i].n;
	const u32 slot				= n - remaining;
	CObject* o					= obj;
	if (!o || o != static_cast<CObject*>(g_actor))
	{
		TasEventNadeBlast		(owner_name(o), slot, n, effect);
		return;
	}
	// The actor: its animated box and centre as ExplosionEffect and the hit read them, the explosion centre in its frame, and
	// the hit's direction by the vanilla tail's expressions. With the stable blast (design 2026-12-09-tas-grenade-stable, S14)
	// the box and inside= are the stable rule's (its stand-in mean box, its inner-box test) and centre is the stable centre.
	const Fbox& box				= stable && stable_box ? *stable_box : o->BoundingBox();
	Fmatrix inv;				inv.invert(o->XFORM());
	Fvector local;				inv.transform_tiny(local, expl_pos);
	Fvector dir;				dir.sub(centre, expl_pos);
	const float rmag			= _sqrt(up_throw * up_throw + 1.f + 2.f * up_throw * dir.y);
	dir.y						+= up_throw;
	dir.mul						(1.f / rmag);
	PIItem active				= g_actor->inventory().ActiveItem();
	TasEventNadeBlastActor		(slot, n, effect, box.min, box.max, centre, local, stable && stable_box ? stable_inside : !!box.contains(local),
								 (g_actor->get_mstate() & mcCrouch) != 0, active ? *active->object().cNameSect() : "-", hit, impulse, dir,
								 g_actor->Position(), vanilla, stable, replay, stable ? in_hash : 0);
}

void TasEventActorHit(CActor* actor, const SHit* hit)
{
	CObject* who				= hit->who;
	LPCSTR who_name				= obj_name(who);
	bool own_explosive			= false;
	if (who && who == static_cast<CObject*>(actor))
	{
		// The actor's own explosive (design 2026-12-08-tas-grenade-prediction, N13): its blast and its fragments; a hit whose
		// weapon is no explosive (a fall's strike) stays out as before.
		CGameObject* weapon		= g_pGameLevel ? smart_cast<CGameObject*>(Level().Objects.net_Find(hit->weaponID)) : 0;
		if (!weapon || !weapon->cast_explosive())
			return;
		who_name				= hit->hit_type == ALife::eHitTypeExplosion ? "actor(grenade blast)" : "actor(grenade fragment)";
		own_explosive			= true;
	}
	const u16 who_id			= who ? who->ID() : hit->whoID;
	// The record of the actor's own explosive carries the weapon's id, not the actor's: the run check outside the editor
	// (TASReplayer.cpp FinishRunCheck) skips every record whose id is the actor's, and it names the first hit it keeps
	// (design 2026-12-08-tas-grenade-prediction, N13). The event line below keeps the actor's id.
	TASHitRecordAdd				(own_explosive ? hit->weaponID : who_id, who_name, (int)hit->hit_type, hit->power, hit->impulse);
	if (!g_tas_event_log)
		return;
	string512 b;
	sprintf_s(b, sizeof(b), "hit by=%s id=%u type=%d power=%.6f impulse=%.6f", who_name, (u32)who_id, (int)hit->hit_type, hit->power,
		hit->impulse);
	TasEventLine(b);
}

bool TasTestNoHit(CObject* initiator)
{
	if (!g_tas_test_nohit || (g_actor && initiator == static_cast<CObject*>(g_actor)))
		return false;
	Msg("[tas_test] nohit st=%d by=%s id=%u", TasEventTick(), obj_name(initiator), initiator ? (u32)initiator->ID() : 0xffffu);
	return true;
}

void TasEventGhost(unsigned short sender_id, CObject* initiator)
{
	if (!g_tas_event_log)
		return;
	// The id is the bullet's parent_id: the sender can be gone (initiator NULL, by=-) or the id 0xffff.
	string256 b;
	sprintf_s(b, sizeof(b), "ghost by=%s id=%u", obj_name(initiator), (u32)sender_id);
	TasEventLine(b);
}
