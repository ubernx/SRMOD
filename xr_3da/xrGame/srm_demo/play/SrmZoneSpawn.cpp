// Installed zone data for recordings whose camera effect track stayed neutral.
// Part of SrmGameUnitPlay.cpp. No server, level AI or live zone objects are needed.
#include "SrmActorPp.h"
#include "../../ai_space.h"
#include "../../game_graph.h"

namespace srmd { namespace play {

namespace zone_spawn {

static LPCSTR Setting(LPCSTR section, LPCSTR key)
{
	return pSettings->line_exist(section, key) ? pSettings->r_string(section, key) : nullptr;
}

static bool Profile(SZoneProfile& profile, LPCSTR section)
{
	LPCSTR file = Setting(section, "ppe_file");
	if (!file || xr_strcmp(file, "radiation.ppe") || !Setting(section, "radius_min") || !Setting(section, "radius_max"))
		return false;
	profile.inner = pSettings->r_float(section, "radius_min");
	profile.outer = pSettings->r_float(section, "radius_max");
	return BitsFinite(FloatBits(profile.inner)) && BitsFinite(FloatBits(profile.outer)) &&
		profile.inner >= 0.f && profile.outer > profile.inner;
}

// The graph belongs to the installation. Do not initialize AI from the demo or rely on
// the graph's current level, which a demo level never sets.
static const CGameGraph* Graph()
{
	return g_ai_space ? g_ai_space->get_game_graph() : nullptr;
}

static void ReadZones(IReader& reader, SZoneProfile& profile, LPCSTR prefix, LPCSTR section, const CGameGraph* graph)
{
	if (!Profile(profile, section)) return;
	const size_t length = strlen(prefix);
	const unsigned char* guid = graph ? reinterpret_cast<const unsigned char*>(&graph->header().guid()) : nullptr;
	std::vector<xr_spawn::SSpawnPacket> found;
	for (CInifile::Sect* entry : pSettings->sections()) {
		const char* name = *entry->Name;
		if (!name || strncmp(name, prefix, length) || (name[length] && name[length] != '_')) continue;
		LPCSTR pp = Setting(name, "postprocess");
		if (!pp || xr_strcmp(pp, section)) continue;
		if (!xr_spawn::ScanSpawnFile(reader.pointer(), reader.length(), file_version, guid, message, name,
			max_packet, found, nullptr, 0)) {
			profile.zones.clear();
			return;
		}
		for (const xr_spawn::SSpawnPacket& packet : found) {
			SZoneSpawn zone;
			if (graph) {
				unsigned vertex;
				if (!ReadRadiationPacket(packet, zone, vertex) || !graph->valid_vertex_id(vertex)) continue;
				zone.level = graph->vertex(vertex)->level_id();
			}
			else if (!ReadPacket(packet, zone)) continue;
			profile.zones.push_back(zone);
		}
	}
}

} // namespace zone_spawn

void CActorPp::PrepareZones()
{
	if (m_checked_zone) return;
	m_checked_zone = true;
	if (!pSettings || !FS.path_exist("$game_spawn$") || !FS.exist("$game_anims$", "radiation.ppe")) return;
	string_path path;
	if (!FS.exist(path, "$game_spawn$", "all", ".spawn")) return;
	IReader* reader = FS.r_open(path);
	if (!reader) return;
	if (reader->length() <= (64u << 20)) {
		zone_spawn::ReadZones(*reader, m_springboards, "zone_mosquito_bald", "mosquito_bald", nullptr);
		m_springboards.range2 = SpringboardRange2(m_springboards.zones, m_springboards.outer);
		if (const CGameGraph* graph = zone_spawn::Graph())
			zone_spawn::ReadZones(*reader, m_radiation, "zone_radioactive", "postprocess_rad", graph);
	}
	FS.r_close(reader);
	if (!m_springboards.zones.empty() || !m_radiation.zones.empty())
		m_zone = xr_new<CAnimator>("radiation.ppe");
}

void CActorPp::SetLevel(LPCSTR level)
{
	m_zone_level = UINT32_MAX;
	const CGameGraph* graph = zone_spawn::Graph();
	if (!level || !graph) return;
	for (const auto& entry : graph->header().levels()) {
		if (!_stricmp(*entry.second.name(), level)) {
			m_zone_level = entry.second.id();
			break;
		}
	}
}

}} // namespace srmd::play
