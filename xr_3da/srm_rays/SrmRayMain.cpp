// Optional x64 DXR host for drivers that expose ray queries only to Win64.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdlib>
#include "../xrGame/srm_demo/play/SrmRayShared.h"

using namespace srmd;

static bool build(RayExchange& block)
{
	const auto data = reinterpret_cast<const FxTri*>(&block + 1);
	const auto texels = reinterpret_cast<const unsigned*>(data + block.triangles);
	std::vector<FxTri> tris(data, data + block.triangles);
	std::vector<unsigned> atlas(texels, texels + block.texels);
	return EffectorBuild(tris, false, block.message, atlas);
}

static bool trace(RayExchange& block)
{
	if (!RayExchange::validDimensions(block.width, block.height, block.mapWidth, block.mapHeight)) {
		strcpy_s(block.message, "Invalid DXR helper ray dimensions");
		return false;
	}
	FxRayMap map = {};
	const FxSceneInput source = {block.sourceWidth ? block.source : nullptr, block.sourceWidth, block.sourceHeight};
	if (!EffectorTrace(block.camera, block.world, block.settings, block.width, block.height, map, block.message,
		block.mapWidth, block.mapHeight, source, block.subframe))
		return false;
	if (!map.pixels || map.width != block.mapWidth || map.height != block.mapHeight) {
		strcpy_s(block.message, "Unexpected DXR helper ray output dimensions");
		return false;
	}
	if (map.revision != block.revision) {
		memcpy(&block + 1, map.pixels, FxRayBytes(map.width, map.height, map.projected));
		block.revision = map.revision;
	}
	return true;
}

static int serve(HANDLE mapping, HANDLE request, HANDLE reply, HANDLE parent)
{
	HANDLE wait[] = {parent, request};
	if (WaitForMultipleObjects(2, wait, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) return RayExchange::Failed;
	auto header = static_cast<RayExchange*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(RayExchange)));
	if (!header) return RayExchange::Failed;
	if (header->version != RayExchange::Version || header->headerBytes != sizeof(RayExchange))
		return RayExchange::OtherVersion;
	if (header->command != RayExchange::Build || !header->triangles || header->triangles > kFxTriangleLimit ||
		header->texels > kFxMaxTiles * kFxTilePixels) return RayExchange::Failed;
	const DWORD bytes = RayExchange::bytes(header->triangles, header->texels);
	UnmapViewOfFile(header);
	auto block = static_cast<RayExchange*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, bytes));
	if (!block) return RayExchange::Failed;
	bool ok = build(*block);
	for (;;) {
		block->ok = ok;
		if (!SetEvent(reply) || !ok || WaitForMultipleObjects(2, wait, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) break;
		if (block->command != RayExchange::Trace) break;
		ok = trace(*block);
	}
	UnmapViewOfFile(block);
	return 0;
}

int wmain(int argc, wchar_t** argv)
{
	if (argc != 5) return 2;
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	HANDLE handles[4];
	for (int i = 0; i < 4; ++i) handles[i] = ULongToHandle(wcstoul(argv[i+1], nullptr, 16));
	int result = RayExchange::Failed;
	try {
		result = serve(handles[0], handles[1], handles[2], handles[3]);
	} catch (const std::bad_alloc&) {
		// The client also waits on this process, so it can fall back immediately.
	}
	EffectorRaysRelease();
	return result;
}
