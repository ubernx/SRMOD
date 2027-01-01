#ifndef XR_3DA_STRAFEBOT_H_INCLUDED
#define XR_3DA_STRAFEBOT_H_INCLUDED
#pragma once

// Strafebot - the engine adapter of the model-based airborne strafe controller.
//
// Once per actor update (CActor::shedule_Update calls StrafebotUpdate before g_cl_CheckControls) the adapter
// reads the actor's physics state through the read-only CEntityAlive accessors and the physics-world constants
// through IGame_Level, hands them to strafe_model::Controller (StrafeModel.h) and writes the camera yaw the
// controller decided on. The controller replicates the engine's airborne physics (control force, jump kick,
// brake, drag, the dead band of SetAcceleration) and picks, on every tick of a jump, the direction that gives
// the largest horizontal speed gain among the directions the physics will accept. It steers only jumps taken
// with a movement key held on the jump tick and the next one, logs once per jump when it cannot be exact
// (lockstep off or above 1), and prints one summary line per steered jump with its self-check counters.
// Spec: the design (D3, D5, D6).
//
// Console commands (xrGame/console_commands.cpp, read by name each tick): tas_strafebot, tas_strafebot_side,
// tas_strafebot_kick_margin, tas_strafebot_band_margin, tas_strafebot_log, tas_strafebot_debug,
// tas_strafebot_nofrontback, tas_strafebot_smoothcam, tas_strafebot_smoothcam_fadetime; tas_strafebot_rearm calls
// StrafebotRearm.
//
// tas_strafebot_smoothcam (StrafeSmoothCam.h, the spec)
// draws the first-person view from a smooth camera that looks where the actor flies: from the bot's first write of a
// jump it follows the heading of the actor's horizontal velocity smoothly (a critically damped filter, 99 percent
// settled in 100 ms) and never uses the bot's yaw, so the bot's staircase of steps is not drawn; after the hopping
// stops the view switches to the real camera once the actor has stood on the ground for
// tas_strafebot_smoothcam_fadetime milliseconds (0: at the landing). The pitch is never touched. Only the render
// pass is turned (device.cpp swaps the device camera around the render and puts it back after End(); CHudItem turns the
// weapon HUD model with it); gameplay reads the bot's camera as before.

// Runs one controller tick; current_step is the physics step count at the call (GamePhysicsStep()).
ENGINE_API void StrafebotUpdate(u64 current_step);
// The side the active jump is steered to: -1 left, +1 right, 0 while no jump is being steered. The CGaz HUD
// computes its green line for this side so that it shows the direction the bot is aiming for.
ENGINE_API int StrafebotCurrentSide();
// Re-arms the bot for the current jump after a lift exit (spec 2026-11-21-tas-elevator 8.2): with tas_strafebot
// on, the controller's jump is opened again at once and may be steered without a latched movement bit until the
// actor stops jumping, and "[strafebot] rearmed" is logged outside an editor session; with the bot off nothing
// happens. The replayer calls it when liftexit() resolves; the console command tas_strafebot_rearm does too.
ENGINE_API void StrafebotRearm();
// Called when a level unloads or its objects are removed (level change, quit to the menu, quickload): prints
// the summary of a jump steered until then with the stats so far and forgets the controller, so the next
// actor starts clean even when it is allocated at the same address.
ENGINE_API void StrafebotLevelUnload();

// The summary of one steered jump for the editor. tick_start is the tick count at the end minus the ticks the
// jump was steered; speeds are horizontal, at the takeoff and at the end.
struct SStrafebotJumpSummary { u64 tick_start, tick_end; int side; u32 kicks, mismatches; float max_velocity_error; float speed_start, speed_end; };
// The summary of a jump that ended since the last call; filled only while an editor session is active.
ENGINE_API BOOL StrafebotTakeJumpSummary(SStrafebotJumpSummary& out);
// The controller state as one block: returns the size needed and writes only when capacity is large enough.
ENGINE_API u32  StrafebotStateSave(void* buffer, u32 capacity);
ENGINE_API BOOL StrafebotStateLoad(const void* buffer, u32 size);

// tas_strafebot_smoothcam. CActor::cam_Update calls StrafebotSmoothCamCameraUpdate right after the actor's camera
// manager is updated, with the inertia that update used (psCamInert, or 0 when the camera's direction is rigid): the
// render offset is taken there from the actor's camera yaw of that update (smooth heading - camera yaw) and passes
// through the same filter as the device direction.
ENGINE_API void StrafebotSmoothCamCameraUpdate(float inert);
// CActor::cam_Update calls this on every call, also before its holder early return (with FALSE): TRUE exactly
// when that call puts the actor's first-person camera into the device. The render swap applies only then.
ENGINE_API void StrafebotSmoothCamView(BOOL first_person);
// TRUE only while a swapped render is in progress; out is the render rotation about the device camera position
// (T(p) * R * T(-p)), which CHudItem puts on top of the weapon HUD model's transform for the render.
ENGINE_API BOOL StrafebotSmoothCamRenderXform(Fmatrix& out);
// The yaw offset, in camera-yaw radians, that a render would apply now (StrafebotSmoothCamOffsetNow below). CHudItem
// turns the gameplay direction by it to feed a second weapon inertion state with the smooth view direction, so
// that a swapped render shows the inertion sway of the smooth view, not that of the bot's steps.
ENGINE_API float StrafebotSmoothCamHudOffset();
// Ends the smooth view that a finished jump still holds (up to the fade time on the ground), for the render and for a demo.
// Only a write of the strafebot engages it again.
ENGINE_API void StrafebotSmoothCamReset();
// The same offset for a second tracker that runs as if tas_strafebot_smoothcam were on, whatever the variable says (0
// outside the first-person view and during a precache): the smooth view that an srm demo records beside the view drawn,
// so that a demo can show it with the variable on or off (device.cpp, SRMDemoNoteViewTurn). CHudItem runs the weapon's
// sway a third time for it, for the demo only (SRMDemoNoteViewHud). It reads no console value.
ENGINE_API float StrafebotSmoothCamDemoOffset();
// The tracker as one block, apart from the controller block (render-only: the editor savestate keeps it in its
// cosmetic view chunk): returns the size needed and writes only when capacity is large enough.
ENGINE_API u32  StrafebotSmoothCamStateSave(void* buffer, u32 capacity);
ENGINE_API BOOL StrafebotSmoothCamStateLoad(const void* buffer, u32 size);

// Engine only (device.cpp), not exported. The yaw offset, in camera-yaw radians, that the render applies now:
// 0 unless tas_strafebot_smoothcam was on at the last actor camera update, that update put the first-person view
// into the device and no precache is running. It reads no console value (the render may overlap the secondary
// thread).
float StrafebotSmoothCamOffsetNow();
// Engine only (device.cpp): publishes the HUD rotation of the swapped render for StrafebotSmoothCamRenderXform,
// or clears it (NULL).
void StrafebotSmoothCamPublishXform(const Fmatrix* xform);
// Engine only (device.cpp): tas_strafebot_debug as the last actor camera update read it, for the
// "[strafebot] smoothcam frame" line of a swapped render.
BOOL StrafebotSmoothCamDebugLog();

#endif // XR_3DA_STRAFEBOT_H_INCLUDED
