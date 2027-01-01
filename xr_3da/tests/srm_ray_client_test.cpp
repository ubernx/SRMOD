// xr_3da\tests\build_srm_test.bat srm_ray_client_test
// The Win32 side of the optional x64 helper, without a GPU. The test copies
// itself to srm_rays.exe beside it and plays every way the helper can fail.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include "../xrGame/srm_demo/play/SrmRayClient.h"
using namespace srmd;

static int child(wchar_t** argv)
{
	HANDLE h[4];
	for (int i=0;i<4;++i) h[i]=ULongToHandle(wcstoul(argv[i+1],nullptr,16));
	char mode[16]={};
	GetEnvironmentVariableA("SRM_FAKE_HELPER",mode,sizeof(mode));
	if (WaitForSingleObject(h[1],5000)!=WAIT_OBJECT_0) return 9;
	if (!strcmp(mode,"old")) return 1;
	if (!strcmp(mode,"version")) return RayExchange::OtherVersion;
	if (!strcmp(mode,"failed")) return RayExchange::Failed;
	if (!strcmp(mode,"crash")) return 0xC0000005;
	auto block=static_cast<RayExchange*>(MapViewOfFile(h[0],FILE_MAP_WRITE,0,0,sizeof(RayExchange)));
	assert(block && block->version==RayExchange::Version && block->triangles==1);
	strcpy_s(block->message,!strcmp(mode,"refuse") ? "DXR device (0x887A0004)" : "DXR 1.1 / fake");
	block->ok=strcmp(mode,"refuse")!=0;
	SetEvent(h[2]);
	WaitForSingleObject(h[1],5000);
	return 0;
}

int wmain(int argc,wchar_t** argv)
{
	if (argc==5) return child(argv);
	setvbuf(stdout,NULL,_IONBF,0);
	_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
	wchar_t self[MAX_PATH],helper[MAX_PATH];
	GetModuleFileNameW(nullptr,self,MAX_PATH);
	wcscpy_s(helper,self);
	wcscpy_s(wcsrchr(helper,L'\\'),32,L"\\srm_rays.exe");
	const std::vector<FxTri> tris(1);
	const std::vector<unsigned> atlas;
	const struct { const char *mode,*reason; } cases[]={
		{"missing","srm_rays.exe is missing"},{"old","srm_rays.exe is from another build"},
		{"version","srm_rays.exe is from another build"},{"failed","srm_rays.exe stopped"},{"crash","srm_rays.exe stopped"},
		{"refuse","DXR device (0x887A0004)"},{"good",""}};
	DeleteFileW(helper);
	for (const auto& test:cases) {
		if (strcmp(test.mode,"missing")) assert(CopyFileW(self,helper,FALSE));
		SetEnvironmentVariableA("SRM_FAKE_HELPER",test.mode);
		RayClient client;
		char message[256]={};
		const bool ok=client.build(tris,atlas,message);
		printf("%-8s %d %s\n",test.mode,ok,ok ? message : client.reason);
		assert(ok==!*test.reason && (ok || !strcmp(client.reason,test.reason)));
	}
	DeleteFileW(helper);
	puts("srm_ray_client_test PASS");
}
