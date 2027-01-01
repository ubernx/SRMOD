// Definitions of SrmEdPathEdit.h. No precompiled header.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include "SrmEdPathEdit.h"
#include "SrmEdCamera.h"
#include "SrmEdProject.h"

namespace srmd { namespace ed {

using namespace srmui;

namespace {

int64_t LastKey(const SCamShot& s) { return s.path.key.empty() ? 0 : s.path.key.back().t_us; }

// The selected shot, NULL without one.
SCamShot* ShotOf(SEdProject& p, const SEdSelection& sel)
{
	if ((sel.kind != eSelShot && sel.kind != eSelKeys) || sel.shot < 0 || sel.shot >= (int)p.shots.size()) return 0;
	return &p.shots[sel.shot];
}
// The path shot whose keys are selected, with the indices checked: ascending and inside.
SCamShot* KeysOf(SEdProject& p, const SEdSelection& sel)
{
	SCamShot* s = sel.kind == eSelKeys && !sel.keys.empty() ? ShotOf(p, sel) : 0;
	if (!s || !EdIsPath(*s)) return 0;
	for (size_t i = 0; i < sel.keys.size(); ++i)
		if (sel.keys[i] < (i ? sel.keys[i - 1] + 1 : 0) || sel.keys[i] >= (int)s->path.key.size()) return 0;
	return s;
}

// Work on a copy, then look whether the result can be kept.
struct SShotEdit
{
	SCamShot& target; SCamShot shot; bool in_on_key, out_on_key;
	explicit SShotEdit(SCamShot& s) : target(s), shot(s)
	{
		const bool keys = EdIsPath(s) && !s.path.key.empty();
		in_on_key  = keys && s.kind == eShotPath && s.t_in == EdPathStart(s);
		out_on_key = keys && s.t_out == EdPathStart(s) + LastKey(s);
	}
	bool Keep()
	{
		if (EdIsPath(shot) && !shot.path.key.empty())
		{
			shot.t_first += CamRebase(shot.path);
			const int64_t first = EdPathStart(shot), last = first + LastKey(shot);
			if (first < (shot.kind == eShotFreeze ? shot.t_in : 0) || last > kCamMaxTime) return false;
			if (in_on_key) shot.t_in = first;
			if (out_on_key) shot.t_out = last;
			if (shot.t_out < shot.t_in) shot.t_out = shot.t_in;
		}
		if (shot.t_in < 0 || shot.t_out > kCamMaxTime || !CamPathValid(shot.path)) return false;
		std::swap(target, shot);
		return true;
	}
};

void UniqueName(const SEdProject& p, const char* wanted, char (&out)[kCamNameSize])
{
	const bool numbered = !*wanted;                              // shot1, shot2, ... else name, name_2, ...
	for (int n = 1; ; ++n)
	{
		if (numbered) snprintf(out, sizeof(out), "shot%d", n);
		else if (n == 1) snprintf(out, kEdNameSize, "%s", wanted);
		else snprintf(out, kEdNameSize, "%.40s_%d", wanted, n);
		bool used = false;
		for (size_t i = 0; i < p.shots.size(); ++i) used = used || !strcmp(p.shots[i].name, out);
		if (!used) return;
	}
}

SCamShot NewPathShot(const SEdProject& p, const char* name, int64_t t_us)
{
	SCamShot s = {};
	UniqueName(p, name, s.name);
	s.kind = eShotPath;
	s.t_in = s.t_out = s.t_first = t_us;
	s.view = EdThirdView();
	s.path = CamDefaultPath();
	return s;
}

void Select(SEdSelection& sel, int shot, int first, int count)
{
	sel.kind = count ? eSelKeys : eSelShot;
	sel.shot = shot; sel.index = 0;
	sel.keys.clear();
	for (int i = 0; i < count; ++i) sel.keys.push_back(first + i);
}

// The path shot that takes a key at t: the selected one, else the one under t. -1: a new one is needed.
int ShotForKeys(SEdProject& p, const SEdSelection& sel, int64_t t_us)
{
	const SCamShot* s = ShotOf(p, sel);
	if (s && EdIsPath(*s)) return sel.shot;
	const int under = EdShotAt(p, t_us);
	return under >= 0 && EdIsPath(p.shots[under]) ? under : -1;
}

bool Room(const SEdProject& p, size_t keys) { return EdKeyCount(p) + keys <= (size_t)kEdMaxKeys; }

float NearestTurn(float yaw, float to) { return yaw + 360 * floorf((to - yaw) / 360 + 0.5f); }

// Turns pasted keys (indices, ascending) and the keys behind them by whole turns, with the rules of CamSetKey: the shorter
// way from the direction key before them and on to the one after them. Where those two are more than half a turn apart, a
// typed turn, it stays: the pasted keys take the turn nearest to was, the path before the paste. Their times are those of key.
void TurnPasted(std::vector<SCamKey>& key, const std::vector<int>& pasted, const SCamPath& was)
{
	std::vector<int> dir;                                        // the keys that carry a direction
	std::vector<char> is_new;
	for (size_t i = 0, k = 0; i < key.size(); ++i)
	{
		const bool here = k < pasted.size() && pasted[k] == (int)i;
		k += here;
		if (key[i].mask & eCamDir) { dir.push_back((int)i); is_new.push_back(here); }
	}
	for (size_t a = 0, b; a < dir.size(); a = b)                 // a to before b: pasted keys without another one between them
	{
		b = a + 1;
		if (!is_new[a]) continue;
		while (b < dir.size() && is_new[b]) ++b;
		const SCamKey* before = a ? &key[dir[a - 1]] : 0;
		const SCamKey* after = b < dir.size() ? &key[dir[b]] : 0;
		SCamKey& first = key[dir[a]];
		const SCamKey& last = key[dir[b - 1]];
		const bool typed = before && after && fabsf(after->yaw - before->yaw) > 180.01f;
		float turn = 0;
		if (typed)
		{
			SCamPath plain = was;                                // the yaw channel alone, without look-at
			for (size_t i = 0; i < plain.key.size(); ++i) plain.key[i].look_kind = eLookNone;
			CCamPath path;
			SCamPose pose;
			if (path.Build(plain)) { path.Eval(first.t_us, 0, pose); turn = NearestTurn(first.yaw, pose.yaw_deg) - first.yaw; }
		}
		else if (before) turn = NearestTurn(first.yaw, before->yaw) - first.yaw;
		else if (after) turn = NearestTurn(last.yaw, after->yaw) - last.yaw;
		for (size_t i = a; i < b; ++i) key[dir[i]].yaw += turn;
		if (typed || !before || !after) continue;
		const float later = NearestTurn(after->yaw, last.yaw) - after->yaw;
		for (size_t i = b; later != 0 && i < dir.size(); ++i) key[dir[i]].yaw += later;
	}
}

// The shot grows over a key of it.
void Widen(SCamShot& s, int64_t t_us)
{
	if (s.kind == eShotPath && t_us < s.t_in) s.t_in = t_us;
	if (t_us > s.t_out) s.t_out = t_us;
}

bool MoveShot(SCamShot& s, int64_t delta_us)
{
	// Everything that has a time in the shot stays inside the take's limits.
	int64_t lo = s.t_in, hi = s.t_out;
	if (s.kind == eShotPath && !s.path.key.empty()) { lo = std::min(lo, s.t_first); hi = std::max(hi, s.t_first + LastKey(s)); }
	if (delta_us < -lo) delta_us = -lo;
	if (delta_us > kCamMaxTime - hi) delta_us = kCamMaxTime - hi;
	if (!delta_us) return false;
	s.t_in += delta_us; s.t_out += delta_us;
	if (s.kind != eShotFreeze) s.t_first += delta_us;            // of a freeze shot it counts from t_in
	return true;
}

// Moves entry i of a list that is strictly ascending in t_us, up to 1 ms before its neighbours.
template <class T> bool MoveBetween(std::vector<T>& list, int i, int64_t delta_us)
{
	if (i < 0 || i >= (int)list.size()) return false;
	const int64_t lo = i ? list[i - 1].t_us + kCamKeyGap : 0, hi = i + 1 < (int)list.size() ? list[i + 1].t_us - kCamKeyGap : kCamMaxTime;
	const int64_t t = std::max(std::min(lo, list[i].t_us), std::min(std::max(hi, list[i].t_us), list[i].t_us + delta_us));
	if (t == list[i].t_us) return false;
	list[i].t_us = t;
	return true;
}

}   // namespace

// ---------------------------------------------------------------------------------------------
// Keys
// ---------------------------------------------------------------------------------------------
bool EdKeySet(SEdProject& p, SEdSelection& sel, int64_t t_us, const SCamPose& pose_in, float fov, uint32_t mask)
{
	if (!pose_in.mask || t_us < 0 || t_us > kCamMaxTime || !EdFinite(fov)) return false;
	SCamPose pose = pose_in;
	pose.fov_deg = fov < 1 ? 1 : fov > 170 ? 170 : fov;
	int shot = ShotForKeys(p, sel, t_us);
	if (shot < 0)
	{
		if (p.shots.size() >= (size_t)kEdMaxShots || !Room(p, 1)) return false;
		SCamShot s = NewPathShot(p, "", t_us);
		memcpy(s.path.anchor.pos, pose.pos, sizeof(pose.pos));   // stands in for channels that no key has
		s.path.anchor.yaw = pose.yaw_deg;
		if (CamSetKey(s.path, 0, pose, mask) < 0 || !CamPathValid(s.path)) return false;
		p.shots.push_back(s);
		Select(sel, (int)p.shots.size() - 1, 0, 1);
		return true;
	}
	SShotEdit e(p.shots[shot]);
	if (e.shot.path.key.empty() && e.shot.kind == eShotPath) e.shot.t_first = t_us;
	const int key = CamSetKey(e.shot.path, t_us - EdPathStart(e.shot), pose, mask);
	if (key < 0 || !Room(p, e.shot.path.key.size() - p.shots[shot].path.key.size())) return false;
	Widen(e.shot, t_us);
	if (!e.Keep()) return false;
	Select(sel, shot, key, 1);
	return true;
}

bool EdKeysDelete(SEdProject& p, SEdSelection& sel)
{
	const int i = sel.index;
	switch (sel.kind)
	{
	case eSelKeys: {
		SCamShot* s = KeysOf(p, sel);
		if (!s) return false;
		SShotEdit e(*s);
		for (size_t k = sel.keys.size(); k-- > 0; ) e.shot.path.key.erase(e.shot.path.key.begin() + sel.keys[k]);
		if (!e.Keep()) return false;
		Select(sel, sel.shot, 0, 0);                             // an empty path shot stays: the next key goes into it
		return true; }
	case eSelShot:
		if (!ShotOf(p, sel)) return false;
		p.shots.erase(p.shots.begin() + sel.shot);
		break;
	case eSelSpeed:
		if (i < 0 || i >= (int)p.speed.size()) return false;
		p.speed.erase(p.speed.begin() + i);
		break;
	case eSelRange:
		if (i < 0 || i >= (int)p.ranges.size()) return false;
		p.ranges.erase(p.ranges.begin() + i);
		break;
	case eSelBookmark:
		if (i < 0 || i >= (int)p.bookmarks.size()) return false;
		p.bookmarks.erase(p.bookmarks.begin() + i);
		break;
	default: return false;
	}
	sel = SEdSelection();
	return true;
}

bool EdKeysNudge(SEdProject& p, const SEdSelection& sel, int64_t delta_us)
{
	if (delta_us < -kCamMaxTime) delta_us = -kCamMaxTime;
	if (delta_us > kCamMaxTime) delta_us = kCamMaxTime;
	if (sel.kind == eSelShot) { SCamShot* s = ShotOf(p, sel); return s && MoveShot(*s, delta_us); }
	if (sel.kind == eSelSpeed) return MoveBetween(p.speed, sel.index, delta_us);
	if (sel.kind == eSelBookmark)
	{
		if (sel.index < 0 || sel.index >= (int)p.bookmarks.size()) return false;
		int64_t& t = p.bookmarks[sel.index].t_us;
		const int64_t to = std::max<int64_t>(0, std::min(kCamMaxTime, t + delta_us)), was = t;
		t = to;
		return to != was;
	}
	SCamShot* s = KeysOf(p, sel);
	if (!s) return false;
	if (sel.keys.size() == s->path.key.size() && s->kind == eShotPath) return MoveShot(*s, delta_us);    // with its trimmed ends
	SShotEdit e(*s);
	std::vector<SCamKey>& key = e.shot.path.key;
	// The selected keys keep their distances: the whole group stops where the first of them meets a key that stays.
	const int64_t start = EdPathStart(e.shot), least = e.shot.kind == eShotFreeze ? e.shot.t_in : 0;
	int64_t lo = least - start - key[sel.keys[0]].t_us, hi = kCamMaxTime - start - key[sel.keys.back()].t_us;
	for (size_t i = 0; i < sel.keys.size(); ++i)
	{
		const int k = sel.keys[i];
		if (k > 0 && (!i || sel.keys[i - 1] != k - 1)) lo = std::max(lo, key[k - 1].t_us + kCamKeyGap - key[k].t_us);
		if (k + 1 < (int)key.size() && (i + 1 == sel.keys.size() || sel.keys[i + 1] != k + 1)) hi = std::min(hi, key[k + 1].t_us - kCamKeyGap - key[k].t_us);
	}
	const int64_t shift = std::max(std::min<int64_t>(lo, 0), std::min(std::max<int64_t>(hi, 0), delta_us));
	if (!shift) return false;
	for (size_t i = 0; i < sel.keys.size(); ++i) key[sel.keys[i]].t_us += shift;
	return e.Keep();
}

bool EdKeyMove(SEdProject& p, const SEdSelection& sel, const float delta[3])
{
	SCamShot* s = KeysOf(p, sel);
	if (!s || !EdFinite(delta[0]) || !EdFinite(delta[1]) || !EdFinite(delta[2]) || (delta[0] == 0 && delta[1] == 0 && delta[2] == 0)) return false;
	SShotEdit e(*s);
	bool any = false;
	for (size_t i = 0; i < sel.keys.size(); ++i)
	{
		SCamKey& k = e.shot.path.key[sel.keys[i]];
		if (!(k.mask & eCamPos)) continue;
		for (int a = 0; a < 3; ++a) k.pos[a] += delta[a];
		any = true;
	}
	return any && e.Keep();
}

bool EdKeyField(SEdProject& p, const SEdSelection& sel, int field, float value)
{
	SCamShot* s = ShotOf(p, sel);
	if (!s || !EdFinite(value) || field < 0 || field >= eFieldCount) return false;
	SShotEdit e(*s);
	const bool on = value != 0;
	switch (field)
	{
	case eFieldCurve:
		if (!EdIsPath(*s) || (value != eCurveSmooth && value != eCurveLinear)) return false;
		e.shot.path.curve = (int)value;
		return e.Keep();
	case eFieldEaseEnds:     if (!EdIsPath(*s)) return false; e.shot.path.ease_ends = on; return e.Keep();
	case eFieldViewYaw:      if (!(value >= -1e5f && value <= 1e5f)) return false; e.shot.view.yaw = value; return e.Keep();
	case eFieldViewPitch:    if (!(value >= -kEdMaxPitch && value <= kEdMaxPitch)) return false; e.shot.view.pitch = value; return e.Keep();
	case eFieldViewDistance: if (!(value >= 0 && value <= kEdFollowMax)) return false; e.shot.view.distance = value; return e.Keep();
	case eFieldViewHeight:   if (!(value >= -100 && value <= 100)) return false; e.shot.view.height = value; return e.Keep();
	case eFieldViewLag:      if (!(value >= 0 && value <= 1)) return false; e.shot.view.lag = value; return e.Keep();
	case eFieldViewChase:    e.shot.view.chase = on; return e.Keep();
	}
	if (!KeysOf(p, sel)) return false;
	for (size_t i = 0; i < sel.keys.size(); ++i)
	{
		SCamKey& k = e.shot.path.key[sel.keys[i]];
		float* const at[] = { &k.pos[0], &k.pos[1], &k.pos[2], &k.yaw, &k.pitch, &k.roll, &k.fov, &k.look_weight, &k.look_offset[0], &k.look_offset[1], &k.look_offset[2] };
		*at[field] = value;
	}
	return e.Keep();                                             // refuses a value outside the limits of a key
}

bool EdKeyChannels(SEdProject& p, const SEdSelection& sel, uint32_t mask)
{
	SCamShot* s = KeysOf(p, sel);
	if (!s || !mask || (mask & ~(uint32_t)eCamAll)) return false;
	SShotEdit e(*s);
	for (size_t i = 0; i < sel.keys.size(); ++i) e.shot.path.key[sel.keys[i]].mask = mask;
	return e.Keep();
}

bool EdKeyLook(SEdProject& p, const SEdSelection& sel, const SEdPick* target)
{
	SCamShot* s = KeysOf(p, sel);
	if (!s) return false;
	SShotEdit e(*s);
	for (size_t i = 0; i < sel.keys.size(); ++i)
	{
		SCamKey& k = e.shot.path.key[sel.keys[i]];
		const SCamKey plain = CamDefaultKey();
		k.look_kind = target ? target->kind : (int)eLookNone;    // the numbers of EEdPick are those of ECamLook
		memcpy(k.look_name, plain.look_name, sizeof(k.look_name));
		memset(k.look_offset, 0, sizeof(k.look_offset));
		memset(k.look_point, 0, sizeof(k.look_point));
		k.look_ordinal = 0; k.look_weight = target ? 1.f : 0.f;
		if (!target) continue;
		if (target->kind == ePickNothing) return false;
		if (target->kind == ePickPuppet) { snprintf(k.look_name, sizeof(k.look_name), "%s", target->name); k.look_ordinal = target->ordinal; }
		if (target->kind == ePickPoint) memcpy(k.look_point, target->point, sizeof(k.look_point));
		k.mask |= eCamDir;
	}
	return e.Keep();                                             // a puppet's name may hold a character that the file cannot
}

// ---------------------------------------------------------------------------------------------
// Path tools
// ---------------------------------------------------------------------------------------------
bool EdPathTool(SEdProject& p, const SEdSelection& sel, int tool, const float arg[4])
{
	SCamShot* s = ShotOf(p, sel);
	if (!s || (sel.kind == eSelKeys && !KeysOf(p, sel))) return false;
	if ((tool == eToolShift || tool == eToolScale || tool == eToolRotate || tool == eToolMoveHere) && !EdFinite(arg[0])) return false;
	if (tool == eToolShift) return fabsf(arg[0]) < 864000 && MoveShot(*s, (int64_t)(arg[0] * 1000.f) * 1000);
	if (!EdIsPath(*s) || s->path.key.empty()) return false;
	SShotEdit e(*s);
	SCamPath& path = e.shot.path;
	int at = sel.kind == eSelKeys ? sel.keys[0] : 0, first = 0;  // the key a rotation turns about; the first one with a position
	while (first < (int)path.key.size() && !(path.key[first].mask & eCamPos)) ++first;
	const bool placed = first < (int)path.key.size();
	if (!placed || !(path.key[at].mask & eCamPos)) at = placed ? first : 0;
	switch (tool)
	{
	case eToolEvenSpeed: {
		const bool some = sel.kind == eSelKeys && sel.keys.size() >= 3;
		if (!CamEvenSpeed(path, some ? sel.keys[0] : 0, some ? sel.keys.back() : (int)path.key.size() - 1)) return false;
		break; }
	case eToolScale:
		if (!(arg[0] > 0 && arg[0] < 864000) || !CamScaleDuration(path, (int64_t)(arg[0] * 1000.f) * 1000)) return false;
		break;
	case eToolMoveHere: {
		if (!placed || !EdFinite(arg[1]) || !EdFinite(arg[2]) || !EdFinite(arg[3])) return false;
		SCamPose pose;
		EdBuiltPath(path).Eval(path.key[first].t_us, 0, pose);   // a key may carry no direction of its own
		SCamAnchor from, to;
		memcpy(from.pos, path.key[first].pos, sizeof(from.pos)); from.yaw = pose.yaw_deg;
		memcpy(to.pos, arg, sizeof(to.pos)); to.yaw = from.yaw + WrapDegrees(arg[3] - from.yaw);
		CamTransform(path, from, to);
		break; }
	case eToolRotate:
		if (!placed || fabsf(arg[0]) > 3600) return false;
		CamRotate(path, path.key[at].pos, arg[0]);
		break;
	case eToolReverse:
		if (path.key.size() < 2) return false;
		CamReverse(path);
		break;
	default: return false;
	}
	return e.Keep();
}

// ---------------------------------------------------------------------------------------------
// Clipboard and files
// ---------------------------------------------------------------------------------------------
bool EdKeysCopy(const SEdProject& p, const SEdSelection& sel, std::string& clip, const IEdModel* m)
{
	SEdProject& all = const_cast<SEdProject&>(p);                // the finders serve both; nothing is changed here
	if (sel.kind == eSelShot)
	{
		const SCamShot* s = ShotOf(all, sel);
		if (!s) return false;
		SEdProject one = EdProjectDefault();
		one.shots.push_back(*s);
		if (m) EdProjectToFile(one, *m);
		return EdProjectWrite(one, clip);
	}
	const SCamShot* s = KeysOf(all, sel);
	if (!s) return false;
	SCamPath path = s->path;
	path.key.clear();
	for (size_t i = 0; i < sel.keys.size(); ++i) path.key.push_back(s->path.key[sel.keys[i]]);
	CamRebase(path);
	return CamWritePath(path, clip);
}

bool EdKeysPaste(SEdProject& p, SEdSelection& sel, const std::string& clip, int64_t t_us, const IEdModel* m)
{
	if (t_us < 0 || t_us > kCamMaxTime) return false;
	SCamFileError error;
	if (clip.compare(0, 6, "srproj") == 0)
	{
		SEdProject one;
		if (!EdProjectParse(clip.data(), clip.size(), one, error) || one.shots.size() != 1 || p.shots.size() >= (size_t)kEdMaxShots || !Room(p, EdKeyCount(one))) return false;
		if (m) EdProjectToDemo(one, *m);
		SCamShot s = one.shots[0];
		MoveShot(s, t_us - s.t_in);
		if (s.t_in != t_us) return false;                        // its end would lie behind the limit
		UniqueName(p, one.shots[0].name, s.name);
		p.shots.push_back(s);
		Select(sel, (int)p.shots.size() - 1, 0, 0);
		return true;
	}
	SCamPath keys;
	if (!CamParsePath(clip.data(), clip.size(), keys, error) || keys.key.empty() || t_us + keys.key.back().t_us > kCamMaxTime) return false;
	const int shot = ShotForKeys(p, sel, t_us);
	if (shot < 0)
	{
		if (p.shots.size() >= (size_t)kEdMaxShots || !Room(p, keys.key.size())) return false;
		SCamShot s = NewPathShot(p, "", t_us);
		const int count = (int)keys.key.size();
		keys.name[0] = 0;
		s.path = keys;
		s.t_out = t_us + keys.key.back().t_us;
		p.shots.push_back(s);
		Select(sel, (int)p.shots.size() - 1, 0, count);
		return true;
	}
	SShotEdit e(p.shots[shot]);
	if (e.shot.path.key.empty() && e.shot.kind == eShotPath) e.shot.t_first = t_us;
	std::vector<SCamKey>& key = e.shot.path.key;
	const int64_t offset = t_us - EdPathStart(e.shot);
	// A pasted key takes the place of every key that is nearer than the gap.
	for (size_t i = 0; i < keys.key.size(); ++i)
	{
		const int64_t t = keys.key[i].t_us += offset;
		key.erase(std::remove_if(key.begin(), key.end(), [t](const SCamKey& k) { return k.t_us > t - kCamKeyGap && k.t_us < t + kCamKeyGap; }), key.end());
	}
	for (size_t i = 0; i < keys.key.size(); ++i) key.push_back(keys.key[i]);
	std::sort(key.begin(), key.end(), [](const SCamKey& a, const SCamKey& b) { return a.t_us < b.t_us; });
	Widen(e.shot, t_us); Widen(e.shot, t_us + keys.key.back().t_us - offset);
	std::vector<int> chosen;
	for (size_t i = 0, k = 0; i < key.size() && k < keys.key.size(); ++i) if (key[i].t_us == keys.key[k].t_us) { chosen.push_back((int)i); ++k; }
	if (key.size() > p.shots[shot].path.key.size() && !Room(p, key.size() - p.shots[shot].path.key.size())) return false;
	TurnPasted(key, chosen, p.shots[shot].path);
	if (!e.Keep()) return false;
	Select(sel, shot, 0, 0);
	sel.kind = eSelKeys; sel.keys.swap(chosen);
	return true;
}

bool EdPathInsert(SEdProject& p, SEdSelection& sel, const SCamPath& path, int64_t t_us, int mode, const SEdActor& actor)
{
	if (p.shots.size() >= (size_t)kEdMaxShots || !Room(p, path.key.size()) || t_us < 0 || t_us > kCamMaxTime || path.key.empty() || path.key[0].t_us != 0 || !CamPathValid(path) ||
	    t_us + path.key.back().t_us > kCamMaxTime || (mode != eLoadInPlace && (mode != eLoadAtActor || !actor.present))) return false;
	SCamShot s = NewPathShot(p, path.name, t_us);
	s.path = path;
	s.t_out = t_us + path.key.back().t_us;
	if (mode == eLoadAtActor)
	{
		SCamAnchor to;
		memcpy(to.pos, actor.pos, sizeof(to.pos)); to.yaw = actor.yaw;
		CamMoveToAnchor(s.path, to);
		if (!CamPathValid(s.path)) return false;
	}
	p.shots.push_back(s);
	Select(sel, (int)p.shots.size() - 1, 0, 0);
	return true;
}

bool EdPathAnchor(SCamShot& shot, const IEdModel& m)
{
	if (!EdIsPath(shot) || shot.path.key.empty()) return false;
	const int64_t t = shot.kind == eShotFreeze ? shot.t_in : shot.t_first;
	SEdActor actor;
	if (!m.Actor(t, actor) || !actor.present) return false;
	SEdSegment s;
	const int n = m.SegmentCount();
	bool found = false;
	for (int i = 0; i < n && !found; ++i) { m.Segment(i, s); found = EdInSegment(s, i + 1 == n, t); }
	if (!found) return false;
	EdNameReduce(s.level, shot.path.level, sizeof(shot.path.level));
	// A path without any position or direction stands at its anchor: moving the anchor would change the picture.
	uint32_t mask = 0;
	for (size_t i = 0; i < shot.path.key.size(); ++i) mask |= shot.path.key[i].mask;
	if ((mask & (eCamPos | eCamDir)) != (eCamPos | eCamDir)) return true;
	memcpy(shot.path.anchor.pos, actor.pos, sizeof(actor.pos));
	shot.path.anchor.yaw = actor.yaw;
	return true;
}

}}
