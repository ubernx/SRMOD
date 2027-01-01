#pragma once

// A player without a demo for the harness command srm_demos_test_shell (spec H.10.6, P26b1): a take of two minutes with
// three segments (a level, a load, another level), an actor that runs on a circle, files in memory, no puppets, no
// render. Its stages are fixed states of the editor: the game and the preview page ed_stub make them with the same
// code, so their pictures can be compared pixel by pixel. Pure.

#include <map>
#include <string>
#include <utility>
#include "SrmEdTypes.h"

namespace srmd { namespace ed {

const float kStubRadius = 6;                    // of the actor's circle
const int64_t kStubRound = 20000000;            // one round of the actor
const unsigned kStubSky = 0xFF6F7C89;           // what is behind the stub's scene

class CStubModel : public IEdModel
{
public:
	CStubModel();
	void SetOrigin(float x, float y, float z);      // where the middle of the circle stands
	void Reset();                                   // a demo just opened: time 0, no files

	void    Info         (SEdInfo& out) const override;
	int     SegmentCount () const override;
	void    Segment      (int i, SEdSegment& out) const override;
	int     MarkCount    () const override;
	void    Mark         (int i, SEdMark& out) const override;
	int64_t ShownTime    () const override { return m_shown; }
	bool    Busy         (float* percent) const override;
	bool    Actor        (int64_t t_us, SEdActor& out) const override;
	bool    RecCamera    (int64_t t_us, SEdRecCamera& out) const override;
	bool    Target       (int kind, const char* name, int ordinal, int64_t t_us, float out[3]) const override;
	bool    Pick         (const float origin[3], const float dir[3], int64_t t_us, SEdPick& out) const override;
	float   RayStatic    (const float origin[3], const float dir[3], float max_dist) const override;
	void    Show         (int64_t t_us) override;
	void    SetHud       (uint32_t, bool) override {}
	void    SetSound     (bool) override {}
	void    StartRender  (const SEdProject& p, int range, const SEdRenderParams& r) override;
	void    CancelRender () override {}
	void    Job          (SEdJob& out) const override { out = m_job; }
	void    RenderCheck  (const SEdProject& p, int range, const SEdRenderParams& r, SEdRenderCheck& out) override;
	void    StartFrame   (const SEdProject& p, int range, int64_t t_us, const SEdRenderParams& r) override;
	void    StartCheck   () override {}
	bool    CheckText    (char* out, size_t cap) const override;
	bool    ReadFile     (int folder, const char* name, std::string& out) override;
	bool    WriteFile    (int folder, const char* name, const std::string& text, bool quiet = false) override;
	int     ListFiles    (int folder, char names[][64], int cap) override;
	void    CloseDemo    () override {}
	const float* Origin  () const { return m_origin; }

private:
	float m_origin[3];
	int64_t m_shown;
	SEdJob m_job;
	std::map<std::pair<int, std::string>, std::string> m_files;
};

// A floor with a grid, a wall and the actor as plain boxes, for the depth-tested pass. Drawn with depth writes. body:
// the actor too; not in first person, where the camera stands in its head.
void StubScene(const CStubModel& m, int64_t t_us, bool body, srmui::CWorldDrawList& out);

// Opens the demo anew and makes a stage: "start" (fresh), "keys" (a path of five keys, the third one selected), "path"
// (its camera), "hidden" (no panels), "render", "check", "menu", "help". False: there is no such stage.
bool StubStage(CEdShell& shell, CStubModel& m, const char* name);
extern const char* const kStubStages[];          // their names, ends with 0

}}
