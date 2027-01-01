#pragma once

// The program of the game as it lies in memory (format/SrmSealedCode.h): a thread of its own compares the modules in the
// folder of the exe with their files, every section that is not writable, and looks at the tables of imports and at some
// functions of Windows. This is a full pass; one is made at the first take of the process. Behind it, every 5 to 15 s, a later pass
// takes the hashes of the same memory again; when they differ, or the list of the modules does, a full pass follows at once.
//
// The thread does not run on processor 0. It waits, and takes the list of the modules, at the normal priority; for a pass it goes into
// the background mode of Windows, unless the processors had little idle time while it waited: on a full PC that mode, and the
// lowest normal priority as well, get no time for many seconds. A pass needs a few tenths of a second of a processor, and at the normal
// priority it rests a millisecond after every few.
//
// Modules come and go while it works (the renderer). It never touches their memory itself: ReadProcessMemory copies it and says when it
// is not there. It takes no reference to a module, because the last one to give a reference back runs the end of that
// module on its own thread. When something was not there and the list of the modules has changed, the pass begins anew.
// What cannot be read otherwise is told as such; full passes follow at growing distances until it can. That holds for the file of a module
// too: when another program holds it or the disk does not give a part of it, the module is told as one without a file.
//
// This file knows nothing of the engine; SrmStatePart.cpp does. Nothing throws. Plain types only.

#include "../format/SrmSealedCode.h"

namespace srmd {

class CCodeState
{
public:
	CCodeState();
	~CCodeState();		// for the tests: the game never destroys the one it has
	CCodeState(const CCodeState&) = delete;
	CCodeState& operator=(const CCodeState&) = delete;

	// Any thread. A function that is only found through an object: 'i' below kWatched, 'name' is a static string. Null: not there now.
	enum { kWatched = 4 };
	void Watch(uint32_t i, const char* name, const void* address);

	// Main thread. The thread begins with the first call; later ones do nothing.
	void Start();
	// Waits at most so long; the thread ends by itself then or dies with the process.
	bool Stop(uint32_t ms);

	// Any other thread. 'last_us' stays 0; 'qpc' is the stamp of the end of the last pass, 0: none.
	void Summary(SSealedCode& out, uint64_t& qpc) const;
	// The thread behind Summary, at every beat and once between two: wakes the thread of the passes when somebody has suspended it. SCF_OUTSIDE from then on, also when somebody has ended it.
	void Awake();
	// The body of CODEFULL number i of the process, from 0. Null: it does not exist yet. It stays valid.
	const uint8_t* Full(uint32_t i, size_t& n) const;

	// For the tests, before Start: the time between two passes, and how long the list of modules has to stay the same.
	void Times(uint32_t least_ms, uint32_t most_ms, uint32_t settle_ms);
	// For the tests, before Start: how many bytes are compared at a time, at most 256 KiB.
	void Window(uint32_t bytes);
	// For the tests, any thread, from the next pass on: passes as usual, none at all (SCF_STOPPED from then on), or one behind the other
	// without a pause.
	enum EPace { PACE_USUAL = 0, PACE_NONE = 1, PACE_WITHOUT_PAUSE = 2 };
	void Pace(EPace pace);
	// For the tests, before Start: is called whenever the thread is about to read from the file of a module.
	void Disk(void (*reads)());
	// For the tests: its handle, null before Start.
	void* Thread() const;

	// CODEFULL items of a process, and those of them that tell of other functions only. Of one function such an item tells every new state
	// until so many are known, and so many times that it changes to a known one.
	enum { kKept = 64, kKeptFunctions = 40, kFunctionStates = 4, kFunctionRepeats = 3 };

private:
	struct SState;
	SState* m_state;
};

}	// namespace srmd
