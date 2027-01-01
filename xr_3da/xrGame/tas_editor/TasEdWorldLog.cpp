#include "stdafx.h"
#include "TasEdWorldLog.h"
#include "../../TASLockstep.h"
#include "../../TASReplayer.h"
#include "../../TASLoadClock.h"
#include "../../xrSheduler.h"
#include "../Level.h"
#include "../PHWorld.h"
#include "../CustomMonster.h"
#include "../memory_manager.h"
#include "../enemy_manager.h"
#include "../ai/monsters/BaseMonster/base_monster.h"
#include "../ai/monsters/state_manager.h"
#include "../ai_space.h"
#include "../alife_simulator.h"
#include "../alife_time_manager.h"
#include "../CharacterPhysicsSupport.h"
#include "../PHMovementControl.h"
#include "../alife_spawn_registry.h"
#include "../alife_object_registry.h"
#include "../random32.h"
#include "../sound_player.h"

int			g_tas_test_world_log		= 0;
string64	g_tas_test_world_object		= "";

namespace
{
	const char* const c_log_prefix = "[tas_test]";

	BOOL	s_was_running	= FALSE;	// the replayer ran on the previous call
	BOOL	s_start_pending	= FALSE;	// a replay began and its start lines are not written yet
	u64		s_start_tick	= 0;		// the tick on which the last replay began
	u32		s_prev_tglobal	= 0;		// dwTimeGlobal on the previous call (the previous frame)
	u32		s_prev_continual	= 0;	// dwTimeContinual on the previous call
	const u64 c_detail_ticks = 300;		// tas_test_world_log 2: the ticks of a replay with per-creature lines

	u32 float_bits(float value)
	{
		u32 bits;
		CopyMemory(&bits, &value, sizeof(bits));
		return bits;
	}

	// FNV-1a, 32 bits.
	struct SHash
	{
		u32 value;
		SHash() : value(2166136261u) {}
		void bytes(const void* data, u32 size)
		{
			const u8* p = (const u8*)data;
			for (u32 i = 0; i < size; ++i)
			{
				value ^= p[i];
				value *= 16777619u;
			}
		}
		void word(u32 w)	{ bytes(&w, sizeof(w)); }
		void text(LPCSTR s)	{ if (s) bytes(s, xr_strlen(s)); word(0); }
	};

	// The state word of a CRandom (its only member), read as plain memory: reading it through the class
	// would draw from it.
	u32 crandom_word(const CRandom* generator)
	{
		s32 word;
		CopyMemory(&word, (const void*)generator, sizeof(word));
		return u32(word);
	}

	// The scheduler's members, read as plain memory (they are private to CSheduler and only read here).
	// The layout is CSheduler's (xrSheduler.h); the size check below guards it.
	struct SShedItemMirror
	{
		u32			due;
		u32			last;
		shared_str	name;
		ISheduled*	object;
		u32			padding;
	};
	struct SShedRegMirror
	{
		BOOL		op;
		BOOL		rt;
		ISheduled*	object;
	};
	struct SShedMirror
	{
		xr_vector<SShedItemMirror>	rt;
		xr_vector<SShedItemMirror>	items;
		xr_vector<SShedItemMirror>	processed;
		xr_vector<SShedRegMirror>	registration;
		bool						processing_now;
		u64							cycles_start;
		u64							cycles_limit;
	};
	static_assert(sizeof(SShedMirror) == sizeof(CSheduler), "CSheduler changed: update the mirror of TasEdWorldLog.cpp");
	static_assert(sizeof(SShedItemMirror) == 20, "CSheduler::Item has five words: update the mirror of TasEdWorldLog.cpp");
	static_assert(sizeof(CRandom) == sizeof(s32), "CRandom changed: update crandom_word of TasEdWorldLog.cpp");

	struct SCreature
	{
		u16		id;
		u16		enemy;
		u32		state;
		u32		hash;
		Fvector	velocity;
		bool	alive;
	};

