#include "stdafx.h"
#include "xrSheduler.h"
#include "TASLockstep.h"
#include "TASEditorHost.h"
#include "xr_object.h"
#include "igame_level.h"
#include "LoadScreenPump.h"

//#define DEBUG_SCHEDULER

float			psShedulerCurrent		= 10.f	;
float			psShedulerTarget		= 10.f	;
const	float	psShedulerReaction		= 0.1f	;
BOOL			g_bSheduleInProgress	= FALSE	;
// TAS (plan 3 Task 20, TASLoadClock.h): set when a load puts the clock on hold (only with the replayer on);
// the next update stamps every item as registered at its clock.
BOOL			g_tas_sheduler_restamp	= FALSE	;
// The held clock of that load: the restamp stamps every item at it, so that a full load (restamped on its
// first tick) and a load inside the level (restamped in its own frame) run their items on the same tick.
u32				g_tas_sheduler_restamp_ms	= 0	;

namespace
{
	// The items' names, as a fixed order for items that fall due at one time.
	struct tas_item_name_less
	{
		template <typename T>
		bool operator()	(const T& a, const T& b) const
		{
			LPCSTR	name_a	= a.scheduled_name.size() ? *a.scheduled_name : "";
			LPCSTR	name_b	= b.scheduled_name.size() ? *b.scheduled_name : "";
			return	xr_strcmp(name_a, name_b) < 0;
		}
	};

	// The items' due times, as the primary order of the frozen pass (the names break ties).
	struct tas_item_time_less
	{
		template <typename T>
		bool operator()	(const T& a, const T& b) const
		{	return a.dwTimeForExecute < b.dwTimeForExecute;	}
	};

	static u32 tas_shedule_interval	(ISheduled* O);

