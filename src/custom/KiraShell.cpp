// ThinkKira GAT – eigene OLED-Oberfläche, siehe KiraShell.h
// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "KiraShell.h"
#include "GPSStatus.h"
#include "KiraMessages.h"
#include "KiraTrack.h"
#include "KiraNav.h"
#include "KiraWeather.h"
#include "KiraPower.h"
#include "modules/PositionModule.h"
#include "WaypointStore.h"
#include "KiraSettings.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "Observer.h"
#include "PowerStatus.h"
#include "RTC.h"
#include "UptimeClock.h"
#include "buzz/buzz.h"
#include "concurrency/OSThread.h"
#include "input/InputBroker.h"
#include "airtime.h"
#include "modules/NodeInfoModule.h"
#include "main.h"
#include "mesh/Throttle.h"
#include "sleep.h"
#include "KiraOled.h"
#include <OLEDDisplayFonts.h>
#include <algorithm>
#include <math.h>
#include <string.h>
#include <string>
#include <time.h>
#include <vector>

#ifndef THINKKIRA_GAT_VERSION
#define THINKKIRA_GAT_VERSION "?"
#endif

namespace ThinkKira
{
void setupCmd(); // KiraCmd.cpp

// Karte: Meter pro Pixel je Zoomstufe
static uint16_t findCount = 0; // Gerät suchen (Befehl find, KiraCmd.cpp)
static uint32_t findSecs = 0;
void findRequest(uint32_t sek)
{
    findSecs = sek;
    findCount++;
}

static constexpr int MAP_ZOOMS = 6;
static constexpr uint8_t MAP_ZOOM_DEFAULT = 3;
static const float MAP_SCALES[MAP_ZOOMS] = {0.4f, 1, 2, 3, 8, 20};

static const char *L(const char *de, const char *en)
{
    return settings().lang ? en : de;
}

// ---------- T9 ----------
// Zeichen je Taste (UTF-8), Reihenfolge der Tasten wie im Tastaturtreiber: 1–9, *, 0, #
static const char *const T9[12][8] = {
    {".", ",", "?", "!", "-", ":", "'", "1"},
    {"a", "b", "c", "ä", "2"},
    {"d", "e", "f", "3"},
    {"g", "h", "i", "4"},
    {"j", "k", "l", "5"},
    {"m", "n", "o", "ö", "6"},
    {"p", "q", "r", "s", "ß", "7"},
    {"t", "u", "v", "ü", "8"},
    {"w", "x", "y", "z", "9"},
    {"*"},
    {" ", "0"},
    {"#", "@", "+", "/", "(", ")", "=", "&"},
};
static int t9Count(int k)
{
    int n = 0;
    while (n < 8 && T9[k][n])
        n++;
    return n;
}
static int keyIndex(char c) // '1'...'9', '*', '0', '#' → 0...11
{
    if (c >= '1' && c <= '9')
        return c - '1';
    return c == '*' ? 9 : c == '0' ? 10 : c == '#' ? 11 : -1;
}
static void upperUtf8(const char *in, char *out)
{
    if (!strcmp(in, "ä"))
        strcpy(out, "Ä");
    else if (!strcmp(in, "ö"))
        strcpy(out, "Ö");
    else if (!strcmp(in, "ü"))
        strcpy(out, "Ü");
    else {
        strcpy(out, in);
        if (out[0] >= 'a' && out[0] <= 'z')
            out[0] -= 32;
    }
}
// letztes UTF-8-Zeichen entfernen
static void popUtf8(char *s)
{
    size_t n = strlen(s);
    if (!n)
        return;
    n--;
    while (n && ((uint8_t)s[n] & 0xC0) == 0x80)
        n--;
    s[n] = 0;
}

// ---------- Oberfläche ----------
class Shell : private concurrency::OSThread
{
  public:
    Shell(uint8_t addr, int type) : OSThread("KiraShell")
    {
        // GAT562 hat einen SSD1306 (wie Original-Firmware); SH1106 nur, wenn im Konfigurator ausdrücklich gewählt.
        // Die automatische Erkennung hält den Controller fälschlich für SH1106 -> Streifen, Reste, abgeschnittener Rand.
        (void)type;
        disp = new KiraOled(addr, config.display.oled == meshtastic_Config_DisplayConfig_OledType_OLED_SH1106);
        // wie Meshtastic: Standard ist gedreht, „flip_screen“ dreht zurück
        disp->setFlip(!config.display.flip_screen);
        disp->setLevel(0xCF);
        disp->init();
        disp->setFont(ArialMT_Plain_10);
        lastInput = millis();
        if (inputBroker)
            inputObserver.observe(inputBroker);
        deepSleepObserver.observe(&notifyDeepSleep);
        bootUntil = millis() + 2000; // Startbild
#ifdef LED_BLUE
        pinMode(LED_BLUE, OUTPUT);
        setLed(false);
#endif
        draw();
    }

  private:
    enum Page : uint8_t { P_START, P_MSGS, P_NODES, P_NAV, P_STATUS, P_MAP, P_WEATHER, P_COUNT };
    enum View : uint8_t { V_PAGE, V_MSG, V_NODE, V_MENU, V_EDIT };
    enum MenuId : uint8_t { M_REPLY, M_SET, M_RADIO, M_LANG, M_LIGHT, M_POWER, M_NAV, M_WP_GO, M_NODE_GO, M_WP_DEL, M_NODE,
                           M_PROFILE, M_SOSKEY, M_ALARM, M_ALARM_DAYS, M_SOS, M_SOS_IN, M_MAP, M_ROUTE_GO, M_NODES };

    KiraOled *disp;
    CallbackObserver<Shell, const InputEvent *> inputObserver =
        CallbackObserver<Shell, const InputEvent *>(this, &Shell::handleInput);
    // Ausschalten (Menü, App, Akku leer): der nRF52 lässt die Versorgung an, das OLED würde sonst weiterleuchten
    CallbackObserver<Shell, void *> deepSleepObserver = CallbackObserver<Shell, void *>(this, &Shell::beforeDeepSleep);
    int beforeDeepSleep(void *)
    {
        on = false;
        setLed(false);
        disp->powerOff();
        return 0;
    }

    Page page = P_START;
    View view = V_PAGE;
    int sel[P_COUNT] = {0};
    // Karte
    uint8_t mapZoom = MAP_ZOOM_DEFAULT;
    uint32_t lastPurge = 0;
    bool mapFree = false, mapPan = false, mapCourseUp = false;
    int32_t mapLat = 0, mapLon = 0, followLat = 0, followLon = 0;
    int scroll = 0;
    bool on = true, dirty = true;
    uint32_t lastInput = 0, lastDraw = 0, lastSeenMsg = 0;
    char toast[48] = {0};
    uint32_t bootUntil = 0;
    bool offScreen = false;
    // SOS (eigenes): Countdown, dann senden und wiederholen (sosDelay, sosRepeat)
    enum SosState : uint8_t { SOS_OFF, SOS_COUNT, SOS_ON };
    SosState sos = SOS_OFF;
    uint32_t sosStart = 0, sosLast = 0;
    uint16_t sosCount = 0, sosSeen = 0;
    uint32_t sosInFrom = 0;
    // Wecker
    bool alarmRing = false;
    uint32_t alarmStart = 0, alarmBeep = 0, alarmMinute = 0;
    uint32_t findUntil = 0, findBeep = 0; // Gerät suchen: piepen und blinken bis dann
    uint16_t findSeen = 0;
    // LED und Schreib-Zweck
    uint32_t ledFlashUntil = 0, ledTrackAt = 0, ledBatAt = 0;
    uint32_t pluggedAt = 0; // seit wann das Kabel steckt, 0 = nicht am Strom
    bool battHinted = false;
    bool ledHadFix = false;
    int ledState = -1;
    bool editAlarm = false;
    uint32_t toastUntil = 0;

    // geöffnete Nachricht / Knoten
    int msgIdx = 0;
    uint32_t nodeNum = 0;
    // Menü
    MenuId menuId = M_REPLY;
    const char *menuTitle = "";
    std::vector<std::string> menuItems;
    std::vector<uint32_t> menuIds; // je Eintrag: Wegpunkt-ID oder Knotennummer
    int menuSel = 0;
    View menuBack = V_PAGE;
    // Schreiben
    char text[201] = {0};
    uint32_t to = NODENUM_BROADCAST;
    uint8_t channel = 0;
    int t9Key = -1, t9Idx = 0;
    uint32_t t9At = 0;
    uint8_t caseMode = 1; // 0 abc, 1 Abc, 2 ABC, 3 123
    View editBack = V_PAGE;

