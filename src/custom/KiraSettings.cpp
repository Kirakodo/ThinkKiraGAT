// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA_GAT
#include "KiraSettings.h"
#include "FSCommon.h"
#include "SPILock.h"
#include "configuration.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace ThinkKira
{

static Settings current;
static bool loaded = false;
static const char *PATH = "/kira/settings.txt";

static bool parseLine(char *s)
{
    char *eq = strchr(s, '=');
    if (!eq)
        return false;
    *eq = 0;
    const char *key = s, *val = eq + 1;
    if (!strcmp(key, "radio"))
        current.radioMode = !strcmp(val, "meshtastic") ? RADIO_MESHTASTIC : RADIO_KIRA;
    else if (!strcmp(key, "lang"))
        current.lang = !strcmp(val, "en") ? 1 : 0;
    else if (!strcmp(key, "lightoff"))
        current.lightOff = (uint8_t)(atoi(val) % 5);
    else if (!strcmp(key, "beep"))
        current.beep = atoi(val) ? 1 : 0;
    else if (!strcmp(key, "replies"))
        setReplies(val);
    else if (!strcmp(key, "soskey"))
        current.sosKey = (uint8_t)(atoi(val) % 4);
    else if (!strcmp(key, "sostext") && strlen(val) < sizeof(current.sosText) && *val)
        strcpy(current.sosText, val);
    else if (!strcmp(key, "leds"))
        current.leds = atoi(val) ? 1 : 0;
    else if (!strcmp(key, "profile"))
        current.profile = (uint8_t)atoi(val);
    else if (!strcmp(key, "alarm")) { // an,HHMM,tage
        int on = 0, hm = 700, d = 0x1F;
        if (sscanf(val, "%d,%d,%d", &on, &hm, &d) == 3 && hm / 100 < 24 && hm % 100 < 60) {
            current.alarmOn = on ? 1 : 0;
            current.alarmH = hm / 100;
            current.alarmM = hm % 100;
            current.alarmDays = d & 0x7F;
        }
    }
    else
        return false;
    return true;
}

Settings &settings()
{
    if (loaded)
        return current;
    loaded = true;
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    File f = FSCom.open(PATH, FILE_O_READ);
    if (!f)
        return current;
    char line[200];
    size_t n = 0;
    while (f.available()) {
        int c = f.read();
        if (c < 0)
            break;
        if (c == '\n' || n >= sizeof(line) - 1) {
            line[n] = 0;
            if (n && line[n - 1] == '\r')
                line[n - 1] = 0;
            parseLine(line);
            n = 0;
            continue;
        }
        line[n++] = (char)c;
    }
    if (n) {
        line[n] = 0;
        parseLine(line);
    }
    f.close();
#endif
    return current;
}

void settingsText(char *out, size_t n)
{
    Settings &s = settings();
    snprintf(out, n,
             "radio=%s\nlang=%s\nlightoff=%u\nbeep=%u\nreplies=%s\nsoskey=%u\nsostext=%s\nleds=%u\nprofile=%u\nalarm=%u,%u,%u\n",
             s.radioMode == RADIO_KIRA ? "kira" : "meshtastic", s.lang ? "en" : "de", s.lightOff, s.beep, s.replies, s.sosKey, s.sosText,
             s.leds, s.profile, s.alarmOn, s.alarmH * 100 + s.alarmM, s.alarmDays);
}

bool setSetting(const char *key, const char *val)
{
    settings();
    char b[220];
    if (snprintf(b, sizeof(b), "%s=%s", key, val) >= (int)sizeof(b))
        return false;
    return parseLine(b);
}

bool saveSettings()
{
#ifdef FSCom
    Settings &s = settings();
    concurrency::LockGuard g(spiLock);
    FSCom.mkdir("/kira");
    FSCom.remove(PATH); // nRF52: FILE_O_WRITE hängt sonst an
    File f = FSCom.open(PATH, FILE_O_WRITE);
    if (!f)
        return false;
    char t[400];
    settingsText(t, sizeof(t));
    f.print(t);
    f.flush();
    f.close();
    return true;
#else
    return false;
#endif
}

bool setReplies(const char *r)
{
    if (!r || strlen(r) >= sizeof(current.replies))
        return false;
    strcpy(current.replies, r);
    return true;
}

uint32_t lightOffMs()
{
    static const uint32_t ms[] = {15000, 30000, 60000, 300000, 0};
    return ms[settings().lightOff % 5];
}

const char *radioModeName(RadioMode m)
{
    return m == RADIO_KIRA ? "Kira-Funk" : "Meshtastic";
}

uint8_t radioSyncWord()
{
    return settings().radioMode == RADIO_KIRA ? SYNC_KIRA : SYNC_MESHTASTIC;
}

void setLang(bool english)
{
    settings().lang = english ? 1 : 0;
    saveSettings();
}

} // namespace ThinkKira
#endif
