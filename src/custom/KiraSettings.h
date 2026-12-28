// ThinkKira GAT – eigene Einstellungen (LittleFS /kira/settings.txt, Zeilen "schluessel=wert").
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ThinkKira
{

enum RadioMode : uint8_t { RADIO_MESHTASTIC = 0, RADIO_KIRA = 1 };

// Sync-Words: Meshtastic 0x2B, Kira-Funk 0x24
constexpr uint8_t SYNC_MESHTASTIC = 0x2b;
constexpr uint8_t SYNC_KIRA = 0x24;

enum SosKey : uint8_t { SOS_KEY_OFF = 0, SOS_KEY_HASH = 1, SOS_KEY_STAR = 2, SOS_KEY_ZERO = 3 };

// Bits wie in ThinkKiraM5 und ThinkKiraSX (KiraLed.h)
enum LedEvent : uint8_t { LED_MSG = 1, LED_ARRIVE = 2, LED_SOS = 4, LED_FIX = 8, LED_TRACK = 16, LED_LOWBAT = 32 };
constexpr uint8_t LIGHT_OFF_COUNT = 7;

struct Settings {
    uint16_t mqttMask = 0x1ff; // MQTT: was gesendet und geholt wird (KiraMqtt.h), Vorgabe alles
    RadioMode radioMode = RADIO_KIRA; // Vorgabe: Kira-Funk
    uint8_t lang = 0;                 // 0 Deutsch, 1 Englisch
    uint8_t lightOff = 1;             // Anzeige aus nach: 0 15 s, 1 30 s, 2 1 min, 3 5 min, 4 nie, 5 2 min, 6 10 min
    uint8_t beep = 1;                 // Tastenton / Nachrichtenton
    char replies[170] = "OK;Ja;Nein;Bin unterwegs;Komme gleich;Alles gut;Wo bist du?;Brauche Hilfe";
    // SOS (fester Text, damit sich Kira-Geräte gegenseitig erkennen)
    uint8_t sosKey = SOS_KEY_HASH; // Taste lang drücken = SOS
    uint8_t sosDelay = 5;          // Countdown in s (0–30)
    uint16_t sosRepeat = 30;       // Wiederholung in s (30–3600)
    uint8_t sosChannel = 0;        // Kanal 0–7
    char sosText[48] = "SOS! Notfall";
    uint8_t leds = 1; // blaue LED (Hauptschalter), Wecker und „Gerät suchen“ blinken immer mit
    uint8_t ledMask = LED_MSG | LED_SOS; // wann die LED blinkt
    uint8_t profile = 0xFF; // Energieprofil, 0xFF = eigene Einstellungen
    uint8_t battNote = 1; // Hinweis „bitte abstecken“ nach 4 h am Strom (Akkustand am Strom nicht messbar)
    // Wecker
    uint8_t alarmOn = 0, alarmH = 7, alarmM = 0;
    uint8_t alarmDays = 0x1F; // Bit 0 Mo … Bit 6 So, 0 = einmalig
    // Design (Designer): Seiten 0 Start, 1 Nachrichten, 2 Knoten, 3 Navi, 4 Status (immer an), 5 Karte, 6 Wetter
    char order[8] = "0123546";
    char pages[8] = "0123456";
    uint16_t nodeAge = 24; // Knoten ausblenden/löschen, wenn so viele Stunden nicht gehört (0 = nie)
    uint16_t arrive = 20;  // Ankunft am Ziel/Routenpunkt in m (5–500)
    uint8_t mapFollow = 0; // Karte folgt der Position: 0 immer, 1 erst am Rand, 2 nie
    // Live-Standort: Das GAT merkt sich die Angaben, senden übernimmt das verbundene Programm oder die App
    uint8_t liveOn = 0; // bleibt nach einem Neustart an
    uint16_t liveEvery = 60;
    char liveUrl[160] = "", liveName[40] = "";
    char start[10] = "nkm"; // n Name, c Uhr, k Knoten, m Nachrichten, l letzte Nachricht, s Signal, b Akku, u Laufzeit, h Hinweis
    char bar[6] = "pik";    // i Akku-Symbol, p Akku %, m Nachrichten, k Knoten
};

Settings &settings(); // lädt beim ersten Aufruf
bool saveSettings();
uint16_t liveSeconds(int s); // Abstand begrenzen (15 s bis 1 h)
void settingsText(char *out, size_t n);           // alle Einstellungen als "schluessel=wert"-Zeilen
bool setSetting(const char *key, const char *val);
bool setDesign(const char *line); // "D|reihenfolge|seiten|start|leiste|antwort;antwort;…"
void designLine(char *out, size_t n); // false = unbekannt (ohne Speichern)
bool setReplies(const char *replies);
uint32_t lightOffMs(); // 0 = nie
const char *radioModeName(RadioMode m);
uint8_t radioSyncWord(); // Hook in RadioLibInterface.h
void setLang(bool english);
bool toneAllowed();      // Hook in buzz.cpp
void forceTone(bool on); // Wecker und SOS klingen auch bei „Töne aus“ // auch vom Loader (AdminModule, store_ui_config version 7777)

} // namespace ThinkKira
