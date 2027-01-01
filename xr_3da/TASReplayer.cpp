#include "stdafx.h"
#pragma hdrstop

#include "TASReplayer.h"
#include "TASTrace.h"
#include "SrmPure.h"
#include "TASReplayPhysics.h"
#include "TASLockstep.h"
#include "SpeedrunTimer.h"
#include "TASScriptGrammar.h"
#include "TASReplayerEditor.h"
#include "TASLiftModel.h"
#include "TASLevelChange.h"
#include "srm_demo/SRMDemoFacts.h"
#include "TASLevelChangeDecision.h"
#include "TASEditorHost.h"
#include "TASLevelReload.h"
#include "TASTestTools.h"
#include "TASStartCheck.h"

// g_tas_tick at the last StartProgram (TASReplayerScriptTick) and the hit record of the running program (TASReplayer.h).
// A fixed array: recording a hit in a true run allocates nothing on the heap.
static u64						s_tas_program_t0	= 0;
static const u32				c_tas_hit_record_max	= 1024;
static STASHitRecord			s_tas_hit_record[c_tas_hit_record_max];
static u32						s_tas_hit_stored	= 0;
static u32						s_tas_hit_count		= 0;
// The HUD line of a start check that found a difference (plan 2026-12-03-tas-loot-live-vs-true, W2): shown for 10 s.
static xr_string				s_tas_startcheck_hud;
static u32						s_tas_startcheck_hud_until	= 0;
// The model uses the CRT math names that xrCore marks deprecated (C4995), as in Strafebot.cpp.
#pragma warning(push)
#pragma warning(disable:4995)
#include "StrafeModel.h"
#include "TASLiftTurn.h"
#pragma warning(pop)
#include "Strafebot.h"

#include "device.h"
#include "GameFont.h"
#include "x_ray.h"
#include "xr_input.h"
#include "xr_ioconsole.h"
#include "xr_ioc_cmd.h"
#include "IGame_Level.h"
#include "xrGame\Level.h"
#include "xrGame\GamePersistent.h"
#include "xrGame\GameObject.h"
#include "xrGame\UICursor.h"
#include "xrGame\entity_alive.h"
#include "xrGame\MainMenu.h"
#include "xrGame\actor_defs.h"
#include "xrGame\xr_level_controller.h"
#include "xrGame\game_cl_base.h"
#include "xrGame\HUDManager.h"
#include "xrGame\ui_base.h"
#include "xrGame\xrServer.h"
#include "HW.h"
#include "FVF.h"
#include "R_Backend.h"
#include "Frustum.h"

#include <fstream>
#include <sstream>
#include <cctype>
#include <cmath>
#include <algorithm>

BOOL g_tas_replayer = FALSE;
BOOL g_tas_replayer_level_scripts = TRUE;
BOOL g_tas_replayer_saveloaded_default = TRUE;
BOOL g_tas_replayer_level_scripts_early = FALSE;
BOOL g_tas_replayer_startcheck = TRUE;		// plan 2026-12-03-tas-loot-live-vs-true, W2: the true run's start check (read-only lines)
BOOL g_tas_replayer_runcheck = TRUE;		// plan 2026-12-03-tas-loot-live-vs-true, R: the true run's run check (read-only lines; U3)
BOOL g_tas_replayer_ui_isolation = FALSE;	// plan 2026-12-03-tas-loot-live-vs-true, D2-D4 (TASReplayer.h); 0 keeps today's true run (U1)
int g_tas_marker_color = 0x00FF00;
int g_tas_marker_trail_color = 0xFF8000;

namespace
{
	static const char* TAS_LOG_PREFIX = "[tas_replayer]";
	static const u32 TAS_SCRIPT_KEY_MAX = 64;		// characters of a library key (path relative to its root, no extension)

	static bool is_single_game(const CLevel* level)
	{
		return level && level->game && level->game->Type() == GAME_SINGLE;
	}

	static bool is_server_level(const CLevel* level)
	{
		return level && level->Server && level->Server->client_Count() != 0;
	}

	static float default_time_factor()
	{
		return pSettings ? pSettings->r_float("alife", "time_factor") : 1.f;
	}

	static bool saved_game_exists(LPCSTR saved_game_name)
	{
		if (!saved_game_name || !saved_game_name[0])
			return false;

		string_path temp;
		string_path file_name;
		strconcat(temp, saved_game_name, SAVE_EXTENSION);
		FS.update_path(file_name, "$game_saves$", temp);
		return !!FS.exist(file_name);
	}

	static u64 tas_wait_step()
	{
		return (g_pGameLevel && g_pGameLevel->bReady && TASReplayPhysicsHasStepClock()) ? TASReplayPhysicsCurrentStep() : 0;
	}

	static xr_string normalize_level_key(const xr_string& value)
	{
		return xr_string(tasg::NormalizeLevelKey(std::string(value.c_str(), value.size())).c_str());
	}

	static xr_string active_level_key()
	{
		if (!g_pGameLevel)
			return xr_string();
		return normalize_level_key(g_pGameLevel->name().c_str());
	}

