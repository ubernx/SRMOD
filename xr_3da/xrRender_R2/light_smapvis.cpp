#include "StdAfx.h"
#include "light.h"

		smapvis::smapvis	()
{
	invalidate				();
	frame_sleep				= 0;
	// No query yet. Left unset, the leftover of the heap could be the number of the frame in which the level goes: the
	// destructor then fetched a query that was never made and ended the game (rare; the low frame
	// numbers of a demo that is opened from the menu are the ones that leftovers have).
	testQ_V					= 0;
	testQ_id				= 0;
	testQ_frame				= u32(-1);
}
		smapvis::~smapvis	()
{
	// A light of an srm demo goes before dwFrame is counted up: the query of the last picture is still to be fetched then,
	// else it would never go back to the pool.
	resetoccq				();
	invalidate				();
}
void	smapvis::invalidate	()
{
	state		=	state_counting;
	frame_sleep	=	Device.dwFrame + ps_r__LightSleepFrames;
	invisible.clear	();
}
void	smapvis::begin		()
{
	RImplementation.clear_Counters		();
	switch	(state)
	{
	case state_counting:	
		// do nothing -> we just prepare for testing process
		break;
	case state_working:
		// mark already known to be invisible visuals, set breakpoint
		testQ_V							= 0;
		testQ_id						= 0;
		mark							();
		RImplementation.set_Feedback	(this,test_current);
		break;
	case state_usingTC:
		// just mark
		mark						();
		break;
	}
}
void	smapvis::end		()
{
	// Gather stats
	u32	ts,td;
	RImplementation.get_Counters	(ts,td);
	RImplementation.stats.ic_total	+=	ts;
	RImplementation.set_Feedback	(0,0);

	switch	(state)			{
	case state_counting:
		// switch to 'working'
		if (sleep())		{
			test_count						= ts;
			test_current					= 0;
			state							= state_working;
		}
		break;
	case state_working:
		// feedback should be called at this time -> clear feedback
		// issue query
		if (testQ_V)
		{
			RImplementation.occq_begin				(testQ_id);
			RImplementation.marker					+= 1;
			RImplementation.r_dsgraph_insert_static	(testQ_V);
			RImplementation.r_dsgraph_render_graph	(0);
			RImplementation.occq_end				(testQ_id);
			testQ_frame								= Device.dwFrame + 1;	// get result on next frame
		}
		break;
	case state_usingTC:
		// nothing to do
		break;
	}
}

void	smapvis::flushoccq	()
{
	// the tough part
	if	(testQ_frame != Device.dwFrame)			return;
	testQ_frame			=	Device.dwFrame-1;	// a query is fetched once: a light may go in the same frame number
	u32	fragments	=	RImplementation.occq_get(testQ_id);
	if	(0==fragments)			{
		// this is invisible shadow-caster, register it
		// next time we will not get this caster, so 'test_current' remains the same
		invisible.push_back	(testQ_V);
		test_count			--;
		testQ_V				= 0;
	} else {
		// this is visible shadow-caster, advance testing
		test_current		++;
	}
	if (test_current==test_count)	{
		// we are at the end of list
		if (state==state_working)	state	= state_usingTC;
	}
}
void	smapvis::resetoccq	()
{
	if (testQ_frame==(Device.dwFrame+1))		testQ_frame--;
	flushoccq		();
}

void	smapvis::mark				()
{
	RImplementation.stats.ic_culled	+= invisible.size	();
	u32		marker			= RImplementation.marker + 1;	// we are called befor marker increment
	for		(u32 it=0; it<invisible.size(); it++)
		invisible[it]->vis.marker	= marker;				// this effectively disables processing
}

void	smapvis::rfeedback_static	(IRender_Visual* V)
{
	testQ_V							= V;
	RImplementation.set_Feedback	(0,0);
}
