// Definitions of SrmEdStubModel.h. No precompiled header.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "SrmEdStubModel.h"
#include "SrmEdCamera.h"
#include "SrmEdCommands.h"
#include "SrmEdShell.h"

namespace srmd { namespace ed {

const char* const kStubStages[] = { "start", "keys", "path", "hidden", "render", "check", "menu", "help", 0 };

namespace stub_detail {

using namespace srmui;

const int64_t kSecond = 1000000;
const float kTwoPi = 6.28318531f;

const SEdSegment kSegments[3] = {
	{ eSegLevel,   0,            60 * kSecond,  "l01_escape",  true },
	{ eSegLoading, 60 * kSecond, 66 * kSecond,  "l02_garbage", true },
	{ eSegLevel,   66 * kSecond, 120 * kSecond, "l02_garbage", true } };

const SEdMark kMarks[] = {
	{ 2 * kSecond,   eMarkRunStart,    false, "new game" },
	{ 31 * kSecond,  eMarkSplit,       false, "fox" },
	{ 44 * kSecond,  eMarkSaveWritten, false, "quick_1" },
	{ 52 * kSecond,  eMarkQuickLoad,   false, "quick_1" },
	{ 66 * kSecond,  eMarkLevelChange, false, "l02_garbage" },
	{ 112 * kSecond, eMarkFinish,      false, "01:50.000" } };
const int kMarkCount = (int)(sizeof(kMarks) / sizeof(kMarks[0]));

SVec StubV(float x, float y, float z) { const SVec v = { x, y, z }; return v; }

// The level that holds t, -1: none.
int LevelAt(int64_t t_us)
{
	for (int i = 0; i < 3; ++i) if (kSegments[i].kind == eSegLevel && EdInSegment(kSegments[i], i == 2, t_us)) return i;
	return -1;
}

void StubBox(CWorldDrawList& out, const SVec& lo, const SVec& hi, ui::Color top, ui::Color side, ui::Color end)
{
	const SVec k[8] = { StubV(lo.x, lo.y, lo.z), StubV(hi.x, lo.y, lo.z), StubV(hi.x, hi.y, lo.z), StubV(lo.x, hi.y, lo.z), StubV(lo.x, lo.y, hi.z), StubV(hi.x, lo.y, hi.z), StubV(hi.x, hi.y, hi.z), StubV(lo.x, hi.y, hi.z) };
	out.Quad(false, k[0], k[1], k[2], k[3], side); out.Quad(false, k[4], k[5], k[6], k[7], side);
	out.Quad(false, k[0], k[4], k[7], k[3], end);  out.Quad(false, k[1], k[5], k[6], k[2], end);
	out.Quad(false, k[3], k[2], k[6], k[7], top);
}

}   // namespace stub_detail

CStubModel::CStubModel()
{
	SetOrigin(0, 0, 0);
	Reset();
}

void CStubModel::SetOrigin(float x, float y, float z) { m_origin[0] = x; m_origin[1] = y; m_origin[2] = z; }

void CStubModel::Reset()
{
	m_shown = 0;
	memset(&m_job, 0, sizeof(m_job));
	m_files.clear();
}

void CStubModel::Info(SEdInfo& out) const
{
	memset(&out, 0, sizeof(out));
	strcpy_s(out.name, "\xEF\xF0\xEE\xE1\xE0_stub");         // Cyrillic letters, Windows-1251
	for (int i = 0; i < 16; ++i) out.take_id[i] = (uint8_t)(0x50 + i);
	out.length_us = out.sealed_us = stub_detail::kSegments[2].t1_us;
	out.tas = eTasBuiltIn;
	out.state = eFileClosed;
	out.frame_us = 1000000.f / 60;
}

int  CStubModel::SegmentCount() const { return 3; }
void CStubModel::Segment(int i, SEdSegment& out) const { if (i >= 0 && i < 3) out = stub_detail::kSegments[i]; else memset(&out, 0, sizeof(out)); }
int  CStubModel::MarkCount() const { return stub_detail::kMarkCount; }
void CStubModel::Mark(int i, SEdMark& out) const { if (i >= 0 && i < stub_detail::kMarkCount) out = stub_detail::kMarks[i]; else memset(&out, 0, sizeof(out)); }
bool CStubModel::Busy(float* percent) const { if (percent) *percent = 0; return false; }

bool CStubModel::Actor(int64_t t_us, SEdActor& out) const
{
	memset(&out, 0, sizeof(out));
	if (stub_detail::LevelAt(t_us) < 0) return false;
	const float speed = stub_detail::kTwoPi / ((float)(kStubRound / 1000) * 0.001f), a = speed * ((float)((t_us % kStubRound) / 100) * 0.0001f);
	out.present = true;
	out.pos[0] = m_origin[0] + kStubRadius * sinf(a);
	out.pos[1] = m_origin[1];
	out.pos[2] = m_origin[2] + kStubRadius * cosf(a);
	out.vel[0] = kStubRadius * speed * cosf(a);
	out.vel[2] = -kStubRadius * speed * sinf(a);
	out.yaw = atan2f(out.vel[0], out.vel[2]) * 57.2957795f;
	return true;
}

bool CStubModel::RecCamera(int64_t t_us, SEdRecCamera& out) const
{
	memset(&out, 0, sizeof(out));
	SEdActor actor;
	if (!Actor(t_us, actor)) return false;
	const float yaw = actor.yaw * 0.0174532925f;
	out.present = true;
	out.pos[0] = actor.pos[0]; out.pos[1] = actor.pos[1] + 1.6f; out.pos[2] = actor.pos[2];
	out.dir[0] = sinf(yaw); out.dir[2] = cosf(yaw);
	out.top[1] = 1;
	out.fov = 90; out.aspect = 0.5625f;
	return true;
}

bool CStubModel::Target(int kind, const char*, int, int64_t t_us, float out[3]) const
{
	SEdActor actor;
	if (kind != srmui::eLookActor || !Actor(t_us, actor)) return false;
	out[0] = actor.pos[0]; out[1] = actor.pos[1] + 1; out[2] = actor.pos[2];
	return true;
}

bool CStubModel::Pick(const float origin[3], const float dir[3], int64_t t_us, SEdPick& out) const
{
	memset(&out, 0, sizeof(out));
	float p[3];
	if (!Target(srmui::eLookActor, "", 0, t_us, p)) return false;
	const float far_away = 1000;
	float best = RayStatic(origin, dir, far_away);
	if (best < far_away) out.kind = ePickPoint;
	float b = 0, c = -0.5f * 0.5f;                             // the actor is a ball of half a metre
	for (int i = 0; i < 3; ++i) { const float o = p[i] - origin[i]; b += o * dir[i]; c += o * o; }
	const float d = b * b - c, hit = d > 0 ? b - sqrtf(d) : -1;
	if (hit >= 0 && hit < best) { best = hit; out.kind = ePickActor; strcpy_s(out.name, "actor"); }
	if (out.kind == ePickNothing) return false;
	for (int i = 0; i < 3; ++i) out.point[i] = origin[i] + dir[i] * best;
	out.distance = best;
	return true;
}

float CStubModel::RayStatic(const float origin[3], const float dir[3], float max_dist) const
{
	const float h = origin[1] - m_origin[1];                    // the floor only
	return h > 0 && dir[1] < 0 && -h / dir[1] < max_dist ? -h / dir[1] : max_dist;
}

void CStubModel::Show(int64_t t_us)
{
	const int64_t length = stub_detail::kSegments[2].t1_us;
	m_shown = t_us < 0 ? 0 : t_us > length ? length : t_us;
}

void CStubModel::StartRender(const SEdProject&, int, const SEdRenderParams&) { strcpy_s(m_job.message, "this test take cannot be rendered"); }
void CStubModel::StartFrame(const SEdProject&, int, int64_t, const SEdRenderParams&) { strcpy_s(m_job.message, "this test take cannot be rendered"); }

void CStubModel::RenderCheck(const SEdProject& p, int range, const SEdRenderParams& r, SEdRenderCheck& out)
{
	memset(&out, 0, sizeof(out));
	out.encoder = 1; out.memory = 1;
	strcpy_s(out.encoder_name, "test encoder");
	out.free_mib = 900; out.largest_mib = 450; out.video_mib = 2800;
	if (range >= 0 && range < (int)p.ranges.size() && r.fps_den > 0)
		out.frames = (p.ranges[range].t_out - p.ranges[range].t_in) * r.fps_num / (1000000LL * r.fps_den);
	out.est_seconds = (float)out.frames * 0.02f;
}

bool CStubModel::CheckText(char* out, size_t cap) const
{
	if (cap) snprintf(out, cap, "File        closed\nSignatures  developer build: anyone can rebuild this file\nTAS         built in, not used\n"
	                            "Findings    0\nThis report lists facts found in the file. It does not decide whether a run is valid.\n");
	return true;
}

bool CStubModel::ReadFile(int folder, const char* name, std::string& out)
{
	const std::map<std::pair<int, std::string>, std::string>::const_iterator f = m_files.find(std::make_pair(folder, std::string(name)));
	if (f == m_files.end()) return false;
	out = f->second;
	return true;
}

bool CStubModel::WriteFile(int folder, const char* name, const std::string& text, bool)
{
	if (folder < 0 || folder >= eFolderCount || !srmui::CamNameValid(name)) return false;
	m_files[std::make_pair(folder, std::string(name))] = text;
	return true;
}

int CStubModel::ListFiles(int folder, char names[][64], int cap)
{
	int n = 0;
	for (std::map<std::pair<int, std::string>, std::string>::const_iterator f = m_files.begin(); f != m_files.end() && n < cap; ++f)
		if (f->first.first == folder) snprintf(names[n++], 64, "%s", f->first.second.c_str());
	return n;
}

void StubScene(const CStubModel& m, int64_t t_us, bool body, srmui::CWorldDrawList& out)
{
	using namespace stub_detail;
	SEdActor a;
	if (!m.Actor(t_us, a)) return;
	const float* const o = m.Origin();
	const float tile = 2, line = 0.04f, y = o[1], lift = 0.004f;
	const ui::Color ground = 0xFF4B5245, grid = 0xFF555D4F;
	for (float x = -40; x < 40; x += tile)
		for (float z = -40; z < 40; z += tile)
		{
			const float x0 = o[0] + x, z0 = o[2] + z, x1 = x0 + tile, z1 = z0 + tile;
			out.Quad(false, StubV(x0, y, z0), StubV(x1, y, z0), StubV(x1, y, z1), StubV(x0, y, z1), ground);
			out.Quad(false, StubV(x0, y + lift, z0), StubV(x0 + line, y + lift, z0), StubV(x0 + line, y + lift, z1), StubV(x0, y + lift, z1), grid);
			out.Quad(false, StubV(x0, y + lift, z0), StubV(x1, y + lift, z0), StubV(x1, y + lift, z0 + line), StubV(x0, y + lift, z0 + line), grid);
		}
	StubBox(out, StubV(o[0] - 6, y, o[2] + 9), StubV(o[0] + 6, y + 3, o[2] + 9.5f), 0xFF59626C, 0xFF4A525B, 0xFF434A52);
	if (!body) return;
	StubBox(out, StubV(a.pos[0] - 0.22f, y, a.pos[2] - 0.16f), StubV(a.pos[0] + 0.22f, y + 1.45f, a.pos[2] + 0.16f), 0xFF9AA6B2, 0xFF7A858F, 0xFF6A747D);
	StubBox(out, StubV(a.pos[0] - 0.13f, y + 1.5f, a.pos[2] - 0.13f), StubV(a.pos[0] + 0.13f, y + 1.8f, a.pos[2] + 0.13f), 0xFF9AA6B2, 0xFF7A858F, 0xFF6A747D);
}

bool StubStage(CEdShell& shell, CStubModel& m, const char* name)
{
	using namespace stub_detail;
	int stage = 0;
	while (kStubStages[stage] && strcmp(kStubStages[stage], name)) ++stage;
	if (!kStubStages[stage]) return false;
	m.Reset();
	shell.Open(m);
	SEdState& s = shell.State();
	SEdProject& p = shell.Project();
	const float* const o = m.Origin();
	const auto Run = [&](EEdCmd id, int i = 0, int64_t t = 0, float f0 = 0) { EdRunWith(EdCmd(id, i, t, f0), s, p, shell.Undo(), m, shell.Ctx()); };
	const auto View = [&](float x, float y, float z, float yaw, float pitch, float roll, float fov)
	{
		s.view.free_pos[0] = o[0] + x; s.view.free_pos[1] = o[1] + y; s.view.free_pos[2] = o[2] + z;
		s.view.free_yaw = yaw; s.view.free_pitch = pitch; s.view.free_roll = roll; s.view.free_fov = fov;
	};
	Run(CMD_VIEW, eViewFree);
	if (stage)
	{
		const float place[5][7] = { { -9, 3.2f, -6, 45, 12, 0, 90 }, { -4, 4, -8, 20, 18, 0, 90 }, { 2, 3.4f, -7, -10, 14, 0, 70 }, { 7, 2.6f, -4, -40, 10, 8, 90 }, { 9, 2.2f, 2, -75, 6, 0, 90 } };
		for (int i = 0; i < 5; ++i)
		{
			Run(CMD_SEEK, 0, 10 * kSecond + i * 2 * kSecond);
			View(place[i][0], place[i][1], place[i][2], place[i][3], place[i][4], place[i][5], place[i][6]);
			Run(CMD_KEY_SET);
		}
		Run(CMD_SEEK, 0, 30 * kSecond); Run(CMD_SHOT_ADD, srmui::eShotThird);
		Run(CMD_SEEK, 0, 80 * kSecond); Run(CMD_SHOT_ADD, srmui::eShotFollow);
		Run(CMD_SPEED_KEY_SET, 0, 13 * kSecond, 1); Run(CMD_SPEED_KEY_SET, 0, 14 * kSecond, 0.25f); Run(CMD_SPEED_KEY_SET, 0, 16 * kSecond, 1);
		Run(CMD_RANGE_IN, -1, 8 * kSecond); Run(CMD_RANGE_OUT, 0, 24 * kSecond);
		Run(CMD_SEEK, 0, 31 * kSecond); Run(CMD_BOOKMARK_ADD);
		Run(CMD_SEEK, 0, 15 * kSecond);
		Run(CMD_SHOT_SELECT, 0);
		Run(CMD_KEY_SELECT, 2);
	}
	View(0, 8, -19, 0, 18, 0, 90);
	shell.Ctx().messages.clear();                               // the stage is not about the toasts of its making
	const std::string id = kStubStages[stage];
	if (id == "path") { Run(CMD_VIEW, eViewPath); Run(CMD_SELECT, 0, 0, (float)eSelNone); }
	if (id == "hidden") Run(CMD_PANEL, 2);
	if (id == "render") Run(CMD_RENDER_DIALOG);
	if (id == "check") Run(CMD_CHECK);
	if (id == "menu") Run(CMD_ESCAPE);
	if (id == "help") Run(CMD_MENU, eMenuKeys);
	return true;
}

}}
