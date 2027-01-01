#pragma once

// What the reader says about a demo, as the browser's list of saved demos shows it, and the one function that makes it
// (see the design): the browser's facts worker, the import view and
// the name of an imported copy all read a demo through FactsRead, so that the levels, the length and the run of a demo
// are the same numbers in the Saved list and in the import view. Engine header: include it after the engine's stdafx.h.
// Every function may run on a worker thread: it touches the C heap only. Part of SrmGameUnitEd.cpp.

#include "SrmEdBrowserText.h"
#include "SrmEdImport.h"
#include "../../../srm_demo/SRMDemoReader.h"

namespace srmd { namespace ed {

// What the reader says about a file. Filled by a worker, so without engine objects.
struct SFacts
{
	u32				open;				// SRM_OPEN_*
	bool			indexed;			// the worker is done with the time line: levels and the run are final
	bool			index_failed;		// the time line cannot be read: no levels, and the run is not known
	SSrmDemoInfo	info;
	bool			run, finished;
	SLevelNames		levels;				// empty: no level
};

inline bool FactsReadable(u32 open)
{
	return open == SRM_OPEN_OK || open == SRM_OPEN_VERSION;
}

// What the reader's summary says about the run (the reader is open: HEAD and the end of the file, no time line); the
// marks of the time line add to it (FactsRead).
void FactsSummary(ISrmDemoReader& reader, SFacts& f);

// The time line of an open file: from its INDEX, or by a scan when it was never closed. Fills everything of f but open:
// the levels, the run with its marks, the true RTA of a lockstep take (SrmTrueRta.h). cancel and percent are those of
// ISrmDemoReader::Index. A lockstep take is read through in one pass (its pace map).
void FactsRead(ISrmDemoReader& reader, volatile long* cancel, volatile long* percent, SFacts& f);

// What the import needs of a demo, from facts.
void FactsTake(const SFacts& f, SImpTake& out);

// SRMDemoReduceName for the import's callbacks (the rule of srm_demos_savecurrent).
bool FactsReduceName(const char* text, char* out, uint32_t cap);

}}
