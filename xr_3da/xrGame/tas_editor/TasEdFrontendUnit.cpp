#include "stdafx.h"

// The front-end code of the editor (standard library only, namespace tased) compiled into the game
// module: the definitions of the core and interface headers, which are .inl files so that the
// standalone tests and the preview tool of xr_3da/tests compile the same code. Every .inl file is
// included here and in no other translation unit of the module. The order is the one the files'
// header comments ask for (the preview tool's main uses it too): the toolkit, the grammar header
// (TasEdHorizon.inl works on its program type) and the core, the panels, the world layer, the
// statistics, the shell.

// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "ui/TasUiDraw.inl"
#include "ui/TasUiAtlas.inl"
#include "ui/TasUiGdiFont.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "../../TASScriptGrammar.h"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdHorizon.inl"
#include "core/TasEdScriptText.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdTimelineMath.inl"
#include "core/TasEdElements.inl"
#include "ui/TasEdLayout.inl"
#include "ui/TasEdTopBar.inl"
#include "ui/TasEdOutline.inl"
#include "ui/TasEdMenu.inl"
#include "core/TasEdProjectile.inl"
#include "ui/TasEdTimeline.inl"
#include "ui/TasEdInspector.inl"
#include "ui/TasEdPalette.inl"
#include "core/TasEdGeometry.inl"
#include "core/TasEdLiftZone.inl"
#include "core/TasEdCamera.inl"
#include "ui/TasEdWorldDraw.inl"
#include "ui/TasEdLiftZoneDraw.inl"
#include "ui/TasEdWorldLayer.inl"
#include "ui/TasEdGizmo.inl"
#include "core/TasEdKeys.inl"
#include "core/TasEdStats.inl"
#include "core/TasEdPathCache.inl"
#include "ui/TasEdStatsPanel.inl"
#include "ui/TasEdShell.inl"

// "tas_editor_dev changer_shapes" (TasEdDevHost.cpp): the world layer's own copy of the changers' shapes,
// which it makes again only when the changer count or the path revision changes. Listed by index, the
// order of ViewLevelChangers when the copy was made; "to" is the label text (code page 1251); then one
// line per shape in the words of the "game" lines (box: centre and half axes; sphere: centre and radius).
void TasEdWorldLayerDevDumpChangers(const char* prefix)
{
	const tased::SWorldState& s	= tased::world_detail::Storage();
	Msg("%s lcdump layer built=%d count=%u revision=%u size=%u", prefix, s.changers_built ? 1 : 0,
		(u32)s.changers_count, s.changers_revision, (u32)s.changers.size());
	for (size_t i = 0; i < s.changers.size(); ++i)
	{
		const tased::SWorldChangerView& v	= s.changers[i];
		Msg("%s lcdump layer idx=%u to=%s shapes=%u largest=%d contact=%d", prefix, (u32)i, v.to.c_str(), (u32)v.shapes.size(),
			v.largest, s.changer_contact_at == (int)i ? s.changer_contact_shape : -1);
		for (size_t k = 0; k < v.shapes.size(); ++k)
		{
			const tased::SBox& b	= v.shapes[k].box;
			if (v.shapes[k].sphere)
				Msg("%s lcdump layer changer=%u idx=%u type=sphere c=%.3f,%.3f,%.3f R=%.3f", prefix, (u32)i, (u32)k,
					b.center.x, b.center.y, b.center.z, v.shapes[k].radius);
			else
				Msg("%s lcdump layer changer=%u idx=%u type=box c=%.3f,%.3f,%.3f hx=%.3f,%.3f,%.3f hy=%.3f,%.3f,%.3f hz=%.3f,%.3f,%.3f", prefix,
					(u32)i, (u32)k, b.center.x, b.center.y, b.center.z, b.half_axis[0].x, b.half_axis[0].y, b.half_axis[0].z,
					b.half_axis[1].x, b.half_axis[1].y, b.half_axis[1].z, b.half_axis[2].x, b.half_axis[2].y, b.half_axis[2].z);
		}
	}
}
