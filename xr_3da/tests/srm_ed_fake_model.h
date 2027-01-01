#pragma once

// A player without a game for the tests and the preview pages of the demo editor (spec H.10.1): a take of 43:12 with
// three levels, loads, a gap inside the second level and an unsealed tail, marks of every kind, an actor that walks a
// figure of eight, three puppets, a floor and a wall, files in memory, and a log of every command it received.
//
// The data is public: a page or a test changes what it wants to show (info.tas, segments[i].installed, job, ...) before
// it uses the model. One file of the program includes SrmSpeedMap.inl and SrmCamPath.inl (for CamNameValid).

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "xrGame/srm_demo/ed/SrmEdCamera.h"
#include "xrGame/srm_demo/ed/SrmEdTypes.h"

namespace srmd { namespace ed {

// The same little world on every level: the floor is y = 0, the wall is a box north of the figure.
const float kFakeWallMin[3] = { -10, 0, 14 }, kFakeWallMax[3] = { 10, 4, 14.5f };
const float kFakeRadius = 0.5f;                       // actor and puppets are spheres, their centre 1 m above their feet
const int64_t kFakePeriod = 40000000;                 // one round of the actor

struct SFakePuppet { char name[96]; int ordinal; int64_t t0_us, t1_us; float pos[3]; float sway; };   // there from t0 to before t1; walks sway metres to each side along x

class CFakeModel : public IEdModel
{
public:
	SEdInfo info;
	std::vector<SEdSegment> segments;
	std::vector<SEdMark> marks;
	std::vector<SFakePuppet> puppets;
	SEdJob job;                                       // nothing renders: a page sets frame and fps by hand
	std::string check_text;
	int busy_calls, check_calls;                      // how many calls of Busy say "loading", of CheckText "still running"
	int refuse_range;                                 // StartRender refuses this range (-1: none) and says why in job.message
	SEdRenderCheck check_answer;                      // what RenderCheck answers for a film (pictures: always "available")
	int check_pending;                                // so many calls of RenderCheck answer "pending" first
	int64_t held_from, held_to;                       // from one to before the other the picture of before held_from is held
	int			point_limit = 0;
	std::map<std::pair<int, std::string>, std::string> files;
	std::pair<int, std::string> unreadable;           // ReadFile fails for this file, ListFiles still names it
	std::map<std::pair<int, std::string>, int64_t> times;   // FileTime, 0 without an entry
	int refuse_write_folder;                          // WriteFile refuses every file of this folder (-1: none)
	std::vector<std::string> log;                     // "Show 7000000", "SetHud 3800 1", ...

