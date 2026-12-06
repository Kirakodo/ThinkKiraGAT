// ThinkKira – Energiesparprofile. Ein Profil stellt die passenden Meshtastic-Einstellungen
// (GPS, Position senden, Bluetooth, Light-Sleep) zusammen; danach startet das Gerät neu.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef THINKKIRA
#include <stdint.h>

namespace ThinkKira
{
// Nummern bleiben fest (gespeichert, Konfigurator); Anzeige-Reihenfolge siehe PROFILE_ORDER
enum PowerProfile : uint8_t { PROF_HIKE = 0, PROF_BASIC = 1, PROF_SAVE = 2, PROF_AUTO = 3, PROF_MSG = 4, PROF_TOUR = 5, PROF_COUNT = 6, PROF_CUSTOM = 0xFF };
extern const uint8_t PROFILE_ORDER[PROF_COUNT];

const char *profileName(uint8_t p);  // "Wandern", "Basis", "Maximal sparen", "Eigene Einstellungen"
const char *profileShort(uint8_t p); // eine Zeile: was das Profil macht
uint8_t currentProfile();            // gespeichertes Profil, PROF_CUSTOM wenn die Einstellungen seitdem geändert wurden
bool applyProfile(uint8_t p);        // speichert; true = Neustart nötig
bool profileBluetooth();             // gespeichertes Profil will Bluetooth (eigene Einstellungen: ja)
void autoProfileDefault();           // einmalig: Automatik als Standard (nicht bei Maximal sparen / eigenen Einstellungen)
uint32_t gpsRestMs(uint8_t r);      // Automatik: GPS-Takt in Ruhe je Einstellung gpsRest
const char *gpsRestName(uint8_t r); // „alle 5 min“ …
const char *autoState();             // Automatik: was gerade gilt, z. B. "Kompass/Navigation: GPS alle 2 s"
void batteryTick();                  // regelmäßig aus der Oberfläche: Akku-Anzeige und Verbrauch weiterrechnen
int batteryRate10();                 // Verbrauch in 0,1 %/h (ab 15 min nach Abstecken, Wert nach 1 h), -1 = noch unbekannt
int batteryPercent();                // Akku für die Anzeige: oben gestreckt, am USB nach Ladeende 100 %; -1 = kein Akku
inline uint8_t batteryShown() { int p = batteryPercent(); return p < 0 ? 0 : (uint8_t)p; } // wie getBatteryChargePercent(), aber Anzeige-Wert
} // namespace ThinkKira
#endif
