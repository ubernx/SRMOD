#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include "TasEdSaves.h"
#include "TasEdProjects.h"
#include "TasEdJobs.h"
#include "core/TasEdSaveEntry.h"
#include "../ai_space.h"
#include "../game_graph.h"
#include "../alife_space.h"
#include "../xrServer_Objects.h"
#include "../xrMessages.h"
#include "../clsid_game.h"
#include "../Level.h"
#include "../Actor.h"
#include "../../xr_ioconsole.h"
#include "../../TASEditorHost.h"

namespace tased {

namespace {
	const u32			c_max_file_size			= 16 * 1024 * 1024;	// a save is about 1 MB packed
	const u32			c_max_unpacked_size		= 16 * 1024 * 1024;	// and about 4 MB unpacked
	const u32			c_max_name_length		= 100;
	// The fixed old file time of project saves (P11): 2001-01-01 00:00:00 UTC, older than any save of the
	// game, so the stock "last save" choice keeps pointing at the user's own save.
	const u64			c_project_file_time		= 126227808000000000ull;
	const float			c_position_tolerance	= 0.01f;

	struct SCacheEntry { u32 size; u64 time; SSaveInfo info; };
	std::map<std::string, SCacheEntry>			s_cache;

	std::string lower(LPCSTR text)
	{
		std::string result				= text ? text : "";
		for (size_t i = 0; i < result.size(); ++i)
			result[i]					= (char)tolower((unsigned char)result[i]);
		return result;
	}

	bool starts_with_tas(LPCSTR name)
	{
		return name && !strncmp(name, "tas_", 4);
	}

	// A name that stays inside the saves folder: not empty, not too long, no "..", no slash, backslash,
	// colon, control character or other character Windows refuses in a file name.
	bool safe_name(LPCSTR name)
	{
		if (!name || !name[0])
			return false;
		const size_t length				= xr_strlen(name);
		if (length > c_max_name_length || strstr(name, ".."))
			return false;
		for (size_t i = 0; i < length; ++i)
		{
			const unsigned char c		= (unsigned char)name[i];
			if (c < 32 || c == 127 || strchr("/\\:*?\"<>|", c))
				return false;
		}
		return name[length - 1] != '.' && name[length - 1] != ' ';
	}

	void file_path(LPCSTR name, LPCSTR extension, string_path& out)
	{
		string_path						relative;
		_snprintf_s				(relative, sizeof(relative), _TRUNCATE, "%s%s", name, extension);
		FS.update_path					(out, "$game_saves$", relative);
	}