	CFakeModel() : busy_calls(5), check_calls(3), refuse_range(-1), check_pending(0), held_from(0), held_to(0), unreadable(-1, std::string()), refuse_write_folder(-1), m_shown(0), m_wanted(0), m_busy(0), m_check(0)
	{
		const int64_t ms = 1000, second = 1000 * ms;
		memset(&info, 0, sizeof(info));
		memset(&job, 0, sizeof(job));
		memset(&check_answer, 0, sizeof(check_answer));
		check_answer.encoder = 1; check_answer.memory = 1;
		Copy(check_answer.encoder_name, "Media Foundation H.264 encoder (software)");
		check_answer.free_mib = 912; check_answer.largest_mib = 455; check_answer.video_mib = 2870;
		Copy(info.name, "pb_agroprom");
		for (int i = 0; i < 16; ++i) info.take_id[i] = (uint8_t)(0xA0 + i);
		info.length_us = (43 * 60 + 12) * second;
		info.sealed_us = info.length_us - 8 * second;
		info.tas = eTasBuiltIn;
		info.state = eFileNotClosed;                  // a closed file has no unsealed tail
		Copy(info.status, "not closed, developer build");
		info.frame_us = 1000000.f / 144;

		AddSegment(eSegMenu,       18400 * ms, "");
		AddSegment(eSegSequence,   42000 * ms, "");
		AddSegment(eSegLoading,    53500 * ms, "l01_escape");
		AddSegment(eSegLevel,     812000 * ms, "l01_escape");
		AddSegment(eSegLoading,   820500 * ms, "l02_garbage");
		AddSegment(eSegLevel,    1400000 * ms, "l02_garbage");
		AddSegment(eSegGap,      1700000 * ms, "");
		AddSegment(eSegLevel,    1805000 * ms, "l02_garbage");
		AddSegment(eSegLoading,  1815250 * ms, "l03_agroprom");
		AddSegment(eSegLevel,  info.length_us, "l03_agroprom");

		AddMark(eMarkVidmode,        9500 * ms, "1920x1080, fullscreen");
		AddMark(eMarkRunStart,      53500 * ms, "new game");
		AddMark(eMarkTeleport,     131200 * ms, "41.3 m");
		AddMark(eMarkTimerReset,   148000 * ms, "timer reset");
		AddMark(eMarkRunStart,     151750 * ms, "by hand");
		AddMark(eMarkSplit,        402300 * ms, "fox");
		AddMark(eMarkSaveWritten,  455000 * ms, "quick_1");                // a save and a quick load inside 5 s: a hard reload
		AddMark(eMarkSaveLoaded,   457200 * ms, "quick_1");
		AddMark(eMarkQuickLoad,    457200 * ms, "quick_1");
		AddMark(eMarkLevelChange,  812000 * ms, "l02_garbage");
		AddMark(eMarkSplit,        812000 * ms, "cordon");
		AddMark(eMarkDeath,       1004600 * ms, "actor died");
		AddMark(eMarkQuickLoad,   1009100 * ms, "quick_2");
		AddMark(eMarkPause,       1215000 * ms, "pause");
		AddMark(eMarkSleepGap,    1700000 * ms, "the PC slept for 300 s");
		AddMark(eMarkIgtSetback,  1701000 * ms, "in-game time set back");
		AddMark(eMarkLevelChange, 1805000 * ms, "l03_agroprom");
		AddMark(eMarkSplit,       1805000 * ms, "garbage");
		AddMark(eMarkFeature,     2105000 * ms, "replayer");
		AddMark(eMarkDropped,     2230400 * ms, "12 records dropped");
		AddMark(eMarkFinish,      2519316 * ms, "41:07.316");
		AddMark(eMarkSaveWritten, 2586000 * ms, "quick_3");                // the tail
		AddMark(eMarkPause,       2590500 * ms, "pause");

		AddPuppet("actors\\novice\\green_stalker_1", 0, 0, info.length_us + 1, -6, 5, 3);
		AddPuppet("actors\\novice\\green_stalker_1", 1, 0, info.length_us + 1, 7, -9, 0);
		AddPuppet("monsters\\dog\\dog_blind", 0, 90 * second, 300 * second, 18, 4, 2);

		check_text =
			"File        not closed: ends at 00:43:12.0, last seal 8.0 s earlier\n"
			"Signatures  developer build: anyone can rebuild this file\n"
			"TAS         built in, not used\n"
			"Findings    1   X6 position step of 41.3 m at 00:02:11.2\n"
			"Listed      1   X9 save from outside the recording\n"
			"Unknown     1   X10 no file list for this game\n"
			"This report lists facts found in the file. It does not decide whether a run is valid.\n";
	}

	int SegmentAt(int64_t t_us) const                 // 0 <= t_us <= length_us; the last segment holds the end of the take
	{
		for (size_t i = 0; i < segments.size(); ++i) if (t_us < segments[i].t1_us) return (int)i;
		return (int)segments.size() - 1;
	}

