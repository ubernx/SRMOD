// The one translation unit that compiles the toolkit (standard library and, for the GDI glyphs,
// <windows.h>): the definitions are .inl files, so that the standalone tests and the preview tool of
// xr_3da/tests compile the same code. Every .inl file is included here and in no other translation
// unit of the module. No engine header: in a project this file does not use the precompiled header.
//
// The folder is a copy of the clean part of the TAS editor's toolkit; tools/srm_ui_drift_check.py
// compares the two. Make a fix in both.

#include "SrmUiDraw.inl"
#include "SrmUiAtlas.inl"
#include "SrmUiContext.inl"
#include "SrmUiWidgets.inl"
#include "SrmUiTimelineMath.inl"
#include "SrmUiGeometry.inl"
#include "SrmUiCamera.inl"
#include "SrmUiWorldDraw.inl"
#include "SrmUiKeys.inl"
#include "SrmUiGdiFont.inl"          // last: it brings <windows.h> and its macros
