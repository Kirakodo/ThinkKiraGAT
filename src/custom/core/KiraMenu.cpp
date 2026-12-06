// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraMenu.h"
#include "FSCommon.h"
#include "SPILock.h"
#include "configuration.h"
#include <algorithm>
#include <string.h>

namespace ThinkKira
{

// Muss zur Liste ACTIONS in web/config/src/designer.js passen
static const char *const ACTIONS[] = {
    "pos.send",   "light.toggle", "light.cycle", "sound.toggle", "leds.toggle", "screen.off", "msg.reply", "msg.new",
    "msg.chats",  "msg.clear",    "nav.goto",    "nav.wpsave",   "nav.track",   "map.offline", "nodes.list", "ping",
    "radio.mode", "radio.stats",  "pages",       "bt.toggle",    "wifi",        "sys.info",    "power.profile", "alarm.list", "display.refresh", "display.saver", "display.saverstyle", "display.saverlogo", "display.saverdemo", "display.clean", "sensor.toggle", "sys.time",   "sys.lang",   "live.toggle", "sys.update", "sys.reboot", "sys.off",
    "home",       "sos",          "nav.stop",    "wp.manage",    "track.clear", "map.zoomin", "map.zoomout", "map.move", "map.center", "map.rotate",
    "map.wphere", "map.gohere", "nav.route", "map.follow", "nav.pause", "nav.towp", "nav.tonode", "page.nav", "page.map",
    "page.compass", "track.manage", "light.onoff", "light.timeout", "wifi.toggle"};

const char *const DEFAULT_MENU = "P0\n"
                                 "Ipos.send|Position senden\n"
                                 "Ilight.toggle|\n"
                                 "Isound.toggle|\n"
                                 "Iscreen.off|Bildschirm aus\n"
                                 "P1\n"
                                 "Imsg.reply|Antworten\n"
                                 "Imsg.new|Neue Nachricht (alle)\n"
                                 "Imsg.chats|Alle Chats\n"
                                 "Imsg.clear|Löschen\n"
                                 "P2\n"
                                 "SNavigation zu …\n"
                                 "Inav.towp|\n"
                                 "Inav.tonode|\n"
                                 "Inav.route|\n"
                                 "E\n"
                                 "Inav.pause|\n"
                                 "Inav.stop|\n"
                                 "Inav.wpsave|Wegpunkt hier speichern\n"
                                 "Iwp.manage|Wegpunkte verwalten\n"
                                 "STrack\n"
                                 "Inav.track|\n"
                                 "Itrack.manage|Tracks verwalten\n"
                                 "E\n"
                                 "P3\n"
                                 "Imap.move|Karte verschieben\n"
                                 "Imap.zoomin|Hineinzoomen\n"
                                 "Imap.zoomout|Herauszoomen\n"
                                 "Imap.center|Zur eigenen Position\n"
                                 "Imap.rotate|\n"
                                 "Imap.follow|\n"
                                 "Imap.wphere|Wegpunkt in Kartenmitte\n"
                                 "Imap.gohere|Hierhin navigieren\n"
                                 "Imap.offline|Karten-Info\n"
                                 "P4\n"
                                 "Inodes.list|Knoten wählen …\n"
                                 "Iping|Reichweitentest (Ping)\n"
                                 "P6\n"
                                 "Inav.wpsave|Wegpunkt hier speichern\n"
                                 "Iwp.manage|Wegpunkte verwalten\n"
                                 "STrack\n"
                                 "Inav.track|\n"
                                 "Itrack.manage|Tracks verwalten\n"
                                 "E\n"
                                 "P5\n"
                                 "Isys.update|\n"
                                 "Ipages|Seiten ein/aus\n"
                                 "Ilight.onoff|\n"
                                 "Ilive.toggle|\n"
                                 "SFunk\n"
                                 "Iradio.mode|\n"
                                 "Iradio.stats|Statistik\n"
                                 "Iping|Reichweitentest (Ping)\n"
                                 "E\n"
                                 "SAnzeige & Töne\n"
                                 "Ilight.cycle|\n"
                                 "Ilight.timeout|\n"
                                 "Ileds.toggle|\n"
                                 "Isound.toggle|\n"
                                 "Idisplay.saver|\n"
                                 "Idisplay.saverstyle|\n"
                                 "Idisplay.saverlogo|\n"
                                 "Idisplay.refresh|\n"
                                 "Idisplay.clean|Bildschirm auffrischen\n"
                                 "E\n"
                                 "SVerbindungen\n"
                                 "Ibt.toggle|\n"
                                 "Iwifi.toggle|\n"
                                 "Iwifi|WLAN & Web\n"
                                 "E\n"
                                 "SSystem\n"
                                 "Ipower.profile|Energiesparen\n"
                                 "Ialarm.list|Wecker\n"
                                 "Isensor.toggle|\n"
                                 "Isys.info|Info\n"
                                 "Isys.time|Uhrzeit & Zeitzone\n"
                                 "Isys.lang|\n"
                                 "Isys.reboot|Neustart\n"
                                 "Isys.off|Ausschalten\n"
                                 "E\n";

// Frühere Standard-Menüs je Seite (nur die Aktionen, S/E = Untermenü). Steht eine Seite noch genau so im Gerät,
// hat der Nutzer sie nicht geändert → sie bekommt automatisch den neuen Standard. Bei jedem neuen Standard ergänzen.
static const char *const OLD_DEFAULTS[] = {
    "2:pos.send,nav.goto,nav.wpsave,nav.track",
    "2:nav.goto,nav.wpsave,wp.manage,nav.stop,nav.track,pos.send",
    "2:nav.goto,nav.route,nav.wpsave,wp.manage,nav.stop,nav.track,pos.send",
    "3:map.offline",
    "3:map.move,map.zoomin,map.zoomout,map.center,map.rotate,map.wphere,map.gohere,map.offline",
    "5:S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,pages,E,S,bt.toggle,wifi,E,S,sys.info,sys.reboot,sys.off,E",
    "5:S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,pages,E,S,bt.toggle,wifi,E,S,sys.info,sys.update,sys."
    "reboot,sys.off,E",
    "5:S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,pages,E,S,bt.toggle,wifi,E,S,sys.info,sys.time,sys."
    "update,sys.reboot,sys.off,E",
    "5:S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,pages,E,S,bt.toggle,wifi,E,S,power.profile,sys.info,"
    "sys.time,sys.update,sys.reboot,sys.off,E",
    "5:S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,pages,E,S,bt.toggle,wifi,E,S,power.profile,alarm."
    "list,sensor.toggle,sys.info,sys.time,sys.update,sys.reboot,sys.off,E",
    "5:S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,pages,display.saver,display.saverstyle,display."
    "refresh,display.clean,E,S,bt.toggle,wifi,E,S,power.profile,alarm.list,sensor.toggle,sys.info,sys.time,sys.update,sys.reboot,"
    "sys.off,E",
    "5:S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,pages,display.saver,display.saverstyle,display."
    "saverlogo,display.refresh,display.clean,E,S,bt.toggle,wifi,E,S,power.profile,alarm.list,sensor.toggle,sys.info,sys.time,sys."
    "update,sys.reboot,sys.off,E",
    "6:nav.goto,nav.wpsave,nav.stop",
    "6:nav.goto,nav.route,nav.wpsave,nav.stop",
    "6:S,nav.towp,nav.tonode,nav.route,E,nav.pause,nav.stop,page.nav,page.map,nav.wpsave",
    "2:S,nav.towp,nav.tonode,nav.route,E,nav.pause,nav.stop,nav.wpsave,wp.manage,nav.track",
    "6:nav.wpsave,wp.manage,nav.track",
    "5:sys.update,S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,pages,display.saver,display.saverstyle,"
    "display.saverlogo,display.refresh,display.clean,E,S,bt.toggle,wifi,E,S,power.profile,alarm.list,sensor.toggle,sys.info,"
    "sys.time,sys.reboot,sys.off,E",
    "5:sys.update,S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,pages,display.saver,display.saverstyle,"
    "display.saverlogo,display.refresh,display.clean,E,S,bt.toggle,wifi,E,S,power.profile,alarm.list,sensor.toggle,sys.info,"
    "sys.time,sys.lang,sys.reboot,sys.off,E",
    "5:sys.update,pages,S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,display.saver,display.saverstyle,"
    "display.saverlogo,display.refresh,display.clean,E,S,bt.toggle,wifi,E,S,power.profile,alarm.list,sensor.toggle,sys.info,"
    "sys.time,sys.lang,sys.reboot,sys.off,E",
    "5:sys.update,pages,live.toggle,S,radio.mode,radio.stats,ping,E,S,light.cycle,leds.toggle,sound.toggle,display.saver,"
    "display.saverstyle,display.saverlogo,display.refresh,display.clean,E,S,bt.toggle,wifi,E,S,power.profile,alarm.list,"
    "sensor.toggle,sys.info,sys.time,sys.lang,sys.reboot,sys.off,E",
};

static std::string signature(const std::vector<MenuEntry> &list)
{
    std::string t;
    for (const MenuEntry &e : list) {
        if (e.action.empty()) {
            t += "S,";
            for (const MenuEntry &x : e.sub)
                t += x.action + ",";
            t += "E,";
        } else
            t += e.action + ",";
    }
    if (!t.empty())
        t.pop_back();
    return t;
}

static const char *PATH = "/kira/menu.txt";
static std::vector<MenuEntry> menus[MENU_PAGES];
static bool loaded = false;

bool isKnownAction(const std::string &id)
{
    for (const char *a : ACTIONS)
        if (id == a)
            return true;
    return false;
}

bool parseMenu(const std::string &text, std::vector<MenuEntry> (&out)[MENU_PAGES], std::string &error)
{
    for (auto &m : out)
        m.clear();
    int page = -1;
    MenuEntry *openSub = nullptr;
    size_t pos = 0, lineNo = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos)
            nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        lineNo++;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;
        char kind = line[0];
        std::string rest = line.substr(1);
        if (kind == 'P') {
            page = atoi(rest.c_str());
            if (page < 0 || page >= MENU_PAGES || rest.empty()) {
                error = "Zeile " + std::to_string(lineNo) + ": ungültige Seite";
                return false;
            }
            openSub = nullptr;
        } else if (page < 0) {
            error = "Zeile " + std::to_string(lineNo) + ": Eintrag ohne Seite";
            return false;
        } else if (kind == 'I') {
            size_t bar = rest.find('|');
            MenuEntry e;
            e.action = rest.substr(0, bar);
            e.label = bar == std::string::npos ? "" : rest.substr(bar + 1);
            if (!isKnownAction(e.action)) {
                error = "Zeile " + std::to_string(lineNo) + ": unbekannte Aktion " + e.action;
                return false;
            }
            (openSub ? openSub->sub : out[page]).push_back(e);
        } else if (kind == 'S') {
            if (openSub) {
                error = "Zeile " + std::to_string(lineNo) + ": höchstens 2 Menü-Ebenen";
                return false;
            }
            MenuEntry e;
            e.label = rest.empty() ? "Untermenü" : rest;
            out[page].push_back(e);
            openSub = &out[page].back();
        } else if (kind == 'E') {
            openSub = nullptr;
        } else {
            error = "Zeile " + std::to_string(lineNo) + ": unbekannter Zeilentyp";
            return false;
        }
    }
    // Einstellungen müssen erreichbar bleiben: Seite 5 braucht ein Menü
    if (out[5].empty()) {
        error = "Das Menü der Einstellungen darf nicht leer sein";
        return false;
    }
    return true;
}