	static u32 rgb_to_argb(int rgb, u8 alpha)
	{
		const u32 value = u32(rgb) & 0x00FFFFFF;
		return D3DCOLOR_ARGB(alpha, (value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF);
	}

	static Fvector lifted_point(const Fvector& point, float y_offset)
	{
		Fvector result = point;
		result.y += y_offset;
		return result;
	}

	static float zone_render_min_half_extent()
	{
		return 0.01f;
	}

	static u8 zone_face_alpha()
	{
		return 20;
	}

	struct STASRenderState
	{
		DWORD lighting;
		DWORD zenable;
		DWORD zwrite;
		DWORD alpha_blend;
		DWORD src_blend;
		DWORD dest_blend;
		DWORD cull;
	};

	static bool begin_world_render(STASRenderState& state, BOOL enable_depth_test)
	{
		IDirect3DDevice9* device = HW.pDevice;
		if (!device)
			return false;

		RCache.OnFrameEnd();
		RCache.set_xform(D3DTS_WORLD, Fidentity);
		RCache.set_xform(D3DTS_VIEW, Device.mView);
		RCache.set_xform(D3DTS_PROJECTION, Device.mProject);
		device->SetFVF(FVF::F_L);

		device->GetRenderState(D3DRS_LIGHTING, &state.lighting);
		device->GetRenderState(D3DRS_ZENABLE, &state.zenable);
		device->GetRenderState(D3DRS_ZWRITEENABLE, &state.zwrite);
		device->GetRenderState(D3DRS_ALPHABLENDENABLE, &state.alpha_blend);
		device->GetRenderState(D3DRS_SRCBLEND, &state.src_blend);
		device->GetRenderState(D3DRS_DESTBLEND, &state.dest_blend);
		device->GetRenderState(D3DRS_CULLMODE, &state.cull);

		device->SetRenderState(D3DRS_LIGHTING, FALSE);
		device->SetRenderState(D3DRS_ZENABLE, enable_depth_test);
		device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
		device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
		device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
		device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
		device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
		return true;
	}

	static void end_world_solid_render(const STASRenderState& state)
	{
		IDirect3DDevice9* device = HW.pDevice;
		if (!device)
			return;

		device->SetRenderState(D3DRS_LIGHTING, state.lighting);
		device->SetRenderState(D3DRS_ZENABLE, state.zenable);
		device->SetRenderState(D3DRS_ZWRITEENABLE, state.zwrite);
		device->SetRenderState(D3DRS_ALPHABLENDENABLE, state.alpha_blend);
		device->SetRenderState(D3DRS_SRCBLEND, state.src_blend);
		device->SetRenderState(D3DRS_DESTBLEND, state.dest_blend);
		device->SetRenderState(D3DRS_CULLMODE, state.cull);
	}

	// The marker geometry of one frame (points, their connections, zones, the trail), collected first and
	// drawn with one state setup and a few DrawPrimitiveUP calls instead of one setup and draw per box: with
	// many zones or a long trail the per-box state changes and draws cost most of the frame. The lists keep
	// their memory from frame to frame.
	struct STASWorldBatch
	{
		xr_vector<FVF::L> depth_tris;		// depth-tested triangles: point markers, connection prisms, zone faces, trail
		xr_vector<FVF::L> depth_lines;		// depth-tested one-pixel lines along the connections: unbroken where a prism is thinner than a pixel
		xr_vector<FVF::L> overlay_tris;		// triangles drawn without the depth test: the zones' edges

		void clear() { depth_tris.clear(); depth_lines.clear(); overlay_tris.clear(); }
		bool empty() const { return depth_tris.empty() && depth_lines.empty() && overlay_tris.empty(); }
	};

	static void append_box_solid(xr_vector<FVF::L>& out, const Fvector& center, const Fvector& axis_x, const Fvector& axis_y, const Fvector& axis_z, float half_x, float half_y, float half_z, u32 color)
	{
		Fvector dx;
		Fvector dy;
		Fvector dz;
		dx.mul(axis_x, half_x);
		dy.mul(axis_y, half_y);
		dz.mul(axis_z, half_z);

		Fvector corners[8];
		corners[0].set(center).sub(dx).sub(dy).sub(dz);
		corners[1].set(center).add(dx).sub(dy).sub(dz);
		corners[2].set(center).add(dx).add(dy).sub(dz);
		corners[3].set(center).sub(dx).add(dy).sub(dz);
		corners[4].set(center).sub(dx).sub(dy).add(dz);
		corners[5].set(center).add(dx).sub(dy).add(dz);
		corners[6].set(center).add(dx).add(dy).add(dz);
		corners[7].set(center).sub(dx).add(dy).add(dz);

		static const u8 indices[36] = {
			0, 1, 2, 0, 2, 3,
			4, 6, 5, 4, 7, 6,
			0, 4, 5, 0, 5, 1,
			3, 2, 6, 3, 6, 7,
			0, 3, 7, 0, 7, 4,
			1, 5, 6, 1, 6, 2
		};

		const u32 first = (u32)out.size();
		out.resize(first + 36);
		for (u32 i = 0; i < 36; ++i)
			out[first + i].set(corners[indices[i]], color);
	}

	static void append_line_prism(xr_vector<FVF::L>& out, const Fvector& p0, const Fvector& p1, u32 color, float half_width)
	{
		Fvector direction;
		direction.sub(p1, p0);
		const float length = direction.magnitude();
		if (length <= EPS_S) {
			const Fvector center = p0;
			append_box_solid(out, center, Fvector().set(1.f, 0.f, 0.f), Fvector().set(0.f, 1.f, 0.f), Fvector().set(0.f, 0.f, 1.f), half_width, half_width, half_width, color);
			return;
		}
		direction.mul(1.f / length);

		Fvector reference_axis;
		if (_abs(direction.y) < 0.95f)
			reference_axis.set(0.f, 1.f, 0.f);
		else
			reference_axis.set(1.f, 0.f, 0.f);

		Fvector side_axis;
		side_axis.crossproduct(direction, reference_axis);
		side_axis.normalize_safe();
		if (side_axis.square_magnitude() <= EPS_S) {
			reference_axis.set(0.f, 0.f, 1.f);
			side_axis.crossproduct(direction, reference_axis);
			side_axis.normalize_safe();
		}

		Fvector up_axis;
		up_axis.crossproduct(side_axis, direction);
		up_axis.normalize_safe();

		Fvector center;
		center.add(p0, p1);
		center.mul(0.5f);
		append_box_solid(out, center, direction, side_axis, up_axis, length * 0.5f, half_width, half_width, color);
	}

	static void append_line(xr_vector<FVF::L>& out, const Fvector& p0, const Fvector& p1, u32 color)
	{
		FVF::L a;
		FVF::L b;
		a.set(p0, color);
		b.set(p1, color);
		out.push_back(a);
		out.push_back(b);
	}

	static void append_point_marker(STASWorldBatch& batch, const Fvector& point, u32 color)
	{
		const Fvector center = lifted_point(point, 0.05f);
		const float arm = 0.2f;
		const float column = 0.6f;
		const float width = 0.03f;
		append_box_solid(batch.depth_tris, center, Fvector().set(1.f, 0.f, 0.f), Fvector().set(0.f, 1.f, 0.f), Fvector().set(0.f, 0.f, 1.f), 0.07f, 0.07f, 0.07f, color);

		Fvector x0 = center;
		Fvector x1 = center;
		x0.x -= arm;
		x1.x += arm;
		append_line_prism(batch.depth_tris, x0, x1, color, width);

		Fvector z0 = center;
		Fvector z1 = center;
		z0.z -= arm;
		z1.z += arm;
		append_line_prism(batch.depth_tris, z0, z1, color, width);

		Fvector y0 = center;
		Fvector y1 = center;
		y0.y -= arm * 0.5f;
		y1.y += column;
		append_line_prism(batch.depth_tris, y0, y1, color, width);
	}

	static void build_marker_view_frustum(CFrustum& out)
	{
		Fmatrix full;
		full.mul(Device.mProject, Device.mView);
		out.CreateFromMatrix(full, FRUSTUM_P_ALL);
	}

	static bool sphere_in_view(const CFrustum& view, const Fvector& center, float radius)
	{
		Fvector c = center;
		return view.testSphere_dirty(c, radius) ? true : false;
	}

	static const u32 c_world_batch_chunk_vertices = 30000;	// a multiple of 3 and of 2, well under the smallest Direct3D 9 MaxPrimitiveCount (65535)

	// The sizes of the marker drawing, shared by the drawing and its culling spheres, so that a wider line
	// cannot outgrow the sphere that decides whether it is drawn.
	static const float c_zone_lift = 0.02f;					// zones are drawn this much above their centre
	static const float c_zone_edge_half_width = 0.015f;
	static const float c_connection_lift = 0.08f;			// connections run this much above their points
	static const float c_connection_half_width = 0.0125f;
	static const float c_trail_half_width = 0.02f;

	static void draw_vertex_list(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, const xr_vector<FVF::L>& vertices, u32 per_primitive)
	{
		const u32 total = ((u32)vertices.size() / per_primitive) * per_primitive;
		for (u32 first = 0; first < total; first += c_world_batch_chunk_vertices) {
			const u32 count = _min(c_world_batch_chunk_vertices, total - first);
			device->DrawPrimitiveUP(type, count / per_primitive, &vertices[first], sizeof(FVF::L));
		}
	}

	static void draw_world_batch(const STASWorldBatch& batch)
	{
		IDirect3DDevice9* device = HW.pDevice;
		if (batch.empty() || !device)
			return;

		STASRenderState state;
		if (!begin_world_render(state, TRUE))
			return;

		draw_vertex_list(device, D3DPT_TRIANGLELIST, batch.depth_tris, 3);
		draw_vertex_list(device, D3DPT_LINELIST, batch.depth_lines, 2);
		if (!batch.overlay_tris.empty()) {
			device->SetRenderState(D3DRS_ZENABLE, FALSE);
			draw_vertex_list(device, D3DPT_TRIANGLELIST, batch.overlay_tris, 3);
		}
		end_world_solid_render(state);
	}

	static void ensure_marker_storage_dir()
	{
		string_path dir_path;
		FS.update_path(dir_path, "$app_data_root$", "tas_markers");
		CreateDirectoryA(dir_path, 0);
	}

	static void build_marker_zone_file_path(LPCSTR level_key, string_path out_path)
	{
		string_path relative_path;
		strcpy(relative_path, "tas_markers\\");
		strcat(relative_path, level_key && level_key[0] ? level_key : "unknown");
		strcat(relative_path, ".zones.txt");
		FS.update_path(out_path, "$app_data_root$", relative_path);
	}

	static void build_marker_point_file_path(LPCSTR level_key, string_path out_path)
	{
		string_path relative_path;
		strcpy(relative_path, "tas_markers\\");
		strcat(relative_path, level_key && level_key[0] ? level_key : "unknown");
		strcat(relative_path, ".points.txt");
		FS.update_path(out_path, "$app_data_root$", relative_path);
	}


	static bool is_input_pressed(int dik)
	{
		if (!pInput)
			return false;

		switch (dik)
		{
		case MOUSE_1:
			return !!pInput->iGetAsyncBtnState(0);
		case MOUSE_2:
			return !!pInput->iGetAsyncBtnState(1);
		case MOUSE_3:
			return !!pInput->iGetAsyncBtnState(2);
		default:
			return !!pInput->iGetAsyncKeyState(dik);
		}
	}

	static CMainMenu* get_main_menu()
	{
		return g_pGamePersistent ? static_cast<CMainMenu*>(g_pGamePersistent->m_pMainMenu) : 0;
	}

	static int tas_action_dik(EGameActions action)
	{
		const int bound = g_pGameLevel ? g_pGameLevel->tas_action_dik((int)action) : 0;
		if (bound)
			return bound;


		switch (action)
		{
		case kINVENTORY: return DIK_I;
		case kUSE_MEDKIT: return DIK_RBRACKET;
		case kUSE_BANDAGE: return DIK_EQUALS;
		case kSPRINT_TOGGLE: return DIK_X;
		case kDROP: return DIK_G;
		case kQSAVE: return DIK_F6;
		case kQLOAD: return DIK_F7;
		case kJUMP: return DIK_SPACE;
		case kWPN_1: return DIK_1;
		case kWPN_2: return DIK_2;
		case kWPN_3: return DIK_3;
		case kWPN_4: return DIK_4;
		case kWPN_5: return DIK_5;
		case kWPN_6: return DIK_6;
		case kWPN_RELOAD: return DIK_R;
		case kWPN_NEXT: return DIK_Y;
		case kWPN_FUNC: return DIK_V;
		case kUSE: return DIK_F;
		case kPAUSE: return DIK_PAUSE;
		case kTAS_REPLAYER_STOP: return DIK_F4;
		default:
			return 0;
		}
	}

	static bool use_direct_action_dispatch(EGameActions action)
	{
		UNREFERENCED_PARAMETER(action);
		return false;
	}

	static bool dispatch_keyboard_press(int dik)
	{
		if (!dik)
			return false;

		CMainMenu* main_menu = get_main_menu();
		if (main_menu && main_menu->IsActive()) {
			main_menu->IR_OnKeyboardPress(dik);
			return true;
		}

		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		if (level) {
			level->IR_OnKeyboardPress(dik);
			return true;
		}

		return false;
	}

	static bool dispatch_keyboard_release(int dik)
	{
		if (!dik)
			return false;

		CMainMenu* main_menu = get_main_menu();
		if (main_menu && main_menu->IsActive()) {
			main_menu->IR_OnKeyboardRelease(dik);
			return true;
		}

		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		if (level) {
			level->IR_OnKeyboardRelease(dik);
			return true;
		}

		return false;
	}

	static bool dispatch_keyboard_hold(int dik)
	{
		if (!dik)
			return false;

		CMainMenu* main_menu = get_main_menu();
		if (main_menu && main_menu->IsActive()) {
			main_menu->IR_OnKeyboardHold(dik);
			return true;
		}

		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		if (level) {
			level->IR_OnKeyboardHold(dik);
			return true;
		}

		return false;
	}

	static bool dispatch_mouse_press(int button)
	{
		CMainMenu* main_menu = get_main_menu();
		if (main_menu && main_menu->IsActive()) {
			main_menu->IR_OnMousePress(button);
			return true;
		}

		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		if (level) {
			level->IR_OnMousePress(button);
			return true;
		}

		return false;
	}

	static bool dispatch_mouse_release(int button)
	{
		CMainMenu* main_menu = get_main_menu();
		if (main_menu && main_menu->IsActive()) {
			main_menu->IR_OnMouseRelease(button);
			return true;
		}

		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		if (level) {
			level->IR_OnMouseRelease(button);
			return true;
		}

		return false;
	}

	static void set_cursor_axis(bool is_x, float value)
	{
		// The editor's UI uses the engine's UI cursor, so a frozen run must not move it. Nothing in the frozen world
		// acts on it: UI windows read it for hover only, and the session leaves the clicks and the items that open a dialog out
		// of a frozen run (OnFrozenPulse), and a paused level drops them. A live run and a replay outside the editor set it.
		// With tas_editor_predict_loot the frozen world has its own game cursor, swapped into CUICursor for the frames
		// that run frozen ticks (g_tas_frozen_cursor, set only by the game module inside a session): the cell writes that
		// one, as a live run writes the live one (plan 2026-12-03-tas-loot-live-vs-true, A1).
		if (g_tas_world_frozen && !g_tas_frozen_cursor)
			return;

		// tas_replayer_ui_isolation (D2): the reset armed at the program's start is done before its first cursor write, so the
		// other axis reads UI 512,384 as in a fresh process. No-op with the switch 0 or nothing armed.
		if (g_pGameLevel)
			g_pGameLevel->tas_ui_isolation_due();

		CUICursor* cursor = (g_pGamePersistent && GamePersistent().m_pUI_core) ? GamePersistent().m_pUI_core->GetUICursor() : 0;
		if (!cursor)
			return;

		float x = 0.f;
		float y = 0.f;
		cursor->GetPos(x, y);
		if (is_x)
			x = value;
		else
			y = value;
		cursor->SetPos(x, y);
		// The program has set the cursor (a window click before it uses the leftover one: the prediction's notice, plan
		// 2026-12-03-tas-loot-live-vs-true D, switch 0). Cleared at StartProgram; the frozen world keeps it per checkpoint.
		g_tas_cursor_written = TRUE;
	}

	enum ETASOpcode
	{
		opHoldCrouch = 1,
		opHoldMoveLeft,
		opHoldMoveRight,
		opHoldForward,
		opHoldBack,
		opHoldWalk,
		opHoldLeft,
		opHoldRight,
		opHoldUp,
		opHoldDown,
		opHoldLeanLeft,
		opHoldLeanRight,
		opHoldFire,
		opHoldZoom,
		opHoldJump,
		opHoldAutosprint,

		opTriggerInventory = 100,
		opTriggerMedkit,
		opTriggerBandage,
		opTriggerSprint,
		opTriggerDrop,
		opTriggerQuicksave,
		opTriggerQuickload,
		opTriggerJump,
		opTriggerKnife,
		opTriggerPistol,
		opTriggerRifle,
		opTriggerNade,
		opTriggerBinoc,
		opTriggerBolt,
		opTriggerReload,
		opTriggerAmmoType,
		opTriggerLauncher,
		opTriggerUse,
		opTriggerPause,
		opTriggerEscape,
		opTriggerFiremode,
		opTriggerTimeAccel,
		opTriggerTimeDecel,
		opTriggerMouse1Click,
		opTriggerMouse2Click,

		opWaitPH = 200,
		opWaitMS,
		opYawSpeed,
		opPitchSpeed,
		opYawAbsolute,
		opPitchAbsolute,
		opCursorX,
		opCursorY,
		opWaitLoadingStage,
		opWaitAirborne,
		opWaitGround,
		opWaitZone,

		// The lift tokens (design 2026-11-21-tas-elevator, 3.3), the numbers of TASScriptGrammar.h.
		opWaitVelHAbove = 212,
		opWaitVelHBelow = 213,
		opWaitVelVAbove = 214,
		opWaitVelVBelow = 215,
		opWaitLiftWindow = 216,
		opLiftBase = 217,
		opWaitRiseRel = 218,
		opWaitFallRel = 219,
		opLiftKey = 220,
		opLiftFloor = 221,
		opLiftCap = 222,
		opWaitLiftAccel = 223,
		opWaitLiftExit = 224,
		opLiftPrimer = 225,
		opLiftBounce = 226,
		opLiftFinal = 227,
		opWaitJumpLead = 228,
		opWaitStartHeight = 229,
		opLiftCeiling = 230,
		opWaitLevelChange = 231,
		opLiftPrimerFast = 232,		// token id only, never a cell
		opWaitFastRelease = 233,	// liftprimerfast stage 1 (design 2026-12-04-tas-elevator-optimizations, 10): key | opposite << 4
		opLiftFastLead = 234,		// liftprimerfast lead=
		opWaitLiftTurn = 235,		// liftturn (design 2026-12-04-tas-elevator-optimizations, 6): token id and final cell; value: the yaw in degrees
		opLiftTurnKey = 236,		// liftturn key=: the key mask (right before cell 235)
		opLiftLazy = 237,			// liftaccel lazyheight= (design 2026-12-04-tas-elevator-optimizations, 8)

		opConsoleCommand = 300,
	};
	C_ASSERT((int)opWaitZone == (int)tasg::opWaitZone);
	C_ASSERT((int)opWaitVelHAbove == (int)tasg::opWaitVelHAbove);
	C_ASSERT((int)opWaitVelHBelow == (int)tasg::opWaitVelHBelow);
	C_ASSERT((int)opWaitVelVAbove == (int)tasg::opWaitVelVAbove);
	C_ASSERT((int)opWaitVelVBelow == (int)tasg::opWaitVelVBelow);
	C_ASSERT((int)opWaitLiftWindow == (int)tasg::opWaitLiftWindow);
	C_ASSERT((int)opLiftBase == (int)tasg::opLiftBase);
	C_ASSERT((int)opWaitRiseRel == (int)tasg::opWaitRiseRel);
	C_ASSERT((int)opWaitFallRel == (int)tasg::opWaitFallRel);
	C_ASSERT((int)opLiftKey == (int)tasg::opLiftKey);
	C_ASSERT((int)opLiftFloor == (int)tasg::opLiftFloor);
	C_ASSERT((int)opLiftCap == (int)tasg::opLiftCap);
	C_ASSERT((int)opWaitLiftAccel == (int)tasg::opWaitLiftAccel);
	C_ASSERT((int)opWaitLiftExit == (int)tasg::opWaitLiftExit);
	C_ASSERT((int)opLiftPrimer == (int)tasg::opLiftPrimer);
	C_ASSERT((int)opLiftBounce == (int)tasg::opLiftBounce);
	C_ASSERT((int)opLiftFinal == (int)tasg::opLiftFinal);
	C_ASSERT((int)opWaitJumpLead == (int)tasg::opWaitJumpLead);
	C_ASSERT((int)opWaitStartHeight == (int)tasg::opWaitStartHeight);
	C_ASSERT((int)opLiftCeiling == (int)tasg::opLiftCeiling);
	C_ASSERT((int)opWaitLevelChange == (int)tasg::opWaitLevelChange);
	C_ASSERT((int)opLiftPrimerFast == (int)tasg::opLiftPrimerFast);
	C_ASSERT((int)opWaitFastRelease == (int)tasg::opWaitFastRelease);
	C_ASSERT((int)opLiftFastLead == (int)tasg::opLiftFastLead);
	C_ASSERT((int)opWaitLiftTurn == (int)tasg::opWaitLiftTurn);
	C_ASSERT((int)opLiftTurnKey == (int)tasg::opLiftTurnKey);
	C_ASSERT((int)opLiftLazy == (int)tasg::opLiftLazy);
	C_ASSERT((int)opConsoleCommand == (int)tasg::opConsoleCommand);
	C_ASSERT((int)tasg::eReloadHard == (int)tasreload::eKindHard && (int)tasg::eReloadSoft == (int)tasreload::eKindSoft);

	enum ETASWaitKind
	{
		eWaitNone = 0,
		eWaitPH,
		eWaitMS,
		eWaitLoadingStage,
		eWaitAirborne,
		eWaitGround,
		eWaitZone,
		// 7 is the editor's "stopped at the break cell" (STASEdTick::wait_kind), never a wait of the run.
		eWaitVelHAbove = 8,
		eWaitVelHBelow = 9,
		eWaitVelVAbove = 10,
		eWaitVelVBelow = 11,
		eWaitLiftWindow = 12,
		eWaitRise = 13,
		eWaitFall = 14,
		eWaitLiftAccel = 15,
		eWaitLiftExit = 16,
		eWaitJumpLead = 17,
		eWaitStartHeight = 18,
		eWaitLevelChange = 19,	// levelchange(n): waits until the change-level box has been answered
		eWaitFastRelease = 20,	// liftprimerfast stage 1: the release timed to the end of the landing lockout
		eWaitLiftTurn = 21,		// liftturn: the model yaw turned to the target during the lift
	};

	enum ETASPulseKind
	{
		ePulseAction = 0,
		ePulseMouse,
	};

	enum ETASScriptType
	{
		eScriptInvalid = 0,
		eScriptLevel,
		eScriptDefault,
		eScriptExtended,
	};

	struct STASCell
	{
		int opcode;
		float value;
	};

	struct STASZone
	{
		Fvector center;
		Fvector extents;
		float yaw_deg;
		float pitch_deg;
		Fvector axis_length;
		Fvector axis_height;
		Fvector axis_width;
	};

	// The script grammar (TASScriptGrammar.h) works on its own standard-library types; the
	// replayer keeps its engine types and converts once per compile.
	static Fvector to_engine(const tasg::SVec3& value)
	{
		Fvector result;
		result.set(value.x, value.y, value.z);
		return result;
	}

	static tasg::SVec3 to_grammar(const Fvector& value)
	{
		tasg::SVec3 result;
		result.x = value.x;
		result.y = value.y;
		result.z = value.z;
		return result;
	}

	static STASZone to_engine(const tasg::SZone& zone)
	{
		STASZone result;
		result.center = to_engine(zone.center);
		result.extents = to_engine(zone.extents);
		result.yaw_deg = zone.yaw_deg;
		result.pitch_deg = zone.pitch_deg;
		result.axis_length = to_engine(zone.axis_length);
		result.axis_height = to_engine(zone.axis_height);
		result.axis_width = to_engine(zone.axis_width);
		return result;
	}

	static tasg::SZone to_grammar(const STASZone& zone)
	{
		tasg::SZone result;
		result.center = to_grammar(zone.center);
		result.extents = to_grammar(zone.extents);
		result.yaw_deg = zone.yaw_deg;
		result.pitch_deg = zone.pitch_deg;
		result.axis_length = to_grammar(zone.axis_length);
		result.axis_height = to_grammar(zone.axis_height);
		result.axis_width = to_grammar(zone.axis_width);
		return result;
	}

	// Takes absolute extents and builds the axes from yaw and pitch.
	static void finalize_zone(STASZone& zone)
	{
		tasg::SZone grammar_zone = to_grammar(zone);
		tasg::FinalizeZone(grammar_zone);
		zone = to_engine(grammar_zone);
	}

	static void get_zone_render_extents(const STASZone& zone, Fvector& out_extents)
	{
		out_extents.x = _max(zone.extents.x, zone_render_min_half_extent());
		out_extents.y = _max(zone.extents.y, zone_render_min_half_extent());
		out_extents.z = _max(zone.extents.z, zone_render_min_half_extent());
	}

	static void compute_zone_corners(const STASZone& zone, float y_offset, bool use_render_extents, Fvector out_corners[8])
	{
		Fvector center = zone.center;
		center.y += y_offset;
		Fvector extents = zone.extents;
		if (use_render_extents)
			get_zone_render_extents(zone, extents);

		Fvector dl;
		Fvector dh;
		Fvector dw;
		dl.mul(zone.axis_length, extents.x);
		dh.mul(zone.axis_height, extents.y);
		dw.mul(zone.axis_width, extents.z);

		out_corners[0].set(center).sub(dl).sub(dh).sub(dw);
		out_corners[1].set(center).add(dl).sub(dh).sub(dw);
		out_corners[2].set(center).add(dl).add(dh).sub(dw);
		out_corners[3].set(center).sub(dl).add(dh).sub(dw);
		out_corners[4].set(center).sub(dl).sub(dh).add(dw);
		out_corners[5].set(center).add(dl).sub(dh).add(dw);
		out_corners[6].set(center).add(dl).add(dh).add(dw);
		out_corners[7].set(center).sub(dl).add(dh).add(dw);
	}


	static void append_zone(STASWorldBatch& batch, const STASZone& zone, u32 color, float half_width, float y_offset)
	{
		Fvector render_extents;
		get_zone_render_extents(zone, render_extents);
		const u32 face_color = (u32(zone_face_alpha()) << 24) | (color & 0x00FFFFFF);

		Fvector center = zone.center;
		center.y += y_offset;
		append_box_solid(batch.depth_tris, center, zone.axis_length, zone.axis_height, zone.axis_width, render_extents.x, render_extents.y, render_extents.z, face_color);

		Fvector corners[8];
		compute_zone_corners(zone, y_offset, true, corners);

		static const int edges[12][2] = {
			{0, 1}, {1, 2}, {2, 3}, {3, 0},
			{4, 5}, {5, 6}, {6, 7}, {7, 4},
			{0, 4}, {1, 5}, {2, 6}, {3, 7}
		};

		for (u32 i = 0; i < 12; ++i)
			append_line_prism(batch.overlay_tris, corners[edges[i][0]], corners[edges[i][1]], color, half_width);
	}

	// The points of a level stay in the order they were added (AddMarkerPoint appends, RemoveMarker erases
	// without reordering, ChangeMarkerPoint keeps the slot); the connection lines and tas_marker_list follow
	// that order. They are saved to the level's .points.txt file in that same order, so the chain survives a restart.
	struct STASMarkerPoint
	{
		u32 id;
		Fvector position;
	};

	struct STASMarkerZone
	{
		u32 id;
		STASZone zone;
	};

	struct STASMarkerLevelState
	{
		xr_string level_key;
		xr_vector<STASMarkerPoint> points;
		xr_vector<STASMarkerZone> zones;
		bool zones_loaded;
		bool points_loaded;

		STASMarkerLevelState() :
			zones_loaded(false),
			points_loaded(false)
		{}
	};

	struct STASProgram
	{
		xr_vector<STASCell> cells;
		xr_vector<xr_string> console_commands;
		xr_vector<STASZone> zones;

		void clear()
		{
			cells.clear();
			console_commands.clear();
			zones.clear();
		}

		bool empty() const
		{
			return cells.empty();
		}
	};

	struct STASScriptSource
	{
		xr_string file_name;
		xr_string lower_file_name;
		xr_string base_name;
		xr_string lower_base_name;
		xr_string level_key;
		xr_string configured_level_name;	// level_name as written in the file (quotes stripped)
		ETASScriptType type;
		xr_string source;
		bool has_start_zone;
		STASZone start_zone;
		xr_string path;			// absolute path of the file in use
		int root;				// 0 config folder, 1 application data
		bool autostart;
		int reload;				// tasreload::EKind: eKindHard for script_type level_hardreload, eKindSoft for level_reload, else eKindNone
		bool overrides;			// an application-data file that replaces a config file of the same key
		std::vector<std::pair<std::string, std::string> > editor_values;	// the file's [editor] keys (start check, W2)
	};

	// A file of the script library that has a [script_stats] section but is not a script.
	struct STASRejectedScript
	{
		xr_string path;			// absolute
		int root;
		xr_string reason;
	};

	// A .ltx file found by the disk listing of a library root.
	struct STASListedScript
	{
		xr_string relative;		// lower case, backslashes
		xr_string path;			// absolute, in the spelling on disk
	};

	// An issued reload of a level_hardreload / level_reload start (plan 2026-11-27-tas-level-reload-types, 1.5 to 1.7).
	struct SIssuedReload
	{
		int kind;             // tasreload::EKind; eKindNone: nothing issued
		bool in_place;        // a hard reload as a dead quicksave and quickload (plan 2026-11-30-level-reload-timing, R1): completes as a soft one
		u32 hard_done;        // g_tas_hard_reload_done when the hard reload was issued
		u32 serial;           // the tracker serial of the soft reload's quicksave (or of the in-place hard reload's)
		xr_string name;       // the save name the tracker saw for that quicksave
		xr_string level_key;  // the level of the decision that issued it
		xr_string script;     // the first matched reload script (its file name)
	};

	// Plan 2026-12-03-tas-loot-live-vs-true, W3: what the last issued hard reload of a true run left for the start check of the
	// reloaded world's decision. remedy is a tasstart::ERemedy; copy_path the tas_startworld_<script>.sav the in-place
	// reload wrote (empty for none), kept on a difference and deleted otherwise.
	struct SStartCheckReload
	{
		int remedy = 0;
		xr_string script;     // the reload script's file name
		xr_string level_key;
		xr_string copy_path;  // absolute
	};

	// Plan 2026-12-03-tas-loot-live-vs-true, R: the run check of the program the last autostart decision started. prepared
	// at the decision (the keys of the one matched level script), armed once the program runs, begun on its first record.
	// The verdict is taken at the program's finish, or, with a default script appended, when the level script's own cells
	// [0, level_cells) are done (the default script's cells are not compared).
	struct SRunCheck
	{
		bool prepared = false;
		bool armed = false;
		bool begun = false;
		u32 level_cells = 0;               // the matched level script's program cell count, before a default script was appended
		std::string name;                  // the script's name in the lines (StartCheckName)
		tased::SRunStored stored;
	};

	// A level_reload start armed at its decision, whose quicksave and quickload wait for the live save point
	// (TASReplayerLiveSavePoint, plan 2026-11-30-level-reload-timing, R2).
	struct SArmedReload
	{
		bool armed;           // the soft reload waits for the live save point
		bool failed;          // one shot: its quicksave was not written; the next decision on level_key leaves the reload scripts out
		bool with_plain;      // plain level scripts matched with it (L9)
		xr_string level_key;  // the level of the decision that armed it
		xr_string script;     // the first matched level_reload script (its file name)
	};

	// A reload-type level script as its header gives it (ruling L4: read before the first library load of a process).
	struct SReloadHeader
	{
		xr_string level_key;
		bool has_start_zone;
		STASZone start_zone;
		int reload;           // tasreload::EKind
	};

	struct STASPulseRelease
	{
		ETASPulseKind kind;
		int code;
		u64 release_tick;
		bool use_physics_clock;
		u32 frame;
	};

	IC void tas_log(LPCSTR format)
	{
		Msg("%s %s", TAS_LOG_PREFIX, format);
	}

	IC xr_string trim_copy(const xr_string& value)
	{
		xr_string result = value;
		while (!result.empty()) {
			const char c = result[0];
			if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
				break;
			result.erase(result.begin());
		}
		while (!result.empty()) {
			const char c = result[result.size() - 1];
			if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
				break;
			result.erase(result.end() - 1);
		}
		return result;
	}

	IC void trim_in_place(xr_string& value)
	{
		value = trim_copy(value);
	}

	IC xr_string lower_copy(const xr_string& value)
	{
		xr_string result = value;
		for (xr_string::size_type i = 0; i < result.size(); ++i)
			result[i] = (char)tolower((unsigned char)result[i]);
		return result;
	}

	IC bool ends_with_no_case(const xr_string& value, LPCSTR suffix)
	{
		xr_string lower_value = lower_copy(value);
		xr_string lower_suffix = lower_copy(xr_string(suffix));
		if (lower_suffix.size() > lower_value.size())
			return false;
		return !xr_strcmp(lower_value.c_str() + (lower_value.size() - lower_suffix.size()), lower_suffix.c_str());
	}

	IC xr_string strip_quotes(const xr_string& value)
	{
		xr_string result = trim_copy(value);
		if (result.size() >= 2 && result[0] == '"' && result[result.size() - 1] == '"') {
			result.erase(result.begin());
			result.erase(result.end() - 1);
		}
		return trim_copy(result);
	}

	IC xr_string strip_extension(const xr_string& file_name)
	{
		xr_string result = file_name;
		const xr_string::size_type dot_pos = result.find_last_of('.');
		if (dot_pos != xr_string::npos)
			result.erase(dot_pos);
		return result;
	}

	IC std::string to_std(const xr_string& value)
	{
		return std::string(value.c_str(), value.size());
	}

	IC bool parse_u32_token(const xr_string& text, u32& out_value)
	{
		xr_string value = trim_copy(text);
		if (value.empty())
			return false;
		char* end_ptr = 0;
		const unsigned long parsed = strtoul(value.c_str(), &end_ptr, 10);
		if (!end_ptr || *trim_copy(xr_string(end_ptr)).c_str() != 0)
			return false;
		out_value = (u32)parsed;
		return true;
	}

	// The number, vector and zone parsers of the marker commands are the ones of the script
	// grammar (TASScriptGrammar.h).
	IC bool parse_vector3(const xr_string& text, Fvector& out_value)
	{
		tasg::SVec3 value;
		if (!tasg::ParseVector3(to_std(text), value))
			return false;
		out_value = to_engine(value);
		return true;
	}

	IC bool parse_zone_shape(const xr_string& text, Fvector& out_extents, float& out_yaw_deg, float& out_pitch_deg)
	{
		tasg::SVec3 extents;
		if (!tasg::ParseZoneShape(to_std(text), extents, out_yaw_deg, out_pitch_deg))
			return false;
		out_extents = to_engine(extents);
		return true;
	}

	IC void split_pipe_tokens(const xr_string& text, xr_vector<xr_string>& out_parts)
	{
		std::vector<std::string> parts;
		tasg::SplitPipeTokens(to_std(text), parts);
		out_parts.clear();
		for (u32 i = 0; i < parts.size(); ++i)
			out_parts.push_back(parts[i].c_str());
	}

	IC bool parse_zone_text(const xr_string& text, STASZone& out_zone)
	{
		tasg::SZone zone;
		if (!tasg::ParseZoneText(to_std(text), zone))
			return false;
		out_zone = to_engine(zone);
		return true;
	}

	IC xr_string format_zone_text(const STASZone& zone)
	{
		string256 buffer;
		_snprintf(buffer, sizeof(buffer) - 1, "%.3f, %.3f, %.3f | %.3f, %.3f, %.3f, %.3f, %.3f",
			zone.center.x, zone.center.y, zone.center.z,
			zone.extents.x, zone.extents.y, zone.extents.z,
			zone.yaw_deg, zone.pitch_deg);
		buffer[sizeof(buffer) - 1] = 0;
		return xr_string(buffer);
	}

	// The zones file's text: the layout of format_zone_text, each number as the shortest text that reads back
	// to the same float, so a restart does not move a zone.
	IC xr_string format_zone_file_text(const STASZone& zone)
	{
		std::string text;
		text += tasg::FormatFloatShortest(zone.center.x); text += ", ";
		text += tasg::FormatFloatShortest(zone.center.y); text += ", ";
		text += tasg::FormatFloatShortest(zone.center.z); text += " | ";
		text += tasg::FormatFloatShortest(zone.extents.x); text += ", ";
		text += tasg::FormatFloatShortest(zone.extents.y); text += ", ";
		text += tasg::FormatFloatShortest(zone.extents.z); text += ", ";
		text += tasg::FormatFloatShortest(zone.yaw_deg); text += ", ";
		text += tasg::FormatFloatShortest(zone.pitch_deg);
		return xr_string(text.c_str());
	}

	IC bool is_level_ready()
	{
		return g_pGameLevel && g_pGameLevel->bReady;
	}

	static CEntityAlive* get_actor()
	{
		if (!is_level_ready())
			return 0;

		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		if (level) {
			CObject* entity = level->CurrentControlEntity();
			if (entity) {
				CGameObject* game_object = static_cast<CGameObject*>(entity);
				CEntityAlive* actor = game_object ? game_object->cast_entity_alive() : 0;
				if (actor)
					return actor;
			}
		}

		CObject* entity = g_pGameLevel->CurrentEntity();
		if (entity) {
			CGameObject* game_object = static_cast<CGameObject*>(entity);
			CEntityAlive* actor = game_object ? game_object->cast_entity_alive() : 0;
			if (actor)
				return actor;
		}
		if (!entity)
			entity = g_pGameLevel->CurrentViewEntity();
		if (entity) {
			CGameObject* game_object = static_cast<CGameObject*>(entity);
			CEntityAlive* actor = game_object ? game_object->cast_entity_alive() : 0;
			if (actor)
				return actor;
		}
		return 0;
	}

	static bool get_actor_physics_position(CEntityAlive* actor, Fvector& out_position)
	{
		if (!actor)
			return false;


		out_position = actor->Position();
		return true;
	}

	static IInputReceiver* get_input_receiver()
	{
		if (!is_level_ready())
			return 0;

		CObject* entity = g_pGameLevel->CurrentEntity();
		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		if (entity) {
			CGameObject* game_object = static_cast<CGameObject*>(entity);
			if (game_object && game_object->cast_input_receiver())
				return game_object->cast_input_receiver();
		}
		if (level) {
			entity = level->CurrentControlEntity();
			if (entity) {
				CGameObject* game_object = static_cast<CGameObject*>(entity);
				if (game_object && game_object->cast_input_receiver())
					return game_object->cast_input_receiver();
			}
		}
		entity = g_pGameLevel->CurrentViewEntity();
		if (!entity)
			return 0;
		CGameObject* game_object = static_cast<CGameObject*>(entity);
		if (!game_object || !game_object->cast_input_receiver())
			return 0;
		return game_object->cast_input_receiver();
	}


	static bool process_action_press(EGameActions action)
	{
		const int dik = use_direct_action_dispatch(action) ? 0 : tas_action_dik(action);
		if (dik)
			return dispatch_keyboard_press(dik);

		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		switch (action)
		{
		case kSCREENSHOT:
			Render->Screenshot();
			return true;
		case kCONSOLE:
			Console->Show();
			return true;
		case kQUIT:
			Console->Execute("main_menu");
			return true;
		case kPAUSE:
			{
				if (is_single_game(level)) {
					Device.Pause(!Device.Paused(), TRUE, TRUE, "tas_replayer_pause");
				}
				else if (is_server_level(level)) {
					NET_Packet net_packet;
					net_packet.w_begin(M_PAUSE_GAME);
					net_packet.w_u8(u8(!Device.Paused()));
					level->Send(net_packet, net_flags(TRUE));
				}
			}
			return true;
		case kQSAVE:
			if (!is_single_game(level))
				return true;
			Console->Execute("save");
			return true;
		case kQLOAD:
			if (!is_single_game(level))
				return true;
			{
				string_path saved_game;
				string_path command;
				strconcat(saved_game, Core.UserName, "_", "quicksave");
				if (!saved_game_exists(saved_game))
					return true;
				strconcat(command, "load ", saved_game);
				Console->Execute(command);
			}
			return true;
		case kTIMEDECCEL:
			if (is_server_level(level) && level->Server && level->Server->game) {
				const float time_factor = default_time_factor();
				if (is_single_game(level))
					level->Server->game->SetGameTimeFactor(time_factor);
				else {
					level->Server->game->SetEnvironmentGameTimeFactor(time_factor);
					level->Server->game->SetGameTimeFactor(time_factor);
				}
			}
			return true;
		case kTIMEACCEL:
			if (is_server_level(level) && level->Server && level->Server->game) {
				const float new_time_factor = 1000.f;
				if (is_single_game(level))
					level->Server->game->SetGameTimeFactor(new_time_factor);
				else
					level->Server->game->SetEnvironmentGameTimeFactor(new_time_factor);
			}
			return true;
		default:
			break;
		}

		if (!level)
			return false;
		if (Device.Paused())
			return false;
		if (level->game && Game().OnKeyboardPress(action))
			return true;

		IInputReceiver* receiver = get_input_receiver();
		if (receiver)
			receiver->IR_OnKeyboardPress(action);
		return true;
	}

	static bool process_action_release(EGameActions action)
	{
		const int dik = use_direct_action_dispatch(action) ? 0 : tas_action_dik(action);
		if (dik)
			return dispatch_keyboard_release(dik);

		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		if (!level)
			return false;
		if (Device.Paused())
			return false;
		if (level->game && Game().OnKeyboardRelease(action))
			return true;

		IInputReceiver* receiver = get_input_receiver();
		if (receiver)
			receiver->IR_OnKeyboardRelease(action);
		return true;
	}

	static bool process_action_hold(EGameActions action)
	{
		const int dik = use_direct_action_dispatch(action) ? 0 : tas_action_dik(action);
		if (dik)
			return dispatch_keyboard_hold(dik);

		CLevel* level = static_cast<CLevel*>(g_pGameLevel);
		if (!level)
			return false;
		if (Device.Paused())
			return false;

		IInputReceiver* receiver = get_input_receiver();
		if (receiver)
			receiver->IR_OnKeyboardHold(action);
		return true;
	}

	static float float_to_radians(float degrees)
	{
		return degrees * PI / 180.0f;
	}

	// A program compiled by TASEdCompileText, with the top-level token of every cell.
	struct STASEdProgram
	{
		TASProgramId id;
		STASProgram program;
		xr_vector<int> cell_token;
	};

	// The console values a program start records and every stop of that program puts back (spec A7): the strafebot's
	// values, tas_ignore_item_collision and tas_ghost_bullets. The editor's prediction runs a tas_ignore_item_collision cell (it does not
	// end there), so a run that stops after "1" and before the script's "0" must not leave the switch at 1: a later
	// drop (a gunjump drop before the script's own "1") would be stamped. TAS, tas_ghost_bullets (design
	// 2026-12-10-tas-ghost-bullets, D6): the same for bullet immunity, which a stopped run must not leave on.
	static const char* const kStrafebotValueNames[7] = { "tas_strafebot", "tas_strafebot_side", "tas_strafebot_kick_margin", "tas_strafebot_band_margin", "tas_strafebot_nofrontback", "tas_ignore_item_collision", "tas_ghost_bullets" };
	static const u32 kStrafebotValueCount = (u32)(sizeof(kStrafebotValueNames) / sizeof(kStrafebotValueNames[0]));

	static bool console_status(LPCSTR name, xr_string& out_value)
	{
		if (!Console)
			return false;
		CConsole::vecCMD_IT it = Console->Commands.find(name);
		if (it == Console->Commands.end())
			return false;
		IConsole_Command::TStatus status;
		it->second->Status(status);
		out_value = status;
		return true;
	}

	// During an editor session a console cell runs only when its command exists, and not when
	// it only changes what is displayed (spec R8): hud_*, srm_*, tas_cgaz*, tas_trace*, tas_highlight*,
	// tas_strafebot_smoothcam* (with tas_strafebot_smoothcam_fadetime), +trail, -trail.
	// The name is the cell's first word as the console cuts it (tasg::ConsoleCommandName, which the
	// editor's horizon reads too), so a tab after the name is a separator here as it is in the game.
	static bool session_console_allowed(LPCSTR command)
	{
		if (!Console || !command)
			return false;
		const std::string name = tasg::ConsoleCommandName(command);
		if (name.empty())
			return false;
		CConsole::vecCMD_IT it = Console->Commands.find(name.c_str());
		if (it == Console->Commands.end())
			return false;
		xr_string lower = lower_copy(xr_string(name.c_str()));
		LPCSTR const display_prefixes[] = { "hud_", "srm_", "tas_cgaz", "tas_trace", "tas_highlight", "tas_strafebot_smoothcam" };
		for (u32 i = 0; i < sizeof(display_prefixes) / sizeof(display_prefixes[0]); ++i) {
			if (!strncmp(lower.c_str(), display_prefixes[i], xr_strlen(display_prefixes[i])))
				return false;
		}
		return xr_strcmp(lower.c_str(), "+trail") && xr_strcmp(lower.c_str(), "-trail");
	}

	// Field by field transfer of the execution state (TASEdExecStateSave/Load): every value as its bytes, no
	// padding. The writer only counts when it has no buffer or the buffer is too small.
	class CStateWriter
	{
	public:
		CStateWriter(u8* buffer, u32 capacity) : m_buffer(buffer), m_capacity(capacity), m_size(0) {}
		template <class T> void value(T& v)
		{
			if (m_buffer && m_size + sizeof(T) <= m_capacity)
				CopyMemory(m_buffer + m_size, &v, sizeof(T));
			m_size += sizeof(T);
		}
		void flag(bool& v) { u8 byte = v ? 1 : 0; value(byte); }
		void vector3(Fvector& v) { value(v.x); value(v.y); value(v.z); }
		// A string: its length, then its bytes.
		void text(xr_string& v)
		{
			u32 length = (u32)v.size();
			value(length);
			for (u32 i = 0; i < length; ++i) {
				char c = v[i];
				value(c);
			}
		}
		// A stamp of one of the clocks (TASED_STAMP_*): written as its bytes; the reader lists where it lies.
		template <class T> void stamp(T& v, int /*clock*/, LPCSTR /*name*/, bool /*has_none*/, u64 /*none*/) { value(v); }
		bool reading() const { return false; }
		void fail() {}
		u32 size() const { return m_size; }
	private:
		u8* m_buffer;
		u32 m_capacity;
		u32 m_size;
	};

	class CStateReader
	{
	public:
		CStateReader(const u8* buffer, u32 size, STASEdStateStamp* stamps = 0, u32 capacity = 0) :
			m_buffer(buffer), m_size(size), m_offset(0), m_ok(buffer != 0), m_stamps(stamps), m_capacity(capacity), m_stamp_count(0) {}
		template <class T> void value(T& v)
		{
			if (!m_ok || m_offset + sizeof(T) > m_size) {
				m_ok = false;
				return;
			}
			CopyMemory(&v, m_buffer + m_offset, sizeof(T));
			m_offset += sizeof(T);
		}
		void flag(bool& v) { u8 byte = 0; value(byte); v = byte != 0; }
		void vector3(Fvector& v) { value(v.x); value(v.y); value(v.z); }
		void text(xr_string& v)
		{
			u32 length = 0;
			value(length);
			if (!m_ok || length > m_size - m_offset) {
				m_ok = false;
				return;
			}
			v.assign((const char*)m_buffer + m_offset, length);
			m_offset += length;
		}
		template <class T> void stamp(T& v, int clock, LPCSTR name, bool has_none, u64 none)
		{
			if (m_ok && m_offset + sizeof(T) <= m_size) {
				if (m_stamps && m_stamp_count < m_capacity) {
					STASEdStateStamp& s = m_stamps[m_stamp_count];
					s.offset = m_offset;
					s.size = sizeof(T);
					s.clock = clock;
					s.has_none = has_none ? TRUE : FALSE;
					s.none = none;
					strcpy_s(s.name, sizeof(s.name), name);
				}
				++m_stamp_count;
			}
			value(v);
		}
		bool reading() const { return true; }
		void fail() { m_ok = false; }
		bool done() const { return m_ok && m_offset == m_size; }
		bool ok() const { return m_ok; }
		u32 stamp_count() const { return m_stamp_count; }
	private:
		const u8* m_buffer;
		u32 m_size;
		u32 m_offset;
		bool m_ok;
		STASEdStateStamp* m_stamps;
		u32 m_capacity;
		u32 m_stamp_count;
	};

	class CTASReplayer
	{
	public:
		CTASReplayer() :
			m_scripts_loaded(false),
			m_log_compile_diagnostics(false),
			m_pending_load(false),
			m_pending_load_has_position(false),
			m_pending_load_reported_no_match(false),
			m_pending_load_position_stable_frames(0),
			m_trail_enabled(false),
			m_trail_has_last_sample(false),
			m_stop_hotkey_down(false),
			m_markers_drawn(false),
			m_markers_frame(0),
			m_runtime_actor(0),
			m_runtime_actor_position_valid(false),
			m_runtime_physics_step(0),
			m_runtime_has_physics_step(false),
			m_runtime_time_global(0),
			m_runtime_time_global_sec(0.f),
			m_runtime_using_physics_time(false),
			m_last_trail_sample_step(0),
			m_lockstep_before_script(0),
			m_lockstep_set_by_script(false),
			m_lc_gate_resolved(false),
			m_lift_lockstep_warned(false),
			m_stop_request_token(0),
			m_lift_watch_end(0),
			m_last_enabled(FALSE),
			m_ed_next_id(1),
			m_session_active(false),
			m_session_lockstep_before(0),
			m_session_lockstep_set(false),
			m_ed_armed(0),
			m_break_cell(u32(-1)),
			m_observer(0),
			m_tick_report_active(false),
			m_tick_report_finished(false),
			m_tick_report_size(0),
			m_stop_finished(false)
		{
			taslc::Reset(m_lc);
			m_lc_pending.id = 0;
			m_lc_pending.answer = -1;
			m_lc_pending.valid = false;
			ClearIssuedReload();
			ClearArmedReload();
			m_reload_headers_serial = 0;
			m_load_serial = 1;
		}

		void OnFrame()
		{
			if (!m_session_active)
				ProcessStopHotkey();
			if (pApp && pApp->IsLoading())
				m_run.loading_active = true;
			if (m_run.loading_active && pApp && pApp->IsLoading())
				m_run.current_load_max_stage = _max(m_run.current_load_max_stage, pApp->GetLoadStage());
			else if (m_run.loading_active && (!pApp || !pApp->IsLoading())) {
				m_run.last_completed_load_stage = m_run.current_load_max_stage;
				m_run.loading_active = false;
			}

			RefreshRuntimeState(false);
			// R: the program still ran when the run took a record beyond the stored finish: the verdict now (DIFFERS). With a
			// default script appended the verdict is taken when the level script's own cells are done (RunCheckAtLevelEnd),
			// so this applies while the level script's own cells still run.
			if (m_runcheck.armed && m_runcheck.begun && TASRunHashOver())
				FinishRunCheck(false, false);

			if (!g_tas_replayer) {
				if (m_last_enabled) {
					Stop(true);
					SetOwnsLevel(false);
				}
				m_pending_load = false;
				m_last_enabled = FALSE;
				m_run.lockstep_active = false;
				return;
			}
			m_last_enabled = TRUE;
			// A quickhardload owns the level until it ends: no armed start, no autostart, no cells meanwhile.
			if (g_tas_hard_reload_busy)
				return;
			// A hard reload that ended without any load is consumed here (plan 2026-11-27-tas-level-reload-types, 1.7).
			PollArrivalReload();
			StartArmedProgram();
			TryAutoStartAfterLoad();
			m_run.lockstep_active = !!TASLockstepActive();
			if (m_run.lockstep_active) {
				OnTick(TASLockstepAdvancedThisFrame());
				return;
			}
			if (m_run.running && !m_run.legacy_warned) {
				Msg("%s lockstep off: replay timing is not deterministic", TAS_LOG_PREFIX);
				m_run.legacy_warned = true;
			}
			ProcessPulseReleases(false);

			if (m_run.running && !Device.Paused())
				BeginArmedTrace();
			if (m_run.running)
				AdvanceProgram(false);

			ApplyHeldState();
			ProcessTrailTracking(false);
			if (!m_runtime_has_physics_step)
				ProcessAutoSprint();
			UpdateUncrouchReissue();
		}

		// The flag of the liftexit() hook (TASReplayPhysics.h): set while a liftexit() waits, else clear.
		// The only writer of g_tas_uncrouch_reissue and of g_tas_uncrouch_reissue_log, which is on only while the
		// first is and the run was not started by an editor session (ruling 11.11).
		void UpdateUncrouchReissue()
		{
			g_tas_uncrouch_reissue = (m_run.running && m_run.wait_kind == eWaitLiftExit) ? TRUE : FALSE;
			g_tas_uncrouch_reissue_log = (g_tas_uncrouch_reissue && !(m_session_active && m_run.started_by_editor)) ? TRUE : FALSE;
		}

		void OnTick(bool advancing)
		{
			m_run.tick_advancing = advancing;
			RefreshRuntimeStateLockstep();
			if (advancing) {
				const u32 cell_begin = m_run.ip;
				m_tick_report_active = true;
				m_tick_report_finished = false;
				if (m_run.running)
					BeginArmedTrace();
				ProcessPulseReleasesLockstep(true);
				// The lift watch sees the state after the last step before any wait does; a death it finds stops
				// the script in this tick, whatever the wait is (ExecuteReadyCells stops it first).
				if (m_run.running)
					UpdateLiftWatch(m_runtime_actor);
				if (m_run.running && (m_stop_request_token || ResolveWaitLockstep(true)))
					ExecuteReadyCells();
				ApplyHeldState();
				ProcessTrailTracking(true);
				ProcessAutoSprint();
				m_tick_report_active = false;
				ReportTick(cell_begin);
			}
			else {
				// Only real UI frames (paused or main menu) run cells. A non-advancing, unpaused
				// frame is the transitional frame right after lockstep was turned on.
				const bool ui_frame = Device.Paused() || main_menu_active();
				if (!ui_frame) {
					m_run.step_pos_count = 0;
					UpdateUncrouchReissue();
					return;
				}
				++m_run.ui_frame;
				ProcessPulseReleasesLockstep(false);
				if (m_run.running && ResolveWaitLockstep(false))
					ExecuteReadyCells();
			}
			m_run.step_pos_count = 0;
			UpdateUncrouchReissue();
		}

		// The armed trace starts on the first advancing tick of the script, so record 1 of two
		// runs is the same tick relative to the script start.
		void BeginArmedTrace()
		{
			if (m_session_active)
				return;
			if (TASTraceArmed() && !TASTraceActive())
				TASTraceBeginArmed();
			// R: the run check hashes from the same record on as an armed trace (record 0 = the editor's sample 0).
			if (m_runcheck.armed && !m_runcheck.begun) {
				TASRunHashBegin(tased::kRunBlockSize, m_runcheck.stored.hash.records);
				m_runcheck.begun = true;
			}
		}

		static bool main_menu_active()
		{
			CMainMenu* main_menu = get_main_menu();
			return main_menu && main_menu->IsActive();
		}

		// Lockstep UI domain: no tick this frame, or a pulse earlier in this tick paused the
		// game / opened the main menu (the tick will not advance until it closes).
		bool ui_wait_domain() const
		{
			return !m_run.tick_advancing || Device.Paused() || main_menu_active();
		}

		void PushStepPosition(const Fvector& position)
		{
			const u32 capacity = sizeof(m_run.step_pos) / sizeof(m_run.step_pos[0]);
			const u32 slot = (m_run.step_pos_head + m_run.step_pos_count) % capacity;
			m_run.step_pos[slot] = position;
			if (m_run.step_pos_count < capacity)
				++m_run.step_pos_count;
			else
				m_run.step_pos_head = (m_run.step_pos_head + 1) % capacity;
		}

		void OnPhysicsStep()
		{
			if (m_run.lockstep_active) {
				Fvector p;
				if (get_actor_physics_position(get_actor(), p))
					PushStepPosition(p);
				return;
			}
			// A quickhardload owns the level until it ends: the program does not advance on physics steps meanwhile.
			if (g_tas_hard_reload_busy)
				return;
			RefreshRuntimeState(true);
			if (!g_tas_replayer || !m_runtime_has_physics_step)
				return;

			ProcessPulseReleases(true);
			ProcessAutoSprint();
			ProcessTrailTracking(true);

			if (m_run.running)
				AdvanceProgram(true);
		}

		void NotifyLoading()
		{
			TASReplayPhysicsReset();
			SetOwnsLevel(false);
			if (!m_run.loading_active)
				m_run.current_load_max_stage = 0;
			m_run.loading_active = true;
			m_run.last_completed_load_stage = 0;
			m_pending_load = true;
			++m_load_serial;			// ruling L4: EnsureReloadHeaders reads the headers again for this load
			ClearArmedReload();			// plan 2026-11-30-level-reload-timing, R2: the armed world is gone
			// Auto mode: lockstep from the first post-load frame on, so every physics step before
			// an autostart is tick-timed (the early start on the timer's gate depends on this).
			// Loading titles call this several times per load; the guard keeps it to one enable.
			if (!m_session_active && g_tas_replayer && g_tas_lockstep_auto && g_tas_lockstep == 0) {
				g_tas_lockstep = 1;
				m_lockstep_before_script = 0;
				m_lockstep_set_by_script = true;
			}
			// Early start: block real input from the loading screen on, so keys held through the
			// load cannot reach the actor before the script starts. The block is released by Stop,
			// or by TryAutoStartAfterLoad when the autostart finds no program. A script that keeps
			// running across a level change keeps the block it started with.
			if (!m_session_active && g_tas_replayer && g_tas_replayer_level_scripts_early && !m_run.running)
				g_tas_block_real_input = g_tas_block_real_input_cfg;
			m_pending_load_has_position = false;
			m_pending_load_reported_no_match = false;
			m_pending_load_position_stable_frames = 0;
			m_run.step_pos_count = 0;
			m_run.wait_base_valid = false;
			m_run.pending_releases.clear();
			ClearTrail();
		}

		void NotifyLoadStage(int stage)
		{
			m_run.loading_active = true;
			m_run.current_load_max_stage = _max(m_run.current_load_max_stage, stage);
		}

		void ReloadScripts()
		{
			Stop(true);
			LoadLibrary();
		}

		// Collects and compiles the library; stops nothing and keeps a pending autostart.
		void LoadLibrary()
		{
			m_scripts_loaded = false;
			m_sources.clear();
			m_compiled.clear();
			m_compile_attempted.clear();
			m_compile_success.clear();
			m_rejected.clear();

			FS.get_path("$game_config$")->m_Flags.set(FS_Path::flNeedRescan, TRUE);
			FS.rescan_pathes();

			CollectLibrary();
			// A file whose name is too long for a key is not a script (spec R2): said here, as the
			// diagnostics of the scripts are, and not only in tas_replayer_list.
			for (u32 i = 0; i < m_rejected.size(); ++i) {
				if (m_rejected[i].reason == "name too long")
					Msg("%s '%s' is not collected: its name is longer than %d characters", TAS_LOG_PREFIX, m_rejected[i].path.c_str(), (int)TAS_SCRIPT_KEY_MAX);
			}

			m_compiled.resize(m_sources.size());
			m_compile_attempted.assign(m_sources.size(), false);
			m_compile_success.assign(m_sources.size(), false);

			xr_vector<int> stack;
			m_log_compile_diagnostics = true;
			for (u32 i = 0; i < m_sources.size(); ++i) {
				STASProgram program;
				CompileSource((int)i, stack, program);
			}
			m_log_compile_diagnostics = false;

			tas_log("scripts reloaded");
			m_scripts_loaded = true;
		}

		void RunDefaultScript()
		{
			if (!g_tas_replayer)
				return;
			EnsureScriptsLoaded();
			const int source_index = FindDefaultScript();
			if (source_index < 0) {
				Msg("%s main/default script not found", TAS_LOG_PREFIX);
				return;
			}
			RunCompiledSource(source_index);
		}

		void RunScriptByName(LPCSTR script_name)
		{
			if (!g_tas_replayer)
				return;
			EnsureScriptsLoaded();
			xr_string request = strip_quotes(script_name ? script_name : "");
			if (request.empty()) {
				RunDefaultScript();
				return;
			}
			const int source_index = FindScriptByName(request);
			if (source_index < 0) {
				Msg("%s script '%s' not found", TAS_LOG_PREFIX, request.c_str());
				return;
			}
			RunCompiledSource(source_index);
		}

		void ExecuteInline(LPCSTR script_text)
		{
			if (!g_tas_replayer)
				return;
			EnsureScriptsLoaded();
			const xr_string text = strip_quotes(script_text ? script_text : "");
			if (text.empty())
				return;
			STASProgram program;
			xr_vector<int> stack;
			m_log_compile_diagnostics = true;
			CompileText(text, "<inline>", stack, program);
			m_log_compile_diagnostics = false;
			StartProgram(program, "inline");
		}

		void Stop(bool release_inputs, bool clear_pending_load = true)
		{
			const bool was_running = m_run.running;
			// TASEdStopReason: the reason of a stop by request (ruling S-62), empty for any other stop.
			m_stop_reason = m_stop_request_token ? m_stop_request_reason : xr_string();
			m_stop_request_token = 0;
			m_stop_request_reason.clear();
			if (release_inputs)
				ReleaseAllHeldStates();
			// R: the run check's verdict at the program's finish (records [0, finish)), "not checked" at any other stop.
			if (m_runcheck.armed)
				FinishRunCheck(was_running && m_stop_finished, false);
			TASTraceEnd();
			m_run.running = false;
			m_run.ip = 0;
			m_run.wait_kind = eWaitNone;
			m_run.wait_target_step = 0;
			m_run.wait_target_time_sec = 0.f;
			m_run.wait_target_ms = 0;
			m_run.wait_target_ui_frame = 0;
			m_run.wait_ms_ui_domain = false;
			m_run.wait_base_valid = false;
			m_run.wait_loading_stage = 0;
			m_run.wait_zone_index = -1;
			m_run.wait_zone_has_last_position = false;
			m_lc_gate_resolved = false;
			AbortLevelChangeAnswer();
			ResetLiftState();
			m_run.program_recent_load_stage = 0;
			m_run.program_recent_load_stage_available = false;
			m_active_program.clear();
			m_run.pending_releases.clear();
			m_pending_load_has_position = false;
			m_pending_load_reported_no_match = false;
			m_pending_load_position_stable_frames = 0;
			if (clear_pending_load)
				m_pending_load = false;
			// Ruling L6: a stop drops an issued reload, so a stale one is never consumed later. The same for an armed soft
			// reload and its failed mark (plan 2026-11-30-level-reload-timing, R2).
			ClearIssuedReload();
			ClearArmedReload();
			m_run.last_look_update_step = m_runtime_physics_step;
			m_run.last_look_update_time_ms = m_runtime_time_global;
			ResetLookAnchors();
			m_run.last_autosprint_step = 0;
			m_run.last_autosprint_tick = 0;
			m_run.step_pos_count = 0;
			m_run.started_by_editor = false;
			if (!m_session_active) {
				g_tas_block_real_input = FALSE;
				RestoreLockstepAfterScript();
			}
			RestoreStrafebotValues();
			UpdateUncrouchReissue();
			// A finish inside a reported tick is told by ReportTick, after OnTick.
			if (was_running && m_session_active && m_observer && !(m_stop_finished && m_tick_report_active))
				m_observer->OnProgramStopped(m_stop_finished ? TRUE : FALSE);
		}

		// Spec A7: the strafebot's console values, tas_ignore_item_collision and tas_ghost_bullets (kStrafebotValueNames) as they were
		// when the program started. The record belongs to the run (SRun) and travels with its execution state: a run restored into
		// the running program puts back the values of its own start when it stops.
		void RecordStrafebotValues()
		{
			m_run.strafebot_saved = true;
			for (u32 i = 0; i < kStrafebotValueCount; ++i) {
				if (!console_status(kStrafebotValueNames[i], m_run.strafebot_values[i]))
					m_run.strafebot_values[i].clear();
			}
		}

		void RestoreStrafebotValues()
		{
			if (!m_run.strafebot_saved)
				return;
			m_run.strafebot_saved = false;
			for (u32 i = 0; i < kStrafebotValueCount; ++i) {
				xr_string current;
				if (m_run.strafebot_values[i].empty() || !console_status(kStrafebotValueNames[i], current) || current == m_run.strafebot_values[i])
					continue;
				string512 command;
				sprintf_s(command, sizeof(command), "%s %s", kStrafebotValueNames[i], m_run.strafebot_values[i].c_str());
				Console->Execute(command);
				if (!m_session_active)
					Msg("%s restored %s (the script had %s)", TAS_LOG_PREFIX, command, current.c_str());
			}
			// A record used up holds nothing: the execution state of a stopped run is then the same whatever
			// ran before it (the savestate compares and hashes it).
			for (u32 i = 0; i < kStrafebotValueCount; ++i)
				m_run.strafebot_values[i].clear();
		}

		// Undo an auto-mode lockstep enable (by StartProgram, at the loading title in NotifyLoading, or by the level-ready fallback in TryAutoStartAfterLoad).
		void RestoreLockstepAfterScript()
		{
			if (m_lockstep_set_by_script) {
				g_tas_lockstep = m_lockstep_before_script;
				m_lockstep_set_by_script = false;
			}
		}

		bool IsLevelAutoloadRetryWindowOpen() const
		{
			if (m_run.loading_active)
				return true;
			if (Device.dwPrecacheFrame > 0)
				return true;
			if (!g_pGameLevel || !pInput)
				return true;
			return pInput->CurrentIR() != static_cast<IInputReceiver*>(g_pGameLevel);
		}

		// Called before the console writes its configuration at exit (spec A7, also on quit).
		void Shutdown()
		{
			if (m_run.running)
				Stop(false);
			// An automatic lockstep enable while no program runs (a loading title whose autostart has not
			// decided yet) is undone too, so that the configuration written at exit keeps the user's value.
			if (!m_session_active)
				RestoreLockstepAfterScript();
			RestoreStrafebotValues();
		}

		// A replay owns the level from the start of a program on it (design 2026-11-24-tas-levelchange-gate, 5.6) until
		// a load, a quickload, a stop by the user or the end of an editor session; the script's normal end keeps it.
		// The changers the actor already stands in are asked again (S2) by StartProgram, not here.
		void SetOwnsLevel(bool owns)
		{
			m_lc.owns_level = owns;
			if (!owns) {
				// The whole array is cleared, not only the count, so that the tail stays zero for the checkpoint.
				m_lc.sticky_count = 0;
				for (int i = 0; i < 32; ++i)
					m_lc.sticky[i] = 0;
				AbortLevelChangeAnswer();
			}
		}

		// Drops the latched answer without delivering it (Ruling K): the level closes an open mirror of the box
		// without a warp and leaves a real window alone. Also safe with nothing latched, where it only makes
		// sure no mirror stays open (the id is then 0). A null level (mid-load) has no mirror to close here: the
		// UI's reset closes it.
		void AbortLevelChangeAnswer()
		{
			const u16 id = m_lc_pending.valid ? m_lc_pending.id : 0;
			m_lc_pending.valid = false;
			if (g_pGameLevel)
				g_pGameLevel->tas_change_level_answer(id, -1);
		}

		// The n of the levelchange gate that is the active wait, -1 when none is. The gate is the replayer's active
		// wait itself and not a stored copy, so that an execution state load cannot leave it stale.
		int LevelChangeGate() const
		{
			if (!(m_run.running && m_run.wait_kind == eWaitLevelChange))
				return -1;
			return m_run.wait_value >= 0.5f ? 1 : 0;
		}

		// A stop the user asked for: it also ends the ownership of the level.
		void StopByUser()
		{
			if (SrmPureOn() && !m_run.running)	// nothing runs then: the key and the command must not release the player's keys
				return;
			Stop(true);
			SetOwnsLevel(false);
		}

		// srm_pure 1 is about to keep the console values: whatever the replayer has lent goes back first. A running program is
		// stopped as by the user. Without one no key is released, here and in the next frame (OnFrame, the switched-off path).
		void GiveBack()
		{
			Stop(m_run.running);
			SetOwnsLevel(false);
			TASTraceDisarm();
			m_last_enabled = FALSE;
		}

		// The markers or the trail were drawn in this frame or the one before.
		BOOL MarkersDrawn() const
		{
			return m_markers_drawn && Device.dwFrame - m_markers_frame <= 1;
		}

		int LevelChangeDecide(u16 changer_id, BOOL silent, BOOL reask)
		{
			const int gate = LevelChangeGate();
			const int answer = taslc::Decide(m_lc, gate, changer_id, silent != FALSE, reask != FALSE);
			if (answer < 0)
				return answer;
			const char* why = silent ? "silent" : gate >= 0 ? "gate" : taslc::IsSticky(m_lc, changer_id) ? "sticky" : "default";
			if (!(m_session_active && m_run.started_by_editor))
				Msg("%s level change: changer %u answer %d (%s) at tick %I64u", TAS_LOG_PREFIX, (u32)changer_id, answer, why, g_tas_tick);
			m_lc_pending.id = changer_id;
			m_lc_pending.answer = answer;
			m_lc_pending.valid = true;
			return answer;
		}

		void ReleaseLevel() { SetOwnsLevel(false); }
		bool LevelChangeIsPending() const { return m_lc_pending.valid; }

		bool LevelChangeIsSticky(u16 changer_id) const { return taslc::IsSticky(m_lc, changer_id); }
		bool LevelChangeOwnsLevel() const { return m_lc.owns_level; }
		int LevelChangeStickyCount() const { return m_lc.sticky_count; }

		void LevelChangeLeft(u16 changer_id)
		{
			taslc::NoteLeft(m_lc, changer_id);
		}

		// The frame top: delivers the latched answer to the level, so that it does not run inside the changer's own update.
		void BeforeFrame()
		{
			if (!m_lc_pending.valid)
				return;
			const SLevelChangePending pending = m_lc_pending;
			m_lc_pending.valid = false;
			if (g_pGameLevel)
				g_pGameLevel->tas_change_level_answer(pending.id, pending.answer);
			taslc::NoteAnswer(m_lc, pending.id, pending.answer);
			if (m_run.running && m_run.wait_kind == eWaitLevelChange)
				m_lc_gate_resolved = true;
			// A Yes ends the program like its normal finish, so that the editor observer is told so.
			if (pending.answer == 1 && m_run.running) {
				m_stop_finished = true;
				Stop(true, false);
				m_stop_finished = false;
			}
		}

		BOOL IsRunning() const
		{
			return m_run.running ? TRUE : FALSE;
		}

		BOOL AutosprintOn() const
		{
			return m_run.autosprint_enabled ? TRUE : FALSE;
		}

		void Render()
		{
			if (SrmPureOn() || !is_level_ready())
				return;

			STASMarkerLevelState* level_markers = GetCurrentLevelMarkers(true);
			const bool has_markers = level_markers && (!level_markers->points.empty() || !level_markers->zones.empty());
			if (!has_markers && m_trail_points.empty())
				return;
			m_markers_drawn = true;
			m_markers_frame = Device.dwFrame;

			const u32 marker_color = rgb_to_argb(g_tas_marker_color, 220);
			const u32 connection_color = rgb_to_argb(g_tas_marker_color, 150);
			const u32 trail_color = rgb_to_argb(g_tas_marker_trail_color, 220);

			CFrustum view;
			build_marker_view_frustum(view);
			STASWorldBatch& batch = m_render_batch;
			batch.clear();

			if (level_markers) {
				CollectPointConnections(batch, view, level_markers->points, connection_color);
				// The marker spans x/z +-0.2 m and y from p.y-0.05 to p.y+0.65 (its farthest corner is about 0.35 m
				// from p.y+0.3), so a 0.6 m sphere there holds it.
				for (u32 i = 0; i < level_markers->points.size(); ++i) {
					const Fvector& position = level_markers->points[i].position;
					if (sphere_in_view(view, lifted_point(position, 0.3f), 0.6f))
						append_point_marker(batch, position, marker_color);
				}
				for (u32 i = 0; i < level_markers->zones.size(); ++i) {
					const STASZone& zone = level_markers->zones[i].zone;
					Fvector extents;
					get_zone_render_extents(zone, extents);
					const Fvector center = lifted_point(zone.center, c_zone_lift);
					const float radius = extents.magnitude() + 2.f * c_zone_edge_half_width;
					if (sphere_in_view(view, center, radius))
						append_zone(batch, zone, marker_color, c_zone_edge_half_width, c_zone_lift);
				}
			}

			if (!m_trail_points.empty())
				CollectTrail(batch, view, trail_color);

			draw_world_batch(batch);
		}

		void AddMarkerPoint(LPCSTR args)
		{
			STASMarkerLevelState* level_markers = GetCurrentLevelMarkers(true);
			if (!level_markers) {
				Msg("%s no active level available for tas_marker_point", TAS_LOG_PREFIX);
				return;
			}

			const xr_string argument_text = strip_quotes(args ? args : "");
			Fvector position;
			if (argument_text.empty()) {
				CEntityAlive* actor = get_actor();
				if (!get_actor_physics_position(actor, position)) {
					Msg("%s tas_marker_point without arguments requires an active actor position", TAS_LOG_PREFIX);
					return;
				}
			}
			else if (!parse_vector3(argument_text, position)) {
				Msg("%s tas_marker_point expects x,y,z or no arguments", TAS_LOG_PREFIX);
				return;
			}

			STASMarkerPoint point;
			point.id = AllocateMarkerId();
			point.position = position;
			level_markers->points.push_back(point);
			SavePersistentPoints(*level_markers);
			Msg("%s added point #%u for level '%s' at %.3f %.3f %.3f", TAS_LOG_PREFIX, point.id, level_markers->level_key.c_str(), position.x, position.y, position.z);
		}

		void AddMarkerZone(LPCSTR args)
		{
			STASMarkerLevelState* level_markers = GetCurrentLevelMarkers(true);
			if (!level_markers) {
				Msg("%s no active level available for tas_marker_zone", TAS_LOG_PREFIX);
				return;
			}

			STASZone zone;
			if (!ParseMarkerZoneAddArgs(args, zone)) {
				Msg("%s tas_marker_zone expects l,h,w,a,b or x,y,z|l,h,w,a,b", TAS_LOG_PREFIX);
				return;
			}

			STASMarkerZone marker_zone;
			marker_zone.id = AllocateMarkerId();
			marker_zone.zone = zone;
			level_markers->zones.push_back(marker_zone);
			SavePersistentZones(*level_markers);
			Msg("%s added zone #%u for level '%s' at %s", TAS_LOG_PREFIX, marker_zone.id, level_markers->level_key.c_str(), format_zone_text(zone).c_str());
		}

		void ChangeMarkerPoint(LPCSTR args)
		{
			GetCurrentLevelMarkers(true);

			u32 id = 0;
			Fvector position;
			if (!ParseMarkerPointChangeArgs(args, id, position)) {
				Msg("%s tas_marker_point_change expects NUM | x,y,z", TAS_LOG_PREFIX);
				return;
			}

			STASMarkerLevelState* level_markers = 0;
			STASMarkerPoint* point = FindMarkerPointById(id, &level_markers);
			if (!point || !level_markers) {
				Msg("%s point marker id #%u was not found", TAS_LOG_PREFIX, id);
				return;
			}

			point->position = position;
			SavePersistentPoints(*level_markers);
			Msg("%s changed point #%u on level '%s' to %.3f %.3f %.3f", TAS_LOG_PREFIX, id, level_markers->level_key.c_str(), position.x, position.y, position.z);
		}

		void ChangeMarkerZone(LPCSTR args)
		{
			GetCurrentLevelMarkers(true);

			u32 id = 0;
			STASZone zone;
			if (!ParseMarkerZoneChangeArgs(args, id, zone)) {
				Msg("%s tas_marker_zone_change expects NUM|x,y,z|l,h,w,a,b or NUM|x,y,z or NUM|l,h,w,a,b", TAS_LOG_PREFIX);
				return;
			}

			STASMarkerLevelState* level_markers = 0;
			STASMarkerZone* marker_zone = FindMarkerZoneById(id, &level_markers);
			if (!marker_zone || !level_markers) {
				Msg("%s zone marker id #%u was not found", TAS_LOG_PREFIX, id);
				return;
			}

			marker_zone->zone = zone;
			SavePersistentZones(*level_markers);
			Msg("%s changed zone #%u on level '%s' to %s", TAS_LOG_PREFIX, id, level_markers->level_key.c_str(), format_zone_text(zone).c_str());
		}

		void ListMarkers()
		{
			STASMarkerLevelState* level_markers = GetCurrentLevelMarkers(true);
			if (!level_markers) {
				Msg("%s no active level available for tas_marker_list", TAS_LOG_PREFIX);
				return;
			}

			Msg("%s markers for level '%s':", TAS_LOG_PREFIX, level_markers->level_key.c_str());
			if (level_markers->points.empty() && level_markers->zones.empty()) {
				Msg("%s   <none>", TAS_LOG_PREFIX);
			}
			else {
				for (u32 i = 0; i < level_markers->points.size(); ++i) {
					const STASMarkerPoint& point = level_markers->points[i];
					Msg("%s   point #%u : %.3f %.3f %.3f", TAS_LOG_PREFIX, point.id, point.position.x, point.position.y, point.position.z);
				}
				for (u32 i = 0; i < level_markers->zones.size(); ++i) {
					const STASMarkerZone& zone = level_markers->zones[i];
					Msg("%s   zone  #%u : %s", TAS_LOG_PREFIX, zone.id, format_zone_text(zone.zone).c_str());
				}
			}
			Msg("%s trail: %s (%u sampled points)", TAS_LOG_PREFIX, m_trail_enabled ? "on" : "off", (u32)m_trail_points.size());
		}

		void RemoveMarker(LPCSTR args)
		{
			GetCurrentLevelMarkers(true);

			u32 id = 0;
			if (!parse_u32_token(strip_quotes(args ? args : ""), id)) {
				Msg("%s tas_marker_remove expects a numeric id from tas_marker_list", TAS_LOG_PREFIX);
				return;
			}

			STASMarkerLevelState* level_markers = 0;
			int point_index = FindMarkerPointIndexById(id, &level_markers);
			if (point_index >= 0 && level_markers) {
				level_markers->points.erase(level_markers->points.begin() + point_index);
				SavePersistentPoints(*level_markers);
				Msg("%s removed point #%u from level '%s'", TAS_LOG_PREFIX, id, level_markers->level_key.c_str());
				return;
			}

			int zone_index = FindMarkerZoneIndexById(id, &level_markers);
			if (zone_index >= 0 && level_markers) {
				level_markers->zones.erase(level_markers->zones.begin() + zone_index);
				SavePersistentZones(*level_markers);
				Msg("%s removed zone #%u from level '%s'", TAS_LOG_PREFIX, id, level_markers->level_key.c_str());
				return;
			}

			Msg("%s marker id #%u was not found", TAS_LOG_PREFIX, id);
		}

		// The positions of the current level's marker points in chain order; returns the full count.
		u32 MarkerPointPositions(Fvector* out, u32 max_count)
		{
			if (SrmPureOn() || !is_level_ready())
				return 0;
			STASMarkerLevelState* level_markers = GetCurrentLevelMarkers(true);
			if (!level_markers)
				return 0;
			const u32 count = (u32)level_markers->points.size();
			const u32 copy_count = count < max_count ? count : max_count;
			for (u32 i = 0; out && i < copy_count; ++i)
				out[i] = level_markers->points[i].position;
			return count;
		}

		void RemoveAllMarkers()
		{
			STASMarkerLevelState* level_markers = GetCurrentLevelMarkers(true);
			if (!level_markers) {
				Msg("%s no active level available for tas_marker_remove_all", TAS_LOG_PREFIX);
				return;
			}

			const u32 removed_points = (u32)level_markers->points.size();
			const u32 removed_zones = (u32)level_markers->zones.size();
			level_markers->points.clear();
			level_markers->zones.clear();
			SavePersistentZones(*level_markers);
			SavePersistentPoints(*level_markers);
			Msg("%s removed %u points and %u zones from level '%s'", TAS_LOG_PREFIX, removed_points, removed_zones, level_markers->level_key.c_str());
		}

		void StartTrail()
		{
			m_trail_enabled = true;
			m_trail_has_last_sample = false;
			m_last_trail_sample_step = 0;
			Msg("%s trail tracking enabled", TAS_LOG_PREFIX);
		}

		void StopTrail()
		{
			m_trail_enabled = false;
			m_trail_has_last_sample = false;
			Msg("%s trail tracking disabled", TAS_LOG_PREFIX);
		}

	private:
		u32 AllocateMarkerId()
		{
			for (u32 id = 1;; ++id) {
				if (!IsMarkerIdInUse(id))
					return id;
			}
		}

		bool IsMarkerIdInUse(u32 id) const
		{
			for (u32 level_index = 0; level_index < m_marker_levels.size(); ++level_index) {
				const STASMarkerLevelState& level_markers = m_marker_levels[level_index];
				for (u32 point_index = 0; point_index < level_markers.points.size(); ++point_index) {
					if (level_markers.points[point_index].id == id)
						return true;
				}
				for (u32 zone_index = 0; zone_index < level_markers.zones.size(); ++zone_index) {
					if (level_markers.zones[zone_index].id == id)
						return true;
				}
			}
			return false;
		}

		int FindMarkerPointIndexById(u32 id, STASMarkerLevelState** out_level_markers = 0)
		{
			for (u32 level_index = 0; level_index < m_marker_levels.size(); ++level_index) {
				STASMarkerLevelState& level_markers = m_marker_levels[level_index];
				for (u32 point_index = 0; point_index < level_markers.points.size(); ++point_index) {
					if (level_markers.points[point_index].id != id)
						continue;
					if (out_level_markers)
						*out_level_markers = &level_markers;
					return (int)point_index;
				}
			}
			if (out_level_markers)
				*out_level_markers = 0;
			return -1;
		}

		int FindMarkerZoneIndexById(u32 id, STASMarkerLevelState** out_level_markers = 0)
		{
			for (u32 level_index = 0; level_index < m_marker_levels.size(); ++level_index) {
				STASMarkerLevelState& level_markers = m_marker_levels[level_index];
				for (u32 zone_index = 0; zone_index < level_markers.zones.size(); ++zone_index) {
					if (level_markers.zones[zone_index].id != id)
						continue;
					if (out_level_markers)
						*out_level_markers = &level_markers;
					return (int)zone_index;
				}
			}
			if (out_level_markers)
				*out_level_markers = 0;
			return -1;
		}

		STASMarkerPoint* FindMarkerPointById(u32 id, STASMarkerLevelState** out_level_markers = 0)
		{
			STASMarkerLevelState* level_markers = 0;
			const int point_index = FindMarkerPointIndexById(id, &level_markers);
			if (point_index < 0 || !level_markers)
				return 0;
			if (out_level_markers)
				*out_level_markers = level_markers;
			return &level_markers->points[point_index];
		}

		STASMarkerZone* FindMarkerZoneById(u32 id, STASMarkerLevelState** out_level_markers = 0)
		{
			STASMarkerLevelState* level_markers = 0;
			const int zone_index = FindMarkerZoneIndexById(id, &level_markers);
			if (zone_index < 0 || !level_markers)
				return 0;
			if (out_level_markers)
				*out_level_markers = level_markers;
			return &level_markers->zones[zone_index];
		}

		bool ParseMarkerPointChangeArgs(LPCSTR args, u32& out_id, Fvector& out_position)
		{
			const xr_string text = strip_quotes(args ? args : "");
			const xr_string::size_type bar = text.find('|');
			if (bar == xr_string::npos)
				return false;
			if (!parse_u32_token(text.substr(0, bar), out_id))
				return false;
			return parse_vector3(text.substr(bar + 1), out_position);
		}

		bool ParseMarkerZoneAddArgs(LPCSTR args, STASZone& out_zone)
		{
			const xr_string text = strip_quotes(args ? args : "");
			if (text.empty())
				return false;
			if (parse_zone_text(text, out_zone))
				return true;

			Fvector extents;
			float yaw_deg = 0.f;
			float pitch_deg = 0.f;
			if (!parse_zone_shape(text, extents, yaw_deg, pitch_deg))
				return false;

			CEntityAlive* actor = get_actor();
			Fvector center;
			if (!get_actor_physics_position(actor, center))
				return false;

			out_zone.center = center;
			out_zone.extents = extents;
			out_zone.yaw_deg = yaw_deg;
			out_zone.pitch_deg = pitch_deg;
			finalize_zone(out_zone);
			return true;
		}

		bool ParseMarkerZoneChangeArgs(LPCSTR args, u32& out_id, STASZone& out_zone)
		{
			const xr_string text = strip_quotes(args ? args : "");
			xr_vector<xr_string> parts;
			split_pipe_tokens(text, parts);
			if (parts.size() < 2 || parts.size() > 3)
				return false;
			if (!parse_u32_token(parts[0], out_id))
				return false;

			STASMarkerLevelState* level_markers = 0;
			STASMarkerZone* marker_zone = FindMarkerZoneById(out_id, &level_markers);
			if (!marker_zone)
				return false;

			out_zone = marker_zone->zone;
			if (parts.size() == 3) {
				Fvector center;
				Fvector extents;
				float yaw_deg = 0.f;
				float pitch_deg = 0.f;
				if (!parse_vector3(parts[1], center) || !parse_zone_shape(parts[2], extents, yaw_deg, pitch_deg))
					return false;
				out_zone.center = center;
				out_zone.extents = extents;
				out_zone.yaw_deg = yaw_deg;
				out_zone.pitch_deg = pitch_deg;
				finalize_zone(out_zone);
				return true;
			}

			Fvector center;
			if (parse_vector3(parts[1], center)) {
				out_zone.center = center;
				finalize_zone(out_zone);
				return true;
			}

			Fvector extents;
			float yaw_deg = 0.f;
			float pitch_deg = 0.f;
			if (!parse_zone_shape(parts[1], extents, yaw_deg, pitch_deg))
				return false;
			out_zone.extents = extents;
			out_zone.yaw_deg = yaw_deg;
			out_zone.pitch_deg = pitch_deg;
			finalize_zone(out_zone);
			return true;
		}

		void ClearTrail()
		{
			m_trail_points.clear();
			m_trail_has_last_sample = false;
			m_last_trail_sample_step = 0;
		}

		void RefreshRuntimeState(bool use_physics_time)
		{
			m_runtime_time_global = Device.dwTimeGlobal;
			m_runtime_time_global_sec = Device.fTimeGlobal;
			m_runtime_has_physics_step = is_level_ready() && TASReplayPhysicsHasStepClock();
			m_runtime_physics_step = m_runtime_has_physics_step ? tas_wait_step() : 0;
			m_runtime_using_physics_time = false;
			if (use_physics_time && m_runtime_has_physics_step) {
				const u32 physics_time_ms = TASReplayPhysicsCurrentTimeMS();
				if (physics_time_ms) {
					m_runtime_time_global = physics_time_ms;
					m_runtime_time_global_sec = float(physics_time_ms) * 0.001f;
					m_runtime_using_physics_time = true;
				}
			}
			m_runtime_actor = get_actor();
			m_runtime_actor_position_valid = get_actor_physics_position(m_runtime_actor, m_runtime_actor_position);
		}

		void RefreshRuntimeStateLockstep()
		{
			m_run.tick = g_tas_tick;
			m_run.logical_ms = Device.dwTimeGlobal;
			m_runtime_time_global = m_run.logical_ms;
			m_runtime_time_global_sec = float(m_run.logical_ms) * 0.001f;
			m_run.step_count_at_tick = TASReplayPhysicsCurrentStep();
			m_runtime_physics_step = m_run.step_count_at_tick;
			m_runtime_has_physics_step = is_level_ready();
			m_runtime_using_physics_time = false;
			m_runtime_actor = get_actor();
			m_runtime_actor_position_valid = get_actor_physics_position(m_runtime_actor, m_runtime_actor_position);
		}

		bool IsPhysicsWaitKind(ETASWaitKind kind) const
		{
			switch (kind)
			{
			case eWaitPH:
			case eWaitAirborne:
			case eWaitGround:
			case eWaitZone:
			case eWaitVelHAbove:
			case eWaitVelHBelow:
			case eWaitVelVAbove:
			case eWaitVelVBelow:
			case eWaitLiftWindow:
			case eWaitRise:
			case eWaitFall:
			case eWaitLiftAccel:
			case eWaitLiftExit:
			case eWaitJumpLead:
			case eWaitStartHeight:
			case eWaitFastRelease:
			case eWaitLiftTurn:
				return true;
			default:
				return false;
			}
		}

		void AdvanceProgram(bool physics_domain)
		{
			if (physics_domain) {
				if (m_run.wait_kind != eWaitNone && !IsPhysicsWaitKind(m_run.wait_kind))
					return;
			}
			else {
				if (IsPhysicsWaitKind(m_run.wait_kind))
					return;
			}

			if (!ResolveWait())
				return;

			ExecuteReadyCells();
		}

		u64 CurrentPulseClock(bool use_physics_clock) const
		{
			if (use_physics_clock && m_runtime_has_physics_step)
				return m_runtime_physics_step;
			return u64(Device.dwFrame);
		}

		void ProcessTrailTracking(bool physics_domain)
		{
			if (!m_trail_enabled)
				return;
			if (!is_level_ready() || Device.Paused())
				return;
			if (!m_runtime_actor_position_valid)
				return;
			if (physics_domain != m_runtime_has_physics_step)
				return;
			if (physics_domain && m_last_trail_sample_step == m_runtime_physics_step)
				return;

			Fvector position = m_runtime_actor_position;
			position.y += 0.05f;

			const float min_distance_sqr = 0.05f * 0.05f;
			if (m_trail_has_last_sample && m_trail_last_sample.distance_to_sqr(position) < min_distance_sqr)
				return;

			m_trail_last_sample = position;
			m_trail_has_last_sample = true;
			m_last_trail_sample_step = physics_domain ? m_runtime_physics_step : 0;
			m_trail_points.push_back(position);
			if (m_trail_points.size() > 8192)
				m_trail_points.erase(m_trail_points.begin());
		}

		void ResetYawAnchor()
		{
			m_run.yaw_anchor_valid = false;
		}

		void ResetPitchAnchor()
		{
			m_run.pitch_anchor_valid = false;
		}

		void ResetLookAnchors()
		{
			ResetYawAnchor();
			ResetPitchAnchor();
		}

		void EnsureYawAnchor(CEntityAlive* actor, int direction)
		{
			if (!actor || !direction || !m_run.yaw_speed_override || m_run.yaw_speed_deg <= EPS_S) {
				ResetYawAnchor();
				return;
			}

			if (!m_run.yaw_anchor_valid || m_run.yaw_anchor_direction != direction || _abs(m_run.yaw_anchor_speed_deg - m_run.yaw_speed_deg) > EPS_S) {
				m_run.yaw_anchor_valid = true;
				m_run.yaw_anchor_direction = direction;
				m_run.yaw_anchor_speed_deg = m_run.yaw_speed_deg;
				m_run.yaw_anchor_time_sec = m_runtime_time_global_sec;
				m_run.yaw_anchor_ms = m_run.logical_ms;
				m_run.yaw_anchor_angle = actor->get_camera_yaw();
			}
		}

		void EnsurePitchAnchor(CEntityAlive* actor, int direction)
		{
			if (!actor || !direction || !m_run.pitch_speed_override || m_run.pitch_speed_deg <= EPS_S) {
				ResetPitchAnchor();
				return;
			}

			if (!m_run.pitch_anchor_valid || m_run.pitch_anchor_direction != direction || _abs(m_run.pitch_anchor_speed_deg - m_run.pitch_speed_deg) > EPS_S) {
				m_run.pitch_anchor_valid = true;
				m_run.pitch_anchor_direction = direction;
				m_run.pitch_anchor_speed_deg = m_run.pitch_speed_deg;
				m_run.pitch_anchor_time_sec = m_runtime_time_global_sec;
				m_run.pitch_anchor_ms = m_run.logical_ms;
				m_run.pitch_anchor_angle = actor->get_camera_pitch();
			}
		}

		// Points stay in the order they were added, so each point is joined to the one added just before it and
		// the line runs through the points in placement order (ids are not that order: a freed id is handed out again).
		void CollectPointConnections(STASWorldBatch& batch, const CFrustum& view, const xr_vector<STASMarkerPoint>& points, u32 color)
		{
			for (u32 i = 1; i < points.size(); ++i) {
				const Fvector a = lifted_point(points[i - 1].position, c_connection_lift);
				const Fvector b = lifted_point(points[i].position, c_connection_lift);
				Fvector mid;
				mid.add(a, b);
				mid.mul(0.5f);
				const float radius = 0.5f * a.distance_to(b) + 2.f * c_connection_half_width;
				if (!sphere_in_view(view, mid, radius))
					continue;
				append_line_prism(batch.depth_tris, a, b, color, c_connection_half_width);
				append_line(batch.depth_lines, a, b, color);
			}
		}

		void CollectTrail(STASWorldBatch& batch, const CFrustum& view, u32 color)
		{
			for (u32 i = 1; i < m_trail_points.size(); ++i) {
				const Fvector& a = m_trail_points[i - 1];
				const Fvector& b = m_trail_points[i];
				Fvector mid;
				mid.add(a, b);
				mid.mul(0.5f);
				const float radius = 0.5f * a.distance_to(b) + 2.f * c_trail_half_width;
				if (!sphere_in_view(view, mid, radius))
					continue;
				append_line_prism(batch.depth_tris, a, b, color, c_trail_half_width);
			}
		}

		STASMarkerLevelState* FindMarkerLevelState(const xr_string& level_key)
		{
			for (u32 i = 0; i < m_marker_levels.size(); ++i) {
				if (!xr_strcmp(m_marker_levels[i].level_key.c_str(), level_key.c_str()))
					return &m_marker_levels[i];
			}
			return 0;
		}

		void EnsurePersistentZonesLoaded(STASMarkerLevelState& level_markers)
		{
			if (level_markers.zones_loaded)
				return;
			level_markers.zones_loaded = true;

			string_path file_path;
			build_marker_zone_file_path(level_markers.level_key.c_str(), file_path);

			std::ifstream input(file_path);
			if (!input)
				return;

			std::string line;
			while (std::getline(input, line)) {
				xr_string text = trim_copy(xr_string(line.c_str()));
				if (text.empty() || text[0] == ';' || text[0] == '#')
					continue;

				const xr_string::size_type equals = text.find('=');
				if (equals != xr_string::npos)
					text = trim_copy(text.substr(equals + 1));

				STASZone zone;
				if (!parse_zone_text(text, zone))
					continue;

				STASMarkerZone marker_zone;
				marker_zone.id = AllocateMarkerId();
				marker_zone.zone = zone;
				level_markers.zones.push_back(marker_zone);
			}
		}

		void SavePersistentZones(const STASMarkerLevelState& level_markers)
		{
			if (level_markers.level_key.empty())
				return;

			ensure_marker_storage_dir();

			string_path file_path;
			build_marker_zone_file_path(level_markers.level_key.c_str(), file_path);

			std::ofstream output(file_path, std::ios::out | std::ios::trunc);
			if (!output) {
				Msg("%s failed to save zones for level '%s'", TAS_LOG_PREFIX, level_markers.level_key.c_str());
				return;
			}

			output << "; tas marker zones for level " << level_markers.level_key.c_str() << "\n";
			for (u32 i = 0; i < level_markers.zones.size(); ++i) {
				const STASZone& zone = level_markers.zones[i].zone;
				output << format_zone_file_text(zone).c_str() << "\n";
			}
		}

		// The file order is the chain order, so points get their ids in the order they appear in the file.
		void EnsurePersistentPointsLoaded(STASMarkerLevelState& level_markers)
		{
			if (level_markers.points_loaded)
				return;
			level_markers.points_loaded = true;

			string_path file_path;
			build_marker_point_file_path(level_markers.level_key.c_str(), file_path);

			std::ifstream input(file_path);
			if (!input)
				return;

			std::string line;
			while (std::getline(input, line)) {
				xr_string text = trim_copy(xr_string(line.c_str()));
				if (text.empty() || text[0] == ';' || text[0] == '#')
					continue;

				const xr_string::size_type equals = text.find('=');
				if (equals != xr_string::npos)
					text = trim_copy(text.substr(equals + 1));

				Fvector position;
				if (!parse_vector3(text, position) || !_valid(position))
					continue;

				STASMarkerPoint point;
				point.id = AllocateMarkerId();
				point.position = position;
				level_markers.points.push_back(point);
			}
		}

		void SavePersistentPoints(const STASMarkerLevelState& level_markers)
		{
			if (level_markers.level_key.empty())
				return;

			ensure_marker_storage_dir();

			string_path file_path;
			build_marker_point_file_path(level_markers.level_key.c_str(), file_path);

			std::ofstream output(file_path, std::ios::out | std::ios::trunc);
			if (!output) {
				Msg("%s failed to save points for level '%s'", TAS_LOG_PREFIX, level_markers.level_key.c_str());
				return;
			}

			output << "; tas marker points for level " << level_markers.level_key.c_str() << "\n";
			for (u32 i = 0; i < level_markers.points.size(); ++i) {
				const Fvector& position = level_markers.points[i].position;
				// The shortest text that reads back to the same float, so the distances after a restart are the ones before it.
				output << tasg::FormatFloatShortest(position.x) << ", " << tasg::FormatFloatShortest(position.y) << ", "
					<< tasg::FormatFloatShortest(position.z) << "\n";
			}
		}

		STASMarkerLevelState* GetCurrentLevelMarkers(bool create_if_missing)
		{
			const xr_string level_key = active_level_key();
			if (level_key.empty())
				return 0;

			STASMarkerLevelState* level_markers = FindMarkerLevelState(level_key);
			if (!level_markers && create_if_missing) {
				STASMarkerLevelState new_state;
				new_state.level_key = level_key;
				m_marker_levels.push_back(new_state);
				level_markers = &m_marker_levels.back();
			}
			if (level_markers) {
				EnsurePersistentZonesLoaded(*level_markers);
				EnsurePersistentPointsLoaded(*level_markers);
			}
			return level_markers;
		}

	public:
		// The absolute path of alias + folder, with a trailing backslash. When _fullpath fails, the path
		// the virtual file system gave is used as it is. Nothing is created.
		static xr_string ScriptRoot(LPCSTR alias, LPCSTR folder)
		{
			string_path root;
			FS.update_path(root, alias, folder);
			string_path full;
			xr_string result = _fullpath(full, root, sizeof(full)) ? full : root;
			if (result.empty() || result[result.size() - 1] != '\\')
				result += "\\";
			return result;
		}

		// Root 0 of the library: the physical folder of $game_config$, with a trailing backslash.
		static xr_string ConfigScriptRoot()
		{
			return ScriptRoot("$game_config$", "");
		}

		// Root 1 of the library: $app_data_root$\tas_scripts\, with a trailing backslash.
		static xr_string AppDataScriptRoot()
		{
			return ScriptRoot("$app_data_root$", "tas_scripts\\");
		}

	private:
		// A name found on disk: lower case for keys and order, and as spelled on disk for the path.
		typedef std::pair<xr_string, xr_string> SListedName;

		static bool less_name(const SListedName& a, const SListedName& b)
		{
			return xr_strcmp(a.first.c_str(), b.first.c_str()) < 0;
		}

		// Lists the .ltx files under root + folder on disk: the files of a folder in lower-case byte
		// order, then its subfolders in the same order, recursively. Relative paths are lower case, the
		// absolute paths keep the spelling on disk. Hidden files and folders and .svn folders are skipped,
		// as the virtual file system skips them.
		static void ListScriptFiles(const xr_string& root, const xr_string& folder, const xr_string& disk_folder, xr_vector<STASListedScript>& out)
		{
			xr_vector<SListedName> files;
			xr_vector<SListedName> folders;
			const xr_string pattern = root + disk_folder + "*";
			WIN32_FIND_DATAA data;
			HANDLE handle = FindFirstFileA(pattern.c_str(), &data);
			if (handle == INVALID_HANDLE_VALUE)
				return;
			do {
				if (data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)
					continue;
				const xr_string name = lower_copy(data.cFileName);
				if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
					if (name != "." && name != ".." && name != ".svn")
						folders.push_back(SListedName(name, data.cFileName));
				}
				else if (ends_with_no_case(name, ".ltx"))
					files.push_back(SListedName(name, data.cFileName));
			} while (FindNextFileA(handle, &data));
			FindClose(handle);

			std::sort(files.begin(), files.end(), less_name);
			std::sort(folders.begin(), folders.end(), less_name);
			for (u32 i = 0; i < files.size(); ++i) {
				STASListedScript entry;
				entry.relative = folder + files[i].first;
				entry.path = root + disk_folder + files[i].second;
				out.push_back(entry);
			}
			for (u32 i = 0; i < folders.size(); ++i)
				ListScriptFiles(root, folder + folders[i].first + "\\", disk_folder + folders[i].second + "\\", out);
		}

		enum ELibraryFile { eLibraryIgnored, eLibraryAccepted, eLibraryRejected };

		// The reason a file with a [script_stats] section is not a script.
		static xr_string RejectReason(const tasg::SParsedFile& file)
		{
			if (file.header.type == tasg::eScriptInvalid) {
				if (!file.has_script_type)
					return "no script_type";
				return xr_string("unknown script_type '") + file.script_type_text.c_str() + "'";
			}
			if (file.header.level_name.empty())
				return "level script without level_name";
			return "level script without a valid start_zone";
		}

		ELibraryFile ParseLibraryFile(const STASListedScript& listed, int root, STASScriptSource& out_source, STASRejectedScript& out_rejected)
		{
			out_rejected.path = listed.path;
			out_rejected.root = root;
			tasg::SParsedFile file;
			bool readable = false;
			if (!ParseScriptFile(listed.relative, listed.path, out_source, &file, &readable)) {
				if (!readable) {
					out_rejected.reason = "unreadable";
					return eLibraryRejected;
				}
				if (!file.has_stats_section)
					return eLibraryIgnored;
				out_rejected.reason = strip_extension(listed.relative).size() > TAS_SCRIPT_KEY_MAX ? xr_string("name too long") : RejectReason(file);
				return eLibraryRejected;
			}
			if (out_source.lower_base_name.size() > TAS_SCRIPT_KEY_MAX) {
				out_rejected.reason = "name too long";
				return eLibraryRejected;
			}
			out_source.root = root;
			return eLibraryAccepted;
		}

		static bool ReadableFile(const xr_string& path)
		{
			std::ifstream input(path.c_str(), std::ios::binary);
			return input.is_open();
		}

		static bool WritableFile(const xr_string& path)
		{
			HANDLE handle = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
			if (handle == INVALID_HANDLE_VALUE)
				return false;
			CloseHandle(handle);
			return true;
		}

		void AddLibraryFile(const STASListedScript& listed, int root)
		{
			STASScriptSource source;
			STASRejectedScript rejected;
			const ELibraryFile result = ParseLibraryFile(listed, root, source, rejected);
			if (result == eLibraryAccepted)
				m_sources.push_back(source);
			else if (result == eLibraryRejected)
				m_rejected.push_back(rejected);
		}

		// Collects the library from both roots (spec 8.3, 8.6). Root 0 in its listing order; a key that
		// root 1 holds as well is replaced at its position by the file of root 1 when that one is a script.
		// Keys of root 1 alone follow after all of root 0.
		void CollectLibrary()
		{
			xr_vector<STASListedScript> config_files;
			xr_vector<STASListedScript> appdata_files;
			ListScriptFiles(ConfigScriptRoot(), "", "", config_files);
			ListScriptFiles(AppDataScriptRoot(), "", "", appdata_files);
			xr_vector<bool> appdata_used;
			appdata_used.assign(appdata_files.size(), false);

			for (u32 i = 0; i < config_files.size(); ++i) {
				const xr_string key = strip_extension(config_files[i].relative);
				int match = -1;
				for (u32 j = 0; j < appdata_files.size(); ++j) {
					if (!appdata_used[j] && !xr_strcmp(strip_extension(appdata_files[j].relative).c_str(), key.c_str())) {
						match = (int)j;
						break;
					}
				}
				if (match >= 0) {
					appdata_used[match] = true;
					STASScriptSource source;
					STASRejectedScript rejected;
					const ELibraryFile result = ParseLibraryFile(appdata_files[match], 1, source, rejected);
					if (result == eLibraryAccepted) {
						source.overrides = true;
						m_sources.push_back(source);
						Msg("%s script '%s' is overridden by %s", TAS_LOG_PREFIX, key.c_str(), appdata_files[match].path.c_str());
						continue;
					}
					if (result == eLibraryRejected)
						m_rejected.push_back(rejected);
				}
				AddLibraryFile(config_files[i], 0);
			}
			for (u32 j = 0; j < appdata_files.size(); ++j) {
				if (!appdata_used[j])
					AddLibraryFile(appdata_files[j], 1);
			}
		}

		// The absolute path of a library file by its relative name when it is not a collected script:
		// the file of the application-data root when it exists, else that of the config root.
		static xr_string LibraryFilePath(const xr_string& relative)
		{
			const xr_string appdata = AppDataScriptRoot() + relative;
			if (ReadableFile(appdata))
				return appdata;
			return ConfigScriptRoot() + relative;
		}

		void ProcessStopHotkey()
		{
			if (SrmPureOn() && !m_run.running) {
				m_stop_hotkey_down = false;
				return;
			}
			const int dik = tas_action_dik(kTAS_REPLAYER_STOP);
			const bool pressed = dik ? is_input_pressed(dik) : false;
			if (pressed && !m_stop_hotkey_down)
				StopByUser();
			m_stop_hotkey_down = pressed;
		}

		// Reads the bytes of a script file (absolute path) and runs the line stage of the script grammar
		// on them. Returns false when the file cannot be opened.
		bool ReadScriptFile(const xr_string& file_name, const xr_string& path, tasg::SParsedFile& out_file)
		{
			std::ifstream input(path.c_str(), std::ios::binary);
			if (!input.is_open())
				return false;
			std::ostringstream bytes;
			bytes << input.rdbuf();
			tasg::ParseScriptText(bytes.str(), to_std(lower_copy(strip_extension(file_name))), out_file);
			return true;
		}

		// file_name is the path relative to the file's root, path the absolute one.
		bool ParseScriptFile(const xr_string& file_name, const xr_string& path, STASScriptSource& out_source, tasg::SParsedFile* out_file = 0, bool* out_readable = 0)
		{
			tasg::SParsedFile file;
			const bool readable = ReadScriptFile(file_name, path, file);
			if (out_file)
				*out_file = file;
			if (out_readable)
				*out_readable = readable;
			if (!readable)
				return false;
			if (!file.accepted) {
				if (file.header.type == tasg::eScriptLevel)
					Msg("%s level script '%s' %s", TAS_LOG_PREFIX, file_name.c_str(), file.reject_reason.c_str());
				return false;
			}

			out_source.file_name = file_name;
			out_source.lower_file_name = lower_copy(file_name);
			out_source.base_name = strip_extension(file_name);
			out_source.lower_base_name = lower_copy(out_source.base_name);
			out_source.configured_level_name = file.level_name_text.c_str();
			out_source.level_key = file.header.level_key.c_str();
			out_source.type = (ETASScriptType)file.header.type;
			out_source.source = xr_string(file.event_source.c_str(), file.event_source.size());
			out_source.has_start_zone = file.header.has_start_zone;
			out_source.start_zone = ::to_engine(file.header.start_zone);
			out_source.path = path;
			out_source.root = 0;
			out_source.autostart = file.header.autostart;
			out_source.reload = (int)file.header.reload;
			out_source.overrides = false;
			out_source.editor_values = file.editor_values;
			return true;
		}

		// The first library load of the process. Outside an editor session it is a full reload with its Stop,
		// as before the editor interface existed; in a session it does not stop (spec R1).
		void EnsureScriptsLoaded()
		{
			if (m_scripts_loaded)
				return;
			if (m_session_active)
				LoadLibrary();
			else
				ReloadScripts();
		}

		// The default script: main.ltx when it is a default script, else the first default script. A script
		// with autostart = off is never the default script (spec R10): not for the autostart after a load, not
		// for the replay key, not for tas_replayer_run without a name. By name it still runs.
		int FindDefaultScript() const
		{
			for (u32 i = 0; i < m_sources.size(); ++i) {
				if (!m_sources[i].autostart)
					continue;
				if (m_sources[i].type == eScriptDefault && m_sources[i].lower_file_name == "main.ltx")
					return (int)i;
			}
			for (u32 i = 0; i < m_sources.size(); ++i) {
				if (!m_sources[i].autostart)
					continue;
				if (m_sources[i].type == eScriptDefault)
					return (int)i;
			}
			return -1;
		}

		int FindScriptByName(const xr_string& requested_name) const
		{
			xr_string lower = lower_copy(strip_quotes(requested_name));
			if (ends_with_no_case(lower, ".ltx"))
				lower = strip_extension(lower);
			for (u32 i = 0; i < m_sources.size(); ++i) {
				if (!xr_strcmp(m_sources[i].lower_base_name.c_str(), lower.c_str()))
					return (int)i;
			}
			return -1;
		}

		bool CompileSource(int source_index, xr_vector<int>& stack, STASProgram& out_program)
		{
			if (source_index < 0 || source_index >= (int)m_sources.size())
				return false;
			if (m_compile_attempted[source_index]) {
				if (m_compile_success[source_index])
					out_program = m_compiled[source_index];
				return m_compile_success[source_index];
			}

			for (u32 i = 0; i < stack.size(); ++i) {
				if (stack[i] == source_index) {
					Msg("%s recursive run() detected in '%s'", TAS_LOG_PREFIX, m_sources[source_index].file_name.c_str());
					m_compile_attempted[source_index] = true;
					m_compile_success[source_index] = false;
					return false;
				}
			}

			stack.push_back(source_index);
			STASProgram program;
			const bool success = CompileText(m_sources[source_index].source, m_sources[source_index].file_name.c_str(), stack, program);
			stack.pop_back();

			m_compile_attempted[source_index] = true;
			m_compile_success[source_index] = success;
			if (success)
				m_compiled[source_index] = program;
			out_program = program;
			return success;
		}

		// run() targets of the script grammar: an accepted script_type=extended source, compiled
		// through CompileSource, so its cache and include stack apply. Before a nested compile
		// the diagnostics of the includer so far are logged, so the log keeps the token order.
		class CRunResolver : public tasg::IRunResolver
		{
		public:
			CRunResolver(CTASReplayer& owner, xr_vector<int>& stack, std::vector<tasg::SDiagnostic>& diagnostics) :
				m_owner(owner),
				m_stack(stack),
				m_diagnostics(diagnostics),
				m_logged(0)
			{}

			virtual tasg::EResolveResult Resolve(const std::string& target_name, const std::string& owner_name, tasg::SProgram& out_nested)
			{
				UNREFERENCED_PARAMETER(owner_name);
				LogPending();
				const int target_index = m_owner.FindScriptByName(target_name.c_str());
				if (target_index < 0)
					return tasg::eNotFound;
				if (m_owner.m_sources[target_index].type != eScriptExtended)
					return tasg::eNotExtended;
				STASProgram nested_program;
				m_owner.CompileSource(target_index, m_stack, nested_program);
				out_nested = to_grammar(nested_program);
				return tasg::eResolved;
			}

			void LogPending()
			{
				for (; m_logged < m_diagnostics.size(); ++m_logged) {
					if (m_owner.m_log_compile_diagnostics)
						Msg("%s %s", TAS_LOG_PREFIX, m_diagnostics[m_logged].text.c_str());
				}
			}

		private:
			CTASReplayer& m_owner;
			xr_vector<int>& m_stack;
			std::vector<tasg::SDiagnostic>& m_diagnostics;
			size_t m_logged;
		};

		// Compiles an event text with the script grammar into an engine program. The diagnostics
		// are logged while scripts are reloaded and while an inline text is compiled.
		bool CompileText(const xr_string& source_text, LPCSTR owner_name, xr_vector<int>& stack, STASProgram& out_program,
			std::vector<int>* out_cell_token = 0, std::vector<tasg::STokenInfo>* out_tokens = 0)
		{
			std::vector<tasg::SDiagnostic> diagnostics;
			CRunResolver resolver(*this, stack, diagnostics);
			tasg::SProgram program;
			tasg::CompileTokens(to_std(source_text), owner_name, &resolver, program, out_cell_token, out_tokens, &diagnostics);
			resolver.LogPending();
			out_program = to_engine(program);
			return true;
		}

		static STASProgram to_engine(const tasg::SProgram& program)
		{
			STASProgram result;
			result.cells.reserve(program.cells.size());
			for (u32 i = 0; i < program.cells.size(); ++i) {
				STASCell cell;
				cell.opcode = program.cells[i].opcode;
				cell.value = program.cells[i].value;
				result.cells.push_back(cell);
			}
			for (u32 i = 0; i < program.console_commands.size(); ++i)
				result.console_commands.push_back(xr_string(program.console_commands[i].c_str(), program.console_commands[i].size()));
			for (u32 i = 0; i < program.zones.size(); ++i)
				result.zones.push_back(::to_engine(program.zones[i]));
			return result;
		}

		static tasg::SProgram to_grammar(const STASProgram& program)
		{
			tasg::SProgram result;
			result.cells.reserve(program.cells.size());
			for (u32 i = 0; i < program.cells.size(); ++i) {
				tasg::SCell cell;
				cell.opcode = program.cells[i].opcode;
				cell.value = program.cells[i].value;
				result.cells.push_back(cell);
			}
			for (u32 i = 0; i < program.console_commands.size(); ++i)
				result.console_commands.push_back(to_std(program.console_commands[i]));
			for (u32 i = 0; i < program.zones.size(); ++i)
				result.zones.push_back(::to_grammar(program.zones[i]));
			return result;
		}

		void AppendProgram(STASProgram& destination, const STASProgram& source)
		{
			tasg::SProgram program = to_grammar(destination);
			tasg::AppendProgram(program, to_grammar(source));
			destination = to_engine(program);
		}

		void RunCompiledSource(int source_index)
		{
			STASProgram program;
			xr_vector<int> stack;
			if (!CompileSource(source_index, stack, program) || program.empty()) {
				Msg("%s script '%s' failed to compile or is empty", TAS_LOG_PREFIX, m_sources[source_index].file_name.c_str());
				return;
			}
			StartProgram(program, m_sources[source_index].file_name.c_str());
		}

		// Parses and compiles one script file the way a reload does and writes what came out as
		// $logs$\tas_dump_<name>.txt (tasg::FormatDump). The program of an accepted file is the
		// one the reload compiled, so run() includes and run() cycles come out as a replay sees
		// them. $logs$\tas_dump_<name>.tokens.txt (tasg::FormatTokenDump) holds the tokens of a
		// fresh compile of the file against the reloaded scripts and the token of every cell;
		// its diagnostics are not logged. Only a file in a run() cycle compiles differently
		// fresh than in the reload.
	public:
		void Dump(LPCSTR requested_name)
		{
			EnsureScriptsLoaded();
			xr_string name = lower_copy(strip_quotes(requested_name ? requested_name : ""));
			if (ends_with_no_case(name, ".ltx"))
				name = strip_extension(name);
			if (name.empty()) {
				Msg("%s usage: tas_replayer_dump <file>", TAS_LOG_PREFIX);
				return;
			}
			const xr_string file_name = name + ".ltx";

			// The file in use for the name: the collected script, else the file of the application-data
			// root, else that of the config root.
			const int library_index = FindScriptByName(name);
			const xr_string path = library_index >= 0 ? m_sources[library_index].path : LibraryFilePath(file_name);
			STASScriptSource source;
			tasg::SParsedFile file;
			const bool accepted = ParseScriptFile(file_name, path, source, &file);
			STASProgram program;
			std::vector<int> cell_token;
			std::vector<tasg::STokenInfo> tokens;
			if (accepted) {
				xr_vector<int> stack;
				const int source_index = FindScriptByName(name);
				if (source_index >= 0)
					CompileSource(source_index, stack, program);
				else
					CompileText(source.source, source.file_name.c_str(), stack, program);

				STASProgram fresh_program;
				xr_vector<int> fresh_stack;
				if (source_index >= 0)
					fresh_stack.push_back(source_index);
				CompileText(source.source, source.file_name.c_str(), fresh_stack, fresh_program, &cell_token, &tokens);
			}

			const tasg::SProgram dumped = to_grammar(program);
			WriteDumpFile(name, "", tasg::FormatDump(to_std(file_name), file, accepted ? &dumped : 0));
			WriteDumpFile(name, ".tokens", tasg::FormatTokenDump(tokens, cell_token));
			Msg("%s dump %s accepted=%d cells=%u", TAS_LOG_PREFIX, name.c_str(), accepted ? 1 : 0, (u32)program.cells.size());
			FlushLog();
		}

	private:
		void WriteDumpFile(const xr_string& name, LPCSTR suffix, const std::string& text)
		{
			xr_string dump_name = "tas_dump_" + name + suffix + ".txt";
			for (xr_string::size_type i = 0; i < dump_name.size(); ++i) {
				if (dump_name[i] == '\\' || dump_name[i] == '/')
					dump_name[i] = '_';
			}
			string_path dump_path;
			FS.update_path(dump_path, "$logs$", dump_name.c_str());
			FILE* output = fopen(dump_path, "wb");
			if (!output) {
				Msg("%s cannot write '%s'", TAS_LOG_PREFIX, dump_path);
				return;
			}
			fwrite(text.data(), 1, text.size(), output);
			fclose(output);
		}

		void StartProgram(const STASProgram& program, LPCSTR program_name, bool allow_recent_load_stage = false, bool by_editor = false)
		{
			if (!g_tas_replayer)
				return;
			Stop(true, false);
			if (program.empty()) {
				Msg("%s script '%s' is empty", TAS_LOG_PREFIX, program_name ? program_name : "<unnamed>");
				return;
			}
			RecordStrafebotValues();
			m_active_program = program;
			m_run.started_by_editor = by_editor;
			SRMDemoNoteFeature(SRMD_FEATURE_REPLAYER, program_name);	// a demo says that the replayer ran (srm demos, R7)
			s_tas_program_t0 = g_tas_tick;
			s_tas_hit_stored = 0;
			s_tas_hit_count = 0;
			m_run.running = true;
			m_run.ip = 0;
			m_run.wait_kind = eWaitNone;
			m_run.wait_target_step = 0;
			m_run.wait_target_time_sec = 0.f;
			m_run.wait_target_ms = 0;
			m_run.wait_target_ui_frame = 0;
			m_run.wait_ms_ui_domain = false;
			m_run.wait_base_valid = false;
			m_run.legacy_warned = false;
			m_run.waitph_rounding_warned = false;
			m_run.wait_zone_index = -1;
			m_run.wait_zone_has_last_position = false;
			ResetLiftState();
			m_lift_lockstep_warned = false;
			m_run.program_recent_load_stage = m_run.last_completed_load_stage;
			m_run.program_recent_load_stage_available = allow_recent_load_stage && (m_run.last_completed_load_stage > 0);
			m_run.autosprint_enabled = false;
			m_run.yaw_speed_override = false;
			m_run.pitch_speed_override = false;
			m_run.yaw_speed_deg = 0.f;
			m_run.pitch_speed_deg = 0.f;
			m_run.last_look_update_step = m_runtime_physics_step;
			m_run.last_look_update_time_ms = m_runtime_time_global;
			ResetLookAnchors();
			m_run.last_autosprint_step = 0;
			m_run.last_autosprint_tick = 0;
			ResetHoldBooleans();
			if (!(m_session_active && by_editor))
				Msg("%s running '%s' (%u opcodes)", TAS_LOG_PREFIX, program_name ? program_name : "<unnamed>", m_active_program.cells.size());
			if (!m_session_active) {
				if (g_tas_lockstep_auto && g_tas_lockstep == 0) {
					m_lockstep_before_script = 0;
					g_tas_lockstep = 1;
					m_lockstep_set_by_script = true;
				}
				else
					m_lockstep_set_by_script = false;
			}
			if (g_pGameLevel)
				g_pGameLevel->tas_reset_physics_phase();
			m_run.wait_base_valid = false;
			m_run.step_pos_count = 0;
			if (!m_session_active)
				g_tas_block_real_input = g_tas_block_real_input_cfg;
			// Every fresh start owns the level and asks the changers the actor already stands in again (S2).
			SetOwnsLevel(true);
			if (g_pGameLevel)
				g_pGameLevel->tas_level_changers_due_now(!(m_session_active && m_run.started_by_editor));
			g_tas_cursor_written = FALSE;
			UiIsolationReset();
		}

		// tas_replayer_ui_isolation (plan 2026-12-03-tas-loot-live-vs-true, D2): a program that starts, or runs across a load,
		// under lockstep meets the windows in the fresh-process UI state: cursor at UI 512,384, no hover, no press time,
		// buttons normal, no capturer (the game module's CLevel::tas_ui_isolation_reset). The game module does it before the
		// program's first window or cursor input (at once when a level dialog is open, else when one opens or the cursor is
		// written), so a program that never uses a window leaves the hand-play cursor alone. A frozen world of the editor has
		// its own (TasFrozenWindows.cpp). With the switch 0 nothing happens: today's true run.
		void UiIsolationReset()
		{
			// Called at every start and load crossing with a level: the game module checks the switch and the predicate
			// itself and drops a reset still armed from an earlier program (switch 0: no other effect).
			if (g_pGameLevel)
				g_pGameLevel->tas_ui_isolation_reset();
		}

		// The run state of the lift tokens (design 2026-11-21-tas-elevator, 3.4).
		void ResetLiftState()
		{
			m_run.wait_value = 0.f;
			m_run.lift_base_y = 0.f;
			m_run.lift_key = 0;
			m_run.lift_has_floor = false;
			m_run.lift_floor = 0.f;
			m_run.lift_has_cap = false;
			m_run.lift_cap = 0.f;
			m_run.lift_has_final = false;
			m_run.lift_final = 0.f;
			m_run.lift_target = 0.f;
			m_run.lift_v_plan = 0.f;
			m_run.lift_pred_valid = false;
			m_run.lift_pred_s = 0.f;
			m_run.lift_lost = false;
			m_run.lift_wait_ticks = 0;
			m_run.lift_has_ceiling = false;
			m_run.lift_ceiling = 0.f;
			m_run.lift_lazy = false;
			m_run.lift_fast_lead = -1;
			m_run.lift_fast_fail = 0;
			m_run.lift_on = false;
			m_run.lift_prev_valid = false;
			m_run.lift_prev_vy = 0.f;
			m_run.lift_prev_health = 0.f;
			m_run.lift_turn_key = 0;
			m_run.lift_turn_target = 0.f;
			m_run.lift_turn_ticks = 0;
			m_run.lift_turn_keys_held = 0;
			m_run.lift_turn_torso = 0.f;
		}

		void ResetHoldBooleans()
		{
			m_run.hold_crouch = false;
			m_run.hold_moveleft = false;
			m_run.hold_moveright = false;
			m_run.hold_forward = false;
			m_run.hold_back = false;
			m_run.hold_walk = false;
			m_run.hold_left = false;
			m_run.hold_right = false;
			m_run.hold_up = false;
			m_run.hold_down = false;
			m_run.hold_leanleft = false;
			m_run.hold_leanright = false;
			m_run.hold_fire = false;
			m_run.hold_zoom = false;
			m_run.hold_jump = false;
		}

		void ReleaseAllHeldStates()
		{
			SetHoldState(opHoldCrouch, false, true);
			SetHoldState(opHoldMoveLeft, false, true);
			SetHoldState(opHoldMoveRight, false, true);
			SetHoldState(opHoldForward, false, true);
			SetHoldState(opHoldBack, false, true);
			SetHoldState(opHoldWalk, false, true);
			SetHoldState(opHoldLeft, false, true);
			SetHoldState(opHoldRight, false, true);
			SetHoldState(opHoldUp, false, true);
			SetHoldState(opHoldDown, false, true);
			SetHoldState(opHoldLeanLeft, false, true);
			SetHoldState(opHoldLeanRight, false, true);
			SetHoldState(opHoldFire, false, true);
			SetHoldState(opHoldZoom, false, true);
			SetHoldState(opHoldJump, false, true);
			m_run.autosprint_enabled = false;
			ResetHoldBooleans();
		}

		void ProcessPulseReleases(bool physics_domain)
		{
			for (xr_vector<STASPulseRelease>::iterator it = m_run.pending_releases.begin(); it != m_run.pending_releases.end();) {
				if (it->use_physics_clock != physics_domain) {
					++it;
					continue;
				}

				if (CurrentPulseClock(physics_domain) >= it->release_tick) {
					if (it->kind == ePulseAction)
						process_action_release((EGameActions)it->code);
					else
						dispatch_mouse_release(it->code);
					it = m_run.pending_releases.erase(it);
				}
				else {
					++it;
				}
			}
		}

		void ProcessPulseReleasesLockstep(bool advancing)
		{
			const u64 clock = advancing ? m_run.tick : m_run.ui_frame;
			for (xr_vector<STASPulseRelease>::iterator it = m_run.pending_releases.begin(); it != m_run.pending_releases.end();) {
				const bool release = (it->use_physics_clock == advancing)
					? (clock >= it->release_tick)
					: (Device.dwFrame > it->frame);
				if (release) {
					if (it->kind == ePulseAction)
						process_action_release((EGameActions)it->code);
					else
						dispatch_mouse_release(it->code);
					it = m_run.pending_releases.erase(it);
				}
				else {
					++it;
				}
			}
		}

		void SchedulePulseReleaseAction(EGameActions action)
		{
			bool use_physics_clock;
			u64 release_tick;
			if (m_run.lockstep_active) {
				use_physics_clock = !ui_wait_domain();
				release_tick = (use_physics_clock ? m_run.tick : m_run.ui_frame) + 1;
			}
			else {
				use_physics_clock = m_runtime_has_physics_step && !Device.Paused() && !(get_main_menu() && get_main_menu()->IsActive());
				release_tick = CurrentPulseClock(use_physics_clock) + 1;
			}
			for (u32 i = 0; i < m_run.pending_releases.size(); ++i) {
				if (m_run.pending_releases[i].kind == ePulseAction && m_run.pending_releases[i].code == (int)action) {
					m_run.pending_releases[i].release_tick = release_tick;
					m_run.pending_releases[i].use_physics_clock = use_physics_clock;
					m_run.pending_releases[i].frame = Device.dwFrame;
					return;
				}
			}
			STASPulseRelease release;
			release.kind = ePulseAction;
			release.code = (int)action;
			release.release_tick = release_tick;
			release.use_physics_clock = use_physics_clock;
			release.frame = Device.dwFrame;
			m_run.pending_releases.push_back(release);
		}

		void SchedulePulseReleaseMouse(int button)
		{
			bool use_physics_clock;
			u64 release_tick;
			if (m_run.lockstep_active) {
				use_physics_clock = !ui_wait_domain();
				release_tick = (use_physics_clock ? m_run.tick : m_run.ui_frame) + 1;
			}
			else {
				use_physics_clock = m_runtime_has_physics_step && !Device.Paused() && !(get_main_menu() && get_main_menu()->IsActive());
				release_tick = CurrentPulseClock(use_physics_clock) + 1;
			}
			for (u32 i = 0; i < m_run.pending_releases.size(); ++i) {
				if (m_run.pending_releases[i].kind == ePulseMouse && m_run.pending_releases[i].code == button) {
					m_run.pending_releases[i].release_tick = release_tick;
					m_run.pending_releases[i].use_physics_clock = use_physics_clock;
					m_run.pending_releases[i].frame = Device.dwFrame;
					return;
				}
			}
			STASPulseRelease release;
			release.kind = ePulseMouse;
			release.code = button;
			release.release_tick = release_tick;
			release.use_physics_clock = use_physics_clock;
			release.frame = Device.dwFrame;
			m_run.pending_releases.push_back(release);
		}

		void ApplyHeldState()
		{
			if (m_run.hold_crouch) process_action_hold(kCROUCH);
			if (m_run.hold_moveleft) process_action_hold(kL_STRAFE);
			if (m_run.hold_moveright) process_action_hold(kR_STRAFE);
			if (m_run.hold_forward) process_action_hold(kFWD);
			if (m_run.hold_back) process_action_hold(kBACK);
			if (m_run.hold_walk) process_action_hold(kACCEL);
			if (m_run.hold_leanleft) process_action_hold(kL_LOOKOUT);
			if (m_run.hold_leanright) process_action_hold(kR_LOOKOUT);
			if (m_run.hold_jump) process_action_hold(kJUMP);
			ApplyLookHold();
		}

		void ApplyLookHold()
		{
			CEntityAlive* actor = m_runtime_actor;
			if (!actor)
				return;
			if (Device.Paused())
				return;

			// Camera yaw decreases when turning left and increases when turning right (CCameraFirstEye::Move, kLEFT/kRIGHT), so left is -1.
			const int yaw_direction = m_run.hold_left ? -1 : (m_run.hold_right ? 1 : 0);
			if (yaw_direction) {
				if (m_run.yaw_speed_override) {
					EnsureYawAnchor(actor, yaw_direction);
					const float elapsed = m_run.lockstep_active
						? float(m_run.logical_ms - m_run.yaw_anchor_ms) * 0.001f
						: _max(0.f, m_runtime_time_global_sec - m_run.yaw_anchor_time_sec);
					const float yaw = angle_normalize_signed(m_run.yaw_anchor_angle + float(yaw_direction) * float_to_radians(m_run.yaw_anchor_speed_deg) * elapsed);
					actor->set_camera_yaw(yaw);
				}
				else {
					ResetYawAnchor();
					process_action_hold(m_run.hold_left ? kLEFT : kRIGHT);
				}
			}
			else {
				ResetYawAnchor();
			}

			const int pitch_direction = m_run.hold_up ? 1 : (m_run.hold_down ? -1 : 0);
			if (pitch_direction) {
				if (m_run.pitch_speed_override) {
					EnsurePitchAnchor(actor, pitch_direction);
					const float elapsed = m_run.lockstep_active
						? float(m_run.logical_ms - m_run.pitch_anchor_ms) * 0.001f
						: _max(0.f, m_runtime_time_global_sec - m_run.pitch_anchor_time_sec);
					const float pitch = angle_normalize_signed(m_run.pitch_anchor_angle + float(pitch_direction) * float_to_radians(m_run.pitch_anchor_speed_deg) * elapsed);
					actor->set_camera_pitch(pitch);
				}
				else {
					ResetPitchAnchor();
					process_action_hold(m_run.hold_up ? kUP : kDOWN);
				}
			}
			else {
				ResetPitchAnchor();
			}
		}

		void ProcessAutoSprint()
		{
			if (!m_run.autosprint_enabled)
				return;
			if (m_run.lockstep_active) {
				if (m_run.last_autosprint_tick == m_run.tick)
					return;
				m_run.last_autosprint_tick = m_run.tick;
			}
			else if (m_runtime_has_physics_step) {
				if (m_run.last_autosprint_step == m_runtime_physics_step)
					return;
				m_run.last_autosprint_step = m_runtime_physics_step;
			}
			CEntityAlive* actor = m_runtime_actor;
			if (!actor || Device.Paused())
				return;
			const u32 wishful = actor->get_mstate_wishful();
			const bool tas_move_requested = m_run.hold_forward || m_run.hold_moveleft || m_run.hold_moveright;
			const bool move_requested = tas_move_requested || !!(wishful & (ACTOR_DEFS::mcFwd | ACTOR_DEFS::mcLStrafe | ACTOR_DEFS::mcRStrafe));
			const bool sprint_active = !!(actor->get_mstate_wishful() & ACTOR_DEFS::mcSprint);
			if (move_requested && !sprint_active) {
				process_action_press(kSPRINT_TOGGLE);
				SchedulePulseReleaseAction(kSPRINT_TOGGLE);
			}
		}

		void TryPulseAutosprintNow()
		{
			if (!m_run.autosprint_enabled)
				return;

			CEntityAlive* actor = m_runtime_actor;
			if (!actor || Device.Paused())
				return;

			const u32 wishful = actor->get_mstate_wishful();
			const bool tas_move_requested = m_run.hold_forward || m_run.hold_moveleft || m_run.hold_moveright;
			const bool move_requested = tas_move_requested || !!(wishful & (ACTOR_DEFS::mcFwd | ACTOR_DEFS::mcLStrafe | ACTOR_DEFS::mcRStrafe));
			const bool sprint_active = !!(wishful & ACTOR_DEFS::mcSprint);
			if (!move_requested || sprint_active)
				return;

			process_action_press(kSPRINT_TOGGLE);
			SchedulePulseReleaseAction(kSPRINT_TOGGLE);
			if (m_runtime_has_physics_step)
				m_run.last_autosprint_step = m_runtime_physics_step;
		}

		// --- The script types level_hardreload and level_reload (plan 2026-11-27-tas-level-reload-types) ---

		void ClearIssuedReload()
		{
			m_reload_issued.kind = tasreload::eKindNone;
			m_reload_issued.in_place = false;
			m_reload_issued.hard_done = 0;
			m_reload_issued.serial = 0;
			m_reload_issued.name.clear();
			m_reload_issued.level_key.clear();
			m_reload_issued.script.clear();
		}

		// Plan 2026-11-30-level-reload-timing, R2: no armed soft reload and no failed mark.
		void ClearArmedReload()
		{
			m_reload_armed.armed = false;
			m_reload_armed.failed = false;
			m_reload_armed.with_plain = false;
			m_reload_armed.level_key.clear();
			m_reload_armed.script.clear();
		}

		// S (1.4): the save the level was last loaded from, the server options up to their first '/', lower case.
		static void LoadedFromHere(char (&out)[260])
		{
			out[0] = 0;
			if (!is_level_ready())
				return;
			const CLevel* level = static_cast<const CLevel*>(g_pGameLevel);
			tasreload::LoadedFromOptions(out, level->m_caServerOptions.c_str());
		}

		// The one reload of a start (tasreload::Choose) with the entry certificates of the matched kinds (1.2, 1.4).
		tasreload::SChoice ChooseReload(bool hard, bool soft, const xr_string& current_level, tasreload::SSaveRecord& out_last, char (&out_loaded)[260])
		{
			TASSaveTrackLast(out_last);
			LoadedFromHere(out_loaded);
			tasreload::SFileStamp now;
			TASSaveTrackStamp(out_last.name, now);
			const int hard_code = hard ? tasreload::Certify(tasreload::eKindHard, out_last, out_loaded, current_level.c_str(), now) : (int)tasreload::eCertified;
			const int soft_code = soft ? tasreload::Certify(tasreload::eKindSoft, out_last, out_loaded, current_level.c_str(), now) : (int)tasreload::eCertified;
			return tasreload::Choose(hard, hard_code, soft, soft_code);
		}

		// The bytes of a file, read as ReadScriptFile reads them; false when it cannot be opened.
		static bool ReadFileBytes(const xr_string& path, std::string& out)
		{
			std::ifstream input(path.c_str(), std::ios::binary);
			if (!input.is_open())
				return false;
			std::ostringstream bytes;
			bytes << input.rdbuf();
			out = bytes.str();
			return true;
		}

		// Whether the bytes hold the word "reload" in any letter case. A file without it cannot be a level_hardreload or level_reload
		// script (the grammar compares script_type without case): the prefilter of EnsureReloadHeaders.
		static bool MentionsReload(const std::string& bytes)
		{
			static const char word[] = "reload";
			const size_t n = bytes.size();
			for (size_t i = 0; i + 6 <= n; ++i) {
				size_t k = 0;
				for (; k < 6; ++k) {
					char c = bytes[i + k];
					if (c >= 'A' && c <= 'Z')
						c = char(c - 'A' + 'a');
					if (c != word[k])
						break;
				}
				if (k == 6)
					return true;
			}
			return false;
		}

		// Whether the listed file is an accepted script (any type), as CollectLibrary takes it; keeps it in m_reload_headers when it
		// is an autostart level script with a reload type. need_accepted: the caller uses the answer (an application-data file that
		// may replace the config file of its key); otherwise a file without the word "reload" is not parsed and gives false.
		// Reads the file only: no log.
		bool AddReloadHeader(const STASListedScript& listed, bool need_accepted)
		{
			std::string bytes;
			if (!ReadFileBytes(listed.path, bytes))
				return false;
			const bool candidate = MentionsReload(bytes);
			if (!candidate && !need_accepted)
				return false;
			tasg::SParsedFile file;
			tasg::ParseScriptText(bytes, to_std(lower_copy(strip_extension(listed.relative))), file);
			if (!file.accepted)
				return false;
			if (strip_extension(listed.relative).size() > TAS_SCRIPT_KEY_MAX)
				return false;
			if (candidate && file.header.type == tasg::eScriptLevel && file.header.reload != tasg::eReloadNone && file.header.autostart) {
				SReloadHeader header;
				header.level_key = file.header.level_key.c_str();
				header.has_start_zone = file.header.has_start_zone;
				header.start_zone = ::to_engine(file.header.start_zone);
				header.reload = (int)file.header.reload;
				m_reload_headers.push_back(header);
			}
			return true;
		}

		// Ruling L4: the reload-type level scripts of the library from their headers, read once per load while the library is
		// not loaded yet. The file of a key is the one CollectLibrary takes (an accepted application-data file replaces the
		// config file of its key). No FS rescan, no log, no compile; files without the word "reload" are not parsed, except an
		// application-data file that has a config file of the same key (its acceptance decides which of the two counts).
		void EnsureReloadHeaders()
		{
			if (m_reload_headers_serial == m_load_serial)
				return;
			m_reload_headers_serial = m_load_serial;
			m_reload_headers.clear();
			xr_vector<STASListedScript> config_files;
			xr_vector<STASListedScript> appdata_files;
			ListScriptFiles(ConfigScriptRoot(), "", "", config_files);
			ListScriptFiles(AppDataScriptRoot(), "", "", appdata_files);
			xr_vector<bool> appdata_used;
			appdata_used.assign(appdata_files.size(), false);
			for (u32 i = 0; i < config_files.size(); ++i) {
				const xr_string key = strip_extension(config_files[i].relative);
				int match = -1;
				for (u32 j = 0; j < appdata_files.size(); ++j) {
					if (!appdata_used[j] && !xr_strcmp(strip_extension(appdata_files[j].relative).c_str(), key.c_str())) {
						match = (int)j;
						break;
					}
				}
				if (match >= 0) {
					appdata_used[match] = true;
					if (AddReloadHeader(appdata_files[match], true))
						continue;
				}
				AddReloadHeader(config_files[i], false);
			}
			for (u32 j = 0; j < appdata_files.size(); ++j) {
				if (!appdata_used[j])
					AddReloadHeader(appdata_files[j], false);
			}
		}

		// Ruling L4: the reload kind due at this decision (a matching autostart reload-type level script whose entry certificate
		// holds), from the headers alone. Loads no library, logs nothing, changes no member but the header cache. eKindNone when no
		// reload-type script matches here: every decision is then as before.
		int ReloadDueHere(const xr_string& current_level, const Fvector& actor_position)
		{
			if (m_session_active || !g_tas_replayer_level_scripts)
				return tasreload::eKindNone;
			bool hard = false, soft = false;
			if (m_scripts_loaded) {
				for (u32 i = 0; i < m_sources.size(); ++i) {
					const STASScriptSource& s = m_sources[i];
					if (s.reload == tasreload::eKindNone || s.type != eScriptLevel || !s.autostart || !s.has_start_zone)
						continue;
					if (xr_strcmp(s.level_key.c_str(), current_level.c_str()) || !ContainsZonePoint(s.start_zone, actor_position))
						continue;
					hard = hard || s.reload == tasreload::eKindHard;
					soft = soft || s.reload == tasreload::eKindSoft;
				}
			} else {
				EnsureReloadHeaders();
				for (u32 i = 0; i < m_reload_headers.size(); ++i) {
					const SReloadHeader& s = m_reload_headers[i];
					if (!s.has_start_zone || xr_strcmp(s.level_key.c_str(), current_level.c_str()) || !ContainsZonePoint(s.start_zone, actor_position))
						continue;
					hard = hard || s.reload == tasreload::eKindHard;
					soft = soft || s.reload == tasreload::eKindSoft;
				}
			}
			if (!hard && !soft)
				return tasreload::eKindNone;
			tasreload::SSaveRecord last;
			char loaded[260];
			return ChooseReload(hard, soft, current_level, last, loaded).kind;
		}

		// 1.5: the hard reload of the entry save S. False (L4 logged) when quickhardload refused.
		// ---- start check (plan 2026-12-03-tas-loot-live-vs-true, W2, W3); read-only but for the save copy of W3 ----

		// The name of a script in the start check's lines and in the copy's name: its library key without folder, lower case.
		static std::string StartCheckName(const xr_string& file_name)
		{
			std::string key = to_std(lower_copy(strip_extension(file_name)));
			const std::string::size_type slash = key.find_last_of("\\/");
			return slash == std::string::npos ? key : key.substr(slash + 1);
		}

		const STASScriptSource* FindSourceByFile(const xr_string& file_name) const
		{
			for (u32 i = 0; i < m_sources.size(); ++i)
				if (!xr_strcmp(m_sources[i].file_name.c_str(), file_name.c_str()))
					return &m_sources[i];
			return 0;
		}

		// Deletes a tas_startworld_<script>.sav that no start check kept, and forgets the reload.
		void ReleaseStartWorldCopy()
		{
			if (!m_startcheck_reload.copy_path.empty())
				DeleteFileA(m_startcheck_reload.copy_path.c_str());
			m_startcheck_reload = SStartCheckReload();
		}

		// W3: in the load-gap frame of an in-place hard reload whose script has start keys, the quicksave just written
		// (<user>_quicksave.sav, save_name without ".sav") is copied to tas_startworld_<script>.sav (.sav only; the picture is
		// not written yet). The reloaded world's start check keeps it on a difference and deletes it otherwise.
		void StartWorldCopy(const xr_string& script, const xr_string& level_key, const char* save_name)
		{
			ReleaseStartWorldCopy();
			if (!g_tas_replayer_startcheck)
				return;
			const STASScriptSource* source = FindSourceByFile(script);
			if (!source || tasstart::Value(source->editor_values, "start_world").empty())
				return;
			m_startcheck_reload.script = script;
			m_startcheck_reload.level_key = level_key;
			string_path relative, from, to;
			strconcat(relative, save_name, ".sav");
			FS.update_path(from, "$game_saves$", relative);
			const std::string copy = "tas_startworld_" + StartCheckName(script) + ".sav";
			FS.update_path(to, "$game_saves$", copy.c_str());
			if (!CopyFileA(from, to, FALSE)) {
				Msg("%s start check '%s': the in-place save could not be copied to %s (error %u)", TAS_LOG_PREFIX,
					StartCheckName(script).c_str(), copy.c_str(), (u32)GetLastError());
				return;
			}
			m_startcheck_reload.remedy = tasstart::eRemedyAdopt;
			m_startcheck_reload.copy_path = to;
		}

		// W2: at the autostart decision, before StartProgram, outside an editor session. Armed only when exactly one level script
		// matched and starts here (an appended default script is allowed). Objects are looked up by name through the game module
		// (IGame_Level::tas_start_world_read). Prints the check's lines, sets the HUD line on a difference; then keeps or deletes the
		// in-place save copy (W3). With level_starts FALSE it only releases the copy.
		void RunStartCheck(const xr_vector<u32>& matched, bool level_starts, const xr_string& current_level)
		{
			const SStartCheckReload pending = m_startcheck_reload;
			bool keep = false;
			if (g_tas_replayer_startcheck && level_starts && !matched.empty()) {
				tasstart::SResult result;
				std::string name;
				if (matched.size() > 1) {
					std::vector<std::string> names;
					for (u32 i = 0; i < matched.size(); ++i)
						names.push_back(to_std(m_sources[matched[i]].file_name));
					tasstart::NotCheckedMatched(names, result);
				} else {
					const STASScriptSource& source = m_sources[matched[0]];
					name = StartCheckName(source.file_name);
					tasg::SProgram compiled;
					std::vector<tasg::STokenInfo> tokens;
					tasg::CompileTokens(to_std(source.source), to_std(source.file_name), 0, compiled, 0, &tokens, 0);
					std::vector<std::string> texts;
					for (size_t i = 0; i < tokens.size(); ++i)
						texts.push_back(tokens[i].text);
					tasstart::SStored stored;
					if (tasstart::Prepare(name, source.editor_values, tasstart::TokenHash(texts), stored, result)) {
						std::vector<const char*> names;
						for (size_t i = 0; i < stored.objects.size(); ++i)
							names.push_back(stored.objects[i].name.c_str());
						std::vector<STASStartObject> objects(stored.objects.size());
						STASStartActor actor;
						ZeroMemory(&actor, sizeof(actor));
						char env[TAS_START_ENV_SIZE];
						env[0] = 0;
						if (!g_pGameLevel || !g_pGameLevel->tas_start_world_read(names.empty() ? 0 : &names[0], (unsigned)names.size(),
							objects.empty() ? 0 : &objects[0], actor, env, sizeof(env))) {
							result = tasstart::SResult();
							result.verdict = tasstart::eVerdictNotChecked;
							tasstart::add(result, "start check: not checked, the game gave no reading of '" + name + "'", false);
						} else {
							const bool plain = source.reload == tasreload::eKindNone;
							const bool same = !pending.script.empty() && !xr_strcmp(pending.script.c_str(), source.file_name.c_str())
								&& !xr_strcmp(pending.level_key.c_str(), current_level.c_str());
							const tasstart::ERemedy remedy = plain || !same ? tasstart::eRemedyNone : (tasstart::ERemedy)pending.remedy;
							const std::string run_env = tasstart::WithLockstep(env, m_lockstep_set_by_script ? m_lockstep_before_script : g_tas_lockstep);
							tasstart::Compare(name, plain, stored, objects, actor, run_env, remedy, to_std(current_level), result);
							keep = result.verdict == tasstart::eVerdictDiffers && remedy == tasstart::eRemedyAdopt;
							// With the event log on: every object's reading beside the stored values (the S table of the tests).
							if (g_tas_event_tick_cb)
								for (size_t i = 0; i < objects.size(); ++i)
									Msg("%s start check object %s cls=%s found=%d pose=%s shell=%s editor_pose=%s editor_shell=%s", TAS_LOG_PREFIX,
										stored.objects[i].name.c_str(), objects[i].cls[0] ? objects[i].cls : "-", objects[i].found ? 1 : 0,
										tased::StartHex(objects[i].has_pose, objects[i].pose).c_str(), tased::StartHex(objects[i].has_shell, objects[i].shell).c_str(),
										tased::StartHex(stored.objects[i].has_pose, stored.objects[i].pose).c_str(),
										tased::StartHex(stored.objects[i].has_shell, stored.objects[i].shell).c_str());
						}
					}
				}
				for (size_t i = 0; i < result.lines.size(); ++i) {
					if (result.lines[i].red)
						Msg("%s", result.lines[i].text.c_str());
					else
						Msg("%s %s", TAS_LOG_PREFIX, result.lines[i].text.c_str());
				}
				if (!result.hud.empty()) {
					s_tas_startcheck_hud = result.hud.c_str();
					s_tas_startcheck_hud_until = GetTickCount() + 10000;
					if (g_tas_event_tick_cb)		// the tests read the HUD line from the log (event log on)
						Msg("%s start check hud: %s", TAS_LOG_PREFIX, result.hud.c_str());
				}
				FlushLog();
			}
			if (keep)
				m_startcheck_reload = SStartCheckReload();     // the copy stays on the disk
			else
				ReleaseStartWorldCopy();
		}

		// ---- run check (plan 2026-12-03-tas-loot-live-vs-true, R); read-only: lines, the HUD line, nothing else ----

		static void PrintRunCheck(const tased::SRunResult& result)
		{
			if (result.line.empty())
				return;
			if (result.red)
				Msg("%s", result.line.c_str());
			else
				Msg("%s %s", TAS_LOG_PREFIX, result.line.c_str());
			if (!result.hud.empty()) {
				s_tas_startcheck_hud = result.hud.c_str();
				s_tas_startcheck_hud_until = GetTickCount() + 10000;
				if (g_tas_event_tick_cb)		// the tests read the HUD line from the log (event log on)
					Msg("%s run check hud: %s", TAS_LOG_PREFIX, result.hud.c_str());
			}
			FlushLog();
		}

		// At the autostart decision, beside the start check and with its arm rule: exactly one matched level script starts
		// here (an appended default script does not count). Reads run_hash, run_extra, run_blocks and the script's token
		// hash; prints the "no keys", "no finish" and "not checked" lines at once. The program is hashed only once
		// ArmRunCheck sees it run. level_cells: the level script's program cell count before a default script was appended;
		// the verdict is taken when those cells are done (RunCheckAtLevelEnd) or at the program's finish.
		void PrepareRunCheck(const xr_vector<u32>& matched, bool level_starts, u32 level_cells)
		{
			m_runcheck.prepared = false;
			if (!g_tas_replayer_runcheck || !level_starts || matched.empty())
				return;
			tased::SRunResult result;
			if (matched.size() > 1) {
				std::vector<std::string> names;
				for (u32 i = 0; i < matched.size(); ++i)
					names.push_back(to_std(m_sources[matched[i]].file_name));
				tased::RunNotCheckedMatched(names, result);
				PrintRunCheck(result);
				return;
			}
			const STASScriptSource& source = m_sources[matched[0]];
			const std::string name = StartCheckName(source.file_name);
			if (tased::RunNoFinish(name, tasstart::Value(source.editor_values, "run_hash"), tasstart::Value(source.editor_values, "start_world"), result)) {
				PrintRunCheck(result);
				return;
			}
			tasg::SProgram compiled;
			std::vector<tasg::STokenInfo> tokens;
			tasg::CompileTokens(to_std(source.source), to_std(source.file_name), 0, compiled, 0, &tokens, 0);
			std::vector<std::string> texts;
			for (size_t i = 0; i < tokens.size(); ++i)
				texts.push_back(tokens[i].text);
			tased::SRunStored stored;
			if (!tased::RunPrepare(name, tasstart::Value(source.editor_values, "run_hash"), tasstart::Value(source.editor_values, "run_extra"),
					tasstart::Value(source.editor_values, "run_blocks"), tasstart::TokenHash(texts), stored, result)) {
				PrintRunCheck(result);
				return;
			}
			m_runcheck.prepared = true;
			m_runcheck.level_cells = level_cells;
			m_runcheck.name = name;
			m_runcheck.stored = stored;
		}

		// After StartProgram at the decision: a prepared check whose program runs is armed (begun at its first record).
		void ArmRunCheck()
		{
			const bool arm = m_runcheck.prepared && m_run.running;
			m_runcheck.prepared = false;
			if (!arm)
				return;
			m_runcheck.armed = true;
			m_runcheck.begun = false;
		}

		// The verdict: at the program's finish (finished), or with a default script appended when the level script's own
		// cells are done (RunCheckAtLevelEnd, finished; the default script's cells are not compared), at once when the run
		// passed the stored finish while the level script's own cells still ran (TASRunHashOver: DIFFERS (path)), or "not
		// checked" for a stop or a load before the stored finish.
		void FinishRunCheck(bool finished, bool load)
		{
			STASRunHashState state;
			ZeroMemory(&state, sizeof(state));
			std::vector<unsigned> prefix;
			if (m_runcheck.begun)
				TASRunHashRead(state, prefix);
			TASRunHashEnd();
			tased::SRunResult result;
			// A run past the stored finish (state.over) differs whatever ends it; else only the finish compares.
			if (!state.over && (!finished || load))
				tased::RunNotFinished(m_runcheck.name, load, state.records, result);
			else {
				tased::SRunExtra extra;
				extra.weight = state.weight;
				extra.items = state.items;
				extra.belt = state.belt;
				extra.inv_hash = state.inv_hash;
				extra.bag = state.bag;
				// The first recorded hit on the actor by another object (the hit record of the run, S1).
				tased::SRunHit hit;
				const CObject* actor = g_pGameLevel ? g_pGameLevel->CurrentEntity() : 0;
				for (u32 i = 0; ; ++i) {
					STASHitRecord r;
					if (!TASHitRecordGet(i, r))
						break;
					if (actor && r.who_id == actor->ID())
						continue;
					hit.has = true;
					hit.who = r.who;
					hit.tick = r.st;
					break;
				}
				tased::RunVerdict(m_runcheck.name, m_runcheck.stored, finished, load, state.over ? true : false, state.records, state.hash,
					prefix, state.extra_valid ? true : false, extra, hit, result);
			}
			m_runcheck = SRunCheck();
			PrintRunCheck(result);
		}

		// R: the matched level script's own cells are done while an appended default script still has cells: the verdict is
		// taken here (records [0, finish)), as the program's finish takes it for a level script alone.
		void RunCheckAtLevelEnd()
		{
			if (m_runcheck.armed && m_run.running && tased::RunLevelCellsDone(m_run.ip, m_runcheck.level_cells,
					(u32)m_active_program.cells.size(), m_run.wait_kind != eWaitNone))
				FinishRunCheck(true, false);
		}

	public:
		// A load while an armed program runs: the run check reports "not checked" (TASReplayerNotifyLoading).
		void RunCheckOnLoading()
		{
			if (m_runcheck.armed)
				FinishRunCheck(false, true);
		}
	private:

		bool IssueHardReload(const char* loaded_from, const xr_string& script, const xr_string& level_key, bool with_plain)
		{
			Msg("%s level_hardreload: hard reload of '%s' before '%s' at tick %I64u precache %u", TAS_LOG_PREFIX, loaded_from, script.c_str(), g_tas_tick, Device.dwPrecacheFrame);
			const u32 done_before = g_tas_hard_reload_done;
			string512 command;
			sprintf_s(command, sizeof(command), "quickhardload %s", loaded_from);
			Console->Execute(command);
			if (!g_tas_hard_reload_busy) {
				Msg("%s level_hardreload: the hard reload of '%s' was refused; '%s' does not start", TAS_LOG_PREFIX, loaded_from, script.c_str());
				FlushLog();
				return false;
			}
			if (with_plain)
				Msg("%s plain and reload level scripts start here together: the hard reload runs once before all of them", TAS_LOG_PREFIX);
			// W3: no in-place save in this run; a difference at the reloaded world's decision names the rebuild.
			ReleaseStartWorldCopy();
			m_startcheck_reload.remedy = tasstart::eRemedyRebuild;
			m_startcheck_reload.script = script;
			m_startcheck_reload.level_key = level_key;
			ClearIssuedReload();
			m_reload_issued.kind = tasreload::eKindHard;
			m_reload_issued.hard_done = done_before;
			m_reload_issued.level_key = level_key;
			m_reload_issued.script = script;
			m_pending_load = false;
			FlushLog();
			return true;
		}

		// Plan 2026-11-30-level-reload-timing, R1: the hard reload in place, at the early decision before this frame's scheduler pass
		// (g_tas_live_pass still FALSE). The quicksave is a dead save: the actor binder has not run yet (ruling L1 of plan
		// 2026-11-27-tas-level-reload-types). The timer's hand-reload window sees that save and the quickload confirms it, so the
		// reload costs no IGT, like a hand quickhardload; the tick of this frame runs on a world the load discards and is a load gap.
		// False (L6h logged) when the quicksave was not written.
		bool IssueHardReloadInPlace(const xr_string& script, const xr_string& level_key, bool with_plain)
		{
			tasreload::SSaveRecord before;
			TASSaveTrackLast(before);
			Msg("%s level_hardreload: dead quicksave and quickload before '%s' at tick %I64u precache %u", TAS_LOG_PREFIX, script.c_str(), g_tas_tick, Device.dwPrecacheFrame);
			// Plan 2026-12-05 (level_hardreload keeps the entry save's poses, 3.3): this one save writes the load's poses of the
			// client-driven objects (CALifeStorageManager::save, xrGame/TasEntryPoses.h); the save is synchronous.
			g_tas_save_entry_poses = g_tas_hardreload_entry_poses;
			Console->Execute("quicksave");
			g_tas_save_entry_poses = FALSE;
			tasreload::SSaveRecord after;
			TASSaveTrackLast(after);
			if (after.serial == before.serial) {
				Msg("%s level_hardreload: the quicksave was not written; '%s' does not start", TAS_LOG_PREFIX, script.c_str());
				FlushLog();
				return false;
			}
			// W3 (plan 2026-12-03-tas-loot-live-vs-true): the just-written save aside, in this load-gap frame, for the start check.
			StartWorldCopy(script, level_key, after.name);
			Console->Execute("quickload");
			SpeedrunTimerNotifyLoadGap();
			if (with_plain)
				Msg("%s plain and reload level scripts start here together: the hard reload runs once before all of them", TAS_LOG_PREFIX);
			ClearIssuedReload();
			m_reload_issued.kind = tasreload::eKindHard;
			m_reload_issued.in_place = true;
			m_reload_issued.serial = after.serial;
			m_reload_issued.name = after.name;
			m_reload_issued.level_key = level_key;
			m_reload_issued.script = script;
			m_pending_load = false;
			FlushLog();
			return true;
		}

		// 1.6: quicksave, then quickload; both name <user>_quicksave themselves. False (L6 logged) when the quicksave was not written.
		// Since plan 2026-11-30-level-reload-timing (R2) it runs at the live save point (LiveSavePoint), not at the decision.
		bool IssueSoftReload(const xr_string& script, const xr_string& level_key, bool with_plain)
		{
			tasreload::SSaveRecord before;
			TASSaveTrackLast(before);
			Msg("%s level_reload: quicksave and quickload before '%s' at tick %I64u precache %u", TAS_LOG_PREFIX, script.c_str(), g_tas_tick, Device.dwPrecacheFrame);
			Console->Execute("quicksave");
			tasreload::SSaveRecord after;
			TASSaveTrackLast(after);
			if (after.serial == before.serial) {
				Msg("%s level_reload: the quicksave was not written; '%s' does not start", TAS_LOG_PREFIX, script.c_str());
				FlushLog();
				return false;
			}
			Console->Execute("quickload");
			if (with_plain)
				Msg("%s plain and reload level scripts start here together: the soft reload runs once before all of them", TAS_LOG_PREFIX);
			ClearIssuedReload();
			m_reload_issued.kind = tasreload::eKindSoft;
			m_reload_issued.serial = after.serial;
			m_reload_issued.name = after.name;
			m_reload_issued.level_key = level_key;
			m_reload_issued.script = script;
			m_pending_load = false;
			FlushLog();
			return true;
		}

		// The reload part of an autostart decision (1.2 to 1.8), after the matching loop. True when a reload was issued or armed: nothing
		// starts at this decision. Leaves the reload scripts out of program when they must not start (L4, L5, L6 of 1.11). Logs
		// nothing and changes nothing when no reload-type script matched and no reload is pending.
		bool DecideReload(const xr_string& current_level, bool matched_hard, bool matched_soft, bool matched_plain,
			const xr_string& first_hard, const xr_string& first_soft, bool reload_pending_here, STASProgram& program, const STASProgram& plain_program)
		{
			const bool matched_reload = matched_hard || matched_soft;
			// The record is tested again: a library load after the caller took reload_pending_here (ReloadScripts -> Stop)
			// clears it, and an empty record must not be consumed.
			if (reload_pending_here && m_reload_issued.kind != tasreload::eKindNone) {
				// 1.7: this decision consumes the issued reload.
				const SIssuedReload issued = m_reload_issued;
				ClearIssuedReload();
				// An in-place hard reload is a quicksave and quickload: it completes as a soft one (plan
				// 2026-11-30-level-reload-timing, R1).
				tasreload::SSaveRecord last;
				TASSaveTrackLast(last);
				char loaded[260];
				LoadedFromHere(loaded);
				const bool completed = tasreload::IssuedCompleted(issued.kind, issued.in_place, issued.hard_done, g_tas_hard_reload_done,
					issued.serial, issued.name.c_str(), last.serial, loaded);
				const char* type = tasreload::TypeName(issued.kind);
				if (tasreload::Outcome(true, completed) == tasreload::eOutcomeReloaded) {
					if (matched_reload)
						Msg("%s %s: reloaded, the cells start", TAS_LOG_PREFIX, type);
					else
						Msg("%s %s: reloaded, but '%s' does not match here; it does not start", TAS_LOG_PREFIX, type, issued.script.c_str());
				} else {
					Msg("%s %s: the reload did not complete; '%s' does not start", TAS_LOG_PREFIX, type, issued.script.c_str());
					program = plain_program;
				}
				return false;
			}
			// Plan 2026-11-30-level-reload-timing, R2: the soft reload armed on this level could not write its quicksave at the live
			// save point (L6 logged there). This decision is today's L6 path: the reload scripts are left out, nothing arms again.
			if (m_reload_armed.failed) {
				const bool failed_here = !xr_strcmp(m_reload_armed.level_key.c_str(), current_level.c_str());
				ClearArmedReload();
				if (failed_here) {
					if (matched_reload)
						program = plain_program;
					return false;
				}
			}
			if (!matched_reload)
				return false;
			if (m_session_active) {
				Msg("%s %s '%s': no reload in an editor session, the cells run without a reload", TAS_LOG_PREFIX,
					tasreload::TypeName(matched_hard ? tasreload::eKindHard : tasreload::eKindSoft), (matched_hard ? first_hard : first_soft).c_str());
				return false;
			}
			tasreload::SSaveRecord last;
			char loaded[260];
			const tasreload::SChoice choice = ChooseReload(matched_hard, matched_soft, current_level, last, loaded);
			if (choice.failed_kind != tasreload::eKindNone) {
				const xr_string& script = choice.failed_kind == tasreload::eKindHard ? first_hard : first_soft;
				if (choice.kind == tasreload::eKindNone)
					Msg("%s %s '%s': not a level entry (%s; loaded from '%s', last save '%s'), the cells run without a reload", TAS_LOG_PREFIX,
						tasreload::TypeName(choice.failed_kind), script.c_str(), tasreload::CertifyText(choice.failed_code), loaded[0] ? loaded : "-", last.name[0] ? last.name : "-");
				else
					Msg("%s level_hardreload '%s': hard reload refused (%s; loaded from '%s', last save '%s'), soft reload instead", TAS_LOG_PREFIX,
						script.c_str(), tasreload::CertifyText(choice.failed_code), loaded[0] ? loaded : "-", last.name[0] ? last.name : "-");
			}
			if (choice.kind == tasreload::eKindHard) {
				// Plan 2026-11-30-level-reload-timing, R1: in place while no live scheduler pass ran yet; once one ran, a save here
				// would be live, so quickhardload of the entry save as before.
				if (tasreload::HardInPlace(!!g_tas_live_pass)) {
					if (IssueHardReloadInPlace(first_hard, current_level, matched_plain))
						return true;
				} else {
					Msg("%s level_hardreload: a live scheduler pass already ran; quickhardload of the entry save instead", TAS_LOG_PREFIX);
					if (IssueHardReload(loaded, first_hard, current_level, matched_plain))
						return true;
				}
				program = plain_program;
			}
			else if (choice.kind == tasreload::eKindSoft) {
				// Plan 2026-11-30-level-reload-timing, R2: armed here; the quicksave and quickload run at the live save point
				// right after this frame's scheduler pass (LiveSavePoint). Nothing starts at this decision.
				ClearArmedReload();
				m_reload_armed.armed = true;
				m_reload_armed.with_plain = matched_plain;
				m_reload_armed.level_key = current_level;
				m_reload_armed.script = first_soft;
				m_pending_load = false;
				return true;
			}
			return false;
		}

		// 1.7: a hard reload that ended without any load (the quickhardload machine aborted before its full load) is consumed here,
		// and what the end of TryAutoStartAfterLoad releases is released. Only the machine path: an in-place hard reload (plan
		// 2026-11-30-level-reload-timing, R1) runs no machine.
		void PollArrivalReload()
		{
			if (m_reload_issued.kind != tasreload::eKindHard || m_reload_issued.in_place || m_pending_load || g_tas_hard_reload_done != m_reload_issued.hard_done)
				return;
			Msg("%s %s: the reload did not complete; '%s' does not start", TAS_LOG_PREFIX, tasreload::TypeName(m_reload_issued.kind), m_reload_issued.script.c_str());
			ClearIssuedReload();
			if (!m_session_active) {
				RestoreLockstepAfterScript();
				g_tas_block_real_input = FALSE;
			}
		}

	public:
		// Plan 2026-11-30-level-reload-timing, R2: right after a scheduler pass that ran unpaused with an actor (CGamePersistent::OnFrame,
		// before WeathersUpdate and HardReloadAct). The pass just ran the actor binder (the actor is a real-time scheduler item with
		// no budget), so a quicksave here is live. An armed soft reload of this level writes it and quickloads; the tick of this frame
		// runs on a world the load discards and is a load gap. Does nothing unless a soft reload is armed (R5), except the observer.
		void LiveSavePoint()
		{
			if (m_observer)
				m_observer->OnLiveSavePoint();
			if (!m_reload_armed.armed)
				return;
			if (!g_tas_replayer || m_session_active) {
				ClearArmedReload();
				return;
			}
			if (!is_level_ready())
				return;
			if (xr_strcmp(m_reload_armed.level_key.c_str(), active_level_key().c_str())) {
				ClearArmedReload();
				return;
			}
			const SArmedReload armed = m_reload_armed;
			ClearArmedReload();
			if (IssueSoftReload(armed.script, armed.level_key, armed.with_plain)) {
				SpeedrunTimerNotifyLoadGap();
				return;
			}
			// L6 is logged: the next decision leaves the reload scripts out and starts the plain and default programs.
			m_reload_armed.failed = true;
			m_reload_armed.level_key = armed.level_key;
			m_pending_load = true;
		}

		// Plan 2026-11-30-level-reload-timing, R6: CRenderDevice::FrameMove, right before SpeedrunTimerOnFrame. The stretch that ends
		// on this frame belongs to the arrival when a reload will run from it: a soft reload is armed (its live save point comes
		// later in this frame), or the pending decision will issue one (ReloadDueHere, read with a fresh actor position). Then the
		// timer credits nothing for it, so a reload never counts IGT. Changes no state but the header cache (ReloadDueHere) and logs
		// nothing itself (the timer writes its load_gap line while srm_timer_log is on); without a matching, certified reload-type script it does nothing (R5, ruling L4).
		void BeforeTimerFrame()
		{
			if (!g_tas_replayer || m_session_active || g_tas_hard_reload_busy)
				return;
			if (!g_pGameLevel || (pApp && pApp->IsLoading()))
				return;
			if (m_reload_armed.armed) {
				SpeedrunTimerNotifyLoadGap();
				return;
			}
			if (!m_pending_load || m_run.running || m_run.loading_active || !is_level_ready())
				return;
			const xr_string current_level = normalize_level_key(g_pGameLevel->name().c_str());
			if (m_reload_issued.kind != tasreload::eKindNone && !xr_strcmp(m_reload_issued.level_key.c_str(), current_level.c_str()))
				return;
			// A soft reload of this level whose quicksave was not written (L6): its next decision starts the plain cells, no reload.
			if (m_reload_armed.failed && !xr_strcmp(m_reload_armed.level_key.c_str(), current_level.c_str()))
				return;
			Fvector actor_position;
			if (!get_actor_physics_position(get_actor(), actor_position))
				return;
			if (ReloadDueHere(current_level, actor_position) != tasreload::eKindNone)
				SpeedrunTimerNotifyLoadGap();
		}

	private:
		void TryAutoStartAfterLoad()
		{
			if (!m_pending_load || !g_tas_replayer)
				return;
			if (m_run.loading_active)
				return;
			if (m_run.running) {
				if (is_level_ready()) {
					m_pending_load = false;
					// A program that runs across a level load owns the new level again (NotifyLoading released the
					// old one), so that a later touch of a changer in the same script is answered instead of
					// stalling; the changers the actor already stands in are asked again (S2), as at a fresh start.
					SetOwnsLevel(true);
					if (g_pGameLevel)
						g_pGameLevel->tas_level_changers_due_now(!(m_session_active && m_run.started_by_editor));
					// The new level's dialogs are new objects (D2): the same reset as at a start.
					UiIsolationReset();
				}
				return;
			}
			if (!is_level_ready())
				return;
			// Auto mode fallback for a replayer switched on after the load began: the primary
			// enable lives in NotifyLoading. Lockstep from level-ready on, so the settle and the
			// script start are tick-timed too. The transitional frame below runs no cells (OnTick(false)).
			if (!m_session_active && g_tas_lockstep_auto && g_tas_lockstep == 0) {
				g_tas_lockstep = 1;
				m_lockstep_before_script = 0;
				m_lockstep_set_by_script = true;
			}
			if (!m_runtime_actor_position_valid)
				return;
			const Fvector& actor_position = m_runtime_actor_position;
			const xr_string current_level = normalize_level_key(g_pGameLevel->name().c_str());
			// An issued reload whose load went to another level is discarded: this decision is a fresh start (plan
			// 2026-11-27-tas-level-reload-types, 1.7).
			if (m_reload_issued.kind != tasreload::eKindNone && xr_strcmp(m_reload_issued.level_key.c_str(), current_level.c_str()))
				ClearIssuedReload();
			const bool reload_pending_here = m_reload_issued.kind != tasreload::eKindNone;
			// The decision that issues a reload has its own timing (1.3): the early point for both kinds (plan
			// 2026-11-30-level-reload-timing, R1, R2; a soft reload is armed there and saves at the live save point). Without a
			// matching, certified reload-type script this stays TASED_TIMING_USUAL and the decision is as before (ruling L4).
			int timing = TASED_TIMING_USUAL;
			const int due = reload_pending_here ? (int)tasreload::eKindNone : ReloadDueHere(current_level, actor_position);
			if (due == tasreload::eKindHard || due == tasreload::eKindSoft)
				timing = TASED_TIMING_EARLY;
			else if (m_observer)
				timing = m_observer->AutostartPointTiming();
			const bool early = timing != TASED_TIMING_USUAL || !!g_tas_replayer_level_scripts_early;
			if (early) {
				// Early start: the first frame on which the speedrun timer counts IGT (the timer's
				// own gate), during the client-synchronising precache. No precache wait, no settle.
				if (!SpeedrunTimerGameTimeGateOpen())
					return;
				if (TASLockstepActive() && (!TASLockstepAdvancedThisFrame() || TASReplayPhysicsCurrentStep() == 0))
					return;
				// Ruling L1: a quicksave is a live save only after a scheduler pass that ran unpaused with the actor. No caller asks
				// for TASED_TIMING_LIVE since plan 2026-11-30-level-reload-timing (R3); the gate is kept.
				if (timing == TASED_TIMING_LIVE && !g_tas_live_pass)
					return;
			} else {
				if (TASLockstepActive() && (Device.dwPrecacheFrame > 0 || TASReplayPhysicsCurrentStep() == 0))
					return;
				const bool counting_frame = TASLockstepActive() ? !!TASLockstepAdvancedThisFrame() : true;
				if (!counting_frame)
					return;
			}

			if (!early) {
				const float settle_epsilon = 0.001f;
				if (!m_pending_load_has_position) {
					m_pending_load_last_position = actor_position;
					m_pending_load_has_position = true;
					m_pending_load_position_stable_frames = 0;
					return;
				}

				if (m_pending_load_last_position.similar(actor_position, settle_epsilon))
					++m_pending_load_position_stable_frames;
				else {
					m_pending_load_last_position = actor_position;
					m_pending_load_position_stable_frames = 0;
					return;
				}

				if (m_pending_load_position_stable_frames < 2)
					return;
			}

			// The decision point (spec 8.4, R3): the observer may take the start over.
			if (m_observer) {
				const TASProgramId answer = m_observer->OnAutostartPoint(early ? TRUE : FALSE);
				if (answer == TAS_PROGRAM_NOTHING) {
					m_pending_load = false;
					return;
				}
				if (answer > 0) {
					m_pending_load = false;
					StartEditorProgram(answer);
					return;
				}
			}

			EnsureScriptsLoaded();
			STASProgram program;
			STASProgram plain_program;          // the matched level scripts without a reload type (plan 2026-11-27-tas-level-reload-types, 1.8)
			bool has_level_scripts_for_current_level = false;
			bool matched_level_script = false;
			bool matched_hard = false, matched_soft = false, matched_plain = false;
			xr_string first_hard, first_soft;   // the first matched script of each reload kind
			xr_vector<u32> matched_sources;     // the matched level scripts (the start check, plan 2026-12-03-tas-loot-live-vs-true, W2)
			for (u32 i = 0; i < m_sources.size(); ++i) {
				const STASScriptSource& source = m_sources[i];
				if (source.type != eScriptLevel || !g_tas_replayer_level_scripts)
					continue;
				if (!source.autostart)
					continue;
				if (source.level_key.empty())
					continue;
				if (xr_strcmp(source.level_key.c_str(), current_level.c_str()))
					continue;
				has_level_scripts_for_current_level = true;
				if (!source.has_start_zone)
					continue;
				if (!ContainsZonePoint(source.start_zone, actor_position))
					continue;
				matched_level_script = true;
				matched_sources.push_back(i);
				Msg("%s matched level script '%s' for level '%s' at %.3f %.3f %.3f", TAS_LOG_PREFIX, source.file_name.c_str(), current_level.c_str(), actor_position.x, actor_position.y, actor_position.z);
				STASProgram level_program;
				xr_vector<int> stack;
				CompileSource((int)i, stack, level_program);
				AppendProgram(program, level_program);
				if (source.reload == tasreload::eKindHard) {
					if (!matched_hard)
						first_hard = source.file_name;
					matched_hard = true;
				} else if (source.reload == tasreload::eKindSoft) {
					if (!matched_soft)
						first_soft = source.file_name;
					matched_soft = true;
				} else {
					matched_plain = true;
					AppendProgram(plain_program, level_program);
				}
			}

			// Plan 2026-11-27-tas-level-reload-types: the reload of a level_hardreload / level_reload start (1.2 to 1.8).
			if (DecideReload(current_level, matched_hard, matched_soft, matched_plain, first_hard, first_soft, reload_pending_here, program, plain_program))
				return;
			const bool level_starts = !program.empty();     // a matched level script starts at this decision
			const u32 level_cells = (u32)program.cells.size();     // R: the level script's cells, before a default script is appended
			if (g_tas_replayer_saveloaded_default) {
				const int default_index = FindDefaultScript();
				if (default_index >= 0) {
					STASProgram default_program;
					xr_vector<int> stack;
					CompileSource(default_index, stack, default_program);
					AppendProgram(program, default_program);
				}
			}

			if (!program.empty()) {
				m_pending_load = false;
				if (!m_session_active) {
					PrepareRunCheck(matched_sources, level_starts, level_cells);
					RunStartCheck(matched_sources, level_starts, current_level);
				}
				StartProgram(program, "autoload", true);
				ArmRunCheck();
				if (m_run.running)
					Msg("%s autostart%s at tick %I64u step %I64u", TAS_LOG_PREFIX, early ? " (early)" : "", g_tas_tick, TASReplayPhysicsCurrentStep());
				return;
			}

			if (has_level_scripts_for_current_level && !matched_level_script && !m_pending_load_reported_no_match) {
				Msg("%s no level scripts matched level '%s' at %.3f %.3f %.3f", TAS_LOG_PREFIX, current_level.c_str(), actor_position.x, actor_position.y, actor_position.z);
				m_pending_load_reported_no_match = true;
			}

			if (!g_tas_replayer_saveloaded_default && has_level_scripts_for_current_level && !matched_level_script && IsLevelAutoloadRetryWindowOpen())
				return;

			ReleaseStartWorldCopy();
			m_pending_load = false;
			if (!m_session_active) {
				RestoreLockstepAfterScript();
				// No program started: release the input block set at the loading screen.
				g_tas_block_real_input = FALSE;
			}
		}

		bool ResolveWait()
		{
			switch (m_run.wait_kind)
			{
			case eWaitNone:
				return true;
			case eWaitPH:
				if (m_runtime_has_physics_step && m_runtime_physics_step >= m_run.wait_target_step) {
					m_run.wait_kind = eWaitNone;
					return true;
				}
				return false;
			case eWaitMS:
				if (m_runtime_time_global_sec + EPS_S >= m_run.wait_target_time_sec) {
					m_run.wait_kind = eWaitNone;
					return true;
				}
				return false;
			case eWaitLevelChange:
				if (m_lc_gate_resolved) {
					m_lc_gate_resolved = false;
					m_run.wait_kind = eWaitNone;
					return true;
				}
				return false;
			case eWaitLoadingStage:
				if (m_run.loading_active && m_run.current_load_max_stage >= m_run.wait_loading_stage) {
					m_run.wait_kind = eWaitNone;
					return true;
				}
				if (m_run.program_recent_load_stage_available && m_run.program_recent_load_stage >= m_run.wait_loading_stage) {
					m_run.wait_kind = eWaitNone;
					return true;
				}
				return false;
			case eWaitAirborne:
				{
					CEntityAlive* actor = m_runtime_actor;
					if (actor && actor->get_physics_airborne()) {
						m_run.wait_kind = eWaitNone;
						return true;
					}
				}
				return false;
			case eWaitGround:
				{
					CEntityAlive* actor = m_runtime_actor;
					if (actor && !actor->get_physics_airborne()) {
						m_run.wait_kind = eWaitNone;
						return true;
					}
				}
				return false;
			case eWaitZone:
				{
					if (m_runtime_actor_position_valid && m_run.wait_zone_index >= 0 && m_run.wait_zone_index < (int)m_active_program.zones.size()) {
						const Fvector& actor_position = m_runtime_actor_position;
						const STASZone& zone = m_active_program.zones[m_run.wait_zone_index];
						const bool inside_now = ContainsZonePoint(zone, actor_position);
						const bool crossed_zone = m_run.wait_zone_has_last_position && SegmentIntersectsZone(zone, m_run.wait_zone_last_position, actor_position);
						m_run.wait_zone_last_position = actor_position;
						m_run.wait_zone_has_last_position = true;
						if (inside_now || crossed_zone) {
							m_run.wait_kind = eWaitNone;
							m_run.wait_zone_index = -1;
							m_run.wait_zone_has_last_position = false;
							return true;
						}
					}
				}
				return false;
			default:
				if (ResolveLiftWait()) {
					m_run.wait_kind = eWaitNone;
					return true;
				}
				return false;
			}
		}

		// The waits of the lift tokens (design 2026-11-21-tas-elevator, 3.4, 4.2, 5), tested on the state
		// after the last physics step. True when the wait of m_run.wait_kind holds now.
		bool ResolveLiftWait()
		{
			CEntityAlive* actor = m_runtime_actor;
			if (!actor)
				return false;
			switch (m_run.wait_kind)
			{
			case eWaitVelHAbove:
			case eWaitVelHBelow:
				{
					// Each component is widened before it is squared: a float product would flush a residual to 0 (design 3.1).
					Fvector velocity;
					actor->PHGetLinearVell(velocity);
					const double speed = _sqrt(double(velocity.x) * double(velocity.x) + double(velocity.z) * double(velocity.z));
					return m_run.wait_kind == eWaitVelHAbove ? speed >= double(m_run.wait_value) : speed <= double(m_run.wait_value);
				}
			case eWaitVelVAbove:
			case eWaitVelVBelow:
				{
					Fvector velocity;
					actor->PHGetLinearVell(velocity);
					return m_run.wait_kind == eWaitVelVAbove ? velocity.y >= m_run.wait_value : velocity.y <= m_run.wait_value;
				}
			case eWaitJumpLead:
				return JumpLeadReady(actor, iFloor(m_run.wait_value + 0.5f));
			case eWaitFastRelease:
				return FastReleaseTest(actor, iFloor(m_run.wait_value + 0.5f), true);
			case eWaitLiftTurn:
				return LiftTurnTick(actor);
			case eWaitLiftWindow:
				{
					// The wait is first tested one tick after the key release.
					++m_run.lift_wait_ticks;
					Fvector velocity;
					actor->PHGetLinearVell(velocity);
					const bool on_ground = !actor->get_physics_airborne();
					const bool ready = on_ground && !actor->get_jump_blocked() && JumpLockoutEndsWithin(actor->get_jump_time(), 0);
					const bool window = tasl::LiftWindow(velocity.x, velocity.z);
					const bool log = !(m_session_active && m_run.started_by_editor);
					const double vh = _sqrt(double(velocity.x) * double(velocity.x) + double(velocity.z) * double(velocity.z));
					if (ready && window) {
						// Pairing check (design 6.2): the opposite key must point against the residual.
						strafe_model::Vec3 dir;
						strafe_model::KeyVector((unsigned)iFloor(m_run.wait_value + 0.5f), actor->get_model_yaw(), 0.f, dir);
						const double dot = double(dir.x) * double(velocity.x) + double(dir.z) * double(velocity.z);
						if (log) {
							Msg("%s lift window open vh=%.3e opposite=%s after %d ticks", TAS_LOG_PREFIX, vh, dot < 0.0 ? "against" : "along",
								m_run.lift_wait_ticks);
							if (!(dot < 0.0))
								Msg("%s liftprimer: the opposite key does not point against the residual", TAS_LOG_PREFIX);
						}
						return true;
					}
					// The window cannot open any more: the script stops in this tick (ruling S-62).
					string256 reason;
					// Both components inside the window's edge (9.03e-20) while the window test is false: the
					// residual is 0 or a denormal the engine reads as 0.
					if (on_ground && !window && _abs(velocity.x) < 9e-20f && _abs(velocity.z) < 9e-20f) {
						sprintf_s(reason, sizeof(reason), "liftprimer: no lift window: the residual reached 0 %d ticks after the key release (lead too large, or the actor did not move)",
							m_run.lift_wait_ticks);
						if (log)
							Msg("%s %s", TAS_LOG_PREFIX, reason);
						RequestLiftStop("liftprimer", reason);
						return true;
					}
					if (m_run.lift_wait_ticks >= 60) {
						sprintf_s(reason, sizeof(reason), "liftprimer: no lift window %d ticks after the key release (vh=%.3e)", m_run.lift_wait_ticks, vh);
						if (log)
							Msg("%s %s", TAS_LOG_PREFIX, reason);
						RequestLiftStop("liftprimer", reason);
						return true;
					}
					return false;
				}
			case eWaitRise:
			case eWaitFall:
				{
					if (!actor->get_physics_jumping()) {
						LPCSTR reason = ActorDead(actor) ? "liftbounce: the actor died" : "liftbounce: lift lost: not jumping";
						if (!(m_session_active && m_run.started_by_editor))
							Msg("%s %s", TAS_LOG_PREFIX, reason);
						RequestLiftStop("liftbounce", reason);
						return true;
					}
					if (m_run.lift_has_ceiling) {
						// ceiling= (ruling S-71): the body above it stops the script; the hold phase also ends when
						// its held step would end above it.
						tasl::SLiftParams p;
						tasl::SLiftState state;
						LiftInputs(actor, p, state);
						if (BounceAboveCeiling(state))
							return true;
						if (m_run.wait_kind == eWaitRise && tasl::LiftStep(state, true, p).y > double(m_run.lift_ceiling))
							return true;
					}
					Fvector position;
					actor->get_physics_body_position(position);
					return m_run.wait_kind == eWaitRise ? double(position.y) >= double(m_run.lift_base_y) + double(m_run.wait_value)
						: double(position.y) <= double(m_run.lift_base_y) - double(m_run.wait_value);
				}
			case eWaitLiftAccel:
				{
					// Every later tick start of liftaccel (design 7.3): count the tick, check the law, resolve or decide.
					m_run.wait_value += 1.f;
					if (m_run.lift_v_plan < 0.f)
						return false;
					// A lift that ends during the wait (a solid catches the actor, a landing, RF-I1): the script stops
					// in this tick (ruling S-62).
					if (!actor->get_physics_jumping()) {
						LPCSTR reason = ActorDead(actor) ? "liftaccel: the actor died" : "liftaccel: lift lost: not jumping";
						if (!(m_session_active && m_run.started_by_editor))
							Msg("%s %s", TAS_LOG_PREFIX, reason);
						RequestLiftStop("liftaccel", reason);
						return true;
					}
					tasl::SLiftParams p;
					tasl::SLiftState state;
					LiftInputs(actor, p, state);
					const bool log = !(m_session_active && m_run.started_by_editor);
					const double diff = state.s - double(m_run.lift_pred_s);
					if (m_run.lift_pred_valid && !m_run.lift_lost && (diff > 0.02 || diff < -0.02)) {
						if (log)
							Msg("%s liftaccel: speed %.4f is off the law, expected %.4f", TAS_LOG_PREFIX, state.s, double(m_run.lift_pred_s));
						m_run.lift_lost = true;
					}
					// ceiling= (ruling S-72): a tick start above it while building speed (the law broken by a contact).
					if (m_run.lift_has_ceiling && tasl::LiftBuilding(state, double(m_run.lift_v_plan), p)
						&& state.y > double(m_run.lift_ceiling) + tasl::kCeilingSlack) {
						string128 reason;
						sprintf_s(reason, sizeof(reason), "liftaccel: the body passed ceiling=%.4f while building speed (y=%.4f)",
							double(m_run.lift_ceiling), state.y);
						if (log)
							Msg("%s %s", TAS_LOG_PREFIX, reason);
						RequestLiftStop("liftaccel", reason);
						return true;
					}
					// The height resolves; with lazyheight= (design 2026-12-04-tas-elevator-optimizations, 8) also the first
					// tick start at which the policy would not release any more, with the key held as the blocking token holds it there.
					if (state.y >= double(m_run.lift_target) || (m_run.lift_lazy && !tasl::LiftBuilding(state, double(m_run.lift_v_plan), p))) {
						SetLiftKeys(true);
						if (log)
							Msg("%s liftaccel %s y=%.4f s=%.4f after %d ticks", TAS_LOG_PREFIX, m_run.lift_lazy ? "built" : "reached", state.y, state.s,
								iFloor(m_run.wait_value + 0.5f));
						return true;
					}
					LiftDecideAndHold(state, p);
					return false;
				}
			case eWaitStartHeight:
				{
					// liftprimer start= (ruling S-61): the first tick start with the body at or above the height; a
					// landing before it stops the script (ruling S-62).
					if (!actor->get_physics_jumping()) {
						string128 reason;
						sprintf_s(reason, sizeof(reason), "liftprimer: landed before the body passed start=%.4f", double(m_run.wait_value));
						if (!(m_session_active && m_run.started_by_editor))
							Msg("%s %s", TAS_LOG_PREFIX, reason);
						RequestLiftStop("liftprimer", reason);
						return true;
					}
					Fvector position;
					actor->get_physics_body_position(position);
					return double(position.y) >= double(m_run.wait_value);
				}
			case eWaitLiftExit:
				if (actor->get_mstate() & ACTOR_DEFS::mcCrouch)
					return false;
				// The strafebot may steer the rest of this jump (design 8.2); it runs later in this tick.
				StrafebotRearm();
				m_run.lift_on = false;
				if (!(m_session_active && m_run.started_by_editor)) {
					Fvector velocity;
					actor->PHGetLinearVell(velocity);
					Msg("%s liftexit: standing, vy=%.4f", TAS_LOG_PREFIX, velocity.y);
				}
				return true;
			default:
				return false;
			}
		}

		// The inputs of the lift model (design 7.2): dt and a = gravity * dt from the physics world, the body
		// height and s = -vy of the state after the last step.
		static void LiftInputs(CEntityAlive* actor, tasl::SLiftParams& p, tasl::SLiftState& state)
		{
			const float dt = g_pGameLevel ? g_pGameLevel->tas_physics_fixed_step() : 0.f;
			const float gravity = g_pGameLevel ? g_pGameLevel->tas_physics_gravity() : 0.f;
			p.dt = double(dt);
			p.a = double(gravity) * double(dt);
			Fvector position, velocity;
			position.set(0.f, 0.f, 0.f);
			velocity.set(0.f, 0.f, 0.f);
			if (actor) {
				actor->get_physics_body_position(position);
				actor->PHGetLinearVell(velocity);
			}
			state.y = double(position.y);
			state.s = -double(velocity.y);
		}

		// Holds or releases every key of a key mask (forward 1, back 2, moveleft 4, moveright 8; the order of push_key_cells).
		void SetMoveKeys(unsigned mask, bool held)
		{
			static const int opcodes[4] = { opHoldForward, opHoldBack, opHoldMoveLeft, opHoldMoveRight };
			for (int i = 0; i < 4; ++i) {
				if (mask & (1u << i))
					SetHoldState(opcodes[i], held, false);
			}
		}

		// Holds or releases every key of the lift's mask.
		void SetLiftKeys(bool held)
		{
			SetMoveKeys((unsigned)m_run.lift_key, held);
		}

		// One decision of liftaccel (design 7.2): LiftDecide on the live state; it acts on this tick's step. With a
		// ceiling LiftDecideCeiling (cut = the target); a conflict takes the ceiling's side: hold while rising, else release.
		void LiftDecideAndHold(const tasl::SLiftState& state, const tasl::SLiftParams& p)
		{
			bool held;
			if (m_run.lift_has_ceiling) {
				const int d = tasl::LiftDecideCeiling(state, double(m_run.lift_v_plan), double(m_run.lift_floor), double(m_run.lift_ceiling),
					double(m_run.lift_target), p);
				held = d == tasl::eLiftConflict ? state.s < 0.0 : d == tasl::eLiftHold;
			}
			else
				held = tasl::LiftDecide(state, double(m_run.lift_v_plan), double(m_run.lift_floor), p);
			SetLiftKeys(held);
			m_run.lift_pred_s = float(held ? state.s : state.s + p.a);
			m_run.lift_pred_valid = true;
		}

		// A liftaccel that cannot hold its ceiling (ruling S-72): the reason line, the stop, and a stalled wait as on the
		// not-jumping path (lift_v_plan < 0 never resolves and decides nothing).
		void StallLiftAccel(LPCSTR reason)
		{
			SetLiftKeys(false);
			if (!(m_session_active && m_run.started_by_editor))
				Msg("%s %s", TAS_LOG_PREFIX, reason);
			m_run.lift_lost = true;
			m_run.lift_v_plan = -1.f;
			RequestLiftStop("liftaccel", reason);
		}

		// liftbounce with ceiling= (ruling S-71): the body above the ceiling (1 mm allowed) logs its line and asks for the stop.
		bool BounceAboveCeiling(const tasl::SLiftState& state)
		{
			if (!(state.y > double(m_run.lift_ceiling) + tasl::kCeilingSlack))
				return false;
			string128 reason;
			sprintf_s(reason, sizeof(reason), "liftbounce: the body is above ceiling=%.4f (y=%.4f)", double(m_run.lift_ceiling), state.y);
			if (!(m_session_active && m_run.started_by_editor))
				Msg("%s %s", TAS_LOG_PREFIX, reason);
			RequestLiftStop("liftbounce", reason);
			return true;
		}

		// opWaitLiftAccel in tick T (design 7.3): the plan from the live state and the first decision.
		void StartLiftAccel(float target)
		{
			CEntityAlive* actor = m_runtime_actor;
			const bool log = !(m_session_active && m_run.started_by_editor);
			m_run.wait_kind = eWaitLiftAccel;
			m_run.lift_target = target;
			m_run.wait_value = 0.f;
			if (!actor || !actor->get_physics_jumping()) {
				// A stalled wait: lift_v_plan < 0 never resolves and decides nothing.
				SetLiftKeys(false);
				const bool dead = actor && ActorDead(actor);
				if (log)
					Msg("%s %s", TAS_LOG_PREFIX, dead ? "liftaccel: the actor died" : "lift lost: not jumping");
				m_run.lift_lost = true;
				m_run.lift_v_plan = -1.f;
				RequestLiftStop("liftaccel", dead ? "liftaccel: the actor died" : "liftaccel: lift lost: not jumping at its start");
				return;
			}
			{
				// The key check (design 2026-12-04-tas-elevator-optimizations, 9).
				unsigned best = 0;
				if (!LiftKeyHolds(actor, (unsigned)m_run.lift_key, &best)) {
					StallLiftAccel(KeyCheckReason("liftaccel", (unsigned)m_run.lift_key, best).c_str());
					return;
				}
			}
			tasl::SLiftParams p;
			tasl::SLiftState state;
			LiftInputs(actor, p, state);
			const bool ceiling_set = m_run.lift_has_ceiling;
			const double ceiling = double(m_run.lift_ceiling);
			if (ceiling_set && state.y > ceiling + tasl::kCeilingSlack) {
				// ceiling= (ruling S-72): start= above the ceiling, or one rising tick past it.
				string128 reason;
				sprintf_s(reason, sizeof(reason), "liftaccel: the body is above ceiling=%.4f at its start (y=%.4f)", ceiling, state.y);
				StallLiftAccel(reason);
				return;
			}
			const double floor = m_run.lift_has_floor ? double(m_run.lift_floor) : state.y;
			const double cap = m_run.lift_has_cap ? double(m_run.lift_cap) : 150.0;
			const double final_y = m_run.lift_has_final ? double(m_run.lift_final) : double(target);
			const double plan_height = final_y > double(target) ? final_y : double(target);
			const tasl::SLiftPlan plan = ceiling_set ? tasl::LiftPlanCeiling(state, floor, cap, plan_height, ceiling, p)
				: tasl::LiftPlan(state, floor, cap, plan_height, p);
			if (ceiling_set && !plan.valid && plan.conflict) {
				string128 reason;
				sprintf_s(reason, sizeof(reason), "liftaccel: no plan keeps the body between floor=%.4f and ceiling=%.4f", floor, ceiling);
				StallLiftAccel(reason);
				return;
			}
			// No release count reaches the planning height (a cap of 0 at rest): the policy holds.
			const double v_plan = plan.valid ? plan.v_plan : (state.s > 0.0 ? state.s : 0.0);
			m_run.lift_v_plan = float(v_plan);
			m_run.lift_floor = float(floor);
			m_run.lift_cap = float(cap);
			const int ticks = ceiling_set ? tasl::LiftTicksCeiling(state, v_plan, floor, ceiling, double(target), p)
				: tasl::LiftTicks(state, v_plan, floor, double(target), p);
			if (log) {
				// lazyheight=: the predicted ticks of the build (the wait resolves at the first tick start from T+1 that
				// is no longer building or at the height, so at max(1, min(build, ticks)) of the two known counts).
				string32 lazy = "";
				if (m_run.lift_lazy)
					sprintf_s(lazy, sizeof(lazy), " lazy build=%d", ceiling_set ? tasl::LiftBuildTicksCeiling(state, v_plan, floor, ceiling, double(target), p)
						: tasl::LiftBuildTicks(state, v_plan, floor, p));
				if (ceiling_set)
					Msg("%s liftaccel plan y=%.4f s=%.4f target=%.4f final=%.4f floor=%.4f cap=%.4f releases=%d ticks=%d ceiling=%.4f%s", TAS_LOG_PREFIX,
						state.y, state.s, double(target), plan_height, floor, cap, plan.valid ? plan.releases : 0, ticks, ceiling, lazy);
				else
					Msg("%s liftaccel plan y=%.4f s=%.4f target=%.4f final=%.4f floor=%.4f cap=%.4f releases=%d ticks=%d%s", TAS_LOG_PREFIX,
						state.y, state.s, double(target), plan_height, floor, cap, plan.valid ? plan.releases : 0, ticks, lazy);
				if (m_run.lift_has_cap && cap > 0.0 && state.s > cap)
					Msg("%s liftaccel: speed %.4f is above the cap %.4f", TAS_LOG_PREFIX, state.s, cap);
			}
			LiftDecideAndHold(state, p);
		}

		// liftturn (design 2026-12-04-tas-elevator-optimizations, 6). The model yaw rule's state of the actor.
		static tasturn::STurnSim LiftTurnSim(CEntityAlive* actor)
		{
			tasturn::STurnSim s;
			s.model = actor->get_model_yaw();
			s.dest = actor->get_model_yaw_dest();
			s.turning = (actor->get_mstate() & ACTOR_DEFS::mcTurn) != 0;
			return s;
		}

		// The dt of one actor update (one physics step per tick under tas_lockstep 1), as the strafebot reads it.
		static float LiftTurnDt()
		{
			float dt = g_pGameLevel ? g_pGameLevel->tas_physics_fixed_step() : 0.f;
			if (!(dt > 0.f))
				dt = LockoutDt();
			return dt;
		}

		// A model yaw in camera degrees for the log lines (the camera yaw is the negated model yaw).
		static double LiftTurnCameraDeg(float model)
		{
			return double(angle_normalize_signed(-model)) * (180.0 / 3.14159265358979323846);
		}

		static bool SingleKey(unsigned keys)
		{
			return keys == 1u || keys == 2u || keys == 4u || keys == 8u;
		}

		unsigned HeldMoveKeys() const
		{
			return (m_run.hold_forward ? 1u : 0u) | (m_run.hold_back ? 2u : 0u) | (m_run.hold_moveleft ? 4u : 0u) | (m_run.hold_moveright ? 8u : 0u);
		}

		// Releases the keys of `from` that `to` does not hold, then presses the keys of `to` that `from` did not hold.
		void SwitchMoveKeys(unsigned from, unsigned to)
		{
			SetMoveKeys(from & ~to, false);
			SetMoveKeys(to & ~from, true);
		}

		// A liftturn that cannot go on: the reason line and the stop (ruling S-62); key= ends with the turn.
		void StopLiftTurn(LPCSTR reason)
		{
			if (!(m_session_active && m_run.started_by_editor))
				Msg("%s %s", TAS_LOG_PREFIX, reason);
			m_run.lift_turn_key = 0;
			RequestLiftStop("liftturn", reason);
		}

		void StopLiftTurnKey(unsigned key)
		{
			string256 reason;
			sprintf_s(reason, sizeof(reason), "liftturn: key=%s does not point against the residual at yaw %.3f", tasg::detail::key_set_text(key).c_str(),
				double(m_run.wait_value));
			StopLiftTurn(reason);
		}

		void StopLiftTurnTimeout()
		{
			string128 reason;
			sprintf_s(reason, sizeof(reason), "liftturn: did not reach yaw %.3f after %d ticks", double(m_run.wait_value), tasturn::kTurnTimeout);
			StopLiftTurn(reason);
		}

		// One turn tick: the torso write `torso` acts on this tick's update. The held key is kept while it points
		// against the residual with kTurnKeyMargin on the model yaw of this tick's control vector (the current one)
		// and on the next two (this write, then the plan's continuation), else the single key with the largest margin
		// is held in its place in this tick. The camera is written as -torso (torso in [0, 2pi]): the engine reads back
		// exactly that torso yaw.
		void LiftTurnStep(CEntityAlive* actor, const tasturn::STurnSim& now, float torso)
		{
			const float target = m_run.lift_turn_target;
			const float dt = LiftTurnDt();
			tasturn::STurnSim next = now;
			tasturn::StepSim(next, torso, dt);
			const float next1 = next.model;
			const float write2 = (torso != target && fabsf(next.model - target) > strafe_model::kPiDiv4) ? target : torso;
			tasturn::StepSim(next, write2, dt);
			Fvector velocity;
			actor->PHGetLinearVell(velocity);
			const unsigned held = (unsigned)m_run.lift_turn_keys_held;
			const unsigned key = tasturn::ChooseTurnKey(SingleKey(held) ? held : 0u, now.model, next1, next.model, double(velocity.x), double(velocity.z));
			if (key != held) {
				if (!(m_session_active && m_run.started_by_editor))
					Msg("%s liftturn key %s -> %s at model=%.3f", TAS_LOG_PREFIX, tasg::detail::key_set_text(held).c_str(),
						tasg::detail::key_set_text(key).c_str(), LiftTurnCameraDeg(now.model));
				SwitchMoveKeys(held, key);
				m_run.lift_turn_keys_held = (int)key;
			}
			m_run.lift_turn_torso = torso;
			actor->set_camera_yaw(-torso);
			ResetYawAnchor();
		}

		// The end of a turn, at a tick start with the model resting on the target (the coming control vector is built
		// from it): key= (checked again) or the single key with the largest margin, the camera on the token's yaw.
		// True: the wait is over (resolved, or the stop requested).
		bool FinishLiftTurn(CEntityAlive* actor)
		{
			const float target = m_run.lift_turn_target;
			Fvector velocity;
			actor->PHGetLinearVell(velocity);
			const unsigned given = (unsigned)m_run.lift_turn_key;
			if (given && !(tasturn::KeyMargin(given, target, double(velocity.x), double(velocity.z)) > 0.0)) {
				StopLiftTurnKey(given);
				return true;
			}
			const unsigned key = given ? given : tasturn::BestSingleKey(target, target, target, double(velocity.x), double(velocity.z));
			const unsigned held = (unsigned)m_run.lift_turn_keys_held;
			SwitchMoveKeys(held, key);
			m_run.lift_turn_keys_held = (int)key;
			// The token's yaw as yaw() writes it; a write whose torso yaw would lie across the 0/2pi seam from the
			// model yaw (more than 45 degrees in the rule's plain difference) would start a new turn: tasturn::FinishCamera.
			const float camera = tasturn::FinishCamera(angle_normalize_signed(float_to_radians(m_run.wait_value)), actor->get_model_yaw(), target);
			actor->set_camera_yaw(camera);
			ResetYawAnchor();
			if (!(m_session_active && m_run.started_by_editor))
				Msg("%s liftturn done after %d ticks, holding %s", TAS_LOG_PREFIX, m_run.lift_turn_ticks, tasg::detail::key_set_text(key).c_str());
			m_run.lift_turn_key = 0;
			return true;
		}

		// opWaitLiftTurn in tick T (design 2026-12-04-tas-elevator-optimizations, 6): the lift and key= checks, the
		// plan, and the first turn tick (or the end at once when the model already rests on the target).
		void StartLiftTurn(float yaw)
		{
			CEntityAlive* actor = m_runtime_actor;
			m_run.wait_kind = eWaitLiftTurn;
			m_run.wait_value = yaw;
			m_run.lift_turn_target = strafe_model::AngleNormalize(-float_to_radians(yaw));
			m_run.lift_turn_ticks = 0;
			const unsigned held = HeldMoveKeys();
			m_run.lift_turn_keys_held = (int)held;
			LPCSTR no_lift = 0;
			Fvector velocity;
			velocity.set(0.f, 0.f, 0.f);
			if (!actor)
				no_lift = "no actor";
			else if (ActorDead(actor))
				no_lift = "the actor died";
			else if (!actor->get_physics_jumping())
				no_lift = "not jumping";
			else if (!actor->get_physics_airborne())
				no_lift = "not airborne";
			// A movement bit latched in the air (a contact, or a lift that left the ground with a key in mstate_real, which
			// the air does not refresh): the engine snaps the model yaw onto the camera and steps with the latched key.
			else if (actor->get_mstate() & ACTOR_DEFS::mcAnyMove)
				no_lift = "a movement key is latched";
			else if (!held)
				no_lift = "no movement key held";
			else {
				Fvector accel;
				actor->PHGetLinearVell(velocity);
				actor->get_physics_control_accel(accel);
				double proj = double(accel.x) * double(velocity.x) + double(accel.z) * double(velocity.z);
				// The step before was a released one (no key in its control vector, as the lift watch counts it): a
				// lazy liftaccel and a liftbounce resolve on the tick after their last release (design
				// 2026-12-04-tas-elevator-optimizations, 6, Use). The coming step's control vector is then the held
				// keys' with the model yaw, as the key check builds it.
				if (!(_sqrt(accel.x * accel.x + accel.z * accel.z) > 0.1f)) {
					strafe_model::Vec3 dir;
					proj = strafe_model::KeyVector(held, actor->get_model_yaw(), 0.f, dir)
						? double(dir.x) * double(velocity.x) + double(dir.z) * double(velocity.z) : 0.0;
				}
				if (!(proj < 0.0))
					no_lift = "the held keys do not point against the residual";
			}
			if (no_lift) {
				string128 reason;
				sprintf_s(reason, sizeof(reason), "liftturn: no lift (%s)", no_lift);
				StopLiftTurn(reason);
				return;
			}
			{
				// The key check (design 2026-12-04-tas-elevator-optimizations, 9) on the held keys.
				unsigned best = 0;
				if (!LiftKeyHolds(actor, held, &best)) {
					StopLiftTurn(KeyCheckReason("liftturn", held, best).c_str());
					return;
				}
			}
			const float target = m_run.lift_turn_target;
			const unsigned given = (unsigned)m_run.lift_turn_key;
			if (given && !(tasturn::KeyMargin(given, target, double(velocity.x), double(velocity.z)) > 0.0)) {
				StopLiftTurnKey(given);
				return;
			}
			const tasturn::STurnSim now = LiftTurnSim(actor);
			float torso = target;
			int ticks = 0;
			// A target of exactly 0 or 2pi: the representation the rule can reach from this model yaw (PlanTurn); the
			// turn writes and tests against it to its end, and FinishLiftTurn's seam test writes the camera to match.
			float planned_target = target;
			const bool planned = tasturn::PlanTurn(now, target, LiftTurnDt(), &planned_target, &torso, &ticks);
			if (planned)
				m_run.lift_turn_target = planned_target;
			if (!(m_session_active && m_run.started_by_editor))
				Msg("%s liftturn plan model=%.3f target=%.3f ticks=%d", TAS_LOG_PREFIX, LiftTurnCameraDeg(now.model), LiftTurnCameraDeg(target),
					planned ? ticks : -1);
			if (!planned) {
				string128 reason;
				sprintf_s(reason, sizeof(reason), "liftturn: no turn reaches yaw %.3f within %d ticks", double(m_run.wait_value), tasturn::kTurnTimeout);
				StopLiftTurn(reason);
				return;
			}
			if (tasturn::RestsOn(now, m_run.lift_turn_target)) {
				// Already resting on the target: the wait resolves in this tick and the next cell runs.
				FinishLiftTurn(actor);
				if (!m_stop_request_token)
					m_run.wait_kind = eWaitNone;
				return;
			}
			LiftTurnStep(actor, now, torso);
		}

		// Every later tick start of liftturn: the lift (the watch's end of it in this tick, a death, a landing), the
		// end on the target, the timeout, else one more turn tick with the plan's continuation: the target is written
		// from the first tick at which the model lies more than 45 degrees from it, else the last write is repeated.
		bool LiftTurnTick(CEntityAlive* actor)
		{
			if (m_stop_request_token)
				return true;
			++m_run.lift_turn_ticks;
			const int end = m_lift_watch_end;
			m_lift_watch_end = 0;
			LPCSTR cause = 0;
			if (end == tasl::eWatchDied || ActorDead(actor))
				cause = "the actor died";
			else if (end == tasl::eWatchLanded || !actor->get_physics_jumping())
				cause = "landed";
			// A contact (final review I2): the actor touched a solid on the last step (not airborne), or the contact
			// latched a movement bit, which makes the engine snap the model yaw onto the camera (Actor_Movement.cpp,
			// g_cl_Orientate's movement-bit branch) and builds the coming step from the latched key, not the held one.
			else if (!actor->get_physics_airborne() || (actor->get_mstate() & ACTOR_DEFS::mcAnyMove))
				cause = "touched a solid";
			else if (end == tasl::eWatchDirection)
				cause = "direction change";
			else if (end == tasl::eWatchLaw)
				cause = "the law broke";
			if (cause) {
				string128 reason;
				sprintf_s(reason, sizeof(reason), "liftturn: lift lost: %s", cause);
				StopLiftTurn(reason);
				return true;
			}
			const float target = m_run.lift_turn_target;
			const tasturn::STurnSim now = LiftTurnSim(actor);
			if (tasturn::RestsOn(now, target))
				return FinishLiftTurn(actor);
			if (m_run.lift_turn_ticks >= tasturn::kTurnTimeout) {
				StopLiftTurnTimeout();
				return true;
			}
			float torso = m_run.lift_turn_torso;
			if (torso != target && fabsf(now.model - target) > strafe_model::kPiDiv4)
				torso = target;
			LiftTurnStep(actor, now, torso);
			return false;
		}

		// The dt of one actor update at the lockstep tick length, as Actor.cpp forms it.
		static float LockoutDt()
		{
			return float(TASLockstepTickMs()) / 1000.f;
		}

		// The jump lockout ends within n ticks (design 6.2): the engine's own float steps, m_fJumpTime -= dt
		// once per actor update, then <= 0, with dt formed as Actor.cpp forms it. LockoutTicksLeft with the limit n
		// runs the same float loop and stops at the first t <= 0 (t only falls), so the result is the old loop's.
		static bool JumpLockoutEndsWithin(float time, int n)
		{
			return tasl::LockoutTicksLeft(time, LockoutDt(), n) <= n;
		}

		// Stage 1 of liftprimerfast (design 2026-12-04-tas-elevator-optimizations, 10): value = key | opposite << 4,
		// m_run.lift_fast_lead the lead (-1: auto). True when the release is due (logged, the lead reset) or when the
		// motion test has failed on the ground after the lockout for 60 ticks in a row (the stop requested). waiting:
		// the call of a wait (the motion count runs only there; the cell's own test in its tick is the wait's tick 0).
		bool FastReleaseTest(CEntityAlive* actor, int value, bool waiting)
		{
			if (!actor)
				return false;
			const unsigned key = unsigned(value) & 15u;
			const unsigned opposite = (unsigned(value) >> 4) & 15u;
			Fvector velocity;
			actor->PHGetLinearVell(velocity);
			const bool on_ground = !actor->get_physics_airborne();
			const bool blocked = actor->get_jump_blocked() ? true : false;
			// The limit covers lead= up to 100 (a lockout longer than the limit reads limit + 1).
			const int left = tasl::LockoutTicksLeft(actor->get_jump_time(), LockoutDt(), 200);
			strafe_model::Vec3 k, o;
			strafe_model::KeyVector(key, actor->get_model_yaw(), 0.f, k);
			strafe_model::KeyVector(opposite, actor->get_model_yaw(), 0.f, o);
			const bool log = !(m_session_active && m_run.started_by_editor);
			if (tasl::FastReleaseReady(on_ground, blocked, velocity.x, velocity.z, k.x, k.z, o.x, o.z, left, m_run.lift_fast_lead)) {
				if (log) {
					const double vh = _sqrt(double(velocity.x) * double(velocity.x) + double(velocity.z) * double(velocity.z));
					Msg("%s liftprimerfast release vh=%.4f lockout=%d predicted window=%d", TAS_LOG_PREFIX, vh, left,
						tasl::WindowDelay(velocity.x, velocity.z));
				}
				m_run.lift_fast_lead = -1;
				m_run.lift_fast_fail = 0;
				return true;
			}
			// The motion test of the release rule fails on the ground after the lockout: counted; a body too slow to
			// test (a wall that blocks the key) waits, as liftprimer does.
			const double x = velocity.x;
			const double z = velocity.z;
			const bool moving = _sqrt(x * x + z * z) >= 0.05;
			const bool along = x * double(k.x) + z * double(k.z) > 0.0 && x * double(o.x) + z * double(o.z) < 0.0;
			if (on_ground && left == 0 && moving && !along)
				++m_run.lift_fast_fail;
			else
				m_run.lift_fast_fail = 0;
			if (waiting && m_run.lift_fast_fail >= 60) {
				string256 reason;
				sprintf_s(reason, sizeof(reason), "liftprimerfast: the motion does not point along %s against %s", tasg::detail::key_set_text(key).c_str(),
					tasg::detail::key_set_text(opposite).c_str());
				if (log)
					Msg("%s %s", TAS_LOG_PREFIX, reason);
				RequestLiftStop("liftprimerfast", reason);
				return true;
			}
			return false;
		}

		// Stage 1 of liftprimer (design 6.2): on the ground, moving, and the lockout ends within lead ticks.
		static bool JumpLeadReady(CEntityAlive* actor, int lead)
		{
			if (!actor || actor->get_physics_airborne() || actor->get_jump_blocked())
				return false;
			Fvector velocity;
			actor->PHGetLinearVell(velocity);
			const double speed = _sqrt(double(velocity.x) * double(velocity.x) + double(velocity.z) * double(velocity.z));
			return speed >= 0.05 && JumpLockoutEndsWithin(actor->get_jump_time(), lead);
		}

		bool ResolveWaitLockstep(bool advancing)
		{
			bool resolved = false;
			switch (m_run.wait_kind)
			{
			case eWaitNone:
				return true;
			case eWaitPH:
				resolved = advancing && m_run.step_count_at_tick >= m_run.wait_target_step;
				break;
			case eWaitMS:
				if (m_run.wait_ms_ui_domain)
					resolved = (m_run.ui_frame + m_run.tick) >= m_run.wait_target_ui_frame;
				else
					resolved = advancing && m_run.logical_ms >= m_run.wait_target_ms;
				break;
			case eWaitLevelChange:
				// Resolved on an advancing or a UI frame alike: the answer comes from the frame top.
				resolved = m_lc_gate_resolved;
				if (resolved)
					m_lc_gate_resolved = false;
				break;
			case eWaitLoadingStage:
				resolved =
					(m_run.loading_active && m_run.current_load_max_stage >= m_run.wait_loading_stage) ||
					(m_run.program_recent_load_stage_available && m_run.program_recent_load_stage >= m_run.wait_loading_stage);
				break;
			case eWaitAirborne:
				resolved = advancing && m_runtime_actor && m_runtime_actor->get_physics_airborne();
				break;
			case eWaitGround:
				resolved = advancing && m_runtime_actor && !m_runtime_actor->get_physics_airborne();
				break;
			case eWaitZone:
				if (advancing && m_runtime_actor_position_valid && m_run.wait_zone_index >= 0 && m_run.wait_zone_index < (int)m_active_program.zones.size()) {
					const STASZone& zone = m_active_program.zones[m_run.wait_zone_index];
					const u32 capacity = sizeof(m_run.step_pos) / sizeof(m_run.step_pos[0]);
					bool has_prev = m_run.wait_zone_has_last_position;
					Fvector prev = m_run.wait_zone_last_position;
					for (u32 i = 0; i < m_run.step_pos_count && !resolved; ++i) {
						const Fvector& sample = m_run.step_pos[(m_run.step_pos_head + i) % capacity];
						if (ContainsZonePoint(zone, sample) || (has_prev && SegmentIntersectsZone(zone, prev, sample)))
							resolved = true;
						prev = sample;
						has_prev = true;
					}
					const Fvector& actor_position = m_runtime_actor_position;
					if (!resolved && (ContainsZonePoint(zone, actor_position) || (has_prev && SegmentIntersectsZone(zone, prev, actor_position))))
						resolved = true;
					m_run.wait_zone_last_position = actor_position;
					m_run.wait_zone_has_last_position = true;
					if (resolved) {
						m_run.wait_zone_index = -1;
						m_run.wait_zone_has_last_position = false;
					}
				}
				break;
			default:
				resolved = advancing && ResolveLiftWait();
				break;
			}
			if (!resolved)
				return false;
			if (!(m_run.wait_kind == eWaitMS && !m_run.wait_ms_ui_domain))
				m_run.wait_base_valid = false;
			m_run.wait_kind = eWaitNone;
			return true;
		}

		bool ContainsZonePoint(const STASZone& zone, const Fvector& position) const
		{
			return tasg::ZoneContainsPoint(::to_grammar(zone), ::to_grammar(position));
		}

		bool SegmentIntersectsZone(const STASZone& zone, const Fvector& start, const Fvector& end) const
		{
			return tasg::ZoneSegmentIntersects(::to_grammar(zone), ::to_grammar(start), ::to_grammar(end));
		}

		// Ruling S-62: a lift token that cannot go on asks for the stop where it finds that (a wait test returns true
		// with it, StartLiftAccel sets it while its cell runs); ExecuteReadyCells stops the script in the same tick.
		void RequestLiftStop(LPCSTR token, LPCSTR reason)
		{
			if (m_stop_request_token)
				return;
			m_stop_request_token = token;
			m_stop_request_reason = reason;
			m_run.lift_on = false;
		}

		// A dead actor (design 2026-12-04-tas-elevator-optimizations, 9): not alive, or its physics character no
		// longer exists (get_physics_jumping() then reads false).
		static bool ActorDead(CEntityAlive* actor)
		{
			return !actor->g_Alive() || !actor->get_physics_character_exists();
		}

		// The lift watch (design 2026-12-04-tas-elevator-optimizations, 9), on every advancing tick of a running program
		// before the wait is resolved, from the state after the last step: a lift step sets lift_on; while it is on, a
		// landing, a direction change or a broken law ends it with a line, a death stops the script, and a contact that
		// took health logs a line.
		void UpdateLiftWatch(CEntityAlive* actor)
		{
			m_lift_watch_end = 0;
			if (!actor) {
				// No actor (a level change): the lift ends without a line; the next actor's first step is no law break.
				m_run.lift_prev_valid = false;
				m_run.lift_on = false;
				return;
			}
			Fvector velocity, accel, position;
			actor->PHGetLinearVell(velocity);
			actor->get_physics_control_accel(accel);
			actor->get_physics_body_position(position);
			const bool alive = !ActorDead(actor);
			const bool jumping = actor->get_physics_jumping();
			const bool held = _sqrt(accel.x * accel.x + accel.z * accel.z) > 0.1f;
			const double proj = double(accel.x) * double(velocity.x) + double(accel.z) * double(velocity.z);
			// Without the step before no step is a lift step (a jump of 1 m/s is far outside the law's tolerance).
			const double dvy = m_run.lift_prev_valid ? double(velocity.y) - double(m_run.lift_prev_vy) : 1.0;
			const float health = actor->get_health();
			const int step = tasl::LiftWatchStep(alive, jumping, held, proj, dvy);
			const bool log = !(m_session_active && m_run.started_by_editor);
			const double y = double(position.y);
			const double s = -double(velocity.y);
			const bool was_on = m_run.lift_on;
			// A liftexit() whose wait resolves in this tick (the crouch bit is clear, ResolveLiftWait) ended the lift by
			// its stand-up: that end is the exit's, not one to name.
			const bool exit_resolves = m_run.wait_kind == eWaitLiftExit && !(actor->get_mstate() & ACTOR_DEFS::mcCrouch);
			// The engine's hit of this step's contact (about 0.43 of it comes off the health a tick later).
			if (was_on && actor->get_contact_health_lost() > 0.f && log)
				Msg("%s lift contact: s=%.4f hit %.4f (health %.4f)", TAS_LOG_PREFIX, double(actor->get_contact_speed()),
					double(actor->get_contact_health_lost()), double(health));
			// The raw outcome of the last step, on every tick, also before the watch saw the lift's first step: a liftturn
			// that starts at the engage (liftprimer(...);liftturn(...), lift_on still false) reads a broken first step.
			m_lift_watch_end = step;
			if (was_on) {
				switch (step)
				{
				case tasl::eWatchDied:
					if (log)
						Msg("%s lift: the actor died at y=%.4f s=%.4f", TAS_LOG_PREFIX, y, s);
					RequestLiftStop("lift", "lift: the actor died");
					break;
				case tasl::eWatchLanded:
				case tasl::eWatchDirection:
				case tasl::eWatchLaw:
					// A held step of an actor that is not in the air: a contact threw it (liftturn's cause).
					if (log && !exit_resolves)
						Msg("%s lift: ended (%s) at y=%.4f s=%.4f", TAS_LOG_PREFIX,
							step == tasl::eWatchLanded ? "landed" : !actor->get_physics_airborne() ? "touched a solid"
							: step == tasl::eWatchDirection ? "direction change" : "the law broke", y, s);
					m_run.lift_on = false;
					break;
				default:
					break;
				}
			}
			else if (step == tasl::eWatchLiftStep)
				m_run.lift_on = true;
			m_run.lift_prev_valid = true;
			m_run.lift_prev_vy = velocity.y;
			m_run.lift_prev_health = health;
		}

		// The key check (design 2026-12-04-tas-elevator-optimizations, 9): true when the velocity is no lift residual
		// (each component below 1.084e-19 in size and not both 0, after the jump), or when the control vector of keys
		// with the model yaw points against it (proj < 0, in double). best: the single key with the largest margin.
		static bool LiftKeyHolds(CEntityAlive* actor, unsigned keys, unsigned* best)
		{
			Fvector velocity;
			actor->PHGetLinearVell(velocity);
			const float yaw = actor->get_model_yaw();
			if (best)
				*best = tasturn::BestSingleKey(yaw, yaw, yaw, double(velocity.x), double(velocity.z));
			const bool residual = _abs(velocity.x) < 1.084e-19f && _abs(velocity.z) < 1.084e-19f
				&& (velocity.x != 0.f || velocity.z != 0.f);
			if (!residual)
				return true;
			strafe_model::Vec3 dir;
			if (!strafe_model::KeyVector(keys, yaw, 0.f, dir))
				return false;
			return double(dir.x) * double(velocity.x) + double(dir.z) * double(velocity.z) < 0.0;
		}

		static xr_string KeyCheckReason(LPCSTR token, unsigned keys, unsigned best)
		{
			string256 reason;
			sprintf_s(reason, sizeof(reason), "%s: %s does not point against the residual (the lift holds with %s)", token,
				tasg::detail::key_set_text(keys).c_str(), tasg::detail::key_set_text(best).c_str());
			return xr_string(reason);
		}

		// The key mask of a liftbounce from the cells after its opLiftBase (ip: the next cell): an optional ceiling
		// cell, then its hold cells (value 1).
		unsigned BounceKeyMask(u32 ip) const
		{
			static const int opcodes[4] = { opHoldForward, opHoldBack, opHoldMoveLeft, opHoldMoveRight };
			const u32 size = (u32)m_active_program.cells.size();
			if (ip < size && m_active_program.cells[ip].opcode == opLiftCeiling)
				++ip;
			unsigned mask = 0;
			for (; ip < size; ++ip) {
				const STASCell& cell = m_active_program.cells[ip];
				unsigned bit = 0;
				for (int i = 0; i < 4; ++i)
					if (cell.opcode == opcodes[i])
						bit = 1u << i;
				if (!bit || cell.value < 0.5f || (mask & bit))
					break;
				mask |= bit;
			}
			return mask;
		}

		bool StopByRequest()
		{
			if (!m_stop_request_token)
				return false;
			if (!(m_session_active && m_run.started_by_editor))
				Msg("%s script stopped by %s", TAS_LOG_PREFIX, m_stop_request_token);
			Stop(true);
			UpdateUncrouchReissue();
			return true;
		}

		void ExecuteReadyCells()
		{
			if (StopByRequest())
				return;
			const u32 execution_limit = _max<u32>(16, (u32)m_active_program.cells.size() + 1);
			u32 executed = 0;
			while (m_run.running && m_run.wait_kind == eWaitNone && m_run.ip < m_active_program.cells.size() && executed < execution_limit && !AtBreakCell()
				&& !m_stop_request_token && !g_tas_hard_reload_busy) {
				RunCheckAtLevelEnd();
				const STASCell cell = m_active_program.cells[m_run.ip++];
				ExecuteCell(cell);
				++executed;
			}
			if (StopByRequest())
				return;
			RunCheckAtLevelEnd();
			if (m_run.running && m_run.ip >= m_active_program.cells.size() && m_run.wait_kind == eWaitNone && !AtBreakCell()) {
				if (!(m_session_active && m_run.started_by_editor))
					Msg("%s script finished", TAS_LOG_PREFIX);
				if (m_tick_report_active) {
					m_tick_report_finished = true;
					m_tick_report_size = (u32)m_active_program.cells.size();
				}
				m_stop_finished = true;
				Stop(true);
				m_stop_finished = false;
			}
			UpdateUncrouchReissue();
		}

		bool AtBreakCell() const
		{
			return m_break_cell != u32(-1) && m_run.ip == m_break_cell;
		}

		void ExecuteCell(const STASCell& cell)
		{
			// Ruling S-12: the lift tokens count ticks of one physics step; warn once per program otherwise.
			// The lift cells are 212 to 230 and 232 to 237 (231 is levelchange).
			if (((cell.opcode >= opWaitVelHAbove && cell.opcode <= opLiftCeiling) || (cell.opcode >= opLiftPrimerFast && cell.opcode <= opLiftLazy))
				&& !m_lift_lockstep_warned && g_tas_lockstep != 1) {
				m_lift_lockstep_warned = true;
				if (!(m_session_active && m_run.started_by_editor))
					Msg("%s lift tokens assume tas_lockstep 1 (now %d)", TAS_LOG_PREFIX, g_tas_lockstep);
			}
			// A pulse of a frozen run (design 2026-11-25-tas-pulses-keep-prediction, 6): the session decides whether it is
			// dispatched; a pulse it leaves out is neither pressed nor released. The ip is already past the cell.
			if (cell.opcode >= opTriggerInventory && cell.opcode <= opTriggerMouse2Click && g_tas_world_frozen && m_session_active
				&& m_observer && !m_observer->OnFrozenPulse(cell.opcode))
				return;
			switch (cell.opcode)
			{
			case opHoldCrouch:
			case opHoldMoveLeft:
			case opHoldMoveRight:
			case opHoldForward:
			case opHoldBack:
			case opHoldWalk:
			case opHoldLeft:
			case opHoldRight:
			case opHoldUp:
			case opHoldDown:
			case opHoldLeanLeft:
			case opHoldLeanRight:
			case opHoldFire:
			case opHoldZoom:
			case opHoldJump:
			case opHoldAutosprint:
				SetHoldState(cell.opcode, cell.value != 0.f, false);
				break;
			case opTriggerInventory:
				PulseAction(kINVENTORY);
				break;
			case opTriggerMedkit:
				PulseAction(kUSE_MEDKIT);
				break;
			case opTriggerBandage:
				PulseAction(kUSE_BANDAGE);
				break;
			case opTriggerSprint:
				PulseAction(kSPRINT_TOGGLE);
				break;
			case opTriggerDrop:
				PulseAction(kDROP);
				break;
			case opTriggerQuicksave:
				PulseAction(kQSAVE);
				break;
			case opTriggerQuickload:
				SetOwnsLevel(false);
				PulseAction(kQLOAD);
				break;
			case opTriggerJump:
				PulseAction(kJUMP);
				break;
			case opTriggerKnife:
				PulseAction(kWPN_1);
				break;
			case opTriggerPistol:
				PulseAction(kWPN_2);
				break;
			case opTriggerRifle:
				PulseAction(kWPN_3);
				break;
			case opTriggerNade:
				PulseAction(kWPN_4);
				break;
			case opTriggerBinoc:
				PulseAction(kWPN_5);
				break;
			case opTriggerBolt:
				PulseAction(kWPN_6);
				break;
			case opTriggerReload:
				PulseAction(kWPN_RELOAD);
				break;
			case opTriggerAmmoType:
				PulseAction(kWPN_NEXT);
				break;
			case opTriggerLauncher:
				PulseAction(kWPN_FUNC);
				break;
			case opTriggerUse:
				PulseAction(kUSE);
				break;
			case opTriggerPause:
				PulseAction(kPAUSE);
				break;
			case opTriggerEscape:
				PulseAction(kQUIT);
				break;
			case opTriggerFiremode:
				PulseAction(kWPN_FIREMODE_NEXT);
				break;
			case opTriggerTimeAccel:
				PulseAction(kTIMEACCEL);
				break;
			case opTriggerTimeDecel:
				PulseAction(kTIMEDECCEL);
				break;
			case opTriggerMouse1Click:
				PulseMouseButton(0);
				break;
			case opTriggerMouse2Click:
				PulseMouseButton(1);
				break;
			case opWaitPH:
				m_run.wait_kind = eWaitPH;
				if (m_run.lockstep_active) {
					m_run.wait_target_step = m_run.step_count_at_tick + (u64)iCeil(_max(0.f, cell.value));
					if (g_tas_lockstep > 1 && (iFloor(cell.value) % g_tas_lockstep) != 0 && !m_run.waitph_rounding_warned) {
						Msg("%s waitPH(%d) is not a multiple of tas_lockstep %d: the wait rounds up to a tick boundary", TAS_LOG_PREFIX, iFloor(cell.value), g_tas_lockstep);
						m_run.waitph_rounding_warned = true;
					}
				}
				else
					m_run.wait_target_step = tas_wait_step() + (u64)iCeil(_max(0.f, cell.value));
				break;
			case opWaitMS:
				m_run.wait_kind = eWaitMS;
				if (m_run.lockstep_active) {
					if (ui_wait_domain()) {
						m_run.wait_ms_ui_domain = true;
						m_run.wait_target_ui_frame = (m_run.ui_frame + m_run.tick) + (u64)iCeil(_max(0.f, cell.value) / float(TASLockstepTickMs()));
					}
					else {
						m_run.wait_ms_ui_domain = false;
						const u32 base = m_run.wait_base_valid ? m_run.wait_base_ms : m_run.logical_ms;
						m_run.wait_target_ms = base + u32(_max(0.f, cell.value) + 0.5f);
						m_run.wait_base_ms = m_run.wait_target_ms;
						m_run.wait_base_valid = true;
					}
				}
				else
					m_run.wait_target_time_sec = m_runtime_time_global_sec + _max(0.f, cell.value) * 0.001f;
				break;
			case opCursorX:
				set_cursor_axis(true, cell.value);
				break;
			case opCursorY:
				set_cursor_axis(false, cell.value);
				break;
			case opWaitLoadingStage:
				m_run.wait_kind = eWaitLoadingStage;
				m_run.wait_loading_stage = iFloor(_max(0.f, cell.value) + 0.5f);
				break;
			case opYawSpeed:
				m_run.yaw_speed_override = true;
				m_run.yaw_speed_deg = _abs(cell.value);
				ResetYawAnchor();
				break;
			case opPitchSpeed:
				m_run.pitch_speed_override = true;
				m_run.pitch_speed_deg = _abs(cell.value);
				ResetPitchAnchor();
				break;
			case opYawAbsolute:
				{
					CEntityAlive* actor = get_actor();
					if (actor) {
						actor->set_camera_yaw(angle_normalize_signed(float_to_radians(cell.value)));
						ResetYawAnchor();
					}
				}
				break;
			case opPitchAbsolute:
				{
					CEntityAlive* actor = get_actor();
					if (actor) {
						actor->set_camera_pitch(angle_normalize_signed(float_to_radians(cell.value)));
						ResetPitchAnchor();
					}
				}
				break;
			case opWaitAirborne:
				m_run.wait_kind = eWaitAirborne;
				break;
			case opWaitGround:
				m_run.wait_kind = eWaitGround;
				break;
			case opWaitZone:
				m_run.wait_kind = eWaitZone;
				m_run.wait_zone_index = iFloor(cell.value + 0.5f);
				m_run.wait_zone_has_last_position = m_runtime_actor_position_valid;
				if (m_runtime_actor_position_valid)
					m_run.wait_zone_last_position = m_runtime_actor_position;
				break;
			case opWaitVelHAbove:
			case opWaitVelHBelow:
			case opWaitVelVAbove:
			case opWaitVelVBelow:
				m_run.wait_kind = cell.opcode == opWaitVelHAbove ? eWaitVelHAbove : cell.opcode == opWaitVelHBelow ? eWaitVelHBelow
					: cell.opcode == opWaitVelVAbove ? eWaitVelVAbove : eWaitVelVBelow;
				m_run.wait_value = cell.value;
				break;
			case opWaitJumpLead:
				// Tested in the tick its cell runs (design 6.2): when it holds, the next cell runs in this tick.
				if (!JumpLeadReady(m_runtime_actor, iFloor(cell.value + 0.5f))) {
					m_run.wait_kind = eWaitJumpLead;
					m_run.wait_value = cell.value;
				}
				break;
			case opLiftFastLead:
				m_run.lift_fast_lead = iFloor(cell.value + 0.5f);
				break;
			case opWaitFastRelease:
				{
					// <opposite> is released in tick T (the arrival key of "arrive with forward, brake with back"; held
					// with <key> the two cancel and the actor stands).
					const unsigned value = unsigned(iFloor(cell.value + 0.5f));
					SetMoveKeys(((value >> 4) & 15u) & ~(value & 15u), false);
				}
				// Tested in the tick its cell runs, as cell 228: when the release is due, the next cell runs in this tick.
				m_run.lift_fast_fail = 0;
				if (!FastReleaseTest(m_runtime_actor, iFloor(cell.value + 0.5f), false)) {
					m_run.wait_kind = eWaitFastRelease;
					m_run.wait_value = cell.value;
				}
				break;
			case opWaitLiftWindow:
				m_run.wait_kind = eWaitLiftWindow;
				m_run.wait_value = cell.value;
				m_run.lift_wait_ticks = 0;
				break;
			case opWaitStartHeight:
				m_run.wait_kind = eWaitStartHeight;
				m_run.wait_value = cell.value;
				break;
			case opLiftBase:
				{
					Fvector position;
					position.set(0.f, 0.f, 0.f);
					if (m_runtime_actor)
						m_runtime_actor->get_physics_body_position(position);
					m_run.lift_base_y = position.y;
					m_run.lift_has_ceiling = false;
					// The key check (design 2026-12-04-tas-elevator-optimizations, 9): the key is the mask of the hold
					// cells that follow (after an optional ceiling cell).
					const unsigned keys = BounceKeyMask(m_run.ip);
					unsigned best = 0;
					if (m_runtime_actor && keys && !LiftKeyHolds(m_runtime_actor, keys, &best)) {
						const xr_string reason = KeyCheckReason("liftbounce", keys, best);
						if (!(m_session_active && m_run.started_by_editor))
							Msg("%s %s", TAS_LOG_PREFIX, reason.c_str());
						RequestLiftStop("liftbounce", reason.c_str());
					}
				}
				break;
			case opWaitRiseRel:
				// ceiling= (ruling S-71): the body above it stops the script; a held step that would end above it
				// ends the hold phase in the tick the gate's cell runs (the release, the next cell, runs in this tick).
				if (m_run.lift_has_ceiling && m_runtime_actor) {
					tasl::SLiftParams p;
					tasl::SLiftState state;
					LiftInputs(m_runtime_actor, p, state);
					if (BounceAboveCeiling(state))
						break;
					if (tasl::LiftStep(state, true, p).y > double(m_run.lift_ceiling))
						break;
				}
				m_run.wait_kind = eWaitRise;
				m_run.wait_value = cell.value;
				break;
			case opWaitFallRel:
				m_run.wait_kind = eWaitFall;
				m_run.wait_value = cell.value;
				break;
			case opLiftCeiling:
				m_run.lift_ceiling = cell.value;
				m_run.lift_has_ceiling = true;
				break;
			case opWaitLevelChange:
				// The gate answers the change-level box with n and goes on once that answer is delivered.
				m_run.wait_value = cell.value;
				m_lc_gate_resolved = false;
				m_run.wait_kind = eWaitLevelChange;
				break;
			case opWaitLiftExit:
				// The lift key stays held: the step after the stand-up needs it (design 4.2).
				SetHoldState(opHoldCrouch, false, false);
				m_run.wait_kind = eWaitLiftExit;
				break;
			case opLiftKey:
				m_run.lift_key = iFloor(cell.value + 0.5f);
				m_run.lift_has_floor = false;
				m_run.lift_has_cap = false;
				m_run.lift_has_final = false;
				m_run.lift_has_ceiling = false;
				m_run.lift_lazy = false;
				m_run.lift_lost = false;
				m_run.lift_pred_valid = false;
				break;
			case opLiftFloor:
				m_run.lift_floor = cell.value;
				m_run.lift_has_floor = true;
				break;
			case opLiftCap:
				m_run.lift_cap = cell.value;
				m_run.lift_has_cap = true;
				break;
			case opLiftFinal:
				m_run.lift_final = cell.value;
				m_run.lift_has_final = true;
				break;
			case opLiftLazy:
				m_run.lift_lazy = true;
				break;
			case opWaitLiftAccel:
				StartLiftAccel(cell.value);
				break;
			case opLiftTurnKey:
				m_run.lift_turn_key = iFloor(cell.value + 0.5f);
				break;
			case opWaitLiftTurn:
				StartLiftTurn(cell.value);
				break;
			case opConsoleCommand:
				{
					const int index = iFloor(cell.value + 0.5f);
					if (index >= 0 && index < (int)m_active_program.console_commands.size()) {
						LPCSTR command = m_active_program.console_commands[index].c_str();
						if (!m_session_active || session_console_allowed(command))
							Console->Execute(command);
					}
				}
				break;
			default:
				break;
			}
		}

		void PulseAction(EGameActions action)
		{
			process_action_press(action);
			SchedulePulseReleaseAction(action);
		}

		void PulseMouseButton(int button)
		{
			dispatch_mouse_press(button);
			SchedulePulseReleaseMouse(button);
		}

		void SetHoldState(int opcode, bool enabled, bool force_release_only)
		{
			bool* state = 0;
			EGameActions action = kNOTBINDED;
			switch (opcode)
			{
			case opHoldCrouch: state = &m_run.hold_crouch; action = kCROUCH; break;
			case opHoldMoveLeft: state = &m_run.hold_moveleft; action = kL_STRAFE; break;
			case opHoldMoveRight: state = &m_run.hold_moveright; action = kR_STRAFE; break;
			case opHoldForward: state = &m_run.hold_forward; action = kFWD; break;
			case opHoldBack: state = &m_run.hold_back; action = kBACK; break;
			case opHoldWalk: state = &m_run.hold_walk; action = kACCEL; break;
			case opHoldLeft: state = &m_run.hold_left; action = kLEFT; break;
			case opHoldRight: state = &m_run.hold_right; action = kRIGHT; break;
			case opHoldUp: state = &m_run.hold_up; action = kUP; break;
			case opHoldDown: state = &m_run.hold_down; action = kDOWN; break;
			case opHoldLeanLeft: state = &m_run.hold_leanleft; action = kL_LOOKOUT; break;
			case opHoldLeanRight: state = &m_run.hold_leanright; action = kR_LOOKOUT; break;
			case opHoldFire: state = &m_run.hold_fire; action = kWPN_FIRE; break;
			case opHoldZoom: state = &m_run.hold_zoom; action = kWPN_ZOOM; break;
			case opHoldJump: state = &m_run.hold_jump; action = kJUMP; break;
			case opHoldAutosprint:
				m_run.autosprint_enabled = enabled;
				if (!enabled)
					process_action_release(kSPRINT_TOGGLE);
				else
					TryPulseAutosprintNow();
				return;
			default:
				return;
			}

			if (!state)
				return;
			if (*state == enabled && !force_release_only)
				return;

			if (force_release_only || !enabled) {
				if (opcode == opHoldLeft || opcode == opHoldRight)
					ResetYawAnchor();
				if (opcode == opHoldUp || opcode == opHoldDown)
					ResetPitchAnchor();
				if (*state || force_release_only)
					process_action_release(action);
				*state = false;
				return;
			}

			*state = true;
			if (opcode == opHoldLeft || opcode == opHoldRight)
				ResetYawAnchor();
			if (opcode == opHoldUp || opcode == opHoldDown)
				ResetPitchAnchor();
			process_action_press(action);
			if (m_run.autosprint_enabled && (opcode == opHoldForward || opcode == opHoldMoveLeft || opcode == opHoldMoveRight))
				TryPulseAutosprintNow();
		}

	private:
		// The answer latched for the frame top (design 2026-11-24-tas-levelchange-gate). Deliberately not part of SRun and
		// not saved by the execution state; the editor's checkpoints get it in a later task.
		struct SLevelChangePending
		{
			u16		id;
			int		answer;
			bool	valid;
		};

		// Everything that belongs to one run of a program: the execution state that the editor
		// saves and loads (TASEdExecStateSave), and the per-frame view of the clocks it uses.
		struct SRun
		{
			bool	running;
			u32	ip;
			ETASWaitKind	wait_kind;
			u64	wait_target_step;
			float	wait_target_time_sec;
			int	wait_loading_stage;
			bool	loading_active;
			int	current_load_max_stage;
			int	last_completed_load_stage;
			int	program_recent_load_stage;
			bool	program_recent_load_stage_available;
			int	wait_zone_index;
			bool	wait_zone_has_last_position;
			Fvector	wait_zone_last_position;
			// The lift tokens (design 2026-11-21-tas-elevator, 3.4): the threshold of a velH/velV wait, the
			// base of the relative height gates, the parameters and the plan of liftaccel.
			float	wait_value;
			float	lift_base_y;
			int	lift_key;
			bool	lift_has_floor;
			float	lift_floor;
			bool	lift_has_cap;
			float	lift_cap;
			bool	lift_has_final;
			float	lift_final;
			float	lift_target;
			float	lift_v_plan;
			bool	lift_pred_valid;
			float	lift_pred_s;
			bool	lift_lost;
			int	lift_wait_ticks;		// ticks of the current lift window wait (the stop after 60 ticks, ruling S-62)
			bool	lift_has_ceiling;		// ceiling= of liftaccel and liftbounce (cell 230, ruling S-73)
			float	lift_ceiling;
			bool	lift_lazy;				// lazyheight= of liftaccel (cell 237): the wait resolves once the build is done
			int	lift_fast_lead;			// lead= of liftprimerfast (cell 234); -1: auto (the predicted window delay + 3)
			int	lift_fast_fail;			// ticks in a row the fast primer's motion test failed after the lockout (stop at 60)
			// The lift watch (design 2026-12-04-tas-elevator-optimizations, 9): a lift step seen and not ended since,
			// and the vertical speed and the health after the step before (valid from the second watched tick).
			bool	lift_on;
			bool	lift_prev_valid;
			float	lift_prev_vy;
			float	lift_prev_health;		// kept and transferred; no line reads it since the contact line logs the engine's hit
			// liftturn (design 2026-12-04-tas-elevator-optimizations, 6): key= (cell 236, cleared when the turn ends), the
			// target model yaw (radians), the ticks since its cell, the keys the turn holds, and its last torso write.
			int	lift_turn_key;
			float	lift_turn_target;
			int	lift_turn_ticks;
			int	lift_turn_keys_held;
			float	lift_turn_torso;
			bool	lockstep_active;
			bool	tick_advancing;
			u64	tick;
			u64	ui_frame;
			u32	logical_ms;
			u64	step_count_at_tick;
			Fvector	step_pos[64];
			u32	step_pos_head;
			u32	step_pos_count;
			u32	wait_target_ms;
			u64	wait_target_ui_frame;
			bool	wait_ms_ui_domain;
			bool	wait_base_valid;
			u32	wait_base_ms;
			bool	legacy_warned;
			bool	waitph_rounding_warned;
			bool	autosprint_enabled;
			bool	yaw_speed_override;
			bool	pitch_speed_override;
			float	yaw_speed_deg;
			float	pitch_speed_deg;
			bool	hold_crouch;
			bool	hold_moveleft;
			bool	hold_moveright;
			bool	hold_forward;
			bool	hold_back;
			bool	hold_walk;
			bool	hold_left;
			bool	hold_right;
			bool	hold_up;
			bool	hold_down;
			bool	hold_leanleft;
			bool	hold_leanright;
			bool	hold_fire;
			bool	hold_zoom;
			bool	hold_jump;
			u64	last_look_update_step;
			u32	last_look_update_time_ms;
			bool	yaw_anchor_valid;
			int	yaw_anchor_direction;
			float	yaw_anchor_time_sec;
			float	yaw_anchor_speed_deg;
			float	yaw_anchor_angle;
			u32	yaw_anchor_ms;
			bool	pitch_anchor_valid;
			int	pitch_anchor_direction;
			float	pitch_anchor_time_sec;
			float	pitch_anchor_speed_deg;
			float	pitch_anchor_angle;
			u32	pitch_anchor_ms;
			u64	last_autosprint_step;
			u64	last_autosprint_tick;
			xr_vector<STASPulseRelease>	pending_releases;
			bool	started_by_editor;
			bool	strafebot_saved;			// spec A7: the values below are put back when this run stops
			xr_string	strafebot_values[kStrafebotValueCount];		// kStrafebotValueNames' console values at the program's start

			SRun() :
				running(false),
				ip(0),
				wait_kind(eWaitNone),
				wait_target_step(0),
				wait_target_time_sec(0.f),
				wait_loading_stage(0),
				loading_active(false),
				current_load_max_stage(0),
				last_completed_load_stage(0),
				program_recent_load_stage(0),
				program_recent_load_stage_available(false),
				wait_zone_index(-1),
				wait_zone_has_last_position(false),
				wait_value(0.f),
				lift_base_y(0.f),
				lift_key(0),
				lift_has_floor(false),
				lift_floor(0.f),
				lift_has_cap(false),
				lift_cap(0.f),
				lift_has_final(false),
				lift_final(0.f),
				lift_target(0.f),
				lift_v_plan(0.f),
				lift_pred_valid(false),
				lift_pred_s(0.f),
				lift_lost(false),
				lift_wait_ticks(0),
				lift_has_ceiling(false),
				lift_ceiling(0.f),
				lift_lazy(false),
				lift_fast_lead(-1),
				lift_fast_fail(0),
				lift_on(false),
				lift_prev_valid(false),
				lift_prev_vy(0.f),
				lift_prev_health(0.f),
				lift_turn_key(0),
				lift_turn_target(0.f),
				lift_turn_ticks(0),
				lift_turn_keys_held(0),
				lift_turn_torso(0.f),
				lockstep_active(false),
				tick_advancing(false),
				tick(0),
				ui_frame(0),
				logical_ms(0),
				step_count_at_tick(0),
				step_pos_head(0),
				step_pos_count(0),
				wait_target_ms(0),
				wait_target_ui_frame(0),
				wait_ms_ui_domain(false),
				wait_base_valid(false),
				wait_base_ms(0),
				legacy_warned(false),
				waitph_rounding_warned(false),
				autosprint_enabled(false),
				yaw_speed_override(false),
				pitch_speed_override(false),
				yaw_speed_deg(0.f),
				pitch_speed_deg(0.f),
				hold_crouch(false),
				hold_moveleft(false),
				hold_moveright(false),
				hold_forward(false),
				hold_back(false),
				hold_walk(false),
				hold_left(false),
				hold_right(false),
				hold_up(false),
				hold_down(false),
				hold_leanleft(false),
				hold_leanright(false),
				hold_fire(false),
				hold_zoom(false),
				hold_jump(false),
				last_look_update_step(0),
				last_look_update_time_ms(0),
				yaw_anchor_valid(false),
				yaw_anchor_direction(0),
				yaw_anchor_time_sec(0.f),
				yaw_anchor_speed_deg(0.f),
				yaw_anchor_angle(0.f),
				yaw_anchor_ms(0),
				pitch_anchor_valid(false),
				pitch_anchor_direction(0),
				pitch_anchor_time_sec(0.f),
				pitch_anchor_speed_deg(0.f),
				pitch_anchor_angle(0.f),
				pitch_anchor_ms(0),
				last_autosprint_step(0),
				last_autosprint_tick(0),
				started_by_editor(false),
				strafebot_saved(false)
			{}
		};

	public:
		// -----------------------------------------------------------------------------------------
		// Editor interface (TASReplayerEditor.h).

		// The script library as the game module sees it: copies, never pointers into it. Reading it never
		// stops anything: the first load of the process is LoadLibrary, which keeps a pending autostart.
		static void copy_text(char* destination, u32 capacity, LPCSTR text)
		{
			strncpy(destination, text, capacity - 1);
			destination[capacity - 1] = 0;
		}

		void EnsureLibraryRead()
		{
			if (!m_scripts_loaded)
				LoadLibrary();
		}

		u32 LibraryScriptCount()
		{
			EnsureLibraryRead();
			return (u32)m_sources.size();
		}

		bool LibraryScriptInfo(u32 index, STASEdScriptInfo& out)
		{
			EnsureLibraryRead();
			ZeroMemory(&out, sizeof(out));
			if (index >= m_sources.size())
				return false;
			const STASScriptSource& source = m_sources[index];
			copy_text(out.key, sizeof(out.key), source.lower_base_name.c_str());
			copy_text(out.path, sizeof(out.path), source.path.c_str());
			out.root = source.root;
			out.type = (int)source.type;
			copy_text(out.level_name, sizeof(out.level_name), source.configured_level_name.c_str());
			copy_text(out.level_key, sizeof(out.level_key), source.level_key.c_str());
			out.has_start_zone = source.has_start_zone ? TRUE : FALSE;
			out.start_zone = ::to_grammar(source.start_zone);
			out.autostart = source.autostart ? TRUE : FALSE;
			out.writable = WritableFile(source.path) ? TRUE : FALSE;
			out.overrides = source.overrides ? TRUE : FALSE;
			out.reload = source.reload;
			return true;
		}

		int LibraryFindScript(LPCSTR key)
		{
			EnsureLibraryRead();
			return FindScriptByName(key ? key : "");
		}

		u32 LibraryRejectedCount()
		{
			EnsureLibraryRead();
			return (u32)m_rejected.size();
		}

		bool LibraryRejectedInfo(u32 index, STASEdRejectedInfo& out)
		{
			EnsureLibraryRead();
			ZeroMemory(&out, sizeof(out));
			if (index >= m_rejected.size())
				return false;
			copy_text(out.path, sizeof(out.path), m_rejected[index].path.c_str());
			out.root = m_rejected[index].root;
			copy_text(out.reason, sizeof(out.reason), m_rejected[index].reason.c_str());
			return true;
		}

		TASProgramId CompileEditorText(LPCSTR file_bytes, u32 size, LPCSTR owner_name)
		{
			if (!file_bytes && size)
				return 0;
			// The editor's library load never stops the replayer (spec R1).
			if (!m_scripts_loaded)
				LoadLibrary();
			const xr_string owner = owner_name ? owner_name : "";
			tasg::SParsedFile file;
			tasg::ParseScriptText(std::string(file_bytes ? file_bytes : "", size), to_std(lower_copy(strip_extension(owner))), file);
			if (!file.accepted)
				return 0;
			// As CompileSource does for a library file: the file itself is on the include stack.
			xr_vector<int> stack;
			const int source_index = FindScriptByName(owner);
			if (source_index >= 0)
				stack.push_back(source_index);
			// Every program is its own heap object and never moves: pointers into it (TASEdProgramConsole) stay
			// valid until it is released.
			STASEdProgram* entry = xr_new<STASEdProgram>();
			std::vector<int> cell_token;
			CompileText(xr_string(file.event_source.c_str(), file.event_source.size()), owner.c_str(), stack, entry->program, &cell_token);
			entry->cell_token.assign(cell_token.begin(), cell_token.end());
			entry->id = m_ed_next_id++;
			m_ed_programs.push_back(entry);
			return entry->id;
		}

		const STASEdProgram* FindEditorProgram(TASProgramId id) const
		{
			for (u32 i = 0; i < m_ed_programs.size(); ++i) {
				if (m_ed_programs[i]->id == id)
					return m_ed_programs[i];
			}
			return 0;
		}

		void ReleaseEditorProgram(TASProgramId id)
		{
			for (u32 i = 0; i < m_ed_programs.size(); ++i) {
				if (m_ed_programs[i]->id == id) {
					STASEdProgram* entry = m_ed_programs[i];
					m_ed_programs.erase(m_ed_programs.begin() + i);
					xr_delete(entry);
					break;
				}
			}
			if (m_ed_armed == id)
				m_ed_armed = 0;
		}

		static int FirstDifferentCell(const STASProgram& a, const STASProgram& b)
		{
			return tasg::FirstDifferentCell(to_grammar(a), to_grammar(b));
		}

		void SetSessionActive(bool active)
		{
			if (active == m_session_active)
				return;
			if (active) {
				ClearArmedReload();		// plan 2026-11-30-level-reload-timing, R2: a session never reloads
				m_session_lockstep_before = m_lockstep_before_script;
				m_session_lockstep_set = m_lockstep_set_by_script;
				m_lockstep_before_script = 0;
				m_lockstep_set_by_script = false;
			}
			else {
				m_lockstep_before_script = m_session_lockstep_before;
				m_lockstep_set_by_script = m_session_lockstep_set;
				m_ed_armed = 0;
				m_break_cell = u32(-1);
				SetOwnsLevel(false);
			}
			m_session_active = active;
		}

		bool SessionActive() const { return m_session_active; }
		bool AutostartPending() const { return m_pending_load; }
		LPCSTR StopReason() const { return m_stop_reason.c_str(); }
		bool LiftOn() const { return m_run.running && m_run.lift_on; }

		void ArmStart(TASProgramId id)
		{
			m_ed_armed = FindEditorProgram(id) ? id : 0;
		}

		void StartArmedProgram()
		{
			if (!m_ed_armed)
				return;
			const TASProgramId id = m_ed_armed;
			m_ed_armed = 0;
			StartEditorProgram(id);
		}

		void StartEditorProgram(TASProgramId id)
		{
			const STASEdProgram* entry = FindEditorProgram(id);
			if (!entry) {
				Msg("%s editor program %d not found, nothing started", TAS_LOG_PREFIX, id);
				return;
			}
			// A copy: the Stop inside StartProgram calls the observer, which may release this program.
			const STASProgram program = entry->program;
			StartProgram(program, "editor", true, true);
		}

		void SwapProgram(TASProgramId id)
		{
			const STASEdProgram* entry = FindEditorProgram(id);
			if (entry && m_run.running)
				m_active_program = entry->program;
		}

		void SetBreakCell(u32 cell_index) { m_break_cell = cell_index; }
		// The run stands at its break cell with no wait pending (what ReportTick reports as wait kind 7).
		bool StandsAtBreakCell() const { return m_run.running && m_run.wait_kind == eWaitNone && AtBreakCell(); }

		void RefreshLibrary() { LoadLibrary(); }

		void SetObserver(ITASEdObserver* observer) { m_observer = observer; }

		void NotifySample(const STASTraceRecord& record)
		{
			if (m_session_active && m_observer)
				m_observer->OnSample(record);
		}

		void NotifyLoadingTitle()
		{
			if (m_observer)
				m_observer->OnLoadingTitle();
		}

		// The end of an advancing tick dispatch: OnTick, and OnProgramStopped(TRUE) when the program finished in it.
		void ReportTick(u32 cell_begin)
		{
			const bool finished = m_tick_report_finished;
			m_tick_report_finished = false;
			if (!m_session_active || !m_observer)
				return;
			STASEdTick tick;
			tick.tick = g_tas_tick;
			tick.step = TASReplayPhysicsCurrentStep();
			tick.cell_begin = finished || m_run.running ? cell_begin : m_run.ip;
			tick.cell_end = finished ? m_tick_report_size : m_run.ip;
			tick.ip = tick.cell_end;
			if (tick.cell_begin > tick.cell_end)
				tick.cell_begin = tick.cell_end;
			tick.wait_kind = 0;
			if (!finished && m_run.running)
				tick.wait_kind = m_run.wait_kind != eWaitNone ? (int)m_run.wait_kind : (AtBreakCell() ? 7 : 0);
			tick.running = (!finished && m_run.running) ? TRUE : FALSE;
			m_observer->OnTick(tick);
			// The observer is read again: one that ended the session inside OnTick has removed itself.
			if (finished && m_session_active && m_observer)
				m_observer->OnProgramStopped(TRUE);
		}

		// The execution state, field by field: SRun without its per-frame view of the clocks (lockstep_active,
		// tick_advancing, tick, logical_ms, step_count_at_tick) and without the dead look-update stamps; the step
		// ring in order from its oldest sample; the record of the strafebot values (strings as length and bytes);
		// pending releases with their frame relative to Device.dwFrame;
		// then the step clock of TASReplayPhysics. The stamps of the clocks go through io.stamp: the reader lists
		// them for the savestate's normalized view (TASEdExecStateStamps).
		template <class IO>
		void TransferState(IO& io, SRun& run, u64& clock_step, u32& clock_time_ms, float& clock_step_seconds, bool& clock_valid, taslc::SState& lc, bool& lc_gate_resolved)
		{
			io.flag(run.running);
			io.value(run.ip);
			int wait_kind = (int)run.wait_kind;
			io.value(wait_kind);
			if (wait_kind < (int)eWaitNone || wait_kind > (int)eWaitLiftTurn || wait_kind == 7)	// 7: the editor's break cell
				io.fail();
			run.wait_kind = (ETASWaitKind)wait_kind;
			io.stamp(run.wait_target_step, TASED_STAMP_STEP, "exec_state.wait_target_step", true, 0);
			io.value(run.wait_target_time_sec);
			// The argument of a loading-stage wait is the script item's value, the same in every boot. The three
			// counts after it count the loading titles of the boot that loaded the level (another number for each
			// kind of boot): they decide whether such a wait resolves, and the normalized view leaves them out.
			io.value(run.wait_loading_stage);
			io.flag(run.loading_active);
			io.stamp(run.current_load_max_stage, TASED_STAMP_BOOT, "exec_state.current_load_max_stage", false, 0);
			io.stamp(run.last_completed_load_stage, TASED_STAMP_BOOT, "exec_state.last_completed_load_stage", false, 0);
			io.stamp(run.program_recent_load_stage, TASED_STAMP_BOOT, "exec_state.program_recent_load_stage", false, 0);
			io.flag(run.program_recent_load_stage_available);
			io.value(run.wait_zone_index);
			io.flag(run.wait_zone_has_last_position);
			io.vector3(run.wait_zone_last_position);
			io.value(run.wait_value);
			io.value(run.lift_base_y);
			io.value(run.lift_key);
			io.flag(run.lift_has_floor);
			io.value(run.lift_floor);
			io.flag(run.lift_has_cap);
			io.value(run.lift_cap);
			io.flag(run.lift_has_final);
			io.value(run.lift_final);
			io.value(run.lift_target);
			io.value(run.lift_v_plan);
			io.flag(run.lift_pred_valid);
			io.value(run.lift_pred_s);
			io.flag(run.lift_lost);
			io.value(run.lift_wait_ticks);
			io.flag(run.lift_has_ceiling);
			io.value(run.lift_ceiling);
			io.flag(run.lift_lazy);
			io.value(run.lift_fast_lead);
			io.value(run.lift_fast_fail);
			io.flag(run.lift_on);
			io.flag(run.lift_prev_valid);
			io.value(run.lift_prev_vy);
			io.value(run.lift_prev_health);
			io.value(run.lift_turn_key);
			io.value(run.lift_turn_target);
			io.value(run.lift_turn_ticks);
			io.value(run.lift_turn_keys_held);
			io.value(run.lift_turn_torso);
			io.value(run.ui_frame);
			const u32 capacity = sizeof(run.step_pos) / sizeof(run.step_pos[0]);
			if (!io.reading()) {
				Fvector ordered[sizeof(run.step_pos) / sizeof(run.step_pos[0])];
				for (u32 i = 0; i < run.step_pos_count; ++i)
					ordered[i] = run.step_pos[(run.step_pos_head + i) % capacity];
				for (u32 i = 0; i < run.step_pos_count; ++i)
					run.step_pos[i] = ordered[i];
				run.step_pos_head = 0;
			}
			io.value(run.step_pos_count);
			if (run.step_pos_count > capacity)
				run.step_pos_count = capacity;
			run.step_pos_head = 0;
			for (u32 i = 0; i < run.step_pos_count; ++i)
				io.vector3(run.step_pos[i]);
			io.stamp(run.wait_target_ms, TASED_STAMP_MS, "exec_state.wait_target_ms", true, 0);
			io.stamp(run.wait_target_ui_frame, TASED_STAMP_TICK, "exec_state.wait_target_ui_frame", true, 0);	// the UI frames of the run plus the tick
			io.flag(run.wait_ms_ui_domain);
			io.flag(run.wait_base_valid);
			io.stamp(run.wait_base_ms, TASED_STAMP_MS, "exec_state.wait_base_ms", true, 0);
			io.flag(run.legacy_warned);
			io.flag(run.waitph_rounding_warned);
			io.flag(run.autosprint_enabled);
			io.flag(run.yaw_speed_override);
			io.flag(run.pitch_speed_override);
			io.value(run.yaw_speed_deg);
			io.value(run.pitch_speed_deg);
			io.flag(run.hold_crouch);
			io.flag(run.hold_moveleft);
			io.flag(run.hold_moveright);
			io.flag(run.hold_forward);
			io.flag(run.hold_back);
			io.flag(run.hold_walk);
			io.flag(run.hold_left);
			io.flag(run.hold_right);
			io.flag(run.hold_up);
			io.flag(run.hold_down);
			io.flag(run.hold_leanleft);
			io.flag(run.hold_leanright);
			io.flag(run.hold_fire);
			io.flag(run.hold_zoom);
			io.flag(run.hold_jump);
			io.flag(run.yaw_anchor_valid);
			io.value(run.yaw_anchor_direction);
			io.value(run.yaw_anchor_time_sec);
			io.value(run.yaw_anchor_speed_deg);
			io.value(run.yaw_anchor_angle);
			io.stamp(run.yaw_anchor_ms, TASED_STAMP_MS, "exec_state.yaw_anchor_ms", true, 0);
			io.flag(run.pitch_anchor_valid);
			io.value(run.pitch_anchor_direction);
			io.value(run.pitch_anchor_time_sec);
			io.value(run.pitch_anchor_speed_deg);
			io.value(run.pitch_anchor_angle);
			io.stamp(run.pitch_anchor_ms, TASED_STAMP_MS, "exec_state.pitch_anchor_ms", true, 0);
			io.stamp(run.last_autosprint_step, TASED_STAMP_STEP, "exec_state.last_autosprint_step", true, 0);
			io.stamp(run.last_autosprint_tick, TASED_STAMP_TICK, "exec_state.last_autosprint_tick", true, 0);
			io.flag(run.started_by_editor);
			// Spec A7: the record of the strafebot values (and tas_ignore_item_collision, tas_ghost_bullets) belongs to the run; a run restored into the running
			// program puts them back when it stops, as the run it continues would have.
			io.flag(run.strafebot_saved);
			for (u32 i = 0; i < kStrafebotValueCount; ++i)
				io.text(run.strafebot_values[i]);
			u32 releases = (u32)run.pending_releases.size();
			io.value(releases);
			if (io.reading()) {
				if (releases > 4096)
					releases = 0;
				run.pending_releases.resize(releases);
			}
			for (u32 i = 0; i < releases && i < run.pending_releases.size(); ++i) {
				STASPulseRelease& release = run.pending_releases[i];
				int kind = (int)release.kind;
				io.value(kind);
				if (kind != (int)ePulseAction && kind != (int)ePulseMouse)
					io.fail();
				release.kind = (ETASPulseKind)kind;
				io.value(release.code);
				io.flag(release.use_physics_clock);
				if (release.use_physics_clock)
					io.stamp(release.release_tick, TASED_STAMP_TICK, "exec_state.release_tick", false, 0);
				else
					io.value(release.release_tick);	// the UI frames of the run
				s32 frame = (s32)(release.frame - Device.dwFrame);
				io.value(frame);
				release.frame = Device.dwFrame + (u32)frame;
			}
			io.stamp(clock_step, TASED_STAMP_STEP_CLOCK, "exec_state.clock_step", false, 0);
			io.stamp(clock_time_ms, TASED_STAMP_MS, "exec_state.clock_time_ms", true, 0);
			io.value(clock_step_seconds);
			io.flag(clock_valid);
			// The level change state (design 2026-11-24-tas-levelchange-gate, 5.5): ownership of the level, the sticky No
			// list and the resolved flag of the gate. The latched answer is not stored: a checkpoint is never taken
			// while one is pending, and a restore aborts it first. This layout has no version number; a buffer of the
			// old layout is too short and is refused.
			io.flag(lc.owns_level);
			io.value(lc.sticky_count);
			if (lc.sticky_count < 0 || lc.sticky_count > 32)
				io.fail();
			for (int i = 0; i < 32; ++i)
				io.value(lc.sticky[i]);
			io.flag(lc_gate_resolved);
		}

		u32 ExecStateSave(void* buffer, u32 capacity)
		{
			SRun run = m_run;
			taslc::SState lc = m_lc;
			bool lc_resolved = m_lc_gate_resolved;
			u64 step; u32 time_ms; float step_seconds; bool valid;
			TASReplayPhysicsGetClock(step, time_ms, step_seconds, valid);
			CStateWriter sizer(0, 0);
			TransferState(sizer, run, step, time_ms, step_seconds, valid, lc, lc_resolved);
			const u32 size = sizer.size();
			if (buffer && capacity >= size) {
				run = m_run;
				lc = m_lc;
				lc_resolved = m_lc_gate_resolved;
				CStateWriter writer((u8*)buffer, capacity);
				TransferState(writer, run, step, time_ms, step_seconds, valid, lc, lc_resolved);
			}
			return size;
		}

		bool ExecStateLoad(const void* buffer, u32 size)
		{
			SRun run = m_run;
			u64 step = 0; u32 time_ms = 0; float step_seconds = 0.f; bool valid = false;
			taslc::SState lc = m_lc;
			bool lc_resolved = m_lc_gate_resolved;
			CStateReader reader((const u8*)buffer, size);
			TransferState(reader, run, step, time_ms, step_seconds, valid, lc, lc_resolved);
			if (!reader.done())
				return false;
			m_run = run;
			m_lc = lc;
			m_lc_gate_resolved = lc_resolved;
			TASReplayPhysicsSetClock(step, time_ms, step_seconds, valid);
			return true;
		}

		// Where the stamps of the clocks lie in a stored execution state (the state itself is not loaded).
		u32 ExecStateStamps(const void* buffer, u32 size, STASEdStateStamp* out, u32 capacity)
		{
			SRun run = m_run;
			u64 step = 0; u32 time_ms = 0; float step_seconds = 0.f; bool valid = false;
			taslc::SState lc = m_lc;
			bool lc_resolved = m_lc_gate_resolved;
			CStateReader reader((const u8*)buffer, size, out, capacity);
			TransferState(reader, run, step, time_ms, step_seconds, valid, lc, lc_resolved);
			return reader.done() ? reader.stamp_count() : 0;
		}

		// tas_replayer_selftest <state|swap>, only while a script is running.
		void Selftest(LPCSTR requested_name)
		{
			const xr_string name = lower_copy(strip_quotes(requested_name ? requested_name : ""));
			xr_string why;
			if (name != "state" && name != "swap" && name != "programs")
				why = "usage: tas_replayer_selftest <state|swap|programs>";
			else if (name == "programs")
				why = m_run.running ? xr_string("a script is running") : SelftestPrograms();
			else if (!m_run.running)
				why = "no script is running";
			else if (name == "state")
				why = SelftestState();
			else
				why = SelftestSwap();
			if (why.empty())
				Msg("%s selftest %s PASS", TAS_LOG_PREFIX, name.c_str());
			else
				Msg("%s selftest %s FAIL %s", TAS_LOG_PREFIX, name.c_str(), why.c_str());
			FlushLog();
		}

	private:
		// The observer of the programs selftest: releases one program in its stop notification.
		class CSelftestObserver : public ITASEdObserver
		{
		public:
			CSelftestObserver(CTASReplayer& owner, TASProgramId release_on_stop) : m_owner(owner), m_release(release_on_stop), stops(0) {}
			virtual TASProgramId OnAutostartPoint(BOOL) { return 0; }
			virtual void OnTick(const STASEdTick&) {}
			virtual void OnSample(const STASTraceRecord&) {}
			virtual void OnProgramStopped(BOOL) { ++stops; m_owner.ReleaseEditorProgram(m_release); }
			virtual void OnLoadingTitle() {}
		private:
			CTASReplayer& m_owner;
			TASProgramId m_release;
		public:
			u32 stops;
		};

		TASProgramId CompileSelftestText(LPCSTR event_text)
		{
			const xr_string text = xr_string("[script_stats]\r\nscript_type = extended\r\n[script_event]\r\n") + event_text;
			return CompileEditorText(text.c_str(), (u32)text.size(), "tas_selftest.ltx");
		}

		// Program storage: a console pointer survives later compiles and the release of another program,
		// and a start reads its program before the observer can release anything.
		xr_string SelftestPrograms()
		{
			const TASProgramId a = CompileSelftestText("tas_selftest_console_a\r\ntas_selftest_console_b\r\nwaitPH(100000)\r\n");
			if (!a || TASEdProgramConsoleCountOf(a) != 2)
				return "program A does not compile to two console cells";
			LPCSTR first = ProgramConsoleOf(a, 0);
			LPCSTR second = ProgramConsoleOf(a, 1);
			const TASProgramId b = CompileSelftestText("tas_selftest_console_c\r\n");
			const TASProgramId c = CompileSelftestText("tas_selftest_console_d\r\n");
			const TASProgramId x = CompileSelftestText("waitPH(100000)\r\n");
			for (u32 i = 0; i < 64; ++i) {
				const TASProgramId filler = CompileSelftestText("tas_selftest_console_e\r\n");
				ReleaseEditorProgram(filler);
			}
			ReleaseEditorProgram(b);
			xr_string why;
			if (ProgramConsoleOf(a, 0) != first || ProgramConsoleOf(a, 1) != second
				|| xr_strcmp(first, "tas_selftest_console_a") || xr_strcmp(second, "tas_selftest_console_b"))
				why = "the console strings of A moved or changed";

			// Start X, then A while X runs: the stop of X tells the observer, which releases C.
			const bool was_session = m_session_active;
			ITASEdObserver* const was_observer = m_observer;
			CSelftestObserver observer(*this, c);
			SetSessionActive(true);
			m_observer = &observer;
			StartEditorProgram(x);
			StartEditorProgram(a);
			const STASEdProgram* program_a = FindEditorProgram(a);
			if (why.empty() && observer.stops != 1)
				why = "the observer was not told about the stop of X";
			else if (why.empty() && FindEditorProgram(c))
				why = "the observer did not release C";
			else if (why.empty() && (!m_run.running || !program_a || FirstDifferentCell(program_a->program, m_active_program) != -1))
				why = "A is not the running program";
			m_observer = 0;
			Stop(true);
			m_observer = was_observer;
			SetSessionActive(was_session);
			ReleaseEditorProgram(a);
			ReleaseEditorProgram(c);
			ReleaseEditorProgram(x);
			return why;
		}

		u32 TASEdProgramConsoleCountOf(TASProgramId id) const
		{
			const STASEdProgram* entry = FindEditorProgram(id);
			return entry ? (u32)entry->program.console_commands.size() : 0;
		}

		LPCSTR ProgramConsoleOf(TASProgramId id, u32 index) const
		{
			const STASEdProgram* entry = FindEditorProgram(id);
			return entry && index < entry->program.console_commands.size() ? entry->program.console_commands[index].c_str() : 0;
		}

		xr_string SelftestState()
		{
			const u32 size = ExecStateSave(0, 0);
			xr_vector<u8> first(size), second(size);
			if (ExecStateSave(&first[0], size) != size)
				return "the size changed between two saves";
			if (!ExecStateLoad(&first[0], size))
				return "the saved state does not load";
			const u32 size_again = ExecStateSave(0, 0);
			if (size_again != size)
				return "the size changed after the load";
			ExecStateSave(&second[0], size);
			if (memcmp(&first[0], &second[0], size))
				return "the second save differs from the first";
			return "";
		}

		xr_string SelftestSwap()
		{
			string_path path;
			FS.update_path(path, "$game_config$", "main.ltx");
			std::ifstream input(path, std::ios::binary);
			if (!input.is_open())
				return "cannot read main.ltx";
			std::ostringstream bytes;
			bytes << input.rdbuf();
			const std::string text = bytes.str();
			const TASProgramId id = CompileEditorText(text.data(), (u32)text.size(), "main.ltx");
			if (!id)
				return "main.ltx is not an accepted script";
			const STASEdProgram* entry = FindEditorProgram(id);
			const int different = FirstDifferentCell(entry->program, m_active_program);
			xr_string why;
			if (different != -1) {
				string64 text_cell;
				sprintf_s(text_cell, sizeof(text_cell), "first different cell %d", different);
				why = text_cell;
			}
			else
				SwapProgram(id);
			ReleaseEditorProgram(id);
			return why;
		}

	private:
		bool					m_scripts_loaded;
		bool					m_log_compile_diagnostics;
		bool					m_pending_load;
		bool					m_pending_load_has_position;
		bool					m_pending_load_reported_no_match;
		u32					m_pending_load_position_stable_frames;
		Fvector				m_pending_load_last_position;
		xr_vector<STASMarkerLevelState> m_marker_levels;
		bool				m_trail_enabled;
		xr_vector<Fvector>		m_trail_points;
		STASWorldBatch			m_render_batch;
		bool				m_trail_has_last_sample;
		Fvector				m_trail_last_sample;
		STASProgram				m_active_program;
		SRun					m_run;
		xr_vector<STASScriptSource> m_sources;
		xr_vector<STASRejectedScript> m_rejected;
		xr_vector<STASProgram>	 m_compiled;
		xr_vector<bool>			 m_compile_attempted;
		xr_vector<bool>			 m_compile_success;
		bool				m_stop_hotkey_down;
		bool				m_markers_drawn;
		u32					m_markers_frame;		// Device.dwFrame of the last Render that drew any
		CEntityAlive*			m_runtime_actor;
		bool				m_runtime_actor_position_valid;
		Fvector				m_runtime_actor_position;
		u64					m_runtime_physics_step;
		bool				m_runtime_has_physics_step;
		u32					m_runtime_time_global;
		float				m_runtime_time_global_sec;
		bool				m_runtime_using_physics_time;
		u64					m_last_trail_sample_step;
		int					m_lockstep_before_script;
		bool				m_lockstep_set_by_script;
		taslc::SState		m_lc;						// the level change answer rules' state (design 2026-11-24-tas-levelchange-gate)
		bool				m_lc_gate_resolved;			// the active levelchange gate got its answer; ResolveWait* goes on
		SLevelChangePending	m_lc_pending;				// the answer latched for the frame top
		bool				m_lift_lockstep_warned;		// ruling S-12; reset by StartProgram, not part of the execution state
		LPCSTR				m_stop_request_token;		// ruling S-62: a lift token that cannot go on asks for the stop (set and consumed in one tick)
		xr_string			m_stop_request_reason;		// its reason, the text of TASEdStopReason
		int					m_lift_watch_end;			// the lift watch's raw outcome of the last step in this tick (tasl::eWatch*, 0: none), with or without lift_on; read by liftturn
		xr_string			m_stop_reason;				// the reason of the replayer's own last stop; empty for any other stop
		BOOL					m_last_enabled;

		// Editor interface (TASReplayerEditor.h).
		xr_vector<STASEdProgram*>	m_ed_programs;		// owned; xr_new / xr_delete
		TASProgramId		m_ed_next_id;
		bool				m_session_active;
		int					m_session_lockstep_before;	// the lockstep ownership flags while a session runs
		bool				m_session_lockstep_set;
		TASProgramId		m_ed_armed;
		u32					m_break_cell;
		ITASEdObserver*		m_observer;
		bool				m_tick_report_active;		// inside the advancing tick dispatch that reports OnTick
		bool				m_tick_report_finished;		// the program finished in that dispatch
		u32					m_tick_report_size;			// its size then
		bool				m_stop_finished;			// Stop is called because the program finished
		SIssuedReload       m_reload_issued;            // plan 2026-11-27-tas-level-reload-types, 1.5 to 1.7; not part of the execution state
		SStartCheckReload   m_startcheck_reload;        // plan 2026-12-03-tas-loot-live-vs-true, W3: the reload the next decision's start check names
		SRunCheck           m_runcheck;                 // plan 2026-12-03-tas-loot-live-vs-true, R: the running program's run check
		SArmedReload        m_reload_armed;             // plan 2026-11-30-level-reload-timing, R2; not part of the execution state
		xr_vector<SReloadHeader> m_reload_headers;      // ruling L4: the headers read while the library is not loaded
		u32                 m_reload_headers_serial;    // the m_load_serial of that read
		u32                 m_load_serial;              // one more at every NotifyLoading
	};

