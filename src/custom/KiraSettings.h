// ThinkKira GAT – eigene Einstellungen (LittleFS /kira/settings.txt, Zeilen "schluessel=wert"), Aufbau wie ThinkKiraM5.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace ThinkKira
{

enum RadioMode : uint8_t { RADIO_MESHTASTIC = 0, RADIO_KIRA = 1 };

// Sync-Words wie ThinkKiraM5: Meshtastic 0x2B, Kira-Funk 0x24 (so funken GAT und M5 im Kira-Funk zusammen)
constexpr uint8_t SYNC_MESHTASTIC = 0x2b;
constexpr uint8_t SYNC_KIRA = 0x24;

struct Settings {
    RadioMode radioMode = RADIO_KIRA; // Vorgabe wie M5: Kira-Funk
    uint8_t lang = 0;                 // 0 Deutsch, 1 Englisch
    uint8_t lightOff = 1;             // Anzeige aus nach: 0 15 s, 1 30 s, 2 1 min, 3 5 min, 4 nie
    uint8_t beep = 1;                 // Tastenton / Nachrichtenton
    char replies[170] = "OK;Ja;Nein;Bin unterwegs;Komme gleich;Alles gut;Wo bist du?;Brauche Hilfe";
};

Settings &settings(); // lädt beim ersten Aufruf
bool saveSettings();
bool setReplies(const char *replies);
uint32_t lightOffMs(); // 0 = nie
const char *radioModeName(RadioMode m);
uint8_t radioSyncWord(); // Hook in RadioLibInterface.h
void setLang(bool english); // auch vom Loader (AdminModule, store_ui_config version 7777)

} // namespace ThinkKira
