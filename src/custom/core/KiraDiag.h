// ThinkKira – Neustart-Protokoll: merkt sich über einen Neustart hinweg (RTC-Speicher), was zuletzt lief,
// und schreibt pro Start eine Zeile nach /kira/boots.txt (die letzten 12).
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#ifdef THINKKIRA
#include <stdint.h>
#include <string>

namespace ThinkKira
{
// Aus OSThread::run: welcher Ablauf gerade läuft ("" = keiner)
void diagThread(const char *name);
// Merkpunkt im eigenen Code (z. B. "Bildschirmschoner"), kurz halten
void diagCrumb(const char *what);
// Jede Sekunde aus der Oberfläche: Laufzeit und kleinster freier Speicher
void diagTick();
// Einmal nach dem Start, wenn das Dateisystem bereit ist: letzten Lauf ins Protokoll schreiben
void diagSaveBoot();
// Protokoll, neueste Zeile zuerst: grund|laufzeit_s|min_heap_kb|ablauf|ablauf_ms|merkpunkt|version
std::string diagLog();
} // namespace ThinkKira
#endif