	// Runs one update of an opted-in item in the frozen world, guarded as ProcessStep guards its own in a
	// Release build (a fault drops the item). Returns FALSE when the item is no longer needed or faulted,
	// so that the caller drops it; its own function, as __try cannot share one with objects that unwind.
	static BOOL tas_frozen_update	(ISheduled* O, u32 elapsed, u32& out_interval)
	{
#ifndef DEBUG
		__try {
#endif // DEBUG
			if (!O->shedule_Needed())	return FALSE;
			out_interval			= tas_shedule_interval	(O);
#ifdef DEBUG
			VERIFY					(O->dbg_startframe != Device.dwFrame);
			O->dbg_startframe		= Device.dwFrame;
#endif // DEBUG
			O->shedule_Update		(clampr(elapsed,u32(1),u32(_max(u32(O->shedule.t_max),u32(1000)))));
			return TRUE;
#ifndef DEBUG
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {
			Msg						("Scheduler tried to update object in the frozen world");
			FlushLog				();
			return FALSE;
		}
#endif // DEBUG
	}

	// The interval to the next update of a normal item, shared by ProcessStep and the frozen pass of the
	// TAS editor, so that both compute the same one.
	static u32 tas_shedule_interval	(ISheduled* O)
	{
		u32		dwMin				= _max(u32(30),O->shedule.t_min);
		u32		dwMax				= (1000+O->shedule.t_max)/2;
		float	scale				= O->shedule_Scale	(); 
		u32		dwUpdate			= dwMin+iFloor(float(dwMax-dwMin)*scale);
		clamp	(dwUpdate,u32(_max(dwMin,u32(20))),dwMax);
		return	dwUpdate;
	}
}

//-------------------------------------------------------------------------------------
void CSheduler::Initialize		()
{
	m_processing_now	= false;
}

void CSheduler::Destroy			()
{
	internal_Registration		();

	for (u32 it=0; it<Items.size(); it++)
	{
		if (0==Items[it].Object)	
		{
			Items.erase(Items.begin()+it);
			it	--;
		}
	}
#ifdef DEBUG	
	if (!Items.empty())
	{
		string1024		_objects; _objects[0]=0;
		for (u32 it=0; it<Items.size(); it++)
			strconcat	(_objects,*Items[it].Object->shedule_Name(),",");

		Msg				("! Sheduler work-list is not empty\n%s",_objects);
	}
#endif // DEBUG
	ItemsRT.clear		();
	Items.clear			();
	ItemsProcessed.clear();
	Registration.clear	();
}

void	CSheduler::internal_Registration()
{
	for (u32 it=0; it<Registration.size(); it++)
	{
		ItemReg&	R	= Registration	[it];
		if (R.OP)	{
			// register
			// search for paired "unregister"
			BOOL	bFoundAndErased		= FALSE;
			for (u32 pair=it+1; pair<Registration.size(); pair++)
			{
				ItemReg&	R_pair	= Registration	[pair];
				if	((!R_pair.OP)&&(R_pair.Object == R.Object))	{
					bFoundAndErased		= TRUE;
					Registration.erase	(Registration.begin()+pair	);
					break				;
				}
			}

			// register if non-paired
			if (!bFoundAndErased)		{
#ifdef DEBUG_SCHEDULER
				Msg						("SCHEDULER: internal register [%s][%x][%s]",*R.Object->shedule_Name(),R.Object,R.RT ? "true" : "false");
#endif // DEBUG_SCHEDULER
				internal_Register		(R.Object,R.RT);
			}
#ifdef DEBUG_SCHEDULER
			else 
				Msg						("SCHEDULER: internal register skipped, because unregister found [%s][%x][%s]","unknown",R.Object,R.RT ? "true" : "false");
#endif // DEBUG_SCHEDULER
		}
		else		{
			// unregister
			internal_Unregister			(R.Object,R.RT);
		}
	}
	Registration.clear	();
}

void CSheduler::internal_Register	(ISheduled* O, BOOL RT)
{
	VERIFY	(!O->shedule.b_locked)	;
	if (RT)
	{
		// Fill item structure
		Item						TNext;
		TNext.dwTimeForExecute		= Device.dwTimeGlobal;
		TNext.dwTimeOfLastExecute	= Device.dwTimeGlobal;
		TNext.Object				= O;
		TNext.scheduled_name		= O->shedule_Name();
		O->shedule.b_RT				= TRUE;

		ItemsRT.push_back			(TNext);
	} else {
		// Fill item structure
		Item						TNext;
		TNext.dwTimeForExecute		= Device.dwTimeGlobal;
		TNext.dwTimeOfLastExecute	= Device.dwTimeGlobal;
		TNext.Object				= O;
		TNext.scheduled_name		= O->shedule_Name();
		O->shedule.b_RT				= FALSE;

		// Insert into priority Queue
		Push						(TNext);
	}
}

bool CSheduler::internal_Unregister	(ISheduled* O, BOOL RT, bool warn_on_not_found)
{
	//the object may be already dead
	//VERIFY	(!O->shedule.b_locked)	;
	if (RT)
	{
		for (u32 i=0; i<ItemsRT.size(); i++)
		{
			if (ItemsRT[i].Object==O) {
#ifdef DEBUG_SCHEDULER
				Msg					("SCHEDULER: internal unregister [%s][%x][%s]","unknown",O,"true");
#endif // DEBUG_SCHEDULER
				ItemsRT.erase(ItemsRT.begin()+i);
				return				(true);
			}
		}
	} else {
		for (u32 i=0; i<Items.size(); i++)
		{
			if (Items[i].Object==O) {
#ifdef DEBUG_SCHEDULER
				Msg					("SCHEDULER: internal unregister [%s][%x][%s]",*Items[i].scheduled_name,O,"false");
#endif // DEBUG_SCHEDULER
				Items[i].Object	= NULL;
				return				(true);
			}
		}
	}

#ifdef DEBUG
	if (warn_on_not_found)
		Msg							("! scheduled object %s tries to unregister but is not registered",*O->shedule_Name());
#endif // DEBUG

	return							(false);
}

#ifdef DEBUG
bool CSheduler::Registered		(ISheduled *object) const
{
	u32							count = 0;
	typedef xr_vector<Item>		ITEMS;

	{
		ITEMS::const_iterator	I = ItemsRT.begin();
		ITEMS::const_iterator	E = ItemsRT.end();
		for ( ; I != E; ++I)
			if ((*I).Object == object) {
//				Msg				("0x%8x found in RT",object);
				count			= 1;
				break;
			}
	}
	{
		ITEMS::const_iterator	I = Items.begin();
		ITEMS::const_iterator	E = Items.end();
		for ( ; I != E; ++I)
			if ((*I).Object == object) {
//				Msg				("0x%8x found in non-RT",object);
				VERIFY			(!count);
				count			= 1;
				break;
			}
	}

	{
		ITEMS::const_iterator	I = ItemsProcessed.begin();
		ITEMS::const_iterator	E = ItemsProcessed.end();
		for ( ; I != E; ++I)
			if ((*I).Object == object) {
//				Msg				("0x%8x found in process items",object);
				VERIFY			(!count);
				count			= 1;
				break;
			}
	}

	typedef xr_vector<ItemReg>	ITEMS_REG;
	ITEMS_REG::const_iterator	I = Registration.begin();
	ITEMS_REG::const_iterator	E = Registration.end();
	for ( ; I != E; ++I) {
		if ((*I).Object == object) {
			if ((*I).OP) {
//				Msg				("0x%8x found in registration on register",object);
				VERIFY			(!count);
				++count;
			}
			else {
//				Msg				("0x%8x found in registration on UNregister",object);
				VERIFY			(count == 1);
				--count;
			}
		}
	}

	VERIFY						(!count || (count == 1));
	return						(count == 1);
}
#endif // DEBUG

void	CSheduler::Register		(ISheduled* A, BOOL RT				)
{
	VERIFY		(!Registered(A));

	ItemReg		R;
	R.OP		= TRUE				;
	R.RT		= RT				;
	R.Object	= A					;
	R.Object->shedule.b_RT	= RT	;

#ifdef DEBUG_SCHEDULER
	Msg			("SCHEDULER: register [%s][%x]",*A->shedule_Name(),A);
#endif // DEBUG_SCHEDULER

	Registration.push_back	(R);
}

void	CSheduler::Unregister	(ISheduled* A						)
{
	VERIFY		(Registered(A));

#ifdef DEBUG_SCHEDULER
	Msg			("SCHEDULER: unregister [%s][%x]",*A->shedule_Name(),A);
#endif // DEBUG_SCHEDULER

	if (m_processing_now) {
		if (internal_Unregister(A,A->shedule.b_RT,false))
			return;
	}

	ItemReg		R;
	R.OP		= FALSE				;
	R.RT		= A->shedule.b_RT	;
	R.Object	= A					;

	Registration.push_back			(R);
}

void CSheduler::EnsureOrder		(ISheduled* Before, ISheduled* After)
{
	VERIFY(Before->shedule.b_RT && After->shedule.b_RT);

	for (u32 i=0; i<ItemsRT.size(); i++)
	{
		if (ItemsRT[i].Object==After) 
		{
			Item	A			= ItemsRT[i];
			ItemsRT.erase		(ItemsRT.begin()+i);
			ItemsRT.push_back	(A);
			return;
		}
	}
}

BOOL CSheduler::TASGetRealTimeStamp	(ISheduled* object, u32& out_time_of_last_execute)
{
	for (u32 i=0; i<ItemsRT.size(); i++)
	{
		if (ItemsRT[i].Object==object)
		{
			out_time_of_last_execute	= ItemsRT[i].dwTimeOfLastExecute;
			return TRUE;
		}
	}
	return FALSE;
}

BOOL CSheduler::TASGetItemTimes		(ISheduled* O, u32& for_execute, u32& last_execute)
{
	// Read-only: queued registrations are not flushed (that would stamp them at the current clock),
	// so an object still in the registration queue is not found.
	for (u32 i=0; i<Items.size(); i++)
	{
		if (Items[i].Object && Items[i].Object==O)
		{
			for_execute				= Items[i].dwTimeForExecute;
			last_execute			= Items[i].dwTimeOfLastExecute;
			return TRUE;
		}
	}
	return FALSE;
}

BOOL CSheduler::TASSetItemTimes		(ISheduled* O, u32 for_execute, u32 last_execute)
{
	if (!m_processing_now)			internal_Registration();
	for (u32 i=0; i<Items.size(); i++)
	{
		if (Items[i].Object && Items[i].Object==O)
		{
			Items[i].dwTimeForExecute		= for_execute;
			Items[i].dwTimeOfLastExecute	= last_execute;
			// The list is a heap ordered by the time it falls due, which this write changed.
			std::make_heap			(Items.begin(), Items.end());
			return TRUE;
		}
	}
	return FALSE;
}

BOOL CSheduler::TASSetRealTimeStamp	(ISheduled* object, u32 time_of_last_execute)
{
	for (u32 i=0; i<ItemsRT.size(); i++)
	{
		if (ItemsRT[i].Object==object)
		{
			ItemsRT[i].dwTimeOfLastExecute	= time_of_last_execute;
			return TRUE;
		}
	}
	return FALSE;
}

void CSheduler::Push				(Item& I)
{
	Items.push_back	(I);
	std::push_heap	(Items.begin(), Items.end());
}

void CSheduler::Pop					()
{
	std::pop_heap	(Items.begin(), Items.end());
	Items.pop_back	();
}

void CSheduler::ProcessStep			()
{
	// Normal priority
	u32		dwTime					= Device.dwTimeGlobal;
	CTimer							eTimer;
	for (int i=0;!Items.empty() && Top().dwTimeForExecute < dwTime; ++i) {
		u32		delta_ms			= dwTime - Top().dwTimeForExecute;

		// Update
		Item	T					= Top	();
#ifdef DEBUG_SCHEDULER
		Msg		("SCHEDULER: process step [%s][%x][false]",*T.scheduled_name,T.Object);
#endif // DEBUG_SCHEDULER
		u32		Elapsed				= dwTime-T.dwTimeOfLastExecute;
		bool	condition;
		
#ifndef DEBUG
		__try {
#endif // DEBUG
			condition				= (NULL==T.Object || !T.Object->shedule_Needed());
#ifndef DEBUG
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {
			Msg						("Scheduler tried to update object %s",*T.scheduled_name);
			FlushLog				();
			T.Object				= 0;
			continue;
		}
#endif // DEBUG

		if (condition) {
			// Erase element
#ifdef DEBUG_SCHEDULER
			Msg						("SCHEDULER: process unregister [%s][%x][%s]",*T.scheduled_name,T.Object,"false");
#endif // DEBUG_SCHEDULER
//			if (T.Object)
//				Msg					("0x%08x UNREGISTERS because shedule_Needed() returned false",T.Object);
//			else
//				Msg					("UNREGISTERS unknown object");
			Pop						();
			continue;
		}

		// Insert into priority Queue
		Pop							();

#ifndef DEBUG
		__try {
#endif // DEBUG
			// Real update call
			// Msg						("------- %d:",Device.dwFrame);
#ifdef DEBUG
			T.Object->dbg_startframe	= Device.dwFrame;
			eTimer.Start				();
			LPCSTR		_obj_name		= T.Object->shedule_Name().c_str();
#endif // DEBUG

			// Calc next update interval
			u32		dwUpdate			= tas_shedule_interval	(T.Object);


				if (g_tas_world_count && g_pGameLevel && T.Object != static_cast<ISheduled*>(g_pGameLevel->CurrentEntity()))
					++g_tas_world_counters.others_updated;
//			try {
				T.Object->shedule_Update	(clampr(Elapsed,u32(1),u32(_max(u32(T.Object->shedule.t_max),u32(1000)))) );
//			} catch (...) {
#ifdef DEBUG
//				Msg		("! xrSheduler: object '%s' raised an exception", _obj_name);
//				throw	;
#endif
//			}
			LoadScreenPump				("sheduler_step");
#ifdef DEBUG
			u32	execTime				= eTimer.GetElapsed_ms		();
#endif

			// Fill item structure
			Item						TNext;
			TNext.dwTimeForExecute		= dwTime+dwUpdate;
			TNext.dwTimeOfLastExecute	= dwTime;
			TNext.Object				= T.Object;
			TNext.scheduled_name		= T.Object->shedule_Name();

			ItemsProcessed.push_back	(TNext);
#ifdef DEBUG
//		u32	execTime				= eTimer.GetElapsed_ms		();
			// VERIFY3					(T.Object->dbg_update_shedule == T.Object->dbg_startframe, "Broken sequence of calls to 'shedule_Update'", _obj_name );
			if (delta_ms> 3*dwUpdate)	{
				//Msg	("! xrSheduler: failed to shedule object [%s] (%dms)",	_obj_name, delta_ms	);
			}
			if (execTime> 15)			{
				Msg	("* xrSheduler: too much time consumed by object [%s] (%dms)",	_obj_name, execTime	);
			}
#endif
#ifndef DEBUG
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {
			Msg						("Scheduler tried to update object %s",*T.scheduled_name);
			FlushLog				();
			T.Object				= 0;
			continue;
		}
#endif // DEBUG

		// 
		if ((i % 3) != (3 - 1))
			continue;

		if (CPU::QPC() > cycles_limit)		{
			// we have maxed out the load - increase heap
			psShedulerTarget		+= (psShedulerReaction * 3);
			break;
		}
	}

	// Push "processed" back
	while (ItemsProcessed.size())	{
		Push	(ItemsProcessed.back())	;
		ItemsProcessed.pop_back		()	;
	}

	// always try to decrease target
	psShedulerTarget	-= psShedulerReaction;
}
/*
void CSheduler::Switch				()
{
	if (fibered)	
	{
		fibered						= FALSE;
		SwitchToFiber				(fiber_main);
	}
}
*/
void CSheduler::Update				()
{
	R_ASSERT						(Device.Statistic);
	// Initialize
	Device.Statistic->Sheduler.Begin();
	cycles_start					= CPU::QPC			();
	cycles_limit					= TASLockstepActive() ? u64(-1) : (CPU::qpc_freq * u64 (iCeil(psShedulerCurrent)) / 1000i64 + cycles_start);
	internal_Registration			();
	if (g_tas_sheduler_restamp)		{
		// The first update after a load put the clock on hold (TASLoadClock.h, only with the replayer on;
		// a load inside the level: the rest of its frame, a full load: its first tick): the items that
		// survived the load are stamped as freshly registered at the held clock, as the items the load
		// registered are, and the items, which now fall due at one time, are ordered by their names. No
		// survivor runs with the clock's jump as its elapsed time, and every load runs the same items on the
		// same ticks in the same order, whatever the run before it did. The stamp is the held clock, not this
		// update's: a full load, restamped on its first tick, then runs its items on that tick, as a load
		// inside the level does (plan 3 Task 20, fix round 1), and not one tick later.
		g_tas_sheduler_restamp		= FALSE;
		const u32	stamp			= g_tas_sheduler_restamp_ms;
		for (u32 it=0; it<ItemsRT.size(); it++)	{
			ItemsRT[it].dwTimeForExecute	= stamp;
			ItemsRT[it].dwTimeOfLastExecute	= stamp;
		}
		for (u32 it=0; it<Items.size(); it++)	{
			Items[it].dwTimeForExecute		= stamp;
			Items[it].dwTimeOfLastExecute	= stamp;
		}
		std::stable_sort				(ItemsRT.begin(), ItemsRT.end(), tas_item_name_less());
		std::stable_sort				(Items.begin(), Items.end(), tas_item_name_less());
		std::make_heap					(Items.begin(), Items.end());
	}
	g_bSheduleInProgress			= TRUE;

#ifdef DEBUG_SCHEDULER
	Msg								("SCHEDULER: PROCESS STEP %d",Device.dwFrame);
#endif // DEBUG_SCHEDULER
	// Realtime priority
	m_processing_now				= true;
	u32	dwTime						= Device.dwTimeGlobal;
	// TAS editor, frozen world (spec 7.3): only the actor's real-time item runs, and from the normal queue
	// only the items that opt in (shedule_TasFrozenRun, the level changers), the rest is skipped; registrations still run before and after.
	// With g_tas_world_count (the dev host's evidence) the skipped items and the updates of other objects are counted.
	const BOOL	tas_frozen			= g_tas_world_frozen;
	ISheduled*	tas_actor			= ((tas_frozen || g_tas_world_count) && g_pGameLevel && g_pGameLevel->CurrentEntity()) ? static_cast<ISheduled*>(g_pGameLevel->CurrentEntity()) : 0;
	for (u32 it=0; it<ItemsRT.size(); it++)
	{
		Item&	T					= ItemsRT[it];
		R_ASSERT					(T.Object);
		if (tas_frozen && T.Object != tas_actor)	{
			if (g_tas_world_count)	++g_tas_world_counters.sched_skipped;
			continue;
		}
#ifdef DEBUG_SCHEDULER
		Msg							("SCHEDULER: process step [%s][%x][true]",*T.Object->shedule_Name(),T.Object);
#endif // DEBUG_SCHEDULER
		if(!T.Object->shedule_Needed()){
#ifdef DEBUG_SCHEDULER
			Msg						("SCHEDULER: process unregister [%s][%x][%s]",*T.Object->shedule_Name(),T.Object,"false");
#endif // DEBUG_SCHEDULER
			T.dwTimeOfLastExecute	= dwTime;
			continue;
		}

		u32	Elapsed					= dwTime-T.dwTimeOfLastExecute;
#ifdef DEBUG
		VERIFY						(T.Object->dbg_startframe != Device.dwFrame);
		T.Object->dbg_startframe	= Device.dwFrame;
#endif
		if (g_tas_world_count && T.Object != tas_actor)	++g_tas_world_counters.others_updated;
		T.Object->shedule_Update	(Elapsed);
		T.dwTimeOfLastExecute		= dwTime;
	}

	// Normal (sheduled)
	if (!tas_frozen)				ProcessStep	();
	else
	{
		// The opted-in items (level changers) that are due run as ProcessStep would run them, in the
		// order it would: by the time they fall due, then by name. They are updated before the
		// others are counted, so the counters keep their meaning.
		xr_vector<u32>				tas_due;
		for (u32 it=0; it<Items.size(); it++)
			if (Items[it].Object && Items[it].dwTimeForExecute < dwTime && Items[it].Object->shedule_TasFrozenRun())
				tas_due.push_back	(it);
		if (!tas_due.empty())
		{
			xr_vector<Item>			tas_run;
			for (u32 it=0; it<tas_due.size(); it++)	tas_run.push_back(Items[tas_due[it]]);
			std::stable_sort		(tas_run.begin(), tas_run.end(), tas_item_name_less());
			std::stable_sort		(tas_run.begin(), tas_run.end(), tas_item_time_less());
			for (u32 it=0; it<tas_run.size(); it++)
			{
				Item&	T			= tas_run[it];
				// Find the entry again by its object: an earlier update may have moved it.
				for (u32 e=0; e<Items.size(); e++)
				{
					if (Items[e].Object != T.Object)	continue;
					u32		Elapsed		= dwTime-Items[e].dwTimeOfLastExecute;
					u32		dwUpdate	= 0;
					if (!tas_frozen_update(T.Object, Elapsed, dwUpdate))
					{
						// No longer needed (or faulted): drop it as ProcessStep would, NULL being the dead-entry marker.
						Items[e].Object	= NULL;
						break;
					}
					// The update may have changed the list (registrations only queue), so look again.
					for (u32 f=0; f<Items.size(); f++)
					{
						if (Items[f].Object != T.Object)	continue;
						Items[f].dwTimeForExecute		= dwTime+dwUpdate;
						Items[f].dwTimeOfLastExecute	= dwTime;
						break;
					}
					break;
				}
			}
			std::make_heap			(Items.begin(), Items.end());
		}
		if (g_tas_world_count)
		{
			// The items the normal queue would have run in this step.
			for (u32 it=0; it<Items.size(); it++)
				if (Items[it].Object && Items[it].dwTimeForExecute < dwTime)	++g_tas_world_counters.sched_skipped;
		}
	}
	m_processing_now				= false;
#ifdef DEBUG_SCHEDULER
	Msg								("SCHEDULER: PROCESS STEP FINISHED %d",Device.dwFrame);
#endif // DEBUG_SCHEDULER
	clamp							(psShedulerTarget,3.f,66.f);
	psShedulerCurrent				= 0.9f*psShedulerCurrent + 0.1f*psShedulerTarget;
	Device.Statistic->fShedulerLoad	= psShedulerCurrent;

	// Finalize
	g_bSheduleInProgress			= FALSE;
	internal_Registration			();
	Device.Statistic->Sheduler.End	();
}
