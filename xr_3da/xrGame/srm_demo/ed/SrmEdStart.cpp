// The demo that another program named when it started the game (-srm_demo; SRMDemoStartPath, srm_demo/SRMDemoVerify.h): it is
// opened in the editor once, when the main menu is up. Part of SrmGameUnitEd.cpp. Main thread only.

#include "SrmEdBrowser.h"
#include "../../MainMenu.h"
#include "../../../IGame_Level.h"
#include "../../../x_ray.h"
#include "../../../srm_demo/SRMDemoVerify.h"

namespace srmd { namespace ed { namespace start_detail {

class CStart : public pureFrame
{
public:
	virtual void OnFrame()
	{
		const bool loading = g_pGameLevel || !g_loading_events.empty();
		if (!loading && !(g_pGamePersistent && MainMenu() && MainMenu()->IsActive()))
			return;									// the films before the menu
		Device.seqFrame.Remove(this);
		if (loading)
			Msg("! -srm_demo: a game is started, the demo is not opened");
		else
			BrowserOpenPath(SRMDemoStartPath());
	}
};
CStart				s_start;

}	// namespace start_detail

void StartDemoWatch()
{
	if (SRMDemoStartPath())
		Device.seqFrame.Add(&start_detail::s_start);
}

}}
