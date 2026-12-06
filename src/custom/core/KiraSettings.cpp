// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraSettings.h"
#include "FSCommon.h"
#include "SPILock.h"
#include "configuration.h"
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
#include <string.h>

namespace ThinkKira
{

static Settings current;
static bool loaded = false;
static const char *PATH = "/kira/settings.txt";

static void parseLine(char *s)
{
    char *eq = strchr(s, '=');
    if (!eq)
        return;
    *eq = 0;
    const char *key = s, *val = eq + 1;
    if (!strcmp(key, "radio"))
        current.radioMode = !strcmp(val, "kira") ? RADIO_KIRA : RADIO_MESHTASTIC;
    else if (!strcmp(key, "light"))
        current.light = (LightMode)(atoi(val) % 3);
    else if (!strcmp(key, "leds"))
        current.leds = atoi(val) != 0;
    else if (!strcmp(key, "ledm"))
        current.ledMask = (uint8_t)(atoi(val) & 63);
    else if (!strcmp(key, "pages"))
        current.pages = (uint8_t)(atoi(val) | 0x20); // Einstellungen immer an
    else if (!strcmp(key, "order"))
        setOrder(val);
    else if (!strcmp(key, "start")) {
        // frühere Standard-Startseiten (nie selbst geändert) bekommen den neuen Standard
        // (0.8.25: „cbgspt“ → Uhr, Akku, Laufzeit, GPS, letzte Position)
        if (strcmp(val, "cbtgsknm") && strcmp(val, "cbgsknm") && strcmp(val, "cbgspt"))
            setStart(val);
    }
    else if (!strcmp(key, "replies"))
        setReplies(val);
    else if (!strcmp(key, "wifiloc"))
        current.wifiLoc = atoi(val) ? 1 : 0;
    else if (!strcmp(key, "lightoff"))
        current.lightOff = (uint8_t)(atoi(val) % 6);
    else if (!strcmp(key, "gpsrest"))
        current.gpsRest = (uint8_t)(atoi(val) % 4);
    else if (!strcmp(key, "mapfollow"))
        current.mapFollow = (uint8_t)(atoi(val) % 3);
    else if (!strcmp(key, "arrive"))
        current.arrive = (uint16_t)std::max(5, std::min(500, atoi(val)));
    else if (!strcmp(key, "keys"))
        setKeys(val);
    else if (!strcmp(key, "bar"))
        setBar(val);
    else if (!strcmp(key, "refresh"))
        current.refresh = (uint8_t)(atoi(val) % 4);
    else if (!strcmp(key, "saver"))
        current.saver = (uint8_t)(atoi(val) % 5);
    else if (!strcmp(key, "saverlogo"))
        current.saverLogo = (uint8_t)(atoi(val) & 0x13);
    else if (!strcmp(key, "saverstyle"))
        current.saverStyle = (uint8_t)(atoi(val) % 6);
    else if (!strcmp(key, "savertext") && strlen(val) < sizeof(current.saverText))
        strcpy(current.saverText, val);
    else if (!strcmp(key, "sos")) {
        // sos=countdown,wiederholung,kanal,text
        int d = 5, r = 60, c = 0, n = 0;
        if (sscanf(val, "%d,%d,%d,%n", &d, &r, &c, &n) == 3 && n)
            setSos(d, r, c, val + n);
    } else if (!strcmp(key, "profile"))
        current.profile = (uint8_t)atoi(val);
    else if (!strcmp(key, "automig"))
        current.autoMig = (uint8_t)atoi(val);
    else if (!strcmp(key, "live")) {
        // Live-Standort ist nach jedem Start aus (Sven, ab 0.8.7); Adresse, Name und Intervall bleiben
    }
    else if (!strcmp(key, "liveevery"))
        current.liveEvery = (uint16_t)std::min(3600, std::max(15, atoi(val)));
    else if (!strcmp(key, "liveurl") && strlen(val) < sizeof(current.liveUrl))
        strcpy(current.liveUrl, val);
    else if (!strcmp(key, "sosmode"))
        current.sosMode = atoi(val) == 2 ? 2 : 0;
    else if (!strcmp(key, "sosmesh"))
        current.sosMesh = atoi(val) != 0;
    else if (!strcmp(key, "sosurl1") && strlen(val) < sizeof(current.sosUrl1))
        strcpy(current.sosUrl1, val);
    else if (!strcmp(key, "sosurl2") && strlen(val) < sizeof(current.sosUrl2))
        strcpy(current.sosUrl2, val);
    else if (!strcmp(key, "sosurl3") && strlen(val) < sizeof(current.sosUrl3))
        strcpy(current.sosUrl3, val);
    else if (!strcmp(key, "livename") && strlen(val) < sizeof(current.liveName))
        strcpy(current.liveName, val);
    else if (!strcmp(key, "sosmig"))
        current.sosMig = (uint8_t)atoi(val);
    else if (!strcmp(key, "pagemig"))
        current.pagesMig = (uint8_t)atoi(val);
    else if (!strcmp(key, "lang"))
        current.lang = !strcmp(val, "en") ? 1 : 0;
}

bool setOrder(const char *o)
{
    // die Ziffern 0–6, jede einmal; alte Reihenfolgen (0–5, vor dem Kompass) bekommen den Kompass hinten angehängt
    size_t n = strlen(o);
    if (n != 6 && n != 7)
        return false;
    uint8_t seen = 0;
    for (size_t i = 0; i < n; i++) {
        if (o[i] < '0' || o[i] > (char)('0' + n - 1) || (seen & (1 << (o[i] - '0'))))
            return false;
        seen |= 1 << (o[i] - '0');
    }
    memcpy(current.order, o, n);
    if (n == 6) {
        current.order[6] = '6';
        current.pages |= 0x40; // neu dazugekommen: erst einmal an
    }
    current.order[7] = 0;
    // Einstellungen (5) immer ganz hinten (ab 0.8.7)
    char *five = strchr(current.order, '5');
    memmove(five, five + 1, strlen(five + 1));
    current.order[6] = '5';
    return true;
}

static const char *START_W = "cbrvtgsknmpldhwaue", *SET_W = "flbtwhpagvnu";

bool setStart(const char *st)
{
    size_t n = strlen(st);
    if (n >= sizeof(current.start))
        return false;
    const char *slash = strchr(st, '/');
    if (slash && strchr(slash + 1, '/'))
        return false;
    for (const char *c = st; *c; c++)
        if (*c != '/' && !strchr(slash && c > slash ? SET_W : START_W, *c))
            return false;
    memcpy(current.start, st, n + 1);
    return true;
}

const char *settingsWidgets()
{
    const char *slash = strchr(current.start, '/');
    return slash ? slash + 1 : "fltbwh";
}

bool setSos(int delay, int repeat, int channel, const char *text)
{
    size_t n = strlen(text);
    if (delay < 0 || delay > 30 || repeat < 30 || repeat > 3600 || channel < 0 || channel > 7 || !n || n >= sizeof(current.sosText) ||
        strchr(text, '|') || strchr(text, '\n'))
        return false;
    current.sosDelay = (uint8_t)delay;
    current.sosRepeat = (uint16_t)repeat;
    current.sosChannel = (uint8_t)channel;
    memcpy(current.sosText, text, n + 1);
    return true;
}

bool setSaver(int timeout, int style, int refresh, const char *text)
{
    size_t n = strlen(text);
    if (timeout < 0 || timeout > 4 || style < 0 || style > 5 || refresh < 0 || refresh > 3 || n >= sizeof(current.saverText) ||
        strchr(text, '|') || strchr(text, '\n'))
        return false;
    current.saver = (uint8_t)timeout;
    current.saverStyle = (uint8_t)style;
    current.refresh = (uint8_t)refresh;
    memcpy(current.saverText, text, n + 1);
    return true;
}

uint8_t refreshEvery(uint8_t r)
{
    static const uint8_t N[] = {0, 30, 10, 5};
    return N[r % 4];
}

uint32_t saverMinutes(uint8_t sv)
{
    static const uint8_t M[] = {0, 1, 5, 15, 30};
    return M[sv % 5];
}

bool setBar(const char *b)
{
    size_t n = strlen(b);
    if (n >= sizeof(current.bar))
        return false;
    int bars = 0;
    for (size_t i = 0; i < n; i++) {
        if (b[i] == '|')
            bars++;
        else if (!strchr("nfcbBgwlkmrv", b[i]))
            return false;
    }
    if (bars > 1)
        return false;
    memcpy(current.bar, b, n + 1);
    return true;
}

bool setKeys(const char *k)
{
    // 4 Tasten-Rollen + 2 Halte-Aktionen [+ 2 Doppelklicks]; Menü und Weiter müssen auf den ersten 4 liegen
    // Rollen: n weiter, p zurück, m Menü, h Startseite, l Licht, x nichts, v Bildschirmschoner, a Bildschirm aus,
    //         r Bildschirm auffrischen, g Position senden, w Wegpunkt hier speichern
    size_t n = strlen(k);
    if (n != 6 && n != 8)
        return false;
    static const char *const ROLES = "nmphlxvargw";
    for (size_t i = 0; i < n; i++) {
        if (i == 4 || i == 5) {
            if (!strchr("osx", k[i]))
                return false;
        } else if (!strchr(ROLES, k[i]))
            return false;
    }
    if (!memchr(k, 'm', 4) || !memchr(k, 'n', 4))
        return false;
    memcpy(current.keys, k, n);
    if (n == 6)
        memcpy(current.keys + 6, "xx", 2); // ältere Belegung: kein Doppelklick
    current.keys[8] = 0;
    return true;
}

bool setReplies(const char *r)
{
    size_t n = strlen(r);
    if (!n || n >= sizeof(current.replies) || strchr(r, '|') || strchr(r, '\n'))
        return false;
    memcpy(current.replies, r, n + 1);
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
    if (f) {
        char line[256];
        size_t n = 0;
        while (f.available()) {
            int c = f.read();
            if (c == '\n' || c == '\r' || n == sizeof(line) - 1) {
                line[n] = 0;
                if (n)
                    parseLine(line);
                n = 0;
            } else
                line[n++] = (char)c;
        }
        line[n] = 0;
        if (n)
            parseLine(line);
        f.close();
    }
#endif
    // 0.8.5: Nachrichten und Knoten standardmäßig aus – gilt auch für Geräte, deren Seiten noch alle an sind (alter Standard)
    // bis 0.8.6 schnitt der Designer die rechte Hälfte der Statuszeile ab (übrig blieb „n“): Standard zurück
    if (!strcmp(current.bar, "n") || !strcmp(current.bar, "n|mgwlcB")) // abgeschnitten oder alter Standard → Standard mit Live-Symbol (0.8.7)
        strcpy(current.bar, "n|mgwlvcB");
    // 0.8.7: einmalig für alle auf den Standard (nur Nachrichten und Knoten aus), Sven 1.12.
    if (current.pagesMig < 2) {
        current.pages = 0x6D;
        current.pagesMig = 2;
    }
    // 0.8.9: SOS so oft wie möglich (Sven 1.12.): alter Standard 60 s einmalig auf 30 s
    if (current.sosMig < 1) {
        if (current.sosRepeat == 60)
            current.sosRepeat = 30;
        current.sosMig = 1;
    }
    LOG_INFO("[Kira] Funkmodus: %s", radioModeName(current.radioMode));
    return current;
}

bool saveSettings()
{
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    FSCom.mkdir("/kira");
    File f = FSCom.open(PATH, FILE_O_WRITE);
    if (!f) {
        LOG_ERROR("[Kira] Einstellungen konnten nicht gespeichert werden");
        return false;
    }
    f.printf("radio=%s\n", current.radioMode == RADIO_KIRA ? "kira" : "meshtastic");
    f.printf("light=%u\nleds=%u\nledm=%u\npages=%u\n", (unsigned)current.light, current.leds ? 1u : 0u, (unsigned)current.ledMask,
             (unsigned)current.pages);
    f.printf("bar=%s\nprofile=%u\nautomig=%u\nlang=%s\n", current.bar, (unsigned)current.profile, (unsigned)current.autoMig,
             current.lang ? "en" : "de");
    f.printf("saverlogo=%u\n", (unsigned)current.saverLogo);
    f.printf("refresh=%u\nsaver=%u\nsaverstyle=%u\nsavertext=%s\n", (unsigned)current.refresh, (unsigned)current.saver,
             (unsigned)current.saverStyle, current.saverText);
    f.printf("sos=%u,%u,%u,%s\n", (unsigned)current.sosDelay, (unsigned)current.sosRepeat, (unsigned)current.sosChannel, current.sosText);
    f.printf("sosmode=%u\nsosmesh=%u\n", (unsigned)current.sosMode, (unsigned)current.sosMesh);
    f.printf("sosurl1=%s\nsosurl2=%s\nsosurl3=%s\n", current.sosUrl1, current.sosUrl2, current.sosUrl3);
    f.printf("order=%s\nstart=%s\nreplies=%s\nkeys=%s\narrive=%u\n", current.order, current.start, current.replies, current.keys,
             (unsigned)current.arrive);
    f.printf("mapfollow=%u\npagemig=%u\nsosmig=%u\ngpsrest=%u\nwifiloc=%u\n", (unsigned)current.mapFollow, (unsigned)current.pagesMig,
             (unsigned)current.sosMig, (unsigned)current.gpsRest, (unsigned)current.wifiLoc);
    f.printf("lightoff=%u\n", (unsigned)current.lightOff);
    f.printf("live=%u\nliveevery=%u\nliveurl=%s\nlivename=%s\n", (unsigned)current.liveOn, (unsigned)current.liveEvery, current.liveUrl,
             current.liveName);
    f.close();
    return true;
#else
    return false;
#endif
}

const char *radioModeName(RadioMode m)
{
    return m == RADIO_KIRA ? "Kira-Funk" : "Meshtastic";
}

uint8_t radioSyncWord()
{
#if CUSTOM_FEATURE_KIRA_RADIO
    return settings().radioMode == RADIO_KIRA ? SYNC_KIRA : SYNC_MESHTASTIC;
#else
    return SYNC_MESHTASTIC;
#endif
}

} // namespace ThinkKira
#endif
