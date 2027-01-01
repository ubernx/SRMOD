#pragma once

// The project of the demo editor (spec H.6 to H.8, H.10.3): its text file, the render presets and their file, the
// ranges of the render parameters, and the undo list. Pure. SrmEdProject.cpp needs /std:c++17 (<charconv>: number
// texts that depend neither on the locale nor on the precision of the x87 unit); the headers do not.
//
// Both files are strict: an unknown, repeated or missing field is an error, and the result is changed on success only.
// Nothing in them can name a folder, a program or a console command.
//
// Project file: "srproj 1" first, "end" last; a line starting with # is a comment. A shot line is followed by its path
// as the unchanged text of a path file ("srcam 1" to "end"). Times are microseconds of file time, the real time of the take;
// the editor works in demo time, which is paced for a lockstep take. EdProjectParse and EdProjectWrite do not convert:
// EdProjectToDemo maps a project read for the take, EdProjectToFile one about to be written (both in SrmEdTypes.h). They
// map ranges, bookmarks, speed keys, shot in and out, and every key of a path at its time t_first + t; the t_first of a
// freeze shot is film time and stays. Keys and speed keys stay strictly ascending (one that would meet the one before
// lies 1 us behind it), and an edge that was behind the other stays behind it. File -> demo -> file is stable after one
// round.

#include <string.h>
#include "SrmEdTypes.h"

namespace srmd { namespace ed {

const int    kEdMaxKeys = 8192;                                   // of all shots together: a copy of the project stays below 2 MB
const int    kEdMaxShots = 256, kEdMaxRanges = 256, kEdMaxBookmarks = 1024, kEdMaxPresets = 64;
const size_t kEdMaxProjectFile = 16 * 1024 * 1024, kEdMaxPresetFile = 256 * 1024;
const size_t kEdUndoLevels = 200, kEdUndoBytes = 64 * 1024 * 1024;
const uint32_t kEdHudFirstPerson = 0x7FFE;                       // groups 1 to 14, including the recorded pointer
const float  kEdHudScaleMin = 0.25f, kEdHudScaleMax = 4;          // SEdHudXf (extra K.4)
const float  kEdHudMoveX = 1920, kEdHudMoveY = 1080;
const int    kEdHudXfGroup[eHudXfCount] = { 11, 12, 13 };         // timer, speedometer, position

// Not a NaN and not infinite, by the bits: the game is built with /fp:fast, which may drop v != v.
inline bool EdFinite(float v) { uint32_t b; memcpy(&b, &v, 4); return (b & 0x7F800000u) != 0x7F800000u; }

inline bool EdFxValueValid(int key, float value)
{
	if (key < 0 || key >= FxCount || !EdFinite(value)) return false;
	const FxParam& param = FxInfo(key);
	return value >= param.low && value <= param.high && (param.step < 1.f || value == (float)(int)value);
}

SEdProject EdProjectDefault();                                   // no shots, the HUD groups of the first person, preset 1080p60
// What the file can hold: limits, finite numbers, clean names, keys in order. Every function of SrmEdPathEdit.h
// keeps a valid project valid. EdProjectWrite says false for anything else.
bool       EdProjectValid(const SEdProject& p, const char** why = 0);
size_t     EdKeyCount(const SEdProject& p);                      // camera keys of all shots
// A name as files and fields may have it: a-z 0-9 _ -, anything else becomes _ (H.8). size counts the zero.
void       EdNameReduce(const char* text, char* out, size_t size);
// What was typed as the name of a shot, range or bookmark: without control characters and blanks at the ends, at most 48
// characters. The project file has every character outside a-z 0-9 _ - as %xx.
void       EdNameText(const char* text, char (&out)[kEdNameSize]);

// The preset file holds any number of presets. EdPresetWrite puts r under name into the file text out: it replaces the
// preset of that name or adds one; an empty out becomes a new file. False, and out unchanged: bad parameters, a bad
// name, or a text in out that is no preset file.
int         EdPresetNames  (const char* text, size_t n, char names[][32], int cap);     // in the order of the file; -1: not a preset file
int         EdPresetFault  (const char* text, size_t n, std::string* why = 0);     // the line, from 1, at which the text stops being a preset file; 0: it is one
// Takes the preset of that name out of the file text. False, and text unchanged: no such preset, or not a preset file.
// The last one leaves a file without presets ("srpreset 1").
bool        EdPresetDelete (const char* name, std::string& text);
bool        EdPresetIsBuiltIn(const char* name);                // one of the five names of EdPresetBuiltIn
const char* EdPresetBuiltIn(int i, SEdRenderParams& out);        // the five presets of I.1: their names for i = 0, 1, ..., then NULL

// At most kEdUndoLevels steps, and at most kEdUndoBytes in both lists together: the steps farthest from the present state
// go first, the oldest before those that could be redone. The nearest step of each list always stays.
class CEdUndo
{
public:
	void Push(const SEdProject& p);                              // p as it was before the edit; forgets what could be redone
	bool Undo(SEdProject& p);                                    // false: nothing to undo, p unchanged
	bool Redo(SEdProject& p);
	void Clear();
	size_t UndoCount() const { return m_undo.size(); }
	size_t RedoCount() const { return m_redo.size(); }
	size_t Bytes() const;                                        // memory of both lists
private:
	void Trim();
	std::vector<SEdProject> m_undo, m_redo;                      // the newest last
};

}}
