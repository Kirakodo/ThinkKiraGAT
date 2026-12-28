// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA_GAT
#include "KiraSettings.h"
#include "KiraMqtt.h"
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
static bool toneForced = false;
static char addPages[4] = {0}; // neue Seiten aus „order“-Ergänzung, die auch in „pages“ dazukommen
static void finishMapMigration()
{
    for (const char *c = addPages; *c; c++)
        if (!strchr(current.pages, *c) && strlen(current.pages) < sizeof(current.pages) - 1)
            strncat(current.pages, c, 1);
    addPages[0] = 0;
}

bool toneAllowed()
{
    return toneForced || settings().beep;
}
void forceTone(bool on)
{
    toneForced = on;
}

// erlaubte Zeichen, jedes nur einmal; order muss alle Seiten enthalten; Status (4) ist immer an
static void keepChars(char *dst, size_t n, const char *val, const char *allowed, bool full)
{
    char b[12] = {0};
    size_t k = 0;
    for (const char *c = val; *c && k < n - 1 && k < sizeof(b) - 1; c++)
        if (strchr(allowed, *c) && !strchr(b, *c))
            b[k++] = *c;
    // Einstellung von früher: fehlende Seiten ergänzen (Karte vor Status, ab 0.9.3 Wetter hinten) und auch einschalten
    if (full && k >= 5 && k < strlen(allowed)) {
        for (const char *c = allowed; *c; c++) {
            if (strchr(b, *c))
                continue;
            char *st = *c == '5' ? strchr(b, '4') : nullptr;
            size_t at = st ? (size_t)(st - b) : k;
            memmove(b + at + 1, b + at, k - at + 1);
            b[at] = *c;
            k++;
            if (strlen(addPages) < sizeof(addPages) - 1)
                strncat(addPages, c, 1);
        }
    }
    if (full && k != strlen(allowed))
        return;
    if (dst == current.pages && !strchr(b, '4') && k < n - 1)
        b[k++] = '4';
    strcpy(dst, b);
}

bool setDesign(const char *line);

uint16_t liveSeconds(int s)
{
    return (uint16_t)(s < 15 ? 15 : s > 3600 ? 3600 : s);
}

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
        current.lightOff = (uint8_t)(atoi(val) % LIGHT_OFF_COUNT);
    else if (!strcmp(key, "beep"))
        current.beep = atoi(val) ? 1 : 0;
    else if (!strcmp(key, "replies"))
        setReplies(val);
    else if (!strcmp(key, "soskey"))
        current.sosKey = (uint8_t)(atoi(val) % 4);
    else if (!strcmp(key, "sostext") && strlen(val) < sizeof(current.sosText) && *val)
        strcpy(current.sosText, val);
    else if (!strcmp(key, "sosdelay")) {
        int d = atoi(val);
        current.sosDelay = (uint8_t)(d < 0 ? 0 : d > 30 ? 30 : d);
    } else if (!strcmp(key, "sosrepeat")) {
        int r = atoi(val);
        current.sosRepeat = (uint16_t)(r < 30 ? 30 : r > 3600 ? 3600 : r);
    } else if (!strcmp(key, "soschan"))
        current.sosChannel = (uint8_t)(atoi(val) & 7);
    else if (!strcmp(key, "ledmask"))
        current.ledMask = (uint8_t)(atoi(val) & 63);
    else if (!strcmp(key, "leds"))
        current.leds = atoi(val) ? 1 : 0;
    else if (!strcmp(key, "battnote"))
        current.battNote = atoi(val) ? 1 : 0;
    else if (!strcmp(key, "profile"))
        current.profile = (uint8_t)atoi(val);
    else if (!strcmp(key, "arrive")) {
        int a = atoi(val);
        current.arrive = (uint16_t)(a < 5 ? 5 : a > 500 ? 500 : a);
    } else if (!strcmp(key, "mqttmask"))
        current.mqttMask = (uint16_t)(atoi(val) & MQTT_ALL);
    else if (!strcmp(key, "liveon"))
        current.liveOn = atoi(val) != 0;
    else if (!strcmp(key, "liveevery"))
        current.liveEvery = liveSeconds(atoi(val));
    else if (!strcmp(key, "liveurl") && strlen(val) < sizeof(current.liveUrl))
        strcpy(current.liveUrl, val);
    else if (!strcmp(key, "livename") && strlen(val) < sizeof(current.liveName))
        strcpy(current.liveName, val);
    else if (!strcmp(key, "nodeage")) {
        int a = atoi(val);
        current.nodeAge = (uint16_t)(a < 0 ? 0 : a > 720 ? 720 : a);
    } else if (!strcmp(key, "mapfollow"))
        current.mapFollow = (uint8_t)(atoi(val) % 3);
    else if (!strcmp(key, "order"))
        keepChars(current.order, sizeof(current.order), val, "0123456", true);
    else if (!strcmp(key, "pages"))
        keepChars(current.pages, sizeof(current.pages), val, "0123456", false);
    else if (!strcmp(key, "start"))
        keepChars(current.start, sizeof(current.start), val, "nckmlsbuh", false);
    else if (!strcmp(key, "bar"))
        keepChars(current.bar, sizeof(current.bar), val, "ipmk", false);
    else if (!strcmp(key, "design"))
        return setDesign(val);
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
    finishMapMigration();
