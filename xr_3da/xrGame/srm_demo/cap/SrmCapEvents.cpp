// The actor events of the srm demo recorder inside xrGame.dll (SRMDemoFx.h; spec D.2 row 28, E.6a EVT HIT to USE): the
// hook lines call these with the objects they have; each keeps the events of the actor and hands them, with the
// section of the item, to SRMDemoOnActorEvent of the exe. Main thread. Only reads.

#include "stdafx.h"

#include "../../Actor.h"
#include "../../Inventory.h"
#include "../../../srm_demo/SRMDemoFx.h"
#include "../../../srm_demo/SRMDemoHookScope.h"
#include "../../Level.h"
#include "../../xrServer.h"

namespace srmd {

namespace cap_events {		// helpers of this file (C.1: one unit, a namespace per file)

bool IsActor(const CObject* o)
{
	const CActor* a = Actor();
	return a && o && static_cast<const CObject*>(a) == o;
}

bool OfActor(const CInventory* inventory)
{
	const CActor* a = Actor();
	return a && inventory && &a->inventory() == inventory;
}

// A load gives the actor everything he owned through CInventory::Take, one by one, and the end of a level (also the one
// inside a quick load) takes it away through CInventory::Drop: no acts of the player. The first come while the level is
// not ready or its pictures are prepared behind the loading screen, the others when the server has dropped its objects.
bool Loading()
{
	if (!g_pGameLevel || !g_pGameLevel->bReady || Device.dwPrecacheFrame)
		return true;
	xrServer* const server = Level().Server;
	return OnServer() && server && Actor() && !server->ID_to_entity(Actor()->ID());
}

// By value, as the object gives it; the text lives while the call that uses it runs.
shared_str Section(const CObject* item)
{
	return item->cNameSect();
}

}	// namespace cap_events

}	// namespace srmd

namespace srm_cap_events = srmd::cap_events;		// no using directive: one unit holds every file of cap/

void SRMDemoActorHit(CObject* victim, float power, CObject* who)
{
	SRMD_GAME_HOOK(28);
	if (srm_cap_events::IsActor(victim))
		SRMDemoOnActorEvent(0, 0, power, who);
}

void SRMDemoActorDeath(CObject* victim)
{
	SRMD_GAME_HOOK(28);
	if (srm_cap_events::IsActor(victim))
		SRMDemoOnActorEvent(1, 0, 0.f, 0);
}

void SRMDemoActorItem(CInventory* inventory, CObject* item, BOOL drop)
{
	SRMD_GAME_HOOK(28);
	if (srm_cap_events::OfActor(inventory) && item && !srm_cap_events::Loading())
		SRMDemoOnActorEvent(drop ? 3 : 2, srm_cap_events::Section(item).c_str(), 0.f, 0);
}

void SRMDemoActorShot(CObject* weapon)
{
	SRMD_GAME_HOOK(28);
	if (weapon && srm_cap_events::IsActor(weapon->H_Parent()))
		SRMDemoOnActorEvent(4, srm_cap_events::Section(weapon).c_str(), 0.f, 0);
}

void SRMDemoActorUse(CInventory* inventory, CObject* item)
{
	SRMD_GAME_HOOK(28);
	if (srm_cap_events::OfActor(inventory) && item)
		SRMDemoOnActorEvent(5, srm_cap_events::Section(item).c_str(), 0.f, 0);
}