	bool file_stat(LPCSTR path, u32& size, u64& time)
	{
		WIN32_FILE_ATTRIBUTE_DATA		data;
		if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data) || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
			return false;
		size							= data.nFileSizeHigh ? u32(-1) : data.nFileSizeLow;
		time							= (u64(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
		return true;
	}

	u32 unix_seconds(u64 file_time)
	{
		const u64 epoch					= 116444736000000000ull;
		return file_time <= epoch ? 0 : u32((file_time - epoch) / 10000000ull);
	}

	bool set_file_time(LPCSTR path, u64 time)
	{
		HANDLE handle					= CreateFileA(path, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
		if (handle == INVALID_HANDLE_VALUE)
			return false;
		FILETIME						ft;
		ft.dwLowDateTime				= DWORD(time & 0xffffffffull);
		ft.dwHighDateTime				= DWORD(time >> 32);
		const BOOL ok					= SetFileTime(handle, &ft, &ft, &ft);
		CloseHandle						(handle);
		return ok != FALSE;
	}

	// FNV-1a over a file's bytes: the hash SaveBytesHash and SSaveInfo::bytes_hash give.
	unsigned bytes_hash(const xr_vector<u8>& file)
	{
		unsigned						hash = 2166136261u;
		for (size_t i = 0; i < file.size(); ++i)
		{
			hash						^= file[i];
			hash						*= 16777619u;
		}
		return hash;
	}

	bool read_whole(LPCSTR path, u32 size, xr_vector<u8>& out)
	{
		out.clear						();
		FILE* f							= fopen(path, "rb");
		if (!f)
			return false;
		out.resize						(size);
		const size_t got				= size ? fread(&out.front(), 1, size, f) : 0;
		fclose							(f);
		return got == size;
	}

	// LZO1X decompression as lzo1x_decompress does it, with every read checked against the end of the
	// input and every write and back reference against the output (the engine's rtc_decompress checks
	// neither). FALSE for any stream that is not a complete LZO1X stream of exactly out_len bytes.
	bool lzo1x_checked(const u8* in, u32 in_len, u8* out, u32 out_len)
	{
		const u8*		ip				= in;
		const u8* const	ip_end			= in + in_len;
		u8*				op				= out;
		u8* const		op_end			= out + out_len;
		u32				t				= 0;
		u32				dist			= 0;
		u32				len				= 0;
		const u8*		m_pos			= 0;

#define TASED_NEED_IP(n)	if (u32(ip_end - ip) < u32(n)) return false
#define TASED_NEED_OP(n)	if (u32(op_end - op) < u32(n)) return false
#define TASED_LONG_LENGTH(base)															\
		TASED_NEED_IP(1);																\
		while (*ip == 0) { t += 255; ++ip; if (t > out_len) return false; TASED_NEED_IP(1); }	\
		t += (base) + *ip++

		TASED_NEED_IP(1);
		if (*ip > 17)
		{
			t							= u32(*ip++) - 17;
			if (t < 4)
				goto match_next;
			TASED_NEED_OP(t);
			TASED_NEED_IP(t);
			memcpy						(op, ip, t);
			op							+= t;
			ip							+= t;
			goto first_literal_run;
		}
	loop:
		TASED_NEED_IP(1);
		t								= *ip++;
		if (t >= 16)
			goto match;
		if (t == 0)
		{
			TASED_LONG_LENGTH(15);
		}
		TASED_NEED_OP(t + 3);
		TASED_NEED_IP(t + 3);
		memcpy							(op, ip, t + 3);
		op								+= t + 3;
		ip								+= t + 3;
	first_literal_run:
		TASED_NEED_IP(2);
		t								= *ip++;
		if (t >= 16)
		{
			goto match;
		}
		dist							= 1 + 0x0800 + (t >> 2) + (u32(*ip++) << 2);
		if (dist > u32(op - out))
			return false;
		TASED_NEED_OP(3);
		m_pos							= op - dist;
		*op++							= *m_pos++;
		*op++							= *m_pos++;
		*op++							= *m_pos++;
		goto match_done;
	match:
		if (t >= 64)
		{
			TASED_NEED_IP(1);
			dist						= 1 + ((t >> 2) & 7) + (u32(*ip++) << 3);
			len							= (t >> 5) + 1;
		}
		else if (t >= 32)
		{
			t							&= 31;
			if (t == 0)
			{
				TASED_LONG_LENGTH(31);
			}
			TASED_NEED_IP(2);
			dist						= 1 + (ip[0] >> 2) + (u32(ip[1]) << 6);
			ip							+= 2;
			len							= t + 2;
		}
		else if (t >= 16)
		{
			dist						= (t & 8) << 11;
			t							&= 7;
			if (t == 0)
			{
				TASED_LONG_LENGTH(7);
			}
			TASED_NEED_IP(2);
			dist						+= (ip[0] >> 2) + (u32(ip[1]) << 6);
			ip							+= 2;
			if (dist == 0)
				goto eof_found;
			dist						+= 0x4000;
			len							= t + 2;
		}
		else
		{
			TASED_NEED_IP(1);
			dist						= 1 + (t >> 2) + (u32(*ip++) << 2);
			len							= 2;
		}
		if (dist > u32(op - out))
			return false;
		TASED_NEED_OP(len);
		m_pos							= op - dist;
		while (len--)
			*op++						= *m_pos++;
	match_done:
		t								= ip[-2] & 3;
		if (t == 0)
			goto loop;
	match_next:
		TASED_NEED_OP(t);
		TASED_NEED_IP(t + 1);
		while (t--)
			*op++						= *ip++;
		t								= *ip++;
		goto match;
	eof_found:
		return ip == ip_end && op == op_end;

#undef TASED_LONG_LENGTH
#undef TASED_NEED_OP
#undef TASED_NEED_IP
	}

	// A cursor over a byte range that refuses to read past its end.
	struct SCursor
	{
		const u8* p; const u8* end;
		SCursor(const u8* begin, u32 size) : p(begin), end(begin + size) {}
		u32 left() const { return u32(end - p); }
		bool bytes(void* out, u32 n) { if (left() < n) return false; if (out) memcpy(out, p, n); p += n; return true; }
		bool skip(u32 n) { return bytes(0, n); }
		bool u8_(u8& v) { return bytes(&v, 1); }
		bool u16_(u16& v) { return bytes(&v, 2); }
		bool u32_(u32& v) { return bytes(&v, 4); }
		bool u64_(u64& v) { return bytes(&v, 8); }
		bool float_(float& v) { return bytes(&v, 4) && _finite(v); }
		bool vec3(Fvector& v) { return float_(v.x) && float_(v.y) && float_(v.z); }
		bool stringZ(char* out, u32 capacity)
		{
			for (u32 i = 0; i < left(); ++i)
				if (!p[i])
				{
					if (i >= capacity)
						return false;
					memcpy(out, p, i);
					out[i] = 0;
					p += i + 1;
					return true;
				}
			return false;
		}
		bool skipZ()
		{
			for (u32 i = 0; i < left(); ++i)
				if (!p[i])
				{
					p += i + 1;
					return true;
				}
			return false;
		}
	};

	void fail(SSaveInfo& out, LPCSTR format, ...)
	{
		va_list							args;
		va_start						(args, format);
		_vsnprintf_s					(out.problem, sizeof(out.problem), _TRUNCATE, format, args);
		va_end							(args);
		out.valid						= false;
	}

	// The actor's spawn as rule R reads it (core/TasEdSaveEntry.h): graph vertex, o_Position, o_Angle, the client data.
	struct SActorEntry
	{
		SSaveEntryPoint	point;
		const u8*		client;
		u32				client_size;
	};

	// The first object of the object chunk: the actor's spawn packet (CSE_Abstract::Spawn_Write, then
	// CSE_ALifeObject::STATE_Write first in its state) and update packet (CSE_ALifeCreatureAbstract::UPDATE_Write
	// first). Only the layout of this game's SPAWN_VERSION is read. entry: the actor's spawn for rule R.
	bool read_actor(SCursor objects, SSaveInfo& out, u16& graph_id, SActorEntry& entry)
	{
		u32 count = 0;
		u16 size = 0, type = 0, id = 0, parent = 0, flags = 0, version = 0, client_size = 0, state_size = 0;
		if (!objects.u32_(count) || count == 0)
			return fail(out, "the save holds no objects"), false;
		if (!objects.u16_(size) || objects.left() < size)
			return fail(out, "the actor's record is cut off"), false;
		SCursor spawn					(objects.p, size);
		objects.skip					(size);
		string64						section, replace;
		Fvector							angle;
		u8								byte;
		if (!spawn.u16_(type) || type != M_SPAWN || !spawn.stringZ(section, sizeof(section)) || !spawn.stringZ(replace, sizeof(replace)))
			return fail(out, "the first object is not a spawn record"), false;
		if (!pSettings->section_exist(section) || !pSettings->line_exist(section, "class") || pSettings->r_clsid(section, "class") != CLSID_OBJECT_ACTOR)
			return fail(out, "the first object is '%s', not the actor", section), false;
		if (!spawn.u8_(byte) || !spawn.u8_(byte) || !spawn.vec3(out.position) || !spawn.vec3(angle) || !spawn.skip(2)
			|| !spawn.u16_(id) || !spawn.u16_(parent) || !spawn.skip(2) || !spawn.u16_(flags))
			return fail(out, "the actor's spawn record is cut off"), false;
		if (id != 0 || parent != 0xffff)
			return fail(out, "the actor has id %u and parent %u", u32(id), u32(parent)), false;
		if (!(flags & M_SPAWN_VERSION) || !spawn.u16_(version) || version != SPAWN_VERSION)
			return fail(out, "the actor was written by another game version (%u, this game reads %u)", u32(version), u32(SPAWN_VERSION)), false;
		if (!spawn.skip(2) || !spawn.u16_(client_size) || spawn.left() < client_size)
			return fail(out, "the actor's state is cut off"), false;
		entry.client					= spawn.p;
		entry.client_size				= client_size;
		if (!spawn.skip(client_size) || !spawn.skip(2) || !spawn.u16_(state_size)
			|| state_size < 2 + 2 || spawn.left() < u32(state_size - 2) || !spawn.u16_(graph_id))
			return fail(out, "the actor's state is cut off"), false;
		entry.point.gid					= graph_id;
		entry.point.pos[0]				= out.position.x; entry.point.pos[1] = out.position.y; entry.point.pos[2] = out.position.z;
		entry.point.angle[0]			= angle.x; entry.point.angle[1] = angle.y; entry.point.angle[2] = angle.z;

		if (!objects.u16_(size) || objects.left() < size)
			return fail(out, "the actor's update record is cut off"), false;
		SCursor update					(objects.p, size);
		u32								timestamp;
		Fvector							update_position;
		float							model, roll;
		if (!update.u16_(type) || type != M_UPDATE || !update.float_(out.health) || !update.u32_(timestamp) || !update.u8_(byte)
			|| !update.vec3(update_position) || !update.float_(model) || !update.float_(out.yaw) || !update.float_(out.pitch) || !update.float_(roll))
			return fail(out, "the actor's update record is cut off"), false;
		return true;
	}

	// A logic header (xr_logic.save_obj) at the start of a client data: four printable stringZ (ini_filename, section_logic,
	// active_section, gulag_name). TRUE with dead set when it parses; dead: the first, ini_filename, is empty. As
	// tools/sav_probe.py logic_header with shift 0.
	bool logic_header_dead(SCursor data, bool& dead)
	{
		for (int i = 0; i < 4; ++i)
		{
			u32 length				= 0;
			while (length < data.left() && data.p[length])
			{
				if (data.p[length] < 32 || data.p[length] >= 127)
					return false;
				++length;
			}
			if (length >= data.left())
				return false;
			if (i == 0)
				dead				= length == 0;
			data.skip				(length + 1);
		}
		return true;
	}

	// A level_changer's destination (design 2026-12-05-tas-editor-entry-credit, S1), read after its client data: the spawn id,
	// the state size, then its state (xrServer_Object_Base.cpp, xrServer_Objects_ALife.cpp, xrServer_Objects.cpp): CSE_ALifeObject
	// (u16 game vertex, f32 distance, u32 direct control, u32 node, u32 flags, stringZ ini, u32 story id, u32 spawn story id),
	// the shapes (u8 count; per shape u8 type, a 16 byte sphere or a 48 byte box), u8 restrictor type, then u16 next game vertex,
	// u32 next node, the next position, the angles. As the probe scripts read it (cprobe.py). FALSE: it does not read.
	bool read_changer_destination(SCursor state, SSaveEntryPoint& out)
	{
		u16 state_size					= 0;
		u8 shapes						= 0;
		u32 node						= 0;
		if (!state.skip(2) || !state.u16_(state_size) || !state.skip(2 + 4 + 4 + 4 + 4) || !state.skipZ() || !state.skip(4 + 4) || !state.u8_(shapes))
			return false;
		for (u32 i = 0; i < shapes; ++i)
		{
			u8 type						= 0;
			if (!state.u8_(type) || type > 1 || !state.skip(type == 0 ? 16 : 48))
				return false;
		}
		Fvector							pos, angle;
		if (!state.skip(1) || !state.u16_(out.gid) || !state.u32_(node) || !state.vec3(pos) || !state.vec3(angle))
			return false;
		out.pos[0]						= pos.x; out.pos[1] = pos.y; out.pos[2] = pos.z;
		out.angle[0]					= angle.x; out.angle[1] = angle.y; out.angle[2] = angle.z;
		return true;
	}

	// Every record of the object chunk (plan 2026-12-05 tas-editor-hardreload-boot, H1): the spawn packet (CSE_Abstract::
	// Spawn_Write) up to its client data, the update packet skipped. A space_restrictor whose client data starts with an
	// empty logic header is a dead one; only the restrictors whose game vertex is on the actor's level (level_id) count
	// (design 2026-12-05-tas-editor-entry-credit, S7: a raw autosave holds dead restrictors of other levels). Any record that
	// does not read leaves objects_read FALSE and the counts 0. A level_changer whose destination is the actor's spawn
	// (rule R (A), core/TasEdSaveEntry.h) gives out.entry_changer and TRUE in on_destination (only once every record read).
	void walk_objects(SCursor objects, u32 level_id, const SActorEntry& actor, SSaveInfo& out, bool& on_destination)
	{
		on_destination				= false;
		out.objects_read			= false;
		out.object_count			= 0;
		out.restrictors				= 0;
		out.dead_restrictors		= 0;
		out.entry_changer[0]		= 0;
		u32 count					= 0;
		if (!objects.u32_(count))
			return;
		const CGameGraph& graph		= ai().game_graph();
		u32 restrictors				= 0, dead_restrictors = 0;
		string64					changer;
		changer[0]					= 0;
		for (u32 i = 0; i < count; ++i)
		{
			u16 size = 0, type = 0, flags = 0, version = 0, client_size = 0;
			if (!objects.u16_(size) || objects.left() < size)
				return;
			SCursor spawn			(objects.p, size);
			objects.skip			(size);
			if (!objects.u16_(size) || !objects.skip(size))
				return;
			string_path				section, replace;
			if (!spawn.u16_(type) || type != M_SPAWN || !spawn.stringZ(section, sizeof(section)) || !spawn.stringZ(replace, sizeof(replace)))
				return;
			const bool restrictor	= !xr_strcmp(section, "space_restrictor");
			const bool level_changer = !xr_strcmp(section, "level_changer");
			if (!restrictor && !level_changer)
				continue;
			// game id, RP, position, angle, respawn time, id, parent, phantom; flags, the spawn version, the script version
			if (!spawn.skip(1 + 1 + 12 + 12 + 2 + 2 + 2 + 2) || !spawn.u16_(flags) || ((flags & M_SPAWN_VERSION) && !spawn.u16_(version))
				|| !spawn.skip(2) || !spawn.u16_(client_size) || spawn.left() < client_size)
				return;
			SCursor client			(spawn.p, client_size);
			spawn.skip				(client_size);
			if (level_changer)
			{
				SSaveEntryPoint		destination;
				if (!changer[0] && read_changer_destination(spawn, destination) && SaveEntryOnDestination(destination, actor.point))
					strncpy_s		(changer, sizeof(changer), replace[0] ? replace : "?", _TRUNCATE);
				continue;
			}
			// The restrictor's game vertex: the first field of its state, after the spawn id and the state size. One that does
			// not read is not on the actor's level.
			SCursor state			= spawn;
			u16 gid					= 0;
			if (!state.skip(2 + 2) || !state.u16_(gid) || !graph.valid_vertex_id(gid) || graph.vertex(gid)->level_id() != level_id)
				continue;
			++restrictors;
			bool dead				= false;
			if (logic_header_dead(client, dead) && dead)
				++dead_restrictors;
		}
		out.objects_read			= true;
		out.object_count			= count;
		out.restrictors				= restrictors;
		out.dead_restrictors		= dead_restrictors;
		on_destination				= changer[0] != 0;
		strcpy_s					(out.entry_changer, sizeof(out.entry_changer), changer);
	}

	void parse(const xr_vector<u8>& file, SSaveInfo& out)
	{
		if (file.size() < 8)
			return fail(out, "the file is too short (%u bytes)", u32(file.size()));
		u32 unpacked					= 0;
		memcpy							(&unpacked, &file.front(), 4);
		if (unpacked < 16 || unpacked > c_max_unpacked_size)
			return fail(out, "the file says it unpacks to %u bytes", unpacked);
		xr_vector<u8>					data;
		data.resize						(unpacked);
		if (!lzo1x_checked(&file.front() + 4, u32(file.size() - 4), &data.front(), unpacked))
			return fail(out, "the packed data is damaged");

		SCursor							all(&data.front(), unpacked);
		bool have_header = false, have_time = false, have_objects = false;
		SCursor							objects(0, 0);
		while (all.left())
		{
			u32 id = 0, size = 0;
			if (!all.u32_(id) || !all.u32_(size))
				return fail(out, "a chunk header is cut off");
			if (size > all.left())
				return fail(out, "chunk %u is %u bytes long, only %u are left", id & 0x7fffffff, size, all.left());
			SCursor chunk				(all.p, size);
			all.skip					(size);
			if (id & 0x80000000)
				continue;
			if (id == ALIFE_CHUNK_DATA && !have_header)
			{
				u32 version				= 0;
				if (!chunk.u32_(version))
					return fail(out, "the ALife header is cut off");
				if (version != ALIFE_VERSION)
					return fail(out, "ALife version %u, this game reads %u", version, u32(ALIFE_VERSION));
				have_header				= true;
			}
			else if (id == GAME_TIME_CHUNK_DATA && !have_time)
			{
				if (!chunk.u64_(out.game_time))
					return fail(out, "the game time is cut off");
				have_time				= true;
			}
			else if (id == OBJECT_CHUNK_DATA && !have_objects)
			{
				objects					= chunk;
				have_objects			= true;
			}
		}
		if (!have_header)
			return fail(out, "the ALife header is missing");
		if (!have_time)
			return fail(out, "the game time is missing");
		if (!have_objects)
			return fail(out, "the objects are missing");
		u16 graph_id					= 0;
		SActorEntry						actor;
		ZeroMemory						(&actor, sizeof(actor));
		if (!read_actor(objects, out, graph_id, actor))
			return;
		const CGameGraph& graph			= ai().game_graph();
		if (!graph.valid_vertex_id(graph_id))
			return fail(out, "the actor's game vertex %u is not in the game graph", u32(graph_id));
		out.level_id					= graph.vertex(graph_id)->level_id();
		GameGraph::LEVEL_MAP::const_iterator I = graph.header().levels().find(GameGraph::_LEVEL_ID(out.level_id));
		if (I == graph.header().levels().end())
			return fail(out, "level %u is not in the game graph", out.level_id);
		strcpy_s						(out.level_name, sizeof(out.level_name), *(*I).second.name());
		bool on_destination				= false;
		walk_objects					(objects, out.level_id, actor, out, on_destination);
		// Rule R (design 2026-12-05-tas-editor-entry-credit, S1): the changer's destination and the binder's level before.
		char binder[64];
		SaveEntryBinderLevel			(actor.client, actor.client_size, binder);
		strcpy_s						(out.binder_level, sizeof(out.binder_level), binder);
		out.level_change_entry			= SaveEntryIsLevelChange(on_destination, out.binder_level, out.level_name);
		out.valid						= true;
		out.problem[0]					= 0;
	}

	void reset(SSaveInfo& out, LPCSTR name)
	{
		ZeroMemory						(&out, sizeof(out));
		strcpy_s						(out.name, sizeof(out.name), lower(name).substr(0, sizeof(out.name) - 1).c_str());
		out.is_project_save				= starts_with_tas(out.name);
		out.refused_source				= SaveNameIsRefused(out.name);
	}

	bool user_save_target(LPCSTR target, string256& out_error)
	{
		if (!safe_name(target))
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "'%s' is not a save name", target ? target : "");
			return false;
		}
		if (!starts_with_tas(target))
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "the editor writes only saves whose names start with tas_, not '%s'", target);
			return false;
		}
		return true;
	}
}

