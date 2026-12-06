// ThinkKira – Wecker & Erinnerungen (bis zu 4). Gespeichert in /kira/alarms.txt.
// Textformat (auch für den Konfigurator): Einträge mit ';' getrennt, je "HHMM,tage,an,text".
// tage: Bit 0 = Montag … Bit 6 = Sonntag; 0 = einmalig (schaltet sich nach dem Klingeln aus).
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef THINKKIRA
#include <stdint.h>
#include <string>
#include <vector>

namespace ThinkKira
{
constexpr int ALARM_MAX = 4;
constexpr int ALARM_LABEL = 24;

struct Alarm {
    uint8_t hour = 7, minute = 0, days = 0x1F; // Mo–Fr
    bool on = true;
    std::string label = "Wecker";
};

std::vector<Alarm> &alarms(); // lädt beim ersten Aufruf
std::string alarmsText();
bool setAlarmsText(const std::string &text, std::string &error); // prüft, übernimmt und speichert
bool saveAlarms();
std::string alarmDays(uint8_t days); // "Mo–Fr", "täglich", "einmalig", "Mo, Mi"
int alarmDue(uint32_t localEpoch);   // Index des Weckers, der in dieser Minute klingelt, sonst -1 (nur einmal je Minute)
} // namespace ThinkKira
#endif