static void loadDefault()
{
    std::string err;
    parseMenu(DEFAULT_MENU, menus, err);
}

static void load()
{
    loaded = true;
    std::string text;
#ifdef FSCom
    {
        concurrency::LockGuard g(spiLock);
        File f = FSCom.open(PATH, FILE_O_READ);
        if (f) {
            size_t n = std::min((size_t)f.size(), MENU_MAX_TEXT); // nie über das Dateiende lesen
            text.resize(n);
            int got = n ? f.read((uint8_t *)&text[0], n) : 0;
            text.resize(got > 0 ? (size_t)got : 0);
            f.close();
        }
    }
#endif
    std::string err;
    bool custom = !text.empty() && parseMenu(text, menus, err);
    if (!custom) {
        if (!text.empty())
            LOG_WARN("[Kira] Menüdatei fehlerhaft (%s), nutze Standard", err.c_str());
        loadDefault();
    }
    // Seiten, die noch einem früheren Standard entsprechen, auf den neuen Standard heben (selbst geänderte bleiben)
    bool migrated = false;
    if (custom) {
        std::vector<MenuEntry> def[MENU_PAGES];
        parseMenu(DEFAULT_MENU, def, err);
        for (int p = 0; p < MENU_PAGES; p++) {
            std::string sig = std::to_string(p) + ":" + signature(menus[p]);
            for (const char *old : OLD_DEFAULTS)
                if (sig == old) {
                    menus[p] = def[p];
                    migrated = true;
                    LOG_INFO("[Kira] Menü Seite %d auf neuen Standard gehoben", p);
                    break;
                }
        }
    }
    // Update gehört in die Einstellungen (Hauptebene): fehlt es in einem eigenen Menü, oben einfügen
    bool hasUpdate = false;
    for (const MenuEntry &e : menus[5]) {
        hasUpdate |= e.action == "sys.update";
        for (const MenuEntry &x : e.sub)
            hasUpdate |= x.action == "sys.update";
    }
    if (!hasUpdate) {
        MenuEntry u;
        u.action = "sys.update";
        menus[5].insert(menus[5].begin(), u);
        migrated |= custom;
    }
    // ältere Menüdateien (vor dem Kompass) haben kein Menü für Seite 6: Standard nehmen
    if (menus[6].empty()) {
        std::vector<MenuEntry> def[MENU_PAGES];
        parseMenu(DEFAULT_MENU, def, err);
        menus[6] = def[6];
    }
    if (migrated) { // geändertes Menü speichern, damit Designer und Gerät dasselbe zeigen
        std::string e;
        setMenuText(menuText(), e);
    }
}

