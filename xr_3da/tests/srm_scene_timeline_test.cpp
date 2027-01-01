// Standalone: build_srm_test.bat srm_scene_timeline_test
// Game arithmetic: add /arch:SSE /fp:fast /DSRM_TEST_X87_24.
#include "xrGame/srm_demo/play/SrmSceneTimeline.h"
#include <cstdio>
#include <float.h>

namespace {
using namespace srmd;
using srmd::play::CSceneTimeline;

struct FakeSegment {
	std::uint32_t kind, epoch;
	std::uint64_t t0_us, t1_us;
	const char* level;
};

struct FakeCamera {
	struct { float x, y, z; } pos;
};

struct Reader {
	std::vector<FakeSegment> segments;
	std::vector<SPresentationCue> cues;
	std::uint64_t no_camera_at = UINT64_MAX;
	std::vector<std::uint64_t> other_camera_at;

	std::uint32_t SegmentCount() const { return static_cast<std::uint32_t>(segments.size()); }
	// Match the production reader's output-parameter API.
	void Segment(std::uint32_t i, FakeSegment& out) const { out = segments[i]; }
	void Presentation(IPresentationSink& sink, volatile long* cancel) const
	{
		for (const auto& cue : cues)
			if ((cancel && *cancel) || !sink.Cue(cue))
				break;
	}
	bool Camera(std::uint64_t t, FakeCamera& out) const
	{
		if (t == no_camera_at)
			return false;
		const bool other = std::find(other_camera_at.begin(), other_camera_at.end(), t) != other_camera_at.end();
		out = {{other ? 40.f : 31.4f, 3.17f, 280.12f}};
		return true;
	}
	std::int64_t GlobalUs(std::uint64_t t) const { return 800000 + 2 * static_cast<std::int64_t>(t); }
	const char* DictString(std::uint32_t id, std::uint32_t*) const
	{
		switch (id) {
		case 1: return "tutorial";
		case 2: return "mov_final";
		case 3: return "credits_seq";
		default: return nullptr;
		}
	}
};

int failures = 0, checks = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #expr); } } while (0)

bool Sound(const CSceneTimeline& timeline, std::uint64_t t, EMixScene scene, std::uint64_t end, std::uint32_t first_voice = 0)
{
	std::uint64_t until = 0;
	const SMixScene actual = timeline.SoundScene(t, until);
	return actual.mode == scene && actual.first_voice == first_voice && until == end;
}

void Reloads()
{
	Reader reader{{
		{SEG_LEVEL, 1, 0, 100000, "l01_escape"},
		{SEG_LEVEL, 2, 100000, 400000, "l01_escape"},
		{SEG_MENU, 3, 400000, 500000, ""},
		{SEG_LOADING, 4, 500000, 700000, ""},
		{SEG_LEVEL, 4, 700000, 1100000, "l01_escape"},
		{SEG_MENU, 5, 1100000, 1200000, ""},
	}, {
		{0, PC_LEVEL_READY, 0},
		{810000, PC_LEVEL_READY, 0},
		{62000, PC_SOUND_RUNNING, 0},
		{450000, PC_MENU_SOUND, 18}, // No menu sound in the middle of a hard reload.
		{1150000, PC_MENU_SOUND, 51}, // A fresh start in the final menu.
		{130000, PC_LEVEL_PRECACHE, 0},
		{230000, PC_LEVEL_READY, 0},
		{700000, PC_LEVEL_PRECACHE, 0},
	}};
	CSceneTimeline timeline;
	volatile long cancel = 0;
	timeline.Build<FakeSegment, FakeCamera>(reader, &cancel);

	CHECK(timeline.PauseFromUs() == 62000);
	CHECK(Sound(timeline, 99999, MIX_GAME, 100000));
	CHECK(Sound(timeline, 100000, MIX_SILENT, 230000));
	CHECK(Sound(timeline, 129999, MIX_SILENT, 230000));
	CHECK(Sound(timeline, 229999, MIX_SILENT, 230000));
	CHECK(Sound(timeline, 230000, MIX_GAME, 400000));
	CHECK(Sound(timeline, 399999, MIX_GAME, 400000));
	CHECK(Sound(timeline, 400000, MIX_SILENT, 810000));
	CHECK(Sound(timeline, 500000, MIX_SILENT, 810000));
	CHECK(Sound(timeline, 700000, MIX_SILENT, 810000));
	CHECK(Sound(timeline, 809999, MIX_SILENT, 810000));
	CHECK(Sound(timeline, 810000, MIX_GAME, 1100000));
	CHECK(Sound(timeline, 1100000, MIX_SILENT, 1150000));
	CHECK(Sound(timeline, 1150000, MIX_GAME, UINT64_MAX, 51));
	CHECK(!timeline.Prompt(399999));
	CHECK(!timeline.Prompt(1099999));

	std::stable_sort(reader.cues.begin(), reader.cues.end(),
		[](const SPresentationCue& a, const SPresentationCue& b) { return a.t_us < b.t_us; });
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(Sound(timeline, 700000, MIX_SILENT, 810000));
	CHECK(Sound(timeline, 100000, MIX_SILENT, 230000));

	// A real visit to the main menu before starting the next game.
	reader.cues.push_back({425000, PC_MENU_ON, 0});
	reader.cues.push_back({480000, PC_MENU_OFF, 0});
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(Sound(timeline, 425000, MIX_SILENT, 450000));
	CHECK(Sound(timeline, 450000, MIX_GAME, 480000, 18));
	CHECK(Sound(timeline, 480000, MIX_SILENT, 810000));

	cancel = 1;
	timeline.Build<FakeSegment, FakeCamera>(reader, &cancel);
	CHECK(Sound(timeline, 700000, MIX_GAME, UINT64_MAX));
}

void Dialogs()
{
	Reader reader{{
		{SEG_LEVEL, 1, 0, 300000, "l01_escape"},
		{SEG_MENU, 2, 300000, 400000, ""},
		{SEG_LOADING, 3, 400000, 500000, ""},
		{SEG_LEVEL, 3, 500000, 600000, "l02_garbage"},
		{SEG_MENU, 4, 600000, 700000, ""},
	}, {
		{50000, PC_CHANGE_SHOW, 0},
		{50001, PC_CHANGE_HIDE, 0},
		{51000, PC_CHANGE_SHOW, 0},
		{51000, PC_CHANGE_HIDE, 0},
		{90000, PC_CHANGE_HIDE, 0}, // No matching show.
		{100000, PC_CHANGE_SHOW, 0},
		{100000, PC_CHANGE_HIDE, 0},
		{280000, PC_CHANGE_SHOW, 0},
		{280001, PC_CHANGE_HIDE, 0}, // Prompt remains on the held picture.
		{310000, PC_CHANGE_SHOW, 0}, // Menu cues don't draw a world prompt.
		{450000, PC_CHANGE_SHOW, 0}, // A load is not evidence of a prompted exit.
		{598000, PC_CHANGE_SHOW, 0}, // Destroyed by disconnect, without hide.
	}};
	CSceneTimeline timeline;
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(!timeline.Prompt(49999));
	CHECK(timeline.Prompt(50000));
	CHECK(timeline.Prompt(84333));
	CHECK(!timeline.Prompt(84334));
	CHECK(!timeline.Prompt(90000));
	CHECK(timeline.Prompt(133333));
	CHECK(!timeline.Prompt(133334));
	CHECK(timeline.Prompt(299999));
	CHECK(!timeline.Prompt(300000));
	CHECK(!timeline.Prompt(310000));
	CHECK(!timeline.Prompt(450000));
	CHECK(!timeline.Prompt(597999));
	CHECK(timeline.Prompt(598000));
	CHECK(timeline.Prompt(599999));
	CHECK(!timeline.Prompt(600000));
}

void Stadium()
{
	Reader reader{{
		{SEG_LEVEL, 1, 0, 200000, "l02_garbage"},
		{SEG_LEVEL, 2, 200000, 800000, "L11_Pripyat"},
	}, {
		{100000, PC_CAMERA_CUT, 0}, // Exact position, wrong level.
		{200000, PC_LEVEL_READY, 0},
		{250000, PC_CAMERA_CUT, 0}, // Wrong camera position.
		{275000, PC_CAMERA_CUT, 0}, // Camera unavailable.
		{300000, PC_CAMERA_CUT, 0},
		{400000, PC_CAMERA_CUT, 0}, // Restart the visual blink.
		{700000, PC_CAMERA_CUT, 0}, // Cut away.
	}, 275000, {250000, 700000}};
	CSceneTimeline timeline;
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(timeline.BlinkUs(100000, reader.GlobalUs(100000)) == -1);
	CHECK(timeline.BlinkUs(250000, reader.GlobalUs(250000)) == -1);
	CHECK(timeline.BlinkUs(275000, reader.GlobalUs(275000)) == -1);

	CHECK(Sound(timeline, 299999, MIX_GAME, UINT64_MAX));
	CHECK(timeline.PauseFromUs() == UINT64_MAX);
	CHECK(Sound(timeline, 300000, MIX_GAME, UINT64_MAX));
	CHECK(Sound(timeline, 320000, MIX_GAME, UINT64_MAX));
	CHECK(Sound(timeline, 400000, MIX_GAME, UINT64_MAX));
	CHECK(Sound(timeline, 699999, MIX_GAME, UINT64_MAX));
	CHECK(Sound(timeline, 700000, MIX_GAME, UINT64_MAX));
	CHECK(timeline.BlinkUs(299999, reader.GlobalUs(300000)) == -1);
	CHECK(timeline.BlinkUs(300000, reader.GlobalUs(300000) - 1) == -1);
	CHECK(timeline.BlinkUs(300000, reader.GlobalUs(300000)) == 0);
	CHECK(timeline.BlinkUs(320000, reader.GlobalUs(320000)) == 40000);
	CHECK(timeline.BlinkUs(400000, reader.GlobalUs(400000)) == 0);
	CHECK(timeline.BlinkUs(700000, reader.GlobalUs(700000)) == -1);
}

void Grenade()
{
	Reader reader{{
		{SEG_LEVEL, 17, 0, 5000000, "l12_stancia"},
		{SEG_LEVEL, 18, 5000000, 9000000, "l12_stancia"},
	}, {
		{100000, PC_ACTOR_HIT, 0, 0.91f}, // Strong hit alone.
		{400000, PC_TINNITUS, 0}, // Too far from it.
		{1006537, PC_TINNITUS, 0}, // Sound block read first, as can happen across streams.
		{1000000, PC_ACTOR_HIT, 0, 1.74609375f},
		{1003000, PC_ACTOR_HIT, 0, 0.02f}, // A fragment before that same sound update.
		{1300000, PC_ACTOR_HIT, 0, 0.02f},
		{2000000, PC_ACTOR_HIT, 0, 0.3f},
		{2010000, PC_TINNITUS, 0}, // The first shock is still running.
		{4200000, PC_TINNITUS, 0},
		{4200000, PC_ACTOR_HIT, 0, 0.f}, // Invulnerable actor, same sound timestamp.
		{4995000, PC_ACTOR_HIT, 0, 0.5f},
		{5001000, PC_TINNITUS, 0}, // Across a reload.
		{5100000, PC_LEVEL_READY, 0},
		{6000000, PC_ACTOR_HIT, 7, 0.5f},
		{6003000, PC_ACTOR_HIT, 0, 0.9f},
		{6007000, PC_TINNITUS, 0},
	}};
	CSceneTimeline timeline;
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	const auto stun = [&](std::uint64_t t) {
		return timeline.ActorPp(t, reader.GlobalUs(t), t < 5000000 ? 17 : 18, 0.01f);
	};
	CHECK(stun(100000).elapsed_us == -1);
	CHECK(stun(400000).elapsed_us == -1);
	CHECK(stun(999999).elapsed_us == -1);
	CHECK(stun(1000000).elapsed_us == 0 && !stun(1000000).recorded);
	CHECK(stun(1000000).factor == 0.7525f);
	CHECK(stun(2000000).elapsed_us == 2000000 && stun(2000000).factor == 0.505f);
	CHECK(stun(3000000).elapsed_us == 4000000); // Cyclic PPE, no restart on later hits.
	CHECK(stun(3999999).elapsed_us == 5999998);
	CHECK(stun(4000000).elapsed_us == -1);
	CHECK(stun(4200000).factor > 0.059f && stun(4200000).factor < 0.060f);
	CHECK(stun(4500000).factor == 0.01f); // Fade done, controller still active.
	CHECK(stun(5000000).elapsed_us == -1);
	CHECK(stun(5050000).elapsed_us == -1);
	CHECK(stun(6000000).elapsed_us == 0 && stun(6000000).factor == 0.2575f);
	CHECK(stun(1500000).elapsed_us == 1000000); // Seek backwards.
	CHECK(timeline.ActorPp(1800000, reader.GlobalUs(1500000), 17, 0.02f).elapsed_us == 1000000); // Paused clock.
	CHECK(timeline.ActorPp(1800000, reader.GlobalUs(1000000) - 1, 17, 0.01f).elapsed_us == -1);
	CHECK(Sound(timeline, 1500000, MIX_GAME, 5000000));

	reader.cues.push_back({2200000, PC_ACTOR_DEATH, 0});
	reader.cues.push_back({5150000, PC_ACTOR_HIT, 0, 1.5f});
	reader.cues.push_back({5151000, PC_ACTOR_DEATH, 0});
	reader.cues.push_back({5155000, PC_TINNITUS, 0});
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(stun(2200000).elapsed_us == -1 && stun(2199999).elapsed_us >= 0);
	CHECK(stun(5160000).elapsed_us == -1);
	CHECK(timeline.ActorDead(2200000, 17) && !timeline.ActorDead(2199999, 17));
	CHECK(!timeline.ActorDead(5100000, 18) && timeline.ActorDead(5155000, 18));

	// Grain or duality confirms that the epoch captured the real PP.
	// Never synthesize a second shock, even if the current sample is zero.
	reader.cues.push_back({1050000, PC_ACTOR_PP, 0});
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(stun(1000000).recorded && stun(1000000).elapsed_us == -1);
	CHECK(stun(3000000).recorded && stun(3000000).factor == 0.f);
	CHECK(!stun(5050000).recorded);
	reader.cues.clear();
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(!stun(1500000).recorded && stun(1500000).elapsed_us == -1);

	reader.cues.assign(65537, SPresentationCue{1000, PC_ACTOR_HIT, 0, 0.02f});
	reader.cues.push_back({5100000, PC_LEVEL_READY, 0});
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(Sound(timeline, 5100000, MIX_GAME, UINT64_MAX));
}

void Movies()
{
	Reader reader{{
		{SEG_LEVEL, 1, 0, 100000, "l01_escape"},
		{SEG_SEQUENCE, 1, 100000, 200000, "l01_escape"},
		{SEG_LEVEL, 1, 200000, 300000, "l01_escape"},
		{SEG_SEQUENCE, 1, 300000, 600000, "l01_escape"},
		{SEG_LEVEL, 1, 600000, 700000, "l01_escape"},
	}, {
		{100000, PC_SEQUENCE_START, 1},
		{200000, PC_SEQUENCE_STOP, 1},
		{300000, PC_MOVIE_PAUSE, 0},
		{300000, PC_SEQUENCE_START, 2},
		{350000, PC_SEQUENCE_STOP, 2}, // Emitters released before the handoff.
		{410000, PC_SEQUENCE_START, 3},
		{450000, PC_MOVIE_RESUME, 0},
		{500000, PC_SEQUENCE_STOP, 3},
		{550000, PC_MOVIE_PAUSE, 0}, // A zero-length state change.
		{550000, PC_MOVIE_RESUME, 0},
	}};
	CSceneTimeline timeline;
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(Sound(timeline, 100000, MIX_GAME, 300000));
	CHECK(Sound(timeline, 299999, MIX_GAME, 300000));
	CHECK(Sound(timeline, 300000, MIX_MOVIE, 500000));
	CHECK(Sound(timeline, 350000, MIX_MOVIE, 500000));
	CHECK(Sound(timeline, 410000, MIX_MOVIE, 500000));
	CHECK(Sound(timeline, 450000, MIX_MOVIE, 500000));
	CHECK(Sound(timeline, 500000, MIX_GAME, UINT64_MAX));
	CHECK(Sound(timeline, 550000, MIX_GAME, UINT64_MAX));

	// At the end of the run credits stop 73 us before the disconnect. Even
	// that sliver must not bring the level's looping voices back to the mix.
	reader.segments.back().t1_us = 600073;
	reader.segments.push_back({SEG_MENU, 2, 600073, 1800000, ""});
	reader.cues.push_back({560000, PC_SEQUENCE_START, 3});
	reader.cues.push_back({600000, PC_SEQUENCE_STOP, 3});
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(Sound(timeline, 599999, MIX_MOVIE, 600000));
	CHECK(Sound(timeline, 600000, MIX_SILENT, UINT64_MAX));
	CHECK(Sound(timeline, 600073, MIX_SILENT, UINT64_MAX));

	// An older take entirely inside the movie, with a sleep and no named events.
	reader.segments = {
		{SEG_SEQUENCE, 0, 0, 1000000, "l12u_sarcofag"},
		{SEG_GAP, 0, 1000000, 4000000, ""},
		{SEG_SEQUENCE, 0, 4000000, 6000000, "l12u_sarcofag"},
	};
	reader.cues = {{0, PC_INITIAL_MOVIE, 0}};
	timeline.Build<FakeSegment, FakeCamera>(reader, nullptr);
	CHECK(Sound(timeline, 0, MIX_MOVIE, UINT64_MAX));
	CHECK(Sound(timeline, 4000000, MIX_MOVIE, UINT64_MAX));
}
}

int main()
{
#ifdef SRM_TEST_X87_24
	unsigned int control = 0;
	if (_controlfp_s(&control, _PC_24, _MCW_PC) != 0 || (control & _MCW_PC) != _PC_24)
		return 1;
#endif
	Reloads();
	Dialogs();
	Stadium();
	Grenade();
	Movies();
	std::printf("srm_scene_timeline_test: %d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
