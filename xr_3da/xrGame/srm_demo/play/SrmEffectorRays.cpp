// The D3D9 renderer keeps ownership of its device. This optional compute device
// receives world geometry and an optional opaque source for this sub-frame.
// No DXGI/D3D12 imports at process startup and no runtime shader compiler.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <cstdio>
#include "SrmEffectorRays.h"
#ifndef _WIN64
#include "SrmRayClient.h"
#endif
#ifndef SRM_RAYS_WORKER
#include "FxCompute.h"
#endif
#include "FxDxr.h"
#include "FxResolve.h"
#include "FxDenoise.h"
#include "FxBlend.h"

namespace srmd {
namespace {

using Microsoft::WRL::ComPtr;
using Buffer = ComPtr<ID3D12Resource>;
struct Node { float lo[3]; unsigned escape; float hi[3]; unsigned first; };
struct ActorBounds { float lo[4], hi[4]; };
constexpr unsigned actorsPerGroup=6;
struct Frame {
	FxCamera camera;
	FxWorld world;
	unsigned width, height;
	float surfaces[8][4];
	unsigned sourceWidth, sourceHeight, subframe;
	float pad;
	ActorBounds groups[kFxMaxActors/actorsPerGroup];
};
static_assert(sizeof(FxTri)==64 && sizeof(Node)==32 && sizeof(FxTexel)==8, "ray data layout");
static_assert(sizeof(FxActor)==32 && sizeof(FxBulb)==32 && offsetof(FxWorld, bulbs)==6208, "actor constants");
static_assert(sizeof(FxLimb)==32 && offsetof(FxWorld, limbs)==9280, "pose constants");
static_assert(sizeof(Frame)==65312 && offsetof(Frame, surfaces)==64656 && offsetof(Frame, groups)==64800, "shader constants");
static_assert(sizeof(Frame)<=65536, "D3D12 limits a constant buffer to 64 KiB");
static_assert(groundStrength+31 == waterWet, "material settings are four contiguous values each");

// Pack the moving proxies in spatial groups. The shader can skip a whole
// group on a box miss, then test only the remaining shapes.
void groupActors(Frame& frame,unsigned first,unsigned end)
{
	if (first==end) return;
	FxActor* actors=frame.world.actors;
	ActorBounds box={};
	for (int k=0;k<3;++k) {
		box.lo[k]=box.hi[k]=actors[first].center[k];
		for (unsigned i=first;i<end;++i) {
			const float extent=std::max(.025f,actors[i].extent[k])+.001f;
			box.lo[k]=std::min(box.lo[k],actors[i].center[k]-extent);
			box.hi[k]=std::max(box.hi[k],actors[i].center[k]+extent);
		}
	}
	// A thin tube can protrude past its parent's ellipsoid. Include the
	// entire emitting part even if a bone has moved since the last cull.
	for (unsigned i=first;i<end;++i) if (actors[i].bulb) {
		const FxBulb& bulb=frame.world.bulbs[actors[i].bulb-1];
		const float* a=bulb.axis;
		const float stretch=1.f/std::max(.0001f,1.f-(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]));
		const float reach=bulb.radius*stretch+.001f;
		// The shader also tests the footprint of a reflected pixel against
		// these bulbs. Convert that extra radius back into world space.
		box.lo[3]=std::max(box.lo[3],stretch);
		for (int k=0;k<3;++k) {
			box.lo[k]=std::min(box.lo[k],bulb.center[k]-reach);
			box.hi[k]=std::max(box.hi[k],bulb.center[k]+reach);
		}
	}
	if (end-first<=actorsPerGroup) {
		frame.groups[first/actorsPerGroup]=box;
		for (unsigned i=first;i<end;++i)
			for (float& e:actors[i].extent) e=1.f/std::max(.025f,e);
		return;
	}
	int axis=0;
	for (int k=1;k<3;++k)
		if (box.hi[k]-box.lo[k]>box.hi[axis]-box.lo[axis]) axis=k;
	const unsigned groups=(end-first+actorsPerGroup-1)/actorsPerGroup;
	const unsigned mid=first+(groups/2)*actorsPerGroup;
	std::nth_element(actors+first,actors+mid,actors+end,[axis](const FxActor& a,const FxActor& b) {
		return a.center[axis]<b.center[axis];
	});
	groupActors(frame,first,mid);
	groupActors(frame,mid,end);
}

void prepareLights(Frame& frame)
{
	FxWorld& world=frame.world;
	unsigned count=0;
	for (unsigned i=0;i<world.lightCount;++i) {
		const FxLight& l=world.lights[i];
		if (l.indirectOnly || !(l.color[0] || l.color[1] || l.color[2])) continue;
		world.lights[count++]=l;
	}
	world.lightCount=count;
	// Reuse the disabled-light flag in this private GPU copy. Each value
	// bounds the distance from the eye to *all* remaining light volumes,
	// including off-camera lights, even when the input is not sorted.
	float nearest=1e30f;
	while (count) {
		FxLight& l=world.lights[--count];
		float d2=0;
		for (int k=0;k<3;++k) {
			const float delta=l.pos[k]-frame.camera.origin[k];
			d2+=delta*delta;
		}
		const float d=std::max(0.f,std::sqrt(d2)-l.range-.01f);
		nearest=std::min(nearest,d*d);
		l.indirectOnly=nearest;
	}
}

// Split in place, so the leaf stores an interval in the same triangle buffer
// used by the lighting kernel. No other copy of the sorted mesh is retained.
void partition(std::vector<Node>& nodes, FxTri* tris, unsigned first, unsigned end)
{
	const unsigned index = unsigned(nodes.size());
	Node n = {};
	for (int k=0; k<3; ++k) {
		n.lo[k] = n.hi[k] = tris[first].a[k];
		for (unsigned i=first; i<end; ++i) {
			const FxTri& t = tris[i];
			n.lo[k] = std::min(n.lo[k],std::min(t.a[k],std::min(t.b[k],t.c[k])));
			n.hi[k] = std::max(n.hi[k],std::max(t.a[k],std::max(t.b[k],t.c[k])));
		}
	}
	nodes.emplace_back();
	if (end-first<=6) n.first = first | ((end-first)<<28);
	else {
		int axis = 0;
		for (int k=1; k<3; ++k)
			if (n.hi[k]-n.lo[k] > n.hi[axis]-n.lo[axis]) axis = k;
		const unsigned mid = first+(end-first)/2;
		std::nth_element(tris+first,tris+mid,tris+end,[axis](const FxTri& a,const FxTri& b) {
			return a.a[axis]+a.b[axis]+a.c[axis] < b.a[axis]+b.b[axis]+b.c[axis];
		});
		partition(nodes,tris,first,mid);
		partition(nodes,tris,mid,end);
	}
	n.escape = unsigned(nodes.size());
	nodes[index] = n;
}

struct Failure { const char* stage; HRESULT hr; };
void check(HRESULT hr, const char* stage)
{
	if (FAILED(hr)) throw Failure{stage,hr};
}
struct Module {
	HMODULE handle;
	explicit Module(const wchar_t* name) : handle(LoadLibraryExW(name,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)) {}
	~Module() { if (handle) FreeLibrary(handle); }
	template<class F> F get(const char* name) const
	{
		auto f = handle ? GetProcAddress(handle,name) : nullptr;
		if (!f) throw Failure{name,E_NOINTERFACE};
		return reinterpret_cast<F>(f);
	}
};

struct Tracer {
	Module dxgi{L"dxgi.dll"}, api{L"d3d12.dll"};
	ComPtr<ID3D12Device> device;
	ComPtr<ID3D12Device5> dxr;
	ComPtr<ID3D12CommandQueue> queue;
	ComPtr<ID3D12CommandAllocator> alloc;
	ComPtr<ID3D12GraphicsCommandList> list;
	ComPtr<ID3D12Fence> fence;
	ComPtr<ID3D12RootSignature> root;
	ComPtr<ID3D12PipelineState> pipeline, resolve, denoise, blend;
	HANDLE event = nullptr;
	UINT64 serial = 0;
	Buffer triangles, textures, blas, scene, constants, params, output, readback;
	Buffer sourceUpload, sourceImage;
	std::vector<FxTexel> lastSource;
	const FxTexel* pixels = nullptr;
	unsigned outputCapacity = 0, readbackCapacity = 0;
	unsigned cutoutBase = 0;
	unsigned lastMapWidth = 0, lastMapHeight = 0;
	Frame last = {};
	SEffectors lastSettings = {};
	bool cached = false;
	char adapter[128] = {};

