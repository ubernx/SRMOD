// Standalone test of the spawn file walker of the editor's arrival points (plan 3, Task 4):
// xrGame/SpawnFile.h. A synthetic spawn file is scanned whole, cut at every length, and
// changed in its version, graph GUID, counts and sizes. Every cut copy lives in a heap block of
// exactly its size, so a read past the end is caught by the address sanitizer when the test is
// built with /fsanitize=address.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "../xrGame/SpawnFile.h"

static int g_fail = 0;

#define CHECK(x) do { if (!(x)) { printf("  FAIL line %d: %s\n", __LINE__, #x); ++g_fail; } } while (0)

typedef std::vector<unsigned char> Bytes;

static const unsigned kVersion = 8;
static const unsigned kSpawn = 1;
static const unsigned kLimit = 8192;

static void put_u32(Bytes& b, unsigned v) { for (int i = 0; i < 4; ++i) b.push_back((unsigned char)(v >> (8 * i))); }
static void put_u16(Bytes& b, unsigned v) { b.push_back((unsigned char)v); b.push_back((unsigned char)(v >> 8)); }
static void put(Bytes& b, const Bytes& more) { b.insert(b.end(), more.begin(), more.end()); }

static Bytes chunk(unsigned id, const Bytes& data)
{
	Bytes b;
	put_u32(b, id);
	put_u32(b, (unsigned)data.size());
	put(b, data);
	return b;
}

static Bytes packet(unsigned message, const char* section, const char* payload)
{
	Bytes b;
	put_u16(b, message);
	b.insert(b.end(), section, section + strlen(section) + 1);
	b.insert(b.end(), payload, payload + strlen(payload));
	return b;
}

// One vertex: sub-chunk 0 the u16 vertex id, sub-chunk 1 the entity (spawn and update packets).
static Bytes vertex(unsigned index, const Bytes& spawn, int declared_size = -1)
{
	Bytes id, spawn_chunk, update_chunk, entity, v;
	put_u16(id, index);
	put_u16(spawn_chunk, declared_size < 0 ? (unsigned)spawn.size() : (unsigned)declared_size);
	put(spawn_chunk, spawn);
	put_u16(update_chunk, 2);
	put_u16(update_chunk, 0);
	put(entity, chunk(0, spawn_chunk));
	put(entity, chunk(1, update_chunk));
	put(v, chunk(0, id));
	put(v, chunk(1, entity));
	return chunk(index, v);
}

struct SFile
{
	unsigned version;
	unsigned char graph[16];
	unsigned declared_vertices;
	unsigned header_id;
	int big_size;		// declared size of the third packet, or -1
	SFile() : version(kVersion), declared_vertices(4), header_id(0), big_size(-1) { memset(graph, 7, 16); }
};

static Bytes build(const SFile& f, size_t& graph_end)
{
	Bytes header, count, vertices, graph, file, tail;
	put_u32(header, f.version);
	for (int i = 0; i < 16; ++i) header.push_back(1);
	header.insert(header.end(), f.graph, f.graph + 16);
	put_u32(header, 4);
	put_u32(header, 2);
	put_u32(count, f.declared_vertices);
	put(vertices, vertex(0, packet(kSpawn, "level_changer", "AAAA")));
	put(vertices, vertex(1, packet(kSpawn, "stalker", "BBBB")));
	put(vertices, vertex(2, packet(kSpawn, "level_changer", "CCCCCC"), f.big_size));
	put(vertices, vertex(3, packet(0, "level_changer", "DD")));
	put(graph, chunk(0, count));
	put(graph, chunk(1, vertices));
	put(graph, chunk(2, Bytes(12, 0)));
	put(file, chunk(f.header_id, header));
	put(file, chunk(1, graph));
	graph_end = file.size();
	put(tail, Bytes(20, 5));
	put(file, chunk(2, tail));
	put(file, chunk(3, tail));
	return file;
}

// Scans a copy of the first n bytes held in a heap block of exactly n bytes.
static bool scan(const Bytes& file, size_t n, std::vector<xr_spawn::SSpawnPacket>& out, char* reason, const unsigned char* guid)
{
	unsigned char* block = (unsigned char*)malloc(n ? n : 1);
	if (n) memcpy(block, &file[0], n);
	const bool ok = xr_spawn::ScanSpawnFile(block, n, kVersion, guid, kSpawn, "level_changer", kLimit, out, reason, 256);
	// The packets point into the block; check their content before it is freed.
	for (size_t i = 0; i < out.size(); ++i)
		CHECK(out[i].data >= block && out[i].data + out[i].size <= block + n);
	free(block);
	return ok;
}

