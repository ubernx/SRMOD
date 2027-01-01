#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995).
#pragma warning(disable: 4995)
#include <algorithm>
#include "TasEdArrivals.h"
#include "../SpawnFile.h"
#include "../../../xrNetServer/net_utils.h"
#include "../ai_space.h"
#include "../game_graph.h"
#include "../xrMessages.h"
#include "../xrServer_Objects.h"
#include "../xrServer_Objects_ALife.h"
#include "../xrServer_Space.h"
#include "../../xrLevel.h"
#include "../../x_ray.h"

namespace tased {

namespace {

	const char* const	c_log_prefix	= "[tas_editor]";
	const char* const	c_changer		= "level_changer";

	// Every arrival point of the spawn file, read on the first ArrivalList call of the process.
	bool				s_read			= false;
	xr_vector<SArrival>	s_arrivals;

	// Copies text of any content into a fixed buffer, always terminated.
	void copy_bounded(char* target, size_t size, LPCSTR text)
	{
		strncpy			(target, text ? text : "", size - 1);
		target[size - 1]	= 0;
	}

	// The name of the level a game vertex lies on, or 0 when the vertex or its level is unknown.
	LPCSTR vertex_level(u32 vertex)
	{
		const CGameGraph&	graph = ai().game_graph();
		if (!graph.valid_vertex_id(vertex))
			return		0;
		const GameGraph::LEVEL_MAP&	levels = graph.header().levels();
		GameGraph::LEVEL_MAP::const_iterator	it = levels.find(graph.vertex(GameGraph::_GRAPH_ID(vertex))->level_id());
		return			it == levels.end() ? 0 : *it->second.name();
	}

	// Turns one level changer's spawn packet into an arrival point. FALSE when the packet does not
	// make a level changer or its vertices are not in the game graph.
	bool read_changer(const xr_spawn::SSpawnPacket& source, SArrival& out)
	{
		// The engine's reader trusts the packet: it copies the object's name into a buffer of 256 bytes
		// and the client data by the size the packet gives, without a bound, and asserts on a state size
		// of 2 or less. A packet whose fields and sizes do not lie inside it is never handed to it: that
		// changer is skipped with a log line (a spawn file that is cut short or damaged gives no arrival
		// points, never a crash).
		string256			why;
		if (!xr_spawn::CheckSpawnPacketLayout(source.data, source.size, M_SPAWN_VERSION, SPAWN_VERSION, 256, why, sizeof(why)))
		{
			Msg				("%s arrivals: a level changer's spawn packet is skipped: %s", c_log_prefix, why);
			return			false;
		}
		NET_Packet			packet;
		ZeroMemory			(packet.B.data, sizeof(packet.B.data));
		CopyMemory			(packet.B.data, source.data, source.size);
		packet.B.count		= source.size;
		packet.r_pos		= 0;

		CSE_Abstract*		entity = F_entity_Create(c_changer);
		if (!entity)
			return			false;
		entity->Spawn_Read	(packet);
		CSE_ALifeLevelChanger*	changer = smart_cast<CSE_ALifeLevelChanger*>(entity);
		bool				ok = false;
		// A reader that went past the packet's end read bytes that are not the changer's.
		// The point goes into M_CHANGE_LEVEL as read (TasEdJobs.cpp): it must be numbers.
		if (changer && packet.r_pos <= packet.B.count && _valid(changer->m_tNextPosition) && _valid(changer->m_tAngles)) {
			LPCSTR			to = vertex_level(changer->m_tNextGraphID);
			LPCSTR			from = vertex_level(changer->m_tGraphID);
			if (to) {
				copy_bounded	(out.level_name, sizeof(out.level_name), to);
				copy_bounded	(out.from_level, sizeof(out.from_level), from ? from : "");
				copy_bounded	(out.changer_name, sizeof(out.changer_name), changer->name_replace());
				out.game_vertex	= changer->m_tNextGraphID;
				out.level_vertex	= changer->m_dwNextNodeID;
				out.position	= changer->m_tNextPosition;
				out.angles		= changer->m_tAngles;
				out.silent		= !!changer->m_bSilentMode;
				ok				= true;
			}
		}
		F_entity_Destroy	(entity);
		return				ok;
	}

