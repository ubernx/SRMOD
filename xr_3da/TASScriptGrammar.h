// The script language of the TAS replayer: reading a script file, splitting its event text
// into tokens, compiling the tokens into cells (opcode, value) with a zone table and a
// console-command table, and the zone geometry the executor tests positions against.
//
// The engine (xr_3da/TASReplayer.cpp), the game module and standalone tests share this
// header, so it uses the C and C++ standard library only. The code was moved here from
// TASReplayer.cpp without changing what it produces; tools/tas_tests/corpus/golden holds the
// dumps of the replayer before the move, and the grammar_golden scenario and
// xr_3da/tests/tas_script_grammar_test.cpp compare against them.
#ifndef XR_3DA_TAS_SCRIPT_GRAMMAR_H_INCLUDED
#define XR_3DA_TAS_SCRIPT_GRAMMAR_H_INCLUDED
#pragma once

#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4995)	// the engine marks sinf, cosf, sqrtf, fabsf and strlen as deprecated
#endif

namespace tasg
{
	// The opcodes of the compiled cells. The numbers are the ones of the replayer's ETASOpcode.
	enum EOpcode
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

		// The lift tokens (design 2026-11-21-tas-elevator, 3.3).
		opWaitVelHAbove = 212,		// velH >= value
		opWaitVelHBelow = 213,		// velH <= value
		opWaitVelVAbove = 214,		// vy >= value
		opWaitVelVBelow = 215,		// vy <= value
		opWaitLiftWindow = 216,		// value: the opposite key mask
		opLiftBase = 217,
		opWaitRiseRel = 218,
		opWaitFallRel = 219,
		opLiftKey = 220,			// value: the key mask
		opLiftFloor = 221,
		opLiftCap = 222,
		opWaitLiftAccel = 223,		// value: the target height
		opWaitLiftExit = 224,
		opLiftPrimer = 225,			// token id only, never a cell
		opLiftBounce = 226,			// token id only, never a cell
		opLiftFinal = 227,
		opWaitJumpLead = 228,		// value: ticks
		opWaitStartHeight = 229,	// value: the height (liftprimer start=, ruling S-61)
		opLiftCeiling = 230,		// value: the height (ceiling= of liftaccel and liftbounce, ruling S-73)
		opWaitLevelChange = 231,	// value: 0 or 1, the answer to the change-level box (design 2026-11-24-tas-levelchange-gate, 5.1)
		// The elevator optimizations (design 2026-12-04-tas-elevator-optimizations, 5, 6, 8).
		opLiftPrimerFast = 232,		// token id only, never a cell
		opWaitFastRelease = 233,	// value: key | opposite << 4
		opLiftFastLead = 234,		// value: ticks (liftprimerfast lead=)
		opWaitLiftTurn = 235,		// token id and final cell; value: the yaw in degrees
		opLiftTurnKey = 236,		// value: the key mask of liftturn key=
		opLiftLazy = 237,			// value: 1, liftaccel lazyheight= (right before 223)

