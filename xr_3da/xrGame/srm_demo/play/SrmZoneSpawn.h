#pragma once

// Old demos did not capture the zone collision forms. Recover the stock Springboard and radiation geometry from the mounted
// spawn file, without constructing a server entity or starting ALife in the demo level.
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <vector>
#include "../../SpawnFile.h"

namespace srmd { namespace play {

// Springboard locations are confirmed by the recorded particles. Radiation zones have
// no such track, so their level must be known from the game graph.
struct SZoneSpawn { float pos[3]; float radius; uint32_t level = UINT32_MAX; };

struct SZoneProfile
{
	float inner = 0.f, outer = 0.f;
	std::vector<SZoneSpawn> zones;
	float range2 = 0.f;
};

namespace zone_spawn {

// The game writes spawn file version 8, packets version 118 (xrLevel.h, xrServer_Objects.h, xrMessages.h).
enum { file_version = 8, packet_version = 118, version_flag = 1 << 5, message = 1, max_packet = 8192 };

inline bool SkipString(const unsigned char* data, size_t end, size_t& pos)
{
	while (pos < end && data[pos]) ++pos;
	if (pos >= end) return false;
	++pos;
	return true;
}

inline bool ReadFloat(const unsigned char* data, size_t end, size_t& pos, float& f)
{
	if (pos > end || end - pos < 4) return false;
	const unsigned bits = xr_spawn::spawn_file::read_u32(data + pos);
	pos += 4;
	memcpy(&f, &bits, sizeof(f));
	// This project uses /fp:fast. Test the representation before using the value in geometry.
	return (bits & 0x7F800000u) != 0x7F800000u && f >= -1000000.f && f <= 1000000.f;
}

inline bool ReadPacket(const xr_spawn::SSpawnPacket& packet, SZoneSpawn& out, unsigned* radiation_vertex = nullptr)
{
	using namespace xr_spawn::spawn_file;
	const unsigned char* data = packet.data;
	const size_t end = packet.size;
	if (packet.size > max_packet || !xr_spawn::CheckSpawnPacketLayout(data, packet.size, version_flag, packet_version, 256, nullptr, 0) ||
		read_u16(data) != message)
		return false;
	size_t pos = 2;
	if (!SkipString(data, end, pos) || !SkipString(data, end, pos)) return false;
	// CSE_Abstract::Spawn_Read: game id, RP, world position and angles, five u16 fields, spawn and script versions,
	// client payload, spawn id, and state length (which counts its own two bytes). Layout checked above.
	pos += 2;
	for (int k = 0; k < 3; ++k)
		if (!ReadFloat(data, end, pos, out.pos[k])) return false;
	pos += 12 + 5 * 2 + 2 + 2;
	const unsigned client_size = read_u16(data + pos);
	pos += 2 + client_size + 2;
	const size_t state_end = pos + read_u16(data + pos);
	pos += 2;
	// CSE_ALifeObject::STATE_Read in version 118: graph id (u16), distance, direct control, node and flags
	// (four 4-byte values), zero-ended ini text, and two story ids. CSE_ALifeSpaceRestrictor then reads CSE_Shape.
	if (state_end - pos < 18) return false;
	const unsigned vertex = read_u16(data + pos);
	if (radiation_vertex && vertex == 0xFFFFu) return false;
	pos += 18;
	if (!SkipString(data, state_end, pos) || state_end - pos < 9) return false;
	pos += 8;
	// Every stock Springboard and radiation zone has one shape. Springboards have only spheres.
	if (state_end - pos < 2 || data[pos] != 1) return false;
	const unsigned shape = data[pos + 1];
	pos += 2;
	if (shape == 0) {
		float center;
		for (int k = 0; k < 3; ++k)
			if (!ReadFloat(data, state_end, pos, center)) return false;
		if (!ReadFloat(data, state_end, pos, out.radius)) return false;
	} else if (shape == 1 && radiation_vertex) {
		// NET_Packet::r_matrix reads the three basis vectors and translation, with no fourth row entries.
		// As CCF_Shape::ComputeBounds, transform the eight corners of the unit box and bound them by an AABB.
		float m[12], lo[3], hi[3];
		for (float& element : m)
			if (!ReadFloat(data, state_end, pos, element)) return false;
		for (int corner = 0; corner < 8; ++corner) {
			const float x = corner & 1 ? .5f : -.5f;
			const float y = corner & 2 ? .5f : -.5f;
			const float z = corner & 4 ? .5f : -.5f;
			for (int k = 0; k < 3; ++k) {
				const float q = x * m[k] + y * m[k + 3] + z * m[k + 6] + m[k + 9];
				if (!corner || q < lo[k]) lo[k] = q;
				if (!corner || q > hi[k]) hi[k] = q;
			}
		}
		// Fbox::getsphere uses the distance from the local AABB centre to its maximum corner.
		float d[3];
		for (int k = 0; k < 3; ++k)
			d[k] = hi[k] - (lo[k] + hi[k]) * .5f;
		out.radius = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	} else {
		return false;
	}
	if (!(out.radius > 0) || out.radius > 10000.f) return false;
	// The trailing space restrictor type, custom zone and anomalous zone state must remain in the packet.
	if (state_end - pos < 1 + 20 + 10) return false;
	if (radiation_vertex) {
		// CCustomZone::net_Spawn enables all stock radiation zones indefinitely. An owned zone expires,
		// and when both enabled_time and disabled_time are set it cycles: neither can be reconstructed
		// from a legacy take without a zone lifetime.
		if (read_u32(data + pos + 5) != 0xFFFFFFFFu ||
			(read_u32(data + pos + 9) && read_u32(data + pos + 13))) return false;
		*radiation_vertex = vertex;
	}
	// CZoneEffector measures from the world Position(), not the shape's local centre.
	return true;
}

inline bool ReadRadiationPacket(const xr_spawn::SSpawnPacket& packet, SZoneSpawn& out, unsigned& vertex)
{
	return ReadPacket(packet, out, &vertex);
}

} // namespace zone_spawn

}} // namespace srmd::play