bool SaveExists(LPCSTR name)
{
	if (!safe_name(name))
		return false;
	string_path						path;
	file_path						(name, SAVE_EXTENSION, path);
	u32 size = 0; u64 time = 0;
	return file_stat				(path, size, time);
}

bool SaveRead(LPCSTR name, SSaveInfo& out)
{
	reset							(out, name);
	if (!safe_name(name))
	{
		fail						(out, "'%s' is not a save name", name ? name : "");
		return false;
	}
	string_path						path;
	file_path						(out.name, SAVE_EXTENSION, path);
	u32 size = 0; u64 time = 0;
	if (!file_stat(path, size, time))
	{
		fail						(out, "the file does not exist");
		return false;
	}
	out.file_size					= size;
	out.file_time					= unix_seconds(time);
	const std::string key			= out.name;
	std::map<std::string, SCacheEntry>::const_iterator I = s_cache.find(key);
	if (I != s_cache.end() && (*I).second.size == size && (*I).second.time == time)
	{
		out							= (*I).second.info;
		return out.valid;
	}
	xr_vector<u8>					file;
	if (size > c_max_file_size)
		fail						(out, "the file is too large (%u bytes)", size);
	else if (!read_whole(path, size, file))
		fail						(out, "the file cannot be read");
	else
	{
		parse						(file, out);
		out.hashed					= true;
		out.bytes_hash				= bytes_hash(file);
	}
	SCacheEntry&					entry = s_cache[key];
	entry.size						= size;
	entry.time						= time;
	entry.info						= out;
	return out.valid;
}

