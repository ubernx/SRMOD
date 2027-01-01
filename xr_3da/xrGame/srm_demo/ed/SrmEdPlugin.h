#pragma once

// The panel of a plug-in in the demo editor (SRMEditorPlugin.h): the host functions over the toolkit, and the docked
// panel around what the plug-in draws. Pure. Who finds, checks and loads the DLL is SrmEdPluginLoad.cpp; a test or a
// preview page gives a panel of its own.

#include <map>
#include <string>
#include <vector>
#include "SrmEdPanels.h"
#include "../../../srm_demo/SRMEditorPlugin.h"

namespace srmd { namespace ed {

// Reference pixels: the panel, the wide panel, and what it leaves of the world at least.
const float kEdPluginW = 420, kEdPluginWideW = 900, kEdPluginWorldW = 240;

// Around every call into a plug-in, also LoadLibrary and FreeLibrary: the control words of x87 and SSE are as before.
struct SEdFpuKeep
{
	SEdFpuKeep();
	~SEdFpuKeep();
	SEdFpuKeep(const SEdFpuKeep&) = delete;
	SEdFpuKeep& operator=(const SEdFpuKeep&) = delete;
private:
	unsigned short m_x87; unsigned m_sse;
};

// What the plug-in reaches outside the editor.
struct SEdPluginSystem { void (*log)(const char* text); void (*copy)(const char* text); };

class CEdPlugin
{
public:
	CEdPlugin();
	// The panel has to live until Close. False: it is of another version, and nothing is kept. A plug-in that refuses the
	// demo is kept: its panel says so.
	bool Open(const SrmPluginPanel* panel, const SrmPluginDemo& demo, const SEdPluginSystem& system);
	void Close();
	void Pause(bool on);
	bool Loaded() const { return m_panel != 0; }
	bool Refused() const { return m_panel && !m_self; }
	const char* Title() const { return m_title.c_str(); }
	void Panel(SEdPanelIn& f, const srmui::ui::SRect& r);        // the whole docked panel
	void TakeMessages(std::vector<SEdMessage>& to);               // the toasts since the last call

private:
	struct SArea { srmui::ui::STextArea s; uint32_t revision; bool filled; SArea() : revision(0), filled(false) {} };
	struct SCalls;                                                // the functions behind SrmPluginHost

	const SrmPluginPanel* m_panel;
	void* m_self;
	bool m_paused;
	std::string m_title;
	SrmPluginHost m_host;
	SEdPluginSystem m_system;
	std::vector<SEdMessage> m_messages;
	std::map<srmui::ui::Id, SArea> m_areas;
	SEdPanelIn* m_in;                                             // inside frame() only
	bool m_opening;
	std::vector<char> m_open;                                     // what frame() has open: 'c' a clip, 's' a scroll area
};

}}
