// ThinkKira – Sprache der Geräteoberfläche (Deutsch Standard, Englisch umschaltbar). Übersetzt wird beim Zeichnen.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef THINKKIRA
#include <string>

namespace ThinkKira
{
bool english();                       // Einstellung „lang“ = en
void setEnglish(bool on);             // speichert, Oberfläche zeichnet neu
std::string tr(const char *german);   // Text in der eingestellten Sprache (Deutsch: unverändert)
} // namespace ThinkKira
#endif