	CTASReplayer& tas_replayer()
	{
		static CTASReplayer instance;
		return instance;
	}
}

void TASReplayerOnFrame()
{
	tas_replayer().OnFrame();
}

void TASReplayerOnPhysicsStep()
{
	tas_replayer().OnPhysicsStep();
}

void TASReplayerLiveSavePoint()
{
	tas_replayer().LiveSavePoint();
}

void TASReplayerBeforeTimerFrame()
{
	tas_replayer().BeforeTimerFrame();
}

void TASReplayerRender()
{
	tas_replayer().Render();
}

void TASReplayerNotifyLoading()
{
	tas_replayer().RunCheckOnLoading();
	tas_replayer().NotifyLoadingTitle();
	TASTraceEnd();
	tas_replayer().NotifyLoading();
}

void TASReplayerNotifyLoadStage(int stage)
{
	tas_replayer().NotifyLoadStage(stage);
}

void TASReplayerReloadScripts()
{
	tas_replayer().ReloadScripts();
}

void TASReplayerRunDefaultScript()
{
	tas_replayer().RunDefaultScript();
}

void TASReplayerRunScriptByName(LPCSTR script_name)
{
	tas_replayer().RunScriptByName(script_name);
}

void TASReplayerExecuteInline(LPCSTR script_text)
{
	tas_replayer().ExecuteInline(script_text);
}