bool SaveBytesHash(LPCSTR name, unsigned& out_hash)
{
	out_hash						= 0;
	if (!safe_name(name))
		return false;
	string_path						path;
	file_path						(name, SAVE_EXTENSION, path);
	u32 size = 0; u64 time = 0;
	if (!file_stat(path, size, time) || size > c_max_file_size)
		return false;
	xr_vector<u8>					file;
	if (!read_whole(path, size, file))
		return false;
	out_hash						= bytes_hash(file);
	return true;
}

void SaveForget(LPCSTR name)
{
	s_cache.erase					(lower(name));
}

void SaveRescan()
{
	FS_Path* saves					= FS.get_path("$game_saves$");
	if (saves)
		saves->m_Flags.set			(FS_Path::flNeedRescan, TRUE);
	FS.rescan_pathes				();
}

void SaveList(xr_vector<SSaveInfo>& out, bool include_project_saves)
{
	out.clear						();
	SaveRescan						();
	string_path						pattern;
	FS.update_path					(pattern, "$game_saves$", "*" SAVE_EXTENSION);
	xr_vector<std::string>			names;
	WIN32_FIND_DATAA				found;
	HANDLE find						= FindFirstFileA(pattern, &found);
	if (find != INVALID_HANDLE_VALUE)
	{
		do
		{
			if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				continue;
			std::string file		= lower(found.cFileName);
			const size_t ext		= xr_strlen(SAVE_EXTENSION);
			if (file.size() <= ext || file.compare(file.size() - ext, ext, SAVE_EXTENSION))
				continue;
			names.push_back			(file.substr(0, file.size() - ext));
		}
		while (FindNextFileA(find, &found));
		FindClose					(find);
	}
	std::sort						(names.begin(), names.end());
	std::vector<std::string>		named;
	bool named_read					= false;
	for (u32 i = 0; i < names.size(); ++i)
	{
		if (!include_project_saves && starts_with_tas(names[i].c_str()))
			continue;
		// A session's private boot save (plan 2026-12-05 tas-editor-hardreload-boot, H4); a script file that names such a
		// save (a project save made before boot saves existed) keeps it listed.
		if (SaveIsBootName(names[i].c_str()))
		{
			if (!named_read)
			{
				ProjectNamedSaves	(named);
				named_read			= true;
			}
			if (std::find(named.begin(), named.end(), names[i]) == named.end())
				continue;
		}
		SSaveInfo					info;
		SaveRead					(names[i].c_str(), info);
		out.push_back				(info);
	}
}