	// The stable order of the list (plan 3 Task 5): destination level, source level, changer name,
	// position. Changers of one level can share a name, so a list index is what names an arrival.
	bool arrival_before(const SArrival& a, const SArrival& b)
	{
		int					c = _stricmp(a.level_name, b.level_name);
		if (!c)				c = _stricmp(a.from_level, b.from_level);
		if (!c)				c = xr_strcmp(a.changer_name, b.changer_name);
		if (c)				return c < 0;
		if (a.position.x != b.position.x)	return a.position.x < b.position.x;
		if (a.position.y != b.position.y)	return a.position.y < b.position.y;
		return				a.position.z < b.position.z;
	}

	// Reads $game_spawn$\all.spawn once. Any problem leaves the list empty and logs one line.
	void read_spawn_file()
	{
		s_read				= true;
		CTimer				timer;
		timer.Start			();

		string_path			file_name;
		if (!FS.exist(file_name, "$game_spawn$", "all", ".spawn")) {
			Msg				("%s arrivals: no spawn file $game_spawn$\\all.spawn", c_log_prefix);
			return;
		}
		IReader*			reader = FS.r_open(file_name);
		if (!reader) {
			Msg				("%s arrivals: cannot open %s", c_log_prefix, file_name);
			return;
		}

		std::vector<xr_spawn::SSpawnPacket>	found;
		string256			reason;
		unsigned			oversized = 0;
		const xrGUID&		graph_guid = ai().game_graph().header().guid();
		if (!xr_spawn::ScanSpawnFile(reader->pointer(), size_t(reader->length()), XRAI_CURRENT_VERSION, (const unsigned char*)&graph_guid,
			M_SPAWN, c_changer, NET_PacketSizeLimit, found, reason, sizeof(reason), &oversized)) {
			Msg				("%s arrivals: %s is unusable: %s", c_log_prefix, file_name, reason);
			FS.r_close		(reader);
			return;
		}

		u32					skipped = oversized;
		for (u32 i = 0; i < found.size(); ++i) {
			SArrival		a;
			if (read_changer(found[i], a))
				s_arrivals.push_back(a);
			else
				++skipped;
		}
		std::sort			(s_arrivals.begin(), s_arrivals.end(), arrival_before);
		const u32			size = u32(reader->length());
		FS.r_close			(reader);
		Msg					("%s arrivals: read %s bytes=%u changers=%u skipped=%u ms=%.1f", c_log_prefix, file_name, size,
			u32(found.size()) + oversized, skipped, timer.GetElapsed_sec() * 1000.f);
	}
}

void LevelList(xr_vector<SLevelInfo>& out)
{
	out.clear();
	const GameGraph::LEVEL_MAP&	levels = ai().game_graph().header().levels();
	GameGraph::LEVEL_MAP::const_iterator	it = levels.begin(), end = levels.end();
	for (; it != end; ++it) {
		SLevelInfo		info;
		copy_bounded	(info.name, sizeof(info.name), *it->second.name());
		info.id			= u32(it->second.id());
		info.present_on_disk	= pApp && pApp->Level_ID(info.name) >= 0;
		out.push_back	(info);
	}
}

void ArrivalList(LPCSTR level_name, xr_vector<SArrival>& out)
{
	out.clear();
	if (!s_read)
		read_spawn_file();
	if (!level_name)
		return;
	for (u32 i = 0; i < s_arrivals.size(); ++i)
		if (!_stricmp(s_arrivals[i].level_name, level_name))
			out.push_back(s_arrivals[i]);
}

}