	// IEdModel
	void    Info         (SEdInfo& out) const override { out = info; }
	int     SegmentCount () const override { return (int)segments.size(); }
	void    Segment      (int i, SEdSegment& out) const override { if (i >= 0 && i < SegmentCount()) out = segments[i]; else memset(&out, 0, sizeof(out)); }
	int     MarkCount    () const override { return (int)marks.size(); }
	void    Mark         (int i, SEdMark& out) const override { if (i >= 0 && i < MarkCount()) out = marks[i]; else memset(&out, 0, sizeof(out)); }
	int64_t ShownTime    () const override { return m_shown; }
	int64_t PictureTime  (int64_t t_us) const override { return t_us >= held_from && t_us < held_to ? held_from - 1 : t_us; }
	int     PointLimit   () const override { return point_limit; }
	bool    Busy         (float* percent) const override
	{
		if (percent) *percent = m_busy ? 100.f * (float)(busy_calls - m_busy) / (float)busy_calls : 0.f;
		if (!m_busy) return false;
		if (--m_busy == 0) { m_level = segments[SegmentAt(m_wanted)].level; m_shown = m_wanted; }
		return true;
	}
	bool    Actor        (int64_t t_us, SEdActor& out) const override
	{
		memset(&out, 0, sizeof(out));
		if (!InLevel(t_us)) return false;
		const float w = 6.28318531f / 40, a = w * Seconds(t_us);            // x = 12 sin a, z = 8 sin 2a
		out.present = true;
		out.pos[0] = 12 * sinf(a);			out.pos[2] = 8 * sinf(2 * a);
		out.vel[0] = 12 * w * cosf(a);		out.vel[2] = 16 * w * cosf(2 * a);
		out.yaw = atan2f(out.vel[0], out.vel[2]) * 57.2957795f;
		out.pitch = 8 * sinf(3 * a);
		return true;
	}
	bool    RecCamera    (int64_t t_us, SEdRecCamera& out) const override
	{
		memset(&out, 0, sizeof(out));
		SEdActor actor;
		if (!Actor(t_us, actor)) return false;
		const float yaw = actor.yaw * 0.0174532925f, pitch = actor.pitch * 0.0174532925f;
		out.present = true;
		out.pos[0] = actor.pos[0]; out.pos[1] = actor.pos[1] + 1.6f; out.pos[2] = actor.pos[2];
		out.dir[0] = sinf(yaw) * cosf(pitch); out.dir[1] = -sinf(pitch); out.dir[2] = cosf(yaw) * cosf(pitch);
		out.top[0] = sinf(yaw) * sinf(pitch); out.top[1] =  cosf(pitch); out.top[2] = cosf(yaw) * sinf(pitch);
		out.fov = 90; out.aspect = 0.5625f;
		return true;
	}
	bool    Target       (int kind, const char* name, int ordinal, int64_t t_us, float out[3]) const override
	{
		if (kind == srmui::eLookActor)
		{
			SEdActor actor;
			if (!Actor(t_us, actor)) return false;
			out[0] = actor.pos[0]; out[1] = actor.pos[1] + 1; out[2] = actor.pos[2];
			return true;
		}
		if (kind != srmui::eLookPuppet) return false;
		for (size_t i = 0; i < puppets.size(); ++i)
			if (!strcmp(puppets[i].name, name) && puppets[i].ordinal == ordinal) return Puppet(puppets[i], t_us, out);
		return false;
	}
	bool    Pick         (const float origin[3], const float dir[3], int64_t t_us, SEdPick& out) const override
	{
		memset(&out, 0, sizeof(out));
		if (!InLevel(t_us)) return false;
		const float far_away = 1000;
		float best = RayStatic(origin, dir, far_away), p[3], d;
		if (best < far_away) out.kind = ePickPoint;
		if (Target(srmui::eLookActor, "", 0, t_us, p) && Sphere(origin, dir, p, d) && d < best) { best = d; out.kind = ePickActor; Copy(out.name, "actor"); }
		for (size_t i = 0; i < puppets.size(); ++i)
			if (Puppet(puppets[i], t_us, p) && Sphere(origin, dir, p, d) && d < best)
			{
				best = d; out.kind = ePickPuppet; out.ordinal = puppets[i].ordinal;
				Copy(out.name, puppets[i].name);
			}
		if (out.kind == ePickNothing) return false;
		for (int c = 0; c < 3; ++c) out.point[c] = origin[c] + dir[c] * best;
		out.distance = best;
		return true;
	}
	float   RayStatic    (const float origin[3], const float dir[3], float max_dist) const override
	{
		float best = max_dist;
		if (origin[1] > 0 && dir[1] < 0 && -origin[1] / dir[1] < best) best = -origin[1] / dir[1];
		float in = 0, out = max_dist;                 // where the ray enters and leaves the box
		for (int c = 0; c < 3; ++c)
		{
			if (dir[c] == 0)
			{
				if (origin[c] < kFakeWallMin[c] || origin[c] > kFakeWallMax[c]) return best;
				continue;
			}
			float a = (kFakeWallMin[c] - origin[c]) / dir[c], b = (kFakeWallMax[c] - origin[c]) / dir[c];
			if (a > b) { const float swap = a; a = b; b = swap; }
			if (a > in) in = a;
			if (b < out) out = b;
		}
		return in <= out && in < best ? in : best;
	}

