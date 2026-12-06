// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraAlarm.h"
#include "KiraLang.h"
#include "FSCommon.h"
#include "SPILock.h"
#include "configuration.h"
#include <stdlib.h>
#include <string.h>

namespace ThinkKira
{
static const char *PATH = "/kira/alarms.txt";
static std::vector<Alarm> list;
static bool loaded = false;

static bool parse(const std::string &text, std::vector<Alarm> &out, std::string &err)
{
    out.clear();
    size_t a = 0;
    while (a < text.size()) {
        size_t b = text.find(';', a);
        if (b == std::string::npos)
            b = text.size();
        std::string e = text.substr(a, b - a);
        a = b + 1;
        if (e.empty())
            continue;
        if (out.size() >= ALARM_MAX) {
            err = "höchstens " + std::to_string(ALARM_MAX) + " Wecker";
            return false;
        }
        // HHMM,tage,an,text
        size_t c1 = e.find(','), c2 = c1 == std::string::npos ? c1 : e.find(',', c1 + 1),
               c3 = c2 == std::string::npos ? c2 : e.find(',', c2 + 1);
        if (c3 == std::string::npos || c1 != 4) {
            err = "Eintrag ungültig: " + e;
            return false;
        }
        Alarm al;
        int hm = atoi(e.substr(0, 4).c_str());
        al.hour = hm / 100;
        al.minute = hm % 100;
        al.days = (uint8_t)(atoi(e.substr(c1 + 1, c2 - c1 - 1).c_str()) & 0x7F);
        al.on = e.substr(c2 + 1, c3 - c2 - 1) == "1";
        al.label = e.substr(c3 + 1, ALARM_LABEL);
        if (al.hour > 23 || al.minute > 59) {
            err = "Uhrzeit ungültig: " + e.substr(0, 4);
            return false;
        }
        if (al.label.find('|') != std::string::npos || al.label.find('\n') != std::string::npos) {
            err = "Text darf kein | enthalten";
            return false;
        }
        out.push_back(al);
    }
    return true;
}

std::vector<Alarm> &alarms()
{
    if (loaded)
        return list;
    loaded = true;
    std::string text;
#ifdef FSCom
    {
        concurrency::LockGuard g(spiLock);
        File f = FSCom.open(PATH, FILE_O_READ);
        if (f) {
            while (f.available() && text.size() < 400)
                text += (char)f.read();
            f.close();
        }
    }
#endif
    std::string err;
    if (!parse(text, list, err))
        list.clear();
    return list;
}

std::string alarmsText()
{
    std::string t;
    char b[16];
    for (const Alarm &a : alarms()) {
        if (!t.empty())
            t += ';';
        snprintf(b, sizeof(b), "%02u%02u,%u,%d,", a.hour, a.minute, a.days, a.on ? 1 : 0);
        t += b + a.label;
    }
    return t;
}

bool saveAlarms()
{
#ifdef FSCom
    std::string t = alarmsText();
    concurrency::LockGuard g(spiLock);
    if (t.empty()) {
        FSCom.remove(PATH);
        return true;
    }
    FSCom.mkdir("/kira");
    File f = FSCom.open(PATH, FILE_O_WRITE);
    if (!f)
        return false;
    f.print(t.c_str());
    f.close();
    return true;
#else
    return false;
#endif
}

bool setAlarmsText(const std::string &text, std::string &error)
{
    std::vector<Alarm> parsed;
    if (!parse(text, parsed, error))
        return false;
    alarms();
    list = parsed;
    if (!saveAlarms()) {
        error = "konnte nicht gespeichert werden";
        return false;
    }
    return true;
}

std::string alarmDays(uint8_t d)
{
    static const char *const NDE[] = {"Mo", "Di", "Mi", "Do", "Fr", "Sa", "So"};
    static const char *const NEN[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
    const char *const *N = english() ? NEN : NDE;
    if (!d)
        return "einmalig";
    if (d == 0x7F)
        return "täglich";
    if (d == 0x1F)
        return "Mo–Fr";
    if (d == 0x60)
        return "Sa+So";
    std::string s;
    for (int i = 0; i < 7; i++)
        if (d & (1 << i)) {
            if (!s.empty())
                s += ",";
            s += N[i];
        }
    return s;
}

int alarmDue(uint32_t t)
{
    static uint32_t lastMinute = 0;
    if (!t || t / 60 == lastMinute)
        return -1;
    lastMinute = t / 60;
    uint32_t mins = (t / 60) % 1440;
    int wd = (int)((t / 86400 + 3) % 7); // 1.1.1970 war ein Donnerstag; 0 = Montag
    auto &l = alarms();
    for (size_t i = 0; i < l.size(); i++) {
        Alarm &a = l[i];
        if (!a.on || a.hour * 60 + a.minute != (int)mins)
            continue;
        if (a.days && !(a.days & (1 << wd)))
            continue;
        if (!a.days) {
            a.on = false; // einmalig
            saveAlarms();
        }
        return (int)i;
    }
    return -1;
}
} // namespace ThinkKira
#endif
