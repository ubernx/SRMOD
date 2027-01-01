#pragma once

// The lightning of an open demo (design G.6): while the pointer is set, the
// thunderbolt effect of the environment shows this bolt and makes none of its own. The player sets it; NULL without a demo.

struct SSrmBoltShow
{
	int			model;			// place in the collection that the weather names; below 0: no bolt
	Fmatrix		matrix;			// as recorded: the size is in it
	float		life, at;		// seconds: how long it lives, how old it is
};

extern ENGINE_API const SSrmBoltShow* g_srm_bolt_show;
