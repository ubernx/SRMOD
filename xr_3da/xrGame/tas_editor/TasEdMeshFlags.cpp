#include "stdafx.h"
#include "TasEdMeshFlags.h"
#include "TasEdWorld.h"
#include "../Physics.h"
#include "../ExtendedGeom.h"

// The default is mode 1: the flags are what they were meant to be, scratch space of one collision. In
// the measurements of bar hunt 2 it left the usual traces of baseline and baseline_bar unchanged.
int					g_tas_triflags			= 1;
BOOL				g_tas_triflags_poison	= FALSE;

bool TasEdMeshFlagsActorGeom(dxGeomUserData* data)
{
	if (!data || !data->ph_object)
		return false;
	return data->ph_object == TasEdWorldActorObject();
}
