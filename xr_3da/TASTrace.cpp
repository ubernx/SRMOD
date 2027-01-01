#include "stdafx.h"
#pragma hdrstop

#include <float.h>
#include <xmmintrin.h>

#include "TASTrace.h"
#include "TASLockstep.h"
#include "TASReplayer.h"
#include "TASReplayerEditor.h"

// TASReplayer.cpp: hands a record to the editor's observer.
void TASEdNotifySample(const STASTraceRecord& record);
#include "GameFont.h"
#include "device.h"
#include "IGame_Level.h"
#include "xr_object.h"
#include "xrGame\clsid_game.h"
#ifndef THROW
#define THROW(expr) VERIFY(expr)
#endif
#include "xrGame\entity_alive.h"
#include "xrGame/tas_editor/core/TasEdRunCheck.h"

namespace
{
	IWriter*	s_writer	= 0;
	string64	s_name		= "";
	u32			s_records	= 0;
	u32			s_hash		= 2166136261u;
	string64	s_armed		= "";
	u64			s_start_tick	= 0;
	u64			s_start_steps	= 0;
	u32			s_start_time	= 0;

	// The run check's in-memory hash (TASRunHashBegin): the origin is the first record, as CPath::Hash takes sample 0.
	bool				s_run_on		= false;
	bool				s_run_origin	= false;
	u32					s_run_limit		= 0;		// records [0, limit) are hashed; one more sets s_run_state.over
	STASTraceRecord		s_run_first;
	tased::CRunHasher	s_run_hasher;
	STASRunHashState	s_run_state;

	u32 float_bits(float f)
	{
		u32 bits;
		CopyMemory(&bits, &f, sizeof(bits));
		return bits;
	}

	u32 hash_line(u32 hash, LPCSTR line)
	{
		for (const unsigned char* p = (const unsigned char*)line; *p; ++p) {
			hash ^= *p;
			hash *= 16777619u;
		}
		return hash;
	}

	void write_header(IWriter& writer, const STASTraceHeader& header, u64 start_tick, u64 start_steps, u32 start_time)
	{
		string256 line;
		writer.w_string("# tas_trace v1");
		sprintf_s(line, sizeof(line), "# build %s", header.build);
		writer.w_string(line);
		sprintf_s(line, sizeof(line), "# fixed_step %08X", header.fixed_step_bits);
		writer.w_string(line);
		sprintf_s(line, sizeof(line), "# ph_iterations %d", header.ph_iterations);
		writer.w_string(line);
		sprintf_s(line, sizeof(line), "# lockstep %d", header.lockstep);
		writer.w_string(line);
		sprintf_s(line, sizeof(line), "# flags mtPhysics=%d mtNetwork=%d crows_disabled=%d",
			header.mt_physics, header.mt_network, header.crows_disabled);
		writer.w_string(line);
		sprintf_s(line, sizeof(line), "# fpu %08X sse %08X", header.fpu, header.sse);
		writer.w_string(line);
		sprintf_s(line, sizeof(line), "# bindings %08X", header.bindings);
		writer.w_string(line);
		sprintf_s(line, sizeof(line), "# start_tick %I64u start_steps %I64u", start_tick, start_steps);
		writer.w_string(line);
		sprintf_s(line, sizeof(line), "# start_time %u", start_time);
		writer.w_string(line);
	}

	void format_record(LPSTR line, u32 size, const STASTraceRecord& r, u64 start_tick, u64 start_steps, u32 start_time)
	{
		sprintf_s(line, size,
			"%I64u %I64u %u %08X %08X %08X %08X %08X %08X %08X %08X %u %u %d",
			r.tick - start_tick, r.steps - start_steps, r.time_ms - start_time,
			float_bits(r.pos[0]), float_bits(r.pos[1]), float_bits(r.pos[2]),
			float_bits(r.vel[0]), float_bits(r.vel[1]), float_bits(r.vel[2]),
			float_bits(r.yaw), float_bits(r.pitch),
			r.mstate, r.mstate_wishful, r.airborne);
	}

	CEntityAlive* get_actor()
	{
		if (!g_pGameLevel || !g_pGameLevel->bReady)
			return 0;

		CObject* entity = g_pGameLevel->CurrentEntity();
		if (entity && entity->CLS_ID == CLSID_OBJECT_ACTOR)
			return static_cast<CEntityAlive*>(static_cast<CGameObject*>(entity));

		entity = g_pGameLevel->CurrentViewEntity();
		if (entity && entity->CLS_ID == CLSID_OBJECT_ACTOR)
			return static_cast<CEntityAlive*>(static_cast<CGameObject*>(entity));

		return 0;
	}