namespace {
	// The identity of a file on its volume: the same file under any of its names (the long name, the
	// short 8.3 name, a hard link) gives the same identity.
	struct SFileId { DWORD volume, high, low; };

	bool file_id(LPCSTR path, SFileId& out)
	{
		HANDLE handle					= CreateFileA(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, 0);
		if (handle == INVALID_HANDLE_VALUE)
			return false;
		BY_HANDLE_FILE_INFORMATION		info;
		const BOOL ok					= GetFileInformationByHandle(handle, &info);
		CloseHandle						(handle);
		if (!ok)
			return false;
		out.volume						= info.dwVolumeSerialNumber;
		out.high						= info.nFileIndexHigh;
		out.low							= info.nFileIndexLow;
		return true;
	}
}

// The quicksave and the autosave are refused by name and by file: the name a save is given may spell
// the same file otherwise (its short 8.3 name, which a volume with short names keeps, or a hard link),
// so a save that exists is compared with those two files by its identity on the volume.
bool SaveNameIsRefused(LPCSTR name)
{
	const std::string key			= lower(name);
	const std::string user			= lower(Core.UserName);
	const std::string refused[2]	= { user + "_quicksave", user + "_autosave" };
	if (key == refused[0] || key == refused[1])
		return true;
	if (!safe_name(name))
		return false;
	string_path						path;
	file_path						(key.c_str(), SAVE_EXTENSION, path);
	SFileId							id;
	if (!file_id(path, id))
		return false;
	for (int i = 0; i < 2; ++i)
	{
		string_path					other;
		file_path					(refused[i].c_str(), SAVE_EXTENSION, other);
		SFileId						other_id;
		if (file_id(other, other_id) && other_id.volume == id.volume && other_id.high == id.high && other_id.low == id.low)
			return true;
	}
	return false;
}

void SaveRefusedSentence(LPCSTR name, string256& out)
{
	_snprintf_s				(out, sizeof(out), _TRUNCATE, "save '%s' cannot be used (quicksave and autosave are refused)", name ? name : "");
}

// A new project save's name (P2) is free on the disk and in every script file that can name a save
// (ProjectNamedSaves): a script whose save is missing keeps its name, so that a new project never gets
// a save that another script already names.
void SaveMakeProjectName(LPCSTR script_key, string128& out)
{
	std::string base				= "tas_";
	for (const char* c = script_key ? script_key : ""; *c; ++c)
	{
		const char l				= (char)tolower((unsigned char)*c);
		base						+= ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9') || l == '_') ? l : '_';
	}
	if (base.size() > 60)
		base.resize					(60);
	// A session's boot save is tas_hr_<key> or tas_sr_<key> (SaveMakeBootName): a project save never takes that form.
	if (SaveIsBootName(base.c_str()))
		base						= "tas_p_" + base.substr(4);
	if (base.size() > 60)
		base.resize					(60);
	std::vector<std::string>		named;
	ProjectNamedSaves				(named);
	std::string name				= base;
	for (u32 n = 2; SaveExists(name.c_str()) || std::find(named.begin(), named.end(), name) != named.end(); ++n)
	{
		string16					suffix;
		_snprintf_s			(suffix, sizeof(suffix), _TRUNCATE, "_%u", n);
		name						= base.substr(0, 60 - xr_strlen(suffix)) + suffix;
	}
	strcpy_s						(out, sizeof(out), name.c_str());
}

bool SaveIsBootName(LPCSTR name)
{
	return name && (!_strnicmp(name, c_boot_prefix_hard, 7) || !_strnicmp(name, c_boot_prefix_soft, 7));
}

