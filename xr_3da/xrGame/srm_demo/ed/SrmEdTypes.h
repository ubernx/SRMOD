#pragma once
#include "../../../srm_demo/SrmEffectors.h"

// The contract of the demo editor (design H.10): the model, which is
// all the editor may know of the player, the commands, the project, and the functions that its parts offer each other.
// Pure: standard library, the toolkit srm_ui and SrmCamPath only.
//
// Who defines what: SrmEdState.h the state structs; SrmEdProject, SrmEdCamera, SrmEdPathEdit, SrmEdGizmo, SrmEdTimeline,
// SrmEdCommands and SrmEdShell the functions under their names below. Their headers include this one, add what is their
// own and define the two classes CEdUndo and CEdShell.
//
// Conventions: t_us and every other int64_t time is demo time in microseconds. Lengths are in metres, angles in degrees
// with the signs of SrmCamPath.h. Texts are Windows-1251, as the toolkit draws them. A parameter "aspect" is
// width / height; only SEdRecCamera::aspect is the engine's height / width.
// For zero-initialized state, start from "SEdProject p = {};".

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>
#include "../../srm_ui/SrmCamPath.h"
#include "../../srm_ui/SrmSpeedMap.h"
#include "../../srm_ui/SrmUiContext.h"
#include "../../srm_ui/SrmUiWorldDraw.h"

