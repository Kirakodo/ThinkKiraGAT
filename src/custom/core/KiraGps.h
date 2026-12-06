// ThinkKira – GPS vorübergehend schnell (alle 2 s, bleibt an) für Navigation, Kompass, Karte und Track.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef THINKKIRA
#include <stdint.h>

namespace ThinkKira
{
constexpr uint32_t GPS_FAST_MS = 2000;
constexpr uint32_t GPS_URGENT_MS = 5 * 1000;         // Takt bis hierhin (Navigation, Kompass, Karte, SOS): nach erfolgloser Suche sofort weitersuchen (bis 0.8.19: 60 s – Tour suchte drinnen pausenlos)
constexpr uint32_t GPS_SEARCH_MAX_MS = 5 * 60 * 1000;  // eine Suche ohne Fix höchstens so lange (drinnen sonst bis 30 min)
constexpr uint32_t GPS_SEARCH_RETRY_MS = 2 * 60 * 1000; // nach erfolgloser Suche: nächste Suche höchstens so lange
constexpr uint32_t GPS_RETRY_MAX_MS = 10 * 60 * 1000; // sonst höchstens so lange Pause nach erfolgloser Suche
bool gpsSearching();                                 // GPS-Empfänger ist gerade wach (sucht oder hält den Fix)
uint32_t gpsNextSearchMs();                          // ms bis zur nächsten Suche (wenn er schläft)
void gpsFastFor(uint32_t ms); // z. B. solange eine Seite mit Richtung/Tempo zu sehen ist
bool gpsFast();
bool gpsTrackOnly(); // nur Track aktiv: GPS_TRACK_MS statt GPS_FAST_MS
constexpr uint32_t GPS_TRACK_MS = 10 * 1000;
uint32_t gpsIntervalMs(uint32_t configuredMs); // GPS-Takt: schnell, Automatik-Profil oder eingestellt
void noteActivity();                          // Tastendruck (für Automatik)
} // namespace ThinkKira
#endif