// The private dead save of a level_hardreload session (plan 2026-12-05 tas-editor-hardreload-boot, H2, H4), or with the prefix
// tas_sr_ the private live save of a level_reload session (design 2026-12-06-tas-editor-softreload-boot, S7): written and
// deleted by its session only. It is never a name a script file names: a project's own save is never overwritten.
void SaveMakeBootName(LPCSTR script_key, string128& out, LPCSTR prefix)
{
	std::string base				= prefix ? prefix : c_boot_prefix_hard;
	for (const char* c = script_key ? script_key : ""; *c; ++c)
	{
		const char l				= (char)tolower((unsigned char)*c);
		base						+= ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9') || l == '_') ? l : '_';
	}
	if (base.size() > 60)
		base.resize					(60);
	std::vector<std::string>		named;
	ProjectNamedSaves				(named);
	std::string name				= base;
	for (u32 n = 2; std::find(named.begin(), named.end(), name) != named.end(); ++n)
	{
		string16					suffix;
		_snprintf_s			(suffix, sizeof(suffix), _TRUNCATE, "_%u", n);
		name						= base.substr(0, 60 - xr_strlen(suffix)) + suffix;
	}
	strcpy_s						(out, sizeof(out), name.c_str());
}

namespace {
	// The picture of a saved game is written frames after the engine's "save" (CMainMenu::Screenshot
	// keeps one name and writes it on a frame of the main menu, which in a running game can be much later):
	// what becomes of it is decided when it appears (SavesOnFrame). The menu keeps one name, so the
	// picture of the last save is the only one that can still come.
	// The picture is followed for 10 s of frames at most (the controller's ruling of fix round 2 of Task 21),
	// and not once its save is copied over or deleted: a picture the engine writes later belongs to nothing.
	enum EPictureAction { ePictureNone = 0, ePictureKeep, ePictureDelete, ePictureMove };
	struct SPicture { std::string name; std::string to; EPictureAction action; bool had; u32 size; u64 time; u32 waited_ms; };
	SPicture						s_picture	= { std::string(), std::string(), ePictureNone, false, 0, 0, 0 };
	const u32						c_picture_wait_ms	= 10000;

	void follow_picture(const std::string& name, EPictureAction action, const std::string& to)
	{
		s_picture.name				= name;
		s_picture.to				= to;
		s_picture.action			= action;
		s_picture.waited_ms			= 0;
		// A file of that name before the picture comes (left by an earlier run) is not the picture.
		string_path					path;
		file_path					(name.c_str(), ".dds", path);
		s_picture.had				= file_stat(path, s_picture.size, s_picture.time);
	}

	// The save <key> (lower case) was copied over or deleted: a picture still to come for it is not followed.
	// A picture that is to be removed when it comes (its save failed) stays armed when that name is deleted
	// (it then removes a picture of no save), but not once a copy is written under that name: the copy's
	// own picture must not be taken for the engine's.
	void unfollow_picture(const std::string& key, LPCSTR what, bool copied)
	{
		SPicture& p					= s_picture;
		if (p.action == ePictureNone || (p.action == ePictureDelete && !copied) || (p.action == ePictureMove ? p.to : p.name) != key)
			return;
		Msg							("[tas_editor] the picture of save '%s' is not followed any more: save '%s' was %s", p.name.c_str(), key.c_str(), what);
		p.action					= ePictureNone;
	}

	// Removes a file of the saves folder that may be read-only (a temporary file of a failed copy).
	void remove_file(LPCSTR path)
	{
		SetFileAttributesA			(path, FILE_ATTRIBUTE_NORMAL);
		DeleteFileA					(path);
	}
}

bool FilesSameBytes(LPCSTR a, LPCSTR b)
{
	u32 size_a = 0, size_b = 0; u64 time = 0;
	if (!file_stat(a, size_a, time) || !file_stat(b, size_b, time) || size_a != size_b)
		return false;
	FILE* fa						= fopen(a, "rb");
	FILE* fb						= fa ? fopen(b, "rb") : NULL;
	bool same						= fa && fb;
	static char						piece_a[65536], piece_b[65536];
	while (same)
	{
		const size_t read_a			= fread(piece_a, 1, sizeof(piece_a), fa);
		const size_t read_b			= fread(piece_b, 1, sizeof(piece_b), fb);
		same						= read_a == read_b && !memcmp(piece_a, piece_b, read_a) && !ferror(fa) && !ferror(fb);
		if (read_a < sizeof(piece_a))
			break;
	}
	if (fa)
		fclose						(fa);
	if (fb)
		fclose						(fb);
	return same;
}

void SavesOnFrame()
{
	SPicture& p						= s_picture;
	if (p.action == ePictureNone)
		return;
	string_path						from;
	file_path						(p.name.c_str(), ".dds", from);
	u32 size = 0; u64 time = 0;
	if (!file_stat(from, size, time) || (p.had && size == p.size && time == p.time))
	{
		p.waited_ms					+= Device.dwTimeDelta;
		if (p.waited_ms >= c_picture_wait_ms)
		{
			Msg						("[tas_editor] the picture of save '%s' is not followed any more: it did not come within %u s", p.name.c_str(), c_picture_wait_ms / 1000);
			p.action				= ePictureNone;
		}
		return;
	}
	if (p.action == ePictureDelete)
		DeleteFileA					(from);
	else if (p.action == ePictureMove)
	{
		string_path					to;
		file_path					(p.to.c_str(), ".dds", to);
		if (!MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			Msg						("[tas_editor] error: the picture of save '%s' cannot be moved to '%s' (error %u)", p.name.c_str(), p.to.c_str(), u32(GetLastError()));
			DeleteFileA				(from);
		}
	}
	p.action						= ePictureNone;
}