	// The creature's hash input: its ID, position, view direction, health, alive flag, selected enemy and,
	// for a monster, its current state's type.
	bool creature(CObject* object, SCreature& out)
	{
		CCustomMonster* monster = smart_cast<CCustomMonster*>(object);
		if (!monster)
			return false;
		out.id					= monster->ID();
		const CEntityAlive* enemy	= monster->memory().enemy().selected();
		out.enemy				= enemy ? enemy->ID() : u16(-1);
		out.state				= u32(-1);
		CBaseMonster* base		= smart_cast<CBaseMonster*>(monster);
		if (base && base->StateMan)
			out.state			= u32(base->StateMan->get_state_type());
		SHash h;
		h.word					(out.id);
		const Fmatrix& xform	= monster->XFORM();
		h.word					(float_bits(xform.c.x));
		h.word					(float_bits(xform.c.y));
		h.word					(float_bits(xform.c.z));
		h.word					(float_bits(xform.k.x));
		h.word					(float_bits(xform.k.y));
		h.word					(float_bits(xform.k.z));
		h.word					(float_bits(monster->GetfHealth()));
		out.alive				= !!monster->g_Alive();
		h.word					(out.alive ? 1u : 0u);
		h.word					(out.enemy);
		h.word					(out.state);
		out.velocity.set		(0.f, 0.f, 0.f);
		CCharacterPhysicsSupport* support	= monster->character_physics_support();
		if (support && support->movement())
			support->movement()->GetCharacterVelocity(out.velocity);
		h.word					(float_bits(out.velocity.x));
		h.word					(float_bits(out.velocity.y));
		h.word					(float_bits(out.velocity.z));
		out.hash				= h.value;
		return true;
	}

	// The fourth start line: the state of every generator of xrGame the AI draws from whose state can be read
	// without a draw (TasEdWorldLog.h). Only reads.
	void generator_line()
	{
		const CALifeSimulator* alife = ai().get_alife();
		u32 alife_word = 0, spawns_word = 0, switch_word = 0, server_count = 0;
		SHash server;
		if (alife)
		{
			alife_word		= const_cast<CALifeSimulator*>(alife)->random().seed();
			// Both are private bases: a C-style cast reaches them.
			spawns_word		= crandom_word((const CRandom*)&alife->spawns());
			switch_word		= crandom_word((const CRandom*)(const CALifeSwitchManager*)alife);
			const CALifeObjectRegistry::OBJECT_REGISTRY& objects = alife->objects().objects();
			CALifeObjectRegistry::OBJECT_REGISTRY::const_iterator I = objects.begin(), E = objects.end();
			for (; I != E; ++I)
			{
				server.word	((*I).first);
				server.word	(crandom_word((const CRandom*)(const CSE_ALifeObject*)(*I).second));
				++server_count;
			}
		}

		SHash players, collections;
		u32 player_count = 0, collection_count = 0;
		const u32 count = Level().Objects.o_count();
		for (u32 i = 0; i < count; ++i)
		{
			CCustomMonster* monster = smart_cast<CCustomMonster*>(Level().Objects.o_get_by_iterator(i));
			if (!monster)
				continue;
			CSoundPlayer& player = monster->sound();
			players.word	(monster->ID());
			players.word	(player.seed());
			++player_count;
			const CSoundPlayer::SOUND_COLLECTIONS& sounds = player.objects();
			CSoundPlayer::SOUND_COLLECTIONS::const_iterator I = sounds.begin(), E = sounds.end();
			for (; I != E; ++I)
			{
				collections.word((*I).first);
				collections.word((*I).second.second ? (*I).second.second->seed() : 0u);
				++collection_count;
			}
		}

		Msg("%s world start rng random=%08X random32=%08X alife=%08X spawns=%08X switch=%08X server_objects=%u server_rng=%08X players=%u "
			"player_rng=%08X collections=%u collection_rng=%08X", c_log_prefix, TASLoadClockRandomWord(), ::Random32.seed(), alife_word, spawns_word,
			switch_word, server_count, server.value, player_count, players.value, collection_count, collections.value);
	}

