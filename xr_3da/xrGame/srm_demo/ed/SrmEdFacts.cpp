// The facts of a demo (SrmEdFacts.h). Part of SrmGameUnitEd.cpp, before SrmEdBrowser.cpp.

#include "SrmEdFacts.h"
#include "../../../srm_demo/SRMDemo.h"
#include "../../../srm_demo/SRMDemoVerify.h"
#include "../../../srm_demo/format/SrmIndex.h"
#include "../../../srm_demo/format/SrmStructure.h"
#include "../../../srm_demo/dev/SrmTrueRta.h"

// xrCore marks the C string and memory functions: a worker thread must not touch the engine's allocator.
#pragma warning(push)
#pragma warning(disable : 4995)

namespace srmd { namespace ed {

void FactsSummary(ISrmDemoReader& reader, SFacts& f)
{
	reader.Info(f.info);
	f.run = f.info.run_rta_us || (f.info.run_state & (TFS_RUNNING | TFS_FINISHED));
	f.finished = (f.info.run_state & TFS_FINISHED) != 0;
}

void FactsRead(ISrmDemoReader& reader, volatile long* cancel, volatile long* percent, SFacts& f)
{
	const bool indexed = reader.Index(cancel, percent) == SRM_OPEN_OK;
	f.index_failed = !indexed;
	FactsSummary(reader, f);
	char last[64] = "";
	for (u32 i = 0, n = indexed ? reader.SegmentCount() : 0; i < n; ++i)
	{
		SSrmSegment s;
		reader.Segment(i, s);
		if (s.kind != SEG_LEVEL || !s.level[0] || !strcmp(s.level, last))
			continue;
		strcpy_s(last, s.level);
		AddLevel(f.levels, s.level);
	}
	const u32 marks = indexed ? reader.MarkCount() : 0;
	// On the C heap: a worker does not touch the engine's allocator. The summary is made of sealed records only
	// (E.11), so are the marks that end its run.
	SRunMark* const runs = marks ? (SRunMark*)malloc(marks * sizeof(SRunMark)) : NULL;
	u32 run_marks = 0;
	for (u32 i = 0; i < marks; ++i)
	{
		SSrmMark m;
		reader.Mark(i, m);
		f.run = f.run || m.kind == MARK_RUN_START || m.kind == MARK_FINISH;
		f.finished = f.finished || m.kind == MARK_FINISH;
		if (runs && !m.unsealed && (m.kind == MARK_RUN_START || m.kind == MARK_FINISH || m.kind == MARK_TIMER_RESET))
		{
			runs[run_marks].t_us = runs[run_marks].taken_us = m.t_us;
			runs[run_marks++].kind = m.kind;
		}
	}
	// A lockstep take shows the RTA of its last run without what a slow PC added (SrmTrueRta.h), as the panel in
	// the player does. Its end: where the RTA of the run's finish or reset was taken (its last 2D list with the
	// panel), else the end of the sealed records, where the summary counts a running run to (also without any
	// mark of a run: the panel measures such a run from its list's time as well).
	if (indexed && (f.info.features & (u64(1) << SRMD_FEATURE_LOCKSTEP)) && f.info.run_rta_us)
	{
		const u64 sealed = f.info.state == ST_CLOSED ? f.info.length_us : _min(f.info.last_seal_us, f.info.length_us);
		u64 end = RunEnd(runs, run_marks, sealed);
		SSrm2DList list;
		if (end < sealed)
			end = RtaTakenUs(reader, end, list);	// a mark ends the run (taken_us is its own time here)
		f.info.run_rta_us = TrueRtaUs(reader, end, f.info.run_rta_us);
	}
	free(runs);
	f.indexed = true;
}

void FactsTake(const SFacts& f, SImpTake& out)
{
	ZeroMemory(&out, sizeof(out));
	CopyMemory(out.id, f.info.take_id, sizeof(out.id));
	strncpy_s(out.recorded_utc, f.info.recorded_utc, _TRUNCATE);
	strncpy_s(out.first_level, f.info.first_level, _TRUNCATE);
	out.run = f.run;
	out.run_s = u32(f.info.run_rta_us / 1000000);
}

bool FactsReduceName(const char* text, char* out, uint32_t cap)
{
	return SRMDemoReduceName(text, out, cap) != FALSE;
}

}}

#pragma warning(pop)
