// The count of the memory in use at every load title (xrCore/memory_usage.cpp), while other threads give blocks of the
// same heap back. Build and run (Git Bash, repository root):
//   cmd //c "xr_3da\\tests\\build_srm_test.bat heap_usage_test /O2"
//   intermediate/srm_tests_bin/heap_usage_test/heap_usage_test.exe
#include <windows.h>
#include <malloc.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

// What memory_usage.cpp takes from xrCore. The guard keeps its stdafx.h out.
#define stdafxH
#define XRCORE_API
typedef unsigned int u32;
struct xrMemory { u32 mem_usage(u32* pBlocksUsed = 0, u32* pBlocksFree = 0); };
static unsigned g_lines, g_unknown, g_fatal;
static void Msg(const char* format, ...)
{
	char text[512];
	va_list args;
	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	++g_lines;
	if (strstr(text, "memory usage not known")) ++g_unknown;
}
static void FATAL(const char*) { ++g_fatal; }
#pragma warning(disable : 4456 4996)
#include "../../xrCore/memory_usage.cpp"

static volatile LONG g_stop;

// With rests: 24 blocks at a time. Busy: one small block at a time, which the walk meets half given back far more often.
static DWORD WINAPI Work(void* rest)
{
	unsigned r = GetCurrentThreadId();
	const unsigned n = rest ? 24 : 1;
	while (!g_stop) {
		void* p[24];
		for (unsigned i = 0; i < n; ++i) {
			r = r * 1103515245 + 12345;
			p[i] = HeapAlloc(GetProcessHeap(), 0, rest ? 40 + (r >> 16) % 500 : 24 + (r >> 16) % 200);
		}
		for (unsigned i = 0; i < n; ++i) HeapFree(GetProcessHeap(), 0, p[i]);
		if (rest) Sleep(1);
	}
	return 0;
}

int main()
{
	int failed = 0;
	const auto check = [&](bool ok, const char* what) {
		printf("%s: %s\n", ok ? "ok" : "FAIL", what);
		failed += !ok;
	};
	static void* keep[40000];
	unsigned r = 7;
	size_t kept = 0;
	for (void*& p : keep) {
		r = r * 1103515245 + 12345;
		const size_t n = 8 + (r >> 16) % 900;
		p = HeapAlloc(GetProcessHeap(), 0, n);
		kept += n;
	}
	xrMemory memory;
	u32 used = 0, unused = 0;
	const u32 quiet = memory.mem_usage(&used, &unused);
	printf("  alone: %u bytes in %u blocks\n", quiet, used / 1024);
	check(quiet >= kept && quiet < kept * 2 && used / 1024 >= 40000 && !g_lines && !g_fatal, "alone: every block is counted");
	for (int rest = 1; rest >= 0; --rest) {
		g_stop = 0;
		g_lines = g_unknown = g_fatal = 0;
		HANDLE t[2];
		for (HANDLE& h : t) h = CreateThread(0, 0, Work, reinterpret_cast<void*>(size_t(rest)), 0, 0);
		unsigned walks = 0, right = 0;
		const DWORD start = GetTickCount();
		while (GetTickCount() - start < 6000) {
			const unsigned before = g_unknown;
			const u32 n = memory.mem_usage();
			++walks;
			if (g_unknown == before && n >= kept && n < kept * 2) ++right;
		}
		g_stop = 1;
		WaitForMultipleObjects(2, t, TRUE, INFINITE);
		for (HANDLE h : t) CloseHandle(h);
		printf("  two threads%s: %u counts, %u not known, %u fatal\n", rest ? " with rests" : "", walks, g_unknown, g_fatal);
		check(!g_fatal && walks == right + g_unknown && right, rest ? "beside threads with rests: no fatal error" : "beside busy threads: no fatal error, and no wrong number");
	}
	printf("%s\n", failed ? "FAILED" : "all ok");
	return failed != 0;
}
