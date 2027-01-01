// In SrmGameUnitPlay. The same world pass runs before DrawLists in a preview,
// a warmup and every sub-frame of an export. No settings live in the recorder.
#include "SrmEffectorPost.h"
#include "SrmEffectorRuntime.h"
#include "../../../ResourceManager.h"
#include "../../../Environment.h"
#include "../../../IGame_Persistent.h"

namespace srmd {
namespace effector_runtime {

struct State {
	bool active, built, compute, job, failed, prepared, captureWarning;
	u32 previousMs, raysUsed;
	FxRayGrid failedGrid;
	u64 opaqueTime;
	FxPostInput preparedInput;
	Fvector position, forward, up;
	float projX, projY;
	// Recovery of the current scene: 0 as asked, 1 built again, 2 forced to Compute.
	unsigned attempt;
	bool gaveUp; // No attempt was left, and the scene has not started again since.
	char lost[64];
	char device[256], status[256];
};
static State state = {};

// Building a scene takes up to four seconds, so keep it for a minute when the
// user switches the rays off to compare. A scene that had to be recovered goes
// at once: off and on then starts again with the chosen backend.
bool keepScene()
{
	return state.built && !state.attempt && GetTickCount() - state.raysUsed <= 60000;
}

IDirect3DTexture9* target(LPCSTR name)
{
	CResourceManager::map_RT& all = Device.Resources->_GetRTargets();
	CResourceManager::map_RTIt it = all.find(name);
	return it != all.end() && it->second->pRT ? it->second->pSurface : NULL;
}

bool trace(FxPostInput& input, const SEffectors& settings, FxSceneInput source, unsigned subframe, char (&error)[256])
{
	const bool compute = settings.v[backend] != 0;
	if (!state.built || compute != state.compute) {
		if (compute != state.compute) state.attempt = 0;
		if (!state.attempt) state.gaveUp = false;
		EffectorRaysRelease();
		const u64 start = CPU::QPC();
		state.built = false;
		state.compute = compute;
		u64 available = 0;
		SIZE_T largest = 0;
		MEMORY_BASIC_INFORMATION info;
		for (const u8* p = NULL; VirtualQuery(p, &info, sizeof(info)) == sizeof(info); ) {
			if (info.State == MEM_FREE) {
				available += info.RegionSize;
				largest = _max(largest,info.RegionSize);
			}
			const u8* next = (const u8*)info.BaseAddress + info.RegionSize;
			if (next <= p) break;
			p = next;
		}
		Msg("* SRM rays: free %u MiB, largest block %u MiB", u32(available>>20), u32(largest>>20));
		if ((available>>20) < 440 || largest < kFxTriangleLimit*sizeof(FxTri)+(8u<<20)) {
			strcpy_s(error, "Insufficient address space for rays. Lower texture detail and restart.");
			return false;
		}
		std::vector<FxTri> tris;
		std::vector<unsigned> atlas;
		unsigned notes = 0;
		if (!play::EffectorGeometry(tris, atlas, notes)) {
			strcpy_s(error, "No level geometry for world rays");
			return false;
		}
		if (!EffectorBuild(tris, compute || state.attempt == 2, state.device, atlas)) {
			strcpy_s(error, state.device);
			return false;
		}
		state.built = true;
		if (state.attempt == 2) {
			strncat_s(state.device, " (after ", _TRUNCATE);
			strncat_s(state.device, state.lost, _TRUNCATE);
			strncat_s(state.device, ")", _TRUNCATE);
		}
		if (notes & play::kFxNoteLimit) strncat_s(state.device, ", geometry limit", _TRUNCATE);
		if (notes & play::kFxNoteCollision) strncat_s(state.device, ", collision mesh", _TRUNCATE);
		Msg("* SRM rays: %s", state.device);
		Msg("* SRM rays: scene built in %u ms", u32((CPU::QPC()-start)*1000/CPU::qpc_freq));
	}
	FxCamera& cam = input.camera;
	CopyMemory(cam.origin, &Device.vCameraPosition, 12);
	CopyMemory(cam.forward, &Device.vCameraDirection, 12);
	CopyMemory(cam.right, &Device.vCameraRight, 12);
	CopyMemory(cam.up, &Device.vCameraTop, 12);
	cam.sx = 1.f / Device.mProject._11;
	cam.sy = 1.f / Device.mProject._22;
	FxRasterJitter(cam, Device.mProject._31, Device.mProject._32, input.width, input.height);
	static FxWorld world; // 64 KiB, too much for the stack of a function that calls itself
	ZeroMemory(&world, sizeof(world));
	play::EffectorWorld(world,settings.v[reflOn] && settings.v[reflStrength]>0);
	input.setTraceGradient(world,settings);
	if (FxProjected(settings) && input.invFogRange>0)
		world.fogNear = _max(.001f,input.fogNear);
	const FxRayGrid& grid = input.grid;
	if (EffectorTrace(cam,world,settings,grid.width,grid.height,input.map,error,grid.mapWidth,grid.mapHeight,source,subframe)) return true;
	// A lost device takes the scene with it. Build it again once and retry this
	// very frame. If the device is lost again, Auto steps down to Compute. The
	// count limits the attempts until the next reset of the D3D9 device. Keep
	// the requested backend in state.compute so Auto stays on the fallback.
	if (state.attempt >= (compute ? 1u : 2u)) return false;
	++state.attempt;
	state.built = false;
	Msg("* SRM rays: %s, %s", error, state.attempt == 1 ? "rebuilding the scene" : "retrying with Compute");
	strncpy_s(state.lost, error, _TRUNCATE);
	error[0] = 0;
	return trace(input, settings, source, subframe, error);
}

bool composite(FxPostInput input, const SEffectors& settings, char (&error)[256])
{
	// Use the very cubemaps drawn by RenderSky, including weather blends
	// restored on a seek. surface_get() returns a reference without loading.
	FxSkyInput sky = {};
	if (input.stage!=2 && settings.v[reflOn] && !settings.v[rayDebug] &&
		input.map.projected && g_pGamePersistent) {
		CEnvironment& environment = g_pGamePersistent->Environment();
		CEnvDescriptorMixer& env = environment.CurrentEnv;
		if (env.sky_r_textures.size()>=2) {
			for (unsigned i=0;i<2;++i)
				if (env.sky_r_textures[i].second)
					sky.cubes[i]=env.sky_r_textures[i].second->surface_get();
			if (input.stage==1 && environment.tonemap)
				sky.exposure=environment.tonemap->surface_get();
			// RenderSky floors tint and blend weight into vertex colour.
			for (unsigned i=0;i<3;++i)
				sky.color[i]=iFloor(env.sky_color[i]*255.f)/255.f;
			sky.weight=iFloor(env.weight*255.f)/255.f;
			sky.rotation=env.sky_rotation;
			CopyMemory(sky.fogColor,&env.fog_color,sizeof(sky.fogColor));
			input.sky=&sky;
		}
	}
	const bool ok=EffectorPost(input,settings,error);
	for (auto* cube:sky.cubes) if (cube) cube->Release();
	if (sky.exposure) sky.exposure->Release();
	return ok;
}
} // namespace effector_runtime

const char* EffectorStatus()
{
	return effector_runtime::state.status[0] ? effector_runtime::state.status : "Waiting for a world frame";
}

void EffectorStop()
{
	using namespace effector_runtime;
	g_srm_effectors_reset = NULL;
	EffectorPostRelease();
	EffectorRaysRelease();
	ZeroMemory(&state, sizeof(state));
	g_srm_effectors_error[0] = 0;
}

static void PrepareEffects(FxPostInput& input, const SSrmFramePlan* plan, IDirect3DSurface9* opaque = NULL)
{
	using namespace effector_runtime;
	const SEffectors& s = plan->effectors;
	const bool job = !!(plan->flags & SRM_FRAME_JOB);
	input.device = HW.pDevice;
	input.target = HW.pBaseRT;
	input.depth = HW.pBaseZB;
	input.width = Device.dwWidth;
	input.height = Device.dwHeight;
	input.projX = Device.mProject._11;
	input.projY = Device.mProject._22;
	input.dt = plan->post_dt;
	if (g_pGamePersistent) {
		const CEnvDescriptorMixer& env = g_pGamePersistent->Environment().CurrentEnv;
		input.fogNear = env.fog_near;
		input.invFogRange = 1.f/_max(.001f,env.fog_far-env.fog_near);
	}
	const bool cameraMoved = state.active && !state.job &&
		(Device.vCameraPosition.distance_to_sqr(state.position)>1e-8f ||
		 Device.vCameraDirection.distance_to_sqr(state.forward)>1e-10f ||
		 Device.vCameraTop.distance_to_sqr(state.up)>1e-10f ||
		 input.projX!=state.projX || input.projY!=state.projY);
	input.moving = !job && (plan->show_dt>0 || cameraMoved);
	input.grid = FxGrid(input.width,input.height,s,input.moving);
	input.cut = !state.active || state.job != job || plan->effectorsCut ||
		plan->show_continual_ms - state.previousMs > 250 ||
		Device.vCameraPosition.distance_to_sqr(state.position) > 100.f ||
		Device.vCameraDirection.dotproduct(state.forward) < .75f;
	if (::Render->get_generation()==IRender_interface::GENERATION_R2) {
		input.position = target("$user$position");
		input.normal = target("$user$normal");
	}
	const bool retry = state.job != job || state.compute != !!s.v[backend] ||
		state.failedGrid.width!=input.grid.width || state.failedGrid.height!=input.grid.height ||
		state.failedGrid.mapWidth!=input.grid.mapWidth || state.failedGrid.mapHeight!=input.grid.mapHeight;
	// After the last attempt failed, an export or the preview starts again with
	// the chosen backend. A new grid gets one attempt only, since a moving camera
	// changes it. If that one works, the next export still starts again.
	if (state.job != job && state.gaveUp) {
		state.attempt = 0;
		state.built = false;
	}
	state.active = true;
	state.job = job;
	state.previousMs = plan->show_continual_ms;
	state.position = Device.vCameraPosition;
	state.forward = Device.vCameraDirection;
	state.up = Device.vCameraTop;
	state.projX = input.projX;
	state.projY = input.projY;
	g_srm_effectors_reset = EffectorStop;
	const bool rays = s.Rays() || (s.v[aoOn] && (!input.position || !input.normal));
	if (retry || !rays) state.failed = false;
	if (!state.failed) g_srm_effectors_error[0] = 0;
	// Read only the original opaque pass, even when GI is later in the stack.
	// The compact source is optional. No history is reused across a failed capture.
	FxSceneInput source = {};
	bool captured = true;
	if (opaque && input.position && input.normal && !state.failed &&
		s.v[giOn] && s.v[giQuality] && s.v[giBounce]) {
		input.target = opaque;
		char reason[256] = {};
		captured = EffectorCapture(input,s.v[giSRGB]!=0,source,reason);
		// World lighting alone looks different. A preview may show it, but in
		// an export it would change the light of single sub-frames.
		if (!captured && job) captured = EffectorCapture(input,s.v[giSRGB]!=0,source,reason);
		input.target = HW.pBaseRT;
		if (!captured && job) {
			_snprintf_s(g_srm_effectors_error, _TRUNCATE, "Opaque picture for GI unavailable (%s)", reason);
			state.failed = true;
			state.failedGrid = input.grid;
		} else if (!captured && !state.captureWarning)
			Msg("* SRM rays: opaque GI capture unavailable (%s), using world lighting",reason);
	}
	state.captureWarning = !captured;
	if (rays && !state.failed && !trace(input, FxTraceSettings(s,input.moving), source, plan->effectorsSubframe, g_srm_effectors_error)) {
		state.failed = state.gaveUp = true;
		state.failedGrid = input.grid;
		EffectorRaysRelease();
		state.built = false;
	}
	if (rays) state.raysUsed = GetTickCount();
	else if (!keepScene()) {
		EffectorRaysRelease();
		state.built = false;
		state.attempt = 0;
	}
}

void EffectorOpaque(IDirect3DSurface9* target, IDirect3DTexture9* diffuse, IDirect3DTexture9* accumulator)
{
	using namespace effector_runtime;
	const SSrmFramePlan* plan = g_srm_frame_plan;
	if (!plan || !(plan->flags & SRM_FRAME_WORLD) || (plan->flags & SRM_FRAME_FX_BYPASS) ||
		!plan->effectors.Rays() || !target || !diffuse || !accumulator) return;
	const float debug = plan->effectors.v[rayDebug];
	if (debug && debug!=1 && debug!=6) return;
	// R2 still has the full-resolution diffuse/gloss and direct lighting here.
	// Particles, sky clouds, glass and water have yet to be drawn. Keep the
	// same map for the forward pass, without a second D3D12 dispatch.
	const u64 start = CPU::QPC();
	FxPostInput input = {};
	input.diffuse = diffuse;
	input.accumulator = accumulator;
	PrepareEffects(input,plan,target);
	if (!debug && !state.failed && input.position && input.normal) {
		input.stage = 1;
		input.target = target;
		if (!composite(input,plan->effectors,g_srm_effectors_error)) {
			// Retry on the next picture. An export must fail on this one.
			input.map = {};
		}
		input.stage = 2;
		input.target = HW.pBaseRT;
		// rt_Color can be reused by R2. Late rays use the compositor's
		// albedo copy and the still-live direct light accumulator.
		input.diffuse = NULL;
	}
	state.preparedInput = input;
	state.prepared = true;
	state.opaqueTime = CPU::QPC()-start;
}

void EffectorFrame()
{
	using namespace effector_runtime;
	const SSrmFramePlan* plan = g_srm_frame_plan;
	if (plan && (plan->flags & SRM_FRAME_FX_BYPASS)) {
		// A failed export must not fail the next one if only bypassed preview
		// frames lie between them.
		if (!(plan->flags & SRM_FRAME_JOB) && state.failed) {
			state.failed = false;
			state.attempt = 0;
		}
		return;
	}
	if (!plan || !(plan->flags & SRM_FRAME_WORLD) || !plan->effectors.Any()) {
		if (plan && keepScene()) {
			// Drop the history of the post passes and every state of a picture,
			// so the next one starts like the first. The reset hook stays set.
			if (state.active) {
				EffectorPostRelease();
				state.active = state.failed = state.prepared = state.captureWarning = false;
				state.status[0] = g_srm_effectors_error[0] = 0;
			}
		} else if (state.active || state.built) EffectorStop();
		return;
	}
	const u64 start = CPU::QPC();
	const u64 opaqueTime = state.prepared ? state.opaqueTime : 0;
	const SEffectors& s = plan->effectors;
	FxPostInput input = {};
	if (state.prepared) {
		input = state.preparedInput;
		state.prepared = false;
	} else PrepareEffects(input,plan);
	if (!state.failed || !state.job) {
		char postError[256] = {};
		if (!composite(input, s, postError) && !state.failed)
			strcpy_s(g_srm_effectors_error, postError);
		RCache.OnFrameEnd();
		RCache.set_RT(HW.pBaseRT);
		RCache.set_ZB(HW.pBaseZB);
	}
	if (g_srm_effectors_error[0]) {
		if (xr_strcmp(state.status, g_srm_effectors_error))
			Msg("! SRM effects: %s", g_srm_effectors_error);
		strcpy_s(state.status, g_srm_effectors_error);
		return;
	}
	const float ms = float((CPU::QPC()-start+opaqueTime)*1000000/CPU::qpc_freq) * .001f;
	if (input.map.pixels)
		_snprintf_s(state.status, _TRUNCATE, "%up   %.1f ms   %s%s", input.grid.height, ms, state.device,
			state.captureWarning ? ", world lighting only" : "");
	else _snprintf_s(state.status, _TRUNCATE, "%.1f ms   D3D9", ms);
}

} // namespace srmd
