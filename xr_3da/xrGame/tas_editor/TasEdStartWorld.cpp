#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdStartWorld.h"
#include "core/TasEdStartWorld.h"
#include "../Level.h"
#include "../Actor.h"
#include "../Inventory.h"
#include "../ActorCondition.h"
#include "../xrServer.h"
#include "../xrServer_Objects.h"
#include "../PhysicsShell.h"
#include "../PhysicsShellHolder.h"
#include "../PHShell.h"
#include "../TasEventLog.h"
#include "../../xr_ioconsole.h"
#include "../../xr_ioc_cmd.h"
#include <map>

// The start world of a level script (plan 2026-12-03-tas-loot-live-vs-true, W1, W2): read-only, see TasEdStartWorld.h.

namespace tased {
	void StateCaptureShell	(CPHShell& shell, xr_vector<u8>& out);			// TasEdSavestatePhysObjects.cpp
	void StateCaptureShellFlags(CPHShell& shell, xr_vector<u8>& out, xr_vector<u32>& flag_offsets);	// TasEdSavestatePhysObjects.cpp
}

int g_tas_test_shell_flag = 0;		// tas_test_shell_flag (TasEdStartWorld.h)

namespace {
	void clear_object(STASStartObject& o)
	{
		ZeroMemory					(&o, sizeof(o));
	}

	// P: the bytes of CSE_PHSkeleton::STATE_Write, called qualified (the virtual call would write the most derived class's
	// state: death time, killer, money, brain state), on the server entity ALife holds: it keeps the loaded saved bones
	// until the next game save (the client's copy loses them at its spawn, PHSkeleton.cpp:242-260).
	bool pose_hash(CSE_Abstract* entity, u32& out)
	{
		CSE_PHSkeleton* skeleton	= entity ? smart_cast<CSE_PHSkeleton*>(entity) : 0;
		if (!skeleton || !skeleton->_flags.test(CSE_PHSkeleton::flSavedData))
			return false;
		NET_Packet					packet;
		packet.w_begin				(0);
		skeleton->CSE_PHSkeleton::STATE_Write(packet);
		if (packet.B.count <= 2)
			return false;
		unsigned hash				= 0;
		if (!tased::StartPoseHash(packet.B.data + 2, packet.B.count - 2, hash))
			return false;
		out							= hash;
		return true;
	}

	// S: the hash the physics dump prints as state= (TasEdPhysics.cpp, dump_ragdoll): FNV-1a of the shell state bytes, with
	// one exception: an auto-disable flag the game never set (a byte above 1) is hashed as clear and counted in unset
	// (tased::StartShellHash, plan 2026-12-05 section 10). tas_test_shell_flag writes into the flags of this reader's copy
	// of an asleep shell only; the game's memory is never written.
	bool shell_hash(CObject* object, u32& out, unsigned& unset)
	{
		unset						= 0;
		CPhysicsShellHolder* holder	= smart_cast<CPhysicsShellHolder*>(object);
		CPhysicsShell* shell		= holder ? holder->PPhysicsShell() : 0;
		CPHShell* ph				= shell ? dynamic_cast<CPHShell*>(shell) : 0;
		if (!ph)
			return false;
		xr_vector<u8>				state;
		xr_vector<u32>				flags;
		tased::StateCaptureShellFlags(*ph, state, flags);
		if (g_tas_test_shell_flag && !ph->CPHObject::is_active())
		{
			u32 written				= 0;
			for (u32 i = 0; i < (u32)flags.size(); ++i)
				if (flags[i] < (u32)state.size())
				{
					state[flags[i]]	= (u8)g_tas_test_shell_flag;
					++written;
				}
			Msg						("[tas_test] shell flag: %s: %u flags of the reader's copy set to %02X",
				*object->cName() ? *object->cName() : "", written, (unsigned)(u8)g_tas_test_shell_flag);
		}
		out							= tased::StartShellHash(state.empty() ? 0 : &state[0], state.size(),
			flags.empty() ? 0 : &flags[0], flags.size(), unset);
		return true;
	}

	CSE_Abstract* server_entity(CObject* object)
	{
		if (!object || !Level().Server)
			return 0;
		return Level().Server->ID_to_entity(object->ID());
	}

	void read_object(CObject* object, CSE_Abstract* entity, STASStartObject& o)
	{
		o.id						= object->ID();
		o.found						= true;
		o.runtime					= entity->m_tSpawnID == ALife::_SPAWN_ID(-1);
		u32 hash					= 0;
		o.has_pose					= pose_hash(entity, hash);
		o.pose						= o.has_pose ? hash : 0;
		string16					cls;
		CLSID2TEXT					(object->CLS_ID, cls);
		cls[8]						= 0;
		for (int i = 7; i >= 0 && cls[i] == ' '; --i)
			cls[i]					= 0;
		strncpy_s					(o.cls, sizeof(o.cls), cls, _TRUNCATE);
		unsigned unset				= 0;
		o.has_shell					= tased::StartShellClassComparable(o.cls) && shell_hash(object, hash, unset);
		o.shell						= o.has_shell ? hash : 0;
		o.shell_unset				= o.has_shell ? unset : 0;
	}