namespace srmd { namespace ed {

// ---------------------------------------------------------------------------------------------
// The model (H.10.1)
// ---------------------------------------------------------------------------------------------

// The numbers of the file format under names of the editor, because the pure layer does not include
// srm_demo/format. srm_ed_fake_test holds the two against each other.
enum EEdTas     { eTasNotBuiltIn = 0, eTasBuiltIn, eTasUsed };
enum EEdFile    { eFileClosed = 0, eFileNotClosed, eFileAltered };                            // SEdInfo::state
enum EEdSegment { eSegMenu = 0, eSegLoading, eSegLevel, eSegSequence, eSegGap };
enum EEdMark    { eMarkRunStart = 1, eMarkSplit, eMarkFinish, eMarkTimerReset, eMarkLevelChange, eMarkQuickLoad, eMarkSaveWritten, eMarkDeath, eMarkPause,
                  eMarkDropped, eMarkIgtSetback, eMarkSleepGap, eMarkFeature, eMarkTeleport, eMarkVidmode, eMarkSaveLoaded };
enum EEdPick    { ePickNothing = 0, ePickActor, ePickPuppet, ePickPoint };                    // the numbers of srmui::ECamLook
enum EEdFolder  { eFolderProjects = 0, eFolderCampaths, eFolderPresets, eFolderKeys, eFolderRecovery, eFolderCount };

// What the pure layer has and version 1 does not offer (H): the check panel, "Delete preset", the recovery copy by timer,
// "Render all", single pictures, supersampling, the outputs without a sink and the extras K.2 and K.5. The editor over a demo
// sets it to false; the tests and the preview pages keep it.
__declspec(selectany) bool g_ed_extras = true;

struct SEdProject;
struct SEdRenderParams;

// frame_us: the mean length of a frame, for "one frame" of a step. sealed_us: time of the last seal. What lies behind it
// is the unsealed tail and is drawn hatched; without a tail it is length_us. length_us: the editor works with the first
// kCamMaxTime (10 days) of a take; the time line holds a greater length to that.
struct SEdInfo      { char name[96]; uint8_t take_id[16]; int64_t length_us; uint32_t tas;   // 0 not built in, 1 built in, 2 used
                      uint32_t checked, state; char status[96]; float frame_us;               // state: ST_* of C.7.4
                      int64_t sealed_us; };
struct SEdSegment   { int kind; int64_t t0_us, t1_us; char level[64]; bool installed; };      // kinds of C.7.10
struct SEdMark      { int64_t t_us; int kind; bool unsealed; char text[96]; };
struct SEdActor     { bool present; float pos[3], vel[3], yaw, pitch; };                      // pos: the feet
struct SEdRecCamera { bool present; float pos[3], dir[3], top[3], fov, aspect; };             // fov x aspect: the vertical angle
struct SEdPick      { int kind; char name[96]; int ordinal; float point[3], distance; };      // 0 nothing, 1 actor, 2 puppet, 3 world point
struct SEdJob       { bool running; int64_t frame, frames; float fps; char message[160]; };
// What the render dialog shows before a start (I.1); the model may answer "pending" while a probe runs.
struct SEdRenderCheck { int encoder;            // 0 pending, 1 available, 2 not available (message says why)
                        char encoder_name[128]; // as the helper reports it
                        int memory;             // 1 enough, 2 refused (I.5)
                        int free_mib, largest_mib, video_mib;
                        int64_t frames, est_bytes; float est_seconds;
                        char message[160]; };

struct IEdModel {
	// facts; every one that takes a time is a pure function of it inside the loaded level segment or a sequence over it (a
	// tutorial). Outside (another level, menu, loading, gap, a level that is not installed) the answer is false and
	// "present" is false.
	virtual void    Info         (SEdInfo& out) const = 0;
	virtual int     SegmentCount () const = 0;
	virtual void    Segment      (int i, SEdSegment& out) const = 0;
	virtual int     MarkCount    () const = 0;
	virtual void    Mark         (int i, SEdMark& out) const = 0;
	virtual int64_t ShownTime    () const = 0;                                     // while Busy: the time before the load
	// The time whose picture the player shows at t: a menu that has drawn nothing yet shows the end of the level before it.
	virtual int64_t PictureTime  (int64_t t_us) const                              { return t_us; }
	// srm_demos_shotpath_limit: so many points of the camera paths are drawn, those nearest to the playhead; 0: all (EdShotsShown).
	virtual int     PointLimit   () const                                          { return 0; }
	virtual bool    Busy         (float* percent) const = 0;                       // a level segment is loading; percent may be NULL
	virtual bool    Actor        (int64_t t_us, SEdActor& out) const = 0;          // the actor track (trail, follow, third person)
	virtual bool    RecCamera    (int64_t t_us, SEdRecCamera& out) const = 0;      // the recorded camera
	virtual bool    Target       (int kind, const char* name, int ordinal, int64_t t_us, float out[3]) const = 0;   // look-at targets: eLookActor, eLookPuppet
	virtual bool    Pick         (const float origin[3], const float dir[3], int64_t t_us, SEdPick& out) const = 0; // puppets and static geometry; dir: unit vector
	virtual float   RayStatic    (const float origin[3], const float dir[3], float max_dist) const = 0;             // third person; max_dist: nothing hit
	// The times about t_us, at most reach_us to each side, between which the recorded camera runs without a cut and the model knows it (K.1).
	virtual void    CameraSpan   (int64_t t_us, int64_t reach_us, int64_t& t0_us, int64_t& t1_us) const   { t0_us = t_us - reach_us; t1_us = t_us + reach_us; }
	// A teleport of the actor (or another actor) behind t0_us and not after t1_us: the trail (K.3) draws no line there.
	virtual bool    ActorCut     (int64_t /*t0_us*/, int64_t /*t1_us*/) const                  { return false; }
	// Project files hold file time, the real microseconds of the take (EdProjectToDemo); these give demo time of a file time
	// and back, both rounded down (srm_demo/dev/SrmPaceMap.h). The same for a take without lockstep. Negative: unchanged.
	virtual int64_t DemoOfFile   (int64_t file_us) const                                       { return file_us; }
	virtual int64_t FileOfDemo   (int64_t demo_us) const                                       { return demo_us; }
	// commands
	virtual void    Show         (int64_t t_us) = 0;                               // seek; the shell owns play, speed and loop
	virtual void    SetHud       (uint32_t group_mask, bool weapon_model) = 0;     // bit n: group n of the 2D list (E.6a), 1 to 17
	virtual void    SetSound     (bool on) = 0;                                    // preview, 1x forward only
	virtual void    StartRender  (const struct SEdProject& p, int range, const struct SEdRenderParams& r) = 0;     // one range; a refusal is told by Job
	virtual void    CancelRender () = 0;
	virtual void    Job          (SEdJob& out) const = 0;
	// The probe of the encoder and the check of the memory for these parameters (H.10.8, I.1, I.5); the render dialog
	// asks when it opens, when size, rate, codec, encoder, output, sub-frames or supersampling changed, and again while
	// the answer is pending. encoder is the answer for the output r names: the encoder process for mp4, the user's
	// ffmpeg for ffmpeg, "available" for pictures. range -1: no range (the project's preset).
	virtual void    RenderCheck  (const struct SEdProject& p, int range, const struct SEdRenderParams& r, SEdRenderCheck& out) = 0;
	// One picture at t_us with the parameters r through the image-sequence sink (extra K.5): the camera a render of
	// range (-1 none) shows at t_us, r.output TGA or PNG, no sound. Told by Job like a render.
	virtual void    StartFrame   (const struct SEdProject& p, int range, int64_t t_us, const struct SEdRenderParams& r) = 0;
	virtual void    StartCheck   () = 0;
	virtual bool    CheckText    (char* out, size_t cap) const = 0;                // false: still running
	virtual bool    ReadFile     (int folder, const char* name, std::string& out) = 0;   // 0 projects, 1 campaths, 2 presets, 3 keys, 4 recovery
	virtual bool    WriteFile    (int folder, const char* name, const std::string& text, bool quiet = false) = 0;   // name already reduced (H.8), without extension: the folder gives it
	virtual int     ListFiles    (int folder, char names[][64], int cap) = 0;      // names as WriteFile takes them, sorted; returns how many it filled in
	// When the file was written; a larger number is later. Only compared.
	virtual int64_t FileTime     (int /*folder*/, const char* /*name*/)                       { return 0; }
	// Gives the file another name, <name>_old<n>, so that nothing takes its place. False: it is still where it was. No such file: true, to = name.
	virtual bool    Aside        (int /*folder*/, const char* /*name*/, char (&/*to*/)[64])   { return false; }
	virtual const char* EffectsStatus() const { return "Preview ready"; }
	virtual void    CloseDemo    () = 0;
protected: ~IEdModel() {}
};

// ---------------------------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------------------------

// Fields that a command does not use are 0. What the names leave open:
// CMD_SELECT        i index, f[0] kind (EEdSel): the only way to select a speed key, a range or a bookmark
// CMD_KEY_SELECT    a key of the selected shot; for a key of another shot CMD_SHOT_SELECT goes first
// CMD_KEY_NUDGE     moves whatever keys, speed key or bookmark is selected: by i frames, or by t microseconds if i is 0
// CMD_RANGE_IN, OUT t the new edge, i the range, -1 for the active one
// CMD_SPEED_KEY_SET t, f[0] the speed; 0 takes the speed that holds there already
// CMD_PRESET_SAVE   text the name, i the range whose parameters it keeps (-1: the project's); the range takes it as its preset
// CMD_PRESET_DELETE text the name of a preset of the user
// CMD_RENDER_FRAME  i the range (-1 none), t the demo time: one picture with that range's parameters (K.5)
// While a drag is open (SrmEdState.h) a command changes the project without an undo step of its own.
enum EEdCmd { CMD_NONE, CMD_PLAY, CMD_PLAY_BACK, CMD_STOP_RETURN, CMD_STEP /*i frames*/, CMD_SEEK /*t*/, CMD_HOME, CMD_END,
	CMD_SPEED_STEP /*i*/, CMD_VIEW /*i: 1..5*/, CMD_PATH_VIEW, CMD_KEY_SET, CMD_KEY_SELECT /*i, f[0] additive*/, CMD_KEY_NEXT,
	CMD_KEY_PREV, CMD_KEY_NUDGE /*i frames*/, CMD_KEY_FIELD /*i field, f[0] value*/, CMD_KEY_CHANNEL /*i mask*/, CMD_SPEED_KEY_SET,
	CMD_LOOK_TARGET, CMD_BOOKMARK_ADD, CMD_BOOKMARK_NEXT, CMD_RANGE_IN, CMD_RANGE_OUT, CMD_LOOP, CMD_EVENT_NEXT, CMD_EVENT_PREV,
	CMD_SHOT_ADD /*i kind*/, CMD_SHOT_SELECT /*i*/, CMD_SHOT_PLAY, CMD_PATH_TOOL /*i: even speed, shift, scale, move here, rotate, reverse*/,
	CMD_PATH_SAVE /*text*/, CMD_PATH_LOAD /*text, i mode*/, CMD_FRAME_SELECTION, CMD_GRID, CMD_HUD, CMD_HUD_GROUP /*i*/, CMD_PANEL /*i*/,
	CMD_CAM_GO /*i*/, CMD_CAM_STORE /*i*/, CMD_ROLL_LEVEL, CMD_FOV_RESET, CMD_RENDER_DIALOG, CMD_RENDER_START /*i range, -1 all*/,
	CMD_RENDER_CANCEL, CMD_CHECK, CMD_UNDO, CMD_REDO, CMD_SAVE, CMD_COPY, CMD_PASTE, CMD_DUPLICATE, CMD_SELECT_ALL, CMD_DELETE,
	CMD_ESCAPE, CMD_MENU /*i item*/, CMD_CLOSE_DEMO, CMD_SELECT /*i index, f[0] kind*/, CMD_PRESET_SAVE /*text, i range*/, CMD_PRESET_DELETE /*text*/,
	CMD_RENDER_FRAME /*i range, t*/, CMD_TRAIL, CMD_EFFECTS, CMD_FX_SET, CMD_FX_RESET, CMD_FX_BYPASS, CMD_FX_MOVE /*i from, t to*/, CMD_FX_ORDER_RESET,
	CMD_PLUGIN /*i: 0 shown or not, 1 its width*/, CMD_COUNT };
struct SEdCmd { EEdCmd id; int i; int64_t t; float f[4]; char text[64]; };
enum EEdPathTool { eToolEvenSpeed = 0, eToolShift, eToolScale, eToolMoveHere, eToolRotate, eToolReverse, eToolCount };
enum EEdPathLoad { eLoadInPlace = 0, eLoadAtActor };                                 // CMD_PATH_LOAD and EdPathInsert (H.8)

// ---------------------------------------------------------------------------------------------
// SrmEdProject (pure)
// ---------------------------------------------------------------------------------------------
// The names of ranges, bookmarks and shots keep what was typed (Windows-1251, 48 characters, no control characters); only a
// name that becomes a file's is reduced (H.8).
const int kEdNameSize = 49;                                                          // with the zero
struct SEdRange    { char name[kEdNameSize]; int64_t t_in, t_out; char preset[32]; int fallback_view; };
struct SEdBookmark { char name[kEdNameSize]; int64_t t_us; };
struct SEdCamMark  { bool set; float pos[3], yaw, pitch, roll, fov; };

// The choices of I.1. jitter, music and mark_tas are 0 or 1, supersample is 1 or 2 per axis.
enum EEdOutput    { eOutMp4 = 0, eOutFfmpeg, eOutTga, eOutPng, eOutCount };          // TGA and PNG: a picture per frame and a WAV file
enum EEdCodec     { eCodecH264 = 0, eCodecHevc, eCodecCount };
enum EEdEncoder   { eEncoderAuto = 0, eEncoderSoftware, eEncoderHardware, eEncoderCount };
enum EEdProfile   { eProfileMain = 0, eProfileHigh, eProfileCount };
enum EEdRateMode  { eRateQuality = 0, eRateBitrate, eRateCount };                    // uses qp, uses bitrate_kbps
enum EEdContainer { eContainerMp4 = 0, eContainerFragmented, eContainerCount };
enum EEdAudio     { eAudioOff = 0, eAudioAac, eAudioWav, eAudioCount };
enum EEdGamma     { eGammaRecorded = 0, eGammaNeutral, eGammaCurrent, eGammaCount };   // current: rs_c_gamma and the like as set now
enum EEdLoads     { eLoadsKeep = 0, eLoadsCut, eLoadsCount };
struct SEdRenderParams { int width, height, fps_num, fps_den, output, codec, encoder, profile, gop_ms, rate_mode, qp, bitrate_kbps,
                         container, audio, audio_rate, audio_kbps, subframes, shutter_deg, jitter, supersample, gamma, loads, music, mark_tas,
                         fast_subframes; };                                         // 0, or an output frame with much motion gets up to 32 or 64 (I.4)
// Where a render draws the timer, the speedometer and the position (extra K.4): scale 0.25 to 4 about the group's own
// place, 0 is the same as 1 (a project from before); x, y move it by pixels of a 1920x1080 picture.
enum EEdHudXf     { eHudXfTimer = 0, eHudXfSpeed, eHudXfPosition, eHudXfCount };     // the groups 11, 12, 13 (G.7)
struct SEdHudXf    { float scale, x, y; };
struct SEdProject  { uint8_t take_id[16]; char take_name[96]; std::vector<srmui::SCamShot> shots; std::vector<srmui::SSpeedKey> speed;
                     std::vector<SEdBookmark> bookmarks; std::vector<SEdRange> ranges; SEdCamMark cam[4]; uint32_t hud_groups;
                     bool hud_model; char preset[32]; SEdHudXf hud_xf[eHudXfCount]; SEffectors effectors = FxDefaults(); };
bool EdProjectWrite(const SEdProject& p, std::string& out);                          // text "srproj 1" ... "end", strict like .srcam
bool EdProjectParse(const char* text, size_t n, SEdProject& out, srmui::SCamFileError& err);
// The file holds file time, the editor demo time (they differ for a lockstep take, PLAN 2026-12-18 R6): a project read for
// the take goes through EdProjectToDemo, one written through EdProjectToFile (SrmEdProject.h).
void EdProjectToDemo(SEdProject& p, const IEdModel& m);
void EdProjectToFile(SEdProject& p, const IEdModel& m);
bool EdPresetWrite (const SEdRenderParams& r, const char* name, std::string& out);
bool EdPresetParse (const char* text, size_t n, const char* name, SEdRenderParams& out);
bool EdRenderParamsValid(const SEdRenderParams& r, const char** why);                // the ranges of I.1
class CEdUndo;                                                                       // SrmEdProject.h: Push(p), Undo(p), Redo(p), Clear()

struct SEdState;                                                                     // SrmEdState.h
struct SEdView;
struct SEdSelection;

// ---------------------------------------------------------------------------------------------
// SrmEdCamera (pure): every view is a function of demo time and parameters
// ---------------------------------------------------------------------------------------------
struct SEdCamOut { srmui::SCamPose pose; float fov_y_deg; bool cut; int shot; };     // fov_y_deg: the true vertical angle; shot: -1 without one
void EdCamera     (const SEdState& s, const SEdProject& p, const IEdModel& m, int64_t t_us, float aspect, SEdCamOut& out);
void EdCamFirst   (const IEdModel& m, int64_t t_us, float aspect, SEdCamOut& out);
void EdCamThird   (const IEdModel& m, int64_t t_us, const srmui::SCamView& v, SEdCamOut& out);   // lag = kernel over demo time
void EdCamFollow  (const IEdModel& m, int64_t t_us, const srmui::SCamView& v, SEdCamOut& out);
void EdCamShot    (const srmui::SCamShot& shot, const IEdModel& m, int64_t t_us, SEdCamOut& out); // CCamPath::Eval with the model's targets
float EdFovY      (float fov_deg, float aspect);                                                 // the short-side rule of H.6
void EdFreeCamStep(SEdView& v, const struct SEdHeld& held, float look_dx, float look_dy, float wheel, float dt);

// ---------------------------------------------------------------------------------------------
// SrmEdPathEdit (pure): operations on the project; each returns false and changes nothing when it does not apply
// ---------------------------------------------------------------------------------------------
bool EdKeySet     (SEdProject& p, SEdSelection& sel, int64_t t_us, const srmui::SCamPose& pose, float fov, uint32_t mask);
bool EdKeysDelete (SEdProject& p, SEdSelection& sel);
bool EdKeysNudge  (SEdProject& p, const SEdSelection& sel, int64_t delta_us);        // keys never pass each other
bool EdKeyMove    (SEdProject& p, const SEdSelection& sel, const float delta[3]);
bool EdKeyField   (SEdProject& p, const SEdSelection& sel, int field, float value);
bool EdPathTool   (SEdProject& p, const SEdSelection& sel, int tool, const float arg[4]);
// A shot on the clipboard is a project file, in file time when m is given (EdProjectToFile; keys are relative and stay).
bool EdKeysCopy   (const SEdProject& p, const SEdSelection& sel, std::string& clip, const IEdModel* m = 0);
bool EdKeysPaste  (SEdProject& p, SEdSelection& sel, const std::string& clip, int64_t t_us, const IEdModel* m = 0);
bool EdPathInsert (SEdProject& p, SEdSelection& sel, const srmui::SCamPath& path, int64_t t_us, int mode, const SEdActor& actor);

// ---------------------------------------------------------------------------------------------
// SrmEdGizmo (pure): handles and world drawing
// ---------------------------------------------------------------------------------------------
enum EEdHit { eHitNone = 0, eHitCentre, eHitAxis, eHitPlane, eHitKey, eHitPath };
struct SEdViewProj { float view[16], proj[16]; float width, height; float eye[3]; }; // matrices laid out as srmui::SMat4
struct SEdHit      { int kind; int shot, key, axis; float depth; int64_t t_us; };    // 0 none, 1 centre, 2 axis, 3 plane, 4 key dot, 5 path line
                                                                                     // axis: 0 x, 1 y, 2 z; of a plane its normal
                                                                                     // t_us: demo time of the key, or of the path's place nearest to the pointer
void EdGizmoHit   (const SEdProject& p, const SEdSelection& sel, const SEdViewProj& vp, float px, float py, float ui_scale, SEdHit& out);
bool EdGizmoDrag  (const SEdHit& hit, const SEdViewProj& vp, const float key_pos[3], float px0, float py0, float px, float py,
                   bool fine, bool grid, float delta_out[3]);
void EdWorldDraw  (const SEdState& s, const SEdProject& p, const IEdModel& m, const SEdViewProj& vp, const SEdHit& hover,
                   srmui::CWorldDrawList& depth_tested, srmui::CWorldDrawList& see_through);

// ---------------------------------------------------------------------------------------------
// SrmEdTimeline (pure): lanes are data
// ---------------------------------------------------------------------------------------------
enum EEdLane { eLaneSegment = 0, eLaneEvents, eLaneCamera, eLaneSpeed, eLaneRange, eLaneCount };
struct SEdLaneItem { int64_t t0_us, t1_us; int kind, index; unsigned colour; char label[32]; bool hatched, selected; };
struct SEdLane     { int id; char title[16]; float height; std::vector<SEdLaneItem> items; };   // segment, events, camera, speed, range
void EdTimelineBuild(const SEdState& s, const SEdProject& p, const IEdModel& m, std::vector<SEdLane>& out);
// p and m are for reading only: the curve of the speed keys, film time, the full text of a mark, the copy for a drag.
void EdTimelinePanel(srmui::ui::CContext& ui, const srmui::ui::SRect& r, const std::vector<SEdLane>& lanes, const SEdProject& p,
                     const IEdModel& m, SEdState& s, std::vector<SEdCmd>& out);      // draws, handles wheel, pan, seek, ghost playhead, drags

// ---------------------------------------------------------------------------------------------
// SrmEdCommands, SrmEdShell (pure)
// ---------------------------------------------------------------------------------------------
bool EdRun(const SEdCmd& c, SEdState& s, SEdProject& p, CEdUndo& undo, IEdModel& m);
struct SEdHeld     { bool forward, back, left, right, up, down, fast, roll_left, roll_right, look, alt, ctrl, shift; };
struct SEdFrameIn  { srmui::ui::SInput ui; const char* const* key_down; int key_count; SEdHeld held; float raw_dx, raw_dy, real_dt;   // real_dt: seconds
                     float width, height, ui_scale, render_aspect; };
struct SEdFrameOut { SEdCamOut camera; const srmui::ui::CDrawList* ui; const srmui::CWorldDrawList* world_depth; const srmui::CWorldDrawList* world_top;
                     bool capture_mouse, close; };
class CEdShell;                                                                      // SrmEdShell.h: Open(m), Frame(in, out), Close()

}}