static void test_whole_file()
{
	SFile f;
	size_t end;
	Bytes file = build(f, end);
	std::vector<xr_spawn::SSpawnPacket> out;
	char reason[256] = "";
	unsigned char* block = (unsigned char*)malloc(file.size());
	memcpy(block, &file[0], file.size());
	CHECK(xr_spawn::ScanSpawnFile(block, file.size(), kVersion, f.graph, kSpawn, "level_changer", kLimit, out, reason, sizeof(reason)));
	CHECK(out.size() == 2);
	if (out.size() == 2) {
		CHECK(out[0].size == 2 + 14 + 4 && !memcmp(out[0].data + 16, "AAAA", 4));
		CHECK(out[1].size == 2 + 14 + 6 && !memcmp(out[1].data + 16, "CCCCCC", 6));
	}
	free(block);
	printf("%s: whole file\n", g_fail ? "FAIL" : "ok");
}

static void test_every_cut()
{
	SFile f;
	size_t end;
	Bytes file = build(f, end);
	int before = g_fail;
	for (size_t n = 0; n < file.size(); ++n) {
		std::vector<xr_spawn::SSpawnPacket> out;
		char reason[256] = "";
		const bool ok = scan(file, n, out, reason, f.graph);
		if (n < end) {
			CHECK(!ok && out.empty() && reason[0]);
		} else {
			CHECK(ok && out.size() == 2);
		}
	}
	printf("%s: every cut (%u lengths)\n", g_fail != before ? "FAIL" : "ok", (unsigned)file.size());
}

static void expect_failure(const SFile& f, const unsigned char* guid, const char* words, const char* what)
{
	size_t end;
	Bytes file = build(f, end);
	std::vector<xr_spawn::SSpawnPacket> out;
	char reason[256] = "";
	const bool ok = scan(file, file.size(), out, reason, guid);
	const bool good = !ok && out.empty() && strstr(reason, words);
	if (!good) printf("  FAIL %s: ok=%d reason='%s'\n", what, ok ? 1 : 0, reason);
	g_fail += good ? 0 : 1;
	printf("%s: %s\n", good ? "ok" : "FAIL", what);
}

static void test_bad_files()
{
	SFile f;
	f.version = 7;
	expect_failure(f, f.graph, "version 7", "another version");

	SFile g;
	unsigned char other[16];
	memset(other, 9, 16);
	expect_failure(g, other, "another game graph", "another graph");

	SFile c;
	c.declared_vertices = 5;
	expect_failure(c, c.graph, "vertex count does not match", "vertex count differs");

	SFile z;
	z.header_id = 0x80000000u;
	expect_failure(z, z.graph, "header", "compressed header");

	SFile s;
	s.big_size = 60000;
	expect_failure(s, s.graph, "longer than its chunk", "packet longer than its chunk");

	std::vector<xr_spawn::SSpawnPacket> out;
	char reason[256] = "";
	CHECK(!xr_spawn::ScanSpawnFile(0, 0, kVersion, 0, kSpawn, "level_changer", kLimit, out, reason, sizeof(reason)) && reason[0]);
}

// A file built from a given header and vertex chunk content (the inner paths of ScanSpawnFile).
static Bytes assemble(const Bytes& header, unsigned declared_vertices, const Bytes& vertices)
{
	Bytes count, graph, file;
	put_u32(count, declared_vertices);
	put(graph, chunk(0, count));
	put(graph, chunk(1, vertices));
	put(file, chunk(0, header));
	put(file, chunk(1, graph));
	return file;
}

static Bytes good_header(size_t size, const unsigned char* graph)
{
	Bytes header;
	put_u32(header, kVersion);
	for (int i = 0; i < 16; ++i) header.push_back(1);
	header.insert(header.end(), graph, graph + 16);
	put_u32(header, 4);
	put_u32(header, 2);
	header.resize(size, 0);
	return header;
}

static void expect_scan(const Bytes& file, const unsigned char* graph, bool want_ok, size_t want_packets, const char* words, const char* what)
{
	std::vector<xr_spawn::SSpawnPacket> out;
	char reason[256] = "";
	const bool ok = scan(file, file.size(), out, reason, graph);
	const bool good = ok == want_ok && out.size() == want_packets && (!words || strstr(reason, words));
	if (!good) printf("  FAIL %s: ok=%d packets=%u reason='%s'\n", what, ok ? 1 : 0, (unsigned)out.size(), reason);
	g_fail += good ? 0 : 1;
	printf("%s: %s\n", good ? "ok" : "FAIL", what);
}

static void test_inner_paths()
{
	SFile f;
	const Bytes header = good_header(44, f.graph);
	const Bytes good = vertex(0, packet(kSpawn, "level_changer", "AAAA"));

	// A vertex chunk whose size runs past the vertices chunk.
	Bytes long_vertex = good;
	const unsigned raised = (unsigned)(long_vertex.size() - 8 + 100);
	for (int i = 0; i < 4; ++i) long_vertex[4 + i] = (unsigned char)(raised >> (8 * i));
	expect_scan(assemble(header, 1, long_vertex), f.graph, false, 0, "cut at vertex 0", "a vertex chunk longer than the vertices chunk");

	// A vertex without its entity sub-chunk 1.
	Bytes id, bare;
	put_u16(id, 1);
	put(bare, chunk(0, id));
	Bytes no_entity = good;
	put(no_entity, chunk(1, bare));
	expect_scan(assemble(header, 2, no_entity), f.graph, false, 0, "vertex 1 has no spawn packet", "a vertex without its entity");

	// A header chunk of 40 bytes.
	expect_scan(assemble(good_header(40, f.graph), 1, good), f.graph, false, 0, "shorter than a header", "a header of 40 bytes");

	// A packet shorter than 2 bytes and a section name without its zero at the packet end are skipped.
	Bytes tiny(1, (unsigned char)kSpawn);
	Bytes cut_name;
	put_u16(cut_name, kSpawn);
	const char* name = "level_changer";
	cut_name.insert(cut_name.end(), name, name + strlen(name));
	Bytes skipped = good;
	put(skipped, vertex(1, tiny));
	put(skipped, vertex(2, cut_name));
	expect_scan(assemble(header, 3, skipped), f.graph, true, 1, 0, "a packet of 1 byte and a name without its zero are skipped");
}

