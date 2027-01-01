// The console side of the demo player (design G.1, J): the harness commands
// srm_demos_test_open, _seek, _view, _hud, _front, _segments and _gamma, and the guards of the engine's commands that would meet an open demo. Part of
// SrmGameUnitPlay.cpp.

#include "SrmSession.h"
#include "SrmPlayRender.h"
#include "../../../XR_IOConsole.h"
#include "../../../xr_ioc_cmd.h"
#include "../../saved_game_wrapper.h"

namespace srmd { namespace play { namespace console_detail {

// Commands of the engine while a demo is open (G.1). quit and disconnect need no guard: the session closes with the
// KERNEL:disconnect that both send. KERNEL:start ends the process over a loaded level, so start and load close the demo
// first; load names a save as in a running game, which a demo is not, so it becomes the start of a game from that save.
// save has no game to write.
enum EGuard { eGuardStart, eGuardLoad, eGuardSave };

// Takes the place of a registered command and hands everything on while no demo is open.
class CCC_Guard : public IConsole_Command
{
public:
	CCC_Guard(IConsole_Command* inner, EGuard kind) : IConsole_Command(inner->Name()), m_inner(inner), m_kind(kind)
	{
		// The console reads these two of the registered command. They are protected, so they are read through a pointer to
		// member of this class.
		bEmptyArgsHandled	= inner->*&CCC_Guard::bEmptyArgsHandled;
		bLowerCaseArgs		= inner->*&CCC_Guard::bLowerCaseArgs;
	}
	virtual void Execute(LPCSTR args)
	{
		if (Session().Owns())
		{
			if (m_kind == eGuardSave)
			{
				Msg("! %s: a demo is open, there is no game to save", Name());
				return;
			}
			if (m_kind == eGuardLoad)
			{
				string_path save;
				save[0] = 0;
				if (args)
					sscanf(args, "%259s", save);
				if (!save[0] || !CSavedGameWrapper::saved_game_exist(save))
				{
					Msg("! %s: no such save: '%s'", Name(), save);
					return;
				}
				string1024 start;
				_snprintf_s(start, _TRUNCATE, "start server(%s/single/alife/load) client(localhost)", save);
				Console->Execute(start);		// comes back here as eGuardStart
				return;
			}
			Session().Close("a game is started");
		}
		m_inner->Execute	(args);
	}
	virtual void Status(TStatus& S)	{ m_inner->Status(S); }
	virtual void Info(TInfo& I)		{ m_inner->Info(I); }
	virtual void Save(IWriter* F)	{ m_inner->Save(F); }

private:
	IConsole_Command*	m_inner;
	EGuard				m_kind;
};

class CCC_TestCommand : public IConsole_Command
{
public:
	CCC_TestCommand(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	virtual void Save(IWriter*)		{}
	virtual void Info(TInfo& I)		{ strcpy_s(I, "for the test harness"); }
};

// srm_demos_test_open <name> | _unsaved\<name>     opens a demo and plays it
// srm_demos_test_open <drive>:\<path>               the same for any file
//                                                  without an argument: closes it
class CCC_TestOpen : public CCC_TestCommand
{
public:
	CCC_TestOpen(LPCSTR name) : CCC_TestCommand(name) {}
	virtual void Execute(LPCSTR args)
	{
		if (!args || !args[0])
		{
			Session().Close("by command");
			return;
		}
		GuardCommands();
		if (!strchr(args, ':'))
		{
			Session().Open(args);
			return;
		}
		wchar_t path[512];
		string_path name;
		_splitpath_s(args, NULL, 0, NULL, 0, name, sizeof(name), NULL, 0);
		if (MultiByteToWideChar(CP_ACP, 0, args, -1, path, sizeof(path) / sizeof(path[0])))
			Session().OpenPath(path, name);
	}
};

// srm_demos_test_seek <ms> [speed [until]]  goes there; speed: 1 plays as recorded, 0 stands, below 0 plays backwards (the speed
//                                      stays without it); until: play stands exactly at that millisecond
//                                      without an argument: two lines with the state
class CCC_TestSeek : public CCC_TestCommand
{
public:
	CCC_TestSeek(LPCSTR name) : CCC_TestCommand(name) {}
	virtual void Execute(LPCSTR args)
	{
		u32 ms = 0, until = 0;
		float speed = 0.f;
		const int n = args ? sscanf(args, "%u %f %u", &ms, &speed, &until) : 0;
		if (n < 1)
		{
			Session().Report();
			return;
		}
		if (!Session().Owns())
		{
			Msg("! %s: no demo is open", cName);
			return;
		}
		Session().Seek(u64(ms) * 1000);
		if (n > 1)
			Session().SetSpeed(speed);
		if (n > 2)
			Session().PlayTo(u64(until) * 1000, speed);
	}
};

// srm_demos_test_view 3                                    the recorded camera
// srm_demos_test_view 1 [<x> <y> <z> [<yaw> <pitch> [<fov>]]]   the free camera, where it was or there (degrees)
class CCC_TestView : public CCC_TestCommand
{
public:
	CCC_TestView(LPCSTR name) : CCC_TestCommand(name) {}
	virtual void Execute(LPCSTR args)
	{
		int view = 0;
		Fvector p;
		p.set(0.f, 0.f, 0.f);
		float yaw = 0.f, pitch = 0.f, fov = 0.f;
		const int n = args ? sscanf(args, "%d %f %f %f %f %f %f", &view, &p.x, &p.y, &p.z, &yaw, &pitch, &fov) : 0;
		if (!Session().Owns() || n < 1 || (view != eViewFree && view != eViewRecorded) || n == 2 || n == 3 || n == 5)
		{
			Msg("! %s: 1 [x y z [yaw pitch [fov]]] (free) or 3 (recorded), with an open demo", cName);
			return;
		}
		Session().SetView(view);
		if (n < 4)
			return;
		SFreeCamera c	= Session().Free();
		c.position		= p;
		if (n >= 6)
		{
			c.yaw		= yaw;
			c.pitch		= pitch;
		}
		if (n >= 7)
			c.fov		= fov;
		Session().SetFree(c);
	}
};

// srm_demos_test_hud <mask>            the 2D groups over the world (hexadecimal, bit n: group n)
class CCC_TestHud : public CCC_TestCommand
{
public:
	CCC_TestHud(LPCSTR name) : CCC_TestCommand(name) {}
	virtual void Execute(LPCSTR args)
	{
		u32 mask = 0;
		if (!args || 1 != sscanf(args, "%x", &mask) || !Session().Owns())
			Msg("! %s: a mask, with an open demo", cName);
		else
			Session().SetHud(mask);
	}
};

// srm_demos_test_overlay                the timer, speedometer, position and crosshair of the picture drawn last
class CCC_TestOverlay : public CCC_TestCommand
{
public:
	CCC_TestOverlay(LPCSTR name) : CCC_TestCommand(name) {}
	virtual void Execute(LPCSTR)
	{
		if (!Session().Owns())
			Msg("! %s: no demo is open", cName);
		else
			Session().ReportOverlay();
	}
};

// A host in front of the session, as the editor and a render job have one: every call goes through it.
class CFront : public ISrmFrameHost
{
public:
	u32 planned, shown, rendered;