#endif
    return current;
}

void settingsText(char *out, size_t n)
{
    Settings &s = settings();
    snprintf(out, n,
             "radio=%s\nlang=%s\nlightoff=%u\nbeep=%u\nreplies=%s\nsoskey=%u\nsostext=%s\nleds=%u\nprofile=%u\nalarm=%u,%u,%u\n"
             "order=%s\npages=%s\nstart=%s\nbar=%s\nmapfollow=%u\narrive=%u\nnodeage=%u\nmqttmask=%u\n"
             "sosdelay=%u\nsosrepeat=%u\nsoschan=%u\nledmask=%u\nbattnote=%u\n",
             s.radioMode == RADIO_KIRA ? "kira" : "meshtastic", s.lang ? "en" : "de", s.lightOff, s.beep, s.replies, s.sosKey, s.sosText,
             s.leds, s.profile, s.alarmOn, s.alarmH * 100 + s.alarmM, s.alarmDays, s.order, s.pages, s.start, s.bar, s.mapFollow, s.arrive, s.nodeAge, s.mqttMask,
             s.sosDelay, s.sosRepeat, s.sosChannel, s.ledMask, s.battNote);
}

bool setSetting(const char *key, const char *val)
{
    settings();
    char b[220];
    if (snprintf(b, sizeof(b), "%s=%s", key, val) >= (int)sizeof(b))
        return false;
    bool ok = parseLine(b);
    if (strcmp(key, "order"))
        finishMapMigration();
    return ok;
}

bool setDesign(const char *line)
{
    char b[240];
    strncpy(b, line, sizeof(b) - 1);
    b[sizeof(b) - 1] = 0;
    char *f[6] = {0};
    int n = 0;
    for (char *p = b; n < 6;) {
        f[n++] = p;
        if (n == 6)
            break;
        char *e = strchr(p, '|');
        if (!e)
            break;
        *e = 0;
        p = e + 1;
    }
    if (n < 6 || strcmp(f[0], "D"))
        return false;
    keepChars(current.order, sizeof(current.order), f[1], "0123456", true);
    keepChars(current.pages, sizeof(current.pages), f[2], "0123456", false);
    keepChars(current.start, sizeof(current.start), f[3], "nckmlsbuh", false);
    keepChars(current.bar, sizeof(current.bar), f[4], "ipmk", false);
    finishMapMigration();
    setReplies(f[5]);
    return true;
}

void designLine(char *out, size_t n)
{
    Settings &s = settings();
    snprintf(out, n, "D|%s|%s|%s|%s|%s", s.order, s.pages, s.start, s.bar, s.replies);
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
    char t[640];
    settingsText(t, sizeof(t));
    f.print(t);
    // nicht in settingsText(): Die Webhook-Adresse gehört nicht in die Antwort auf „kget“
    snprintf(t, sizeof(t), "liveon=%u\nliveevery=%u\nliveurl=%s\nlivename=%s\n", s.liveOn, s.liveEvery, s.liveUrl, s.liveName);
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
    static const uint32_t ms[] = {15000, 30000, 60000, 300000, 0, 120000, 600000};
    return ms[settings().lightOff % LIGHT_OFF_COUNT];
}

uint16_t mqttMask()
{
    return settings().mqttMask;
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
