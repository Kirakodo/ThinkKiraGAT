// ThinkKira GAT – eigene Oberfläche fürs 1,3"-OLED (128×64) mit T9-Tastatur, statt der Meshtastic-Oberfläche.
// Seiten: Start, Nachrichten, Knoten, Status. Bedienung:
//   Steuerkreuz links/rechts = Seite wechseln, hoch/runter = Eintrag, Mitte = öffnen/auswählen
//   DEL = zurück (beim Schreiben: Zeichen löschen), 1 lang = zurück zur Startseite
//   Tasten 1–5 = direkt zu Start, Nachrichten, Knoten, Navi, Status
//   Schreiben: T9 wie am alten Handy, * = abc/Abc/ABC/123, 0 = Leerzeichen, Taste lang = Ziffer, Mitte = senden
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace ThinkKira
{
// Display-Adresse und erkannter Typ (meshtastic_Config_DisplayConfig_OledType) aus dem I²C-Scan in main.cpp
void setupShell(uint8_t i2cAddress, int oledType);
} // namespace ThinkKira