static void test_limit()
{
	SFile f;
	size_t end;
	Bytes file = build(f, end);
	std::vector<xr_spawn::SSpawnPacket> out;
	char reason[256] = "";
	CHECK(xr_spawn::ScanSpawnFile(&file[0], file.size(), kVersion, 0, kSpawn, "level_changer", 21, out, reason, sizeof(reason)));
	CHECK(out.size() == 1);
	printf("%s: packets over the limit are skipped\n", g_fail ? "FAIL" : "ok");
}

// A level changer's M_SPAWN packet as CSE_Abstract::Spawn_Read reads it at spawn version 118 (Task 21,
// finding F1-M23): the layout check refuses every packet whose fields or declared sizes do not lie inside it.
static Bytes changer_packet(unsigned flags, unsigned version, unsigned client_size, unsigned client_bytes, unsigned state_size, unsigned state_bytes, size_t name_length = 4)
{
	Bytes b;
	put_u16(b, 1);
	const char* section = "level_changer";
	b.insert(b.end(), section, section + strlen(section) + 1);
	b.insert(b.end(), name_length, (unsigned char)'n');
	b.push_back(0);
	b.push_back(0);                          // game id
	b.push_back(0);                          // RP
	b.insert(b.end(), 24, (unsigned char)0); // position, angles
	for (int i = 0; i < 4; ++i)
		put_u16(b, 0);                       // respawn time, id, parent, phantom
	put_u16(b, flags);
	put_u16(b, version);
	put_u16(b, 0);                           // script version
	put_u16(b, client_size);
	b.insert(b.end(), client_bytes, (unsigned char)7);
	put_u16(b, 0);                           // spawn id
	put_u16(b, state_size);
	b.insert(b.end(), state_bytes, (unsigned char)9);
	return b;
}

static bool layout(const Bytes& p, size_t n, char* reason)
{
	// The copy lives in a heap block of exactly n bytes: a read past it is caught by the address sanitizer.
	unsigned char* block = (unsigned char*)malloc(n ? n : 1);
	if (n)
		memcpy(block, &p[0], n);
	const bool ok = xr_spawn::CheckSpawnPacketLayout(block, (unsigned)n, 32, 118, 256, reason, 256);
	free(block);
	return ok;
}

static void test_packet_layout()
{
	char reason[256] = "";
	const Bytes good = changer_packet(32, 118, 3, 3, 10, 8);
	CHECK(layout(good, good.size(), reason));
	int cut_accepted = 0;
	for (size_t n = 0; n < good.size(); ++n)
		if (layout(good, n, reason))
			++cut_accepted;
	CHECK(cut_accepted == 0);
	Bytes p = changer_packet(32, 118, 0xFFFF, 3, 10, 8);
	CHECK(!layout(p, p.size(), reason) && strstr(reason, "client data"));
	p = changer_packet(32, 118, 3, 3, 2, 0);
	CHECK(!layout(p, p.size(), reason) && strstr(reason, "state"));
	p = changer_packet(32, 118, 3, 3, 0xFFFF, 8);
	CHECK(!layout(p, p.size(), reason) && strstr(reason, "state"));
	p = changer_packet(32, 117, 3, 3, 10, 8);
	CHECK(!layout(p, p.size(), reason) && strstr(reason, "version"));
	p = changer_packet(0, 118, 3, 3, 10, 8);
	CHECK(!layout(p, p.size(), reason) && strstr(reason, "version"));
	p = changer_packet(32, 118, 3, 3, 10, 8, 300);
	CHECK(!layout(p, p.size(), reason) && strstr(reason, "name"));
	CHECK(!xr_spawn::CheckSpawnPacketLayout(&good[0], (unsigned)good.size(), 32, 93, 256, reason, sizeof(reason)));
	printf("%s: a level changer's packet is checked before the engine reads it\n", g_fail ? "FAIL" : "ok");
}

int main()
{
	test_whole_file();
	test_every_cut();
	test_bad_files();
	test_inner_paths();
	test_limit();
	test_packet_layout();
	if (g_fail) {
		printf("%d failed\n", g_fail);
		return 1;
	}
	printf("all ok\n");
	return 0;
}
