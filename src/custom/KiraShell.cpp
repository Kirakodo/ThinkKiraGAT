// ThinkKira GAT – eigene OLED-Oberfläche, siehe KiraShell.h
// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "KiraShell.h"
#include "GPSStatus.h"
#include "KiraMessages.h"
#include "KiraSettings.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "Observer.h"
#include "PowerStatus.h"
#include "RTC.h"
#include "buzz/buzz.h"
#include "concurrency/OSThread.h"
#include "input/InputBroker.h"
#include "main.h"
#include <AutoOLEDWire.h>
#include <OLEDDisplayFonts.h>
#include <algorithm>
#include <string.h>
#include <string>
#include <time.h>
#include <vector>

#ifndef THINKKIRA_GAT_VERSION
#define THINKKIRA_GAT_VERSION "?"
#endif

namespace ThinkKira
{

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
        AutoOLEDWire *d = new AutoOLEDWire(addr, -1, -1, GEOMETRY_128_64, HW_I2C::I2C_ONE);
        d->setDetected((meshtastic_Config_DisplayConfig_OledType)type);
        disp = d;
        disp->init();
        if (config.display.flip_screen)
            disp->flipScreenVertically();
        disp->setBrightness(255);
        disp->setFont(ArialMT_Plain_10);
        lastInput = millis();
        if (inputBroker)
            inputObserver.observe(inputBroker);
        draw();
    }

  private:
    enum Page : uint8_t { P_START, P_MSGS, P_NODES, P_STATUS, P_COUNT };
    enum View : uint8_t { V_PAGE, V_MSG, V_NODE, V_MENU, V_EDIT };
    enum MenuId : uint8_t { M_REPLY, M_RADIO, M_LANG, M_LIGHT, M_POWER };

    OLEDDisplay *disp;
    CallbackObserver<Shell, const InputEvent *> inputObserver =
        CallbackObserver<Shell, const InputEvent *>(this, &Shell::handleInput);

    Page page = P_START;
    View view = V_PAGE;
    int sel[P_COUNT] = {0, 0, 0, 0};
    int scroll = 0;
    bool on = true, dirty = true;
    uint32_t lastInput = 0, lastDraw = 0, lastSeenMsg = 0;
    char toast[48] = {0};
    uint32_t toastUntil = 0;

    // geöffnete Nachricht / Knoten
    int msgIdx = 0;
    uint32_t nodeNum = 0;
    // Menü
    MenuId menuId = M_REPLY;
    const char *menuTitle = "";
    std::vector<std::string> menuItems;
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
    void showToast(const char *t, uint32_t ms = 2000)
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
    std::vector<meshtastic_NodeInfoLite *> nodes()
    {
        std::vector<meshtastic_NodeInfoLite *> v;
        uint32_t me = nodeDB->getNodeNum();
        for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
            meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
            if (n && n->num != me)
                v.push_back(n);
        }
        std::sort(v.begin(), v.end(), [](meshtastic_NodeInfoLite *a, meshtastic_NodeInfoLite *b) { return a->last_heard > b->last_heard; });
        return v;
    }
    int listCount()
    {
        switch (page) {
        case P_MSGS:
            return (kiraMessages ? kiraMessages->count() : 0) + 1;
        case P_NODES:
            return (int)nodes().size();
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

    // ---------- Zeichnen ----------
    void header(const char *title)
    {
        disp->setFont(ArialMT_Plain_10);
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        disp->drawString(0, -1, title);
        // rechts: Funkmodus, ungelesen, Akku
        int x = 127;
        if (powerStatus && powerStatus->getHasBattery()) {
            int pct = powerStatus->getBatteryChargePercent();
            disp->drawRect(x - 13, 1, 12, 7);
            disp->fillRect(x - 1, 3, 1, 3);
            disp->fillRect(x - 12, 2, (10 * (pct > 100 ? 100 : pct)) / 100, 5);
            x -= 16;
        } else if (powerStatus && powerStatus->getHasUSB()) {
            disp->setTextAlignment(TEXT_ALIGN_RIGHT);
            disp->drawString(x, -1, "USB");
            x -= disp->getStringWidth("USB") + 3;
        }
        disp->setTextAlignment(TEXT_ALIGN_RIGHT);
        if (kiraMessages && kiraMessages->unread()) {
            char b[8];
            snprintf(b, sizeof(b), "*%d", kiraMessages->unread());
            disp->drawString(x, -1, b);
            x -= disp->getStringWidth(b) + 3;
        }
        disp->drawString(x, -1, settings().radioMode == RADIO_KIRA ? "K" : "M");
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        disp->drawHorizontalLine(0, 11, 128);
    }
    // Liste mit Auswahlbalken, 4 Zeilen unter der Kopfzeile
    void list(const std::vector<std::string> &items, int selected)
    {
        const int rows = 4, y0 = 13, h = 12;
        int first = selected - rows + 1 > 0 ? selected - rows + 1 : 0;
        for (int i = 0; i < rows && first + i < (int)items.size(); i++) {
            int y = y0 + i * h;
            if (first + i == selected) {
                disp->fillRect(0, y, 124, h);
                disp->setColor(BLACK);
            }
            strFit(2, y - 1, items[first + i], 120);
            disp->setColor(WHITE);
        }
        if ((int)items.size() > rows) { // Bildlaufleiste
            int bh = 48 * rows / (int)items.size();
            int by = y0 + (48 - bh) * first / ((int)items.size() - rows);
            disp->fillRect(126, by, 2, bh < 4 ? 4 : bh);
        }
    }

    void drawStart()
    {
        header(L("Start", "Home"));
        uint32_t t = getValidTime(RTCQualityDevice);
        disp->setTextAlignment(TEXT_ALIGN_CENTER);
        if (t) {
            time_t tt = t;
            struct tm tm;
            localtime_r(&tt, &tm);
            char b[16];
            disp->setFont(ArialMT_Plain_24);
            snprintf(b, sizeof(b), "%02d:%02d", tm.tm_hour, tm.tm_min);
            disp->drawString(64, 12, b);
            disp->setFont(ArialMT_Plain_10);
            static const char *const de[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
            static const char *const en[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
            snprintf(b, sizeof(b), "%s %02d.%02d.%04d", settings().lang ? en[tm.tm_wday] : de[tm.tm_wday], tm.tm_mday, tm.tm_mon + 1,
                     tm.tm_year + 1900);
            disp->drawString(64, 37, b);
        } else {
            disp->setFont(ArialMT_Plain_16);
            disp->drawString(64, 16, "ThinkKira");
            disp->setFont(ArialMT_Plain_10);
            disp->drawString(64, 36, L("Uhrzeit unbekannt", "Time unknown"));
        }
        // unten: Knoten, Nachrichten, GPS
        char b[48];
        int online = 0;
        uint32_t now = getValidTime(RTCQualityDevice);
        for (auto *n : nodes())
            if (now && n->last_heard && now - n->last_heard < 2 * 3600)
                online++;
        const char *gps = !gpsStatus || !gpsStatus->getIsConnected() ? "-" : gpsStatus->getHasLock() ? "OK" : "...";
        snprintf(b, sizeof(b), "%s %d · %s %d · GPS %s", L("Knoten", "Nodes"), online, L("Nachr.", "Msgs"),
                 kiraMessages ? kiraMessages->count() : 0, gps);
        disp->drawString(64, 51, b);
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
    }
    void drawMsgs()
    {
        header(L("Nachrichten", "Messages"));
        std::vector<std::string> items;
        items.push_back(L("+ Neue Nachricht", "+ New message"));
        for (int i = 0; kiraMessages && i < kiraMessages->count(); i++) {
            const KiraMessage &m = kiraMessages->get(i);
            std::string who = m.outgoing ? std::string("> ") + nodeName(m.to) : nodeName(m.from);
            items.push_back(who + ": " + m.text);
        }
        list(items, sel[P_MSGS]);
    }
    void drawNodes()
    {
        header(L("Knoten", "Nodes"));
        std::vector<std::string> items;
        for (auto *n : nodes()) {
            char a[8], b[48];
            ago(n->last_heard, a, sizeof(a));
            snprintf(b, sizeof(b), "%s  %s", n->short_name[0] ? n->short_name : "?", a);
            std::string s = b;
            if (n->long_name[0])
                s += std::string("  ") + n->long_name;
            items.push_back(s);
        }
        if (items.empty()) {
            disp->drawString(2, 24, L("Noch keine Knoten gehört.", "No nodes heard yet."));
            return;
        }
        list(items, sel[P_NODES]);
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
        static const char *const lo[] = {"15 s", "30 s", "1 min", "5 min", "-"};
        snprintf(b, sizeof(b), "%s: %s", L("Anzeige aus", "Screen off"), settings().lightOff == 4 ? L("nie", "never") : lo[settings().lightOff]);
        items.push_back(b);
        snprintf(b, sizeof(b), "%s: %s", L("Töne", "Sounds"), settings().beep ? L("an", "on") : L("aus", "off"));
        items.push_back(b);
        snprintf(b, sizeof(b), "%s  ·  v%s", L("Neustart / Aus", "Restart / Off"), THINKKIRA_GAT_VERSION);
        items.push_back(b);
    }
    void drawStatus()
    {
        header("Status");
        std::vector<std::string> items;
        statusItems(items);
        list(items, sel[P_STATUS]);
    }
    void drawMsg()
    {
        if (!kiraMessages || msgIdx >= kiraMessages->count()) {
            view = V_PAGE;
            return;
        }
        const KiraMessage &m = kiraMessages->get(msgIdx);
        char a[8];
        ago(m.rxTime, a, sizeof(a));
        std::string t = (m.outgoing ? std::string(L("An ", "To ")) + nodeName(m.to, true) : nodeName(m.from, true)) + "  " + a;
        header("");
        disp->setColor(BLACK);
        disp->fillRect(0, 0, 100, 11);
        disp->setColor(WHITE);
        strFit(0, -1, t, 100);
        auto lines = wrap(m.text, 124, 30);
        int maxScroll = (int)lines.size() > 4 ? (int)lines.size() - 4 : 0;
        if (scroll > maxScroll)
            scroll = maxScroll;
        for (int i = 0; i < 4 && scroll + i < (int)lines.size(); i++)
            str(0, 12 + i * 12, lines[scroll + i]);
    }
    void drawNode()
    {
        meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(nodeNum);
        header(L("Knoten", "Node"));
        if (!n) {
            view = V_PAGE;
            return;
        }
        char b[48], a[8];
        strFit(0, 12, n->long_name[0] ? n->long_name : n->short_name, 124);
        snprintf(b, sizeof(b), "%s  !%08x", n->short_name, (unsigned)n->num);
        disp->drawString(0, 24, b);
        ago(n->last_heard, a, sizeof(a));
        if (n->has_hops_away)
            snprintf(b, sizeof(b), "SNR %.1f · %s %u · %s", n->snr, L("Hops", "Hops"), n->hops_away, a);
        else
            snprintf(b, sizeof(b), "SNR %.1f · %s", n->snr, a);
        disp->drawString(0, 36, b);
        disp->drawString(0, 50, L("Mitte: Nachricht senden", "Center: send message"));
    }
    void drawMenu()
    {
        header(menuTitle);
        list(menuItems, menuSel);
    }
    void drawEdit()
    {
        std::string t = std::string(L("An ", "To ")) + nodeName(to);
        header("");
        disp->setColor(BLACK);
        disp->fillRect(0, 0, 128, 11);
        disp->setColor(WHITE);
        strFit(0, -1, t, 90);
        static const char *const modes[] = {"abc", "Abc", "ABC", "123"};
        disp->setTextAlignment(TEXT_ALIGN_RIGHT);
        char b[16];
        snprintf(b, sizeof(b), "%s %d", modes[caseMode], (int)(200 - strlen(text)));
        disp->drawString(127, -1, b);
        disp->setTextAlignment(TEXT_ALIGN_LEFT);
        disp->drawHorizontalLine(0, 11, 128);
        std::string s = std::string(text) + (t9Key >= 0 ? "" : "_");
        auto lines = wrap(s.c_str(), 124, 0);
        int first = (int)lines.size() > 4 ? (int)lines.size() - 4 : 0;
        for (int i = 0; i < 4 && first + i < (int)lines.size(); i++) {
            const std::string &ln = lines[first + i];
            int y = 12 + i * 12;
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

    void draw()
    {
        if (!on)
            return;
        disp->clear();
        disp->setColor(WHITE);
        disp->setFont(ArialMT_Plain_10);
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
            else
                drawStatus();
        }
        if (toastUntil && millis() < toastUntil) {
            disp->setFont(ArialMT_Plain_10);
            int w = disp->getStringWidth(String(toast)) + 8;
            if (w > 128)
                w = 128;
            disp->setColor(BLACK);
            disp->fillRect(64 - w / 2, 22, w, 18);
            disp->setColor(WHITE);
            disp->drawRect(64 - w / 2, 22, w, 18);
            disp->setTextAlignment(TEXT_ALIGN_CENTER);
            disp->drawString(64, 24, toast);
            disp->setTextAlignment(TEXT_ALIGN_LEFT);
        } else
            toastUntil = 0;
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
            disp->displayOn();
            dirty = true;
        } else
            disp->displayOff();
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
        items.push_back(L("Text schreiben ...", "Write text ..."));
        const char *r = settings().replies;
        while (*r) {
            const char *e = strchr(r, ';');
            size_t n = e ? (size_t)(e - r) : strlen(r);
            if (n)
                items.push_back(std::string(r, n));
            r += n + (e ? 1 : 0);
        }
        openMenu(M_REPLY, L("Antworten", "Reply"), items, back);
    }
    void startEdit(View back)
    {
        text[0] = 0;
        t9Key = -1;
        caseMode = 1;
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
        case M_REPLY:
            if (i == 0)
                startEdit(menuBack);
            else {
                sendText(menuItems[i].c_str());
                view = menuBack;
            }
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
            view = V_PAGE;
            return;
        case M_LIGHT:
            settings().lightOff = (uint8_t)i;
            saveSettings();
            view = V_PAGE;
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
        switch (sel[P_STATUS]) {
        case 1:
            openMenu(M_RADIO, L("Funk", "Radio"), {"Kira-Funk", "Meshtastic"}, V_PAGE);
            menuSel = settings().radioMode == RADIO_KIRA ? 0 : 1;
            break;
        case 2:
            openMenu(M_LANG, L("Sprache", "Language"), {"Deutsch", "English"}, V_PAGE);
            menuSel = settings().lang;
            break;
        case 3:
            openMenu(M_LIGHT, L("Anzeige aus nach", "Screen off after"), {"15 s", "30 s", "1 min", "5 min", L("nie", "never")}, V_PAGE);
            menuSel = settings().lightOff;
            break;
        case 4:
            settings().beep = !settings().beep;
            saveSettings();
            break;
        case 5:
            openMenu(M_POWER, L("Neustart / Aus", "Restart / Off"), {L("Neu starten", "Restart"), L("Ausschalten", "Shut down"), L("Abbrechen", "Cancel")}, V_PAGE);
            break;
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
        if (!on) { // erster Tastendruck weckt nur
            setOn(true);
            return 0;
        }
        if (settings().beep && e->inputEvent != INPUT_BROKER_NONE)
            playClick();
        input_broker_event ev = (input_broker_event)e->inputEvent;
        char c = (char)e->kbchar;
        dirty = true;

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

        // Navigation: Zifferntasten 1–4 springen zu den Seiten, 1 lang = Start
        if (ev == INPUT_BROKER_ANYKEY && c >= '1' && c <= '4') {
            page = (Page)(c - '1');
            view = V_PAGE;
            return 0;
        }
        if (ev == INPUT_BROKER_ANYKEY && c == 'a') {
            page = P_START;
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
            if (up && menuSel > 0)
                menuSel--;
            else if (down && menuSel + 1 < (int)menuItems.size())
                menuSel++;
            else if (back || prev)
                view = menuBack;
            else if (ok)
                menuSelect();
            return 0;
        case V_MSG:
            if (up && scroll > 0)
                scroll--;
            else if (down)
                scroll++;
            else if (back || prev)
                view = V_PAGE;
            else if (ok && kiraMessages && msgIdx < kiraMessages->count()) {
                const KiraMessage &m = kiraMessages->get(msgIdx);
                bool dm = m.to != NODENUM_BROADCAST && !m.outgoing;
                openReply(m.outgoing ? m.to : (dm ? m.from : NODENUM_BROADCAST), m.channel, V_MSG);
            }
            return 0;
        case V_NODE:
            if (back || prev)
                view = V_PAGE;
            else if (ok)
                openReply(nodeNum, 0, V_NODE);
            return 0;
        default:
            break;
        }

        // Seiten
        int count = listCount();
        if (next) {
            page = (Page)((page + 1) % P_COUNT);
        } else if (prev) {
            page = (Page)((page + P_COUNT - 1) % P_COUNT);
        } else if (back) {
            page = P_START;
        } else if (up && sel[page] > 0) {
            sel[page]--;
        } else if (down && sel[page] + 1 < count) {
            sel[page]++;
        } else if (ok) {
            if (page == P_MSGS) {
                if (sel[P_MSGS] == 0) {
                    to = NODENUM_BROADCAST;
                    channel = 0;
                    startEdit(V_PAGE);
                } else {
                    msgIdx = sel[P_MSGS] - 1;
                    scroll = 0;
                    view = V_MSG;
                }
            } else if (page == P_NODES) {
                auto v = nodes();
                if (sel[P_NODES] < (int)v.size()) {
                    nodeNum = v[sel[P_NODES]]->num;
                    view = V_NODE;
                }
            } else if (page == P_STATUS) {
                statusSelect();
            } else if (page == P_START) {
                page = P_MSGS;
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
        // neue Nachricht: Anzeige an, Hinweis, Ton
        if (kiraMessages && kiraMessages->lastInMs() != lastSeenMsg) {
            lastSeenMsg = kiraMessages->lastInMs();
            lastInput = now;
            setOn(true);
            const KiraMessage &m = kiraMessages->get(0);
            char b[48];
            snprintf(b, sizeof(b), "%s %s", L("Neu von", "New from"), nodeName(m.from).c_str());
            showToast(b, 3000);
            if (settings().beep)
                playBeep();
            if (page == P_MSGS && view == V_PAGE)
                kiraMessages->markRead();
        }
        // T9: nach der Pause gilt das Zeichen als fertig (Unterstrich weg)
        if (view == V_EDIT && t9Key >= 0 && now - t9At > 900) {
            t9Key = -1;
            dirty = true;
        }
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
    if (!shell && i2cAddress)
        shell = new Shell(i2cAddress, oledType);
}

} // namespace ThinkKira
#endif