    // ---------- Hilfen ----------
    void showToast(const char *t, uint32_t ms = 1500)
    {
        strncpy(toast, t, sizeof(toast) - 1);
        toastUntil = millis() + ms;
        dirty = true;
    }
    static std::string nodeName(uint32_t num, bool longName = false)
    {
        if (num == NODENUM_BROADCAST)
            return L("Alle", "All");
        meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(num);
        if (n && longName && n->long_name[0])
            return n->long_name;
        if (n && n->short_name[0])
            return longName && n->long_name[0] ? n->long_name : n->short_name;
        char b[12];
        snprintf(b, sizeof(b), "!%08x", (unsigned)num);
        return b;
    }
    static void ago(uint32_t t, char *out, size_t len)
    {
        uint32_t now = getValidTime(RTCQualityDevice);
        if (!t || !now || now < t) {
            snprintf(out, len, "?");
            return;
        }
        uint32_t d = now - t;
        if (d < 60)
            snprintf(out, len, "%us", (unsigned)d);
        else if (d < 3600)
            snprintf(out, len, "%um", (unsigned)(d / 60));
        else if (d < 86400)
            snprintf(out, len, "%uh", (unsigned)(d / 3600));
        else
            snprintf(out, len, "%u%s", (unsigned)(d / 86400), L("T", "d"));
    }
    // Sekunden seit zuletzt gehört (UINT32_MAX = unbekannt). Ohne gestellte Uhr (kein GPS, kein Handy) schreibt
    // Meshtastic last_heard nicht neu, sondern merkt sich die Zeit seit dem Start: die zuerst nehmen.
    static uint32_t heardAgo(const meshtastic_NodeInfoLite *n)
    {
        uint32_t best = UINT32_MAX, up;
        if (nodeDB->kiraHeardUptime(n->num, up)) {
            uint32_t now = Time::getUptimeSecs();
            best = now >= up ? now - up : 0;
        }
        uint32_t now = getValidTime(RTCQualityDevice);
        if (n->last_heard && now) {
            uint32_t d = now >= n->last_heard ? now - n->last_heard : 0;
            if (d < best)
                best = d;
        }
        return best;
    }
    static void agoNode(const meshtastic_NodeInfoLite *n, char *out, size_t len)
    {
        uint32_t d = heardAgo(n);
        if (d == UINT32_MAX)
            snprintf(out, len, "?");
        else if (d < 60)
            snprintf(out, len, "%us", (unsigned)d);
        else if (d < 3600)
            snprintf(out, len, "%um", (unsigned)(d / 60));
        else if (d < 86400)
            snprintf(out, len, "%uh", (unsigned)(d / 3600));
        else
            snprintf(out, len, "%u%s", (unsigned)(d / 86400), L("T", "d"));
    }
    // Knoten zu lange nicht gehört (Einstellung „Knoten ausblenden nach“). Favoriten bleiben immer.
    // Unbekanntes Alter (vor dem Start gehört, Uhr noch nicht gestellt) zählt als alt: erscheint wieder, sobald er sendet.
    static bool tooOld(const meshtastic_NodeInfoLite *n)
    {
        uint16_t h = settings().nodeAge;
        if (!h || nodeInfoLiteIsFavorite(n))
            return false;
        uint32_t d = heardAgo(n);
        return d == UINT32_MAX || d > h * 3600UL;
    }
    // Knoten mit bekanntem, zu hohem Alter ganz aus der Datenbank löschen
    void purgeOldNodes()
    {
        uint16_t h = settings().nodeAge;
        if (!h)
            return;
        std::vector<NodeNum> gone;
        uint32_t me = nodeDB->getNodeNum();
        for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
            meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
            if (!n || n->num == me || nodeInfoLiteIsFavorite(n))
                continue;
            uint32_t d = heardAgo(n);
            if (d != UINT32_MAX && d > h * 3600UL)
                gone.push_back(n->num);
        }
        for (NodeNum num : gone)
            nodeDB->removeNodeByNum(num);
    }
    std::vector<meshtastic_NodeInfoLite *> nodes()
    {
        std::vector<meshtastic_NodeInfoLite *> v;
        uint32_t me = nodeDB->getNodeNum();
        for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
            meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
            if (n && n->num != me && !tooOld(n))
                v.push_back(n);
        }
        std::sort(v.begin(), v.end(), [](meshtastic_NodeInfoLite *a, meshtastic_NodeInfoLite *b) { return heardAgo(a) < heardAgo(b); });
        return v;
    }
    int listCount()
    {
        switch (page) {
        case P_MSGS:
            return (kiraMessages ? kiraMessages->count() : 0) + 1;
        case P_NODES:
            return (int)nodes().size() + 1; // + „Suchen / Liste leeren“
        case P_STATUS:
            return 6;
        default:
            return 0;
        }
    }
    // Text in Zeilen umbrechen (an Leerzeichen), höchstens maxLines
    std::vector<std::string> wrap(const char *s, int width, int maxLines)
    {
        std::vector<std::string> out;
        std::string line, word;
        auto fits = [&](const std::string &t) { return disp->getStringWidth(String(t.c_str())) <= width; };
        auto flushWord = [&]() {
            if (word.empty())
                return;
            std::string cand = line.empty() ? word : line + " " + word;
            if (fits(cand))
                line = cand;
            else {
                if (!line.empty())
                    out.push_back(line);
                line = word;
                while (!fits(line) && line.size() > 1) { // überlanges Wort hart trennen
                    size_t cut = line.size() - 1;
                    while (cut > 1 && !fits(line.substr(0, cut)))
                        cut--;
                    out.push_back(line.substr(0, cut));
                    line = line.substr(cut);
                }
            }
            word.clear();
        };
        for (const char *p = s; *p; p++) {
            if (*p == ' ' || *p == '\n') {
                flushWord();
                if (*p == '\n') {
                    out.push_back(line);
                    line.clear();
                }
            } else
                word += *p;
        }
        flushWord();
        if (!line.empty() || out.empty())
            out.push_back(line);
        if ((int)out.size() > maxLines && maxLines > 0)
            out.resize(maxLines);
        return out;
    }
    void str(int x, int y, const std::string &s) { disp->drawString(x, y, String(s.c_str())); }
    void strFit(int x, int y, const std::string &s, int width)
    {
        String t(s.c_str());
        if (disp->getStringWidth(t) <= width) {
            disp->drawString(x, y, t);
            return;
        }
        while (t.length() > 1 && disp->getStringWidth(t + "...") > width)
            t.remove(t.length() - 1);
        disp->drawString(x, y, t + "...");
    }

    // Zeile mit Text links und rechts; links wird gekürzt, damit nichts übereinander oder über den Rand läuft
    void lr(int y, const char *l, const char *r)
    {
        int rw = disp->getStringWidth(r);
        disp->setTextAlignment(TEXT_ALIGN_RIGHT);
        disp->drawString(127, y, r);
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        strFit(0, y, l, 127 - rw - 6);
    }

    static void loudBeep() // Wecker/SOS: auch bei „Töne aus“
    {
        forceTone(true);
        playLongBeep();
        forceTone(false);
    }

    // ---------- Zeichnen ----------
    int nodeCount() { return (int)nodes().size(); }
    // Seitenfolge aus dem Design (Reihenfolge, Seiten an/aus; Status immer an)
    int seq(Page *out)
    {
        int n = 0;
        for (const char *o = settings().order; *o && n < P_COUNT; o++)
            if (strchr(settings().pages, *o) && *o >= '0' && *o < '0' + P_COUNT)
                out[n++] = (Page)(*o - '0');
        if (!n)
            out[n++] = P_STATUS;
        return n;
    }
    bool pageOn(Page p)
    {
        Page s[P_COUNT];
        int n = seq(s);
        for (int i = 0; i < n; i++)
            if (s[i] == p)
                return true;
        return false;
    }
    Page stepPage(int dir)
    {
        Page s[P_COUNT];
        int n = seq(s), i = 0;
        while (i < n && s[i] != page)
            i++;
        if (i >= n)
            return s[0];
        return s[(i + n + dir) % n];
    }
    // Statuszeile: Titel links, rechts Akku-Symbol, Akku-% (oder USB), K Knoten; Linie darunter
    void statusBar(const char *title, bool dots = true)
    {
        disp->setFont(ArialMT_Plain_10);
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        disp->drawString(0, 0, title);
        int x = 128;
        const char *bar = settings().bar;
        bool bat = powerStatus && powerStatus->getHasBattery();
        int p = bat ? powerStatus->getBatteryChargePercent() : -1;
        if (p > 100)
            p = 100;
        if (strchr(bar, 'i')) {
            disp->drawRect(x - 18, 2, 15, 8);
            disp->fillRect(x - 3, 4, 2, 4);
            if (p > 0)
                disp->fillRect(x - 16, 4, (p * 11) / 100 + 1, 4);
            x -= 20;
        }
        int titleEnd = disp->getStringWidth(title) + 4;
        disp->setTextAlignment(TEXT_ALIGN_RIGHT);
        char b[4][12] = {{0}};
        if (strchr(bar, 'p'))
        {
            if (p < 0)
                snprintf(b[0], sizeof(b[0]), "USB");
            else
                snprintf(b[0], sizeof(b[0]), "%d%%", p);
        }
        if (strchr(bar, 'm'))
            snprintf(b[1], sizeof(b[1]), "N%d", kiraMessages ? kiraMessages->count() : 0);
        if (strchr(bar, 'k'))
            snprintf(b[2], sizeof(b[2]), "K%d", nodeCount());
        snprintf(b[3], sizeof(b[3]), "%s", kiraMessages && kiraMessages->unread() ? "*" : "");
        for (int i = 0; i < 4; i++) {
            if (!b[i][0])
                continue;
            int w = disp->getStringWidth(b[i]);
            if (x - w < titleEnd)
                break;
            disp->drawString(x, 0, b[i]);
            x -= w + 4;
        }
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        disp->drawHorizontalLine(0, 12, 128);
        Page sq[P_COUNT];
        int ns = seq(sq);
        if (dots) // Seitenpunkte unten
            for (int i = 0; i < ns; i++) {
                int px = 64 - ns * 4 + i * 8 + 4;
                if (sq[i] == page)
                    disp->fillCircle(px, 62, 1);
                else
                    disp->setPixel(px, 62);
            }
    }
    // Auswahlliste: 4 Zeilen à 11 px, Auswahl invertiert
    void list(const std::vector<std::string> &items, int selected)
    {
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        int first = selected > 3 ? selected - 3 : 0;
        for (int i = 0; i < 4 && first + i < (int)items.size(); i++) {
            int idx = first + i, y = 14 + i * 11;
            if (idx == selected) {
                disp->fillRect(0, y, 128, 11);
                disp->setColor(BLACK);
                strFit(2, y - 1, items[idx], 124);
                disp->setColor(WHITE);
            } else
                strFit(2, y - 1, items[idx], 124);
        }
    }
    static void age(uint32_t t, char *out, size_t n) { ago(t, out, n); }

    void drawStart()
    {
        statusBar("ThinkKira GAT");
        disp->setTextAlignment(TEXT_ALIGN_CENTER);
        int y = 14;
        char l[64];
        for (const char *w = settings().start; *w && y < 54; w++) {
            disp->setFont(ArialMT_Plain_10);
            l[0] = 0;
            switch (*w) {
            case 'n':
                disp->setFont(ArialMT_Plain_16);
                strFit(64, y, owner.long_name[0] ? owner.long_name : owner.short_name, 124);
                y += 18;
                continue;
            case 'c': {
                uint32_t t = getValidTime(RTCQualityDevice);
                if (t) {
                    time_t tt = t;
                    struct tm tm;
                    localtime_r(&tt, &tm);
                    snprintf(l, sizeof(l), "%02d:%02d  %02d.%02d.", tm.tm_hour, tm.tm_min, tm.tm_mday, tm.tm_mon + 1);
                } else
                    snprintf(l, sizeof(l), "%s", L("Uhrzeit unbekannt", "Time unknown"));
                disp->setFont(ArialMT_Plain_16);
                disp->drawString(64, y, l);
                y += 18;
                continue;
            }
            case 'k':
                snprintf(l, sizeof(l), "%s: %d", L("Knoten", "Nodes"), nodeCount());
                break;
            case 'm':
                snprintf(l, sizeof(l), "%s: %d", L("Nachrichten", "Messages"), kiraMessages ? kiraMessages->count() : 0);
                break;
            case 'l':
                if (kiraMessages && kiraMessages->count()) {
                    const KiraMessage &m = kiraMessages->get(0);
                    std::string t = (m.outgoing ? std::string(L("Ich", "Me")) : nodeName(m.from)) + ": " + m.text;
                    strFit(64, y, t, 124);
                    y += 12;
                    continue;
                }
                snprintf(l, sizeof(l), "%s", L("keine Nachricht", "no message"));
                break;
            case 's': {
                auto v = nodes();
                if (!v.empty() && v[0]->has_hops_away && v[0]->hops_away == 0)
                    snprintf(l, sizeof(l), "%s SNR %.1f", v[0]->short_name, v[0]->snr);
                else if (!v.empty())
                    snprintf(l, sizeof(l), "%s", v[0]->short_name);
                else
                    snprintf(l, sizeof(l), "%s", L("noch kein Signal", "no signal yet"));
                break;
            }
            case 'b': {
                int mv = powerStatus ? powerStatus->getBatteryVoltageMv() : 0;
                if (powerStatus && powerStatus->getHasBattery())
                    snprintf(l, sizeof(l), "%s: %d.%02d V  %d%%", L("Akku", "Battery"), mv / 1000, (mv % 1000) / 10,
                             powerStatus->getBatteryChargePercent());
                else
                    snprintf(l, sizeof(l), "%s", L("Akku: keiner (USB)", "Battery: none (USB)"));
                break;
            }
            case 'u': {
                uint32_t up = millis() / 60000;
                snprintf(l, sizeof(l), "%s: %luh%02lum", L("Laufzeit", "Uptime"), (unsigned long)(up / 60), (unsigned long)(up % 60));
                break;
            }
            case 'h':
                snprintf(l, sizeof(l), "%s", L("Mitte = Ping", "Center = ping"));
                break;
            }
            if (l[0]) {
                disp->drawString(64, y, l);
                y += 12;
            }
        }
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
    }
    void drawMsgs()
    {
        statusBar(L("Nachrichten", "Messages"));
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        int n = kiraMessages ? kiraMessages->count() : 0;
        if (!n) {
            disp->drawString(0, 16, L("Noch keine Nachrichten.", "No messages yet."));
            disp->drawString(0, 34, L("Mitte = Antwort", "Center = reply"));
            return;
        }
        if (sel[P_MSGS] >= n)
            sel[P_MSGS] = n - 1;
        // gewählte (anfangs neueste) Nachricht groß, darunter ältere
        int y = 13;
        for (int i = sel[P_MSGS]; i < n && y < 52; i++) {
            const KiraMessage &m = kiraMessages->get(i);
            char a[8];
            ago(m.rxTime, a, sizeof(a));
            std::string head = (m.outgoing ? std::string(L("Ich", "Me")) : nodeName(m.from)) + " (" + a + ")";
            str(0, y, head);
            y += 10;
            if (i == sel[P_MSGS]) {
                auto lines = wrap(m.text, 128, 3);
                for (auto &ln : lines) {
                    str(0, y, ln);
                    y += 10;
                }
            } else {
                strFit(6, y, m.text, 122);
                y += 10;
            }
        }
    }
    void drawNodes()
    {
        statusBar(L("Knoten", "Nodes"));
        auto v = nodes();
        if (v.empty()) {
            disp->drawString(0, 16, L("Noch niemand gehört.", "Nobody heard yet."));
            lr(46, "", L("Mitte = Suchen", "Center = search"));
            return;
        }
        if (sel[P_NODES] > (int)v.size())
            sel[P_NODES] = (int)v.size();
        int first = sel[P_NODES] > 3 ? sel[P_NODES] - 3 : 0;
        for (int i = 0; i < 4 && first + i <= (int)v.size(); i++) {
            if (first + i == (int)v.size()) { // letzte Zeile: Menü
                int y = 13 + i * 12;
                bool hl = first + i == sel[P_NODES];
                if (hl) {
                    disp->fillRect(0, y + 1, 128, 12);
                    disp->setColor(BLACK);
                }
                disp->drawString(0, y, L("» Suchen / Liste leeren", "» Search / clear list"));
                disp->setColor(WHITE);
                break;
            }
            meshtastic_NodeInfoLite *k = v[first + i];
            char a[8], r[20];
            agoNode(k, a, sizeof(a));
            if (k->has_hops_away && k->hops_away > 0)
                snprintf(r, sizeof(r), "%uH %s", (unsigned)k->hops_away, a);
            else
                snprintf(r, sizeof(r), "%ddB %s", (int)k->snr, a);
            int y = 13 + i * 12;
            bool hl = first + i == sel[P_NODES];
            if (hl) {
                disp->fillRect(0, y + 1, 128, 12);
                disp->setColor(BLACK);
            }
            int rw = disp->getStringWidth(r);
            strFit(0, y, k->long_name[0] ? k->long_name : k->short_name, 124 - rw);
            disp->setTextAlignment(TEXT_ALIGN_RIGHT);
            disp->drawString(128, y, r);
            disp->setTextAlignment(TEXT_ALIGN_LEFT);
            disp->setColor(WHITE);
        }
    }
    void drawStatus()
    {
        statusBar("Status");
        char l[40], r[24];
        snprintf(l, sizeof(l), "v%s", THINKKIRA_GAT_VERSION);
        lr(13, l, radioModeName(settings().radioMode));
        uint32_t t = getValidTime(RTCQualityDevice);
        if (t) {
            time_t tt = t;
            struct tm tm;
            localtime_r(&tt, &tm);
            snprintf(l, sizeof(l), "%02d:%02d  %02d.%02d.%02d", tm.tm_hour, tm.tm_min, tm.tm_mday, tm.tm_mon + 1, tm.tm_year % 100);
        } else
            snprintf(l, sizeof(l), "%s", L("Uhrzeit ?", "Time ?"));
        snprintf(r, sizeof(r), "%d dBm", (int)config.lora.tx_power);
        lr(24, l, r);
        snprintf(l, sizeof(l), "%s %.0f%%   TX %.0f%%", L("Kanal", "Ch"), airTime ? airTime->channelUtilizationPercent() : 0.0f,
                 airTime ? airTime->utilizationTXPercent() : 0.0f);
        snprintf(r, sizeof(r), "GPS %s", !gpsStatus || !gpsStatus->getIsConnected() ? "-" : gpsStatus->getHasLock() ? "OK" : "...");
        lr(35, l, r);
        int mv = powerStatus ? powerStatus->getBatteryVoltageMv() : 0;
        uint32_t up = millis() / 60000;
        snprintf(l, sizeof(l), "%s %d.%02d V", L("Akku", "Bat"), mv / 1000, (mv % 1000) / 10);
        snprintf(r, sizeof(r), "%s %luh %02lum", L("Lauf", "Up"), (unsigned long)(up / 60), (unsigned long)(up % 60));
        lr(46, l, r);
    }
    void drawMsg() { view = V_PAGE; }

    // ---------- Wetter (WeatherNow, per Funk von einem anderen Gerät oder vom Konfigurator) ----------
    void drawWeather()
    {
        const Weather &w = weather();
        statusBar(w.valid && w.place[0] ? w.place : L("Wetter", "Weather"));
        char l[48], r[32];
        if (!w.valid) {
            disp->setTextAlignment(TEXT_ALIGN_CENTER);
            disp->drawString(64, 16, L("Noch keine Wetterdaten", "No weather data yet"));
            disp->drawString(64, 28, weatherAskedMs() ? L("angefragt ...", "requested ...") : L("Mitte = abfragen", "Center = request"));
            disp->setTextAlignment(TEXT_ALIGN_LEFT);
            return;
        }
        disp->setFont(ArialMT_Plain_16);
        if (w.temp != WX_NONE)
            snprintf(l, sizeof(l), "%d°", w.temp);
        else
            snprintf(l, sizeof(l), "-");
        disp->drawString(0, 13, l);
        disp->setFont(ArialMT_Plain_10);
        disp->setTextAlignment(TEXT_ALIGN_RIGHT);
        disp->drawString(127, 13, w.desc);
        r[0] = 0;
        if (w.tmin != WX_NONE && w.tmax != WX_NONE)
            snprintf(r, sizeof(r), "%d/%d°", w.tmin, w.tmax);
        if (w.feel != WX_NONE)
            snprintf(l, sizeof(l), L("gef. %d°  %s", "feels %d°  %s"), w.feel, r);
        else
            snprintf(l, sizeof(l), "%s", r);
        disp->drawString(127, 23, l);
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        // Wind, Feuchte | Uhrzeit der Daten
        l[0] = 0;
        if (w.wind != WX_NONE)
            snprintf(l, sizeof(l), "%s %d km/h", L("Wind", "Wind"), w.wind);
        if (w.hum != WX_NONE)
            snprintf(l + strlen(l), sizeof(l) - strlen(l), "  %d%%", w.hum);
        r[0] = 0;
        if (w.time) {
            time_t tt = w.time;
            struct tm tm;
            localtime_r(&tt, &tm);
            snprintf(r, sizeof(r), "%02d:%02d", tm.tm_hour, tm.tm_min);
        }
        lr(33, l, r);
        if (w.rainText[0])
            strFit(0, 43, w.rainText, 127);
        else if (w.risk != WX_NONE) {
            snprintf(l, sizeof(l), L("Regenrisiko heute %d%%", "Rain chance today %d%%"), w.risk);
            disp->drawString(0, 43, l);
        }
        // Regen der nächsten 2 Std.: 24 Balken à 5 min
        int n = strlen(w.bars);
        disp->drawHorizontalLine(4, 60, 120);
        for (int i = 0; i < n && i < 24; i++) {
            int h = w.bars[i] - '0';
            if (h > 0)
                disp->fillRect(4 + i * 5, 60 - h, 4, h);
        }
        for (int m = 0; m <= 24; m += 6) // Striche alle 30 min
            disp->setPixel(4 + m * 5 - (m == 24 ? 1 : 0), 61);
    }

    // ---------- Karte: Position, Wegpunkte, Ziel und laufender Track (ohne Kartenhintergrund, kein Speicher-Chip) ----------
    // Kartenmitte: frei verschoben, sonst eigene Position, sonst Mitte der Karte
    bool mapCenter(int32_t &lat, int32_t &lon)
    {
        if (mapFree) {
            lat = mapLat;
            lon = mapLon;
            return true;
        }
        if (localPosition.latitude_i || localPosition.longitude_i) {
            if (settings().mapFollow == 0 || !(followLat || followLon)) {
                followLat = localPosition.latitude_i;
                followLon = localPosition.longitude_i;
            }
            lat = followLat;
            lon = followLon;
            return true;
        }
        return false;
    }
    void mapCenterHere()
    {
        followLat = localPosition.latitude_i;
        followLon = localPosition.longitude_i;
        mapCenter(mapLat, mapLon);
    }
    static float metersBetween(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2)
    {
        float dy = (la2 - la1) * 1e-7f * 110540.0f;
        float dx = (lo2 - lo1) * 1e-7f * 111320.0f * cosf(la1 * 1e-7f * (float)M_PI / 180);
        return sqrtf(dx * dx + dy * dy);
    }
    void drawMap()
    {
        const int top = 13, cx = 64, cy = top + (64 - top) / 2;
        const float scale = MAP_SCALES[mapZoom];
        char b[48];
        int32_t cLat, cLon;
        bool have = mapCenter(cLat, cLon);
        const NavInfo &ni = navInfo();
        const float rot = (mapCourseUp && ni.moving && !mapFree) ? ni.course * (float)M_PI / 180 : 0;
        const float cosLat = cosf(cLat * 1e-7f * (float)M_PI / 180);
        const float sr = sinf(rot), cr = cosf(rot);
        auto toScreen = [&](double lat, double lon, int16_t &x, int16_t &y) {
            float dx = (float)((lon - cLon * 1e-7) * 111320.0 * cosLat) / scale;
            float dy = (float)((lat - cLat * 1e-7) * 110540.0) / scale;
            float rx = dx * cr - dy * sr, ry = dx * sr + dy * cr;
            rx = std::max(-2000.0f, std::min(2000.0f, rx));
            ry = std::max(-2000.0f, std::min(2000.0f, ry));
            x = cx + (int16_t)rx;
            y = cy - (int16_t)ry;
        };
        disp->setFont(ArialMT_Plain_10);
        if (!have) {
            strFit(0, 24, L("Noch keine Position.", "No position yet."), 128);
            strFit(0, 36, L("GPS wird gesucht …", "Searching GPS …"), 128);
        } else {
            // Wegpunkte und Linie zum Ziel
            for (const auto &w : waypointStore.getWaypoints()) {
                int16_t x, y;
                toScreen(w.waypoint.latitude_i * 1e-7, w.waypoint.longitude_i * 1e-7, x, y);
                if (x > 1 && x < 126 && y > top && y < 62) {
                    disp->setColor(BLACK);
                    disp->fillRect(x - 2, y - 2, 5, 5);
                    disp->setColor(WHITE);
                    disp->drawRect(x - 2, y - 2, 5, 5);
                    disp->setPixel(x, y);
                }
            }
            // laufender Track als Linie
            if (runningTrack() >= 0) {
                uint32_t n = runningTrackPoints();
                int32_t la, lo;
                uint32_t tm;
                int16_t px = 0, py = 0;
                for (uint32_t i = 0; i < n && trackRead((uint16_t)runningTrack(), i, la, lo, tm); i++) {
                    int16_t x, y;
                    toScreen(la * 1e-7, lo * 1e-7, x, y);
                    if (i)
                        disp->drawLine(px, py, x, y);
                    px = x;
                    py = y;
                }
            }
            const Target &tg = navTarget();
            if (tg.kind != TARGET_NONE && ni.havePos) {
                int16_t x1, y1, x2, y2;
                toScreen(localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7, x1, y1);
                toScreen(tg.lat * 1e-7, tg.lon * 1e-7, x2, y2);
                for (int k = 0; k < 20; k += 2)
                    disp->drawLine(x1 + (x2 - x1) * k / 20, y1 + (y2 - y1) * k / 20, x1 + (x2 - x1) * (k + 1) / 20,
                                   y1 + (y2 - y1) * (k + 1) / 20);
                disp->drawCircle(x2, y2, 4);
            }
            // eigene Position
            if (localPosition.latitude_i || localPosition.longitude_i) {
                int16_t x, y;
                toScreen(localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7, x, y);
                disp->setColor(BLACK);
                disp->fillCircle(x, y, 4);
                disp->setColor(WHITE);
                disp->drawCircle(x, y, 4);
                disp->fillCircle(x, y, 1);
                if (ni.moving) { // Laufrichtung: Spitze vor dem Punkt
                    float a = ni.course * (float)M_PI / 180 - rot;
                    float dx = sinf(a), dy = -cosf(a);
                    int16_t tx = x + (int16_t)(dx * 12), ty = y + (int16_t)(dy * 12);
                    int16_t bx = x + (int16_t)(dx * 6), by = y + (int16_t)(dy * 6);
                    int16_t qx = (int16_t)(-dy * 4), qy = (int16_t)(dx * 4);
                    disp->fillTriangle(tx, ty, bx + qx, by + qy, bx - qx, by - qy);
                }
            }
            if (mapFree) { // Fadenkreuz in der Mitte
                disp->drawLine(cx - 5, cy, cx + 5, cy);
                disp->drawLine(cx, cy - 5, cx, cy + 5);
            }
        }
        // Kopfzeile, Maßstab (25 Pixel)
        disp->setColor(BLACK);
        disp->fillRect(0, 0, 128, 13);
        disp->fillRect(0, 56, 34, 8);
        disp->setColor(WHITE);
        if (mapPan)
            snprintf(b, sizeof(b), "%s", L("Verschieben", "Move"));
        else
            snprintf(b, sizeof(b), "%s %s%s", L("Karte", "Map"), formatDistance(scale * 25).c_str(), rot != 0 ? " ^" : "");
        statusBar(b, false);
        disp->drawLine(3, 61, 28, 61);
        disp->drawLine(3, 58, 3, 63);
        disp->drawLine(28, 58, 28, 63);
    }
    void openMapMenu()
    {
        static const char *const FOLLOW_DE[] = {"immer", "am Rand", "nie"}, *const FOLLOW_EN[] = {"always", "at edge", "never"};
        std::vector<std::string> it = {L("Karte verschieben", "Move map"), L("Hineinzoomen", "Zoom in"), L("Herauszoomen", "Zoom out"),
                                       L("Zur eigenen Position", "To my position"),
                                       mapCourseUp ? L("Ausrichtung: Laufrichtung", "Orientation: course up")
                                                   : L("Ausrichtung: Norden oben", "Orientation: north up"),
                                       std::string(L("Karte folgt: ", "Map follows: ")) +
                                           (settings().lang ? FOLLOW_EN : FOLLOW_DE)[settings().mapFollow % 3],
                                       L("Wegpunkt in Kartenmitte", "Waypoint at center"), L("Hierhin navigieren", "Navigate here"), backItem()};
        openMenu(M_MAP, L("Karte", "Map"), it, V_PAGE);
    }
    void mapMenuSelect(int i)
    {
        view = V_PAGE;
        switch (i) {
        case 0:
            if (!mapFree)
                mapCenterHere();
            mapFree = mapPan = true;
            break;
        case 1:
            if (mapZoom > 0)
                mapZoom--;
            break;
        case 2:
            if (mapZoom < MAP_ZOOMS - 1)
                mapZoom++;
            break;
        case 3:
            mapFree = mapPan = false;
            followLat = followLon = 0;
            break;
        case 4:
            mapCourseUp = !mapCourseUp;
            showToast(mapCourseUp ? L("Karte: in Laufrichtung", "Map: course up") : L("Karte: Norden oben", "Map: north up"));
            break;
        case 5:
            settings().mapFollow = (settings().mapFollow + 1) % 3;
            saveSettings();
            followLat = followLon = 0;
            openMapMenu();
            menuSel = 5;
            break;
        case 6:
        case 7: {
            int32_t la, lo;
            if (!mapCenter(la, lo)) {
                showToast(L("Keine Kartenmitte", "No map center"));
                break;
            }
            if (i == 6) {
                char n[20];
                snprintf(n, sizeof(n), "Karte %02u", (unsigned)(waypointStore.getWaypoints().size() + 1));
                std::string name;
                showToast(navAddAt(n, la, lo, name) ? (std::string(L("Gespeichert: ", "Saved: ")) + name).c_str()
                                                    : L("Speichern nicht möglich", "Cannot save"));
            } else {
                navSetPoint(L("Kartenpunkt", "Map point"), la, lo);
                mapPan = false;
                showToast(L("Navigation zur Kartenmitte", "Navigating to map center"));
            }
            break;
        }
        default:
            break;
        }
    }
    // Navi: Pfeil zum Ziel (beim Gehen relativ zur Laufrichtung, im Stand Norden oben), Entfernung; ohne Ziel GPS-Werte
    void drawNav()
    {
        statusBar("Navi");
        const NavInfo &ni = navInfo();
        const Target &t = navTarget();
        char b[48];
        if (t.kind != TARGET_NONE && ni.haveTarget) {
            const int cx = 22, cy = 37, r = 20;
            disp->drawCircle(cx, cy, r);
            float a = (ni.moving ? ni.bearing - ni.course : ni.bearing) * (float)M_PI / 180.0f;
            float sx = sinf(a), cy2 = -cosf(a);
            int tx = cx + (int)(sx * (r - 3)), ty = cy + (int)(cy2 * (r - 3));
            int bx = cx - (int)(sx * (r - 8)), by = cy - (int)(cy2 * (r - 8));
            int lx = cx + (int)(-cy2 * 6), ly = cy + (int)(sx * 6);
            int rx = cx - (int)(-cy2 * 6), ry = cy - (int)(sx * 6);
            disp->fillTriangle(tx, ty, lx, ly, rx, ry);
            disp->drawLine(cx, cy, bx, by);
            if (!ni.moving) { // Norden oben
                disp->setTextAlignment(TEXT_ALIGN_CENTER);
                disp->drawString(cx, cy - r - 1, "N");
            }
            disp->setTextAlignment(TEXT_ALIGN_LEFT);
            strFit(46, 13, t.name, 82);
            disp->setFont(ArialMT_Plain_16);
            disp->drawString(46, 25, formatDistance(ni.distance).c_str());
            disp->setFont(ArialMT_Plain_10);
            if (ni.moving && ni.etaSec) {
                uint32_t m = (ni.etaSec + 59) / 60;
                snprintf(b, sizeof(b), "%.1f km/h  %lu:%02lu h", ni.speedKmh, (unsigned long)(m / 60), (unsigned long)(m % 60));
            } else
                snprintf(b, sizeof(b), "%s", L("Norden oben", "North up"));
            strFit(46, 44, b, 82);
            if (trackOn()) {
                snprintf(b, sizeof(b), "Track %lu", (unsigned long)runningTrackPoints());
                disp->drawString(46, 54, b);
            }
            return;
        }
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        if (t.kind != TARGET_NONE) {
            strFit(0, 13, std::string(L("Ziel: ", "Target: ")) + t.name, 128);
            disp->drawString(0, 24, ni.havePos ? L("Ziel ohne Position", "Target has no position") : L("Warte auf GPS ...", "Waiting for GPS ..."));
            return;
        }
        bool fix = gpsStatus && gpsStatus->getHasLock();
        char r[16];
        snprintf(b, sizeof(b), "GPS %s", !gpsStatus || !gpsStatus->getIsConnected() ? L("aus", "off") : fix ? "OK" : L("sucht", "searching"));
        snprintf(r, sizeof(r), "Sat %u", gpsStatus ? (unsigned)gpsStatus->getNumSatellites() : 0);
        lr(13, b, r);
        if (ni.havePos) {
            snprintf(b, sizeof(b), "%.5f  %.5f", localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7);
            disp->drawString(0, 24, b);
            snprintf(b, sizeof(b), "%s %d m", L("Höhe", "Alt"), (int)localPosition.altitude);
            snprintf(r, sizeof(r), "%.1f km/h", ni.speedKmh);
            lr(35, b, r);
        } else
            disp->drawString(0, 24, L("Noch keine Position.", "No position yet."));
        if (trackOn())
            snprintf(b, sizeof(b), "Track: %lu P", (unsigned long)runningTrackPoints());
        else
            snprintf(b, sizeof(b), "%s: %u", L("Wegpunkte", "Waypoints"), (unsigned)waypointStore.getWaypoints().size());
        lr(46, b, L("Mitte = Menü", "Center = menu"));
    }
    static std::string ageName(uint16_t h)
    {
        if (!h)
            return L("nie", "never");
        char b[16];
        if (h < 48)
            snprintf(b, sizeof(b), "%u h", (unsigned)h);
        else
            snprintf(b, sizeof(b), "%u %s", (unsigned)(h / 24), L("Tage", "days"));
        return b;
    }
    void openNodesMenu()
    {
        std::vector<std::string> it = {L("Knoten suchen", "Search nodes"), L("Liste leeren", "Clear list"),
                                       std::string(L("Ausblenden nach: ", "Hide after: ")) + ageName(settings().nodeAge),
                                       backItem()};
        openMenu(M_NODES, L("Knoten", "Nodes"), it, V_PAGE);
    }
    void nodesMenuSelect(int i)
    {
        static const uint16_t AGES[] = {1, 6, 24, 72, 168, 0};
        view = V_PAGE;
        if (i == 0) {
            // eigene Knoteninfo mit Bitte um Antwort: Knoten in Reichweite melden sich
            bool ok = nodeInfoModule && nodeInfoModule->sendOurNodeInfo(NODENUM_BROADCAST, true, 0, true);
            showToast(ok ? L("Suche gesendet", "Search sent") : L("Gerade nicht möglich", "Not possible now"));
        } else if (i == 1) {
            nodeDB->resetNodes(true); // Favoriten bleiben
            sel[P_NODES] = 0;
            showToast(L("Liste geleert", "List cleared"));
        } else if (i == 2) {
            uint16_t cur = settings().nodeAge, next = AGES[0];
            for (size_t k = 0; k < sizeof(AGES) / sizeof(AGES[0]); k++)
                if (AGES[k] == cur) {
                    next = AGES[(k + 1) % (sizeof(AGES) / sizeof(AGES[0]))];
                    break;
                }
            settings().nodeAge = next;
            saveSettings();
            openNodesMenu();
            menuSel = 2;
        }
    }
    void drawNode()
    {
        meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(nodeNum);
        if (!n) {
            view = V_PAGE;
            return;
        }
        statusBar(n->short_name[0] ? n->short_name : "?", false);
        char b[48], a[8];
        strFit(0, 13, n->long_name[0] ? n->long_name : n->short_name, 128);
        snprintf(b, sizeof(b), "!%08x", (unsigned)n->num);
        disp->drawString(0, 24, b);
        agoNode(n, a, sizeof(a));
        if (n->has_hops_away)
            snprintf(b, sizeof(b), "SNR %.1f  %uH  %s", n->snr, (unsigned)n->hops_away, a);
        else
            snprintf(b, sizeof(b), "SNR %.1f  %s", n->snr, a);
        disp->drawString(0, 35, b);
        meshtastic_PositionLite pos;
        float d = nodeDB->copyNodePosition(n->num, pos) ? distanceTo(pos.latitude_i, pos.longitude_i) : -1;
        lr(46, d >= 0 ? formatDistance(d).c_str() : "", L("Mitte = Menü", "Center = menu"));
    }
    void drawMenu()
    {
        statusBar(menuTitle, false);
        list(menuItems, menuSel);
    }
    void drawEdit()
    {
        disp->setFont(ArialMT_Plain_10);
        std::string t = editAlarm ? std::string(L("Weckzeit HHMM", "Alarm HHMM")) : std::string(L("An ", "To ")) + nodeName(to);
        strFit(0, 0, t, 90);
        static const char *const modes[] = {"abc", "Abc", "ABC", "123"};
        disp->setTextAlignment(TEXT_ALIGN_RIGHT);
        char b[16];
        snprintf(b, sizeof(b), "%s %d", modes[caseMode], (int)(200 - strlen(text)));
        disp->drawString(128, 0, b);
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        disp->drawHorizontalLine(0, 12, 128);
        std::string s = std::string(text) + (t9Key >= 0 ? "" : "_");
        auto lines = wrap(s.c_str(), 124, 0);
        int first = (int)lines.size() > 4 ? (int)lines.size() - 4 : 0;
        for (int i = 0; i < 4 && first + i < (int)lines.size(); i++) {
            const std::string &ln = lines[first + i];
            int y = 13 + i * 12;
            str(0, y, ln);
            // das gerade getippte Zeichen (Mehrfach-Tippen läuft noch) unterstreichen
            if (t9Key >= 0 && first + i == (int)lines.size() - 1 && !ln.empty()) {
                std::string last = ln;
                popUtf8(&last[0]);
                last.resize(strlen(last.c_str()));
                int x0 = disp->getStringWidth(String(last.c_str()));
                int x1 = disp->getStringWidth(String(ln.c_str()));
                disp->drawHorizontalLine(x0, y + 12, x1 - x0 > 2 ? x1 - x0 : 3);
            }
        }
    }
    void bigCentered(const char *l1, const char *l2)
    {
        disp->setTextAlignment(TEXT_ALIGN_CENTER);
        disp->setFont(ArialMT_Plain_16);
        disp->drawString(64, 14, l1);
        disp->setFont(ArialMT_Plain_10);
        disp->drawString(64, 38, l2);
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
    }

    void draw()
    {
        if (!on)
            return;
        disp->clear();
        disp->setColor(WHITE);
        disp->setFont(ArialMT_Plain_10);
        if (bootUntil && millis() < bootUntil) {
            bigCentered("ThinkKira GAT", "v" THINKKIRA_GAT_VERSION);
        } else if (findUntil) {
            bigCentered(L("Gesucht!", "Found me?"), L("Hier bin ich", "Here I am"));
            disp->drawString(64 - disp->getStringWidth(L("Taste = aus", "Key = off")) / 2, 50, L("Taste = aus", "Key = off"));
        } else if (alarmRing) {
            char b[24];
            snprintf(b, sizeof(b), "%02u:%02u", settings().alarmH, settings().alarmM);
            bigCentered(L("Wecker", "Alarm"), b);
            disp->drawString(64 - disp->getStringWidth(L("Taste = aus", "Key = off")) / 2, 50, L("Taste = aus", "Key = off"));
        } else if (sos != SOS_OFF && view != V_MENU) {
            char b[40];
            if (sos == SOS_COUNT) {
                const uint32_t total = settings().sosDelay * 1000UL;
                uint32_t left = (total - std::min<uint32_t>(total, millis() - sosStart) + 999) / 1000;
                snprintf(b, sizeof(b), L("SOS in %lu s", "SOS in %lu s"), (unsigned long)left);
                bigCentered(b, L("Taste = Abbruch", "Key = cancel"));
            } else {
                snprintf(b, sizeof(b), L("%u× gesendet  Mitte = Menü", "sent %u×  Center = menu"), sosCount);
                bigCentered(L("SOS aktiv", "SOS active"), b);
            }
        } else if (offScreen) {
            bigCentered(L("Aus", "Off"), L("Taste drücken = an", "Press button = on"));
        } else if (toastUntil && millis() < toastUntil) { // Hinweis groß in der Mitte
            disp->setTextAlignment(TEXT_ALIGN_CENTER);
            disp->setFont(ArialMT_Plain_16);
            disp->drawStringMaxWidth(64, 18, 124, toast);
            disp->setTextAlignment(TEXT_ALIGN_LEFT);
        } else {
            bootUntil = 0;
            toastUntil = 0;
            switch (view) {
            case V_MSG:
                drawMsg();
                break;
            case V_NODE:
                drawNode();
                break;
            case V_MENU:
                drawMenu();
                break;
            case V_EDIT:
                drawEdit();
                break;
            default:
                if (page == P_START)
                    drawStart();
                else if (page == P_MSGS)
                    drawMsgs();
                else if (page == P_NODES)
                    drawNodes();
                else if (page == P_NAV)
                    drawNav();
                else if (page == P_MAP)
                    drawMap();
                else if (page == P_WEATHER)
                    drawWeather();
                else
                    drawStatus();
            }
        }
        disp->display();
        lastDraw = millis();
        dirty = false;
    }

    void setOn(bool v)
    {
        if (v == on)
            return;
        on = v;
        if (v) {
            disp->powerOn();
            dirty = true;
        } else
            disp->powerOff();
    }

    // ---------- Aktionen ----------
    void openMenu(MenuId id, const char *title, std::vector<std::string> items, View back)
    {
        menuId = id;
        menuTitle = title;
        menuItems = items;
        menuSel = 0;
        menuBack = back;
        view = V_MENU;
    }
    void openReply(uint32_t target, uint8_t ch, View back)
    {
        to = target;
        channel = ch;
        std::vector<std::string> items;
        const char *r = settings().replies;
        while (*r) {
            const char *e = strchr(r, ';');
            size_t n = e ? (size_t)(e - r) : strlen(r);
            if (n)
                items.push_back(std::string(r, n));
            r += n + (e ? 1 : 0);
        }
        items.push_back(L("Text schreiben ...", "Write text ..."));
        items.push_back(L("« Zurück", "« Back"));
        openMenu(M_REPLY, L("Antwort wählen", "Choose reply"), items, back);
    }
    static const char *daysName(uint8_t d)
    {
        return d == 0x1F ? L("Mo-Fr", "Mon-Fri") : d == 0x7F ? L("täglich", "daily") : d == 0x60 ? L("Sa+So", "Sat+Sun") : d == 0 ? L("einmalig", "once") : L("eigene", "custom");
    }
    static const char *sosKeyName(uint8_t k)
    {
        static const char *const n[] = {"-", "# lang", "* lang", "0 lang"};
        return k == 0 ? L("aus", "off") : n[k % 4];
    }
    void statusItems(std::vector<std::string> &items)
    {
        char b[48];
        int mv = powerStatus ? powerStatus->getBatteryVoltageMv() : 0;
        if (powerStatus && powerStatus->getHasBattery())
            snprintf(b, sizeof(b), "%s %d%% (%d.%02d V)", L("Akku", "Battery"), powerStatus->getBatteryChargePercent(), mv / 1000,
                     (mv % 1000) / 10);
        else
            snprintf(b, sizeof(b), "%s", L("Akku: kein Wert", "Battery: no value"));
        items.push_back(b);
        snprintf(b, sizeof(b), "%s: %s", L("Funk", "Radio"), radioModeName(settings().radioMode));
        items.push_back(b);
        snprintf(b, sizeof(b), "%s: %s", L("Sprache", "Language"), settings().lang ? "English" : "Deutsch");
        items.push_back(b);
        static const char *const lo[] = {"15 s", "30 s", "1 min", "5 min", "-", "2 min", "10 min"};
        snprintf(b, sizeof(b), "%s: %s", L("Anzeige aus", "Screen off"),
                 settings().lightOff == 4 ? L("nie", "never") : lo[settings().lightOff % LIGHT_OFF_COUNT]);
        items.push_back(b);
        snprintf(b, sizeof(b), "%s: %s", L("Töne", "Sounds"), settings().beep ? L("an", "on") : L("aus", "off"));
        items.push_back(b);
        snprintf(b, sizeof(b), "%s: %s", L("Energie", "Power"), profileName(currentProfile()));
        items.push_back(b);
        snprintf(b, sizeof(b), "%s: %s", L("SOS-Taste", "SOS key"), sosKeyName(settings().sosKey));
        items.push_back(b);
        snprintf(b, sizeof(b), "%s: %s", L("LED-Hinweise", "LED hints"), settings().leds ? L("an", "on") : L("aus", "off"));
        items.push_back(b);
        snprintf(b, sizeof(b), "%s: %s", L("Wecker", "Alarm"), alarmText().c_str());
        items.push_back(b);
        snprintf(b, sizeof(b), "%s", L("Neustart / Aus", "Restart / Off"));
        items.push_back(b);
        snprintf(b, sizeof(b), "%s: %s", L("Akku-Hinweis", "Battery hint"), settings().battNote ? L("nach 4 h", "after 4 h") : L("aus", "off"));
        items.push_back(b);
    }
    std::string alarmText()
    {
        if (!settings().alarmOn)
            return L("aus", "off");
        char b[32];
        snprintf(b, sizeof(b), "%02u:%02u %s", settings().alarmH, settings().alarmM, daysName(settings().alarmDays));
        return b;
    }
    void openAlarm()
    {
        char t[24];
        snprintf(t, sizeof(t), "%s: %02u:%02u", L("Zeit", "Time"), settings().alarmH, settings().alarmM);
        std::vector<std::string> it = {std::string(L("Wecker: ", "Alarm: ")) + (settings().alarmOn ? L("an", "on") : L("aus", "off")), t,
                                       std::string(L("Tage: ", "Days: ")) + daysName(settings().alarmDays), backItem()};
        int keep = menuId == M_ALARM ? menuSel : 0;
        openMenu(M_ALARM, L("Wecker", "Alarm"), it, V_PAGE);
        menuSel = keep;
    }
    void reopenSettings(int idx)
    {
        menuId = M_SET;
        menuSel = idx;
        openSettings();
    }
    std::string backItem() { return L("« Zurück", "« Back"); }
    // Navi-Menü: Einträge je nach Lage, navActs sagt, was hinter jedem Eintrag steckt
    enum NavAct : uint8_t { NA_WP_GO, NA_NODE_GO, NA_ROUTE, NA_WP_HERE, NA_WP_DEL, NA_TRACK, NA_CLEAR, NA_BACK };
    std::vector<uint8_t> navActs;
    void openNavMenu()
    {
        std::vector<std::string> it;
        navActs.clear();
        auto add = [&](NavAct a, const char *t) {
            it.push_back(t);
            navActs.push_back(a);
        };
        add(NA_WP_GO, L("Wegpunkt als Ziel", "Go to waypoint"));
        add(NA_NODE_GO, L("Knoten als Ziel", "Go to node"));
        if (!navRoutes().empty())
            add(NA_ROUTE, L("Route abfahren", "Follow route"));
        add(NA_WP_HERE, L("Wegpunkt hier speichern", "Save waypoint here"));
        add(NA_WP_DEL, L("Wegpunkt löschen", "Delete waypoint"));
        add(NA_TRACK, trackOn() ? L("Track beenden", "Stop track") : L("Track aufzeichnen", "Record track"));
        if (navTarget().kind != TARGET_NONE)
            add(NA_CLEAR, navRouteNo() >= 0 ? L("Route beenden", "Stop route") : L("Ziel aufheben", "Clear target"));
        it.push_back(backItem());
        navActs.push_back(NA_BACK);
        openMenu(M_NAV, "Navi", it, V_PAGE);
    }
    void openRoutes()
    {
        std::vector<std::string> it;
        for (const Route &r : navRoutes())
            it.push_back(std::string(r.name) + "  " + std::to_string(r.pts.size()) + " P");
        it.push_back(backItem());
        openMenu(M_ROUTE_GO, L("Route wählen", "Choose route"), it, V_PAGE);
    }
    // Wegpunkte, nächster zuerst
    void openWaypoints(MenuId id)
    {
        std::vector<std::pair<float, const StoredWaypoint *>> v;
        for (const auto &w : waypointStore.getWaypoints())
            v.push_back({distanceTo(w.waypoint.latitude_i, w.waypoint.longitude_i), &w});
        std::sort(v.begin(), v.end(), [](const std::pair<float, const StoredWaypoint *> &a, const std::pair<float, const StoredWaypoint *> &b) {
            return (a.first < 0 ? 1e12f : a.first) < (b.first < 0 ? 1e12f : b.first);
        });
        std::vector<std::string> it;
        std::vector<uint32_t> ids;
        for (auto &e : v) {
            it.push_back(std::string(e.second->waypoint.name[0] ? e.second->waypoint.name : "?") + "  " + formatDistance(e.first));
            ids.push_back(e.second->waypoint.id);
        }
        if (it.empty()) {
            showToast(L("Keine Wegpunkte", "No waypoints"));
            return;
        }
        it.push_back(backItem());
        openMenu(id, id == M_WP_GO ? L("Ziel wählen", "Choose target") : L("Löschen", "Delete"), it, V_PAGE);
        menuIds = ids;
    }
    void openNodeTargets()
    {
        std::vector<std::string> it;
        std::vector<uint32_t> ids;
        for (auto *n : nodes()) {
            meshtastic_PositionLite pos;
            if (!nodeDB->copyNodePosition(n->num, pos) || (!pos.latitude_i && !pos.longitude_i))
                continue;
            it.push_back(std::string(n->long_name[0] ? n->long_name : n->short_name) + "  " +
                         formatDistance(distanceTo(pos.latitude_i, pos.longitude_i)));
            ids.push_back(n->num);
        }
        if (it.empty()) {
            showToast(L("Kein Knoten mit Position", "No node with position"));
            return;
        }
        it.push_back(backItem());
        openMenu(M_NODE_GO, L("Ziel wählen", "Choose target"), it, V_PAGE);
        menuIds = ids;
    }
    void goNav(const char *what)
    {
        page = P_NAV;
        view = V_PAGE;
        char b[48];
        snprintf(b, sizeof(b), "%s %s", L("Ziel:", "Target:"), what);
        showToast(b);
    }
    void openSettings()
    {
        std::vector<std::string> items;
        statusItems(items);
        items.push_back(L("« Zurück", "« Back"));
        int keep = menuId == M_SET ? menuSel : 0;
        openMenu(M_SET, L("Einstellungen", "Settings"), items, V_PAGE);
        menuSel = keep < (int)items.size() ? keep : 0;
    }
    void startEdit(View back)
    {
        text[0] = 0;
        t9Key = -1;
        caseMode = 1;
        editAlarm = false;
        editBack = back;
        view = V_EDIT;
    }
    void sendText(const char *t)
    {
        if (!*t)
            return;
        bool ok = kiraMessages && kiraMessages->send(t, to, channel);
        showToast(ok ? L("Gesendet", "Sent") : L("Senden fehlgeschlagen", "Send failed"));
    }
    void menuSelect()
    {
        int i = menuSel;
        switch (menuId) {
        case M_REPLY: {
            int n = (int)menuItems.size();
            if (i == n - 2)
                startEdit(menuBack);
            else {
                view = menuBack;
                if (i < n - 2)
                    sendText(menuItems[i].c_str());
            }
            return;
        }
        case M_SET:
            statusSelect();
            return;
        case M_MAP:
            mapMenuSelect(i);
            return;
        case M_NAV: {
            uint8_t a = i < (int)navActs.size() ? navActs[i] : NA_BACK;
            if (a == NA_WP_GO)
                openWaypoints(M_WP_GO);
            else if (a == NA_NODE_GO)
                openNodeTargets();
            else if (a == NA_ROUTE)
                openRoutes();
            else if (a == NA_WP_HERE) {
                std::string name;
                view = V_PAGE;
                showToast(navAddHere(name) ? (std::string(L("Gespeichert: ", "Saved: ")) + name).c_str()
                                           : L("Keine GPS-Position", "No GPS position"));
            } else if (a == NA_WP_DEL)
                openWaypoints(M_WP_DEL);
            else if (a == NA_TRACK) {
                bool on = !trackOn();
                view = V_PAGE;
                if (!setTracking(on))
                    showToast(L("Kein Speicher für Tracks", "No storage for tracks"));
                else
                    showToast(on ? L("Track läuft", "Track started") : L("Track beendet", "Track stopped"));
            } else if (a == NA_CLEAR) {
                bool route = navRouteNo() >= 0;
                navClear();
                view = V_PAGE;
                showToast(route ? L("Route beendet", "Route stopped") : L("Ziel aufgehoben", "Target cleared"));
            } else
                view = V_PAGE;
            return;
        }
        case M_ROUTE_GO:
            if (i >= (int)navRoutes().size()) {
                openNavMenu();
                return;
            }
            if (navStartRoute((size_t)i))
                goNav(navTarget().name);
            else
                showToast(L("Route ist leer", "Route is empty"));
            return;
        case M_WP_GO:
        case M_WP_DEL:
        case M_NODE_GO:
            if (i >= (int)menuIds.size()) {
                openNavMenu();
                return;
            }
            if (menuId == M_WP_GO) {
                navSetWaypoint(menuIds[i]);
                goNav(navTarget().name);
            } else if (menuId == M_NODE_GO) {
                navSetNode(menuIds[i]);
                goNav(navTarget().name);
            } else {
                navRemoveWaypoint(menuIds[i]);
                view = V_PAGE;
                showToast(L("Gelöscht", "Deleted"));
            }
            return;
        case M_PROFILE:
            if (i < PROF_COUNT) {
                if (applyProfile(i)) {
                    showToast(L("Neustart ...", "Restarting ..."), 5000);
                    rebootAtMsec = millis() + 1500;
                    view = V_PAGE;
                    return;
                }
            }
            reopenSettings(5);
            return;
        case M_SOSKEY:
            settings().sosKey = i < 3 ? i + 1 : SOS_KEY_OFF;
            saveSettings();
            reopenSettings(6);
            return;
        case M_ALARM:
            if (i == 0) {
                settings().alarmOn = !settings().alarmOn;
                saveSettings();
                openAlarm();
            } else if (i == 1) {
                startEdit(V_PAGE);
                editAlarm = true;
                caseMode = 3;
                snprintf(text, sizeof(text), "%02u%02u", settings().alarmH, settings().alarmM);
            } else if (i == 2) {
                openMenu(M_ALARM_DAYS, L("Tage", "Days"), {daysName(0x1F), daysName(0x7F), daysName(0x60), daysName(0)}, V_PAGE);
            } else
                reopenSettings(8);
            return;
        case M_ALARM_DAYS: {
            static const uint8_t d[] = {0x1F, 0x7F, 0x60, 0};
            settings().alarmDays = d[i % 4];
            saveSettings();
            menuId = M_ALARM;
            menuSel = 2;
            openAlarm();
            return;
        }
        case M_SOS:
            view = V_PAGE;
            if (i == 0)
                stopSos();
            return;
        case M_SOS_IN: {
            const KiraMessageModule::Sos &so = kiraMessages->sos();
            if (i == 0) {
                std::string n = "SOS " + nodeName(sosInFrom);
                if (so.lat || so.lon)
                    navSetPoint(n.c_str(), so.lat, so.lon);
                else
                    navSetNode(sosInFrom);
                goNav(n.c_str());
            } else if (i == 1)
                openReply(sosInFrom, 0, V_PAGE);
            else
                view = V_PAGE;
            return;
        }
        case M_NODES:
            nodesMenuSelect(i);
            return;
        case M_NODE:
            if (i == 0)
                openReply(nodeNum, 0, V_NODE);
            else if (i == 1 && menuItems.size() > 2) {
                navSetNode(nodeNum);
                goNav(navTarget().name);
            } else
                view = V_NODE;
            return;
        case M_RADIO: {
            RadioMode want = i == 0 ? RADIO_KIRA : RADIO_MESHTASTIC;
            view = V_PAGE;
            if (want != settings().radioMode) {
                settings().radioMode = want;
                saveSettings();
                showToast(L("Neustart ...", "Restarting ..."), 5000);
                rebootAtMsec = millis() + 1500;
            }
            return;
        }
        case M_LANG:
            setLang(i == 1);
            menuId = M_SET;
            menuSel = 2;
            openSettings();
            return;
        case M_LIGHT:
            settings().lightOff = (uint8_t)i;
            saveSettings();
            menuId = M_SET;
            menuSel = 3;
            openSettings();
            return;
        case M_POWER:
            view = V_PAGE;
            if (i == 0) {
                showToast(L("Neustart ...", "Restarting ..."), 5000);
                rebootAtMsec = millis() + 1500;
            } else if (i == 1) {
                showToast(L("Schalte aus ...", "Shutting down ..."), 5000);
                shutdownAtMsec = millis() + 1500;
            }
            return;
        }
    }
    void statusSelect()
    {
        if (menuSel >= 11) { // Zurück
            view = V_PAGE;
            return;
        }
        switch (menuSel) {
        case 1:
            openMenu(M_RADIO, L("Funk", "Radio"), {"Kira-Funk", "Meshtastic"}, V_PAGE);
            menuSel = settings().radioMode == RADIO_KIRA ? 0 : 1;
            break;
        case 2:
            openMenu(M_LANG, L("Sprache", "Language"), {"Deutsch", "English"}, V_PAGE);
            menuSel = settings().lang;
            break;
        case 3:
            openMenu(M_LIGHT, L("Anzeige aus nach", "Screen off after"), {"15 s", "30 s", "1 min", "5 min", L("nie", "never"), "2 min", "10 min"}, V_PAGE);
            menuSel = settings().lightOff;
            break;
        case 4:
            settings().beep = !settings().beep;
            saveSettings();
            openSettings();
            break;
        case 5: {
            std::vector<std::string> it;
            for (int p = 0; p < PROF_COUNT; p++)
                it.push_back(profileName(p));
            it.push_back(backItem());
            openMenu(M_PROFILE, L("Energie", "Power"), it, V_PAGE);
            menuSel = currentProfile() < PROF_COUNT ? currentProfile() : 0;
            break;
        }
        case 6:
            openMenu(M_SOSKEY, L("SOS-Taste", "SOS key"), {sosKeyName(1), sosKeyName(2), sosKeyName(3), sosKeyName(0)}, V_PAGE);
            menuSel = settings().sosKey ? settings().sosKey - 1 : 3;
            break;
        case 7:
            settings().leds = !settings().leds;
            saveSettings();
            reopenSettings(7);
            break;
        case 8:
            menuId = M_SET;
            openAlarm();
            break;
        case 9:
            openMenu(M_POWER, L("Neustart / Aus", "Restart / Off"), {L("Neu starten", "Restart"), L("Ausschalten", "Shut down"), L("Abbrechen", "Cancel")}, V_PAGE);
            break;
        case 10:
            settings().battNote = !settings().battNote;
            saveSettings();
            reopenSettings(10);
            break;
        }
    }
    // Der Akkustand ist beim GAT am Strom nicht messbar, darum zählt die Zeit am Kabel. Einmal je Ladevorgang
    void battHintTick(uint32_t now)
    {
        if (!powerStatus || !powerStatus->getHasUSB()) {
            pluggedAt = 0;
            battHinted = false;
            return;
        }
        if (!pluggedAt)
            pluggedAt = now | 1;
        if (battHinted || !settings().battNote || sos != SOS_OFF || alarmRing || Throttle::isWithinTimespanMs(pluggedAt, 4 * 60 * 60 * 1000UL))
            return;
        battHinted = true;
        lastInput = now;
        setOn(true);
        showToast(L("4 h am Strom: abstecken", "4 h on power: unplug"), 20000);
    }

    void sendSos()
    {
        char t[160];
        if (localPosition.latitude_i || localPosition.longitude_i)
            snprintf(t, sizeof(t), "%s bei %.5f, %.5f (https://osm.org/?mlat=%.5f&mlon=%.5f)", settings().sosText,
                     localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7, localPosition.latitude_i * 1e-7,
                     localPosition.longitude_i * 1e-7);
        else
            snprintf(t, sizeof(t), "%s - Position unbekannt (kein GPS)", settings().sosText);
        if (kiraMessages)
            kiraMessages->send(t, NODENUM_BROADCAST, settings().sosChannel);
        if (positionModule)
            positionModule->sendOurPosition();
        sosLast = millis();
        sosCount++;
        loudBeep();
    }
    void stopSos()
    {
        sos = SOS_OFF;
        if (kiraMessages)
            kiraMessages->send("SOS beendet - alles in Ordnung.", NODENUM_BROADCAST, settings().sosChannel);
        showToast(L("SOS beendet", "SOS stopped"));
    }
    void setLed(bool v)
    {
#ifdef LED_BLUE
        if ((int)v != ledState) {
            ledState = v;
            digitalWrite(LED_BLUE, v ? LED_STATE_ON : !LED_STATE_ON);
        }
#endif
    }
    void ledEvent(LedEvent e, uint32_t until)
    {
        if (settings().ledMask & e)
            ledFlashUntil = until;
    }
    void ledTick(uint32_t now)
    {
        const uint8_t mask = settings().ledMask;
        const bool fix = gpsStatus && gpsStatus->getHasLock();
        if (fix && !ledHadFix)
            ledEvent(LED_FIX, now + 400);
        ledHadFix = fix;
        if ((mask & LED_TRACK) && runningTrack() >= 0 && now - ledTrackAt >= 30000) {
            ledTrackAt = now;
            ledFlashUntil = now + 100;
        }
        if ((mask & LED_LOWBAT) && powerStatus && powerStatus->getHasBattery() && !powerStatus->getHasUSB() &&
            powerStatus->getBatteryChargePercent() < 15 && now - ledBatAt >= 10000) {
            ledBatAt = now;
            ledFlashUntil = now + 100;
        }
        bool sosIn = kiraMessages && kiraMessages->sos().active && now - kiraMessages->sos().atMs < 30 * 60 * 1000UL;
        bool blink = ((mask & LED_SOS) && (sos != SOS_OFF || sosIn)) || alarmRing || findUntil;
        uint32_t ph = now % 2000;
        bool v = settings().leds && (now < ledFlashUntil || (blink && (ph < 100 || (ph >= 250 && ph < 350))));
        setLed(v);
    }
    void checkFind(uint32_t now)
    {
        if (findCount != findSeen) {
            findSeen = findCount;
            findUntil = findSecs ? now + findSecs * 1000 : 0;
            findBeep = 0;
            if (findUntil) {
                lastInput = now;
                setOn(true);
            }
            dirty = true;
        }
        if (!findUntil)
            return;
        if ((int32_t)(now - findUntil) >= 0) {
            findUntil = 0;
            dirty = true;
        } else if (now - findBeep > 1500) {
            findBeep = now;
            loudBeep();
        }
    }
    void checkAlarm(uint32_t now)
    {
        if (alarmRing) {
            if (now - alarmBeep > 1500) {
                alarmBeep = now;
                loudBeep();
            }
            if (now - alarmStart > 120000)
                alarmRing = false;
            return;
        }
        if (!settings().alarmOn)
            return;
        uint32_t t = getValidTime(RTCQualityDevice);
        if (!t || t / 60 == alarmMinute)
            return;
        time_t tt = t;
        struct tm tm;
        localtime_r(&tt, &tm);
        uint8_t d = settings().alarmDays;
        if (tm.tm_hour != settings().alarmH || tm.tm_min != settings().alarmM || (d && !(d & (1 << ((tm.tm_wday + 6) % 7)))))
            return;
        alarmMinute = t / 60;
        alarmRing = true;
        alarmStart = alarmBeep = now;
        lastInput = now;
        setOn(true);
        dirty = true;
        loudBeep();
        if (!d) { // einmalig
            settings().alarmOn = 0;
            saveSettings();
        }
    }

    // T9: Taste kurz
    void t9Press(int k)
    {
        if (caseMode == 3 || k == 9) { // 123-Modus: Ziffern direkt; * wechselt den Modus
            if (k == 9) {
                caseMode = (caseMode + 1) % 4;
                t9Key = -1;
                return;
            }
            commitT9();
            appendStr(k == 10 ? "0" : k == 11 ? "#" : T9[k][t9Count(k) - 1]);
            return;
        }
        uint32_t now = millis();
        if (k == t9Key && now - t9At < 900) {
            popUtf8(text); // Mehrfach-Tippen: vorheriges Zeichen ersetzen
            t9Idx = (t9Idx + 1) % t9Count(k);
        } else {
            commitT9();
            t9Idx = 0;
        }
        t9Key = k;
        t9At = now;
        char c[8];
        bool upper = caseMode == 2 || (caseMode == 1 && sentenceStart());
        if (upper)
            upperUtf8(T9[k][t9Idx], c);
        else
            strcpy(c, T9[k][t9Idx]);
        appendStr(c);
    }
    bool sentenceStart()
    {
        // „Abc“: groß am Anfang und nach . ! ? (mit Leerzeichen), bezogen auf den Text vor dem aktuellen Zeichen
        const char *s = text;
        int n = (int)strlen(s);
        while (n > 0 && s[n - 1] == ' ')
            n--;
        return n == 0 || s[n - 1] == '.' || s[n - 1] == '!' || s[n - 1] == '?';
    }
    void commitT9() { t9Key = -1; }
    void appendStr(const char *c)
    {
        if (strlen(text) + strlen(c) < sizeof(text))
            strcat(text, c);
    }

    // ---------- Eingabe ----------
    int handleInput(const InputEvent *e)
    {
        lastInput = millis();
        noteActivity();
        if (!on) { // erster Tastendruck weckt nur
            setOn(true);
            return 0;
        }
        if (settings().beep && e->inputEvent != INPUT_BROKER_NONE)
            playClick();
        input_broker_event ev = (input_broker_event)e->inputEvent;
        char c = (char)e->kbchar;
        dirty = true;
        if (alarmRing) { // jede Taste stellt den Wecker ab
            alarmRing = false;
            return 0;
        }
        if (findUntil) { // jede Taste beendet das Suchen
            findUntil = 0;
            return 0;
        }
        if (sos == SOS_COUNT) { // jede Taste bricht den Countdown ab
            sos = SOS_OFF;
            showToast(L("SOS abgebrochen", "SOS cancelled"));
            return 0;
        }
        if (sos == SOS_ON && view != V_MENU && ev != INPUT_BROKER_NONE) {
            openMenu(M_SOS, "SOS", {L("SOS beenden", "Stop SOS"), L("SOS weiter senden", "Keep sending")}, V_PAGE);
            return 0;
        }
        // SOS-Taste (lang drücken), nicht beim Schreiben
        static const char sosChar[] = {0, 'l', 'j', 'k'}; // # lang, * lang, 0 lang
        if (view != V_EDIT && ev == INPUT_BROKER_ANYKEY && settings().sosKey && c == sosChar[settings().sosKey % 4]) {
            sos = SOS_COUNT;
            sosStart = millis();
            view = V_PAGE;
            return 0;
        }

        if (view == V_EDIT) {
            int k = ev == INPUT_BROKER_ANYKEY ? keyIndex(c) : -1;
            if (k >= 0) {
                t9Press(k);
                return 0;
            }
            if (ev == INPUT_BROKER_ANYKEY && c >= 'a' && c <= 'l') { // lang = Ziffer
                commitT9();
                static const char *const digits[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"};
                appendStr(digits[c - 'a']);
                return 0;
            }
            switch (ev) {
            case INPUT_BROKER_BACK:
                commitT9();
                if (text[0])
                    popUtf8(text);
                else
                    view = editBack;
                break;
            case INPUT_BROKER_CANCEL:
                view = editBack;
                break;
            case INPUT_BROKER_SELECT:
            case INPUT_BROKER_SELECT_LONG:
                commitT9();
                if (editAlarm) { // Weckzeit HHMM
                    int hm = atoi(text);
                    if (strlen(text) == 4 && hm / 100 < 24 && hm % 100 < 60) {
                        settings().alarmH = hm / 100;
                        settings().alarmM = hm % 100;
                        settings().alarmOn = 1;
                        saveSettings();
                        menuId = M_ALARM;
                        menuSel = 1;
                        openAlarm();
                    } else
                        showToast(L("Zeit als HHMM, z. B. 0645", "Time as HHMM, e.g. 0645"));
                    break;
                }
                sendText(text);
                view = editBack;
                break;
            case INPUT_BROKER_RIGHT:
                commitT9();
                appendStr(" ");
                break;
            default:
                break;
            }
            return 0;
        }

        if (ev == INPUT_BROKER_SHUTDOWN) { // Taste lang gehalten: Abschiedsbild
            offScreen = true;
            draw();
            return 0;
        }
        // Navigation: rechts/Taste = nächste Seite, Mitte = Aktion der Seite
        // Zusätzlich: links = vorige Seite, hoch/runter = Eintrag, DEL = zurück, Zifferntasten 1–4 = Seite, 1 lang = Start
        if (ev == INPUT_BROKER_ANYKEY && c >= '1' && c <= '6') {
            Page sq[P_COUNT];
            int ns = seq(sq);
            if (c - '1' >= ns)
                return 0;
            page = sq[c - '1'];
            view = V_PAGE;
            return 0;
        }
        if (ev == INPUT_BROKER_ANYKEY && c == 'a') {
            Page sq[P_COUNT];
            seq(sq);
            page = sq[0];
            view = V_PAGE;
            return 0;
        }
        bool next = ev == INPUT_BROKER_RIGHT || ev == INPUT_BROKER_USER_PRESS;
        bool prev = ev == INPUT_BROKER_LEFT;
        bool back = ev == INPUT_BROKER_BACK || ev == INPUT_BROKER_CANCEL;
        bool up = ev == INPUT_BROKER_UP, down = ev == INPUT_BROKER_DOWN;
        bool ok = ev == INPUT_BROKER_SELECT || ev == INPUT_BROKER_SELECT_LONG;

        switch (view) {
        case V_MENU:
            if (up)
                menuSel = menuSel > 0 ? menuSel - 1 : (int)menuItems.size() - 1;
            else if (down || (next && menuId == M_REPLY))
                menuSel = (menuSel + 1) % (int)menuItems.size();
            else if (back || prev)
                view = (menuId == M_RADIO || menuId == M_LANG || menuId == M_LIGHT || menuId == M_POWER || menuId == M_PROFILE ||
                        menuId == M_SOSKEY || menuId == M_ALARM)
                           ? (openSettings(), V_MENU)
                                                                                                          : menuBack;
            else if (ok)
                menuSelect();
            return 0;
        case V_NODE:
            if (back || prev)
                view = V_PAGE;
            else if (ok) {
                std::vector<std::string> it = {L("Nachricht", "Message")};
                meshtastic_PositionLite pos;
                if (nodeDB->copyNodePosition(nodeNum, pos) && (pos.latitude_i || pos.longitude_i))
                    it.push_back(L("Hinführen", "Navigate"));
                it.push_back(backItem());
                openMenu(M_NODE, L("Knoten", "Node"), it, V_NODE);
            }
            return 0;
        default:
            break;
        }

        // Karte: hoch/runter = zoomen, Mitte = Menü; beim Verschieben bewegen die Pfeile die Karte, DEL = fertig
        if (page == P_MAP) {
            if (mapPan) {
                int dy = ev == INPUT_BROKER_UP ? 1 : ev == INPUT_BROKER_DOWN ? -1 : 0;
                int dx = ev == INPUT_BROKER_RIGHT ? 1 : ev == INPUT_BROKER_LEFT ? -1 : 0;
                if (dx || dy) {
                    float step = MAP_SCALES[mapZoom] * 40; // Meter, ca. ein Drittel des Bildes
                    mapLat += (int32_t)(dy * step / 110540.0f * 1e7f);
                    mapLon += (int32_t)(dx * step / (111320.0f * cosf(mapLat * 1e-7f * (float)M_PI / 180)) * 1e7f);
                } else if (back)
                    mapPan = false;
                else if (ok)
                    openMapMenu();
                return 0;
            }
            if (up || down) {
                if (up && mapZoom > 0)
                    mapZoom--;
                else if (down && mapZoom < MAP_ZOOMS - 1)
                    mapZoom++;
                return 0;
            }
            if (back && mapFree) {
                mapFree = false;
                return 0;
            }
        }
        // Seiten
        int count = page == P_MSGS ? (kiraMessages ? kiraMessages->count() : 0) : page == P_NODES ? nodeCount() : 0;
        if (next) {
            page = stepPage(1);
        } else if (prev) {
            page = stepPage(-1);
        } else if (back) {
            Page sq[P_COUNT];
            seq(sq);
            page = sq[0];
        } else if (up && sel[page] > 0) {
            sel[page]--;
        } else if (down && sel[page] + 1 < count) {
            sel[page]++;
        } else if (ok) {
            if (page == P_START) {
                bool sent = nodeInfoModule && nodeInfoModule->sendOurNodeInfo(NODENUM_BROADCAST, true, 0, true);
                showToast(sent ? L("Ping gesendet", "Ping sent") : L("Senden geht nicht", "Cannot send"));
            } else if (page == P_MSGS) {
                uint32_t target = NODENUM_BROADCAST;
                uint8_t ch = 0;
                if (kiraMessages && sel[P_MSGS] < kiraMessages->count()) {
                    const KiraMessage &m = kiraMessages->get(sel[P_MSGS]);
                    bool dm = m.to != NODENUM_BROADCAST && !m.outgoing;
                    target = m.outgoing ? m.to : (dm ? m.from : NODENUM_BROADCAST);
                    ch = m.channel;
                }
                openReply(target, ch, V_PAGE);
            } else if (page == P_NODES) {
                auto v = nodes();
                if (sel[P_NODES] < (int)v.size()) {
                    nodeNum = v[sel[P_NODES]]->num;
                    view = V_NODE;
                } else
                    openNodesMenu();
            } else if (page == P_NAV) {
                openNavMenu();
            } else if (page == P_STATUS) {
                menuId = M_REPLY;
                openSettings();
            } else if (page == P_MAP) {
                openMapMenu();
            } else if (page == P_WEATHER) {
                showToast(weatherRequest() ? L("Wetter angefragt", "Weather requested") : L("Keine GPS-Position", "No GPS position"));
            }
        }
        if (page == P_MSGS && kiraMessages)
            kiraMessages->markRead();
        return 0;
    }

  protected:
    int32_t runOnce() override
    {
        uint32_t now = millis();
        if (now - lastPurge > 10 * 60 * 1000UL) { // alle 10 min alte Knoten löschen
            lastPurge = now;
            purgeOldNodes();
        }
        // neue Nachricht: Anzeige an, Hinweis, Ton
        if (kiraMessages && kiraMessages->lastInMs() != lastSeenMsg) {
            lastSeenMsg = kiraMessages->lastInMs();
            lastInput = now;
            setOn(true);
            const KiraMessage &m = kiraMessages->get(0);
            char b[48];
            snprintf(b, sizeof(b), "%s %s", L("Neu von", "New from"), nodeName(m.from).c_str());
            showToast(b, 3000);
            ledEvent(LED_MSG, now + 150);
            if (settings().beep)
                playBeep();
            if (view == V_PAGE && pageOn(P_MSGS)) { // Nachrichtenseite mit der neuesten zeigen
                page = P_MSGS;
                sel[P_MSGS] = 0;
                kiraMessages->markRead();
            }
        }
        // T9: nach der Pause gilt das Zeichen als fertig (Unterstrich weg)
        if (view == V_EDIT && t9Key >= 0 && now - t9At > 900) {
            t9Key = -1;
            dirty = true;
        }
        if (navArrived()) {
            lastInput = now;
            setOn(true);
            showToast(L("Ziel erreicht", "Arrived"), 3000);
            ledEvent(LED_ARRIVE, now + 1000);
            if (settings().beep)
                playBeep();
        }
        if (navLegChanged()) { // Route: nächster Punkt
            lastInput = now;
            setOn(true);
            showToast((std::string(L("Weiter: ", "Next: ")) + navTarget().name).c_str(), 3000);
            if (settings().beep)
                playBeep();
        }
        if (page == P_NAV && view == V_PAGE && on)
            navFastFor(60000); // GPS schnell, solange die Navi-Seite offen ist
        // Karte: GPS schnell bis 5 min nach der letzten Taste; „am Rand“ neu ausrichten
        if (page == P_MAP && view == V_PAGE && on) {
            if (now - lastInput < 5 * 60 * 1000UL)
                navFastFor(20000);
            if (!mapFree && settings().mapFollow == 1 && (followLat || followLon) &&
                metersBetween(followLat, followLon, localPosition.latitude_i, localPosition.longitude_i) > MAP_SCALES[mapZoom] * 45) {
                followLat = localPosition.latitude_i;
                followLon = localPosition.longitude_i;
            }
        }
        // SOS: Countdown, dann senden und wiederholen
        if (sos == SOS_COUNT) {
            dirty = true;
            lastInput = now;
            if (now - sosStart >= settings().sosDelay * 1000UL) {
                sos = SOS_ON;
                sosCount = 0;
                sendSos();
            } else if ((now - sosStart) / 1000 != (now - sosStart - 100) / 1000)
                { forceTone(true); playBeep(); forceTone(false); }
        } else if (sos == SOS_ON) {
            navFastFor(60000);
            lastInput = now; // Anzeige bleibt an
            if (now - sosLast >= settings().sosRepeat * 1000UL)
                sendSos();
        }
        // SOS von einem anderen Gerät
        if (kiraMessages && kiraMessages->sos().active && kiraMessages->sos().starts != sosSeen) {
            sosSeen = kiraMessages->sos().starts;
            sosInFrom = kiraMessages->sos().from;
            lastInput = now;
            setOn(true);
            loudBeep();
            std::string title = "SOS " + nodeName(sosInFrom);
            static char tbuf[40];
            strncpy(tbuf, title.c_str(), sizeof(tbuf) - 1);
            openMenu(M_SOS_IN, tbuf, {L("Hinführen", "Navigate"), L("Antworten", "Reply"), backItem()}, V_PAGE);
            toastUntil = 0;
        }
        weatherTick();
        checkAlarm(now);
        checkFind(now);
        ledTick(now);
        battHintTick(now);
        uint32_t off = lightOffMs();
        if (on && off && now - lastInput > off)
            setOn(false);
        if (on && (dirty || now - lastDraw > 1000 || (toastUntil && now > toastUntil)))
            draw();
        return 100;
    }
};

static Shell *shell = nullptr;

void setupShell(uint8_t i2cAddress, int oledType)
{
    if (!kiraMessages)
        kiraMessages = new KiraMessageModule();
    navBegin();
    weatherBegin();
    setupCmd();
    if (!shell && i2cAddress)
        shell = new Shell(i2cAddress, oledType);
}

} // namespace ThinkKira
#endif