	void    Show         (int64_t t_us) override
	{
		Log("Show %lld", (long long)t_us);
		t_us = t_us < 0 ? 0 : t_us > info.length_us ? info.length_us : t_us;
		const SEdSegment& s = segments[SegmentAt(t_us)];
		const bool load = s.kind == eSegLevel && s.installed && m_level != s.level;
		// Another time of the level that is loading just now does not start the load again.
		const bool same = m_busy && !strcmp(segments[SegmentAt(m_wanted)].level, s.level);
		m_wanted = t_us;
		if (!load) { m_busy = 0; m_shown = t_us; }
		else if (!same) m_busy = busy_calls;
	}
	void    SetHud       (uint32_t group_mask, bool weapon_model) override { Log("SetHud %x %d", group_mask, (int)weapon_model); }
	void    SetSound     (bool on) override { Log("SetSound %d", (int)on); }
	void    StartRender  (const SEdProject& p, int range, const SEdRenderParams& r) override
	{
		Log("StartRender %d %dx%d", range, r.width, r.height);
		memset(&job, 0, sizeof(job));
		if (range < 0 || range >= (int)p.ranges.size() || r.fps_num <= 0 || r.fps_den <= 0) { Copy(job.message, "there is no such range"); return; }
		if (range == refuse_range) { Copy(job.message, "the encoder cannot start"); return; }
		job.running = true;                           // speed keys are left out of the count
		job.frames = (p.ranges[range].t_out - p.ranges[range].t_in) * r.fps_num / (1000000LL * r.fps_den);
		Copy(job.message, "pb_agroprom_r1_1920x1080_60_001.mp4");
	}
	void    CancelRender () override { Log("CancelRender"); job.running = false; Copy(job.message, "cancelled"); }
	void    RenderCheck  (const SEdProject& p, int range, const SEdRenderParams& r, SEdRenderCheck& out) override
	{
		Log("RenderCheck %d %dx%d %d", range, r.width, r.height, r.output);
		memset(&out, 0, sizeof(out));
		if (check_pending > 0) { --check_pending; return; }
		out = check_answer;
		if (r.output == eOutTga || r.output == eOutPng) { out.encoder = 1; Copy(out.encoder_name, "image sequence"); out.message[0] = 0; }
		if (range >= 0 && range < (int)p.ranges.size() && r.fps_den > 0)
			out.frames = (p.ranges[range].t_out - p.ranges[range].t_in) * r.fps_num / (1000000LL * r.fps_den);
		out.est_seconds = (float)out.frames * 0.02f;
	}
	void    StartFrame   (const SEdProject& p, int range, int64_t t_us, const SEdRenderParams& r) override
	{
		(void)p;
		Log("StartFrame %d %lld %dx%d %d %d", range, (long long)t_us, r.width, r.height, r.output, r.audio);
		memset(&job, 0, sizeof(job));
		job.running = true; job.frames = 1;
		Copy(job.message, r.output == eOutTga ? "pb_agroprom_00-01-43.000_1920x1080.tga" : "pb_agroprom_00-01-43.000_1920x1080.png");
	}
	void    Job          (SEdJob& out) const override { out = job; }
	void    StartCheck   () override { Log("StartCheck"); m_check = check_calls; }
	bool    CheckText    (char* out, size_t cap) const override
	{
		if (cap) out[0] = 0;
		if (m_check > 0) { --m_check; return false; }
		if (cap) strncpy_s(out, cap, check_text.c_str(), _TRUNCATE);
		return true;
	}
	bool    ReadFile     (int folder, const char* name, std::string& out) override
	{
		Log("ReadFile %d %s", folder, name);
		if (folder == unreadable.first && unreadable.second == name) return false;
		const auto f = files.find(std::make_pair(folder, std::string(name)));
		if (f == files.end()) return false;
		out = f->second;
		return true;
	}
	bool    WriteFile    (int folder, const char* name, const std::string& text, bool quiet = false) override
	{
		Log("WriteFile %d %s%s", folder, name, quiet ? " quiet" : "");
		if (folder < 0 || folder >= eFolderCount || folder == refuse_write_folder || !srmui::CamNameValid(name)) return false;
		if (text.empty()) files.erase(std::make_pair(folder, std::string(name)));   // as the game's model: empty takes the file away
		else files[std::make_pair(folder, std::string(name))] = text;
		return true;
	}
	int     ListFiles    (int folder, char names[][64], int cap) override
	{
		Log("ListFiles %d", folder);
		int n = 0;
		for (auto f = files.begin(); f != files.end() && n < cap; ++f)
			if (f->first.first == folder) Copy(names[n++], f->first.second.c_str());
		return n;
	}
	int64_t FileTime     (int folder, const char* name) override
	{
		const auto f = times.find(std::make_pair(folder, std::string(name)));
		return f == times.end() ? 0 : f->second;
	}
	bool    Aside        (int folder, const char* name, char (&to)[64]) override
	{
		Log("Aside %d %s", folder, name);
		Copy(to, name);
		if (folder == unreadable.first && unreadable.second == name) return false;
		const auto f = files.find(std::make_pair(folder, std::string(name)));
		if (f == files.end()) return true;
		int n = 1;
		do snprintf(to, sizeof(to), "%s_old%d", name, n++); while (files.count(std::make_pair(folder, std::string(to))));
		files[std::make_pair(folder, std::string(to))] = f->second;
		files.erase(std::make_pair(folder, std::string(name)));
		return true;
	}
	void    CloseDemo    () override { Log("CloseDemo"); }

private:
	mutable int64_t m_shown; int64_t m_wanted;        // Busy ends the load, so it changes what is shown
	mutable std::string m_level;                      // the loaded level, empty: none yet
	mutable int m_busy, m_check;

