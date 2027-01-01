#pragma once

// The self-check (D.3, L.4 point 2) and the hook times (L.3) for hook functions outside of rec/SrmHooks.cpp: those of
// xrGame.dll (rows 25 to 28). Both exist in test builds only; the product compiles SRMD_GAME_HOOK to nothing. Build the
// exe and xrGame with the same define, SRM_DEMO_SELFCHECK or SRM_DEMO_HOOK_TIMES. Engine header: after stdafx.h.
//
//     void SRMDemoFxParticle(...) { SRMD_GAME_HOOK(25); ... }

#if defined(DEBUG) || defined(MIXED) || defined(SRM_DEMO_SELFCHECK) || defined(SRM_DEMO_HOOK_TIMES)

struct SSrmHookScope { __declspec(align(8)) u8 room[64]; };		// what SrmHooks.cpp keeps between the two calls

ENGINE_API void SRMDemoScopeOpen (SSrmHookScope& scope, u32 hook);		// any thread; the time counts on the main thread only
ENGINE_API void SRMDemoScopeClose(SSrmHookScope& scope);

class CSrmHookScope
{
	SSrmHookScope m_scope;
	CSrmHookScope(const CSrmHookScope&);
	CSrmHookScope& operator=(const CSrmHookScope&);
public:
	explicit CSrmHookScope(u32 hook) { SRMDemoScopeOpen(m_scope, hook); }
	~CSrmHookScope() { SRMDemoScopeClose(m_scope); }
};
#define SRMD_GAME_HOOK(n) CSrmHookScope srm_hook_scope_(n)

#else
#define SRMD_GAME_HOOK(n)
#endif
