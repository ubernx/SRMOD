// What the passes of a render job get from the engine (SrmFramePass.h; design 2026-12-14-srm-demos, I.11).

#include "stdafx.h"

#include "SrmFramePass.h"
#include "SrmVirtualBB.h"
#include "../../ResourceManager.h"

namespace {

static_assert(sizeof(Fmatrix) == sizeof(D3DMATRIX), "both are four rows of four floats");

Fmatrix	s_view, s_project;			// of the sub-frame before

IDirect3DTexture9* target_texture(LPCSTR name)
{
	CResourceManager::map_RT& all = Device.Resources->_GetRTargets();
	CResourceManager::map_RTIt it = all.find(name);
	return it != all.end() && it->second->pRT ? it->second->pSurface : NULL;
}

void put(D3DMATRIX& to, const Fmatrix& from)	{ CopyMemory(&to, &from, sizeof(to)); }

}	// namespace

void SRMPassContextFill(srmd::SSrmPassContext& context, bool cut)
{
	ZeroMemory			(&context, sizeof(context));
	context.depth		= SRMVbbDepth();
	if (psDeviceFlags.test(rsR2)) {
		context.position	= target_texture("$user$position");
		context.normal		= target_texture("$user$normal");
	}
	if (cut) {
		s_view			= Device.mView;
		s_project		= Device.mProject;
	}
	put					(context.previous_view, s_view);
	put					(context.previous_projection, s_project);
	put					(context.view, Device.mView);
	put					(context.projection, Device.mProject);
	s_view				= Device.mView;
	s_project			= Device.mProject;
}