	u64 current_tick()
	{
		return g_tas_lockstep ? g_tas_tick : 0;
	}

	u64 current_steps()
	{
		return g_pGameLevel ? g_pGameLevel->tas_physics_steps() : 0;
	}

	bool valid_name(LPCSTR name)
	{
		if (!name || !name[0]) {
			Msg("[tas_trace] no trace name given");
			return false;
		}
		if (xr_strlen(name) >= sizeof(s_name)) {
			Msg("[tas_trace] name too long (max 63 chars)");
			return false;
		}
		if (strchr(name, '\\') || strchr(name, '/') || strchr(name, ':') || strstr(name, "..")) {
			Msg("[tas_trace] invalid name '%s': must not contain \\ / : or ..", name);
			return false;
		}
		return true;
	}
}

void TASTraceArm(LPCSTR name)
{
	// The editor records what it needs through its observer; no trace during a session.
	if (TASEdSessionActive()) {
		Msg("[tas_trace] not armed: an editor session is open (tas_editor_export_trace writes the session's path)");
		FlushLog();
		return;
	}
	if (!valid_name(name))
		return;
	strcpy_s(s_armed, sizeof(s_armed), name);
	if (TASReplayerIsRunning()) {
		TASTraceBeginArmed();
		return;
	}
	Msg("[tas_trace] armed %s: recording starts with the next script", name);
}

void TASTraceBeginArmed()
{
	if (!s_armed[0])
		return;
	string64 name;
	strcpy_s(name, sizeof(name), s_armed);
	s_armed[0] = 0;
	TASTraceBegin(name);
}

BOOL TASTraceArmed()
{
	return s_armed[0] ? TRUE : FALSE;
}

void TASTraceDisarm()
{
	s_armed[0] = 0;
}

void TASTraceBegin(LPCSTR name)
{
	if (TASEdSessionActive())
		return;
	if (s_writer)
		TASTraceEnd();
	if (!valid_name(name))
		return;

	string_path file_name;
	sprintf_s(file_name, sizeof(file_name), "tas_trace_%s.txt", name);
	s_writer = FS.w_open("$logs$", file_name);
	if (!s_writer) {
		Msg("[tas_trace] cannot open %s", file_name);
		return;
	}

	strcpy_s(s_name, sizeof(s_name), name);
	s_records	= 0;
	s_hash		= 2166136261u;
	s_start_tick	= current_tick();
	s_start_steps	= current_steps();
	s_start_time	= Device.dwTimeGlobal;

	STASTraceHeader header;
	TASTraceSnapshotHeader(header);
	write_header(*s_writer, header, s_start_tick, s_start_steps, s_start_time);

	Msg("[tas_trace] started %s", file_name);
}

void TASTraceSnapshotHeader(STASTraceHeader& out)
{
	ZeroMemory(&out, sizeof(out));
	const BOOL level	= g_pGameLevel != 0;
	sprintf_s(out.build, sizeof(out.build), "%s %s", __DATE__, __TIME__);
	out.fixed_step_bits	= float_bits(level ? g_pGameLevel->tas_physics_fixed_step() : 0.f);
	out.ph_iterations	= level ? g_pGameLevel->tas_physics_iterations() : 0;
	out.lockstep		= g_tas_lockstep;
	out.mt_physics		= psDeviceFlags.test(mtPhysics) ? 1 : 0;
	out.mt_network		= psDeviceFlags.test(mtNetwork) ? 1 : 0;
	out.crows_disabled	= psDeviceFlags.test(rsDisableObjectsAsCrows) ? 1 : 0;
	// The low six bits of MXCSR are sticky exception status flags, not settings: they show
	// what was computed before the trace began and must not make two headers differ.
	out.fpu				= u32(_control87(0, 0));
	out.sse				= u32(_mm_getcsr()) & ~u32(0x3F);
	out.bindings		= level ? g_pGameLevel->tas_key_bindings_hash() : 0;
}

BOOL TASTraceBuildRecord(STASTraceRecord& out)
{
	CEntityAlive* actor = get_actor();
	if (!actor)
		return FALSE;

	if (TASLockstepActive()) {
		if (!TASLockstepAdvancedThisFrame())
			return FALSE;
	} else if (Device.Paused()) {
		return FALSE;
	}

	Fvector velocity;
	actor->PHGetLinearVell(velocity);
	const Fvector& pos = actor->Position();

	out.tick			= current_tick();
	out.steps			= current_steps();
	out.time_ms			= Device.dwTimeGlobal;
	out.pos[0]			= pos.x;
	out.pos[1]			= pos.y;
	out.pos[2]			= pos.z;
	out.vel[0]			= velocity.x;
	out.vel[1]			= velocity.y;
	out.vel[2]			= velocity.z;
	out.yaw				= actor->get_camera_yaw();
	out.pitch			= actor->get_camera_pitch();
	out.mstate			= actor->get_mstate();
	out.mstate_wishful	= actor->get_mstate_wishful();
	out.airborne		= actor->get_physics_airborne() ? 1 : 0;
	return TRUE;
}