void TASReplayerDump(LPCSTR file_name)
{
	tas_replayer().Dump(file_name);
}

void TASReplayerStop()
{
	tas_replayer().StopByUser();
}

void TASReplayerGiveBack()
{
	tas_replayer().GiveBack();
}

BOOL TASReplayerMarkersDrawn()
{
	return tas_replayer().MarkersDrawn();
}

int TASLevelChangeDecide(u16 changer_id, BOOL silent, BOOL reask)
{
	return tas_replayer().LevelChangeDecide(changer_id, silent, reask);
}

void TASReplayReleaseLevel()
{
	tas_replayer().ReleaseLevel();
}

void TASLevelChangeLeft(u16 changer_id)
{
	tas_replayer().LevelChangeLeft(changer_id);
}

BOOL TASLevelChangeIsSticky(u16 changer_id)
{
	return tas_replayer().LevelChangeIsSticky(changer_id);
}

BOOL TASLevelChangeExactContact()
{
	// In force while a levelchange(0) gate waits or while a sticky No exists (the sticky No lasts until the
	// 1.5 m superset sphere is clear of the changer it refused), spec 5.3.
	return tas_replayer().LevelChangeGate() == 0 || tas_replayer().LevelChangeStickyCount() > 0;
}

BOOL TASReplayOwnsLevel()
{
	return tas_replayer().LevelChangeOwnsLevel();
}

