#pragma once

// Development aids of the elevator zone experiment (tas_editor_dev floor, floorscan): lines about
// the floor triangles of the level's static collision mesh, read through a private CDB::COLLIDER
// and the material library. They read nothing else and change nothing. Both print
// "[tas_editor] dev floor refused: no level" without a level or an actor. The caller flushes the log.

// "floor pos=<x>,<y>,<z> tri=<id> y=<hex> <hex> <hex> exact=<0|1> tilt=<t> mtl=<name> flags=<hex>
// edge=<m> other=<m>" for the first non-passable triangle under at (the actor's position when at
// is NULL): a ray from 0.6 m above it, 3 m down. "floor pos=<x>,<y>,<z> none" without one.
void TasEdFloorProbeFloor(const Fvector* at);
// The upward (normal y above 0.7), non-passable triangles within radius metres of the actor by
// class: a summary line, the exact, near and slope lines, the seams between exact triangles of one
// height, then "floorscan end".
void TasEdFloorProbeScan(float radius);