std::vector<MenuEntry> &pageMenu(int page)
{
    if (!loaded)
        load();
    return menus[page < 0 || page >= MENU_PAGES ? 0 : page];
}

std::string menuText()
{
    if (!loaded)
        load();
    std::string t;
    for (int p = 0; p < MENU_PAGES; p++) {
        t += "P" + std::to_string(p) + "\n";
        for (const MenuEntry &e : menus[p]) {
            if (e.action.empty()) {
                t += "S" + e.label + "\n";
                for (const MenuEntry &s : e.sub)
                    t += "I" + s.action + "|" + s.label + "\n";
                t += "E\n";
            } else
                t += "I" + e.action + "|" + e.label + "\n";
        }
    }
    return t;
}

bool setMenuText(const std::string &text, std::string &error)
{
    if (text.size() > MENU_MAX_TEXT) {
        error = "Menü zu groß";
        return false;
    }
    std::vector<MenuEntry> parsed[MENU_PAGES];
    if (!parseMenu(text, parsed, error))
        return false;
    for (int p = 0; p < MENU_PAGES; p++)
        menus[p] = parsed[p];
    loaded = true;
#ifdef FSCom
    concurrency::LockGuard g(spiLock);
    FSCom.mkdir("/kira");
    File f = FSCom.open(PATH, FILE_O_WRITE);
    if (!f) {
        error = "Menü konnte nicht gespeichert werden";
        return false;
    }
    f.print(text.c_str());
    f.close();
#endif
    return true;
}

bool resetMenu()
{
#ifdef FSCom
    {
        concurrency::LockGuard g(spiLock);
        FSCom.remove(PATH);
    }
#endif
    loadDefault();
    loaded = true;
    return true;
}

} // namespace ThinkKira
#endif