	void start_lines(u32 prev_tglobal, u32 prev_continual)
	{
		const u32 tglobal = Device.dwTimeGlobal;
		const CALifeSimulator* alife = ai().get_alife();
		Msg("%s world start tick=%I64u rnd=%08X frame=%u tglobal=%u tserver=%u gtime=%I64u envtime=%I64u alife=%I64u steps=%I64u step=%d "
			"frame_ms=%u tick_ms=%u", c_log_prefix, g_tas_tick, TASLoadClockRandomWord(), Device.dwFrame, tglobal, Level().timeServer(),
			u64(Level().GetGameTime()), u64(Level().GetEnvironmentGameTime()), alife ? u64(alife->time_manager().game_time()) : u64(0),
			ph_world ? ph_world->TASScheduledSteps() : u64(0), int(tglobal - prev_tglobal), Device.dwTimeContinual - prev_continual,
			TASLockstepTickMs());

		SHash order, creatures;
		u32 creature_count = 0;
		const u32 count = Level().Objects.o_count();
		for (u32 i = 0; i < count; ++i)
		{
			CObject* object = Level().Objects.o_get_by_iterator(i);
			order.word(object->ID());
			SCreature c;
			if (creature(object, c))
			{
				creatures.word(c.id);
				++creature_count;
			}
		}
		Msg("%s world start objects=%u order=%08X creatures=%u creature_order=%08X", c_log_prefix, count, order.value, creature_count, creatures.value);

		const SShedMirror& shed = *(const SShedMirror*)&Engine.Sheduler;
		SHash names, times;
		for (int pass = 0; pass < 2; ++pass)
		{
			const xr_vector<SShedItemMirror>& list = pass ? shed.items : shed.rt;
			for (u32 i = 0; i < list.size(); ++i)
			{
				const SShedItemMirror& item = list[i];
				names.text(*item.name);
				times.word(item.due - tglobal);
				times.word(item.last - tglobal);
				if (g_tas_test_world_log >= 2)
					Msg("%s world sched %u %s %s due=%d last=%d", c_log_prefix, i, pass ? "q" : "rt", item.name.size() ? *item.name : "-",
						int(item.due - tglobal), int(item.last - tglobal));
			}
		}
		Msg("%s world start sched items=%u rt=%u names=%08X times=%08X", c_log_prefix, u32(shed.items.size()), u32(shed.rt.size()), names.value,
			times.value);
		generator_line();
		FlushLog();
	}

	void tick_lines()
	{
		SHash world, living;
		u32 n = 0;
		const u32 count = Level().Objects.o_count();
		for (u32 i = 0; i < count; ++i)
		{
			CObject* object = Level().Objects.o_get_by_iterator(i);
			SCreature c;
			if (!creature(object, c))
				continue;
			world.word(c.hash);
			if (c.alive)
				living.word(c.hash);
			++n;
			if (g_tas_test_world_log >= 2 && g_tas_tick < s_start_tick + c_detail_ticks)
			{
				const Fvector& p = object->Position();
				const Fvector& k = object->XFORM().k;
				CEntityAlive* alive = smart_cast<CEntityAlive*>(object);
				Msg("%s world obj tick=%I64u id=%u name=%s hash=%08X pos=%08X %08X %08X enemy=%u state=%d vel=%08X %08X %08X dir=%08X %08X %08X health=%08X",
					c_log_prefix, g_tas_tick, c.id, *object->cName(), c.hash, float_bits(p.x), float_bits(p.y), float_bits(p.z), c.enemy, int(c.state),
					float_bits(c.velocity.x), float_bits(c.velocity.y), float_bits(c.velocity.z), float_bits(k.x), float_bits(k.y), float_bits(k.z),
					float_bits(alive ? alive->GetfHealth() : 0.f));
			}
		}
		// rnd: the word before this tick's seed (TASLoadClock.h): after the seed it could not differ.
		Msg("%s world tick=%I64u n=%u hash=%08X live=%08X rnd=%08X", c_log_prefix, g_tas_tick, n, world.value, living.value,
			TASLoadClockRandomWord());
		if (g_tas_test_world_object[0])
		{
			CObject* object = Level().Objects.FindObjectByName(g_tas_test_world_object);
			if (object)
			{
				const Fvector& p = object->Position();
				Msg("%s world object tick=%I64u name=%s pos=%08X %08X %08X", c_log_prefix, g_tas_tick, g_tas_test_world_object, float_bits(p.x),
					float_bits(p.y), float_bits(p.z));
			}
			else
				Msg("%s world object tick=%I64u name=%s absent", c_log_prefix, g_tas_tick, g_tas_test_world_object);
		}
	}
}

void TasEdWorldLogOnFrame()
{
	const u32 prev_tglobal = s_prev_tglobal, prev_continual = s_prev_continual;
	s_prev_tglobal = Device.dwTimeGlobal;
	s_prev_continual = Device.dwTimeContinual;
	const BOOL running = TASReplayerIsRunning() ? TRUE : FALSE;
	// A replay that begins on a frame that writes nothing (a pause, or a key-started script before the lockstep
	// is active) keeps its start lines pending until its first advancing tick.
	if (running && !s_was_running)
		s_start_pending = TRUE;
	else if (!running)
		s_start_pending = FALSE;
	s_was_running = running;
	if (!g_tas_test_world_log || !g_pGameLevel || !TASLockstepActive() || !TASLockstepAdvancedThisFrame())
		return;
	if (s_start_pending)
	{
		s_start_pending = FALSE;
		s_start_tick = g_tas_tick;
		start_lines(prev_tglobal, prev_continual);
	}
	tick_lines();
}
