#pragma once

// From an object of the game to its puppet in the file (design C.7.9,
// E.6a SND START and EVT HIT). The world encoder implements it (SrmEncWorld.h, WorldPuppets); the sound and the
// evidence encoder ask it. Writer thread only.
//
// A fact of another thread can only name an object by its address, and addresses are used again. So an address is
// looked up once, soon after the fact, and what is kept is the capture's key, which is never used twice in a process.
//
// Pure: standard library types only.

#include <stdint.h>

namespace srmd {

struct ISrmPuppetMap
{
	// The key of the puppet whose object has this address now; 0: none.
	virtual uint32_t KeyOf(uint32_t object) const = 0;
	// The puppet's id in the file now; 0: it is gone. An object can get another id during its life.
	virtual uint32_t PuppetOf(uint32_t key) const = 0;
	// The actor was set to another place (EVT TELEPORT): the next X of his puppet is a cut (E.6a WORLD X).
	virtual void Cut() {}
protected:
	~ISrmPuppetMap() {}
};

}	// namespace srmd
