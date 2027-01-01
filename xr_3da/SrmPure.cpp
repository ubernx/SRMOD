// See SrmPure.h. The logic of the rows is in SrmPureTable.h; here are the console, the switch, the facts and the threads.

#include "stdafx.h"
#include "XR_IOConsole.h"
#include "xr_ioc_cmd.h"
#include "SrmPure.h"
#include "SrmPureTable.h"
#include "srm_demo/SRMDemo.h"

static_assert(SPR_HELPER == srmpure::kHelper && SPR_FLOAT == srmpure::kFloat && SPR_TEXT == srmpure::kText, "SrmPureTable.h has the same bits");
static_assert(sizeof(((SSrmPureItem*)0)->user) == srmpure::kTextCap, "a kept text fits");

namespace
{
	struct SFact	{ LPCSTR name; BOOL (*active)(char* detail, u32 cap); BOOL until_load; };
	struct SSwitch	{ LPCSTR (*refuse)(); void (*before)(); void (*after)(BOOL on); };
	enum { c_facts = 32, c_switches = 16 };

	srmpure::CTable		s_table;
	SFact				s_fact[c_facts];
	SSwitch				s_switch[c_switches];
	u32					s_facts				= 0;
	u32					s_switches			= 0;

	int					s_value				= 0;		// what the command shows and saves; equal to s_on outside a switch
	volatile BOOL		s_on				= FALSE;
	bool				s_switching			= false;
	int					s_scope				= 0;		// commands bound to a word of the table now
	u32					s_serial			= 0;
	u64					s_hash				= 0;

	DWORD				s_main_thread		= 0;
	CRITICAL_SECTION	s_queue_lock;
	srmpure::CTextQueue	s_queue;						// under s_queue_lock

	const char* const	c_name				= "srm_pure";

	IConsole_Command* command(LPCSTR name)
	{
		CConsole::vecCMD_IT it	= Console->Commands.find(name);
		return it == Console->Commands.end() ? NULL : it->second;
	}

	// The text in effect: outside the user scope the command points at the engine's variable.
	void read_effective(const char* name, char* out, unsigned cap)
	{
		out[0]					= 0;
		IConsole_Command* c		= command(name);
		if (!c)	return;
		IConsole_Command::TStatus S;
		S[0]					= 0;
		c->Status				(S);
		strncpy_s				(out, cap, S, _TRUNCATE);
	}

	// The command works on the player's word for the length of one call.
	class CUserScope
	{
	public:
		CUserScope(IConsole_Command& c, srmpure::SRow& row) : m_command(c), m_before(c.PureValue())
		{
			++s_scope;
			m_command.PureBind	(&row.user);
		}
		~CUserScope()
		{
			m_command.PureBind	(m_before);
			--s_scope;
		}
	private:
		IConsole_Command&	m_command;
		void*				m_before;
	};

	// A command decides itself whether it handles the form without an argument; the member is protected.
	struct SFlags : public IConsole_Command
	{
		static bool empty_handled(const IConsole_Command& c)	{ return c.*&SFlags::bEmptyArgsHandled; }
	};

	bool main_thread()			{ return GetCurrentThreadId() == s_main_thread; }

	bool refused(IConsole_Command& c)
	{
		bool writes				= c.PureValue() != NULL;
		if (!writes)
		{
			IConsole_Command::TStatus S;
			S[0]				= 0;
			c.Status			(S);
			writes				= S[0] != 0;
		}
		return s_table.Refuses(c.Name(), writes);
	}

	void switch_to(BOOL on)
	{
		if (s_switching || !!s_on == !!on)
			return;
		if (on)
			for (u32 i = 0; i < s_switches; ++i)
			{
				LPCSTR reason	= s_switch[i].refuse ? s_switch[i].refuse() : NULL;
				if (reason)
				{
					Msg			("! %s 1 refused: %s", c_name, reason);
					return;
				}
			}
		s_switching				= true;		// what 'before' ends may execute commands
		if (on)
		{
			// Before the values are kept: a running program has lent some of them and gives them back here.
			for (u32 i = 0; i < s_switches; ++i)
				if (s_switch[i].before)	s_switch[i].before();
			s_table.Engage		();
			s_on				= TRUE;
		}
		else
		{
			s_on				= FALSE;
			s_table.Release		();
		}
		s_value					= on ? 1 : 0;
		++s_serial;
		for (u32 i = 0; i < s_switches; ++i)
			if (s_switch[i].after)	s_switch[i].after(on);
		s_switching				= false;
		int kept				= 0;
		for (int i = 0; on && i < s_table.Rows(); ++i)
			if (s_table.UserDiffers(i))	++kept;
		if (on)	Msg				("- %s 1: %d settings are kept and have no effect", c_name, kept);
		else	Msg				("- %s 0: the kept settings are in effect", c_name);
	}