BOOL TASLevelChangePending()
{
	return tas_replayer().LevelChangeIsPending();
}

int TASLevelChangeWaitingGate()
{
	return tas_replayer().LevelChangeGate();
}

void TASLevelChangeAbort()
{
	tas_replayer().AbortLevelChangeAnswer();
}

void TASReplayerBeforeFrame()
{
	tas_replayer().BeforeFrame();
}

BOOL TASReplayerIsRunning()
{
	return tas_replayer().IsRunning();
}

BOOL TASReplayerAutosprintOn()
{
	return tas_replayer().AutosprintOn();
}

BOOL TASStartCheckHudActive()
{
	return !s_tas_startcheck_hud.empty() && GetTickCount() < s_tas_startcheck_hud_until;
}

void TASStartCheckRender(CGameFont& F)
{
	if (!TASStartCheckHudActive())
		return;
	F.OutSet(10.f, float(Device.dwHeight) - 58.f);
	F.OutNext("%s", s_tas_startcheck_hud.c_str());
}

int TASReplayerScriptTick()
{
	if (g_tas_world_frozen || !tas_replayer().IsRunning() || g_tas_tick < s_tas_program_t0)
		return -1;
	return int(g_tas_tick - s_tas_program_t0);
}

void TASHitRecordAdd(u16 who_id, LPCSTR who, int hit_type, float power, float impulse)
{
	const int st = TASReplayerScriptTick();
	if (st < 0)
		return;
	++s_tas_hit_count;
	if (s_tas_hit_stored >= c_tas_hit_record_max)
		return;
	STASHitRecord& r = s_tas_hit_record[s_tas_hit_stored++];
	r.st		= st;
	r.tick		= g_tas_tick;
	r.who_id	= who_id;
	r.hit_type	= hit_type;
	r.power		= power;
	r.impulse	= impulse;
	strncpy_s	(r.who, sizeof(r.who), (who && *who) ? who : "-", _TRUNCATE);
}