BOOL TASTraceWriteFile(LPCSTR name, const STASTraceHeader& header, const STASTraceRecord* records, u32 count)
{
	if (!valid_name(name) || (count && !records))
		return FALSE;

	string_path file_name;
	sprintf_s(file_name, sizeof(file_name), "tas_trace_%s.txt", name);
	IWriter* writer = FS.w_open("$logs$", file_name);
	if (!writer) {
		Msg("[tas_trace] cannot open %s", file_name);
		return FALSE;
	}

	const u64 start_tick	= count ? records[0].tick : 0;
	const u64 start_steps	= count ? records[0].steps : 0;
	const u32 start_time	= count ? records[0].time_ms : 0;
	write_header(*writer, header, start_tick, start_steps, start_time);

	u32 hash = 2166136261u;
	string512 line;
	for (u32 i = 0; i < count; ++i) {
		format_record(line, sizeof(line), records[i], start_tick, start_steps, start_time);
		hash = hash_line(hash, line);
		writer->w_string(line);
	}
	sprintf_s(line, sizeof(line), "# end records=%u hash=%08X", count, hash);
	writer->w_string(line);
	FS.w_close(writer);
	return TRUE;
}

void TASTraceEnd()
{
	if (!s_writer)
		return;

	string128 line;
	sprintf_s(line, sizeof(line), "# end records=%u hash=%08X", s_records, s_hash);
	s_writer->w_string(line);
	FS.w_close(s_writer);
	s_writer = 0;
	Msg("[tas_trace] stopped %s: %u records, hash %08X", s_name, s_records, s_hash);
}

BOOL TASTraceActive()
{
	return s_writer != 0;
}

u32 TASTraceHash()
{
	return s_hash;
}

void TASRunHashBegin(u32 block, u32 limit)
{
	s_run_on		= true;
	s_run_origin	= false;
	s_run_limit		= limit;
	s_run_hasher.Begin(block);
	ZeroMemory(&s_run_state, sizeof(s_run_state));
}

BOOL TASRunHashOver()
{
	return (s_run_on && s_run_state.over) ? TRUE : FALSE;
}

void TASRunHashEnd()
{
	s_run_on		= false;
}

BOOL TASRunHashActive()
{
	return s_run_on ? TRUE : FALSE;
}

void TASRunHashRead(STASRunHashState& out, std::vector<unsigned>& prefix)
{
	out				= s_run_state;
	out.records		= s_run_hasher.records;
	out.hash		= s_run_hasher.hash;
	prefix			= s_run_hasher.prefix;
}

void TASTraceOnFrame()
{
	// Without a trace file, without an editor session and without an armed run check nothing is sampled, as before the
	// editor interface.
	const bool notify = s_writer || TASEdSessionActive();
	if (!notify && !s_run_on)
		return;
	STASTraceRecord record;
	if (!TASTraceBuildRecord(record))
		return;
	if (notify)
		TASEdNotifySample(record);

	if (s_run_on && s_run_limit && s_run_hasher.records >= s_run_limit)
		s_run_state.over = TRUE;	// beyond the stored finish: the state stays that of [0, limit)
	else if (s_run_on) {
		if (!s_run_origin) {
			s_run_first		= record;
			s_run_origin	= true;
		}
		string512 line;
		format_record(line, sizeof(line), record, s_run_first.tick, s_run_first.steps, s_run_first.time_ms);
		s_run_hasher.Add(line);
		s_run_state.extra_valid = (g_pGameLevel && g_pGameLevel->tas_run_extra_read(s_run_state.weight, s_run_state.items,
			s_run_state.belt, s_run_state.inv_hash, s_run_state.bag)) ? TRUE : FALSE;
	}

	if (s_writer) {
		string512 line;
		format_record(line, sizeof(line), record, s_start_tick, s_start_steps, s_start_time);
		s_hash = hash_line(s_hash, line);
		s_writer->w_string(line);
		++s_records;
	}
}

void TASTraceRender(CGameFont& F)
{
	if (!s_writer)
		return;

	F.OutSet(10.f, float(Device.dwHeight) - 40.f);
	F.OutNext("trace %s tick %I64u rec %u hash %08X", s_name, current_tick() - s_start_tick, s_records, s_hash);
}
