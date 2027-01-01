#ifndef XR_3DA_CGAZ_H_INCLUDED
#define XR_3DA_CGAZ_H_INCLUDED
#pragma once

// CGaz HUD - the in-world overlay of the model-based strafebot (spec D4).
// It draws world-space lines of length tas_cgaz_length from the actor's physics body position:
//   Cyan   : the horizontal velocity direction, while moving.
//   Yellow : the control direction the physics currently holds (the latched vector), while it is non-zero.
//   Red    : the two boundaries of the cone around the displacement from the jump depart position in which
//            the jump kick no longer fires, while jumping and once that displacement reaches 0.3 m.
//   Green  : the greedy optimum the strafebot steers to (strafe_model::Optimum with the bot's side), while
//            jumping and the horizontal speed is at least tas_cgaz_threshold.
// The green line is computed by the same function the bot uses, so the HUD and the bot cannot disagree.
// The HUD reads the physics state and changes nothing.
//
// Console commands (xrGame/console_commands.cpp):
//   tas_cgaz           0/1       enable the overlay                 (default 0)
//   tas_cgaz_length    <meters>  line length                        (default 7.0)
//   tas_cgaz_threshold <m/s>     minimum speed for the green line   (default 3.0)
//   tas_cgaz_width     <meters>  line width                         (default 0.05)

ENGINE_API BOOL CgazEnabled();
ENGINE_API void CgazRender();

#endif // XR_3DA_CGAZ_H_INCLUDED
