#pragma once

// The zones eqgame knows by id: EQWorldData::EQWorldData (@005223c6) adds each one
// (EQWorldData::AddZone, the first of an id kept) with its long name and an eqstr id.

#include <cstdint>
#include <string>

class EqStr;

// EQWorldData::GetFullZoneName (@00523e49): the eqstr string when the table has it, else the
// built-in long name; "Unknown Zone" for an id it doesn't know. `strings` may be null.
std::string FullZoneName(uint32_t zone_id, const EqStr *strings);

// EQWorldData::GetZoneNameFromIndex (@00523f73): a zone's short name ("qeynos"); empty for an id
// it doesn't know.
std::string ShortZoneName(uint32_t zone_id);

// EQWorldData::GetIndexFromZoneName (@00523fa4): the id of the zone with this short name, case
// aside; 0 for none.
uint32_t ZoneIdFromShortName(const std::string &short_name);

// EQWorldData::ExpansionZone (@00523ec1): the expansion AddZone gives a zone (0 the original world,
// 1 Kunark, 2 Velious, 3 Luclin, 4 the Planes of Power); 0 for an id it doesn't know.
int ZoneExpansion(uint32_t zone_id);

// EQWorldData::IsNoAirZone (@00523f31, IsSpecialZone's flag 0x4000): AddZone gives it to The Grey
// (171) alone.
bool NoAirZone(uint32_t zone_id);

// EQWorldData::IsNoBindZone (@00523f23, IsSpecialZone's flag 0x20): AddZone gives it to The Grey
// (171), the Plane of Nightmare (204), the Plane of Innovation (206) and Lair of Terris Thule (221).
bool NoBindZone(uint32_t zone_id);

// EQWorldData::IsNewbieZone (@00523f15, IsSpecialZone's flag 2): the cities, their newbie yards
// and the zones next to them that AddZone marks so.
bool NewbieZone(uint32_t zone_id);

// EQWorldData::GetMinLevel (@00523f42): AddZone's last argument for a zone with flag 0x100000 (the
// planes, Plane of Tranquility and the Planes of Power: 46; the Plane of Time's two: 65), else 0.
int ZoneMinLevel(uint32_t zone_id);