	~Tracer()
	{
		unmap();
		if (event) CloseHandle(event);
	}
	void unmap()
	{
		if (pixels) {
			D3D12_RANGE none = {};
			readback->Unmap(0,&none);
			pixels = nullptr;
		}
	}

	void open(bool forceCompute)
	{
		auto createFactory = dxgi.get<decltype(&CreateDXGIFactory1)>("CreateDXGIFactory1");
		auto create = api.get<decltype(&D3D12CreateDevice)>("D3D12CreateDevice");
		ComPtr<IDXGIFactory1> factory;
		check(createFactory(IID_PPV_ARGS(&factory)), "DXGI");
		ComPtr<IDXGIFactory6> modern;
		factory.As(&modern);
		// Prefer a real RT adapter even if the desktop runs on the iGPU.
		for (UINT i=0;; ++i) {
			ComPtr<IDXGIAdapter1> gpu;
			HRESULT hr = modern ? modern->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
				IID_PPV_ARGS(&gpu)) : factory->EnumAdapters1(i,&gpu);
			if (FAILED(hr)) break;
			DXGI_ADAPTER_DESC1 desc = {};
			if (FAILED(gpu->GetDesc1(&desc)) || (desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
			ComPtr<ID3D12Device> candidate;
			if (FAILED(create(gpu.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&candidate)))) continue;
			D3D12_FEATURE_DATA_D3D12_OPTIONS5 rt = {};
			D3D12_FEATURE_DATA_SHADER_MODEL sm = {D3D_SHADER_MODEL_6_5};
			const bool hardware = !forceCompute &&
				SUCCEEDED(candidate->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5,&rt,sizeof(rt))) &&
				rt.RaytracingTier>=D3D12_RAYTRACING_TIER_1_1 &&
				SUCCEEDED(candidate->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&sm,sizeof(sm))) &&
				sm.HighestShaderModel>=D3D_SHADER_MODEL_6_5 && SUCCEEDED(candidate.As(&dxr));
			if (!device || hardware) {
				device = candidate;
				WideCharToMultiByte(CP_ACP,0,desc.Description,-1,adapter,sizeof(adapter),nullptr,nullptr);
			}
			if (hardware || forceCompute) break;
		}
		if (!device) throw Failure{"No D3D12 hardware adapter",E_NOINTERFACE};
		if (!forceCompute && !dxr) throw Failure{"DXR 1.1 unavailable",DXGI_ERROR_UNSUPPORTED};
		D3D12_COMMAND_QUEUE_DESC q = {};
		q.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		check(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)),"ray queue");
		check(device->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&alloc)),"ray allocator");
		check(device->CreateCommandList(0,q.Type,alloc.Get(),nullptr,IID_PPV_ARGS(&list)),"ray list");
		check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"ray fence");
		event = CreateEventW(nullptr,FALSE,FALSE,nullptr);
		if (!event) throw Failure{"ray event",HRESULT_FROM_WIN32(GetLastError())};
		D3D12_ROOT_PARAMETER bindings[8] = {};
		bindings[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
		for (unsigned i=1;i<=4;++i) {
			bindings[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
			bindings[i].Descriptor.ShaderRegister = i-1;
		}
		bindings[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
		bindings[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		bindings[6].Constants = {1,0,7}; // b1: four strip values followed by three filter controls
		bindings[7].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
		bindings[7].Descriptor.ShaderRegister = 4;
		D3D12_ROOT_SIGNATURE_DESC signature = {};
		signature.NumParameters = 8;
		signature.pParameters = bindings;
		auto serialize = api.get<decltype(&D3D12SerializeRootSignature)>("D3D12SerializeRootSignature");
		ComPtr<ID3DBlob> blob;
		check(serialize(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr),"ray signature");
		check(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)),"ray bindings");
		D3D12_COMPUTE_PIPELINE_STATE_DESC pso = {};
		pso.pRootSignature = root.Get();
#ifdef SRM_RAYS_WORKER
		// The helper runs DXR only, so its build skips the slow Compute shader.
		check(dxr ? S_OK : E_NOTIMPL,"Compute in the DXR helper");
		pso.CS = {kFxDxr,sizeof(kFxDxr)};
#else
		pso.CS = dxr ? D3D12_SHADER_BYTECODE{kFxDxr,sizeof(kFxDxr)} :
			D3D12_SHADER_BYTECODE{kFxCompute,sizeof(kFxCompute)};
#endif
		check(device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&pipeline)),"ray shader");
	}

	void submit()
	{
		check(list->Close(),"close ray list");
		ID3D12CommandList* batch[] = {list.Get()};
		queue->ExecuteCommandLists(1,batch);
		check(queue->Signal(fence.Get(),++serial),"signal ray fence");
		// Staging and scratch buffers must outlive the submission even if
		// registration of the completion event fails. A removed device
		// signals the fence with UINT64_MAX.
		if (fence->GetCompletedValue()<serial) {
			const bool registered = SUCCEEDED(fence->SetEventOnCompletion(serial,event));
			while (fence->GetCompletedValue()<serial) {
				check(device->GetDeviceRemovedReason(),"ray device");
				if (!registered || WaitForSingleObject(event,100)==WAIT_FAILED) Sleep(1);
			}
		}
		check(device->GetDeviceRemovedReason(),"ray device");
		check(alloc->Reset(),"reset ray allocator");
		check(list->Reset(alloc.Get(),nullptr),"reset ray list");
	}

	Buffer buffer(UINT64 bytes,D3D12_HEAP_TYPE heap,D3D12_RESOURCE_STATES state,bool writable=false)
	{
		D3D12_HEAP_PROPERTIES props = {};
		props.Type = heap;
		props.CreationNodeMask = props.VisibleNodeMask = 1;
		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		desc.Width = bytes;
		desc.Height = desc.SampleDesc.Count = 1;
		desc.DepthOrArraySize = desc.MipLevels = 1;
		desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		if (writable) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		Buffer b;
		check(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&b)),"ray memory");
		return b;
	}
	void* map(Buffer& b, size_t readBytes=0)
	{
		D3D12_RANGE read = {0,readBytes};
		void* p = nullptr;
		check(b->Map(0,&read,&p),"map ray buffer");
		return p;
	}
	void write(Buffer& b, const void* src, size_t bytes)
	{
		memcpy(map(b),src,bytes);
		b->Unmap(0,nullptr);
	}
	void transition(Buffer& b,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
	{
		D3D12_RESOURCE_BARRIER barrier = {};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		barrier.Transition = {b.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
		list->ResourceBarrier(1,&barrier);
	}
	Buffer upload(const void* src, size_t bytes)
	{
		Buffer dest = buffer(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
		Buffer staging = buffer(bytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
		write(staging,src,bytes);
		list->CopyBufferRegion(dest.Get(),0,staging.Get(),0,bytes);
		transition(dest,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		submit();
		return dest;
	}

	Buffer acceleration(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& input)
	{
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info = {};
		dxr->GetRaytracingAccelerationStructurePrebuildInfo(&input,&info);
		if (!info.ResultDataMaxSizeInBytes) throw Failure{"DXR scene size",E_FAIL};
		Buffer dest = buffer(info.ResultDataMaxSizeInBytes,D3D12_HEAP_TYPE_DEFAULT,
			D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,true);
		Buffer scratch = buffer(info.ScratchDataSizeInBytes,D3D12_HEAP_TYPE_DEFAULT,
			D3D12_RESOURCE_STATE_UNORDERED_ACCESS,true);
		ComPtr<ID3D12GraphicsCommandList4> build;
		check(list.As(&build),"DXR commands");
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
		desc.Inputs = input;
		desc.DestAccelerationStructureData = dest->GetGPUVirtualAddress();
		desc.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
		build->BuildRaytracingAccelerationStructure(&desc,0,nullptr);
		D3D12_RESOURCE_BARRIER barrier = {};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		barrier.UAV.pResource = dest.Get();
		list->ResourceBarrier(1,&barrier);
		submit();
		return dest;
	}
	void buildHardware(std::vector<FxTri>& tris)
	{
		// Only masked geometry needs candidate callbacks. Keep the opaque
		// fast path even when a scene contains thousands of leaf cards.
		const auto firstCutout = std::partition(tris.begin(),tris.end(),
			[](const FxTri& t) { return !(t.material & kFxCutout); });
		cutoutBase = unsigned(firstCutout-tris.begin());
		Buffer vertices = buffer(tris.size()*36,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
		char* pos = static_cast<char*>(map(vertices));
		for (const FxTri& tri : tris) { memcpy(pos,&tri,36); pos+=36; }
		vertices->Unmap(0,nullptr);
		D3D12_RAYTRACING_GEOMETRY_DESC geo[2] = {};
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS input = {};
		input.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
		for (unsigned masked=0;masked<2;++masked) {
			const unsigned first = masked ? cutoutBase : 0;
			const unsigned end = masked ? unsigned(tris.size()) : cutoutBase;
			if (first == end) continue;
			auto& g = geo[input.NumDescs++];
			g.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
			g.Flags = masked ? D3D12_RAYTRACING_GEOMETRY_FLAG_NONE : D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
			g.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
			g.Triangles.VertexCount = (end-first)*3;
			g.Triangles.VertexBuffer = {vertices->GetGPUVirtualAddress()+36*first,12};
		}
		input.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		input.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
		input.pGeometryDescs = geo;
		blas = acceleration(input);
		vertices.Reset();
		D3D12_RAYTRACING_INSTANCE_DESC instance = {};
		instance.Transform[0][0] = instance.Transform[1][1] = instance.Transform[2][2] = 1;
		instance.InstanceMask = 255;
		instance.AccelerationStructure = blas->GetGPUVirtualAddress();
		Buffer instances = buffer(sizeof(instance),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
		write(instances,&instance,sizeof(instance));
		input.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
		input.NumDescs = 1;
		input.InstanceDescs = instances->GetGPUVirtualAddress();
		scene = acceleration(input);
	}
	void build(std::vector<FxTri>& tris, const std::vector<unsigned>& atlas)
	{
		if (dxr) buildHardware(tris);
		else {
			std::vector<Node> nodes;
			nodes.reserve(tris.size()*2/3+1);
			partition(nodes,tris.data(),0,unsigned(tris.size()));
			scene = upload(nodes.data(),nodes.size()*sizeof(Node));
		}
		triangles = upload(tris.data(),tris.size()*sizeof(FxTri));
		const unsigned empty = 0;
		textures = atlas.empty() ? upload(&empty,sizeof(empty)) : upload(atlas.data(),atlas.size()*sizeof(unsigned));
		constants = buffer((sizeof(Frame)+255)&~255u,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
		params = buffer(sizeof(SEffectors::v),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
	}
	void ensureFilter(ComPtr<ID3D12PipelineState>& filter,const void* code,size_t bytes)
	{
		if (filter) return;
		D3D12_COMPUTE_PIPELINE_STATE_DESC pso = {};
		pso.pRootSignature = root.Get();
		pso.CS = {code,bytes};
		check(device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&filter)),"ray filter shader");
	}
	void runFilter(ID3D12PipelineState* filter,unsigned w,unsigned h,unsigned step=1,
		bool fromScratch=false,float amount=1.f)
	{
		D3D12_RESOURCE_BARRIER barrier = {};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		barrier.UAV.pResource = output.Get();
		list->ResourceBarrier(1,&barrier);
		list->SetPipelineState(filter);
		const struct { unsigned step, fromScratch; float amount; } controls={step,fromScratch,amount};
		list->SetComputeRoot32BitConstants(6,3,&controls,4);
		const unsigned span = 8*step;
		list->Dispatch(((w+span-1)/span)*step,((h+span-1)/span)*step,1);
	}
	bool dispatch(const Frame& frame,SEffectors settings,unsigned mapWidth,unsigned mapHeight,FxSceneInput source)
	{
		// The world fallback shares the lighting integrator with GI. A
		// disabled layer must not leak its saved lighting or bias settings.
		if (!settings.v[giOn])
			for (int i=giOn;i<reflOn;++i) settings.v[i]=FxInfo(i).initial;
		if (!settings.v[giQuality] || !settings.v[giBounce] || settings.v[rayDebug])
			settings.v[giBlend] = 0;
		// Only the colour transfer of a captured image affects the trace.
		settings.v[giSmooth] = 0;
		if (!source.pixels) settings.v[giSRGB] = 0;
		settings.v[giDetail] = settings.v[reflDetail] = settings.v[rayPreview] = 0;
		settings.v[reflAccept] = settings.v[reflBlend] = settings.v[reflFilter] = 0;
		// Animated and emissive materials can change even at a fixed camera.
		const unsigned texels = source.width*source.height;
		const unsigned sourceBytes = texels*sizeof(FxTexel);
		const bool changed = texels && (lastSource.size()!=texels || memcmp(lastSource.data(),source.pixels,sourceBytes));
		if (cached && !changed && mapWidth==lastMapWidth && mapHeight==lastMapHeight && !memcmp(&frame,&last,sizeof(frame)) &&
			!memcmp(settings.v,lastSettings.v,aoOn*sizeof(float)))
			return false;
		cached = false;
		unmap();
		const bool reduce = frame.width!=mapWidth || frame.height!=mapHeight;
		const bool filterGI = settings.v[giOn] && settings.v[giQuality] && settings.v[giFilter] && !settings.v[rayDebug];
		const float blendGI = settings.v[giBlend];
		const bool projected = frame.world.projectHits!=0;
		const unsigned size = FxRayBytes(mapWidth,mapHeight,projected);
		const unsigned planeBytes = mapWidth*mapHeight*sizeof(FxTexel);
		// When supersampling, resolve into a disjoint tail of the same UAV.
		// Only the smaller map crosses the readback, IPC and D3D9 boundaries.
		const unsigned offset = reduce ? FxRayBytes(frame.width,frame.height,projected) : 0;
		// One scratch plane, and one for the noise that guides the blending.
		const unsigned totalBytes = offset+size+((filterGI || blendGI) ? planeBytes : 0)+
			(filterGI && blendGI>=2 ? planeBytes : 0);
		if (reduce) ensureFilter(resolve,kFxResolve,sizeof(kFxResolve));
		if (filterGI) ensureFilter(denoise,kFxDenoise,sizeof(kFxDenoise));
		if (blendGI) ensureFilter(blend,kFxBlend,sizeof(kFxBlend));
		if (totalBytes>outputCapacity) {
			output.Reset();
			outputCapacity = 0;
			output = buffer(totalBytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,true);
			outputCapacity = totalBytes;
		}
		if (size>readbackCapacity) {
			readback.Reset();
			readbackCapacity = 0;
			readback = buffer(size,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
			readbackCapacity = size;
		}
		write(constants,&frame,sizeof(frame));
		write(params,settings.v,sizeof(settings.v));
		if (changed) {
			const unsigned capacity=kFxSceneWidth*kFxSceneHeight*sizeof(FxTexel);
			if (!sourceUpload) sourceUpload=buffer(capacity,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
			if (!sourceImage) sourceImage=buffer(capacity,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			write(sourceUpload,source.pixels,sourceBytes);
			transition(sourceImage,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
			list->CopyBufferRegion(sourceImage.Get(),0,sourceUpload.Get(),0,sourceBytes);
			transition(sourceImage,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		}
		// Four 8x4 groups cover the four samples of every 2x2 cell in a
		// 16x8 tile. Split only on tile boundaries. Keep a frame that
		// already fits the work budget in one submission (notably 1080p).
		const unsigned tileWidth=16, tileHeight=8;
		const unsigned rows = FxStripRows(settings,frame.width,frame.height,dxr!=nullptr);
		for (unsigned y=0; y<frame.height; y+=rows) {
			list->SetPipelineState(pipeline.Get());
			list->SetComputeRootSignature(root.Get());
			list->SetComputeRootConstantBufferView(0,constants->GetGPUVirtualAddress());
			list->SetComputeRootShaderResourceView(1,triangles->GetGPUVirtualAddress());
			list->SetComputeRootShaderResourceView(2,scene->GetGPUVirtualAddress());
			list->SetComputeRootShaderResourceView(3,params->GetGPUVirtualAddress());
			list->SetComputeRootShaderResourceView(4,textures->GetGPUVirtualAddress());
			list->SetComputeRootShaderResourceView(7,(texels ? sourceImage : textures)->GetGPUVirtualAddress());
			list->SetComputeRootUnorderedAccessView(5,output->GetGPUVirtualAddress());
			const unsigned strip[] = {y,mapWidth,mapHeight,cutoutBase,1,0,0};
			list->SetComputeRoot32BitConstants(6,7,strip,0);
			list->Dispatch(2*((frame.width+tileWidth-1)/tileWidth),
				2*((std::min(rows,frame.height-y)+tileHeight-1)/tileHeight),1);
			if (y+rows<frame.height) submit();
		}
		if (reduce) runFilter(resolve.Get(),mapWidth,mapHeight);
		if (filterGI) {
			// Alternate between the light plane and one scratch plane. Guide
			// and mirror detail remain intact and the readback stays contiguous.
			runFilter(denoise.Get(),mapWidth,mapHeight);
			runFilter(denoise.Get(),mapWidth,mapHeight,3,true);
		}
		bool lightInScratch = false;
		if (blendGI) {
			// Keep the first three presets intact. Above 3, fade in two
			// progressively wider passes instead of repeating work per unit.
			// Raw paths start at adjacent texels to avoid holes.
			auto blendPass = [&](unsigned stride,float amount) {
				runFilter(blend.Get(),mapWidth,mapHeight,stride,lightInScratch,amount);
				lightInScratch = !lightInScratch;
			};
			const unsigned step = !filterGI ? 1 : blendGI==1 ? 3 : blendGI==2 ? 4 : 6;
			blendPass(step,1.f);
			if (blendGI>3) blendPass(filterGI ? 11 : 2,std::min(1.f,(blendGI-3)/9.f));
			// Offset the last taps from the 11-texel pattern. A much wider
			// stride can pick up isolated bright patches on a coarse grid.
			if (blendGI>12) blendPass(filterGI ? 9 : 4,(blendGI-12)/20.f);
		}
		transition(output,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
		if (lightInScratch) {
			// Read light directly from scratch. No copy back to the UAV and
			// no extra bytes transferred to the renderer or helper client.
			list->CopyBufferRegion(readback.Get(),0,output.Get(),offset,planeBytes);
			list->CopyBufferRegion(readback.Get(),planeBytes,output.Get(),offset+size,planeBytes);
			list->CopyBufferRegion(readback.Get(),2*planeBytes,output.Get(),offset+2*planeBytes,size-2*planeBytes);
		} else list->CopyBufferRegion(readback.Get(),0,output.Get(),offset,size);
		transition(output,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		submit();
		pixels = static_cast<const FxTexel*>(map(readback,size));
		if (changed) lastSource.assign(source.pixels,source.pixels+texels);
		last = frame;
		lastMapWidth = mapWidth;
		lastMapHeight = mapHeight;
		lastSettings = settings;
		cached = true;
		return true;
	}
};

// Release explicitly on a level switch, reset or disable. The DLL must never
// tear down a driver from its global destructors under the loader lock.
Tracer* active = nullptr;
#ifndef _WIN64
RayClient* helper = nullptr;
#endif
void describe(char (&message)[256], const Failure& f)
{
	_snprintf_s(message,_TRUNCATE,"%s (0x%08lX)",f.stage,(unsigned long)f.hr);
}
} // namespace

void EffectorRaysRelease()
{
#ifndef _WIN64
	delete helper;
	helper = nullptr;
#endif
	delete active;
	active = nullptr;
}

bool EffectorBuild(std::vector<FxTri>& tris, bool compute, char (&message)[256], const std::vector<unsigned>& atlas)
{
	EffectorRaysRelease();
	if (tris.empty() || tris.size()>kFxTriangleLimit) {
		strcpy_s(message,"Invalid ray geometry size");
		return false;
	}
	const size_t tiles = atlas.size()/kFxTilePixels;
	if (tiles>kFxMaxTiles || atlas.size()%kFxTilePixels) {
		strcpy_s(message,"Invalid ray texture size");
		return false;
	}
	for (const FxTri& tri : tris) {
		const bool masked = (tri.material & kFxCutout)!=0;
		const bool textured = (tri.material & kFxTextured)!=0;
		const bool road = (tri.material & kFxRoadBlend)!=0;
		const bool terrain = textured && (tri.material & kFxTerrainColor);
		const unsigned kind = tri.material & 7;
		const unsigned glass = tri.material & (kFxOpaqueGlass|kFxThinGlass);
		const bool validGlass = glass==kFxOpaqueGlass || (glass==kFxThinGlass && masked);
		if (glass && ((tri.material&7)!=6 || !validGlass)) {
			strcpy_s(message,"Invalid ray glass flags");
			return false;
		}
		if ((textured && ((tri.material>>30) || FxColorTile(tri.material)+(terrain ? kFxTerrainTiles : 1)>tiles)) ||
			(textured && (tri.material&kFxFineUV) && !terrain && !road) ||
			(terrain && (masked || (kind!=0 && kind!=3))) ||
			(masked && (!textured || FxMaskTile(tri.material)>=tiles)) ||
			(road && (!textured || masked || kind || FxMaskTile(tri.material)+kFxRoadTiles>tiles))) {
			strcpy_s(message,"Invalid ray texture index");
			return false;
		}
	}
	char reason[72] = {}; // of the helper; the text has to leave room for the adapter
	for (;;) {
		try {
			auto tracer = std::make_unique<Tracer>();
			tracer->open(compute);
			tracer->build(tris,atlas);
			_snprintf_s(message,_TRUNCATE,reason[0] ? "%s / %s (helper: %s)" : "%s / %s",
				tracer->dxr ? "DXR 1.1" : "Compute",tracer->adapter,reason);
			active = tracer.release();
			return true;
		} catch (const Failure& f) {
			describe(message,f);
		} catch (const std::bad_alloc&) {
			strcpy_s(message,"Insufficient address space for world rays");
		}
#ifdef SRM_RAYS_WORKER
		// Software traversal always stays in the game.
		return false;
#else
		if (compute) return false;
#ifndef _WIN64
		std::unique_ptr<RayClient> client(new (std::nothrow) RayClient);
		if (client && client->build(tris, atlas, message)) {
			helper = client.release();
			return true;
		}
		strncpy_s(reason,client ? client->reason : "not enough memory for the helper",_TRUNCATE);
#endif
		compute = true;
#endif
	}
}

bool EffectorTrace(const FxCamera& camera, const FxWorld& world, const SEffectors& settings,
	unsigned width, unsigned height, FxRayMap& map, char (&error)[256], unsigned mapWidth, unsigned mapHeight,
	FxSceneInput source, unsigned subframe)
{
	map = {};
	if (!mapWidth && !mapHeight) { mapWidth=width; mapHeight=height; }
	if (!mapWidth || !mapHeight || mapWidth>width || mapHeight>height ||
		width>kFxMaxWidth || height>kFxMaxHeight || world.lightCount>64 || world.actorCount>kFxMaxActors ||
		source.width>kFxSceneWidth || source.height>kFxSceneHeight ||
		bool(source.pixels)!=bool(source.width) || bool(source.pixels)!=bool(source.height)) {
		strcpy_s(error,"Invalid ray frame");
		return false;
	}
	for (unsigned i=0;i<world.actorCount;++i) {
		const FxActor& actor=world.actors[i];
		const unsigned shape=FxShape(actor.shape);
		if (actor.bulb>kFxMaxActors || shape>=kFxPoseBase+kFxMaxPoses || (actor.bulb && shape>=kFxPoseBase)) {
			strcpy_s(error,"Invalid ray actor index");
			return false;
		}
	}
	static unsigned revision = 0;
#ifndef _WIN64
	if (helper) return helper->trace(camera,world,settings,width,height,map,revision,error,mapWidth,mapHeight,source,subframe);
#endif
	if (!active) {
		strcpy_s(error,"No active ray scene");
		return false;
	}
	Frame frame = {};
	frame.camera = camera;
	frame.world = world;
	frame.world.projectHits = FxProjected(settings) ? 1.f : 0.f;
	prepareLights(frame);
	groupActors(frame,0,world.actorCount);
	frame.width = width;
	frame.height = height;
	frame.sourceWidth = source.width;
	frame.sourceHeight = source.height;
	frame.subframe = subframe;
	memcpy(frame.surfaces,settings.v+groundStrength,sizeof(frame.surfaces));
	try {
		if (active->dispatch(frame,settings,mapWidth,mapHeight,source)) ++revision;
		map = {active->pixels,mapWidth,mapHeight,revision,FxProjected(settings)};
		return true;
	} catch (const std::bad_alloc&) {
		strcpy_s(error,"Insufficient memory for GI source image");
		return false;
	} catch (const Failure& f) {
		describe(error,f);
		return false;
	}
}

} // namespace srmd