		opConsoleCommand = 300,
	};

	enum EScriptType
	{
		eScriptInvalid = 0,
		eScriptLevel,
		eScriptDefault,
		eScriptExtended,
	};

	// The reload of a level script (plan 2026-11-27-tas-level-reload-types, 1.1): script_type level_hardreload gives
	// eReloadHard, level_reload eReloadSoft, every other type eReloadNone. The values equal tasreload::EKind (TASLevelReloadRules.h).
	enum EScriptReload
	{
		eReloadNone = 0,
		eReloadHard,
		eReloadSoft,
	};

	struct SVec3
	{
		float x, y, z;
	};

	struct SZone
	{
		SVec3 center, extents;
		float yaw_deg, pitch_deg;
		SVec3 axis_length, axis_height, axis_width;
	};

	struct SCell
	{
		int opcode;
		float value;
	};

	struct SProgram
	{
		std::vector<SCell> cells;
		std::vector<std::string> console_commands;
		std::vector<SZone> zones;
	};

	enum ETokenKind
	{
		eTokHold,		// +name / -name
		eTokPulse,		// a trigger word
		eTokFunction,	// yawspeed, pitchspeed, yaw, pitch, cursorX, cursorY
		eTokWait,		// waitPH, waitMS, loadingStage, airborne, ground, zone
		eTokInclude,	// run(name)
		eTokConsole,	// everything else, sent to the console as written
		eTokDropped,	// a token that compiles to nothing; diagnostic says why
	};

	// The arguments of a lift token (design 2026-11-21-tas-elevator, 3.3). cmp is ">=", "<=", ">" or "<" as
	// written (a bare number stores ">="); value is the number as written.
	struct SLift
	{
		unsigned key = 0, opposite = 0;		// key masks: forward 1, back 2, moveleft 4, moveright 8
		int count = 0;
		float up = 0.f, down = 0.f, target = 0.f, floor = 0.f, cap = 0.f, final_y = 0.f;
		int lead = 0, extra = 0;
		std::string cmp;
		float value = 0.f;
		bool has_floor = false, has_cap = false, has_final = false;
		bool has_start = false;				// liftprimer start=<y> (ruling S-61)
		float start_y = 0.f;
		bool has_ceiling = false;			// liftaccel and liftbounce ceiling=<y> (ruling S-73)
		float ceiling = 0.f;
		bool has_lead = false;				// lead= written (liftprimer and liftprimerfast; liftprimer's cells and text ignore it)
		bool has_lazy = false;				// liftaccel lazyheight=<y>: the height is in target
		unsigned turn_key = 0;				// liftturn key=<k>, 0 = none; the yaw is in target
	};

	struct STokenInfo
	{
		ETokenKind kind = eTokConsole;
		int opcode = 0;				// 0 for include and dropped tokens
		bool hold_on = false;		// holds: '+' or '-'
		float value = 0.f;			// functions, timed waits, loading stage (as compiled)
		bool has_zone = false;
		SZone zone = SZone();		// zone waits
		std::string name;			// lower-case keyword; for an include the target name without quotes and without .ltx
		std::string text;			// the token as written, trimmed
		std::string diagnostic;		// dropped tokens: the replayer's message without prefix and owner; else empty
		bool has_lift = false;		// a lift token (opcodes 212 to 237): its arguments in lift
		SLift lift;
	};

	struct SScriptHeader
	{
		EScriptType type = eScriptInvalid;
		std::string level_name, level_key;
		bool has_start_zone = false;
		SZone start_zone = SZone();
		bool autostart = true;		// [script_stats] autostart = on|off (also 1|0, true|false); another value gives the default, true
		EScriptReload reload = eReloadNone;	// level_hardreload: eReloadHard, level_reload: eReloadSoft (the type is eScriptLevel for both)
	};

	struct SParsedFile
	{
		bool accepted = false;
		std::string reject_reason;	// empty for an accepted file; "no valid script_type" (the replayer says nothing); for a level script
									// without level_name or start_zone the end of the replayer's message, after "level script '<file>' "
		bool has_stats_section = false;
		bool has_script_type = false;	// a script_type key was read
		std::string script_type_text;	// its value, lower case, quotes stripped
		std::string level_name_text;	// the level_name value as written in the file, quotes stripped (header.level_name is its normalised key)
		SScriptHeader header;
		std::string event_source;
		// Every key = value line of [editor], in file order: the key lower case and trimmed, the value trimmed (no comment is
		// stripped: the editor writes and reads these values whole). Unknown keys are kept, so that a later key needs no parser
		// change; EditorValue gives the first value of a key. The true run's start check reads the start_* keys from here
		// (plan 2026-12-03-tas-loot-live-vs-true, W2).
		std::vector<std::pair<std::string, std::string> > editor_values;
	};

	// The first value of an [editor] key (key compared lower case); empty when the file has no such key.
	inline std::string EditorValue(const SParsedFile& file, const std::string& key)
	{
		std::string k;
		for (std::string::size_type i = 0; i < key.size(); ++i)
			k += (char)tolower((unsigned char)key[i]);
		for (size_t i = 0; i < file.editor_values.size(); ++i)
			if (file.editor_values[i].first == k)
				return file.editor_values[i].second;
		return std::string();
	}

	enum EResolveResult
	{
		eResolved = 0,		// out_nested holds the compiled target
		eNotFound,			// no script of that name
		eNotExtended,		// the target exists but is not script_type=extended
	};

	// Resolves the target of run(name) for CompileTokens. Resolve returns eResolved with the
	// compiled target in out_nested, or the reason why the target cannot be included.
	struct IRunResolver
	{
		virtual ~IRunResolver() {}
		virtual EResolveResult Resolve(const std::string& target_name, const std::string& owner_name, SProgram& out_nested) = 0;
	};

	struct SDiagnostic
	{
		int token;					// the ordinal of the top-level token
		std::string text;			// as the replayer logs it, without the "[tas_replayer]" prefix
	};

	inline bool ParseZoneText(const std::string& text, SZone& out);
	inline std::string FormatFloatShortest(float v);
	inline void FinalizeZone(SZone& zone);

	// -----------------------------------------------------------------------------------------
	// Engine helpers, copied so that every input gives the same bits as in the engine.

	// iFloor of xrCore/_bitwise.h.
	inline int IFloor(float x)
	{
		int a			= *(const int*)(&x);
		int exponent	= (127 + 31) - ((a >> 23) & 0xFF);
		int r			= (((unsigned)(a) << 8) | (1U << 31)) >> exponent;
		exponent		+= 31-127;
		{
			int imask	=	(!(((( (1<<(exponent)))-1)>>8)&a));
			exponent	-=	(31-127)+32;
			exponent	>>=	31;
			a			>>=	31;
			r			-=	(imask&a);
			r			&=	exponent;
			r			^=	a;
		}
		return r;
	}

	// iCeil of xrCore/_bitwise.h.
	inline int ICeil(float x)
	{
		int a			= (*(const int*)(&x));
		int exponent	= (127 + 31) - ((a >> 23) & 0xFF);
		int r			= (((unsigned)(a) << 8) | (1U << 31)) >> exponent;
		exponent		+= 31-127;
		{
			int imask	=	(!(((( (1<<(exponent)))-1)>>8)&a));
			exponent	-=	(31-127)+32;
			exponent	>>=	31;
			a			=	~((a-1)>>31);		/* change sign */
			r			-=	(imask&a);
			r			&=	exponent;
			r			^=	a;
			r			=	-r;					/* change sign */
		}
		return r;
	}

	namespace detail
	{
		const float kPi = 3.1415926535897932384626433832795f;	// PI of xrCore/vector.h
		const float kEpsS = 0.0000001f;							// EPS_S of xrCore/vector.h
		const float kZoneContainsEpsilon = 0.001f;
		// The smallest normal float, 2^-126. Not FLT_MIN: FLT_MIN is -FLT_MAX in engine sources (xrCore/_types.h:47).
		const float kFloatMinNormal = 1.17549435e-38f;

		inline float max_of(float a, float b) { return a > b ? a : b; }	// _max of xrCore
		inline float min_of(float a, float b) { return a < b ? a : b; }	// _min of xrCore

		inline SVec3 vec(float x, float y, float z)
		{
			SVec3 v;
			v.x = x;
			v.y = y;
			v.z = z;
			return v;
		}

		inline SVec3 sub(const SVec3& a, const SVec3& b) { return vec(a.x - b.x, a.y - b.y, a.z - b.z); }
		inline float dot(const SVec3& a, const SVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

		// Fvector::normalize_safe
		inline void normalize_safe(SVec3& v)
		{
			float magnitude = v.x * v.x + v.y * v.y + v.z * v.z;
			if (magnitude > FLT_MIN) {
				magnitude = sqrtf(1 / magnitude);
				v.x *= magnitude;
				v.y *= magnitude;
				v.z *= magnitude;
			}
		}

		// Fvector::crossproduct(v1, v2)
		inline SVec3 crossproduct(const SVec3& v1, const SVec3& v2)
		{
			return vec(v1.y * v2.z - v1.z * v2.y, v1.z * v2.x - v1.x * v2.z, v1.x * v2.y - v1.y * v2.x);
		}

		inline float axis_component(const SVec3& value, int axis_index)
		{
			switch (axis_index)
			{
			case 0: return value.x;
			case 1: return value.y;
			default: return value.z;
			}
		}

		inline std::string trim_copy(const std::string& value)
		{
			std::string::size_type begin = 0;
			std::string::size_type end = value.size();
			while (begin < end) {
				const char c = value[begin];
				if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
					break;
				++begin;
			}
			while (end > begin) {
				const char c = value[end - 1];
				if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
					break;
				--end;
			}
			return value.substr(begin, end - begin);
		}

		inline std::string lower_copy(const std::string& value)
		{
			std::string result = value;
			for (std::string::size_type i = 0; i < result.size(); ++i)
				result[i] = (char)tolower((unsigned char)result[i]);
			return result;
		}

		inline bool ends_with_no_case(const std::string& value, const char* suffix)
		{
			const std::string lower_value = lower_copy(value);
			const std::string lower_suffix = lower_copy(std::string(suffix));
			if (lower_suffix.size() > lower_value.size())
				return false;
			return lower_value.compare(lower_value.size() - lower_suffix.size(), lower_suffix.size(), lower_suffix) == 0;
		}

		inline std::string strip_quotes(const std::string& value)
		{
			std::string result = trim_copy(value);
			if (result.size() >= 2 && result[0] == '"' && result[result.size() - 1] == '"')
				result = result.substr(1, result.size() - 2);
			return trim_copy(result);
		}

		inline std::string strip_extension(const std::string& file_name)
		{
			std::string result = file_name;
			const std::string::size_type dot_pos = result.find_last_of('.');
			if (dot_pos != std::string::npos)
				result.erase(dot_pos);
			return result;
		}

		inline std::string strip_numeric_variant_suffix(const std::string& lower_name)
		{
			const std::string::size_type underscore = lower_name.find_last_of('_');
			if (underscore == std::string::npos || underscore + 1 >= lower_name.size())
				return lower_name;
			for (std::string::size_type i = underscore + 1; i < lower_name.size(); ++i) {
				if (!isdigit((unsigned char)lower_name[i]))
					return lower_name;
			}
			return lower_name.substr(0, underscore);
		}

		// strtod, then the cast to float; trailing whitespace is allowed, nothing else.
		inline bool parse_float_token(const std::string& text, float& out_value)
		{
			const std::string value = trim_copy(text);
			if (value.empty())
				return false;
			char* end_ptr = 0;
			out_value = (float)strtod(value.c_str(), &end_ptr);
			return end_ptr && trim_copy(std::string(end_ptr)).empty();
		}

		inline bool parse_float_list(const std::string& text, std::vector<float>& out_values)
		{
			out_values.clear();
			const std::string value = trim_copy(text);
			if (value.empty())
				return false;

			std::string current;
			for (std::string::size_type i = 0; i < value.size(); ++i) {
				if (value[i] == ',') {
					float parsed = 0.f;
					if (!parse_float_token(current, parsed))
						return false;
					out_values.push_back(parsed);
					current.clear();
				}
				else {
					current.push_back(value[i]);
				}
			}

			float parsed = 0.f;
			if (!parse_float_token(current, parsed))
				return false;
			out_values.push_back(parsed);
			return !out_values.empty();
		}

		// First '(' and last ')'; text after the last ')' is ignored.
		inline bool parse_function_call(const std::string& token, std::string& out_name, std::string& out_args)
		{
			const std::string::size_type open = token.find('(');
			const std::string::size_type close = token.find_last_of(')');
			if (open == std::string::npos || close == std::string::npos || close <= open)
				return false;
			out_name = lower_copy(trim_copy(token.substr(0, open)));
			out_args = trim_copy(token.substr(open + 1, close - open - 1));
			return !out_name.empty();
		}

		inline bool unwrap_zone_call(const std::string& text, std::string& out_inner)
		{
			std::string name;
			std::string args;
			if (!parse_function_call(trim_copy(text), name, args) || name != "zone")
				return false;
			out_inner = args;
			return true;
		}

		inline void compute_zone_basis(float yaw_deg, float pitch_deg, SVec3& axis_length, SVec3& axis_height, SVec3& axis_width)
		{
			const float yaw = yaw_deg * kPi / 180.0f;
			const float pitch = pitch_deg * kPi / 180.0f;

			axis_length = vec(cosf(pitch) * cosf(yaw), sinf(pitch), cosf(pitch) * sinf(yaw));
			normalize_safe(axis_length);
			axis_width = vec(-sinf(yaw), 0.f, cosf(yaw));
			normalize_safe(axis_width);
			axis_height = crossproduct(axis_width, axis_length);
			normalize_safe(axis_height);
			if (dot(axis_height, axis_height) <= kEpsS)
				axis_height = vec(0.f, 1.f, 0.f);
		}

		inline void build_zone_from_aabb(const SVec3& a, const SVec3& b, SZone& out_zone)
		{
			out_zone.center = vec(a.x + b.x, a.y + b.y, a.z + b.z);
			out_zone.center.x *= 0.5f;
			out_zone.center.y *= 0.5f;
			out_zone.center.z *= 0.5f;
			out_zone.extents = vec(fabsf(a.x - b.x) * 0.5f, fabsf(a.y - b.y) * 0.5f, fabsf(a.z - b.z) * 0.5f);
			out_zone.yaw_deg = 0.f;
			out_zone.pitch_deg = 0.f;
			FinalizeZone(out_zone);
		}

		inline SZone empty_zone()
		{
			SZone zone;
			std::memset(&zone, 0, sizeof(zone));
			return zone;
		}

		inline unsigned float_bits(float value)
		{
			unsigned bits;
			std::memcpy(&bits, &value, sizeof(bits));
			return bits;
		}

		inline std::string hex_word(float value)
		{
			char buffer[16];
			std::snprintf(buffer, sizeof(buffer), "%08X", float_bits(value));
			return buffer;
		}

		inline std::string number(int value)
		{
			char buffer[16];
			std::snprintf(buffer, sizeof(buffer), "%d", value);
			return buffer;
		}

		// " w1 w2 ... w17": centre, extents, yaw, pitch, axis_length, axis_height, axis_width.
		inline std::string zone_words(const SZone& zone)
		{
			const float words[17] = {
				zone.center.x, zone.center.y, zone.center.z, zone.extents.x, zone.extents.y, zone.extents.z,
				zone.yaw_deg, zone.pitch_deg,
				zone.axis_length.x, zone.axis_length.y, zone.axis_length.z,
				zone.axis_height.x, zone.axis_height.y, zone.axis_height.z,
				zone.axis_width.x, zone.axis_width.y, zone.axis_width.z,
			};
			std::string result;
			for (int i = 0; i < 17; ++i)
				result += " " + hex_word(words[i]);
			return result;
		}

		inline bool same_zone_bits(const SZone& a, const SZone& b)
		{
			return zone_words(a) == zone_words(b);
		}

		inline int hold_opcode(const std::string& name)
		{
			if (name == "crouch") return opHoldCrouch;
			if (name == "moveleft") return opHoldMoveLeft;
			if (name == "moveright") return opHoldMoveRight;
			if (name == "forward") return opHoldForward;
			if (name == "back") return opHoldBack;
			if (name == "walk") return opHoldWalk;
			if (name == "left") return opHoldLeft;
			if (name == "right") return opHoldRight;
			if (name == "up") return opHoldUp;
			if (name == "down") return opHoldDown;
			if (name == "leanleft") return opHoldLeanLeft;
			if (name == "leanright") return opHoldLeanRight;
			if (name == "fire") return opHoldFire;
			if (name == "zoom") return opHoldZoom;
			if (name == "jump") return opHoldJump;
			if (name == "autosprint") return opHoldAutosprint;
			return 0;
		}

		inline int trigger_opcode(const std::string& token)
		{
			if (token == "inventory") return opTriggerInventory;
			if (token == "medkit") return opTriggerMedkit;
			if (token == "bandage") return opTriggerBandage;
			if (token == "sprint") return opTriggerSprint;
			if (token == "drop") return opTriggerDrop;
			if (token == "quicksave") return opTriggerQuicksave;
			if (token == "quickload") return opTriggerQuickload;
			if (token == "jump") return opTriggerJump;
			if (token == "knife") return opTriggerKnife;
			if (token == "pistol") return opTriggerPistol;
			if (token == "rifle") return opTriggerRifle;
			if (token == "nade") return opTriggerNade;
			if (token == "binoc") return opTriggerBinoc;
			if (token == "bolt") return opTriggerBolt;
			if (token == "reload") return opTriggerReload;
			if (token == "type") return opTriggerAmmoType;
			if (token == "launcher") return opTriggerLauncher;
			if (token == "use") return opTriggerUse;
			if (token == "pause") return opTriggerPause;
			if (token == "escape") return opTriggerEscape;
			if (token == "firemode") return opTriggerFiremode;
			if (token == "timeaccel") return opTriggerTimeAccel;
			if (token == "timedeccel") return opTriggerTimeDecel;
			if (token == "mouse1click") return opTriggerMouse1Click;
			if (token == "mouse2click") return opTriggerMouse2Click;
			return 0;
		}

		// The functions with one number argument: lower-case name, opcode, kind, the name in messages.
		struct SNumberFunction
		{
			const char* name;
			int opcode;
			ETokenKind kind;
			const char* message_name;
		};

		inline const SNumberFunction* number_function(const std::string& name)
		{
			static const SNumberFunction functions[] = {
				{ "waitph", opWaitPH, eTokWait, "waitPH" },
				{ "waitms", opWaitMS, eTokWait, "waitMS" },
				{ "yawspeed", opYawSpeed, eTokFunction, "yawspeed" },
				{ "pitchspeed", opPitchSpeed, eTokFunction, "pitchspeed" },
				{ "yaw", opYawAbsolute, eTokFunction, "yaw" },
				{ "pitch", opPitchAbsolute, eTokFunction, "pitch" },
				{ "cursorx", opCursorX, eTokFunction, "cursorX" },
				{ "cursory", opCursorY, eTokFunction, "cursorY" },
				{ "loadingstage", opWaitLoadingStage, eTokWait, "loadingStage" },
			};
			for (size_t i = 0; i < sizeof(functions) / sizeof(functions[0]); ++i) {
				if (name == functions[i].name)
					return &functions[i];
			}
			return 0;
		}

		inline STokenInfo make_info(const std::string& text)
		{
			STokenInfo info;
			info.kind = eTokConsole;
			info.opcode = 0;
			info.hold_on = false;
			info.value = 0.f;
			info.has_zone = false;
			info.zone = empty_zone();
			info.text = text;
			return info;
		}

		// The threshold of a strict comparison: the neighbouring float towards +inf (up) or -inf; a
		// neighbour that would be 0 or denormal is 2^-126 (or 0 when the value lies on the other side
		// of 0), so that no denormal number is stored (design 2026-11-21-tas-elevator, 3.3).
		inline float strict_neighbour(float value, bool up)
		{
			const float infinity = std::numeric_limits<float>::infinity();
			const float next = nextafterf(value, up ? infinity : -infinity);
			if (fabsf(next) >= kFloatMinNormal)
				return next;
			if ((up && value < 0.f) || (!up && value > 0.f))
				return 0.f;
			return up ? kFloatMinNormal : -kFloatMinNormal;
		}

		// velH(<op><v>) and velV(<op><v>): <op> is >=, <=, > or <, none means >=. velH needs v >= 0, and
		// velH(<0) is dropped too: no horizontal speed is below 0.
		inline void classify_speed_gate(const std::string& function_name, const std::string& function_args, STokenInfo& info)
		{
			const bool horizontal = function_name == "velh";
			info.name = function_name;
			std::string cmp = ">=";
			std::string number = function_args;
			if (number.compare(0, 2, ">=") == 0 || number.compare(0, 2, "<=") == 0) {
				cmp = number.substr(0, 2);
				number = number.substr(2);
			}
			else if (!number.empty() && (number[0] == '>' || number[0] == '<')) {
				cmp = number.substr(0, 1);
				number = number.substr(1);
			}
			float value = 0.f;
			if (!parse_float_token(number, value) || value != value || (horizontal && !(value >= 0.f))
				|| (horizontal && cmp == "<" && value == 0.f)) {
				info.kind = eTokDropped;
				info.diagnostic = std::string("invalid ") + (horizontal ? "velH" : "velV") + "() argument '" + function_args + "'";
				return;
			}
			const bool above = cmp[0] == '>';
			info.kind = eTokWait;
			info.opcode = horizontal ? (above ? opWaitVelHAbove : opWaitVelHBelow) : (above ? opWaitVelVAbove : opWaitVelVBelow);
			info.value = cmp.size() == 2 ? value : strict_neighbour(value, above);
			info.has_lift = true;
			info.lift.cmp = cmp;
			info.lift.value = value;
		}

		// The arguments of a lift function, split at ',' and trimmed; "" gives no argument.
		inline std::vector<std::string> split_lift_args(const std::string& args)
		{
			std::vector<std::string> out;
			if (trim_copy(args).empty())
				return out;
			std::string current;
			for (std::string::size_type i = 0; i < args.size(); ++i) {
				if (args[i] == ',') {
					out.push_back(trim_copy(current));
					current.clear();
				}
				else
					current.push_back(args[i]);
			}
			out.push_back(trim_copy(current));
			return out;
		}

		// A key set (design 3.2): forward, back, moveleft, moveright, or several joined with '+', each
		// name once; case-insensitive. The mask: forward 1, back 2, moveleft 4, moveright 8; 0 when invalid.
		inline unsigned parse_key_set(const std::string& text)
		{
			static const char* const names[4] = { "forward", "back", "moveleft", "moveright" };
			unsigned mask = 0;
			std::string::size_type begin = 0;
			for (;;) {
				const std::string::size_type plus = text.find('+', begin);
				const std::string name = lower_copy(trim_copy(text.substr(begin, plus == std::string::npos ? std::string::npos : plus - begin)));
				unsigned bit = 0;
				for (int i = 0; i < 4; ++i) {
					if (name == names[i])
						bit = 1u << i;
				}
				if (!bit || (mask & bit))
					return 0;
				mask |= bit;
				if (plus == std::string::npos)
					return mask;
				begin = plus + 1;
			}
		}

		// The key set in canonical text: lower-case names in the order forward, back, moveleft, moveright, joined with '+'.
		inline std::string key_set_text(unsigned mask)
		{
			static const char* const names[4] = { "forward", "back", "moveleft", "moveright" };
			std::string text;
			for (int i = 0; i < 4; ++i) {
				if (mask & (1u << i))
					text += std::string(text.empty() ? "" : "+") + names[i];
			}
			return text;
		}

		// A whole number from low to high (written as any number strtod reads, without a fraction).
		inline bool parse_whole(const std::string& text, int low, int high, int& out_value)
		{
			float value = 0.f;
			if (!parse_float_token(text, value) || value != value || value != floorf(value) || value < (float)low || value > (float)high)
				return false;
			out_value = (int)value;
			return true;
		}

		// liftprimer(<key>, <opposite> [, lead=<n>] [, extra=<n>] [, start=<y>]) (design 6.1, ruling S-61): lead and extra
		// 0 to 100, start a number (not NaN); the named arguments in any order, each once. liftprimerfast (design
		// 2026-12-04-tas-elevator-optimizations, 5) takes the same arguments.
		inline void classify_lift_primer(const std::string& function_args, STokenInfo& info, bool fast = false)
		{
			info.name = fast ? "liftprimerfast" : "liftprimer";
			const std::vector<std::string> args = split_lift_args(function_args);
			bool ok = args.size() >= 2 && args.size() <= 5;
			bool has_extra = false;
			if (ok) {
				info.lift.key = parse_key_set(args[0]);
				info.lift.opposite = parse_key_set(args[1]);
				ok = info.lift.key != 0 && info.lift.opposite != 0;
			}
			for (size_t i = 2; ok && i < args.size(); ++i) {
				const std::string::size_type equals = args[i].find('=');
				if (equals == std::string::npos) {
					ok = false;
					break;
				}
				const std::string name = lower_copy(trim_copy(args[i].substr(0, equals)));
				const std::string number = args[i].substr(equals + 1);
				if (name == "lead" && !info.lift.has_lead) {
					info.lift.has_lead = true;
					ok = parse_whole(number, 0, 100, info.lift.lead);
				}
				else if (name == "extra" && !has_extra) {
					has_extra = true;
					ok = parse_whole(number, 0, 100, info.lift.extra);
				}
				else if (name == "start" && !info.lift.has_start) {
					info.lift.has_start = true;
					ok = parse_float_token(number, info.lift.start_y) && info.lift.start_y == info.lift.start_y;
				}
				else
					ok = false;
			}
			if (!ok) {
				info.lift = SLift();
				info.kind = eTokDropped;
				info.diagnostic = "invalid " + info.name + "() argument '" + function_args + "'";
				return;
			}
			info.kind = eTokWait;
			info.opcode = fast ? opLiftPrimerFast : opLiftPrimer;
			info.has_lift = true;
		}

		// liftbounce(<key>, <n>, <up>, <down> [, ceiling=<y>]) (design 7.1, ruling S-71): n 1 to 500, up and down 0 or
		// more; the fifth argument only as ceiling=<y>, a number (not NaN).
		inline void classify_lift_bounce(const std::string& function_args, STokenInfo& info)
		{
			info.name = "liftbounce";
			const std::vector<std::string> args = split_lift_args(function_args);
			bool ok = args.size() == 4 || args.size() == 5;
			if (ok) {
				info.lift.key = parse_key_set(args[0]);
				ok = info.lift.key != 0 && parse_whole(args[1], 1, 500, info.lift.count)
					&& parse_float_token(args[2], info.lift.up) && info.lift.up >= 0.f
					&& parse_float_token(args[3], info.lift.down) && info.lift.down >= 0.f;
			}
			if (ok && args.size() == 5) {
				const std::string::size_type equals = args[4].find('=');
				ok = equals != std::string::npos && lower_copy(trim_copy(args[4].substr(0, equals))) == "ceiling"
					&& parse_float_token(args[4].substr(equals + 1), info.lift.ceiling) && info.lift.ceiling == info.lift.ceiling;
				info.lift.has_ceiling = ok;
			}
			if (!ok) {
				info.lift = SLift();
				info.kind = eTokDropped;
				info.diagnostic = "invalid liftbounce() argument '" + function_args + "'";
				return;
			}
			info.kind = eTokWait;
			info.opcode = opLiftBounce;
			info.has_lift = true;
		}

		// liftaccel(<key>, <target> [, floor=<y>] [, cap=<v>] [, final=<y>] [, ceiling=<y>]) (design 7.3, ruling S-73): named
		// arguments in any order after the two positional ones, each once; cap 0 or more; a floor above the ceiling is refused.
		// The lazy form (design 2026-12-04-tas-elevator-optimizations, 8) writes lazyheight=<y> in any named position in
		// place of the positional target; the height goes to target. Both or neither: dropped.
		inline void classify_lift_accel(const std::string& function_args, STokenInfo& info)
		{
			info.name = "liftaccel";
			const std::vector<std::string> args = split_lift_args(function_args);
			bool ok = args.size() >= 2 && args.size() <= 6;
			const bool positional = ok && args[1].find('=') == std::string::npos;
			if (ok) {
				info.lift.key = parse_key_set(args[0]);
				ok = info.lift.key != 0
					&& (!positional || (parse_float_token(args[1], info.lift.target) && info.lift.target == info.lift.target));
			}
			for (size_t i = positional ? 2 : 1; ok && i < args.size(); ++i) {
				const std::string::size_type equals = args[i].find('=');
				if (equals == std::string::npos) {
					ok = false;
					break;
				}
				const std::string name = lower_copy(trim_copy(args[i].substr(0, equals)));
				const std::string number = args[i].substr(equals + 1);
				float value = 0.f;
				ok = parse_float_token(number, value) && value == value;
				if (ok && name == "floor" && !info.lift.has_floor) {
					info.lift.has_floor = true;
					info.lift.floor = value;
				}
				else if (ok && name == "cap" && !info.lift.has_cap && value >= 0.f) {
					info.lift.has_cap = true;
					info.lift.cap = value;
				}
				else if (ok && name == "final" && !info.lift.has_final) {
					info.lift.has_final = true;
					info.lift.final_y = value;
				}
				else if (ok && name == "ceiling" && !info.lift.has_ceiling) {
					info.lift.has_ceiling = true;
					info.lift.ceiling = value;
				}
				else if (ok && name == "lazyheight" && !positional && !info.lift.has_lazy) {
					info.lift.has_lazy = true;
					info.lift.target = value;
				}
				else
					ok = false;
			}
			if (ok && !positional && !info.lift.has_lazy)
				ok = false;
			if (ok && info.lift.has_floor && info.lift.has_ceiling && info.lift.floor > info.lift.ceiling)
				ok = false;
			if (!ok) {
				info.lift = SLift();
				info.kind = eTokDropped;
				info.diagnostic = "invalid liftaccel() argument '" + function_args + "'";
				return;
			}
			info.kind = eTokWait;
			info.opcode = opWaitLiftAccel;
			info.value = info.lift.target;
			info.has_lift = true;
		}

		// liftturn(<yaw> [, key=<k>]) (design 2026-12-04-tas-elevator-optimizations, 6): the yaw a finite number in degrees,
		// kept in target; key= a key set, kept in turn_key (0 = none).
		inline void classify_lift_turn(const std::string& function_args, STokenInfo& info)
		{
			info.name = "liftturn";
			const std::vector<std::string> args = split_lift_args(function_args);
			bool ok = (args.size() == 1 || args.size() == 2) && args[0].find('=') == std::string::npos
				&& parse_float_token(args[0], info.lift.target) && info.lift.target == info.lift.target
				&& fabsf(info.lift.target) <= FLT_MAX;
			if (ok && args.size() == 2) {
				const std::string::size_type equals = args[1].find('=');
				ok = equals != std::string::npos && lower_copy(trim_copy(args[1].substr(0, equals))) == "key";
				if (ok) {
					info.lift.turn_key = parse_key_set(args[1].substr(equals + 1));
					ok = info.lift.turn_key != 0;
				}
			}
			if (!ok) {
				info.lift = SLift();
				info.kind = eTokDropped;
				info.diagnostic = "invalid liftturn() argument '" + function_args + "'";
				return;
			}
			info.kind = eTokWait;
			info.opcode = opWaitLiftTurn;
			info.value = info.lift.target;
			info.has_lift = true;
		}

		// One hold cell per key of the mask, in the order forward, back, moveleft, moveright.
		inline void push_key_cells(SProgram& program, unsigned mask, bool on, std::vector<int>* out_cell_token, int token)
		{
			static const int opcodes[4] = { opHoldForward, opHoldBack, opHoldMoveLeft, opHoldMoveRight };
			for (int i = 0; i < 4; ++i) {
				if (mask & (1u << i)) {
					SCell cell;
					cell.opcode = opcodes[i];
					cell.value = on ? 1.f : 0.f;
					program.cells.push_back(cell);
					if (out_cell_token)
						out_cell_token->push_back(token);
				}
			}
		}

		// The function stage of the replayer's CompileFunctionToken: false when the name is not
		// a function, so that the token goes on to the trigger and console stages.
		inline bool classify_function(const std::string& function_name, const std::string& function_args, STokenInfo& info)
		{
			const SNumberFunction* function = number_function(function_name);
			if (function) {
				info.name = function_name;
				float value = 0.f;
				if (!parse_float_token(function_args, value)) {
					info.kind = eTokDropped;
					info.diagnostic = std::string("invalid ") + function->message_name + "() argument '" + function_args + "'";
					return true;
				}
				info.kind = function->kind;
				info.opcode = function->opcode;
				info.value = function->opcode == opWaitLoadingStage ? (float)IFloor(max_of(0.f, value) + 0.5f) : value;
				return true;
			}
			if (function_name == "airborne" || function_name == "ground") {
				info.name = function_name;
				info.kind = eTokWait;
				info.opcode = function_name == "airborne" ? opWaitAirborne : opWaitGround;
				return true;
			}
			if (function_name == "zone") {
				info.name = function_name;
				SZone zone = empty_zone();
				if (!ParseZoneText(function_args, zone)) {
					info.kind = eTokDropped;
					info.diagnostic = "invalid zone() argument '" + function_args + "'";
					return true;
				}
				info.kind = eTokWait;
				info.opcode = opWaitZone;
				info.has_zone = true;
				info.zone = zone;
				return true;
			}
			if (function_name == "velh" || function_name == "velv") {
				classify_speed_gate(function_name, function_args, info);
				return true;
			}
			if (function_name == "liftexit") {
				info.name = function_name;
				if (!function_args.empty()) {
					info.kind = eTokDropped;
					info.diagnostic = "invalid liftexit() argument '" + function_args + "'";
					return true;
				}
				info.kind = eTokWait;
				info.opcode = opWaitLiftExit;
				info.has_lift = true;
				return true;
			}
			if (function_name == "levelchange") {
				// levelchange(n) answers the change-level box: n is 0 (No) or 1 (Yes), an empty argument means 1.
				info.name = function_name;
				float value = 1.f;
				if (!function_args.empty() && (!parse_float_token(function_args, value) || (value != 0.f && value != 1.f))) {
					info.kind = eTokDropped;
					info.diagnostic = "invalid levelchange() argument '" + function_args + "'";
					return true;
				}
				info.kind = eTokWait;
				info.opcode = opWaitLevelChange;
				info.value = value;
				return true;
			}
			if (function_name == "liftprimer") {
				classify_lift_primer(function_args, info);
				return true;
			}
			if (function_name == "liftprimerfast") {
				classify_lift_primer(function_args, info, true);
				return true;
			}
			if (function_name == "liftturn") {
				classify_lift_turn(function_args, info);
				return true;
			}
			if (function_name == "liftbounce") {
				classify_lift_bounce(function_args, info);
				return true;
			}
			if (function_name == "liftaccel") {
				classify_lift_accel(function_args, info);
				return true;
			}
			if (function_name == "run") {
				std::string target_name = strip_quotes(function_args);
				if (ends_with_no_case(target_name, ".ltx"))
					target_name = strip_extension(target_name);
				info.kind = eTokInclude;
				info.name = target_name;
				return true;
			}
			return false;
		}

		inline void push_cell(SProgram& program, int opcode, float value, std::vector<int>* out_cell_token, int token)
		{
			SCell cell;
			cell.opcode = opcode;
			cell.value = value;
			program.cells.push_back(cell);
			if (out_cell_token)
				out_cell_token->push_back(token);
		}

		// The cells of liftprimer (design 6.2), liftprimerfast (design 2026-12-04-tas-elevator-optimizations, 5), liftbounce
		// (design 7.1) and liftturn (design 2026-12-04, 6); 225, 226 and 232 are never cells.
		inline void push_lift_cells(SProgram& program, const STokenInfo& info, std::vector<int>* out_cell_token, int token)
		{
			const SLift& lift = info.lift;
			if (info.opcode == opLiftPrimer || info.opcode == opLiftPrimerFast) {
				push_cell(program, opHoldCrouch, 1.f, out_cell_token, token);
				push_key_cells(program, lift.key, true, out_cell_token, token);
				// Stage 1 is the only difference: fast = [234 lead iff written] then 233 (key | opposite<<4); else 228 lead.
				if (info.opcode == opLiftPrimerFast) {
					if (lift.has_lead)
						push_cell(program, opLiftFastLead, (float)lift.lead, out_cell_token, token);
					push_cell(program, opWaitFastRelease, (float)(lift.key | (lift.opposite << 4)), out_cell_token, token);
				}
				else
					push_cell(program, opWaitJumpLead, (float)lift.lead, out_cell_token, token);
				push_key_cells(program, lift.key, false, out_cell_token, token);
				push_cell(program, opWaitLiftWindow, (float)lift.opposite, out_cell_token, token);
				if (lift.extra > 0)
					push_cell(program, opWaitPH, (float)lift.extra, out_cell_token, token);
				push_cell(program, opTriggerJump, 0.f, out_cell_token, token);
				push_cell(program, opWaitAirborne, 0.f, out_cell_token, token);
				if (lift.has_start)
					push_cell(program, opWaitStartHeight, lift.start_y, out_cell_token, token);
				else
					push_cell(program, opWaitVelVBelow, -0.05f, out_cell_token, token);
				push_key_cells(program, lift.opposite, true, out_cell_token, token);
			}
			else if (info.opcode == opWaitLiftTurn) {
				if (lift.turn_key)
					push_cell(program, opLiftTurnKey, (float)lift.turn_key, out_cell_token, token);
				push_cell(program, opWaitLiftTurn, lift.target, out_cell_token, token);
			}
			else if (info.opcode == opLiftBounce) {
				push_cell(program, opLiftBase, 0.f, out_cell_token, token);
				if (lift.has_ceiling)
					push_cell(program, opLiftCeiling, lift.ceiling, out_cell_token, token);
				push_key_cells(program, lift.key, true, out_cell_token, token);
				for (int k = 1; k <= lift.count; ++k) {
					push_cell(program, opWaitRiseRel, (float)k * lift.up, out_cell_token, token);
					push_key_cells(program, lift.key, false, out_cell_token, token);
					push_cell(program, opWaitFallRel, (float)k * lift.down, out_cell_token, token);
					push_key_cells(program, lift.key, true, out_cell_token, token);
				}
			}
		}

		// The values of a liftaccel token after the chain rule (design 7.3): the planning height of cell 227 and
		// the cap of cell 222. CompileTokens fills them from the last token to the first.
		struct SLiftChain
		{
			bool has_cap = false, has_final = false;
			float cap = 0.f, final_y = 0.f;
		};

		// The cells of liftaccel: (220, mask) (221, floor)? (222, cap)? (227, final)? (230, ceiling)? (237, 1)? (223, target);
		// (237, 1) only for lazyheight=.
		inline void push_lift_accel_cells(SProgram& program, const STokenInfo& info, const SLiftChain& chain, std::vector<int>* out_cell_token, int token)
		{
			push_cell(program, opLiftKey, (float)info.lift.key, out_cell_token, token);
			if (info.lift.has_floor)
				push_cell(program, opLiftFloor, info.lift.floor, out_cell_token, token);
			if (chain.has_cap)
				push_cell(program, opLiftCap, chain.cap, out_cell_token, token);
			if (chain.has_final)
				push_cell(program, opLiftFinal, chain.final_y, out_cell_token, token);
			if (info.lift.has_ceiling)
				push_cell(program, opLiftCeiling, info.lift.ceiling, out_cell_token, token);
			if (info.lift.has_lazy)
				push_cell(program, opLiftLazy, 1.f, out_cell_token, token);
			push_cell(program, opWaitLiftAccel, info.lift.target, out_cell_token, token);
		}

		// The chain rule and the cap of a chain (design 7.3), from the last token to the first. Token i is chained
		// when token i+1 is a compiled liftaccel with the same key mask; any other token between breaks the chain.
		inline void lift_chain_values(const std::vector<STokenInfo>& infos, std::vector<SLiftChain>& out)
		{
			out.assign(infos.size(), SLiftChain());
			float next_plan = 0.f;
			for (size_t k = infos.size(); k-- > 0;) {
				const STokenInfo& info = infos[k];
				if (info.kind != eTokWait || info.opcode != opWaitLiftAccel)
					continue;
				const bool chained = k + 1 < infos.size() && infos[k + 1].kind == eTokWait && infos[k + 1].opcode == opWaitLiftAccel
					&& infos[k + 1].lift.key == info.lift.key;
				SLiftChain& chain = out[k];
				if (info.lift.has_final) {
					chain.has_final = true;
					chain.final_y = info.lift.final_y;
				}
				else if (chained) {
					chain.has_final = true;
					chain.final_y = next_plan;
				}
				chain.has_cap = info.lift.has_cap;
				chain.cap = info.lift.cap;
				if (chained && out[k + 1].has_cap && (!chain.has_cap || out[k + 1].cap < chain.cap)) {
					chain.has_cap = true;
					chain.cap = out[k + 1].cap;
				}
				// The planning height of this token is passed on to the token before; its own cell 227 keeps final_y.
				next_plan = chain.has_final ? (chain.final_y > info.lift.target ? chain.final_y : info.lift.target) : info.lift.target;
			}
		}

		// A compiled lift token: liftprimer, liftprimerfast, liftbounce, liftaccel, liftturn or liftexit (velH, velV and
		// dropped tokens are not).
		inline bool is_lift_token(const STokenInfo& info)
		{
			return info.kind == eTokWait && (info.opcode == opLiftPrimer || info.opcode == opLiftPrimerFast || info.opcode == opLiftBounce
				|| info.opcode == opWaitLiftAccel || info.opcode == opWaitLiftTurn || info.opcode == opWaitLiftExit);
		}

		// The chain warning (ruling S-63): a capped liftaccel B (cap above 0) whose nearest compiled lift token before it is
		// a liftaccel A with B's key set that is not the token right before B, with no cap or a cap above B's. Only a
		// diagnostic: the cells and the tokens are those of a compile without it.
		inline void lift_chain_warnings(const std::vector<STokenInfo>& infos, const std::string& owner_name, std::vector<SDiagnostic>& out)
		{
			for (size_t b = 0; b < infos.size(); ++b) {
				const STokenInfo& stage = infos[b];
				if (stage.kind != eTokWait || stage.opcode != opWaitLiftAccel || !stage.lift.has_cap || !(stage.lift.cap > 0.f))
					continue;
				size_t a = b;
				while (a > 0 && !is_lift_token(infos[a - 1]))
					--a;
				if (a == 0)
					continue;
				const STokenInfo& before = infos[--a];
				if (before.opcode != opWaitLiftAccel || before.lift.key != stage.lift.key || a + 1 == b
					|| (before.lift.has_cap && !(before.lift.cap > stage.lift.cap)))
					continue;
				SDiagnostic diagnostic;
				diagnostic.token = (int)b;
				diagnostic.text = "warning: '" + stage.text + "' is not chained to '" + before.text + "': a token stands between them, so '"
					+ before.text + "' does not keep below cap=" + FormatFloatShortest(stage.lift.cap) + " in '" + owner_name + "'";
				out.push_back(diagnostic);
			}
		}
	}

	// -----------------------------------------------------------------------------------------
	// Zone text helpers that the engine's marker code uses as well.

	// "x, y, z": three numbers with strtod, then the cast to float.
	inline bool ParseVector3(const std::string& text, SVec3& out_value)
	{
		const std::string value = detail::trim_copy(text);
		const std::string::size_type c1 = value.find(',');
		if (c1 == std::string::npos)
			return false;
		const std::string::size_type c2 = value.find(',', c1 + 1);
		if (c2 == std::string::npos)
			return false;

		float x = 0.f;
		float y = 0.f;
		float z = 0.f;
		if (!detail::parse_float_token(value.substr(0, c1), x))
			return false;
		if (!detail::parse_float_token(value.substr(c1 + 1, c2 - c1 - 1), y))
			return false;
		if (!detail::parse_float_token(value.substr(c2 + 1), z))
			return false;
		out_value = detail::vec(x, y, z);
		return true;
	}

	// "l, h, w, yaw, pitch": exactly five numbers.
	inline bool ParseZoneShape(const std::string& text, SVec3& out_extents, float& out_yaw_deg, float& out_pitch_deg)
	{
		std::vector<float> values;
		if (!detail::parse_float_list(text, values) || values.size() != 5)
			return false;
		out_extents = detail::vec(values[0], values[1], values[2]);
		out_yaw_deg = values[3];
		out_pitch_deg = values[4];
		return true;
	}

	// Splits at every '|' and trims every part; always at least one part.
	inline void SplitPipeTokens(const std::string& text, std::vector<std::string>& out_parts)
	{
		out_parts.clear();
		std::string current;
		for (std::string::size_type i = 0; i < text.size(); ++i) {
			if (text[i] == '|') {
				out_parts.push_back(detail::trim_copy(current));
				current.clear();
			}
			else {
				current.push_back(text[i]);
			}
		}
		out_parts.push_back(detail::trim_copy(current));
	}

	// Takes the absolute values of the extents and computes the axes from yaw and pitch.
	inline void FinalizeZone(SZone& zone)
	{
		zone.extents.x = fabsf(zone.extents.x);
		zone.extents.y = fabsf(zone.extents.y);
		zone.extents.z = fabsf(zone.extents.z);
		detail::compute_zone_basis(zone.yaw_deg, zone.pitch_deg, zone.axis_length, zone.axis_height, zone.axis_width);
	}

	// -----------------------------------------------------------------------------------------

	inline std::string NormalizeLevelKey(const std::string& level_name)
	{
		std::string result;
		for (std::string::size_type i = 0; i < level_name.size(); ++i) {
			const char c = (char)tolower((unsigned char)level_name[i]);
			if (isalnum((unsigned char)c))
				result.push_back(c);
		}
		return result;
	}

	// With or without the zone( ) wrapper; centre and shape "x, y, z | l, h, w, yaw, pitch" or
	// two corners "x, y, z | x, y, z".
	inline bool ParseZoneText(const std::string& text, SZone& out)
	{
		std::string source = detail::trim_copy(text);
		std::string inner;
		if (detail::unwrap_zone_call(source, inner))
			source = detail::trim_copy(inner);

		std::vector<std::string> parts;
		SplitPipeTokens(source, parts);
		if (parts.size() != 2)
			return false;

		SVec3 center;
		SVec3 extents;
		float yaw_deg = 0.f;
		float pitch_deg = 0.f;
		if (ParseVector3(parts[0], center) && ParseZoneShape(parts[1], extents, yaw_deg, pitch_deg)) {
			out.center = center;
			out.extents = extents;
			out.yaw_deg = yaw_deg;
			out.pitch_deg = pitch_deg;
			FinalizeZone(out);
			return true;
		}

		SVec3 a;
		SVec3 b;
		if (ParseVector3(parts[0], a) && ParseVector3(parts[1], b)) {
			detail::build_zone_from_aabb(a, b, out);
			return true;
		}

		return false;
	}

	// The line stage of the replayer's ParseScriptFile on the bytes of a file. Reading stops at
	// the first 0x1A and CR LF becomes LF, as reading a file in text mode does; a line ends at
	// its first 0x00 byte, as the replayer's c_str() copy of it did.
	inline void ParseScriptText(const std::string& file_bytes, const std::string& file_base_name, SParsedFile& out)
	{
		out.accepted = false;
		out.reject_reason.clear();
		out.has_stats_section = false;
		out.has_script_type = false;
		out.script_type_text.clear();
		out.level_name_text.clear();
		out.header.type = eScriptInvalid;
		out.header.level_name.clear();
		out.header.level_key.clear();
		out.header.has_start_zone = false;
		out.header.start_zone = detail::empty_zone();
		out.header.autostart = true;
		out.header.reload = eReloadNone;
		out.event_source.clear();
		out.editor_values.clear();

		std::string text;
		text.reserve(file_bytes.size());
		for (std::string::size_type i = 0; i < file_bytes.size(); ++i) {
			const char c = file_bytes[i];
			if (c == 0x1A)
				break;
			if (c == '\r' && i + 1 < file_bytes.size() && file_bytes[i + 1] == '\n')
				continue;
			text.push_back(c);
		}

		std::string current_section;
		std::string event_source;
		std::string script_type;
		std::string configured_level_name;
		std::string level_name_text;
		bool has_start_zone = false;
		SZone start_zone = detail::empty_zone();
		bool has_script_type = false;
		bool autostart = true;

		std::string::size_type begin = 0;
		while (begin < text.size()) {
			std::string::size_type end = text.find('\n', begin);
			if (end == std::string::npos)
				end = text.size();
			std::string raw_line = text.substr(begin, end - begin);
			begin = end + 1;
			const std::string::size_type nul = raw_line.find('\0');
			if (nul != std::string::npos)
				raw_line.erase(nul);

			std::string line = detail::trim_copy(raw_line);
			if (line.empty())
				continue;
			if (line[0] == '[' && line[line.size() - 1] == ']') {
				current_section = detail::lower_copy(detail::trim_copy(line.substr(1, line.size() - 2)));
				if (current_section == "script_stats")
					out.has_stats_section = true;
				continue;
			}

			if (current_section == "script_event") {
				if (line[0] == ';')
					continue;
				if (line.size() >= 2 && line[0] == '/' && line[1] == '/')
					continue;
				if (!event_source.empty())
					event_source += ";";
				event_source += line;
				continue;
			}

			if (current_section == "editor") {
				// As the editor's document reads [editor]: a line without '=' is skipped, key and value are trimmed.
				const std::string::size_type eq = line.find('=');
				if (eq != std::string::npos)
					out.editor_values.push_back(std::make_pair(detail::lower_copy(detail::trim_copy(line.substr(0, eq))), detail::trim_copy(line.substr(eq + 1))));
				continue;
			}

			if (current_section != "script_stats")
				continue;

			const std::string::size_type eq = line.find('=');
			if (eq == std::string::npos)
				continue;
			const std::string key = detail::lower_copy(detail::trim_copy(line.substr(0, eq)));
			std::string value = detail::trim_copy(line.substr(eq + 1));
			const std::string::size_type comment_pos = value.find("//");
			if (comment_pos != std::string::npos)
				value.erase(comment_pos);
			value = detail::trim_copy(value);

			if (key == "script_type") {
				script_type = detail::lower_copy(detail::strip_quotes(value));
				has_script_type = true;
			}
			else if (key == "level_name") {
				level_name_text = detail::strip_quotes(value);
				configured_level_name = NormalizeLevelKey(level_name_text);
			}
			else if (key == "start_zone") {
				has_start_zone = ParseZoneText(value, start_zone);
			}
			else if (key == "autostart") {
				// The last key wins, as for the other keys; a value that is not one of the six gives the default.
				const std::string flag = detail::lower_copy(detail::strip_quotes(value));
				autostart = !(flag == "off" || flag == "0" || flag == "false");
			}
		}

		EScriptType type = eScriptInvalid;
		EScriptReload reload = eReloadNone;
		if (script_type == "level")
			type = eScriptLevel;
		else if (script_type == "level_hardreload") {
			type = eScriptLevel;
			reload = eReloadHard;
		}
		else if (script_type == "level_reload") {
			type = eScriptLevel;
			reload = eReloadSoft;
		}
		else if (script_type == "default")
			type = eScriptDefault;
		else if (script_type == "extended")
			type = eScriptExtended;

		out.header.type = type;
		out.header.reload = reload;
		out.header.level_name = configured_level_name;
		out.header.has_start_zone = has_start_zone;
		out.header.start_zone = start_zone;
		out.header.autostart = autostart;
		out.has_script_type = has_script_type;
		out.script_type_text = script_type;
		out.level_name_text = level_name_text;
		out.event_source = event_source;

		if (type == eScriptInvalid) {
			out.reject_reason = "no valid script_type";
			return;
		}
		if (type == eScriptLevel) {
			if (configured_level_name.empty()) {
				out.reject_reason = "is missing level_name=";
				return;
			}
			if (!has_start_zone) {
				out.reject_reason = "is missing a valid start_zone=zone(...) definition";
				return;
			}
		}

		out.header.level_key = (type == eScriptLevel)
			? configured_level_name
			: (!configured_level_name.empty()
				? configured_level_name
				: NormalizeLevelKey(detail::strip_numeric_variant_suffix(file_base_name)));
		out.accepted = true;
	}

	// Splits at every ';' (no quoting), trims every piece and drops the empty ones. The text
	// ends at its first 0x00 byte, as the replayer's C string did.
	inline void SplitTokens(const std::string& event_source, std::vector<std::string>& out_tokens)
	{
		out_tokens.clear();
		std::string current;
		for (std::string::size_type i = 0; i < event_source.size() && event_source[i]; ++i) {
			if (event_source[i] == ';') {
				const std::string token = detail::trim_copy(current);
				if (!token.empty())
					out_tokens.push_back(token);
				current.clear();
			}
			else {
				current.push_back(event_source[i]);
			}
		}
		const std::string token = detail::trim_copy(current);
		if (!token.empty())
			out_tokens.push_back(token);
	}

	// What one token compiles to, in the replayer's order: a toggle (+/-), then a function,
	// then a trigger word, else a console command. An include is not resolved here.
	inline STokenInfo Classify(const std::string& token_text)
	{
		const std::string token = detail::trim_copy(token_text);
		STokenInfo info = detail::make_info(token);
		if (token.empty()) {
			info.kind = eTokDropped;
			return info;
		}

		if (token[0] == '+' || token[0] == '-') {
			const std::string name = detail::lower_copy(detail::trim_copy(token.substr(1)));
			info.hold_on = token[0] == '+';
			info.name = name;
			if (name == "trail") {
				info.kind = eTokConsole;
				info.opcode = opConsoleCommand;
				return info;
			}
			info.opcode = detail::hold_opcode(name);
			if (!info.opcode) {
				info.kind = eTokDropped;
				info.diagnostic = "unknown toggle token '" + token + "'";
				return info;
			}
			info.kind = eTokHold;
			info.value = info.hold_on ? 1.f : 0.f;
			return info;
		}

		std::string function_name;
		std::string function_args;
		if (detail::parse_function_call(token, function_name, function_args)) {
			if (detail::classify_function(function_name, function_args, info))
				return info;
		}

		const std::string lower = detail::lower_copy(token);
		const int trigger = detail::trigger_opcode(lower);
		if (trigger) {
			info.kind = eTokPulse;
			info.opcode = trigger;
			info.name = lower;
			return info;
		}

		info.kind = eTokConsole;
		info.opcode = opConsoleCommand;
		return info;
	}

	// The first word of a console cell: the name of the command the game runs for it. A space, a
	// tab and a line end separate words, and separators before the name are skipped, as
	// CConsole::ExecuteCommand cuts its line (it turns every tab and line end into a space before
	// it splits). The case is kept: the console's command table compares names as written. The
	// replayer's session filter and the editor's horizon both read the name through this rule.
	inline bool IsConsoleWordSeparator(char c)
	{
		return c == ' ' || c == '\t' || c == '\n';
	}

	inline std::string ConsoleCommandName(const std::string& cell_text)
	{
		std::string::size_type begin = 0;
		while (begin < cell_text.size() && IsConsoleWordSeparator(cell_text[begin]))
			++begin;
		std::string::size_type end = begin;
		while (end < cell_text.size() && cell_text[end] && !IsConsoleWordSeparator(cell_text[end]))
			++end;
		return cell_text.substr(begin, end - begin);
	}

	// Appends the cells and tables of src to dst; zone and console indices are rebased.
	inline void AppendProgram(SProgram& dst, const SProgram& src)
	{
		const int zone_base = (int)dst.zones.size();
		const int command_base = (int)dst.console_commands.size();
		dst.zones.insert(dst.zones.end(), src.zones.begin(), src.zones.end());
		dst.console_commands.insert(dst.console_commands.end(), src.console_commands.begin(), src.console_commands.end());
		for (size_t i = 0; i < src.cells.size(); ++i) {
			SCell cell = src.cells[i];
			if (cell.opcode == opWaitZone)
				cell.value += (float)zone_base;
			else if (cell.opcode == opConsoleCommand)
				cell.value += (float)command_base;
			dst.cells.push_back(cell);
		}
	}

	// The replayer's CompileTokens. Every token that compiles to nothing adds a diagnostic with
	// the text the replayer logs. run() targets come from resolver; without one a run() token
	// compiles to nothing. out_cell_token: for every cell the ordinal of the top-level token it
	// came from. out_tokens: one entry per top-level token; a run() whose target cannot be
	// included is a dropped token there.
	inline void CompileTokens(const std::string& event_source, const std::string& owner_name, IRunResolver* resolver,
		SProgram& out, std::vector<int>* out_cell_token, std::vector<STokenInfo>* out_tokens, std::vector<SDiagnostic>* out_diagnostics)
	{
		std::vector<std::string> tokens;
		SplitTokens(event_source, tokens);
		// All tokens are classified first: the chain rule of liftaccel looks at the next token (design 7.3).
		std::vector<STokenInfo> infos(tokens.size());
		for (size_t i = 0; i < tokens.size(); ++i)
			infos[i] = Classify(tokens[i]);
		std::vector<detail::SLiftChain> chains;
		detail::lift_chain_values(infos, chains);
		// The chain warnings go in before every per-token diagnostic, not in token order (review R4-M4).
		if (out_diagnostics)
			detail::lift_chain_warnings(infos, owner_name, *out_diagnostics);
		for (size_t i = 0; i < tokens.size(); ++i) {
			STokenInfo& info = infos[i];
			const int ordinal = (int)i;
			std::string message;
			switch (info.kind)
			{
			case eTokHold:
			case eTokPulse:
			case eTokFunction:
				detail::push_cell(out, info.opcode, info.value, out_cell_token, ordinal);
				break;
			case eTokWait:
				if (info.opcode == opWaitZone) {
					const int index = (int)out.zones.size();
					out.zones.push_back(info.zone);
					detail::push_cell(out, opWaitZone, (float)index, out_cell_token, ordinal);
				}
				else if (info.opcode == opLiftPrimer || info.opcode == opLiftPrimerFast || info.opcode == opLiftBounce || info.opcode == opWaitLiftTurn)
					detail::push_lift_cells(out, info, out_cell_token, ordinal);
				else if (info.opcode == opWaitLiftAccel)
					detail::push_lift_accel_cells(out, info, chains[i], out_cell_token, ordinal);
				else
					detail::push_cell(out, info.opcode, info.value, out_cell_token, ordinal);
				break;
			case eTokConsole:
			{
				const int index = (int)out.console_commands.size();
				out.console_commands.push_back(info.text);
				detail::push_cell(out, opConsoleCommand, (float)index, out_cell_token, ordinal);
				break;
			}
			case eTokDropped:
				message = info.diagnostic + " in '" + owner_name + "'";
				break;
			case eTokInclude:
				if (resolver) {
					SProgram nested;
					const EResolveResult result = resolver->Resolve(info.name, owner_name, nested);
					if (result == eResolved) {
						AppendProgram(out, nested);
						if (out_cell_token)
							out_cell_token->insert(out_cell_token->end(), nested.cells.size(), ordinal);
					}
					else if (result == eNotExtended) {
						info.kind = eTokDropped;
						info.diagnostic = "run() target '" + info.name + "' is not script_type=extended";
						message = info.diagnostic;
					}
					else {
						info.kind = eTokDropped;
						info.diagnostic = "run() target '" + info.name + "' not found";
						message = info.diagnostic + " in '" + owner_name + "'";
					}
				}
				break;
			}
			if (!message.empty() && out_diagnostics) {
				SDiagnostic diagnostic;
				diagnostic.token = ordinal;
				diagnostic.text = message;
				out_diagnostics->push_back(diagnostic);
			}
			if (out_tokens)
				out_tokens->push_back(info);
		}
	}

	// The shortest decimal text that strtod and the cast to float read back to the same bits:
	// plain fixed notation without trailing zeros or point when the magnitude is 0 or in
	// [1e-5, 1e9), else exponent notation ("%g" form, for example 1e-07).
	inline std::string FormatFloatShortest(float v)
	{
		char buffer[64];
		const float magnitude = fabsf(v);
		if (magnitude == 0.f || (magnitude >= 1e-5f && magnitude < 1e9f)) {
			for (int decimals = 0; decimals <= 16; ++decimals) {
				std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, (double)v);
				const float back = (float)strtod(buffer, 0);
				if (detail::float_bits(back) != detail::float_bits(v))
					continue;
				std::string text = buffer;
				if (text.find('.') != std::string::npos) {
					while (!text.empty() && text[text.size() - 1] == '0')
						text.erase(text.size() - 1);
					if (!text.empty() && text[text.size() - 1] == '.')
						text.erase(text.size() - 1);
				}
				return text;
			}
		}
		for (int precision = 1; precision <= 9; ++precision) {
			std::snprintf(buffer, sizeof(buffer), "%.*g", precision, (double)v);
			const float back = (float)strtod(buffer, 0);
			if (detail::float_bits(back) == detail::float_bits(v))
				return buffer;
		}
		std::snprintf(buffer, sizeof(buffer), "%.9g", (double)v);
		return buffer;
	}

	// "zone(x, y, z | l, h, w, yaw, pitch)", every number with FormatFloatShortest.
	inline std::string FormatZoneText(const SZone& z)
	{
		return "zone(" + FormatFloatShortest(z.center.x) + ", " + FormatFloatShortest(z.center.y) + ", " + FormatFloatShortest(z.center.z)
			+ " | " + FormatFloatShortest(z.extents.x) + ", " + FormatFloatShortest(z.extents.y) + ", " + FormatFloatShortest(z.extents.z)
			+ ", " + FormatFloatShortest(z.yaw_deg) + ", " + FormatFloatShortest(z.pitch_deg) + ")";
	}

	// The canonical text of a lift token (design 2026-11-21-tas-elevator, 9): the function name in the
	// manual's spelling, numbers through FormatFloatShortest, the comparison as written.
	inline std::string FormatLiftText(const STokenInfo& info)
	{
		switch (info.opcode)
		{
		case opWaitLiftExit:
			return "liftexit()";
		case opWaitVelHAbove:
		case opWaitVelHBelow:
		case opWaitVelVAbove:
		case opWaitVelVBelow:
			return std::string(info.opcode <= opWaitVelHBelow ? "velH" : "velV") + "(" + info.lift.cmp + FormatFloatShortest(info.lift.value) + ")";
		case opLiftPrimer:
		case opLiftPrimerFast:
			{
				const bool fast = info.opcode == opLiftPrimerFast;
				std::string text = std::string(fast ? "liftprimerfast(" : "liftprimer(") + detail::key_set_text(info.lift.key) + ", "
					+ detail::key_set_text(info.lift.opposite);
				if (fast ? info.lift.has_lead : info.lift.lead != 0)
					text += ", lead=" + FormatFloatShortest((float)info.lift.lead);
				if (info.lift.extra != 0)
					text += ", extra=" + FormatFloatShortest((float)info.lift.extra);
				if (info.lift.has_start)
					text += ", start=" + FormatFloatShortest(info.lift.start_y);
				return text + ")";
			}
		case opLiftBounce:
			return "liftbounce(" + detail::key_set_text(info.lift.key) + ", " + FormatFloatShortest((float)info.lift.count) + ", "
				+ FormatFloatShortest(info.lift.up) + ", " + FormatFloatShortest(info.lift.down)
				+ (info.lift.has_ceiling ? ", ceiling=" + FormatFloatShortest(info.lift.ceiling) : std::string()) + ")";
		case opWaitLiftTurn:
			return "liftturn(" + FormatFloatShortest(info.lift.target)
				+ (info.lift.turn_key ? ", key=" + detail::key_set_text(info.lift.turn_key) : std::string()) + ")";
		case opWaitLiftAccel:
			{
				std::string text = "liftaccel(" + detail::key_set_text(info.lift.key) + ", "
					+ (info.lift.has_lazy ? "lazyheight=" : "") + FormatFloatShortest(info.lift.target);
				if (info.lift.has_floor)
					text += ", floor=" + FormatFloatShortest(info.lift.floor);
				if (info.lift.has_cap)
					text += ", cap=" + FormatFloatShortest(info.lift.cap);
				if (info.lift.has_final)
					text += ", final=" + FormatFloatShortest(info.lift.final_y);
				if (info.lift.has_ceiling)
					text += ", ceiling=" + FormatFloatShortest(info.lift.ceiling);
				return text + ")";
			}
		default:
			return info.text;
		}
	}

	// The executor's test of a position against a zone.
	inline bool ZoneContainsPoint(const SZone& z, const SVec3& p)
	{
		const SVec3 delta = detail::sub(p, z.center);
		const float local_length = detail::dot(delta, z.axis_length);
		const float local_height = detail::dot(delta, z.axis_height);
		const float local_width = detail::dot(delta, z.axis_width);
		const float epsilon = detail::kZoneContainsEpsilon;
		return
			fabsf(local_length) <= z.extents.x + epsilon &&
			fabsf(local_height) <= z.extents.y + epsilon &&
			fabsf(local_width) <= z.extents.z + epsilon;
	}

	// The executor's test of a movement segment against a zone.
	inline bool ZoneSegmentIntersects(const SZone& z, const SVec3& a, const SVec3& b)
	{
		const SVec3 start_delta = detail::sub(a, z.center);
		const SVec3 end_delta = detail::sub(b, z.center);

		const SVec3 local_start = detail::vec(detail::dot(start_delta, z.axis_length), detail::dot(start_delta, z.axis_height), detail::dot(start_delta, z.axis_width));
		const SVec3 local_end = detail::vec(detail::dot(end_delta, z.axis_length), detail::dot(end_delta, z.axis_height), detail::dot(end_delta, z.axis_width));

		const SVec3 segment = detail::sub(local_end, local_start);
		float t_min = 0.f;
		float t_max = 1.f;
		const float epsilon = detail::kZoneContainsEpsilon;

		for (int axis = 0; axis < 3; ++axis) {
			const float start_component = detail::axis_component(local_start, axis);
			const float direction_component = detail::axis_component(segment, axis);
			const float half_extent = detail::axis_component(z.extents, axis) + epsilon;
			if (fabsf(direction_component) <= detail::kEpsS) {
				if (fabsf(start_component) > half_extent)
					return false;
				continue;
			}

			float t1 = (-half_extent - start_component) / direction_component;
			float t2 = (half_extent - start_component) / direction_component;
			if (t1 > t2) {
				const float temp = t1;
				t1 = t2;
				t2 = temp;
			}

			t_min = detail::max_of(t_min, t1);
			t_max = detail::min_of(t_max, t2);
			if (t_min > t_max)
				return false;
		}

		return true;
	}

	// The first cell index at which two programs differ: opcode, value bits and, for zone and
	// console cells, the bits of the referenced zone and the referenced text. -1 when equal;
	// the size of the shorter program when it is a prefix of the other.
	inline int FirstDifferentCell(const SProgram& a, const SProgram& b)
	{
		const size_t count = a.cells.size() < b.cells.size() ? a.cells.size() : b.cells.size();
		for (size_t i = 0; i < count; ++i) {
			const SCell& ca = a.cells[i];
			const SCell& cb = b.cells[i];
			if (ca.opcode != cb.opcode || detail::float_bits(ca.value) != detail::float_bits(cb.value))
				return (int)i;
			const int index = IFloor(ca.value + 0.5f);
			if (ca.opcode == opWaitZone) {
				const bool in_a = index >= 0 && index < (int)a.zones.size();
				const bool in_b = index >= 0 && index < (int)b.zones.size();
				if (in_a != in_b || (in_a && !detail::same_zone_bits(a.zones[index], b.zones[index])))
					return (int)i;
			}
			else if (ca.opcode == opConsoleCommand) {
				const bool in_a = index >= 0 && index < (int)a.console_commands.size();
				const bool in_b = index >= 0 && index < (int)b.console_commands.size();
				if (in_a != in_b || (in_a && a.console_commands[index] != b.console_commands[index]))
					return (int)i;
			}
		}
		if (a.cells.size() != b.cells.size())
			return (int)count;
		return -1;
	}

	// Dump v1 of a script file, the format of tas_replayer_dump: one item per line, CR LF,
	// floats as %08X bit patterns. For a rejected file (or without a program) only the file,
	// accepted and end lines.
	inline std::string FormatDump(const std::string& file_name, const SParsedFile& file, const SProgram* program)
	{
		std::string text = "# tas_dump v1\r\n";
		text += "file " + detail::lower_copy(file_name) + "\r\n";
		text += file.accepted ? "accepted 1\r\n" : "accepted 0\r\n";
		size_t cells = 0;
		size_t zones = 0;
		size_t console = 0;
		if (file.accepted) {
			const EScriptType type = file.header.type;
			text += std::string("type ") + (type == eScriptLevel ? "level" : (type == eScriptDefault ? "default" : (type == eScriptExtended ? "extended" : "-"))) + "\r\n";
			if (file.header.reload != eReloadNone)
				text += std::string("reload ") + (file.header.reload == eReloadHard ? "hard" : "soft") + "\r\n";
			text += "level_key " + (file.header.level_key.empty() ? std::string("-") : file.header.level_key) + "\r\n";
			text += file.header.has_start_zone ? "start_zone 1" + detail::zone_words(file.header.start_zone) + "\r\n" : std::string("start_zone 0\r\n");
			text += "event " + file.event_source + "\r\n";
			if (program) {
				for (size_t i = 0; i < program->cells.size(); ++i)
					text += "cell " + detail::number((int)i) + " " + detail::number(program->cells[i].opcode) + " " + detail::hex_word(program->cells[i].value) + "\r\n";
				for (size_t i = 0; i < program->zones.size(); ++i)
					text += "zone " + detail::number((int)i) + detail::zone_words(program->zones[i]) + "\r\n";
				for (size_t i = 0; i < program->console_commands.size(); ++i)
					text += "console " + detail::number((int)i) + " " + program->console_commands[i] + "\r\n";
				cells = program->cells.size();
				zones = program->zones.size();
				console = program->console_commands.size();
			}
		}
		text += "# end cells=" + detail::number((int)cells) + " zones=" + detail::number((int)zones) + " console=" + detail::number((int)console) + "\r\n";
		return text;
	}

	// The token dump of tas_replayer_dump (tas_dump_<name>.tokens.txt): one line per top-level
	// token, then for every cell the token it came from. CR LF.
	//   token <ordinal> <kind> opcode=<n> hold=<0|1> value=<bits> zone=<0|1 17 words> name=<name> text=<text>
	//   diagnostic <ordinal> <text>          (dropped tokens)
	//   cell <index> token=<ordinal>
	inline std::string FormatTokenDump(const std::vector<STokenInfo>& tokens, const std::vector<int>& cell_token)
	{
		static const char* kinds[] = { "hold", "pulse", "function", "wait", "include", "console", "dropped" };
		std::string text = "# tas_tokens v1\r\n";
		for (size_t i = 0; i < tokens.size(); ++i) {
			const STokenInfo& token = tokens[i];
			const int kind = (int)token.kind;
			text += "token " + detail::number((int)i) + " " + (kind >= 0 && kind <= 6 ? kinds[kind] : "?")
				+ " opcode=" + detail::number(token.opcode) + " hold=" + (token.hold_on ? "1" : "0")
				+ " value=" + detail::hex_word(token.value)
				+ " zone=" + (token.has_zone ? "1" + detail::zone_words(token.zone) : std::string("0"))
				+ " name=" + token.name + " text=" + token.text + "\r\n";
			if (!token.diagnostic.empty())
				text += "diagnostic " + detail::number((int)i) + " " + token.diagnostic + "\r\n";
		}
		for (size_t i = 0; i < cell_token.size(); ++i)
			text += "cell " + detail::number((int)i) + " token=" + detail::number(cell_token[i]) + "\r\n";
		text += "# end tokens=" + detail::number((int)tokens.size()) + " cells=" + detail::number((int)cell_token.size()) + "\r\n";
		return text;
	}
}

#ifdef _MSC_VER
#pragma warning(pop)
#endif

#endif // XR_3DA_TAS_SCRIPT_GRAMMAR_H_INCLUDED
