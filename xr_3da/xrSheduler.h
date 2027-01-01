#pragma once

#include "ISheduled.h"

class	ENGINE_API	CSheduler
{
private:
	struct Item
	{
		u32			dwTimeForExecute;
		u32			dwTimeOfLastExecute;
		shared_str	scheduled_name;
		ISheduled*	Object;
		u32			dwPadding;				// for align-issues

		IC bool		operator < (Item& I)
		{	return dwTimeForExecute > I.dwTimeForExecute; }
	};
	struct	ItemReg
	{
		BOOL		OP;
		BOOL		RT;
		ISheduled*	Object;
	};
private:
	xr_vector<Item>			ItemsRT			;
	xr_vector<Item>			Items			;
	xr_vector<Item>			ItemsProcessed	;
	xr_vector<ItemReg>		Registration	;
	bool					m_processing_now;

	IC void			Push	(Item& I);
	IC void			Pop		();
	IC Item&		Top		()
	{
		return Items.front();
	}
	void			internal_Register		(ISheduled* A, BOOL RT=FALSE		);
	bool			internal_Unregister		(ISheduled* A, BOOL RT, bool warn_on_not_found = true);
	void			internal_Registration	();
public:
	u64				cycles_start;
	u64				cycles_limit;
public:
	void			ProcessStep	();
	void			Process		();
	void			Update		();

#ifdef DEBUG
	bool			Registered	(ISheduled *object) const;
#endif // DEBUG
	void			Register	(ISheduled* A, BOOL RT=FALSE		);
	void			Unregister	(ISheduled* A						);
	void			EnsureOrder	(ISheduled* Before, ISheduled* After);

	// TAS: the time of the last execution of an object in the real-time list. Both return
	// FALSE when the object is not in that list (not registered as real-time, or its
	// registration is still queued).
	BOOL			TASGetRealTimeStamp	(ISheduled* object, u32& out_time_of_last_execute);
	BOOL			TASSetRealTimeStamp	(ISheduled* object, u32 time_of_last_execute);
	// TAS: the times of an object in the normal list (when it falls due, when it last ran). Both
	// return FALSE when the object is not in that list. The getter is read-only and does not see an
	// object still in the registration queue. The setter flushes the queue first and re-heaps the
	// list, so call it before the frame's scheduler Update (as the replayer's tick does). Neither
	// sees items held in ItemsProcessed during ProcessStep.
	BOOL			TASGetItemTimes		(ISheduled* O, u32& for_execute, u32& last_execute);
	BOOL			TASSetItemTimes		(ISheduled* O, u32 for_execute, u32 last_execute);

	void			Initialize	();
	void			Destroy		();
};
