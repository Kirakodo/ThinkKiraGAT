// ThinkKiraGAT – Energieprofile wie ThinkKiraM5 (ohne WLAN): ein Profil stellt GPS, Position senden und Bluetooth ein.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace ThinkKira
{
enum PowerProfile : uint8_t { PROF_HIKE = 0, PROF_BASIC = 1, PROF_MSG = 2, PROF_SAVE = 3, PROF_COUNT = 4, PROF_CUSTOM = 0xFF };
const char *profileName(uint8_t p);
uint8_t currentProfile();     // PROF_CUSTOM, wenn die Einstellungen seitdem geändert wurden
bool applyProfile(uint8_t p); // speichert; true = Neustart nötig (Bluetooth geändert)
} // namespace ThinkKira