u32 TASHitRecordCount()
{
	return s_tas_hit_count;
}

BOOL TASHitRecordGet(u32 index, STASHitRecord& out)
{
	if (index >= s_tas_hit_stored)
		return FALSE;
	out = s_tas_hit_record[index];
	return TRUE;
}

int TASHitRecordFirstTick()
{
	return s_tas_hit_stored ? s_tas_hit_record[0].st : -1;
}

void TASMarkerAddPoint(LPCSTR args)
{
	tas_replayer().AddMarkerPoint(args);
}

void TASMarkerAddZone(LPCSTR args)
{
	tas_replayer().AddMarkerZone(args);
}

void TASMarkerChangePoint(LPCSTR args)
{
	tas_replayer().ChangeMarkerPoint(args);
}

void TASMarkerChangeZone(LPCSTR args)
{
	tas_replayer().ChangeMarkerZone(args);
}

void TASMarkerList()
{
	tas_replayer().ListMarkers();
}

void TASMarkerRemove(LPCSTR args)
{
	tas_replayer().RemoveMarker(args);
}

void TASMarkerRemoveAll()
{
	tas_replayer().RemoveAllMarkers();
}

u32 TASMarkerPointPositions(Fvector* out, u32 max_count)
{
	return tas_replayer().MarkerPointPositions(out, max_count);
}

