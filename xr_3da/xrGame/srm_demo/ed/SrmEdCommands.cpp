// Definitions of SrmEdCommands.h and of EdRun. No precompiled header.

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include "SrmEdCommands.h"
#include "SrmEdCamera.h"
#include "SrmEdPathEdit.h"
#include "SrmEdTimeline.h"

namespace srmd { namespace ed {

using namespace srmui;

namespace cmd_detail {

const int64_t kDefaultFrameUs = 16667;                 // a take that knows no frame length: 60 per second

struct SRun
{
	const SEdCmd& c; SEdState& s; SEdProject& p; CEdUndo& undo; IEdModel& m; SEdRunCtx& ctx;
	SRun(const SEdCmd& cmd, SEdState& state, SEdProject& project, CEdUndo& u, IEdModel& model, SEdRunCtx& context)
		: c(cmd), s(state), p(project), undo(u), m(model), ctx(context) {}
	SRun& operator=(const SRun&) = delete;
};

template <size_t N> inline void Copy(char (&to)[N], const char* from) { snprintf(to, N, "%s", from ? from : ""); }

void Say(SRun& r, int kind, const char* format, ...)
{
	char text[256];
	va_list arguments;
	va_start(arguments, format);
	vsnprintf(text, sizeof(text), format, arguments);
	va_end(arguments);
	SEdMessage message;
	message.text = text; message.kind = kind;
	r.ctx.messages.push_back(message);
}

// The edit landed: the project as it was goes to the undo list, or the open drag or gesture takes it.
bool Commit(SRun& r, const SEdProject& before)
{
	if (r.s.drag.kind != eDragNone) r.s.drag.changed = true;
	else if (!r.ctx.merge_undo) r.undo.Push(before);
	r.ctx.dirty = true; ++r.ctx.changes;
	return true;
}

int64_t Length(const IEdModel& m) { SEdInfo info = {}; m.Info(info); return info.length_us < 0 ? 0 : info.length_us > kCamMaxTime ? kCamMaxTime : info.length_us; }

int64_t FrameUs(const IEdModel& m)
{
	SEdInfo info = {};
	m.Info(info);
	return info.frame_us >= 100 && info.frame_us <= 1e6f ? (int64_t)(info.frame_us + 0.5f) : kDefaultFrameUs;
}

void Seek(SRun& r, int64_t t_us, int direction)
{
	r.s.play.t_us = EdHoldTime(r.m, t_us, direction);
	EdShowWorld(r.s, r.p, r.m, true);                        // a freeze shot in the path view shows its own time (K.2)
}

// The camera that the user sees now, for T, a switch to the free view, F and the camera bookmarks.
bool Present(SRun& r, SEdCamOut& out)
{
	EdCamera(r.s, r.p, r.m, r.s.play.t_us, r.ctx.aspect > 0 ? r.ctx.aspect : kEdDefaultAspect, out);
	return out.pose.mask != 0;
}

// The free view takes over where the present camera stands.
void FreeFromPresent(SRun& r)
{
	if (r.s.view.active == eViewFree) return;
	SEdCamOut cam;
	if (Present(r, cam))
	{
		memcpy(r.s.view.free_pos, cam.pose.pos, sizeof(cam.pose.pos));
		r.s.view.free_yaw = cam.pose.yaw_deg; r.s.view.free_pitch = cam.pose.pitch_deg; r.s.view.free_roll = cam.pose.roll_deg;
		r.s.view.free_fov = cam.pose.fov_deg;
	}
	r.s.view.roll_speed = 0;
	if (r.s.view.active != eViewPath) r.s.view.last_view = r.s.view.active;
	r.s.view.active = eViewFree;
}

const SCamShot* SelectedShot(const SEdState& s, const SEdProject& p)
{
	if ((s.sel.kind != eSelShot && s.sel.kind != eSelKeys) || s.sel.shot < 0 || s.sel.shot >= (int)p.shots.size()) return 0;
	return &p.shots[s.sel.shot];
}

bool UniqueShotName(const SEdProject& p, const char* name, int except)
{
	for (size_t i = 0; i < p.shots.size(); ++i) if ((int)i != except && !strcmp(p.shots[i].name, name)) return false;
	return true;
}

// shot1, range r1, bookmark b1: the first number that is free.
template <class T> void NextName(const std::vector<T>& list, const char* prefix, char* out, size_t cap)
{
	for (int n = 1; ; ++n)
	{
		snprintf(out, cap, "%s%d", prefix, n);
		bool used = false;
		for (size_t i = 0; i < list.size() && !used; ++i) used = !strcmp(list[i].name, out);
		if (!used) return;
	}
}

// Play forward or backward from where the playhead stands; at an end of the take or the loop it starts over.
void StartPlay(SRun& r, int direction)
{
	SEdPlay& play = r.s.play;
	if (!play.playing) play.return_us = play.t_us;
	const int64_t length = Length(r.m);
	const int range = play.loop ? play.loop_range : -1;
	const bool ranged = range >= 0 && range < (int)r.p.ranges.size();
	const int64_t lo = ranged ? r.p.ranges[range].t_in : 0, hi = ranged ? r.p.ranges[range].t_out : length;
	if (direction > 0 && play.t_us >= hi) Seek(r, lo, 1);
	if (direction < 0 && play.t_us <= lo) Seek(r, hi, -1);
	play.playing = true; play.direction = direction;
}

// What the render dialog changed for the range of this name; true when there was something.
bool DropCustom(SEdRunCtx& ctx, const char* range)
{
	for (size_t i = 0; i < ctx.render_custom.size(); ++i)
		if (!strncmp(ctx.render_custom[i].range, range, sizeof(ctx.render_custom[i].range))) { ctx.render_custom.erase(ctx.render_custom.begin() + i); return true; }
	return false;
}

// After undo or redo: the dialog's changes and the queue of "Render all" live outside the project and go by name, so
// what no range carries now is dropped. Nothing is inherited by a range that takes the name later (close review C4).
// A dropped queue entry is told in the words of the shell's loop, which tells a range deleted meanwhile (R2-C1).
void DropOrphans(SEdRunCtx& ctx, const SEdProject& p)
{
	const auto carried = [&](const char* name) {
		for (size_t i = 0; i < p.ranges.size(); ++i)
			if (!strncmp(p.ranges[i].name, name, sizeof(p.ranges[i].name))) return true;
		return false;
	};
	for (size_t i = ctx.render_custom.size(); i-- > 0;)
		if (!carried(ctx.render_custom[i].range)) ctx.render_custom.erase(ctx.render_custom.begin() + i);
	for (size_t i = 0; i < ctx.render_next.size();)              // in queue order, so the toasts come in that order
		if (carried(ctx.render_next[i].c_str())) ++i;
		else
		{
			SEdMessage skipped;
			skipped.kind = 1;
			skipped.text = "The range " + ctx.render_next[i] + " is no longer there: not rendered";
			ctx.messages.push_back(skipped);
			ctx.render_next.erase(ctx.render_next.begin() + i);
		}
}

// The begin or the end of the selected shot (finding 3 of the review): inside the take, the begin before the end, the
// keys of a path inside. Of a freeze shot the keys count from t_in, so they move with its begin.
bool ShotEnd(SRun& r, bool in_edge)
{
	if ((r.s.sel.kind != eSelShot && r.s.sel.kind != eSelKeys) || r.s.sel.shot < 0 || r.s.sel.shot >= (int)r.p.shots.size()) return false;
	SCamShot shot = r.p.shots[r.s.sel.shot];
	const int64_t t = r.c.t;
	if (t < 0 || t > Length(r.m)) { Say(r, 1, "A shot lies inside the take"); return false; }
	(in_edge ? shot.t_in : shot.t_out) = t;
	if (shot.t_out <= shot.t_in) { Say(r, 1, in_edge ? "A shot begins before its end" : "A shot ends after its begin"); return false; }
	if (EdIsPath(shot) && !shot.path.key.empty())
	{
		const int64_t first = EdPathStart(shot), last = first + shot.path.key.back().t_us;
		if (first < shot.t_in || last > shot.t_out) { Say(r, 1, "The camera keys of the shot stay inside it: from %.3f s to %.3f s", (double)first * 1e-6, (double)last * 1e-6); return false; }
	}
	SEdProject before = r.p;
	if (r.p.shots[r.s.sel.shot].t_in == shot.t_in && r.p.shots[r.s.sel.shot].t_out == shot.t_out) return false;
	r.p.shots[r.s.sel.shot] = shot;
	if (!EdProjectValid(r.p)) { r.p = before; return false; }
	return Commit(r, before);
}

// Shift and scale of the selected shot by whole microseconds (CMD_PATH_TOOL with t): EdPathTool takes float seconds.
bool ShiftOrScale(SRun& r, int tool, int64_t t)
{
	if ((r.s.sel.kind != eSelShot && r.s.sel.kind != eSelKeys) || r.s.sel.shot < 0 || r.s.sel.shot >= (int)r.p.shots.size()) return false;
	SEdProject before = r.p;
	if (tool == eToolShift)
	{
		SEdSelection whole = SEdSelection();
		whole.kind = eSelShot; whole.shot = r.s.sel.shot;
		if (!EdKeysNudge(r.p, whole, t)) return false;
		return Commit(r, before);
	}
	SCamShot& shot = r.p.shots[r.s.sel.shot];
	if (!EdIsPath(shot) || shot.path.key.size() < 2 || t <= 0 || t > kCamMaxTime) return false;
	const int64_t start = EdPathStart(shot);
	const bool out_on_key = shot.t_out == start + shot.path.key.back().t_us;
	if (!CamScaleDuration(shot.path, t)) { r.p = before; return false; }
	const int64_t last = start + shot.path.key.back().t_us;
	if (out_on_key || last > shot.t_out) shot.t_out = last;   // as EdPathTool: an end on the last key follows it
	if (last > kCamMaxTime || !EdProjectValid(r.p)) { r.p = before; return false; }
	if (before.shots[r.s.sel.shot].path.key.back().t_us == shot.path.key.back().t_us) { r.p = before; return false; }
	return Commit(r, before);
}

bool KeyField(SRun& r)
{
	const SEdCmd& c = r.c;
	SEdProject before = r.p;
	if (c.i == eFieldName)
	{
		char name[kEdNameSize];
		EdNameText(c.text, name);
		if (!*name) return false;
		if (r.s.sel.kind == eSelShot || r.s.sel.kind == eSelKeys)
		{
			if (!SelectedShot(r.s, r.p)) return false;
			if (!UniqueShotName(r.p, name, r.s.sel.shot)) { Say(r, 1, "Another shot is named %s", name); return false; }
			if (!strcmp(r.p.shots[r.s.sel.shot].name, name)) return false;
			Copy(r.p.shots[r.s.sel.shot].name, name);
		}
		else if (r.s.sel.kind == eSelRange && r.s.sel.index >= 0 && r.s.sel.index < (int)r.p.ranges.size())
		{
			// Render parameters, the dialog's changes and the names of the output files go by the range's name.
			SEdRange& range = r.p.ranges[r.s.sel.index];
			if (!strcmp(range.name, name)) return false;
			for (size_t i = 0; i < r.p.ranges.size(); ++i)
				if ((int)i != r.s.sel.index && !strcmp(r.p.ranges[i].name, name)) { Say(r, 1, "Another range is named %s", name); return false; }
			for (size_t i = 0; i < r.ctx.render_custom.size(); ++i)
				if (!strcmp(r.ctx.render_custom[i].range, range.name)) Copy(r.ctx.render_custom[i].range, name);
			for (size_t i = 0; i < r.ctx.render_next.size(); ++i)
				if (r.ctx.render_next[i] == range.name) r.ctx.render_next[i] = name;
			Copy(range.name, name);
		}
		else if (r.s.sel.kind == eSelBookmark && r.s.sel.index >= 0 && r.s.sel.index < (int)r.p.bookmarks.size())
		{
			if (!strncmp(r.p.bookmarks[r.s.sel.index].name, name, sizeof(r.p.bookmarks[0].name) - 1)) return false;
			Copy(r.p.bookmarks[r.s.sel.index].name, name);
		}
		else return false;
		return Commit(r, before);
	}
	if (c.i == eFieldShotIn || c.i == eFieldShotOut) return ShotEnd(r, c.i == eFieldShotIn);
	if (c.i >= eFieldThirdYaw && c.i <= eFieldThirdLag)
	{
		// The view, not the project: no undo step, no change mark.
		SEdView& v = r.s.view;
		const SCamView now = EdThirdViewOf(v);
		v.third_yaw = now.yaw; v.third_pitch = now.pitch; v.third_dist = now.distance; v.third_height = now.height; v.third_lag = now.lag;
		const float value = c.f[0];
		float* field = c.i == eFieldThirdYaw ? &v.third_yaw : c.i == eFieldThirdPitch ? &v.third_pitch : c.i == eFieldThirdDist ? &v.third_dist :
		               c.i == eFieldThirdHeight ? &v.third_height : &v.third_lag;
		const float lo = c.i == eFieldThirdYaw ? -1e5f : c.i == eFieldThirdPitch ? -kEdMaxPitch : c.i == eFieldThirdDist ? kEdFollowMin : c.i == eFieldThirdHeight ? -100.f : 0.f;
		const float hi = c.i == eFieldThirdYaw ? 1e5f : c.i == eFieldThirdPitch ? kEdMaxPitch : c.i == eFieldThirdDist ? kEdFollowMax : c.i == eFieldThirdHeight ? 100.f : 1.f;
		if (!EdFinite(value) || value < lo || value > hi || *field == value) return false;
		*field = value;
		return true;
	}
	if (c.i == eFieldHudScale || c.i == eFieldHudX || c.i == eFieldHudY)
	{
		if (c.t < 0 || c.t >= eHudXfCount) return false;
		SEdHudXf& x = r.p.hud_xf[(int)c.t];
		float& field = c.i == eFieldHudScale ? x.scale : c.i == eFieldHudX ? x.x : x.y;
		const float value = c.f[0];
		const bool ok = EdFinite(value) && (c.i == eFieldHudScale ? value >= kEdHudScaleMin && value <= kEdHudScaleMax :
		                                    c.i == eFieldHudX ? value >= -kEdHudMoveX && value <= kEdHudMoveX : value >= -kEdHudMoveY && value <= kEdHudMoveY);
		if (!ok || field == value || (c.i == eFieldHudScale && field == 0 && value == 1)) return false;
		field = value;
		return Commit(r, before);
	}
	if (c.i == eFieldProjectPreset)
	{
		char name[32];
		EdNameReduce(c.text, name, sizeof(name));
		if (!*name || !strcmp(r.p.preset, name)) return false;
		Copy(r.p.preset, name);
		return Commit(r, before);
	}
	if (c.i == eFieldRangePreset || c.i == eFieldRangeView)
	{
		const int index = c.i == eFieldRangePreset && c.t > 0 ? (int)std::min<int64_t>(c.t - 1, INT32_MAX) : r.s.sel.kind == eSelRange ? r.s.sel.index : -1;
		if (index < 0 || index >= (int)r.p.ranges.size()) return false;
		SEdRange& range = r.p.ranges[index];
		if (c.i == eFieldRangeView)
		{
			const int view = (int)c.f[0];
			if (view < eViewFree || view > eViewPath || view == range.fallback_view) return false;
			range.fallback_view = view;
		}
		else
		{
			char name[32];
			EdNameReduce(c.text, name, sizeof(name));
			if (!*name) return false;
			// A preset chosen anew also drops what the dialog changed for this range.
			const bool dropped = DropCustom(r.ctx, range.name);
			if (!strcmp(range.preset, name)) return dropped;
			Copy(range.preset, name);
		}
		return Commit(r, before);
	}
	if (!EdKeyField(r.p, r.s.sel, c.i, c.f[0])) return false;
	return Commit(r, before);
}

bool SpeedKey(SRun& r)
{
	const int64_t t = std::max<int64_t>(0, std::min(Length(r.m), r.c.t));
	float v = r.c.f[0];
	if (!(v > 0))
	{
		CSpeedMap map;
		map.Build(r.p.speed.empty() ? 0 : &r.p.speed[0], (int)r.p.speed.size());
		v = map.SpeedAt(t);
	}
	v = v < kSpeedMin ? kSpeedMin : v > kSpeedMax ? kSpeedMax : v;
	SEdProject before = r.p;
	std::vector<SSpeedKey>& keys = r.p.speed;
	size_t at = 0;
	while (at < keys.size() && keys[at].t_us < t - kEdSpeedKeyNear) ++at;
	if (at < keys.size() && keys[at].t_us <= t + kEdSpeedKeyNear)
	{
		if (keys[at].v == v) { r.s.sel = SEdSelection(); r.s.sel.kind = eSelSpeed; r.s.sel.index = (int)at; return false; }
		keys[at].v = v;
	}
	else
	{
		if (keys.size() >= (size_t)kSpeedMaxKeys) { Say(r, 1, "A project holds %d speed keys", kSpeedMaxKeys); return false; }
		const SSpeedKey key = { t, v };
		keys.insert(keys.begin() + at, key);
	}
	r.s.sel = SEdSelection(); r.s.sel.kind = eSelSpeed; r.s.sel.index = (int)at;
	return Commit(r, before);
}

bool RangeEdge(SRun& r, bool in_edge)
{
	const int64_t length = Length(r.m), t = std::max<int64_t>(0, std::min(length, r.c.t));
	int i = r.c.i >= 0 ? r.c.i : EdActiveRange(r.s, r.p);
	SEdProject before = r.p;
	if (i < 0 || i >= (int)r.p.ranges.size())
	{
		if (r.c.i >= 0) return false;
		if (r.p.ranges.size() >= (size_t)kEdMaxRanges) { Say(r, 1, "A project holds %d ranges", kEdMaxRanges); return false; }
		SEdRange range = {};
		NextName(r.p.ranges, "r", range.name, sizeof(range.name));
		Copy(range.preset, r.p.preset);
		range.fallback_view = eViewFirst;
		range.t_in = in_edge ? t : std::max<int64_t>(0, t - kEdNewRangeUs);
		range.t_out = in_edge ? std::min(length, t + kEdNewRangeUs) : t;
		if (range.t_out <= range.t_in) return false;
		r.p.ranges.push_back(range);
		i = (int)r.p.ranges.size() - 1;
	}
	else
	{
		SEdRange& range = r.p.ranges[i];
		if ((in_edge && t >= range.t_out) || (!in_edge && t <= range.t_in)) { Say(r, 1, in_edge ? "A range starts before its end" : "A range ends after its start"); return false; }
		int64_t& edge = in_edge ? range.t_in : range.t_out;
		if (edge == t) return false;
		edge = t;
	}
	if (r.s.drag.kind == eDragNone) { r.s.sel = SEdSelection(); r.s.sel.kind = eSelRange; r.s.sel.index = i; }
	return Commit(r, before);
}

bool ShotAdd(SRun& r)
{
	const int kind = r.c.i;
	if (kind < 0 || kind >= eShotCount) return false;
	if (r.p.shots.size() >= (size_t)kEdMaxShots) { Say(r, 1, "A project holds %d shots", kEdMaxShots); return false; }
	SEdProject before = r.p;
	SCamShot shot = {};
	NextName(r.p.shots, "shot", shot.name, sizeof(shot.name));
	shot.kind = kind;
	shot.t_in = shot.t_first = r.s.play.t_us;
	shot.t_out = std::min(Length(r.m), shot.t_in + kEdNewShotUs);
	if (kind == eShotFreeze) shot.t_first = 0;
	shot.view = kind == eShotFollow ? EdFollowView(r.s.view) : EdThirdViewOf(r.s.view);
	if (kind == eShotFirst) shot.view.lag = 0;                  // the first person kernel (K.1): unsmoothed until the user asks
	shot.path = CamDefaultPath();
	r.p.shots.push_back(shot);
	r.s.sel = SEdSelection(); r.s.sel.kind = eSelShot; r.s.sel.shot = (int)r.p.shots.size() - 1;
	return Commit(r, before);
}

bool PathSave(SRun& r)
{
	const SCamShot* selected = SelectedShot(r.s, r.p);
	char name[kCamNameSize];
	EdNameReduce(r.c.text, name, sizeof(name));
	if (!selected || !EdIsPath(*selected) || selected->path.key.empty()) { Say(r, 1, "Select a shot with camera keys first"); return false; }
	if (!CamNameValid(name)) { Say(r, 1, "A path needs a name"); return false; }
	SCamShot shot = *selected;
	if (!EdPathAnchor(shot, r.m)) Say(r, 0, "The actor is not known at the first key: the path keeps its old anchor");
	Copy(shot.path.name, name);
	std::string text;
	if (!CamWritePath(shot.path, text) || !r.m.WriteFile(eFolderCampaths, name, text)) { Say(r, 1, "The path %s could not be written", name); return false; }
	Say(r, 0, "Saved the path %s", name);
	return true;
}

bool PathLoad(SRun& r)
{
	char name[kCamNameSize];
	EdNameReduce(r.c.text, name, sizeof(name));
	std::string text;
	if (!CamNameValid(name) || !r.m.ReadFile(eFolderCampaths, name, text)) { Say(r, 1, "There is no path %s", name); return false; }
	SCamPath path;
	SCamFileError error = {};
	if (!CamParsePath(text.data(), text.size(), path, error)) { Say(r, 1, "The path %s is damaged: line %d, %s", name, error.line, error.text); return false; }
	const int64_t t = r.s.play.t_us;
	SEdActor actor = {};
	r.m.Actor(t, actor);
	if (r.c.i == eLoadInPlace && path.level[0])
	{
		// In place only on the level it was made on (H.8).
		SEdSegment seg = {};
		const int n = r.m.SegmentCount();
		for (int i = 0; i < n; ++i) { r.m.Segment(i, seg); if (EdInSegment(seg, i + 1 == n, t)) break; }
		char level[kCamNameSize];
		EdNameReduce(seg.level, level, sizeof(level));
		if (strcmp(level, path.level)) { Say(r, 1, "The path %s was made on %s: load it relative to the actor", name, path.level); return false; }
	}
	if (r.c.i == eLoadAtActor && !actor.present) { Say(r, 1, "The actor is not known here"); return false; }
	SEdProject before = r.p;
	if (!EdPathInsert(r.p, r.s.sel, path, t, r.c.i, actor)) { Say(r, 1, "The path %s does not fit into the project", name); return false; }
	Say(r, 0, r.c.i == eLoadAtActor ? "Loaded the path %s relative to the actor" : "Loaded the path %s in place", name);
	return Commit(r, before);
}

bool FrameSelection(SRun& r)
{
	float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
	int count = 0;
	const SCamShot* shot = SelectedShot(r.s, r.p);
	if (shot && EdIsPath(*shot))
		for (size_t k = 0; k < shot->path.key.size(); ++k)
		{
			if (r.s.sel.kind == eSelKeys && std::find(r.s.sel.keys.begin(), r.s.sel.keys.end(), (int)k) == r.s.sel.keys.end()) continue;
			if (!(shot->path.key[k].mask & eCamPos)) continue;
			for (int a = 0; a < 3; ++a) { lo[a] = std::min(lo[a], shot->path.key[k].pos[a]); hi[a] = std::max(hi[a], shot->path.key[k].pos[a]); }
			++count;
		}
	if (!count)
	{
		SEdActor actor = {};
		if (!r.m.Actor(r.s.play.t_us, actor) || !actor.present) { Say(r, 1, "Nothing to frame here"); return false; }
		for (int a = 0; a < 3; ++a) lo[a] = hi[a] = actor.pos[a] + (a == 1 ? 1.f : 0.f);
	}
	float centre[3], radius = 0;
	for (int a = 0; a < 3; ++a) { centre[a] = (lo[a] + hi[a]) * 0.5f; radius = std::max(radius, (hi[a] - lo[a]) * 0.5f); }
	FreeFromPresent(r);
	SCamPose pose;
	EdPoseFromAngles(r.s.view.free_pos, r.s.view.free_yaw, r.s.view.free_pitch, r.s.view.free_roll, r.s.view.free_fov, pose);
	const float distance = std::max(kEdFrameDistance, radius * 2.5f);
	for (int a = 0; a < 3; ++a) r.s.view.free_pos[a] = centre[a] - pose.dir[a] * distance;
	return true;
}

// Roll or fov: to the key under the playhead in the path view, else to the free camera.
bool Angle(SRun& r, int field, float value)
{
	if (EdKeyEditsAngles(r.s, r.p))
	{
		SEdProject before = r.p;
		if (!EdKeyField(r.p, r.s.sel, field, value)) return false;
		return Commit(r, before);
	}
	FreeFromPresent(r);
	float& at = field == eFieldRoll ? r.s.view.free_roll : r.s.view.free_fov;
	if (field == eFieldRoll) r.s.view.roll_speed = 0;
	if (at == value) return false;
	at = value;
	return true;
}

bool RenderStart(SRun& r)
{
	SEdJob job = {};
	r.m.Job(job);
	if (job.running) { Say(r, 1, "A render is running"); return false; }
	if (r.p.ranges.empty()) { Say(r, 1, "No range to render: [ and ] make one"); return false; }
	int range = r.c.i;
	if (range >= (int)r.p.ranges.size()) return false;
	// Every range of "Render all" must be able to start; each one with its own parameters, inside the take (a project
	// file may hold ranges of a longer take).
	const int first = range < 0 ? 0 : range, last = range < 0 ? (int)r.p.ranges.size() - 1 : range;
	const int64_t length = Length(r.m);
	SEdRenderParams params;
	char preset[32];
	for (int i = first; i <= last; ++i)
	{
		const char* why = "";
		if (!EdRangeInTake(r.p.ranges[i], length)) { Say(r, 1, "Cannot render %s: it does not lie inside the take", r.p.ranges[i].name); return false; }
		EdRenderParamsFor(r.p, i, r.ctx, params, preset);
		if (!EdRenderParamsValid(params, &why)) { Say(r, 1, "Cannot render %s: %s", r.p.ranges[i].name, why); return false; }
	}
	// A job may end the process (the encoder, the memory, the device): what is not saved lies on the disk before it.
	if (r.ctx.dirty) EdWriteRecovery(r.p, r.m, r.ctx);
	// The queue holds names: the ranges may be edited while the job runs. A start the model refuses (it says why in
	// the job's message) is told, and the next range starts in its place.
	for (int i = first; i <= last; ++i)
	{
		r.ctx.render_next.clear();
		for (int k = i + 1; k <= last; ++k) r.ctx.render_next.push_back(r.p.ranges[k].name);
		r.ctx.render_range = i;
		EdRenderParamsFor(r.p, i, r.ctx, params, preset);
		r.m.StartRender(r.p, i, params);
		r.m.Job(job);
		if (job.running) return true;
		Say(r, 1, "The range %s was not rendered%s%s", r.p.ranges[i].name, job.message[0] ? ": " : "", job.message);
	}
	r.ctx.render_next.clear();
	return false;
}

// The presets file as it is now, not as Open found it: ReadFile says false for "not there" and for "cannot be read"
// alike (locked, too long, an I/O error), and a file that was not read must never be written over, or every preset of
// the user is lost. False: the file is there (or may be: the list is full) and cannot be read; the reason is told.
bool PresetsNow(SRun& r, std::string& text)
{
	text.clear();
	if (r.m.ReadFile(eFolderPresets, kEdPresetsFile, text)) return true;
	text.clear();
	const int kCap = 64;
	char names[kCap][64];
	const int n = r.m.ListFiles(eFolderPresets, names, kCap);
	bool listed = n >= kCap;
	for (int i = 0; i < n && !listed; ++i) listed = !strcmp(names[i], kEdPresetsFile);
	if (listed) { Say(r, 1, "demos\\%s.ltx cannot be read: it is left as it is", kEdPresetsFile); return false; }
	return true;
}

// "Save preset" (H.8): the parameters of the range (or the project) as a preset of the user, written into the presets
// file at once; the range takes it as its preset, which drops what the dialog changed for it (one undo step).
bool PresetSave(SRun& r)
{
	char name[32];
	EdNameReduce(r.c.text, name, sizeof(name));
	const int range = r.c.i;
	if (range < -1 || range >= (int)r.p.ranges.size()) return false;
	if (!*name) { Say(r, 1, "A preset needs a name"); return false; }
	if (EdPresetIsBuiltIn(name)) { Say(r, 1, "%s is a preset of the game: choose another name", name); return false; }
	SEdRenderParams params;
	char shown[32];
	EdRenderParamsFor(r.p, range, r.ctx, params, shown);
	std::string text;
	if (!PresetsNow(r, text)) return false;
	char names[kEdMaxPresets][32];
	const int count = text.empty() ? 0 : EdPresetNames(text.data(), text.size(), names, kEdMaxPresets);
	if (count < 0) { Say(r, 1, "demos\\%s.ltx cannot be read: it is left as it is", kEdPresetsFile); return false; }
	bool known = false;
	for (int i = 0; i < count && !known; ++i) known = !strcmp(names[i], name);
	if (!known && count >= kEdMaxPresets) { Say(r, 1, "demos\\%s.ltx holds %d presets: delete one first", kEdPresetsFile, kEdMaxPresets); return false; }
	const char* why = "";
	if (!EdRenderParamsValid(params, &why)) { Say(r, 1, "Cannot keep these parameters: %s", why); return false; }
	if (!EdPresetWrite(params, name, text) || !r.m.WriteFile(eFolderPresets, kEdPresetsFile, text)) { Say(r, 1, "The preset %s could not be written", name); return false; }
	r.ctx.presets_text = text;
	Say(r, 0, "Saved the preset %s: it holds for every demo", name);
	SEdProject before = r.p;
	char (&preset)[32] = range >= 0 ? r.p.ranges[range].preset : r.p.preset;
	if (range >= 0) DropCustom(r.ctx, r.p.ranges[range].name);
	if (!strcmp(preset, name)) return true;
	Copy(preset, name);
	return Commit(r, before);
}

bool PresetDelete(SRun& r)
{
	char name[32];
	EdNameReduce(r.c.text, name, sizeof(name));
	if (EdPresetIsBuiltIn(name)) { Say(r, 1, "%s is a preset of the game: it cannot be deleted", name); return false; }
	std::string text;
	if (!PresetsNow(r, text)) return false;
	if (!*name || !EdPresetDelete(name, text)) { Say(r, 1, "There is no preset %s", name); return false; }
	if (!r.m.WriteFile(eFolderPresets, kEdPresetsFile, text)) { Say(r, 1, "demos\\%s.ltx could not be written", kEdPresetsFile); return false; }
	r.ctx.presets_text = text;
	int users = 0;
	for (size_t i = 0; i < r.p.ranges.size(); ++i) users += !strcmp(r.p.ranges[i].preset, name);
	if (users) Say(r, 0, "Deleted the preset %s: %d range%s of this project render%s with the project's preset now", name, users, users == 1 ? "" : "s", users == 1 ? "s" : "");
	else Say(r, 0, "Deleted the preset %s", name);
	return true;
}

// "Frame" of the render dialog (extra K.5): one picture at the playhead with the dialog's parameters, as an image.
bool RenderFrame(SRun& r)
{
	SEdJob job = {};
	r.m.Job(job);
	if (job.running) { Say(r, 1, "A render is running"); return false; }
	const int range = r.c.i;
	if (range < -1 || range >= (int)r.p.ranges.size()) return false;
	SEdRenderParams params;
	char preset[32];
	EdRenderParamsFor(r.p, range, r.ctx, params, preset);
	if (params.output != eOutTga && params.output != eOutPng) params.output = eOutPng;
	params.audio = eAudioOff;
	const char* why = "";
	if (!EdRenderParamsValid(params, &why)) { Say(r, 1, "Cannot write the picture: %s", why); return false; }
	const int64_t t = std::max<int64_t>(0, std::min(Length(r.m), r.c.t));
	r.ctx.render_next.clear();
	r.ctx.render_range = range;
	r.m.StartFrame(r.p, range, t, params);
	r.m.Job(job);
	if (job.running) return true;
	if (job.message[0] && job.frames == 0) Say(r, 1, "The picture was not written: %s", job.message);
	return false;
}

// The text of a project file: in file time (SrmEdProject.h).
bool WriteForFile(const SEdProject& p, const IEdModel& m, std::string& text)
{
	SEdProject file = p;
	EdProjectToFile(file, m);
	return EdProjectWrite(file, text);
}

// The recovery copy, or the project file of another take (H.8: opened only when the user asks). Either becomes the
// project of the open take: its id and name, so that a save does not write another take's id.
bool OpenCopy(SRun& r, bool recovery)
{
	std::string text;
	SEdProject loaded;
	SCamFileError error = {};
	bool& offered = recovery ? r.ctx.recovery : r.ctx.foreign;
	if (!r.m.ReadFile(recovery ? eFolderRecovery : eFolderProjects, recovery ? r.ctx.recovery_name : r.ctx.project_name, text) || text.empty() || !EdProjectParse(text.data(), text.size(), loaded, error))
	{
		Say(r, 1, recovery ? "The recovery copy cannot be read" : "The project file cannot be read");
		offered = recovery;                                      // a copy stays offered: a save then moves it aside and does not delete it
		return false;
	}
	EdProjectToDemo(loaded, r.m);
	SEdInfo info = {};
	r.m.Info(info);
	memcpy(loaded.take_id, info.take_id, sizeof(loaded.take_id));
	Copy(loaded.take_name, info.name);
	SEdProject before = r.p;
	r.p = loaded;
	offered = false;
	r.s.sel = SEdSelection();
	Say(r, 0, recovery ? "Opened the recovery copy" : "Opened the project of another take");
	std::string outside;
	if (EdOutsideTakeText(r.p, Length(r.m), outside)) Say(r, 1, "%s", outside.c_str());
	return Commit(r, before);
}

// <name>_old<n>: a file that was moved aside.
bool AsideName(const char* name)
{
	size_t n = strlen(name);
	while (n && name[n - 1] >= '0' && name[n - 1] <= '9') --n;
	return name[n] && n > 4 && !strncmp(name + n - 4, "_old", 4);
}

// The copy that was offered and not opened gets out of the way of the files written now. It stays on offer.
bool KeepOffered(IEdModel& m, SEdRunCtx& ctx)
{
	char to[64];
	if (!m.Aside(eFolderRecovery, ctx.recovery_name, to)) return false;
	Copy(ctx.recovery_name, to);
	SEdMessage message;
	message.text = "The recovery copy that was not opened is kept as " + std::string(to);
	message.kind = 0;
	ctx.messages.push_back(message);
	return true;
}

bool Run(SRun& r)
{
	const SEdCmd& c = r.c;
	SEdState& s = r.s;
	SEdProject& p = r.p;
	IEdModel& m = r.m;
	SEdProject before;                                         // the handlers that edit fill it first
	switch (c.id)
	{
	case CMD_NONE: case CMD_COUNT: return false;
	// ---- the clock
	case CMD_PLAY:
		if (s.play.playing) { s.play.playing = false; return true; }
		StartPlay(r, 1);
		return true;
	case CMD_PLAY_BACK:
		if (s.play.playing && s.play.direction < 0) { s.play.playing = false; return true; }
		StartPlay(r, -1);
		return true;
	case CMD_STOP_RETURN:
		s.play.playing = false;
		Seek(r, s.play.return_us, s.play.return_us < s.play.t_us ? -1 : 1);
		return true;
	case CMD_STEP:
		if (!c.i) return false;
		s.play.playing = false;
		Seek(r, s.play.t_us + c.i * FrameUs(m), c.i);
		return true;
	case CMD_SEEK: Seek(r, c.t, c.t < s.play.t_us ? -1 : 1); return true;
	case CMD_HOME: Seek(r, 0, 1); return true;
	case CMD_END: Seek(r, Length(m), -1); return true;
	case CMD_SPEED_STEP: {
		const int now = EdPlaySpeedIndex(s.play.speed), to = std::max(0, std::min(kEdPlaySpeeds - 1, now + c.i));
		if (kEdPlaySpeed[to] == s.play.speed) return false;
		s.play.speed = kEdPlaySpeed[to];
		return true; }
	case CMD_LOOP:
		s.play.loop = !s.play.loop;
		s.play.loop_range = EdActiveRange(s, p);
		return true;
	// ---- views
	case CMD_VIEW:
		if (c.i < eViewFree || c.i > eViewPath) return false;
		if (c.i == eViewFree) { FreeFromPresent(r); return true; }
		if (c.i == eViewFollow && !r.ctx.follow_set)
		{
			SEdActor actor = {};
			if (m.Actor(s.play.t_us, actor) && actor.present) { s.view.follow_yaw = actor.yaw; r.ctx.follow_set = true; }
		}
		if (c.i == eViewPath && s.view.active != eViewPath) s.view.last_view = s.view.active;
		s.view.active = c.i;
		return true;
	case CMD_PATH_VIEW:
		if (s.view.active == eViewPath) s.view.active = s.view.last_view >= eViewFree && s.view.last_view < eViewPath ? s.view.last_view : eViewFirst;
		else { s.view.last_view = s.view.active; s.view.active = eViewPath; }
		return true;
	case CMD_FRAME_SELECTION: return FrameSelection(r);
	case CMD_ROLL_LEVEL: return Angle(r, eFieldRoll, 0);
	case CMD_FOV_RESET: {
		SEdRecCamera rec = {};
		float fov = 90;
		if (m.RecCamera(s.play.t_us, rec) && rec.present && rec.fov >= 1 && rec.fov <= 170) fov = rec.fov;
		return Angle(r, eFieldFov, fov); }
	case CMD_CAM_GO: {
		if (c.i < 0 || c.i > 3) return false;
		const SEdCamMark& mark = p.cam[c.i];
		if (!mark.set) { Say(r, 1, "Camera bookmark %d is empty: Ctrl+F%d stores one", c.i + 1, c.i + 1); return false; }
		if (s.view.active != eViewFree && s.view.active != eViewPath) s.view.last_view = s.view.active;
		s.view.active = eViewFree;
		memcpy(s.view.free_pos, mark.pos, sizeof(mark.pos));
		s.view.free_yaw = mark.yaw; s.view.free_pitch = mark.pitch; s.view.free_roll = mark.roll; s.view.free_fov = mark.fov; s.view.roll_speed = 0;
		return true; }
	case CMD_CAM_STORE: {
		if (c.i < 0 || c.i > 3) return false;
		SEdCamOut cam;
		if (!Present(r, cam)) { Say(r, 1, "No camera here to store"); return false; }
		before = p;
		SEdCamMark& mark = p.cam[c.i];
		mark.set = true;
		memcpy(mark.pos, cam.pose.pos, sizeof(mark.pos));
		mark.yaw = cam.pose.yaw_deg; mark.pitch = cam.pose.pitch_deg; mark.roll = cam.pose.roll_deg;
		mark.fov = cam.pose.fov_deg < 1 ? 1 : cam.pose.fov_deg > 170 ? 170 : cam.pose.fov_deg;
		if (!EdProjectValid(p)) { p = before; return false; }
		Say(r, 0, "Stored camera bookmark %d", c.i + 1);
		return Commit(r, before); }
	// ---- keys and shots
	case CMD_KEY_SET: {
		SEdCamOut cam;
		if (!Present(r, cam)) { Say(r, 1, "No picture here: a camera key needs a level"); return false; }
		before = p;
		if (!EdKeySet(p, s.sel, s.play.t_us, cam.pose, cam.pose.fov_deg, eCamAll))
		{
			if (EdKeyCount(p) >= (size_t)kEdMaxKeys) Say(r, 1, "The project holds %d camera keys in all shots", kEdMaxKeys);
			return false;
		}
		return Commit(r, before); }
	case CMD_KEY_SELECT: {
		const SCamShot* shot = SelectedShot(s, p);
		if (!shot || !EdIsPath(*shot) || c.i < 0 || c.i >= (int)shot->path.key.size()) return false;
		if (c.f[0] != 0 && s.sel.kind == eSelKeys)
		{
			if (std::find(s.sel.keys.begin(), s.sel.keys.end(), c.i) != s.sel.keys.end()) return false;
			s.sel.keys.insert(std::lower_bound(s.sel.keys.begin(), s.sel.keys.end(), c.i), c.i);
		}
		else s.sel.keys.assign(1, c.i);
		s.sel.kind = eSelKeys;
		return true; }
	case CMD_KEY_NEXT: case CMD_KEY_PREV: {
		const bool next = c.id == CMD_KEY_NEXT;
		int best_shot = -1, best_key = -1;
		int64_t best = next ? INT64_MAX : INT64_MIN;
		for (size_t i = 0; i < p.shots.size(); ++i)
		{
			if (p.shots[i].kind != eShotPath) continue;             // keys of a freeze shot are in film time
			for (size_t k = 0; k < p.shots[i].path.key.size(); ++k)
			{
				const int64_t t = EdKeyTime(p, (int)i, (int)k);
				if (next ? (t > s.play.t_us && t < best) : (t < s.play.t_us && t > best)) { best = t; best_shot = (int)i; best_key = (int)k; }
			}
		}
		if (best_shot < 0) return false;
		s.play.playing = false;
		Seek(r, best, next ? 1 : -1);
		s.sel = SEdSelection(); s.sel.kind = eSelKeys; s.sel.shot = best_shot; s.sel.keys.assign(1, best_key);
		return true; }
	case CMD_KEY_NUDGE: {
		const int64_t delta = c.i ? c.i * FrameUs(m) : c.t;
		if (!delta) return false;
		before = p;
		if (!EdKeysNudge(p, s.sel, delta)) return false;
		return Commit(r, before); }
	case CMD_KEY_FIELD: return KeyField(r);
	case CMD_KEY_CHANNEL:
		before = p;
		if (!EdKeyChannels(p, s.sel, (uint32_t)c.i)) return false;
		return Commit(r, before);
	case CMD_LOOK_TARGET:
		if (s.sel.kind != eSelKeys) { Say(r, 1, "Select a camera key first"); return false; }
		before = p;
		if (!EdKeyLook(p, s.sel, r.ctx.pick_valid && r.ctx.pick.kind != ePickNothing ? &r.ctx.pick : 0)) return false;
		return Commit(r, before);
	case CMD_SHOT_ADD: return ShotAdd(r);
	case CMD_SHOT_SELECT:
		if (c.i < 0 || c.i >= (int)p.shots.size()) return false;
		s.sel = SEdSelection(); s.sel.kind = eSelShot; s.sel.shot = c.i;
		return true;
	case CMD_SHOT_PLAY: {
		const SCamShot* shot = SelectedShot(s, p);
		int i = shot ? s.sel.shot : EdShotAt(p, s.play.t_us);
		if (i < 0) return false;
		s.play.return_us = s.play.t_us;
		// H.5: from the first key of a path shot, else from its begin.
		const SCamShot& played = p.shots[i];
		Seek(r, played.kind == eShotPath && !played.path.key.empty() ? EdKeyTime(p, i, 0) : played.t_in, 1);
		if (s.view.active != eViewPath) { s.view.last_view = s.view.active; s.view.active = eViewPath; }
		s.play.playing = true; s.play.direction = 1;
		return true; }
	case CMD_PATH_TOOL: {
		if ((c.i == eToolShift || c.i == eToolScale) && c.t != 0) return ShiftOrScale(r, c.i, c.t);
		float arg[4] = { c.f[0], c.f[1], c.f[2], c.f[3] };
		if (c.i == eToolMoveHere)
		{
			SEdCamOut cam;
			if (!Present(r, cam)) return false;
			arg[0] = cam.pose.pos[0]; arg[1] = cam.pose.pos[1]; arg[2] = cam.pose.pos[2]; arg[3] = cam.pose.yaw_deg;
		}
		before = p;
		if (!EdPathTool(p, s.sel, c.i, arg)) return false;
		return Commit(r, before); }
	case CMD_PATH_SAVE: return PathSave(r);
	case CMD_PATH_LOAD: return PathLoad(r);
	case CMD_SPEED_KEY_SET: return SpeedKey(r);
	case CMD_BOOKMARK_ADD: {
		if (p.bookmarks.size() >= (size_t)kEdMaxBookmarks) { Say(r, 1, "A project holds %d bookmarks", kEdMaxBookmarks); return false; }
		before = p;
		SEdBookmark b = {};
		NextName(p.bookmarks, "b", b.name, sizeof(b.name));
		b.t_us = s.play.t_us;
		size_t at = 0;
		while (at < p.bookmarks.size() && p.bookmarks[at].t_us <= b.t_us) ++at;
		p.bookmarks.insert(p.bookmarks.begin() + at, b);
		s.sel = SEdSelection(); s.sel.kind = eSelBookmark; s.sel.index = (int)at;
		return Commit(r, before); }
	case CMD_BOOKMARK_NEXT: {
		if (p.bookmarks.empty()) return false;
		size_t best = 0;                                         // the first after the playhead, else round to the earliest
		int64_t found = INT64_MAX;
		for (size_t i = 0; i < p.bookmarks.size(); ++i) if (p.bookmarks[i].t_us > s.play.t_us && p.bookmarks[i].t_us < found) { found = p.bookmarks[i].t_us; best = i; }
		if (found == INT64_MAX) for (size_t i = 0; i < p.bookmarks.size(); ++i) if (p.bookmarks[i].t_us < p.bookmarks[best].t_us) best = i;
		Seek(r, p.bookmarks[best].t_us, 1);
		s.sel = SEdSelection(); s.sel.kind = eSelBookmark; s.sel.index = (int)best;
		return true; }
	case CMD_RANGE_IN: return RangeEdge(r, true);
	case CMD_RANGE_OUT: return RangeEdge(r, false);
	case CMD_EVENT_NEXT: case CMD_EVENT_PREV: {
		const bool next = c.id == CMD_EVENT_NEXT;
		int64_t best = next ? INT64_MAX : INT64_MIN;
		for (int i = 0, n = m.MarkCount(); i < n; ++i)
		{
			SEdMark mark;
			m.Mark(i, mark);
			const int64_t t = EdHoldTime(m, mark.t_us, 1);       // a mark in a gap stands at its end, as on the time line
			if (next ? (t > s.play.t_us && t < best) : (t < s.play.t_us && t > best)) best = t;
		}
		if (best == INT64_MAX || best == INT64_MIN) return false;
		Seek(r, best, 1);
		return true; }
	case CMD_SELECT: {
		const int kind = (int)c.f[0];
		const size_t count = kind == eSelSpeed ? p.speed.size() : kind == eSelRange ? p.ranges.size() : kind == eSelBookmark ? p.bookmarks.size() : 0;
		if (kind == eSelNone) { s.sel = SEdSelection(); return true; }
		if (c.i < 0 || (size_t)c.i >= count) return false;
		s.sel = SEdSelection(); s.sel.kind = kind; s.sel.index = c.i;
		return true; }
	case CMD_SELECT_ALL: {
		const int i = SelectedShot(s, p) ? s.sel.shot : EdShotAt(p, s.play.t_us);
		if (i < 0 || !EdIsPath(p.shots[i]) || p.shots[i].path.key.empty()) return false;
		s.sel = SEdSelection(); s.sel.kind = eSelKeys; s.sel.shot = i;
		for (int k = 0; k < (int)p.shots[i].path.key.size(); ++k) s.sel.keys.push_back(k);
		return true; }
	case CMD_DELETE: {
		before = p;
		const int range = s.sel.kind == eSelRange ? s.sel.index : -1;
		if (!EdKeysDelete(p, s.sel)) return false;
		if (range >= 0 && range < (int)before.ranges.size())
		{
			// What the dialog changed for a deleted range must not pass to a later range of its name.
			DropCustom(r.ctx, before.ranges[range].name);
			if (r.ctx.render_range == range) r.ctx.render_range = -1;
			else if (r.ctx.render_range > range) --r.ctx.render_range;
		}
		return Commit(r, before); }
	// ---- clipboard
	case CMD_COPY:
		if (!EdKeysCopy(p, s.sel, r.ctx.clip, &m)) return false;
		Say(r, 0, s.sel.kind == eSelShot ? "Copied the shot" : "Copied %d keys", (int)s.sel.keys.size());
		return true;
	case CMD_PASTE:
		if (r.ctx.clip.empty()) return false;
		before = p;
		if (!EdKeysPaste(p, s.sel, r.ctx.clip, s.play.t_us, &m)) { Say(r, 1, "Cannot paste here"); return false; }
		return Commit(r, before);
	case CMD_DUPLICATE: {
		std::string clip;
		if (!EdKeysCopy(p, s.sel, clip, &m)) return false;
		const SCamShot* shot = SelectedShot(s, p);
		int64_t at = shot->t_out;                               // a shot follows itself
		if (s.sel.kind == eSelKeys) at = EdKeyTime(p, s.sel.shot, s.sel.keys.back()) + 1000000;
		before = p;
		if (!EdKeysPaste(p, s.sel, clip, at, &m)) { Say(r, 1, "Cannot duplicate here"); return false; }
		return Commit(r, before); }
	// ---- the project
	case CMD_HUD: s.hud = !s.hud; return true;
	case CMD_HUD_GROUP:
		if (c.i < 0 || c.i > 17) return false;
		before = p;
		if (c.i == 0) p.hud_model = !p.hud_model;
		else p.hud_groups ^= 1u << c.i;
		return Commit(r, before);
	case CMD_GRID: s.grid = !s.grid; return true;
	case CMD_EFFECTS:
		s.effects_open = !s.effects_open;
		if (s.effects_open) { r.ctx.panels_hidden = false; s.plugin_open = false; }
		return true;
	case CMD_PLUGIN:
		// It has the right column for itself: the effects make room, and it for them and for the inspector.
		if (!s.plugin) return false;
		if (c.i == 1) { s.plugin_wide = !s.plugin_wide; return true; }
		s.plugin_open = !s.plugin_open || r.ctx.panels_hidden;
		if (s.plugin_open) { r.ctx.panels_hidden = false; s.effects_open = false; }
		return true;
	case CMD_FX_BYPASS: s.effects_bypass = !s.effects_bypass; return true;
	case CMD_FX_SET:
		if (!EdFxValueValid(c.i, c.f[0]) || p.effectors.v[c.i] == c.f[0]) return false;
		before = p; p.effectors.v[c.i] = c.f[0];
		return Commit(r, before);
	case CMD_FX_RESET: {
		if (c.i < 0 || c.i >= FxGroups) return false;
		before = p;
		bool changed = false;
		for (int i = 0; i < FxCount; ++i)
			if (FxInfo(i).group == c.i && p.effectors.v[i] != FxInfo(i).initial)
			{ p.effectors.v[i] = FxInfo(i).initial; changed = true; }
		return changed && Commit(r, before); }
	case CMD_FX_MOVE: {
		if (c.i < 0 || c.i >= FxLayerCount || c.t < 0 || c.t >= FxLayerCount || c.i == c.t) return false;
		before = p;
		const int to = (int)c.t, step = to > c.i ? 1 : -1;
		for (int i = c.i; i != to; i += step)
			std::swap(p.effectors.order[i], p.effectors.order[i + step]);
		return Commit(r, before); }
	case CMD_FX_ORDER_RESET:
		if (FxOrderDefault(p.effectors)) return false;
		before = p;
		for (int i = 0; i < FxLayerCount; ++i) p.effectors.order[i] = (unsigned char)i;
		return Commit(r, before);
	case CMD_TRAIL: s.trail = !s.trail; return true;
	case CMD_PANEL:
		if (c.i == 0) s.show_outline = !s.show_outline;
		else if (c.i == 1 && s.plugin_open) { s.plugin_open = false; s.show_inspector = true; }
		else if (c.i == 1) s.show_inspector = !s.show_inspector;
		else if (c.i == 2) r.ctx.panels_hidden = !r.ctx.panels_hidden;
		else return false;
		return true;
	case CMD_UNDO: case CMD_REDO:
		if (!(c.id == CMD_UNDO ? r.undo.Undo(p) : r.undo.Redo(p))) return false;
		EdSelectionFix(s.sel, p);
		DropOrphans(r.ctx, p);
		r.ctx.dirty = true; ++r.ctx.changes;
		return true;
	case CMD_SAVE: {
		std::string text;
		char to[64];
		// What could not be read at the open may be the whole work of the user.
		if (r.ctx.unread && !m.Aside(eFolderProjects, r.ctx.project_name, to)) { Say(r, 1, "Not saved: %s is there and another program holds it", r.ctx.project_name); return false; }
		if (r.ctx.unread && strcmp(to, r.ctx.project_name)) Say(r, 0, "The project that could not be read is kept as %s", to);
		r.ctx.unread = false;
		if (!WriteForFile(p, m, text) || !m.WriteFile(eFolderProjects, r.ctx.project_name, text)) { Say(r, 1, "The project could not be saved"); return false; }
		// A recovery copy of this project is older than the file now: empty means none (Open offers no empty copy). One that was
		// offered and not opened holds other work: it is kept.
		const bool kept = r.ctx.recovery && (AsideName(r.ctx.recovery_name) || KeepOffered(m, r.ctx));
		if (!r.ctx.recovery || (kept && strcmp(r.ctx.recovery_name, r.ctx.project_name))) m.WriteFile(eFolderRecovery, r.ctx.project_name, std::string());
		if (!r.ctx.recovery && strcmp(r.ctx.recovery_name, r.ctx.project_name))
		{
			m.WriteFile(eFolderRecovery, r.ctx.recovery_name, std::string());
			Copy(r.ctx.recovery_name, r.ctx.project_name);
		}
		r.ctx.dirty = false; r.ctx.foreign = false;
		Say(r, 0, "Saved %s", r.ctx.project_name);
		return true; }
	// ---- dialogs
	case CMD_RENDER_DIALOG: s.dialog = s.dialog == eDialogRender ? eDialogNone : eDialogRender; return true;
	case CMD_RENDER_START: return RenderStart(r);
	case CMD_RENDER_CANCEL: {
		SEdJob job = {};
		m.Job(job);
		r.ctx.render_next.clear();
		if (!job.running) return false;
		m.CancelRender();
		return true; }
	case CMD_CHECK:
		if (!g_ed_extras) return false;
		m.StartCheck();
		r.ctx.checking = true; r.ctx.check_text.clear();
		s.dialog = eDialogCheck;
		return true;
	case CMD_ESCAPE:
		if (s.drag.kind != eDragNone)
		{
			if (s.drag.kind != eDragPlayhead && s.drag.changed) { p = s.drag.before; ++r.ctx.changes; }
			s.drag = SEdDrag();
			return true;
		}
		s.dialog = s.dialog != eDialogNone ? eDialogNone : eDialogMenu;
		return true;
	case CMD_MENU:
		switch (c.i)
		{
		case eMenuResume: s.dialog = eDialogNone; return true;
		case eMenuSave: { s.dialog = eDialogNone; const SEdCmd save = EdCmd(CMD_SAVE); SRun inner(save, s, p, r.undo, m, r.ctx); return Run(inner); }
		case eMenuKeys: s.dialog = eDialogHelp; r.ctx.help_page = 0; return true;
		case eMenuHelp: s.dialog = eDialogHelp; r.ctx.help_page = 1; return true;
		case eMenuRecovery: s.dialog = eDialogNone; return OpenCopy(r, true);
		case eMenuForeign: s.dialog = eDialogNone; return OpenCopy(r, false);
		case eMenuCloseDemo:
			// Unsaved changes: "Save and close", "Close without saving", "Back" (the TAS editor asks the same).
			if (r.ctx.dirty) { s.dialog = eDialogCloseAsk; return true; }
			// fall through
		case eMenuCloseNoSave: { const SEdCmd close = EdCmd(CMD_CLOSE_DEMO); SRun inner(close, s, p, r.undo, m, r.ctx); return Run(inner); }
		case eMenuSaveAndClose: {
			s.dialog = eDialogNone;
			const SEdCmd save = EdCmd(CMD_SAVE);
			SRun saving(save, s, p, r.undo, m, r.ctx);
			if (!Run(saving)) return false;                      // it says why; the demo stays open
			const SEdCmd close = EdCmd(CMD_CLOSE_DEMO);
			SRun closing(close, s, p, r.undo, m, r.ctx);
			return Run(closing); }
		}
		return false;
	case CMD_PRESET_SAVE: return PresetSave(r);
	case CMD_PRESET_DELETE: return PresetDelete(r);
	case CMD_RENDER_FRAME: return RenderFrame(r);
	case CMD_CLOSE_DEMO:
		if (r.ctx.dirty) EdWriteRecovery(p, m, r.ctx);
		m.CloseDemo();
		r.ctx.close = true;
		s.dialog = eDialogNone;
		return true;
	}
	return false;
}

}   // namespace cmd_detail

SEdCmd EdCmd(EEdCmd id, int i, int64_t t, float f0)
{
	SEdCmd c;
	memset(&c, 0, sizeof(c));
	c.id = id; c.i = i; c.t = t; c.f[0] = f0;
	return c;
}

void EdRunCtxReset(SEdRunCtx& ctx, const SEdProject& p, const IEdModel& m)
{
	ctx = SEdRunCtx();
	ctx.aspect = kEdDefaultAspect;
	memset(&ctx.pick, 0, sizeof(ctx.pick));
	ctx.pick_valid = false;
	ctx.render_range = -1;
	ctx.merge_undo = ctx.dirty = ctx.panels_hidden = ctx.close = ctx.follow_set = ctx.checking = ctx.recovery = ctx.foreign = ctx.unread = false;
	ctx.changes = ctx.copied = 0;
	ctx.help_page = 0;
	EdProjectName(p, ctx.project_name, sizeof(ctx.project_name));
	EdProjectName(p, ctx.recovery_name, sizeof(ctx.recovery_name));
	(void)m;
}

bool EdWriteRecovery(const SEdProject& p, IEdModel& m, SEdRunCtx& ctx, bool quiet)
{
	std::string text;
	const bool offered = ctx.recovery && !strcmp(ctx.recovery_name, ctx.project_name);
	if (cmd_detail::WriteForFile(p, m, text) && (!offered || cmd_detail::KeepOffered(m, ctx)) && m.WriteFile(eFolderRecovery, ctx.project_name, text, quiet)) { ctx.copied = ctx.changes; return true; }
	SEdMessage message;
	message.text = "The recovery copy could not be written";
	message.kind = 1;
	ctx.messages.push_back(message);
	return false;
}

EEdFound EdFindProject(IEdModel& m, int folder, const char* present, const uint8_t (&take_id)[16], char (&name)[64], SEdProject& p, srmui::SCamFileError& error)
{
	const int kCap = 4096;
	std::vector<char> room(kCap * 64);
	char (*const names)[64] = (char (*)[64])&room[0];
	const int n = m.ListFiles(folder, names, kCap);
	snprintf(name, sizeof(name), "%s", present);
	EEdFound found = eFoundNothing;
	std::string text;
	if (m.ReadFile(folder, present, text))
	{
		if (!text.empty())
			found = !EdProjectParse(text.data(), text.size(), p, error) ? eFoundBad : memcmp(p.take_id, take_id, sizeof(p.take_id)) ? eFoundForeign : eFoundOwn;
	}
	else
		for (int i = 0; i < n; ++i) if (!strcmp(names[i], present)) found = eFoundUnread;
	if (found == eFoundOwn) EdProjectToDemo(p, m);
	if (found != eFoundNothing && found != eFoundForeign) return found;
	int64_t newest = 0;
	for (int i = 0; i < n; ++i)
	{
		if (strncmp(names[i], present, 9) || !strcmp(names[i], present) || cmd_detail::AsideName(names[i])) continue;   // 8 hex digits and _
		const int64_t time = m.FileTime(folder, names[i]);
		SEdProject other;
		srmui::SCamFileError ignored = {};
		if ((found == eFoundOwn && time <= newest) || !m.ReadFile(folder, names[i], text) || text.empty() ||
				!EdProjectParse(text.data(), text.size(), other, ignored) || memcmp(other.take_id, take_id, sizeof(other.take_id))) continue;
		p = other;
		EdProjectToDemo(p, m);
		snprintf(name, sizeof(name), "%s", names[i]);
		newest = time;
		found = eFoundOwn;
	}
	return found;
}

bool EdRunWith(const SEdCmd& c, SEdState& s, SEdProject& p, CEdUndo& undo, IEdModel& m, SEdRunCtx& ctx)
{
	cmd_detail::SRun r(c, s, p, undo, m, ctx);
	return cmd_detail::Run(r);
}

bool EdRun(const SEdCmd& c, SEdState& s, SEdProject& p, CEdUndo& undo, IEdModel& m)
{
	static SEdRunCtx& ctx = *new SEdRunCtx();                    // never destroyed, like the path cache
	static bool reset = false;
	char name[sizeof(ctx.project_name)];
	EdProjectName(p, name, sizeof(name));
	if (!reset || strcmp(name, ctx.project_name)) { EdRunCtxReset(ctx, p, m); reset = true; }   // another project: a context of its own
	return EdRunWith(c, s, p, undo, m, ctx);
}

int64_t EdKeyTime(const SEdProject& p, int shot, int key)
{
	if (shot < 0 || shot >= (int)p.shots.size() || key < 0 || key >= (int)p.shots[shot].path.key.size()) return -1;
	return EdPathStart(p.shots[shot]) + p.shots[shot].path.key[key].t_us;
}

bool EdKeyEditsAngles(const SEdState& s, const SEdProject& p)
{
	return s.view.active == eViewPath && s.sel.kind == eSelKeys && s.sel.keys.size() == 1 && s.sel.shot >= 0 && s.sel.shot < (int)p.shots.size() &&
	       p.shots[s.sel.shot].kind == eShotPath && EdKeyTime(p, s.sel.shot, s.sel.keys[0]) == s.play.t_us;
}

int64_t EdHoldTime(const IEdModel& m, int64_t t_us, int direction)
{
	const CEdTimeAxis axis(m);
	t_us = t_us < 0 ? 0 : t_us > axis.Length() ? axis.Length() : t_us;
	if (const int64_t* gap = axis.GapAt(t_us)) t_us = direction < 0 && gap[0] > 0 ? gap[0] - 1 : gap[1];
	return t_us;
}

void EdSelectionFix(SEdSelection& sel, const SEdProject& p)
{
	const int shots = (int)p.shots.size();
	switch (sel.kind)
	{
	case eSelShot: if (sel.shot < 0 || sel.shot >= shots) sel = SEdSelection(); break;
	case eSelKeys: {
		if (sel.shot < 0 || sel.shot >= shots) { sel = SEdSelection(); break; }
		const int n = (int)p.shots[sel.shot].path.key.size();
		std::vector<int> keys;
		for (size_t i = 0; i < sel.keys.size(); ++i) if (sel.keys[i] >= 0 && sel.keys[i] < n) keys.push_back(sel.keys[i]);
		sel.keys.swap(keys);
		if (sel.keys.empty()) sel.kind = eSelShot;
		break; }
	case eSelSpeed: if (sel.index < 0 || sel.index >= (int)p.speed.size()) sel = SEdSelection(); break;
	case eSelRange: if (sel.index < 0 || sel.index >= (int)p.ranges.size()) sel = SEdSelection(); break;
	case eSelBookmark: if (sel.index < 0 || sel.index >= (int)p.bookmarks.size()) sel = SEdSelection(); break;
	default: sel = SEdSelection(); break;
	}
}

void EdProjectName(const SEdProject& p, char* out, size_t cap)
{
	char name[48];
	EdNameReduce(p.take_name, name, sizeof(name));
	snprintf(out, cap, "%02x%02x%02x%02x_%s", p.take_id[0], p.take_id[1], p.take_id[2], p.take_id[3], *name ? name : "demo");
}

int EdActiveRange(const SEdState& s, const SEdProject& p)
{
	if (s.sel.kind == eSelRange && s.sel.index >= 0 && s.sel.index < (int)p.ranges.size()) return s.sel.index;
	for (size_t i = 0; i < p.ranges.size(); ++i) if (s.play.t_us >= p.ranges[i].t_in && s.play.t_us <= p.ranges[i].t_out) return (int)i;
	return -1;
}

bool EdPresetFind(const char* name, const std::string& presets_text, SEdRenderParams& out)
{
	if (!name || !*name) return false;
	SEdRenderParams r;
	for (int i = 0; ; ++i)
	{
		const char* built = EdPresetBuiltIn(i, r);
		if (!built) break;
		if (!strcmp(built, name)) { out = r; return true; }
	}
	return !presets_text.empty() && EdPresetParse(presets_text.data(), presets_text.size(), name, out);
}

void EdRenderParamsFor(const SEdProject& p, int range, const SEdRunCtx& ctx, SEdRenderParams& out, char (&preset)[32])
{
	const bool ranged = range >= 0 && range < (int)p.ranges.size();
	if (ranged)
		for (size_t i = 0; i < ctx.render_custom.size(); ++i)
			if (!strncmp(ctx.render_custom[i].range, p.ranges[range].name, sizeof(ctx.render_custom[i].range)))
			{
				out = ctx.render_custom[i].r;
				snprintf(preset, sizeof(preset), "%s", "custom");
				return;
			}
	const char* const names[2] = { ranged ? p.ranges[range].preset : p.preset, p.preset };
	for (int i = 0; i < 2; ++i)
		if (EdPresetFind(names[i], ctx.presets_text, out)) { snprintf(preset, sizeof(preset), "%s", names[i]); return; }
	snprintf(preset, sizeof(preset), "%s", EdPresetBuiltIn(0, out));
}

int EdRenderRangeAtOpen(const SEdState& s, const SEdProject& p)
{
	const int active = EdActiveRange(s, p);
	return active >= 0 ? active : p.ranges.empty() ? -1 : 0;
}

bool EdRangeInTake(const SEdRange& range, int64_t length_us)
{
	return range.t_in >= 0 && range.t_in < range.t_out && range.t_out <= length_us;
}

bool EdOutsideTakeText(const SEdProject& p, int64_t length_us, std::string& out)
{
	int shots = 0, ranges = 0;
	for (size_t i = 0; i < p.shots.size(); ++i) if (p.shots[i].t_in < 0 || p.shots[i].t_out > length_us) ++shots;
	for (size_t i = 0; i < p.ranges.size(); ++i) if (!EdRangeInTake(p.ranges[i], length_us)) ++ranges;
	out.clear();
	if (!shots && !ranges) return false;
	char text[160];
	if (shots && ranges)
		snprintf(text, sizeof(text), "%d shot%s and %d range%s lie outside the take: such a range is not rendered", shots, shots == 1 ? "" : "s", ranges, ranges == 1 ? "" : "s");
	else if (shots) snprintf(text, sizeof(text), "%d shot%s lie%s outside the take", shots, shots == 1 ? "" : "s", shots == 1 ? "s" : "");
	else snprintf(text, sizeof(text), "%d range%s lie%s outside the take: such a range is not rendered", ranges, ranges == 1 ? "" : "s", ranges == 1 ? "s" : "");
	out = text;
	return true;
}

void EdHudFor(const SEdState& s, const SEdProject& p, uint32_t& mask, bool& model)
{
	const uint32_t kTimerSpeedPosition = (1u << 11) | (1u << 12) | (1u << 13);
	bool first = s.view.active == eViewFirst;
	if (s.view.active == eViewPath)
	{
		const int shot = EdShotAt(p, s.play.t_us);
		first = shot < 0 || p.shots[shot].kind == eShotFirst || (EdIsPath(p.shots[shot]) && p.shots[shot].path.key.empty());
	}
	mask = !s.hud ? 0 : first ? p.hud_groups : p.hud_groups & kTimerSpeedPosition;
	model = s.hud && first && p.hud_model;
}

}}
