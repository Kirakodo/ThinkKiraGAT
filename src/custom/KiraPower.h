// ThinkKiraGAT – Energieprofile wie ThinkKiraM5 (ohne WLAN): ein Profil stellt GPS, Position senden und Bluetooth ein.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace ThinkKira
{
enum PowerProfile : uint8_t { PROF_HIKE = 0, PROF_BASIC = 1, PROF_MSG = 2, PROF_SAVE = 3, PROF_AUTO = 4, PROF_COUNT = 5, PROF_CUSTOM = 0xFF };
const char *profileName(uint8_t p);
uint8_t currentProfile();     // PROF_CUSTOM, wenn die Einstellungen seitdem geändert wurden
bool applyProfile(uint8_t p); // speichert; true = Neustart nötig (Bluetooth geändert)
void noteActivity();          // Taste gedrückt (Automatik: GPS öfter beim Bedienen)
// Automatik wie ThinkKiraM5: lädt 30 s, Bedienen 2 min, Ruhe 5 min, Akku fast leer 30 min; sonst configuredMs
uint32_t autoGpsMs(uint32_t configuredMs);
const char *autoState();
} // namespace ThinkKira