void TASTrailStart()
{
	tas_replayer().StartTrail();
}

void TASTrailStop()
{
	tas_replayer().StopTrail();
}


void TASReplayerShutdown()
{
	tas_replayer().Shutdown();
}

void TASReplayerSelftest(LPCSTR name)
{
	tas_replayer().Selftest(name);
}

// ---------------------------------------------------------------------------------------------
// Editor interface (TASReplayerEditor.h).

TASProgramId TASEdCompileText(LPCSTR file_bytes, u32 size, LPCSTR owner_name)
{
	return tas_replayer().CompileEditorText(file_bytes, size, owner_name);
}

void TASEdReleaseProgram(TASProgramId id)
{
	tas_replayer().ReleaseEditorProgram(id);
}

u32 TASEdProgramCellCount(TASProgramId id)
{
	const STASEdProgram* entry = tas_replayer().FindEditorProgram(id);
	return entry ? (u32)entry->program.cells.size() : 0;
}

BOOL TASEdProgramCell(TASProgramId id, u32 index, int& opcode, float& value, int& token)
{
	const STASEdProgram* entry = tas_replayer().FindEditorProgram(id);
	if (!entry || index >= entry->program.cells.size())
		return FALSE;
	opcode = entry->program.cells[index].opcode;
	value = entry->program.cells[index].value;
	token = index < entry->cell_token.size() ? entry->cell_token[index] : -1;
	return TRUE;
}

