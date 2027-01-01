// Bounded spawn file reader shared by the arrival list and demo playback.
//
// The spawn file (all.spawn) is a chunked file: chunk 0 is the header (u32 version, the spawn
// GUID, the game graph GUID, u32 object count, u32 level count), chunk 1 is the spawn graph. The
// graph's sub-chunk 0 is the vertex count, its sub-chunk 1 has one chunk per vertex, and each
// vertex chunk has a sub-chunk 1 with the server entity: its own sub-chunk 0 is a u16 size and
// the M_SPAWN packet, whose first fields are the u16 message id and the section name.
//
// This header only walks that structure over a memory block and picks the spawn packets of one
// section. It never reads past the end of a chunk: a block that is shorter than a chunk header
// says, of another version, or that belongs to another graph gives false and a reason. It uses
// only the C and C++ standard library, so a standalone test can feed it cut copies.
#pragma once

#include <stddef.h>
#include <vector>

namespace xr_spawn {

struct SSpawnPacket
{
	const unsigned char*	data;	// the M_SPAWN packet, starting with the u16 message id
	unsigned				size;	// in bytes, at most the limit given to ScanSpawnFile
};

namespace spawn_file {

const unsigned kCompressMark	= 0x80000000u;
const unsigned kHeaderSize		= 4 + 16 + 16 + 4 + 4;

struct SBlock
{
	const unsigned char*	data;
	size_t					size;
};

inline unsigned read_u32(const unsigned char* p)
{
	return unsigned(p[0]) | (unsigned(p[1]) << 8) | (unsigned(p[2]) << 16) | (unsigned(p[3]) << 24);
}

inline unsigned read_u16(const unsigned char* p)
{
	return unsigned(p[0]) | (unsigned(p[1]) << 8);
}

// Walks the chunks of a block in order. Returns 1 with the next chunk, 0 at the clean end of the
// block and -1 when a chunk header or a chunk's data goes past the end of the block.
inline int next_chunk(const SBlock& block, size_t& pos, unsigned& id, SBlock& chunk)
{
	if (pos == block.size)
		return 0;
	if (block.size - pos < 8)
		return -1;
	id				= read_u32(block.data + pos);
	const unsigned n	= read_u32(block.data + pos + 4);
	if (n > block.size - pos - 8)
		return -1;
	chunk.data		= block.data + pos + 8;
	chunk.size		= n;
	pos				+= 8 + size_t(n);
	return 1;
}

// Finds the first chunk with an id. Returns 1 when found, 0 when absent, -1 when the block is
// cut or the chunk is compressed (the spawn file's chunks never are).
inline int find_chunk(const SBlock& block, unsigned wanted, SBlock& chunk)
{
	size_t			pos = 0;
	unsigned		id;
	for (;;) {
		const int	r = next_chunk(block, pos, id, chunk);
		if (r <= 0)
			return r;
		if ((id & ~kCompressMark) == wanted)
			return (id & kCompressMark) ? -1 : 1;
	}
}

// Writes "<before><number><after>" into reason (number omitted when negative), always terminated.
inline bool fail(char* reason, size_t reason_size, const char* before, long long number = -1, const char* after = "")
{
	if (!reason || !reason_size)
		return false;
	size_t			n = 0;
	for (const char* p = before; *p && n + 1 < reason_size; ++p)
		reason[n++] = *p;
	if (number >= 0) {
		char		digits[24];
		int			count = 0;
		do { digits[count++] = char('0' + number % 10); number /= 10; } while (number);
		while (count && n + 1 < reason_size)
			reason[n++] = digits[--count];
	}
	for (const char* p = after; *p && n + 1 < reason_size; ++p)
		reason[n++] = *p;
	reason[n]		= 0;
	return false;
}

inline bool same_bytes(const unsigned char* a, const unsigned char* b, size_t n)
{
	for (size_t i = 0; i < n; ++i)
		if (a[i] != b[i])
			return false;
	return true;
}

} // namespace spawn_file

// Scans a spawn file held in memory. The header's version must be expected_version, and when
// graph_guid is given (16 bytes) the header's graph GUID must equal it. Every spawn packet of the
// section wanted_section whose size is at most max_packet and whose message id is spawn_message
// is appended to out; the pointers point into the block. A packet of that section that is longer
// than max_packet is not appended but counted in *oversized when it is given. On failure out is left
// empty, false is returned and reason holds why.
inline bool ScanSpawnFile(const void* data, size_t size, unsigned expected_version, const unsigned char* graph_guid,
	unsigned spawn_message, const char* wanted_section, unsigned max_packet, std::vector<SSpawnPacket>& out,
	char* reason, size_t reason_size, unsigned* oversized = 0)
{
	using namespace spawn_file;
	out.clear();
	if (oversized)
		*oversized = 0;
	SBlock			file = { static_cast<const unsigned char*>(data), data ? size : 0 };
	SBlock			header, graph, count, vertices;

	int				r = find_chunk(file, 0, header);
	if (r <= 0)
		return fail(reason, reason_size, r < 0 ? "the header chunk is cut or compressed" : "the file has no header chunk");
	if (header.size < kHeaderSize)
		return fail(reason, reason_size, "the header chunk is shorter than a header");
	const unsigned	version = read_u32(header.data);
	if (version != expected_version)
		return fail(reason, reason_size, "the file has version ", version, ", other than the engine's");
	if (graph_guid && !same_bytes(header.data + 4 + 16, graph_guid, 16))
		return fail(reason, reason_size, "the file was built for another game graph");

	r				= find_chunk(file, 1, graph);
	if (r <= 0)
		return fail(reason, reason_size, r < 0 ? "the spawn graph chunk is cut or compressed" : "the file has no spawn graph chunk");
	if (find_chunk(graph, 0, count) <= 0 || count.size < 4)
		return fail(reason, reason_size, "the spawn graph has no vertex count");
	const unsigned	expected_vertices = read_u32(count.data);
	if (find_chunk(graph, 1, vertices) <= 0)
		return fail(reason, reason_size, "the spawn graph has no vertex chunk");

	size_t			wanted_length = 0;
	while (wanted_section[wanted_length])
		++wanted_length;
	size_t			pos = 0;
	unsigned		id, vertex_count = 0;
	SBlock			vertex, wrapper, spawn;
	for (;;) {
		r			= next_chunk(vertices, pos, id, vertex);
		if (r == 0)
			break;
		if (r < 0) {
			out.clear();
			return fail(reason, reason_size, "the spawn graph is cut at vertex ", vertex_count);
		}
		++vertex_count;
		if (find_chunk(vertex, 1, wrapper) <= 0 || find_chunk(wrapper, 0, spawn) <= 0 || spawn.size < 2) {
			out.clear();
			return fail(reason, reason_size, "vertex ", vertex_count - 1, " has no spawn packet");
		}
		const unsigned	packet_size = read_u16(spawn.data);
		if (packet_size > spawn.size - 2) {
			out.clear();
			return fail(reason, reason_size, "the spawn packet of vertex ", vertex_count - 1, " is longer than its chunk");
		}
		const unsigned char*	packet = spawn.data + 2;
		// The section name starts after the u16 message id and must end inside the packet.
		if (packet_size < 2 || read_u16(packet) != spawn_message)
			continue;
		const unsigned char*	name = packet + 2;
		const size_t			room = packet_size - 2;
		if (room < wanted_length + 1 || !same_bytes(name, (const unsigned char*)wanted_section, wanted_length) || name[wanted_length] != 0)
			continue;
		if (packet_size > max_packet) {
			if (oversized)
				++*oversized;
			continue;
		}
		SSpawnPacket	p = { packet, packet_size };
		out.push_back	(p);
	}
	if (vertex_count != expected_vertices) {
		out.clear();
		return fail(reason, reason_size, "the spawn graph's vertex count does not match its vertices, which are ", vertex_count);
	}
	return true;
}

// Checks an M_SPAWN packet against the layout CSE_Abstract::Spawn_Read reads at spawn versions from 112
// on (this game writes 118), before the engine's reader sees it: that reader trusts the sizes in the
// packet (it copies client_data_size bytes without a bound and asserts on a state size of 2 or less).
// The fields in order: u16 message id, the section and the object's name (zero ended, the name at most
// max_name bytes with its zero), u8 game id, u8 RP, two vectors of 12 bytes, u16 respawn time, id,
// parent, phantom and flags; the flags must carry version_flag and the u16 version must be
// spawn_version; then u16 script version, u16 client data size and that many bytes, u16 spawn id, and
// the u16 state size, which counts itself, more than 2 and within the packet. False with a reason when
// a field or a declared size does not lie inside the packet.
inline bool CheckSpawnPacketLayout(const unsigned char* data, unsigned size, unsigned version_flag, unsigned spawn_version,
	unsigned max_name, char* reason, size_t reason_size)
{
	using namespace spawn_file;
	if (spawn_version < 112)
		return fail(reason, reason_size, "spawn version ", spawn_version, " is older than the layout this check knows");
	if (!data || size < 2)
		return fail(reason, reason_size, "the packet is shorter than its message id");
	unsigned		pos = 2;
	for (int s = 0; s < 2; ++s) {
		unsigned	n = 0;
		while (pos + n < size && data[pos + n])
			++n;
		if (pos + n >= size)
			return fail(reason, reason_size, s ? "the object's name does not end inside the packet" : "the section does not end inside the packet");
		if (s == 1 && n + 1 > max_name)
			return fail(reason, reason_size, "the object's name is longer than ", max_name, " bytes");
		pos			+= n + 1;
	}
	const unsigned	fixed = 1 + 1 + 12 + 12 + 2 * 5;
	if (size - pos < fixed)
		return fail(reason, reason_size, "the object's fixed fields are cut");
	const unsigned	flags = read_u16(data + pos + fixed - 2);
	pos				+= fixed;
	if (!(flags & version_flag))
		return fail(reason, reason_size, "the packet carries no spawn version");
	if (size - pos < 2)
		return fail(reason, reason_size, "the packet is cut at its spawn version");
	const unsigned	version = read_u16(data + pos);
	pos				+= 2;
	if (version != spawn_version)
		return fail(reason, reason_size, "the packet has spawn version ", version, ", other than the engine's");
	if (size - pos < 2 + 2)
		return fail(reason, reason_size, "the packet is cut at its client data");
	const unsigned	client = read_u16(data + pos + 2);
	pos				+= 2 + 2;
	if (client > size - pos)
		return fail(reason, reason_size, "the client data of ", client, " bytes is longer than the packet");
	pos				+= client;
	if (size - pos < 2 + 2)
		return fail(reason, reason_size, "the packet is cut at its state size");
	const unsigned	state = read_u16(data + pos + 2);
	pos				+= 2 + 2;
	if (state <= 2)
		return fail(reason, reason_size, "the state size ", state, " holds no state");
	if (state - 2 > size - pos)
		return fail(reason, reason_size, "the state of ", state, " bytes is longer than the packet");
	return true;
}

} // namespace xr_spawn