	class CCC_SrmPure : public CCC_Integer
	{
	public:
		CCC_SrmPure() : CCC_Integer(c_name, &s_value, 0, 1) {}
		virtual void Execute(LPCSTR args)
		{
			if (EQ(args, "1") || EQ(args, "on"))		switch_to(TRUE);
			else if (EQ(args, "0") || EQ(args, "off"))	switch_to(FALSE);
			else										InvalidSyntax();
		}
		virtual void* PureValue()						{ return NULL; }	// never a row of its own table
	};
}

BOOL SrmPureOn()
{
	return s_on;
}

void SrmPureAddRow(const SSrmPureRow& r)
{
	IConsole_Command* c			= command(r.name);
	R_ASSERT2					(c && ((r.flags & SPR_TEXT) ? r.apply_text != NULL : (r.var && c->PureValue() == r.var)), r.name);
	srmpure::SRow row;
	ZeroMemory					(&row, sizeof(row));
	row.name					= r.name;
	row.var						= r.var;
	row.pure_word				= r.pure_word;
	row.apply_text				= r.apply_text;
	row.flags					= r.flags;
	row.changed					= r.changed;
	R_ASSERT2					(s_table.AddRow(row), "srm_pure: too many rows");
}

void SrmPureAddBlocked(LPCSTR name, BOOL (*unless)())
{
	R_ASSERT2					(s_table.AddRefused(name, unless), "srm_pure: too many refused commands");
}

void SrmPureAddFact(LPCSTR name, BOOL (*active)(char* detail, u32 cap), BOOL until_load)
{
	R_ASSERT2					(s_facts < c_facts, "srm_pure: too many facts");
	s_fact[s_facts].name		= name;
	s_fact[s_facts].until_load	= until_load;
	s_fact[s_facts++].active	= active;
}

void SrmPureAddSwitch(LPCSTR (*refuse)(), void (*before)(), void (*after)(BOOL on))
{
	R_ASSERT2					(s_switches < c_switches, "srm_pure: too many switch calls");
	s_switch[s_switches].refuse	= refuse;
	s_switch[s_switches].before	= before;
	s_switch[s_switches++].after	= after;
}

BOOL SrmPureInUserScope()
{
	return s_scope > 0;
}

u32 SrmPureItems(SSrmPureItem* out, u32 cap)
{
	const u32 rows				= u32(s_table.Rows());
	for (u32 i = 0; i < rows + s_facts && i < cap; ++i)
	{
		SSrmPureItem& item		= out[i];
		ZeroMemory				(&item, sizeof(item));
		if (i >= rows)
		{
			item.name			= s_fact[i - rows].name;
			item.fact			= TRUE;
			item.active			= s_fact[i - rows].active(item.effective, sizeof(item.effective)) ? TRUE : FALSE;
			continue;
		}
		const srmpure::SRow& row	= s_table.Row(int(i));
		item.name				= row.name;
		item.flags				= row.flags;
		item.active				= s_table.Active(int(i)) ? TRUE : FALSE;
		read_effective			(row.name, item.effective, sizeof(item.effective));
		IConsole_Command* c		= command(row.name);
		IConsole_Command::TStatus S;
		S[0]					= 0;
		if (c)	SrmPureStatus	(*c, S);
		strncpy_s				(item.user, sizeof(item.user), S, _TRUNCATE);
	}
	return rows + s_facts;
}

u32 SrmPureActive(LPCSTR* names, u32 cap, u32* until_load)
{
	u32 count					= 0;
	u32 stay					= 0;
	for (int i = 0; i < s_table.Rows(); ++i)
		if (s_table.Active(i))
		{
			if (count < cap)	names[count] = s_table.Row(i).name;
			++count;
		}
	char detail[srmpure::kTextCap];
	for (u32 i = 0; i < s_facts; ++i)
	{
		detail[0]				= 0;
		if (!s_fact[i].active(detail, sizeof(detail)))	continue;
		if (count < cap)		names[count] = s_fact[i].name;
		if (s_fact[i].until_load)	++stay;
		++count;
	}
	if (until_load)				*until_load = stay;
	return count;
}

