// ThinkKiraGAT – Track-Aufzeichnung im internen Flash (der GAT562 hat keinen externen Speicher-Chip).
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <vector>

namespace ThinkKira
{

// 5 Plätze zu je 24 KB (bis 1535 Punkte), der älteste fällt weg, wenn alle belegt sind
struct TrackInfo {
    uint16_t id = 0;
    uint32_t start = 0;  // Unix-Zeit, 0 = unbekannt
    uint32_t points = 0;
    uint8_t slot = 0;
};
constexpr uint32_t TRACK_MAX_POINTS = 1535;
bool trackStorageOk();
const std::vector<TrackInfo> &trackList();   // nach id aufsteigend
int trackNew(uint32_t start);                // neue id oder -1
bool trackAppend(uint16_t id, int32_t lat, int32_t lon, uint32_t t); // false = voll oder Fehler
bool trackRead(uint16_t id, uint32_t idx, int32_t &lat, int32_t &lon, uint32_t &t);
bool trackDelete(uint16_t id);
void trackClearAll();
void trackFlush(); // gesammelte Punkte jetzt schreiben (beim Beenden der Aufzeichnung)

} // namespace ThinkKira
