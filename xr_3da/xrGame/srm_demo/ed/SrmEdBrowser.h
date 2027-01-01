#pragma once

// The browser of the demo editor (design H.1, G.1): a dialog of the
// engine's own UI, built in C++ from the textures and fonts of the main menu's spawn dialog, without XML and without
// anything added to gamedata. It lives in the main menu's dialog holder; over a running game the main menu is
// activated first. While it is shown it holds the exclusive owner "srm_demos_browser" (C.3 point 4): no other editor
// starts, and a running take goes on. The take ends when a demo is opened, not before.
//
// Files are read through ISrmDemoReader and checked by SRMDemoVerify, both on worker threads that call nothing of the
// engine. The browser never writes into a demo; it renames, moves and deletes files. Main thread only.

namespace srmd { namespace ed {

// "srm_demos_editor [file]". file: a name in demos\ or demos\_unsaved\; it is selected and opened. NULL or empty: the list.
void BrowserOpen	(LPCSTR file);
// A demo anywhere on the disk, opened from the browser as a click on "Open" does; a refusal is told in the log and in the
// browser. "": the path was not usable.
void BrowserOpenPath(const wchar_t* path);
void StartDemoWatch	();				// SrmEdStart.cpp: the demo of -srm_demo, if there is one; when the commands are registered
void BrowserClose	();				// back to the stock main menu
bool BrowserIsOpen	();
void BrowserHandOver();				// the demo that was chosen begins: the browser goes
void BrowserBack	(LPCSTR name, LPCSTR why);	// the demo of this name was closed: the browser again, with it selected
// "srm_demos_test_browser <verb>" for the harness, see SrmEdConsole.cpp.
void BrowserTest	(LPCSTR args);

}}