	CFront() : planned(0), shown(0), rendered(0) {}
	virtual void PlanFrame(SSrmFramePlan& plan)
	{
		++planned;
		Session().PlanFrame(plan);
	}
	virtual BOOL BeginShow(SSrmRenderCamera& camera)
	{
		const BOOL show = Session().BeginShow(camera);
		shown += show ? 1 : 0;
		return show;
	}
	virtual void AfterRender()
	{
		++rendered;
		Session().AfterRender();
	}
};
CFront s_front;

// srm_demos_test_front 1 | 0           puts it in front, with ResetForJob, or takes it away; without an argument: its counts
class CCC_TestFront : public CCC_TestCommand
{
public:
	CCC_TestFront(LPCSTR name) : CCC_TestCommand(name) {}
	virtual void Execute(LPCSTR args)
	{
		if (args && args[0])
		{
			Session().SetFront(args[0] == '1' ? &s_front : NULL);
			if (args[0] == '1' && Session().Owns())
				Session().ResetForJob(Session().Time());
		}
		Msg("srm_demos_test: front=%d planned=%u shown=%u rendered=%u", g_srm_frame_host == &s_front ? 1 : 0, s_front.planned, s_front.shown,
			s_front.rendered);
	}
};

// srm_demos_test_segments [<file ms> ...]   the segments of the open demo in demo time and in file time, then the demo time
//                                           of each file time given. The two differ for a take of a TAS run (lockstep): the
//                                           harness reads segments and project times from the file and seeks in demo time.
class CCC_TestSegments : public CCC_TestCommand
{
public:
	CCC_TestSegments(LPCSTR name) : CCC_TestCommand(name) {}
	virtual void Execute(LPCSTR args)
	{
		if (!Session().Owns())
		{
			Msg("! %s: no demo is open", cName);
			return;
		}
		ISrmDemoReader& reader = Session().Reader();
		const u32 count = reader.SegmentCount();
		for (u32 i = 0; i < count; ++i)
		{
			SSrmSegment s;
			reader.Segment(i, s);
			Msg("srm_demos_test: segment=%u kind=%u t0=%u t1=%u file_t0=%u file_t1=%u level=%s", i, s.kind, u32(s.t0_us / 1000), u32(s.t1_us / 1000),
				u32(reader.FileUs(s.t0_us) / 1000), u32(reader.FileUs(s.t1_us) / 1000), s.level[0] ? s.level : "-");
		}
		for (LPCSTR at = args ? args : ""; *at;)
		{
			char* end = NULL;
			const unsigned long ms = strtoul(at, &end, 10);
			if (end == at)
				break;
			Msg("srm_demos_test: file=%u demo_us=%I64u", u32(ms), reader.PacedUs(u64(ms) * 1000));
			at = end;
		}
		Msg("srm_demos_test: segments=%u", count);
	}
};

// srm_demos_test_bones: SrmTestBones.cpp
class CCC_TestBones : public CCC_TestCommand
{
public:
	CCC_TestBones(LPCSTR name) : CCC_TestCommand(name) {}
	virtual void Execute(LPCSTR args)	{ TestBonesCommand(args ? args : ""); }
};

// srm_demos_test_gamma <gamma> <brightness> <contrast>   render jobs with the gamma "as recorded" take these (SrmPlayRender.h)
// srm_demos_test_gamma off                               the recorded ones again
class CCC_TestGamma : public CCC_TestCommand
{
public:
	CCC_TestGamma(LPCSTR name) : CCC_TestCommand(name) {}
	virtual void Execute(LPCSTR args)
	{
		float g = 0.f, b = 0.f, c = 0.f;
		if (args && !_stricmp(args, "off"))
		{
			RenderTestGamma(false, 1.f, 1.f, 1.f);
			Msg("srm_demos_test: test gamma off");
		}
		else if (args && sscanf(args, "%f %f %f", &g, &b, &c) == 3 && g > 0.f && b > 0.f && c > 0.f)
		{
			RenderTestGamma(true, g, b, c);
			Msg("srm_demos_test: test gamma %g %g %g", g, b, c);
		}
		else
			Msg("! %s: <gamma> <brightness> <contrast>, or off", cName);
	}
};

}	// namespace console_detail

// At the first demo, when every command of the engine is registered; before that the console is as it always was. They
// stay for the rest of the process and are never freed, as the console holds them.
void GuardCommands()
{
	using namespace console_detail;
	static bool s_done = false;
	if (s_done)
		return;
	s_done = true;
	static const struct { LPCSTR name; EGuard kind; } guards[] =
		{ { "start", eGuardStart }, { "load", eGuardLoad }, { "save", eGuardSave }, { "quicksave", eGuardSave } };
	for (u32 i = 0; i < sizeof(guards) / sizeof(guards[0]); ++i)
	{
		CConsole::vecCMD_IT it = Console->Commands.find(guards[i].name);
		if (it != Console->Commands.end())
			it->second = xr_new<CCC_Guard>(it->second, guards[i].kind);
	}
}

// Called by SRMEdRegisterCommands (ed/SrmEdConsole.cpp).
void PlayRegisterCommands()
{
	using namespace console_detail;
	RenderRegisterCommands();
	if (!SRMTestFlag())
		return;
	CMD1(CCC_TestOpen,	"srm_demos_test_open");
	CMD1(CCC_TestSeek,	"srm_demos_test_seek");
	CMD1(CCC_TestView,	"srm_demos_test_view");
	CMD1(CCC_TestHud,	"srm_demos_test_hud");
	CMD1(CCC_TestOverlay,	"srm_demos_test_overlay");
	CMD1(CCC_TestFront,	"srm_demos_test_front");
	CMD1(CCC_TestBones,	"srm_demos_test_bones");
	CMD1(CCC_TestSegments,	"srm_demos_test_segments");
	CMD1(CCC_TestGamma,	"srm_demos_test_gamma");
}

}}
