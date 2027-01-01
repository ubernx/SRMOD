// The HEAD of a take (design E.5): build identity, clocks, challenge,
// start, machine, video, settings, timer and the privacy version. The writer adds tags 3, 5 and, in a release build,
// 4 and 15. Main thread, once per take; nothing here runs in a hook.

#include "stdafx.h"

#include "SrmRecorder.h"
#include "SrmEncEvidence.h"
#include "../SRMDemoGame.h"
#include "../../HW.h"
#include "../../x_ray.h"
#include "../../Render.h"
#include "../../../xrSound/SrmSound.h"

#include <intrin.h>

#ifndef SRM_DEMO_FLAVOUR
#error SRM_DEMO_FLAVOUR is not defined: the project of the exe says whether the build is TAS-capable (D.2)
#endif
#ifndef SRM_DEMO_BRANCH
#define SRM_DEMO_BRANCH "unknown"
#endif
#ifndef SRM_DEMO_COMMIT
#define SRM_DEMO_COMMIT "unknown"
#endif

extern ISrmParamSource* g_srm_param_source;		// SrmHooks.cpp

namespace srmd {

namespace {

// 2: the take has the sealed stream (block type 0x33).
enum { kSchema = 2 };

char s_fsgame_hex[65] = "";
char s_machine[2048] = "";		// tag 10 of the last HEAD: the machine stays the same, and the GPU takes long to ask

void Hex(const uint8_t* p, size_t n, char* out)
{
	static const char digits[] = "0123456789abcdef";
	for (size_t i = 0; i < n; ++i) {
		out[2 * i] = digits[p[i] >> 4];
		out[2 * i + 1] = digits[p[i] & 15];
	}
	out[2 * n] = 0;
}

void FloatHex(float v, char* out, size_t cap)
{
	sprintf_s(out, cap, "%08x", FloatBits(v));
}

// __DATE__ is "Mmm dd yyyy".
void BuiltDate(char* out, size_t cap)
{
	static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	const char* d = __DATE__;
	int month = 1;
	for (int i = 0; i < 12; ++i)
		if (!strncmp(months + 3 * i, d, 3))
			month = i + 1;
	const int day = atoi(d + 4);
	const int year = atoi(d + 7);
	sprintf_s(out, cap, "%04d-%02d-%02d", year, month, day);
}

void Names(SPrivacyNames& names)
{
	memset(&names, 0, sizeof(names));
	_snprintf_s(names.user, _TRUNCATE, "%s", Core.UserName);
	_snprintf_s(names.computer, _TRUNCATE, "%s", Core.CompName);
	if (FS.path_exist("$app_data_root$"))
		_snprintf_s(names.app_data_root, _TRUNCATE, "%s", FS.get_path("$app_data_root$")->m_Path);
	if (FS.path_exist("$fs_root$"))
		_snprintf_s(names.fs_root, _TRUNCATE, "%s", FS.get_path("$fs_root$")->m_Path);
}

// The text of a switch of the command line up to the next switch, without the leading '-': what the engine executes
// for -start and -load before the recorder exists (x_ray.cpp, Startup).
void Switch(LPCSTR params, LPCSTR key, char* out, size_t cap)
{
	out[0] = 0;
	LPCSTR p = strstr(params, key);
	if (!p)
		return;
	++p;
	LPCSTR end = strstr(p, " -");
	const size_t n = end ? (size_t)(end - p) : strlen(p);
	_snprintf_s(out, cap, _TRUNCATE, "%.*s", (int)(n < cap - 1 ? n : cap - 1), p);
}

// For the command line and its parts.
void Treated(const SPrivacyNames& names, LPCSTR s, char* out, size_t cap)
{
	const size_t n = TreatCommandLine(names, s, strlen(s), out, cap - 1);
	out[n] = 0;
}

void OsBuild(char* out, size_t cap)
{
	// GetVersionEx lies to programs without a manifest; RtlGetVersion does not.
	typedef LONG (WINAPI* TRtlGetVersion)(OSVERSIONINFOW*);
	OSVERSIONINFOW v;
	memset(&v, 0, sizeof(v));
	v.dwOSVersionInfoSize = sizeof(v);
	HMODULE ntdll = GetModuleHandleA("ntdll.dll");
	TRtlGetVersion get = ntdll ? (TRtlGetVersion)GetProcAddress(ntdll, "RtlGetVersion") : nullptr;
	if (get && get(&v) == 0)
		sprintf_s(out, cap, "%u.%u.%u", (u32)v.dwMajorVersion, (u32)v.dwMinorVersion, (u32)v.dwBuildNumber);
	else
		sprintf_s(out, cap, "unknown");
}

void Wine(char* out, size_t cap)
{
	typedef const char* (__cdecl* TWineVersion)();
	HMODULE ntdll = GetModuleHandleA("ntdll.dll");
	TWineVersion get = ntdll ? (TWineVersion)GetProcAddress(ntdll, "wine_get_version") : nullptr;
	const char* v = get ? get() : nullptr;
	_snprintf_s(out, cap, _TRUNCATE, "%s", v ? v : "0");
}

void Gpu(char* out, size_t cap)
{
	D3DADAPTER_IDENTIFIER9 id;
	if (HW.pD3D && SUCCEEDED(HW.pD3D->GetAdapterIdentifier(HW.DevAdapter, 0, &id)))
		_snprintf_s(out, cap, _TRUNCATE, "%s", id.Description);
	else
		_snprintf_s(out, cap, _TRUNCATE, "unknown");
}

// The engine's table of names ends with the Pentium 4 and leaves newer processors empty: then the brand string of the
// processor itself.
void Cpu(char* out, size_t cap)
{
	_snprintf_s(out, cap, _TRUNCATE, "%s", CPU::ID.model_name);
	if (out[0])
		return;
	int r[4];
	__cpuid(r, (int)0x80000000);
	if ((u32)r[0] < 0x80000004u)
		return;
	char brand[49];
	for (int i = 0; i < 3; ++i) {
		__cpuid(r, (int)0x80000002 + i);
		memcpy(brand + 16 * i, r, 16);
	}
	brand[48] = 0;
	LPCSTR from = brand;			// padded with blanks on either side
	while (*from == ' ')
		++from;
	size_t n = strlen(from);
	while (n && from[n - 1] == ' ')
		--n;
	_snprintf_s(out, cap, _TRUNCATE, "%.*s", (int)n, from);
}

// The texts of the tags 1, 2, 10 and 11: lines "key=value\n"; their length.
size_t SchemaText(char* text, size_t cap)
{
	char value[64];
	size_t used = 0;
	sprintf_s(value, "%d", (int)kSchema);
	HeadLine(text, cap, used, "schema", value);
	BuiltDate(value, sizeof(value));
	HeadLine(text, cap, used, "built", value);
	return used;
}

size_t BuildText(char* text, size_t cap)
{
	char value[64];
	size_t used = 0;
	HeadLine(text, cap, used, "branch", SRM_DEMO_BRANCH);
	HeadLine(text, cap, used, "commit", SRM_DEMO_COMMIT);
#if defined(DEBUG)
	HeadLine(text, cap, used, "config", "Debug");
#elif defined(MIXED)
	HeadLine(text, cap, used, "config", "Mixed");
#else
	HeadLine(text, cap, used, "config", "Release");
#endif
	// Of the game library, which alone is built with it or without. It has registered before the first take can begin.
	HeadLine(text, cap, used, "master_gold", g_srm_param_source && g_srm_param_source->MasterGold() ? "1" : "0");
	sprintf_s(value, "%08x", (u32)(SRM_DEMO_FLAVOUR));
	HeadLine(text, cap, used, "flavour", value);
	return used;
}

size_t MachineText(char* text, size_t cap)
{
	char value[512];
	size_t used = 0;
	OsBuild(value, sizeof(value));
	HeadLine(text, cap, used, "os_build", value);
	Wine(value, sizeof(value));
	HeadLine(text, cap, used, "wine", value);
	Cpu(value, sizeof(value));
	HeadLine(text, cap, used, "cpu", value);
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	sprintf_s(value, "%u", (u32)si.dwNumberOfProcessors);
	HeadLine(text, cap, used, "cores", value);
	MEMORYSTATUSEX ms;
	ms.dwLength = sizeof(ms);
	sprintf_s(value, "%u", GlobalMemoryStatusEx(&ms) ? (u32)((ms.ullTotalPhys + (512ull << 20)) >> 30) : 0u);
	HeadLine(text, cap, used, "ram_gib", value);
	Gpu(value, sizeof(value));
	HeadLine(text, cap, used, "gpu", value);
	HeadLine(text, cap, used, "renderer", ::Render && ::Render->get_generation() == IRender_interface::GENERATION_R2 ? "r2" : "r1");
	const bool nosound = strstr(Core.Params, "-nosound") != nullptr;
	// Without a device the setting would name a sound that nobody heard.
	HeadLine(text, cap, used, "sound", !SRMSoundPresent() ? "none" : psSoundFlags.test(ss_Hardware) ? "hardware" : "software");
	HeadLine(text, cap, used, "nosound", nosound ? "1" : "0");
	HeadLine(text, cap, used, "dsound", strstr(Core.Params, "-dsound") ? "1" : "0");
	// The code page of every 'str' in the take (E.1): the engine holds its texts in the ANSI code page of the process.
	sprintf_s(value, "%u", (u32)GetACP());
	HeadLine(text, cap, used, "acp", value);
	return used;
}

size_t VideoText(char* text, size_t cap)
{
	char value[64];
	size_t used = 0;
	sprintf_s(value, "%u", Device.dwWidth);
	HeadLine(text, cap, used, "width", value);
	sprintf_s(value, "%u", Device.dwHeight);
	HeadLine(text, cap, used, "height", value);
	HeadLine(text, cap, used, "fullscreen", psDeviceFlags.is(rsFullscreen) ? "1" : "0");
	float gamma, brightness, contrast;
	Fcolor balance;
	Device.Gamma.GetIP(gamma, brightness, contrast, balance);
	FloatHex(gamma, value, sizeof(value));
	HeadLine(text, cap, used, "gamma", value);
	FloatHex(brightness, value, sizeof(value));
	HeadLine(text, cap, used, "brightness", value);
	FloatHex(contrast, value, sizeof(value));
	HeadLine(text, cap, used, "contrast", value);
	return used;
}

void Copy(CSealedText& out, const char* text, size_t n)
{
	CSealedLines lines((const uint8_t*)text, n);
	SSealedField line;
	size_t count;
	while (lines.Next(&line, 1, count)) {
		out.Field(line.s, line.n);
		out.EndLine();
	}
}

}	// namespace

void HeadConditions(CSealedText& out)
{
	char text[2048];
	Copy(out, text, SchemaText(text, sizeof(text)));
	Copy(out, text, BuildText(text, sizeof(text)));
	Copy(out, s_machine, strlen(s_machine));
	Copy(out, text, VideoText(text, sizeof(text)));
	out.Pair("window_mode", psDeviceFlags.is(rsFullscreen) ? "fullscreen" : "window");
	const D3DFORMAT format = HW.Caps.fTarget;
	out.Pair("colour_depth", format == D3DFMT_X8R8G8B8 || format == D3DFMT_A8R8G8B8 ? "32" : format == D3DFMT_R5G6B5 || format == D3DFMT_X1R5G5B5 ? "16" : "other");
	SPrivacyNames names;
	Names(names);
	Treated(names, Core.Params, text, sizeof(text));
	out.Pair("params", text);
	char challenge[sizeof(g_srm_rec.challenge) + 1];		// a word that fills the setting has no terminator
	memcpy(challenge, g_srm_rec.challenge, sizeof(g_srm_rec.challenge));
	challenge[sizeof(g_srm_rec.challenge)] = 0;
	out.Pair("challenge", challenge);
}

void HeadPrepare()
{
	// fsgame.ltx decides which folders the game reads; its bytes are hashed once per process, before the first take. The bytes
	// that the engine read, wherever it found the file (CLocatorAPI::_initialize looks into three places).
	u32 size = 0;
	const void* const text = FS.config_text(size);
	if (!text) {
		_snprintf_s(s_fsgame_hex, _TRUNCATE, "unreadable");
		return;
	}
	const SSha256 h = Sha256(text, size);
	Hex(h.b, 32, s_fsgame_hex);
}

size_t BuildHead(uint8_t* out, size_t cap, u64 qpc_start, const SSrmTimerFacts& timer, bool take_has_run)
{
	CHeadWriter w;
	w.Begin(out, cap);
	char text[2048], value[512];
	size_t used;

	// 1 schema
	w.Text(HT_SCHEMA, text, SchemaText(text, sizeof(text)));

	// 2 build
	w.Text(HT_BUILD, text, BuildText(text, sizeof(text)));

	// 5 is written by the writer, which alone knows how the take before ended.
	// 6 clocks
	{
		SHeadClock c;
		memset(&c, 0, sizeof(c));
		c.qpc = qpc_start;
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		c.qpc_frequency = (u64)frequency.QuadPart;
		bool preempted = false;
		SampleClocks(c.clock, preempted);
		FILETIME ft;
		GetSystemTimeAsFileTime(&ft);
		c.utc_filetime = (u64)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
		TIME_ZONE_INFORMATION tz;
		const DWORD mode = GetTimeZoneInformation(&tz);
		c.bias_min = (s32)tz.Bias + (mode == TIME_ZONE_ID_DAYLIGHT ? (s32)tz.DaylightBias : 0);
		uint8_t body[128];
		w.Bin(HT_CLOCK, body, Encode(c, body, sizeof(body)));
	}

	// 7 challenge
	{
		SHeadChallenge ch;
		memset(&ch, 0, sizeof(ch));
		const size_t n = strnlen(g_srm_rec.challenge, sizeof(g_srm_rec.challenge));
		if (n) {
			ch.type = 1;
			ch.text_hash = Sha256(g_srm_rec.challenge, n);
			memcpy(ch.text, g_srm_rec.challenge, n);
		}
		uint8_t body[128];
		w.Bin(HT_CHALLENGE, body, Encode(ch, body, sizeof(body)));
	}

	SPrivacyNames names;
	Names(names);

	// 9 start
	used = 0;
	value[0] = 0;
	if (pSettings && pSettings->line_exist("string_table", "language"))
		_snprintf_s(value, _TRUNCATE, "%s", pSettings->r_string("string_table", "language"));
	HeadLine(text, sizeof(text), used, "language", value);
	// A value of a text tag has at most 255 bytes (E.5). Cut here, it shows that with "..."; CONDITIONS has the whole line.
	const size_t line = 256;
	Treated(names, Core.Params, value, line);
	HeadLine(text, sizeof(text), used, "params", value);
	char raw[512];
	Switch(Core.Params, "-start ", raw, sizeof(raw));
	Treated(names, raw, value, line);
	HeadLine(text, sizeof(text), used, "start_cmd", value);
	Switch(Core.Params, "-load ", raw, sizeof(raw));
	Treated(names, raw, value, line);
	HeadLine(text, sizeof(text), used, "load_cmd", value);
	HeadLine(text, sizeof(text), used, "fsgame_sha256", s_fsgame_hex);
	w.Text(HT_START, text, used);

	// 10 machine. The sound device is named by its class only (F.9).
	w.Text(HT_MACHINE, s_machine, MachineText(s_machine, sizeof(s_machine)));

	// 11 video. hud_fov, fov and ui_aspect live in xrGame and are in the variable snapshot of the first group.
	w.Text(HT_VIDEO, text, VideoText(text, sizeof(text)));

	// 12 settings
	used = 0;
	sprintf_s(value, "%d", g_srm_rec.world_hz);
	HeadLine(text, sizeof(text), used, "world_hz", value);
	sprintf_s(value, "%d", g_srm_rec.ui_hz);
	HeadLine(text, sizeof(text), used, "ui_hz", value);
	value[0] = 0;
	const struct { int on; const char* name; } streams[] = {
		{ g_srm_rec.rec_world, "world" }, { g_srm_rec.rec_ui, "ui" }, { g_srm_rec.rec_sound, "sound" },
		{ g_srm_rec.rec_input, "input" }, { g_srm_rec.rec_console, "console" } };
	for (int i = 0; i < 5; ++i) {
		if (!streams[i].on)
			continue;
		if (value[0])
			strcat_s(value, ",");
		strcat_s(value, streams[i].name);
	}
	HeadLine(text, sizeof(text), used, "streams", value);
	sprintf_s(value, "%d", g_srm_rec.termination);
	HeadLine(text, sizeof(text), used, "termination", value);
	sprintf_s(value, "%d", g_srm_rec.autorecord);
	HeadLine(text, sizeof(text), used, "autorecord", value);
	w.Text(HT_SETTINGS, text, used);

	// 13 timer
	{
		SHeadTimer t;
		memset(&t, 0, sizeof(t));
		t.tf.state = (uint8_t)(timer.state & 0x0F);
		t.tf.start_reason = (uint8_t)(timer.start_reason > 255 ? 255 : timer.start_reason);
		t.tf.rta_ticks = timer.rta_ticks;
		t.tf.igt_ticks = timer.igt_ticks;
		t.tf.map_ticks = timer.map_ticks;
		t.tf.zero_qpc = timer.zero_qpc;
		t.tf.split_index = timer.split_index < -1 ? -1 : timer.split_index;
		t.tf.split_count = timer.split_count;
		t.tf.stutter_ms = timer.stutter_threshold_ms;
		t.tf.split_name = 0;
		t.take_has_run = take_has_run;
		uint8_t body[128];
		w.Bin(HT_TIMER, body, Encode(t, body, sizeof(body)));
	}

	// 14 privacy
	{
		const u32 v = g_srm_privacy_shown;
		w.Bin(HT_PRIVACY, &v, sizeof(v));
	}
	return w.Ok() ? w.Size() : 0;
}

}	// namespace srmd
