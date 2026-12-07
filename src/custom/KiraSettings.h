// ThinkKira GAT – eigene Einstellungen (LittleFS /kira/settings.txt, Zeilen "schluessel=wert"), Aufbau wie ThinkKiraM5.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ThinkKira
{

enum RadioMode : uint8_t { RADIO_MESHTASTIC = 0, RADIO_KIRA = 1 };

// Sync-Words wie ThinkKiraM5: Meshtastic 0x2B, Kira-Funk 0x24 (so funken GAT und M5 im Kira-Funk zusammen)
constexpr uint8_t SYNC_MESHTASTIC = 0x2b;
constexpr uint8_t SYNC_KIRA = 0x24;

enum SosKey : uint8_t { SOS_KEY_OFF = 0, SOS_KEY_HASH = 1, SOS_KEY_STAR = 2, SOS_KEY_ZERO = 3 };

struct Settings {
    RadioMode radioMode = RADIO_KIRA; // Vorgabe wie M5: Kira-Funk
    uint8_t lang = 0;                 // 0 Deutsch, 1 Englisch
    uint8_t lightOff = 1;             // Anzeige aus nach: 0 15 s, 1 30 s, 2 1 min, 3 5 min, 4 nie
    uint8_t beep = 1;                 // Tastenton / Nachrichtenton
    char replies[170] = "OK;Ja;Nein;Bin unterwegs;Komme gleich;Alles gut;Wo bist du?;Brauche Hilfe";
    // SOS (Text wie bei ThinkKiraM5, damit sich die Geräte gegenseitig erkennen)
    uint8_t sosKey = SOS_KEY_HASH; // Taste lang drücken = SOS (mit 5 s Countdown)
    char sosText[48] = "SOS! Notfall";
    uint8_t leds = 1; // blaue LED: Nachricht, SOS, Wecker
    uint8_t profile = 0xFF; // Energieprofil, 0xFF = eigene Einstellungen
    // Wecker
    uint8_t alarmOn = 0, alarmH = 7, alarmM = 0;
    uint8_t alarmDays = 0x1F; // Bit 0 Mo … Bit 6 So, 0 = einmalig
};

Settings &settings(); // lädt beim ersten Aufruf
bool saveSettings();
void settingsText(char *out, size_t n);           // alle Einstellungen als "schluessel=wert"-Zeilen
bool setSetting(const char *key, const char *val); // false = unbekannt (ohne Speichern)
bool setReplies(const char *replies);
uint32_t lightOffMs(); // 0 = nie
const char *radioModeName(RadioMode m);
uint8_t radioSyncWord(); // Hook in RadioLibInterface.h
void setLang(bool english); // auch vom Loader (AdminModule, store_ui_config version 7777)

} // namespace ThinkKira