u32 TASEdProgramZoneCount(TASProgramId id)
{
	const STASEdProgram* entry = tas_replayer().FindEditorProgram(id);
	return entry ? (u32)entry->program.zones.size() : 0;
}

BOOL TASEdProgramZone(TASProgramId id, u32 index, tasg::SZone& out)
{
	const STASEdProgram* entry = tas_replayer().FindEditorProgram(id);
	if (!entry || index >= entry->program.zones.size())
		return FALSE;
	out = to_grammar(entry->program.zones[index]);
	return TRUE;
}

u32 TASEdProgramConsoleCount(TASProgramId id)
{
	const STASEdProgram* entry = tas_replayer().FindEditorProgram(id);
	return entry ? (u32)entry->program.console_commands.size() : 0;
}

LPCSTR TASEdProgramConsole(TASProgramId id, u32 index)
{
	const STASEdProgram* entry = tas_replayer().FindEditorProgram(id);
	if (!entry || index >= entry->program.console_commands.size())
		return 0;
	return entry->program.console_commands[index].c_str();
}

int TASEdFirstDifferentCell(TASProgramId a, TASProgramId b)
{
	const STASEdProgram* first = tas_replayer().FindEditorProgram(a);
	const STASEdProgram* second = tas_replayer().FindEditorProgram(b);
	const STASProgram none;
	return CTASReplayer::FirstDifferentCell(first ? first->program : none, second ? second->program : none);
}

BOOL TASEdZoneContains(const tasg::SZone& zone, const float position[3])
{
	tasg::SVec3 point;
	point.x = position[0];
	point.y = position[1];
	point.z = position[2];
	return tasg::ZoneContainsPoint(zone, point) ? TRUE : FALSE;
}

void TASEdSetSessionActive(BOOL active)
{
	tas_replayer().SetSessionActive(!!active);
}

BOOL TASEdSessionActive()
{
	return tas_replayer().SessionActive() ? TRUE : FALSE;
}

BOOL TASEdAutostartPending()
{
	return tas_replayer().AutostartPending() ? TRUE : FALSE;
}

LPCSTR TASEdStopReason()
{
	return tas_replayer().StopReason();
}

BOOL TASEdLiftOn()
{
	return tas_replayer().LiftOn() ? TRUE : FALSE;
}

void TASEdArmStart(TASProgramId id)
{
	tas_replayer().ArmStart(id);
}

void TASEdSwapProgram(TASProgramId id)
{
	tas_replayer().SwapProgram(id);
}

void TASEdSetBreakCell(u32 cell_index)
{
	tas_replayer().SetBreakCell(cell_index);
}

BOOL TASEdAtBreakCell()
{
	return tas_replayer().StandsAtBreakCell() ? TRUE : FALSE;
}

void TASEdRefreshLibrary()
{
	tas_replayer().RefreshLibrary();
}

u32 TASEdScriptCount()
{
	return tas_replayer().LibraryScriptCount();
}

BOOL TASEdScriptInfo(u32 index, STASEdScriptInfo& out)
{
	return tas_replayer().LibraryScriptInfo(index, out) ? TRUE : FALSE;
}

int TASEdFindScript(LPCSTR key)
{
	return tas_replayer().LibraryFindScript(key);
}

u32 TASEdRejectedCount()
{
	return tas_replayer().LibraryRejectedCount();
}

BOOL TASEdRejectedInfo(u32 index, STASEdRejectedInfo& out)
{
	return tas_replayer().LibraryRejectedInfo(index, out) ? TRUE : FALSE;
}

LPCSTR TASEdScriptRoot(int root_index)
{
	static string_path roots[2] = { "", "" };
	char* root = roots[root_index ? 1 : 0];
	const xr_string path = root_index ? CTASReplayer::AppDataScriptRoot() : CTASReplayer::ConfigScriptRoot();
	strncpy(root, path.c_str(), sizeof(string_path) - 1);
	root[sizeof(string_path) - 1] = 0;
	return root;
}

LPCSTR TASEdAppDataScriptRoot()
{
	static string_path root = "";
	strncpy(root, TASEdScriptRoot(1), sizeof(root) - 1);
	root[sizeof(root) - 1] = 0;
	// Creates every missing level of the folder (normally only tas_scripts itself).
	string_path partial;
	for (u32 i = 0; root[i]; ++i) {
		partial[i] = root[i];
		if (root[i] == '\\' && i > 2) {
			partial[i] = 0;
			CreateDirectoryA(partial, 0);
			partial[i] = '\\';
		}
	}
	return root;
}

u32 TASEdExecStateSave(void* buffer, u32 capacity)
{
	return tas_replayer().ExecStateSave(buffer, capacity);
}

BOOL TASEdExecStateLoad(const void* buffer, u32 size)
{
	return tas_replayer().ExecStateLoad(buffer, size) ? TRUE : FALSE;
}

u32 TASEdExecStateStamps(const void* buffer, u32 size, STASEdStateStamp* out, u32 capacity)
{
	return tas_replayer().ExecStateStamps(buffer, size, out, capacity);
}

void TASEdSetObserver(ITASEdObserver* observer)
{
	tas_replayer().SetObserver(observer);
}

void TASEdNotifySample(const STASTraceRecord& record)
{
	tas_replayer().NotifySample(record);
}