// A copy goes to temporary names beside the target first ("<target>.sav.tas_tmp", which no listing
// takes for a save), is read back against its source, and only then replaces the target by a rename:
// a copy that fails part way (a full disk, a read error, the picture) leaves the save that was there,
// and a copy under a new name leaves nothing. The old picture is moved aside ("<target>.dds.tas_old") and
// the new one renamed before the save; when the save's rename then fails, the old picture goes back, so
// that the old save keeps its own picture.
bool SaveCopy(LPCSTR source, LPCSTR target, string256& out_error, bool engine_written)
{
	out_error[0]					= 0;
	if (!user_save_target(target, out_error))
		return false;
	if (!safe_name(source))
	{
		_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "'%s' is not a save name", source ? source : "");
		return false;
	}
	if (!lower(source).compare(lower(target)))
	{
		strcpy_s					(out_error, sizeof(out_error), "a save cannot be copied onto itself");
		return false;
	}
	// The quicksave and the autosave are never the source of a project's save (spec 10.2, P16). The test
	// is here, in the copy itself, so that no caller can leave it out. Only a start-state job of a reload type
	// passes engine_written: its source is the file the engine just wrote, copied aside before.
	if (!engine_written && SaveNameIsRefused(source))
	{
		SaveRefusedSentence			(source, out_error);
		return false;
	}
	SSaveInfo						info;
	if (!SaveRead(source, info))
	{
		_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "save '%s' cannot be used: %s", source, info.problem);
		return false;
	}
	const std::string to			= lower(target);
	string_path from_sav, from_dds, to_sav, to_dds, tmp_sav, tmp_dds, old_dds;
	file_path						(info.name, SAVE_EXTENSION, from_sav);
	file_path						(info.name, ".dds", from_dds);
	file_path						(to.c_str(), SAVE_EXTENSION, to_sav);
	file_path						(to.c_str(), ".dds", to_dds);
	file_path						(to.c_str(), SAVE_EXTENSION ".tas_tmp", tmp_sav);
	file_path						(to.c_str(), ".dds.tas_tmp", tmp_dds);
	file_path						(to.c_str(), ".dds.tas_old", old_dds);
	remove_file						(tmp_sav);
	remove_file						(tmp_dds);
	// An old picture an earlier copy could not put back goes back first when its place is free. When its
	// place is taken it stays where it is, never written over: a copy that would have to move the target's
	// picture aside then fails before it moves anything. It is deleted only once a copy has replaced the
	// save it belongs to (below).
	if (GetFileAttributesA(old_dds) != INVALID_FILE_ATTRIBUTES && GetFileAttributesA(to_dds) == INVALID_FILE_ATTRIBUTES)
		MoveFileExA					(old_dds, to_dds, MOVEFILE_WRITE_THROUGH);
	const bool old_left				= GetFileAttributesA(old_dds) != INVALID_FILE_ATTRIBUTES;
	const bool old_save				= GetFileAttributesA(to_sav) != INVALID_FILE_ATTRIBUTES;
	u32 size = 0; u64 time = 0;
	const bool picture				= file_stat(from_dds, size, time) != FALSE;
	const bool old_picture			= file_stat(to_dds, size, time) != FALSE;
	bool old_aside					= false, new_placed = false;
	// Both temporary files get the fixed time right after their copy (CopyFile keeps the source's time).
	if (!CopyFileA(from_sav, tmp_sav, FALSE))
		_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "cannot copy save '%s' to '%s' (error %u)", source, to.c_str(), u32(GetLastError()));
	else if (!set_file_time(tmp_sav, c_project_file_time))
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot set the file time of save '%s' (error %u)", to.c_str(), u32(GetLastError()));
	else if (!FilesSameBytes(from_sav, tmp_sav))
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "the copy of save '%s' to '%s' does not read back as its source", source, to.c_str());
	else if (picture && !CopyFileA(from_dds, tmp_dds, FALSE))
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot copy the picture of save '%s' to '%s' (error %u)", source, to.c_str(), u32(GetLastError()));
	else if (picture && !set_file_time(tmp_dds, c_project_file_time))
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot set the file time of the picture of save '%s' (error %u)", to.c_str(), u32(GetLastError()));
	// A read-only old picture is not replaced (a rename would get past the attribute): the copy fails as a
	// replacing move over it would.
	else if (picture && old_picture && (GetFileAttributesA(to_dds) & FILE_ATTRIBUTE_READONLY))
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot copy the picture of save '%s' to '%s' (error %u)", source, to.c_str(), u32(ERROR_ACCESS_DENIED));
	else if (picture && old_picture && old_left)
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot copy the picture of save '%s' to '%s': an earlier copy left its old picture as %s.dds.tas_old (put it back or delete it)", source, to.c_str(), to.c_str());
	else if (picture && old_picture && !(old_aside = !!MoveFileExA(to_dds, old_dds, MOVEFILE_WRITE_THROUGH)))
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot copy the picture of save '%s' to '%s' (error %u)", source, to.c_str(), u32(GetLastError()));
	else if (picture && !(new_placed = !!MoveFileExA(tmp_dds, to_dds, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)))
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot copy the picture of save '%s' to '%s' (error %u)", source, to.c_str(), u32(GetLastError()));
	else if (!MoveFileExA(tmp_sav, to_sav, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot copy save '%s' to '%s' (error %u)", source, to.c_str(), u32(GetLastError()));
	else if (!picture)
		DeleteFileA					(to_dds);		// the old picture belongs to the save replaced
	// A failure after the old picture was moved aside puts it back over the new one: the old save keeps its
	// picture. A new picture placed where there was none goes again. An old picture that cannot be put
	// back stays aside under its temporary name, never deleted.
	bool old_kept_aside				= false;
	if (out_error[0] && old_aside && !MoveFileExA(old_dds, to_dds, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		old_kept_aside				= true;
		Msg							("[tas_editor] error: the picture of save '%s' cannot be put back (error %u): it lies aside as %s.dds.tas_old", to.c_str(), u32(GetLastError()), to.c_str());
	}
	else if (out_error[0] && !old_aside && new_placed)
		remove_file					(to_dds);
	remove_file						(tmp_sav);
	remove_file						(tmp_dds);
	// An old picture an earlier copy left aside belongs to a save of the target's name that was there
	// before: once this copy has replaced that save, the picture belongs to no save and goes. While the
	// save it belongs to may still be there (this copy failed), it stays.
	if (!old_kept_aside && (!old_left || (!out_error[0] && old_save)))
		remove_file					(old_dds);
	// The target's cached reading belongs to the file just replaced: a copy of the same size has the
	// same fixed time, so the cache key alone would not tell them apart.
	SaveForget						(to.c_str());
	SaveRescan						();
	if (out_error[0])
		return false;
	unfollow_picture				(to, "copied over", true);
	SSaveInfo						check;
	if (!SaveRead(to.c_str(), check))
	{
		_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "the copy '%s' cannot be read: %s", to.c_str(), check.problem);
		return false;
	}
	return true;
}

namespace {
	// IPureClient sends the actor's state to the server entity only once per second (net_HasBandwidth);
	// clearing the time of the last update lets the save's own ClientSend through. The member is
	// protected; a class derived from CLevel may name it.
	class CLevelNetClock : public CLevel
	{
	public:
		static void Clear(CLevel& level) { u32 IPureClient::* member = &CLevelNetClock::net_Time_LastUpdate; level.*member = 0; }
	};

	const char* const				c_new_save_name		= "tas_editor_new_save";   // the engine's first name for a save that replaces another
}

// The engine writes a save in place. Over a save that exists (a project's save, tas_editor_save_game)
// it writes another name first, which then replaces the save by a rename once it read back right: a
// save that fails leaves the old one. A save that fails after the engine wrote is removed again, with
// its picture when that comes (SavesOnFrame).
bool SaveCurrentGameAs(LPCSTR target, string256& out_error)
{
	out_error[0]					= 0;
	if (!user_save_target(target, out_error))
		return false;
	// A start-state job is the one caller that saves while it holds the game (TasEdJobs.h).
	if (g_tas_editor_session && !JobSaving())
	{
		strcpy_s					(out_error, sizeof(out_error), "nothing saves the game while an editing session is open");
		return false;
	}
	if (!g_pGameLevel || !g_actor || !Actor()->g_Alive() || !ai().get_alife())
	{
		strcpy_s					(out_error, sizeof(out_error), "no game with a living actor is running");
		return false;
	}
	const std::string to			= lower(target);
	std::string written				= to;
	if (SaveExists(to.c_str()))
	{
		written						= c_new_save_name;
		for (u32 n = 2; SaveExists(written.c_str()) || written == to; ++n)
		{
			string32				name;
			_snprintf_s				(name, sizeof(name), _TRUNCATE, "%s_%u", c_new_save_name, n);
			written					= name;
		}
	}
	const Fvector position			= Actor()->Position();
	CLevelNetClock::Clear			(Level());
	string256						command;
	_snprintf_s				(command, sizeof(command), _TRUNCATE, "save %s", written.c_str());
	Console->Execute				(command);
	string_path written_sav, to_sav;
	file_path						(written.c_str(), SAVE_EXTENSION, written_sav);
	file_path						(to.c_str(), SAVE_EXTENSION, to_sav);
	SaveForget						(written.c_str());
	u32 size = 0; u64 time = 0;
	if (!file_stat(written_sav, size, time))
	{
		SaveRescan					();
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "the game did not write the save '%s'", to.c_str());
		follow_picture				(written, ePictureDelete, "");
		return false;
	}
	SSaveInfo						check;
	if (!set_file_time(written_sav, c_project_file_time))
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot set the file time of save '%s' (error %u)", to.c_str(), u32(GetLastError()));
	else if (!SaveRead(written.c_str(), check))
		_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "the save '%s' cannot be read back: %s", to.c_str(), check.problem);
	else if (check.position.distance_to(position) > c_position_tolerance)
		_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "the save '%s' holds the actor at %.3f %.3f %.3f, the actor stands at %.3f %.3f %.3f", to.c_str(),
									check.position.x, check.position.y, check.position.z, position.x, position.y, position.z);
	else if (written != to && !MoveFileExA(written_sav, to_sav, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "the save '%s' cannot replace the one there (error %u)", to.c_str(), u32(GetLastError()));
	if (out_error[0])
	{
		// What the engine wrote goes again: the save, and the picture when it comes.
		DeleteFileA					(written_sav);
		follow_picture				(written, ePictureDelete, "");
	}
	else
		follow_picture				(written, written != to ? ePictureMove : ePictureKeep, to);
	SaveForget						(written.c_str());
	SaveForget						(to.c_str());
	SaveRescan						();
	return !out_error[0];
}

