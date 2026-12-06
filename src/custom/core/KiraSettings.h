// ThinkKira – eigene Einstellungen (LittleFS /kira/settings.txt, Zeilen "schluessel=wert").
// Bewusst einfach gehalten, damit die Datei auch von Hand lesbar ist.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace ThinkKira
{

enum RadioMode : uint8_t { RADIO_MESHTASTIC = 0, RADIO_KIRA = 1 };

// Sync-Words: Meshtastic 0x2B. Kira-Funk 0x24 (nicht 0x12, das nutzen MeshCore und viele LoRa-Bastelprojekte).
constexpr uint8_t SYNC_MESHTASTIC = 0x2b;
constexpr uint8_t SYNC_KIRA = 0x24;

enum LightMode : uint8_t { LIGHT_OFF = 0, LIGHT_ON_KEY = 1, LIGHT_ALWAYS = 2 };

struct Settings {
    RadioMode radioMode = RADIO_KIRA; // Vorgabe ab 0.8.8: Kira-Funk (bestehende Geräte behalten ihren gespeicherten Modus)
    LightMode light = LIGHT_ALWAYS; // Hintergrundlicht
    bool leds = true;               // LED-Hinweise (Hauptschalter blaue LED)
    uint8_t ledMask = 0x07;         // wann die blaue LED blinkt (KiraLed.h, ab 0.8.26)
    uint8_t pages = 0x6D;           // Seiten ein/aus (Bit 0 = Start … Bit 5 = Einstellungen, Bit 6 = Kompass); ab 0.8.5 Nachrichten und Knoten aus
    uint8_t sosMig = 0;             // 1 = SOS-Wiederholung 60 → 30 s übernommen (0.8.9)
    uint8_t pagesMig = 0;           // 2 = Seiten-Standard 0.8.7 gesetzt
    // Designer (Konfigurator): Reihenfolge der Seiten als Ziffern 0–5, Bausteine der Startseite, Schnellantworten
    char order[8] = "0126345"; // Seitenreihenfolge, Ziffern 0–6 (6 = Kompass)
    // Startseite, dann „/“ und Einstellungsseite (ab 0.8.25; ohne „/“ = Standard-Einstellungsseite).
    // Start: c Uhr, b Akku, r Laufzeit, v Verbrauch, t Ziel, g GPS, s Signal, k Knoten, n Nachrichten, m Funkmodus,
    //        p Position, l letzte Position (unten mittig), d Datum, h Höhe, w Verbindung, a Energieprofil, u Update, e Sensor
    // Einstellungen: f Funk, l Licht, t Töne, b Bluetooth, w WLAN, h Hinweis, p Energieprofil, a Akku, g GPS, v Version,
    //        n Gerätename, u Update
    char start[40] = "cbrgl";
    uint16_t arrive = 20; // Ankunftsradius in m
    uint8_t mapFollow = 0; // Karte folgt der Position: 0 immer, 1 erst am Rand, 2 nie (nur per Menü)
    uint8_t wifiLoc = 0;   // ab 0.8.14: ohne GPS über WLAN orten (beacondb.net), Standard aus
    uint8_t lightOff = 0;  // Licht aus nach (ab 0.8.17): 0 Automatik, 1 1 min, 2 2 min, 3 5 min, 4 10 min, 5 nie
    uint8_t gpsRest = 1;   // Automatik, GPS in Ruhe: 0 alle 2 min, 1 alle 5 min (ab 0.8.13), 2 alle 15 min, 3 immer an
    // SOS: Countdown (s), Wiederholung (s), Kanal, Text vor der Position
    uint8_t sosDelay = 5;
    uint16_t sosRepeat = 30; // ab 0.8.9 Vorgabe 30 s (kürzester erlaubter Wert)
    uint8_t sosChannel = 0;
    char sosText[48] = "SOS! Notfall";
    uint8_t sosMode = 0;      // ab 0.8.8: 0 aktuelles Funknetz (Meshtastic oder Kira-Funk, kein Wechsel), 2 eigene Einstellungen
    uint8_t sosMesh = 1;      // eigene Einstellungen: zusätzlich ins Funknetz
    char sosUrl1[160] = "", sosUrl2[160] = "", sosUrl3[160] = ""; // eigene Einstellungen: Webhooks
    uint8_t refresh = 0; // volles Auffrischen (Blinken): 0 aus, 1 selten, 2 normal, 3 oft – siehe refreshEvery()
    uint8_t saver = 0;   // Bildschirmschoner: 0 aus, 1/2/3/4 = 1/5/15/30 min ohne Tastendruck
    uint8_t saverStyle = 0;     // KiraSaver.h: Uhr, Logo, Bild, Bild mit Uhr, Infos, Text
    char saverText[64] = "";    // für „Eigener Text“ (z. B. Name und Telefonnummer)
    uint8_t saverLogo = 1;      // Logo-Schoner: Bit 0–1 Zusatz (0 nichts, 1 Uhr, 2 Uhr + Datum, 3 Name + Akku), Bit 4 = hell auf dunkel
    uint8_t profile = 0xFF; // Energiesparprofil (KiraPower.h), 0xFF = keins gewählt
    uint8_t autoMig = 0;    // 1 = Automatik-Standard (0.8.0) wurde einmal geprüft
    uint8_t lang = 0;       // Sprache der Oberfläche: 0 Deutsch, 1 Englisch (ab 0.8.3)
    // Live-Standort (ab 0.8.6): per WLAN an eine Webhook-Adresse senden
    uint8_t liveOn = 0;
    uint16_t liveEvery = 60; // Sekunden, 15–3600
    char liveUrl[160] = "";
    char liveName[40] = ""; // eigener Anzeigename auf der Live-Karte, leer = Gerätename
    char keys[9] = "nmphosxx"; // Tastenbelegung, siehe KiraShell.cpp (ab 0.7.4: + Doppelklick Haupt/Zweit)
    // Statuszeile oben: links|rechts. n Seitenname, f ThinkKira, c Uhrzeit, b Akku %, B Akku-Symbol, g GPS, w WLAN,
    // l Bluetooth, k Knoten online, m ungelesene Nachrichten, r Funkmodus
    char bar[16] = "n|mgwlvcB";
    uint8_t uiRev = 0; // wird bei Designer-Änderung erhöht, die Oberfläche zeichnet dann neu (nicht gespeichert)
    char replies[170] = "OK;Ja;Nein;Bin unterwegs;Komme gleich;Alles gut;Wo bist du?;Brauche Hilfe";
};

// Prüft und übernimmt Designer-Werte; false, wenn etwas ungültig ist
bool setOrder(const char *order);
bool setStart(const char *start);
const char *settingsWidgets();       // Bausteine der Einstellungsseite (Teil nach „/“ oder Standard)
bool setReplies(const char *replies);
bool setKeys(const char *keys);
bool setBar(const char *bar);
bool setSos(int delay, int repeat, int channel, const char *text);
uint8_t refreshEvery(uint8_t refresh); // schnelle Bildwechsel je vollem Auffrischen (0 = nie)
uint32_t saverMinutes(uint8_t saver);  // 0 = aus
bool setSaver(int timeout, int style, int refresh, const char *text);

Settings &settings();   // lädt beim ersten Aufruf aus dem Dateisystem
bool saveSettings();    // schreibt die aktuelle Einstellung
const char *radioModeName(RadioMode m);
uint8_t radioSyncWord(); // vom Funktreiber beim Start abgefragt (Hook in RadioLibInterface.h)

} // namespace ThinkKira
