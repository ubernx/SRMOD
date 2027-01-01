// Preview pages of the demo editor's world drawing (spec H.10.7), over the fake model's little level: a floor, a wall,
// the actor and his three puppets as plain bodies, with a depth buffer at twice the size.
//   ed_world        a path of seven keys from the front: ticks, frusta, the selected key with its handle, the pointer on
//                   the X arrow, look-at lines, the actor's trail, the part behind the wall at 35 %
//   ed_world_side   the same from the side: two keys selected, the pointer on the dot of another
//   ed_world_dim    seen along Z: that arrow and the two planes beside it are dim, the pointer on the third plane
//   ed_world_shots  nothing selected, a second shot, the pointer on the first one's line; a speed key slows its middle
//   ed_world_near   the first key from close by, with a narrow fov
// On all of them the numbers of the keys and, in white, the camera of the shot at the playhead.
#include <string.h>
#include "../srm_ui_preview.h"
#include "../srm_ui_soft.h"
#include "../srm_ed_fake_model.h"
#include "xrGame/srm_demo/ed/SrmEdCamera.h"
#include "xrGame/srm_demo/ed/SrmEdGizmo.h"

namespace {

using namespace srmd::ed;
using namespace srmui;
using namespace srm_preview;

enum EPage { ePageFront, ePageSide, ePageDim, ePageShots, ePageNear };
const int64_t kSecond = 1000000, kStart = 100 * kSecond;
const Color kSky = 0xFF1C2229, kGround = 0xFF262B27, kGrid = 0xFF313832, kWall = 0xFF343B43, kWallSide = 0xFF2A3037, kBody = 0xFF59636E;

SVec V(float x, float y, float z) { const SVec v = { x, y, z }; return v; }
SVec V(const float p[3]) { return V(p[0], p[1], p[2]); }

void Box(CWorldDrawList& out, const SVec& lo, const SVec& hi, Color top, Color side)
{
	const SVec k[8] = { V(lo.x, lo.y, lo.z), V(hi.x, lo.y, lo.z), V(hi.x, hi.y, lo.z), V(lo.x, hi.y, lo.z), V(lo.x, lo.y, hi.z), V(hi.x, lo.y, hi.z), V(hi.x, hi.y, hi.z), V(lo.x, hi.y, hi.z) };
	out.Quad(false, k[0], k[1], k[2], k[3], side); out.Quad(false, k[4], k[5], k[6], k[7], side);
	out.Quad(false, k[0], k[4], k[7], k[3], Mix(side, kOnAccent, 0.25f)); out.Quad(false, k[1], k[5], k[6], k[2], Mix(side, kOnAccent, 0.25f));
	out.Quad(false, k[3], k[2], k[6], k[7], top);
}
void Body(CWorldDrawList& out, const float feet[3], Color c)
{
	Box(out, V(feet[0] - 0.22f, 0, feet[2] - 0.16f), V(feet[0] + 0.22f, 1.45f, feet[2] + 0.16f), c, Mix(c, kOnAccent, 0.3f));
	Box(out, V(feet[0] - 0.13f, 1.5f, feet[2] - 0.13f), V(feet[0] + 0.13f, 1.8f, feet[2] + 0.13f), c, Mix(c, kOnAccent, 0.2f));
}
void Level(CWorldDrawList& out, const CFakeModel& m, int64_t now)
{
	const float tile = 2, line = 0.04f;
	for (float x = -50; x < 50; x += tile)
		for (float z = -40; z < 60; z += tile)
		{
			out.Quad(false, V(x, 0, z), V(x + tile, 0, z), V(x + tile, 0, z + tile), V(x, 0, z + tile), kGround);
			if (fmodf(x + 50, 4) == 0) out.Quad(false, V(x, 0.001f, z), V(x + line, 0.001f, z), V(x + line, 0.001f, z + tile), V(x, 0.001f, z + tile), kGrid);
			if (fmodf(z + 40, 4) == 0) out.Quad(false, V(x, 0.001f, z), V(x + tile, 0.001f, z), V(x + tile, 0.001f, z + line), V(x, 0.001f, z + line), kGrid);
		}
	for (float x = kFakeWallMin[0]; x < kFakeWallMax[0]; x += 2) Box(out, V(x, 0, kFakeWallMin[2]), V(x + 2, kFakeWallMax[1], kFakeWallMax[2]), kWall, kWallSide);
	float p[3];
	if (m.Target(eLookActor, "", 0, now, p)) Body(out, p, 0xFF8C98A5);
	for (size_t i = 0; i < m.puppets.size(); ++i) if (m.Target(eLookPuppet, m.puppets[i].name, m.puppets[i].ordinal, now, p)) Body(out, p, kBody);
}

SCamKey Key(float t, float x, float y, float z, float yaw, float pitch)
{
	SCamKey k = CamDefaultKey();
	k.t_us = (int64_t)(t * 10) * 100000; k.pos[0] = x; k.pos[1] = y; k.pos[2] = z; k.yaw = yaw; k.pitch = pitch; k.fov = 75;
	return k;
}
SCamShot Shot(const SCamKey* keys, int count)
{
	SCamShot s = {};
	s.kind = eShotPath; s.view = EdThirdView(); s.path = CamDefaultPath();
	s.path.key.assign(keys, keys + count);
	s.t_in = s.t_first = kStart; s.t_out = kStart + s.path.key.back().t_us;
	return s;
}
void Look(SCamKey& k, int kind, const char* name) { k.look_kind = kind; k.look_weight = 1; strcpy_s(k.look_name, name); }

// The camera of the page: from a point to a point, with the game's fov.
SEdViewProj Looking(SCanvas& c, const SVec& eye, const SVec& to, float fov)
{
	const SVec d = Normalize(Sub(to, eye));
	const float pos[3] = { eye.x, eye.y, eye.z }, dir[3] = { d.x, d.y, d.z }, up[3] = { 0, 1, 0 };
	SEdCamOut cam = {};
	EdPoseFromVectors(pos, dir, up, fov, cam.pose);
	cam.fov_y_deg = EdFovY(fov, (float)c.width / (float)c.height);
	SEdViewProj vp;
	EdViewProjOf(cam, (float)c.width, (float)c.height, 0.1f, 1000, vp);
	return vp;
}

void Render(SCanvas& c, EPage page, const char* caption)
{
	CFakeModel m;
	m.Show(kStart + 11 * kSecond / 2); while (m.Busy(0)) {}
	SEdState s = {};
	EdViewDefaults(s.view);
	s.view.active = eViewFree;
	s.play.t_us = kStart + 11 * kSecond / 2;

	SEdProject p = {};
	SCamKey key[7] = { Key(0, -14, 1.6f, -4, 60, 5), Key(1.6f, -9, 3, -1, 70, 12), Key(3.2f, -3.5f, 3.6f, -3, 40, 14), Key(5.2f, 3.5f, 2.6f, 0, 10, 8),
	                   Key(6.4f, 9, 3, 7, -20, 8), Key(8, 6, 2.4f, 17, -75, 0), Key(10, -5, 2, 18, -110, -4) };
	Look(key[1], eLookActor, ""); Look(key[2], eLookActor, ""); Look(key[3], eLookPuppet, m.puppets[0].name);
	key[4].roll = 18; key[5].fov = 40; key[6].fov = 110;
	p.shots.push_back(Shot(key, 7));

	SVec eye = V(-3, 8.5f, -19), to = V(-2.2f, 1.5f, 2);
	float fov = 90;
	SEdHit hover = { eHitNone, -1, -1, -1, 0 };
	s.sel.kind = eSelKeys; s.sel.shot = 0; s.sel.keys.push_back(3);
	switch (page)
	{
	case ePageFront: hover.kind = eHitAxis; hover.shot = 0; hover.key = 3; hover.axis = 0; break;
	case ePageSide:
		eye = V(20, 7, 2); to = V(0, 1.5f, 6);
		s.sel.keys.assign(1, 4); s.sel.keys.push_back(5);
		hover.kind = eHitKey; hover.shot = 0; hover.key = 2;
		break;
	case ePageDim:
		eye = V(4.05f, 2.05f, -9.5f); to = V(1.8f, 2.6f, 6);       // 4.7 degrees beside the axis
		hover.kind = eHitPlane; hover.shot = 0; hover.key = 3; hover.axis = 2;
		break;
	case ePageShots: {
		s.sel = SEdSelection();
		eye = V(12, 10, -13); to = V(1, 0.5f, 3);
		SCamKey other[3] = { Key(0, -11, 5, -9, 30, 25), Key(2, 0, 6, -6, 0, 30), Key(4, 11, 5, -5, -40, 25) };
		other[1].look_kind = eLookPoint; other[1].look_weight = 1; other[1].look_point[0] = 4; other[1].look_point[2] = 3;
		p.shots.push_back(Shot(other, 3));
		const SSpeedKey speed[4] = { { kStart + 3 * kSecond, 1 }, { kStart + 4 * kSecond, 0.25f }, { kStart + 6 * kSecond, 0.25f }, { kStart + 7 * kSecond, 1 } };
		p.speed.assign(speed, speed + 4);
		hover.kind = eHitPath; hover.shot = 0;
		break; }
	case ePageNear:
		eye = V(-15.2f, 2.3f, -6.2f); to = V(-13.6f, 1.5f, -3.4f); fov = 60;
		s.sel.keys.assign(1, 0);
		break;
	}
	const SEdViewProj vp = Looking(c, eye, to, fov);
	CWorldDrawList scene, depth, see;
	EdWorldDraw(s, p, m, vp, hover, depth, see);
	Level(scene, m, s.play.t_us);

	SMat4 view, proj;
	memcpy(view.m, vp.view, sizeof(view.m)); memcpy(proj.m, vp.proj, sizeof(proj.m));
	const SMat4 both = Mul(view, proj);
	const int factor = 2;
	SSoftWorld pic;
	SoftWorldBegin(pic, c.width * factor, c.height * factor, kSky);
	SoftWorldPass(pic, scene, false, both, true);
	SoftWorldPass(pic, depth, false, both, false);
	SoftWorldPass(pic, see, true, both, false);
	SoftWorldResolve(pic, c.width, c.height, c.pixels);
	CaptionOnWorld(c, c.P(24), c.P(24), caption);
	// The numbers of the keys, as the shell may draw them from EdKeyPlaces: of keys closer than a number is high only the first.
	std::vector<SEdShotShown> shown;
	std::vector<SEdKeyPlace> places;
	EdShotsShown(p, s.sel, m, s.play.t_us, shown);
	EdKeyPlaces(p, s.sel, vp, shown, places);
	std::vector<SRect> taken;
	for (size_t i = 0; i < places.size(); ++i)
	{
		char number[16];
		snprintf(number, sizeof(number), "%d", places[i].key + 1);
		const float w = c.list.TextWidth(eFontSmall, number) + c.P(8), h = c.P(16);
		const SRect box = MakeRect(floorf(places[i].x - w * 0.5f), floorf(places[i].y + c.P(10)), floorf(w), floorf(h));
		bool room = true;
		for (size_t k = 0; k < taken.size(); ++k) room = room && !(box.x0 < taken[k].x1 && taken[k].x0 < box.x1 && box.y0 < taken[k].y1 && taken[k].y0 < box.y1);
		if (!room) continue;
		taken.push_back(box);
		c.list.RoundRect(box, c.P(4), 0xC0141820);
		c.list.TextIn(eFontSmall, box, 0, 0, kText, number);
	}
	SoftDraw(c.list, *c.atlas, c.width, c.height, c.pixels);
	printf("%u vertices depth-tested, %u see-through\n", (unsigned)depth.VertexCount(), (unsigned)see.VertexCount());
}

}   // namespace

SRM_PREVIEW_PAGE(ed_world)       { Render(c, ePageFront, "KEY 4 SELECTED, POINTER ON ITS X ARROW"); }
SRM_PREVIEW_PAGE(ed_world_side)  { Render(c, ePageSide,  "KEYS 5 AND 6 SELECTED, POINTER ON KEY 3"); }
SRM_PREVIEW_PAGE(ed_world_dim)   { Render(c, ePageDim,   "SEEN ALONG Z, POINTER ON THE XY PLANE"); }
SRM_PREVIEW_PAGE(ed_world_shots) { Render(c, ePageShots, "TWO SHOTS, POINTER ON THE FIRST, SLOW IN ITS MIDDLE"); }
SRM_PREVIEW_PAGE(ed_world_near)  { Render(c, ePageNear,  "KEY 1 FROM CLOSE BY, FOV 60"); }