	template <size_t N> static void Copy(char (&to)[N], const char* from) { strncpy_s(to, from, _TRUNCATE); }
	// Seconds within one round: the float stays exact enough anywhere in the take.
	static float Seconds(int64_t t_us) { return (float)(t_us % kFakePeriod) * 1e-6f; }
	void AddSegment(int kind, int64_t t1_us, const char* level)
	{
		SEdSegment s = {};
		s.kind = kind; s.t0_us = segments.empty() ? 0 : segments.back().t1_us; s.t1_us = t1_us; s.installed = true;
		Copy(s.level, level);
		segments.push_back(s);
	}
	void AddMark(int kind, int64_t t_us, const char* text)
	{
		SEdMark m = {};
		m.kind = kind; m.t_us = t_us; m.unsealed = t_us > info.sealed_us;
		Copy(m.text, text);
		marks.push_back(m);
	}
	void AddPuppet(const char* name, int ordinal, int64_t t0_us, int64_t t1_us, float x, float z, float sway)
	{
		SFakePuppet p = {};
		Copy(p.name, name);
		p.ordinal = ordinal; p.t0_us = t0_us; p.t1_us = t1_us; p.pos[0] = x; p.pos[2] = z; p.sway = sway;
		puppets.push_back(p);
	}
	void Log(const char* format, ...)
	{
		char line[256];
		va_list arguments;
		va_start(arguments, format);
		vsnprintf(line, sizeof(line), format, arguments);
		va_end(arguments);
		log.push_back(line);
	}
	bool InLevel(int64_t t_us) const                  // t_us lies in the level that is loaded
	{
		if (m_busy || t_us < 0 || t_us > info.length_us) return false;
		const SEdSegment& s = segments[SegmentAt(t_us)];
		return EdRecordedCameraSegment(s) && s.installed && m_level == s.level;
	}
	bool Puppet(const SFakePuppet& p, int64_t t_us, float out[3]) const
	{
		if (t_us < p.t0_us || t_us >= p.t1_us || !InLevel(t_us)) return false;
		out[0] = p.pos[0] + p.sway * sinf(6.28318531f / 10 * Seconds(t_us)); out[1] = p.pos[1] + 1; out[2] = p.pos[2];
		return true;
	}
	static bool Sphere(const float origin[3], const float dir[3], const float centre[3], float& out)
	{
		float b = 0, c = -kFakeRadius * kFakeRadius;
		for (int i = 0; i < 3; ++i) { const float o = centre[i] - origin[i]; b += o * dir[i]; c += o * o; }
		const float d = b * b - c;
		if (d < 0 || b <= 0) return false;
		out = b - sqrtf(d);
		return out >= 0;
	}
};

}}