	// The online objects with a server entity by name, and how many share each name.
	void name_counts(std::map<std::string, u32>& out)
	{
		const u32 objects			= Level().Objects.o_count();
		for (u32 i = 0; i < objects; ++i)
		{
			CObject* object			= Level().Objects.o_get_by_iterator(i);
			if (object && !object->getDestroy() && server_entity(object))
				++out[*object->cName() ? *object->cName() : ""];
		}
	}

	bool console_status(LPCSTR name, std::string& out)
	{
		out.clear					();
		if (!Console)
			return false;
		CConsole::vecCMD_IT it		= Console->Commands.find(name);
		if (it == Console->Commands.end())
			return false;
		IConsole_Command::TStatus	status;
		it->second->Status			(status);
		out							= status;
		return true;
	}

	void read_actor(STASStartActor& actor)
	{
		ZeroMemory					(&actor, sizeof(actor));
		CActor* a					= g_actor;
		if (!a)
			return;
		const CInventory& inv		= a->inventory();
		actor.valid					= true;
		actor.weight				= inv.TotalWeight();
		actor.items					= (unsigned)inv.m_all.size();
		actor.inv_hash				= TasEventInventoryHash(inv);
		actor.power					= a->conditions().GetPower();
	}
}

void TasStartWorldEnvValues(std::vector<std::pair<std::string, std::string> >& out)
{
	out.clear						();
	const std::vector<std::string>& names	= tased::StartEnvNames();
	for (size_t i = 0; i < names.size(); ++i)
	{
		std::string					value;
		if (names[i] == "ui_aspect")
		{
			string32				text;
			sprintf_s				(text, sizeof(text), "%.4f", Device.dwHeight ? float(Device.dwWidth) / float(Device.dwHeight) : 0.f);
			value					= text;
		}
		else if (!console_status(names[i].c_str(), value))
			value					= "-";
		out.push_back				(std::make_pair(names[i], value));
	}
}

bool TasStartWorldRead(const char* const* names, unsigned count, STASStartObject* out, STASStartActor& actor, char* env, unsigned env_size)
{
	for (unsigned k = 0; k < count; ++k)
	{
		clear_object				(out[k]);
		if (names[k])
			strncpy_s				(out[k].name, sizeof(out[k].name), names[k], _TRUNCATE);
	}
	ZeroMemory						(&actor, sizeof(actor));
	if (env && env_size)
		env[0]						= 0;
	if (!g_pGameLevel)
		return false;
	std::map<std::string, u32>		counts;
	name_counts						(counts);
	const u32 objects				= Level().Objects.o_count();
	for (unsigned k = 0; k < count; ++k)
	{
		if (!names[k] || !names[k][0])
			continue;
		for (u32 i = 0; i < objects; ++i)
		{
			CObject* object			= Level().Objects.o_get_by_iterator(i);
			CSE_Abstract* entity	= object && !object->getDestroy() ? server_entity(object) : 0;
			if (!entity || xr_strcmp(*object->cName(), names[k]))
				continue;
			read_object				(object, entity, out[k]);
			out[k].duplicate		= counts[names[k]] > 1;
			break;
		}
	}
	read_actor						(actor);
	if (env && env_size)
	{
		std::vector<std::pair<std::string, std::string> >	values;
		TasStartWorldEnvValues		(values);
		strncpy_s					(env, env_size, tased::FormatStartEnv(values).c_str(), _TRUNCATE);
	}
	return true;
}

void TasStartWorldCapture(std::vector<STASStartObject>& out)
{
	out.clear						();
	if (!g_pGameLevel)
		return;
	std::map<std::string, u32>		counts;
	name_counts						(counts);
	const u32 objects				= Level().Objects.o_count();
	for (u32 i = 0; i < objects; ++i)
	{
		CObject* object				= Level().Objects.o_get_by_iterator(i);
		CSE_Abstract* entity		= object && !object->getDestroy() ? server_entity(object) : 0;
		if (!entity)
			continue;
		STASStartObject				o;
		clear_object				(o);
		strncpy_s					(o.name, sizeof(o.name), *object->cName() ? *object->cName() : "", _TRUNCATE);
		read_object					(object, entity, o);
		o.duplicate					= counts[o.name] > 1;
		out.push_back				(o);
	}
}

// The engine's start check (TASReplayer.cpp, W2) reaches the reader through this IGame_Level virtual.
bool CLevel::tas_start_world_read(const char* const* names, unsigned count, STASStartObject* out, STASStartActor& actor, char* env, unsigned env_size)
{
	return TasStartWorldRead			(names, count, out, actor, env, env_size);
}

// The engine's run check (TASTrace.cpp, plan R) reads the actor's E1 fields after every record of an armed true run, the
// same values CSession::OnSample stores in a sample (SSample weight, items, belt, inv_hash, bag).
bool CLevel::tas_run_extra_read(float& weight, unsigned& items, unsigned& belt, unsigned& inv_hash, unsigned& bag)
{
	CActor* a							= g_actor;
	if (!a)
		return false;
	const CInventory& inv				= a->inventory();
	weight								= inv.TotalWeight();
	items								= (unsigned)inv.m_all.size();
	belt								= (unsigned)inv.m_belt.size();
	inv_hash							= TasEventInventoryHash(inv);
	bag									= TasEventBagHash(inv);
	return true;
}
