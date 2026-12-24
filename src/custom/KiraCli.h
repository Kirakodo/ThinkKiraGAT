// ThinkKira – Textkonsole: gleiche Befehle auf M5, SX und GAT (help, info, status, update …).
// Zwei Wege: USB-Seriell („help“ oder „kira help“) und Port 287 („c|help“ → „c|zeile\nzeile …“, zuletzt „c|end“).
// Eine Zeile mit Tabulator ist „Name<TAB>Wert“. KiraCli.h/.cpp sind in M5, SX und GAT gleich: immer alle drei ändern.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace ThinkKira
{
typedef void (*CliOut)(const char *line); // nullptr = fertig

bool cliRun(const char *line, CliOut out); // false = Befehl gibt es hier nicht (dann keine Ausgabe)
bool cliPort(const char *line, bool any);   // Befehl von Port 287, Antwort über cliSend(); any: auch Unbekanntes beantworten
bool cliSerial(const char *line, bool any); // Befehl von USB-Seriell; any: „kira …“, auch Unbekanntes beantworten
void cliUpdate(CliOut out, const char *state, const char *err); // Stand eines Updates als Text (M5/SX)

// Je Firmware in KiraModule.cpp bzw. KiraCmd.cpp
void cliSend(const char *text);      // eine Antwort auf Port 287
void cliUpd(bool install, CliOut out); // M5/SX: Update suchen oder installieren, meldet sich über cliUpdate()
void cliFind(uint32_t seconds);
#ifdef THINKKIRA_GAT
void consoleFeed(uint8_t c);         // alle Bytes von USB außerhalb der Meshtastic-Rahmen
#endif
unsigned mqttState();                // 0 aus oder nicht verbunden, 1 verbunden, 2 über Programm/App
} // namespace ThinkKira