u32 SrmPureSerial()
{
	return s_serial;
}

void SrmPureRegister()
{
	s_main_thread				= GetCurrentThreadId();
	InitializeCriticalSection	(&s_queue_lock);
	s_table.SetReader			(read_effective);
	static CCC_SrmPure			x;
	Console->AddCommand			(&x);
}

BOOL SrmPureQueue(IConsole_Command& c, LPCSTR args)
{
	const bool own				= !xr_strcmp(c.Name(), c_name);
	if ((!s_on && !own) || main_thread())
		return FALSE;
	if (!own && xr_strcmp(c.Name(), "cfg_save") && s_table.Find(c.Name()) < 0 && !refused(c))
		return FALSE;
	EnterCriticalSection		(&s_queue_lock);
	const bool taken			= s_queue.Push(c.Name(), args);
	LeaveCriticalSection		(&s_queue_lock);
	if (!taken)
		Msg						("! %s: not executed, too many commands wait", c.Name());
	return TRUE;
}

BOOL SrmPureExecute(IConsole_Command& c, LPCSTR args)
{
	if (!s_on || !main_thread())
		return FALSE;
	const int i					= s_table.Find(c.Name());
	if (i < 0)
	{
		if (!refused(c))
			return FALSE;
		Msg						("! %s: refused while %s 1", c.Name(), c_name);
		return TRUE;
	}
	srmpure::SRow& row			= s_table.Row(i);
	if (!args[0] && !SFlags::empty_handled(c))
	{
		IConsole_Command::TStatus S;
		S[0]					= 0;
		SrmPureStatus			(c, S);
		Msg						(s_table.UserDiffers(i) ? "- %s %s (no effect while %s 1)" : "- %s %s", c.Name(), S, c_name);
		return TRUE;
	}
	if (row.flags & SPR_TEXT)
		s_table.SetText			(i, args);
	else
	{
		CUserScope scope		(c, row);
		c.Execute				(args);
	}
	if (args[0] && !row.told && s_table.UserDiffers(i))
	{
		row.told				= true;
		Msg						("- %s: kept, no effect while %s 1", c.Name(), c_name);
	}
	return TRUE;
}

void SrmPureSave(IConsole_Command& c, IWriter* F)
{
	const int i					= s_on && main_thread() ? s_table.Find(c.Name()) : -1;
	if (i < 0)
	{
		c.Save					(F);
		return;
	}
	srmpure::SRow& row			= s_table.Row(i);
	if (row.flags & SPR_TEXT)
	{
		if (row.text[0])		F->w_printf("%s %s\r\n", c.Name(), row.text);	// IConsole_Command::Save
		return;
	}
	CUserScope scope			(c, row);
	c.Save						(F);
}

void SrmPureStatus(IConsole_Command& c, char (&status)[256])
{
	const int i					= s_on && main_thread() ? s_table.Find(c.Name()) : -1;
	if (i < 0)
	{
		c.Status				(status);
		return;
	}
	srmpure::SRow& row			= s_table.Row(i);
	if (row.flags & SPR_TEXT)
	{
		strcpy_s				(status, sizeof(status), row.text);
		return;
	}
	CUserScope scope			(c, row);
	c.Status					(status);
}

void SrmPureFrame()
{
	// The secondary thread is parked here, so a look without the lock is enough.
	while (!s_queue.Empty())
	{
		char text[srmpure::CTextQueue::kLength];
		EnterCriticalSection	(&s_queue_lock);
		const bool taken		= s_queue.Pop(text);
		LeaveCriticalSection	(&s_queue_lock);
		if (!taken)	break;
		const u32 srm_origin	= SRMDemoConsoleOrigin(3);	// a script: nothing else runs commands on another thread
		Console->Execute		(text);
		SRMDemoConsoleOrigin	(srm_origin);
	}
}

void SrmPureLook()
{
	u64 h						= s_table.Hash();
	char detail[srmpure::kTextCap];
	for (u32 i = 0; i < s_facts; ++i)
	{
		detail[0]				= 0;
		h						= srmpure::CTable::Mix(h, s_fact[i].active(detail, sizeof(detail)) ? 1u : 0u);
		h						= srmpure::CTable::Mix(h, detail);
	}
	if (h != s_hash)
	{
		s_hash					= h;
		++s_serial;
	}
}