// A session's private dead or live save (SaveMakeBootName, plan 2026-12-05 tas-editor-hardreload-boot, H4) gets a project save's fixed
// old file time (P11): the main menu's "last save" (the newest .sav) never takes it. Its picture is removed when it comes.
bool SaveMakePrivate(LPCSTR name)
{
	const std::string key			= lower(name);
	string_path						sav;
	file_path						(key.c_str(), SAVE_EXTENSION, sav);
	follow_picture					(key, ePictureDelete, "");
	const bool ok					= set_file_time(sav, c_project_file_time);
	SaveForget						(key.c_str());
	SaveRescan						();
	return ok;
}

// A copy of a save's .sav under <name><suffix> (or <name><suffix>_2 .. _99 when that exists): a save replaced under a
// script is kept that way. Nothing that exists is replaced; the picture is not copied.
bool SaveKeepAside(LPCSTR name, LPCSTR suffix, string128& out_kept, string256& out_error)
{
	out_kept[0]						= 0;
	if (!safe_name(name) || !suffix)
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "save '%s' cannot be kept aside", name ? name : "");
		return false;
	}
	string_path						from;
	file_path						(name, SAVE_EXTENSION, from);
	for (int n = 1; n < 100; ++n)
	{
		string128					kept;
		if (n == 1)
			_snprintf_s			(kept, sizeof(kept), _TRUNCATE, "%s%s", name, suffix);
		else
			_snprintf_s			(kept, sizeof(kept), _TRUNCATE, "%s%s_%d", name, suffix, n);
		string_path					to;
		file_path					(kept, SAVE_EXTENSION, to);
		if (GetFileAttributesA(to) != INVALID_FILE_ATTRIBUTES)
			continue;
		if (!CopyFileA(from, to, TRUE))
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "save '%s' cannot be kept as '%s' (error %u)", name, kept, u32(GetLastError()));
			return false;
		}
		strcpy_s					(out_kept, sizeof(out_kept), kept);
		SaveRescan					();
		return true;
	}
	_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "save '%s' cannot be kept aside: every name is taken", name);
	return false;
}

// The picture goes only with its save: a save that cannot be deleted keeps it. A picture the engine
// is still to write for this save is not followed any more (it belongs to nothing).
bool SaveDelete(LPCSTR name, string256& out_error)
{
	out_error[0]					= 0;
	if (!user_save_target(name, out_error))
		return false;
	const std::string key			= lower(name);
	string_path sav, dds;
	file_path						(key.c_str(), SAVE_EXTENSION, sav);
	file_path						(key.c_str(), ".dds", dds);
	bool ok							= true;
	if (!DeleteFileA(sav) && GetLastError() != ERROR_FILE_NOT_FOUND)
	{
		_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "cannot delete save '%s' (error %u)", key.c_str(), u32(GetLastError()));
		ok							= false;
	}
	if (ok)
	{
		DeleteFileA					(dds);
		unfollow_picture			(key, "deleted", false);
	}
	SaveForget						(key.c_str());
	SaveRescan						();
	return ok;
}

}
