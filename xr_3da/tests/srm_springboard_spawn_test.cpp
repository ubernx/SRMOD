// Standalone test of the legacy spawn packet reader. Build with build_srm_test.bat srm_springboard_spawn_test /O2.
#include "xrGame/srm_demo/play/SrmZoneSpawn.h"
#include <stdio.h>
#include <float.h>

using namespace srmd::play;
using namespace zone_spawn;
typedef std::vector<unsigned char> Bytes;

static int failed = 0, checks = 0;
static void check(bool result, const char* text)
{
	++checks;
	if (!result) { printf("FAIL: %s\n", text); ++failed; }
}

static void U16(Bytes& b, unsigned v) { b.push_back((unsigned char)v); b.push_back((unsigned char)(v >> 8)); }
static void U32(Bytes& b, unsigned v) { U16(b, v); U16(b, v >> 16); }
static void Float(Bytes& b, float v)
{
	unsigned bits;
	memcpy(&bits, &v, 4);
	U32(b, bits);
}
static void Str(Bytes& b, const char* s) { b.insert(b.end(), s, s + strlen(s) + 1); }
static void Zero(Bytes& b, unsigned n) { b.insert(b.end(), n, 0); }

struct SFixture
{
	Bytes data;
	size_t pos_at, state_size_at, shape_at, radius_at;
	SFixture()
	{
		U16(data, message); Str(data, "zone_mosquito_bald_weak"); Str(data, "springboard_1");
		Zero(data, 2);
		pos_at = data.size();
		Float(data, 33.25f); Float(data, 2.5f); Float(data, -205.f);
		Zero(data, 12 + 8); U16(data, version_flag); U16(data, packet_version); U16(data, 0);
		U16(data, 3); Zero(data, 3); U16(data, 0);
		state_size_at = data.size(); U16(data, 0);
		Zero(data, 18); Str(data, "[logic]\n"); Zero(data, 8);
		shape_at = data.size(); data.push_back(1); data.push_back(0);
		Float(data, 10.f); Float(data, 20.f); Float(data, 30.f); // local sphere centre is different from the world origin
		radius_at = data.size(); Float(data, 3.9988f);
		Zero(data, 31);
		const unsigned n = unsigned(data.size() - state_size_at);
		data[state_size_at] = (unsigned char)n; data[state_size_at + 1] = (unsigned char)(n >> 8);
	}
	bool Read(SZoneSpawn& out, size_t n) const
	{
		const xr_spawn::SSpawnPacket p = { data.data(), unsigned(n) };
		return ReadPacket(p, out);
	}
	bool ReadRadiation(SZoneSpawn& out, unsigned& vertex, size_t n) const
	{
		const xr_spawn::SSpawnPacket p = { data.data(), unsigned(n) };
		return ReadRadiationPacket(p, out, vertex);
	}
	void Bits(size_t at, unsigned bits)
	{
		for (int i = 0; i < 4; ++i) data[at + i] = (unsigned char)(bits >> (i * 8));
	}
};

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	SFixture f;
	SZoneSpawn z = {};
	check(f.Read(z, f.data.size()), "valid version 118 sphere");
	check(z.pos[0] == 33.25f && z.pos[1] == 2.5f && z.pos[2] == -205.f && z.radius == 3.9988f,
		"world position and exact radius; no substitution of the local centre");
	for (size_t i = 0; i < f.data.size(); ++i)
		check(!f.Read(z, i), "every incomplete packet is refused");
	f.data[f.shape_at] = 2;
	check(!f.Read(z, f.data.size()), "compound shapes are refused");
	f.data[f.shape_at] = 1; f.data[f.shape_at + 1] = 1;
	check(!f.Read(z, f.data.size()), "box shape is refused");
	f.data[f.shape_at + 1] = 0;
	f.Bits(f.radius_at, 0x7FC00000u);
	check(!f.Read(z, f.data.size()), "nonfinite radius is refused");
	f.Bits(f.radius_at, 0xBF800000u);
	check(!f.Read(z, f.data.size()), "negative radius is refused");
	f.Bits(f.radius_at, 0x40800000u);
	f.Bits(f.pos_at, 0x7F800000u);
	check(!f.Read(z, f.data.size()), "nonfinite world position is refused");
	f.Bits(f.pos_at, 0x3F800000u);
	f.data[f.state_size_at] = (unsigned char)(f.radius_at + 4 - f.state_size_at);
	f.data[f.state_size_at + 1] = 0;
	check(!f.Read(z, f.data.size()), "state length must also contain the trailing zone fields");
	SFixture rad;
	unsigned vertex = 0;
	rad.Bits(rad.state_size_at + 2, 1640u);
	rad.Bits(rad.radius_at + 4 + 5, 0xFFFFFFFFu);
	check(rad.ReadRadiation(z, vertex, rad.data.size()) && vertex == 1640u && z.radius == 3.9988f,
		"radiation sphere and its game graph vertex");
	rad.Bits(rad.state_size_at + 2, 0xFFFFu);
	check(!rad.ReadRadiation(z, vertex, rad.data.size()), "invalid graph vertex");
	rad.Bits(rad.state_size_at + 2, 1729u);
	rad.Bits(rad.radius_at + 4 + 5, 7u);
	check(!rad.ReadRadiation(z, vertex, rad.data.size()), "owned radiation zone expires");
	rad.Bits(rad.radius_at + 4 + 5, 0xFFFFFFFFu);
	rad.Bits(rad.radius_at + 4 + 9, 3u);
	rad.Bits(rad.radius_at + 4 + 13, 5u);
	check(!rad.ReadRadiation(z, vertex, rad.data.size()), "cycling radiation zone is not a static radius");
	rad.Bits(rad.radius_at + 4 + 9, 0u);
	rad.Bits(rad.radius_at + 4 + 13, 0u);
	// A rotated box has a different AABB radius than that of the oriented box itself.
	// Its basis vectors are orthogonal; local translation must not change its radius or PP origin.
	Bytes matrix;
	const float values[] = {6.f, 8.f, 0.f, -4.f, 3.f, 0.f, 0.f, 0.f, 12.f, 30.f, -10.f, 2.f};
	for (float value : values) Float(matrix, value);
	rad.data[rad.shape_at + 1] = 1;
	rad.data.erase(rad.data.begin() + rad.shape_at + 2, rad.data.begin() + rad.radius_at + 4);
	rad.data.insert(rad.data.begin() + rad.shape_at + 2, matrix.begin(), matrix.end());
	const unsigned size = unsigned(rad.data.size() - rad.state_size_at);
	rad.data[rad.state_size_at] = (unsigned char)size;
	rad.data[rad.state_size_at + 1] = (unsigned char)(size >> 8);
	check(rad.ReadRadiation(z, vertex, rad.data.size()) && vertex == 1729u, "valid box with graph vertex");
	check(fabsf(z.radius - sqrtf(25.f + 30.25f + 36.f)) < .00001f &&
		z.pos[0] == 33.25f && z.pos[1] == 2.5f && z.pos[2] == -205.f,
		"rotated box AABB sphere radius and original zone position");
	check(!rad.Read(z, rad.data.size()), "radiation box is not a Springboard sphere");
	for (size_t i = 0; i < rad.data.size(); ++i)
		check(!rad.ReadRadiation(z, vertex, i), "every incomplete radiation box packet is refused");
	rad.Bits(rad.shape_at + 2, 0x7F800000u);
	check(!rad.ReadRadiation(z, vertex, rad.data.size()), "nonfinite box matrix refused");
	rad.Bits(rad.shape_at + 2, 0x40C00000u);
	rad.data[rad.shape_at] = 2;
	check(!rad.ReadRadiation(z, vertex, rad.data.size()), "compound radiation shape refused");
	rad.data[rad.shape_at] = 1;
	rad.data[rad.shape_at + 1] = 2;
	check(!rad.ReadRadiation(z, vertex, rad.data.size()), "unknown radiation shape refused");
	rad.data[rad.shape_at + 1] = 1;
	for (size_t i = 0; i < matrix.size(); i += 4) rad.Bits(rad.shape_at + 2 + i, 0u);
	check(!rad.ReadRadiation(z, vertex, rad.data.size()), "zero-size radiation box refused");
	printf("%s, %d checks\n", failed ? "FAILED" : "all ok", checks);
	return failed ? 1 : 0;
}
