// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraDiag.h"
#include "KiraModule.h"
#include "KiraGps.h"
#include "GPSStatus.h"
#include "main.h"
#include "RTC.h"
#include <algorithm>
#include <deque>
#include "KiraMap.h"
#include "KiraMenu.h"
#include "KiraMessages.h"
#include "KiraNav.h"
#include "KiraRadio.h"
#include "KiraSettings.h"
#include "KiraSystem.h"
#include "KiraTips.h"
#include "KiraTime.h"
#include "KiraPower.h"
#include "KiraAlarm.h"
#include "KiraSaver.h"
#include "KiraLang.h"
#include "KiraLive.h"
#include "KiraWifi.h"
#include "PowerStatus.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "modules/NodeInfoModule.h"
#if defined(MESHTASTIC_INCLUDE_INKHUD)
#include "graphics/niche/InkHUD/DisplayHealth.h"
#endif
#include "configuration.h"
#include "main.h"
#include <cstdlib>
#include <cstring>

#if HAS_WIFI
#include <WiFi.h>
#endif
#ifdef ARCH_ESP32
#include <esp_system.h>
#endif

namespace ThinkKira
{

KiraModule *kiraModule = nullptr;

ProcessMessage KiraModule::handleReceived(const meshtastic_MeshPacket &mp)
{
    char cmd[240] = {0};
    size_t n = mp.decoded.payload.size < sizeof(cmd) - 1 ? mp.decoded.payload.size : sizeof(cmd) - 1;
    memcpy(cmd, mp.decoded.payload.bytes, n);

    statCmds++;
    if (isFromUs(&mp))
        handleLocal(cmd);
    else
        handleRemote(mp, cmd);
    return ProcessMessage::STOP;
}

void KiraModule::handleLocal(char *cmd)
{
    if (!strcmp(cmd, "wifiscan"))
        wifiScan();
    else if (!strcmp(cmd, "wifil") || !strncmp(cmd, "wifid|", 6) || !strncmp(cmd, "wifie|", 6)) {
        // gemerkte WLANs (ab 0.8.11): wifil → Wm|nr|ssid …, Wm|end|anzahl; wifid|nr löscht eins;
        // wifie|nr(-1 = neu)|pw behalten(0/1)|ssid|passwort ändert/legt an (Passwörter gehen nie zurück an die Webseite)
        if (cmd[4] == 'd')
            wifiForget(atoi(cmd + 6));
        else if (cmd[4] == 'e') {
            char *f[4] = {nullptr};
            char *p = cmd + 6;
            for (int i = 0; i < 4 && p; i++) {
                f[i] = p;
                p = i < 3 ? strchr(p, '|') : nullptr; // Passwort darf | enthalten
                if (p)
                    *p++ = 0;
            }
            if (!f[3] || !wifiSet(atoi(f[0]), f[2], f[3], f[1][0] == '1'))
                reply("err|WLAN: Name 1–32 Zeichen ohne |, Passwort leer oder 8–63 Zeichen, höchstens 8 Netze");
        }
        std::vector<std::string> v = wifiSaved();
        char line[64];
        for (size_t i = 0; i < v.size(); i++) {
            snprintf(line, sizeof(line), "Wm|%u|%s", (unsigned)i, v[i].c_str());
            reply(line);
        }
        snprintf(line, sizeof(line), "Wm|end|%u", (unsigned)v.size());
        reply(line);
    }
    else if (!strcmp(cmd, "get"))
        sendMode();
    else if (!strcmp(cmd, "hb")) // Lebenszeichen für die Webseite (erkennt so einen Neustart des Geräts)
        replyNow("hb");
    else if (!strcmp(cmd, "info"))
        sendInfo();
    else if (!strcmp(cmd, "stats"))
        sendStats();
    else if (!strcmp(cmd, "ping")) {
        pingFromClient = true;
        if (!sendPing())
            reply("err|Ping konnte nicht gesendet werden");
    } else if (!strcmp(cmd, "ui"))
        sendUi();
    else if (!strncmp(cmd, "map", 3))
        mapCommand(cmd);
    else if (!strcmp(cmd, "wpl"))
        sendWaypoints();
    else if (!strcmp(cmd, "wpx")) { // alle Wegpunkte löschen (ab 0.7.15), Antwort: Liste
        if (kiraNav && !kiraNav->clearWaypoints())
            reply("err|Wegpunkte: Löschen fehlgeschlagen");
        if (kiraNav)
            sendWaypoints();
    }
    else if (!strncmp(cmd, "wpa|", 4) || !strncmp(cmd, "wpr|", 4) || !strncmp(cmd, "wpd|", 4) || !strncmp(cmd, "wps|", 4) ||
             !strncmp(cmd, "wpg|", 4) || !strncmp(cmd, "wpq|", 4))
        waypointCommand(cmd);
    else if (!strcmp(cmd, "pos")) { // Live-Position für die Karte (ab 0.7.15): P|lat_i|lon_i|fix|sats|zeit
        ThinkKira::gpsFastFor(30000);
        char b[80];
        snprintf(b, sizeof(b), "P|%ld|%ld|%d|%u|%lu", (long)localPosition.latitude_i, (long)localPosition.longitude_i,
                 gpsStatus && gpsStatus->getHasLock() ? 1 : 0, gpsStatus ? (unsigned)gpsStatus->getNumSatellites() : 0u,
                 (unsigned long)localPosition.time);
        reply(b);
    }
    else if (!strcmp(cmd, "trk"))
        sendTrack();
    else if (!strncmp(cmd, "trk|", 4)) // bestimmter Track (ab 0.8.3)
        sendTrack(atoi(cmd + 4));
    else if (!strcmp(cmd, "tls")) // Track-Liste (ab 0.8.3)
        sendTrackList();
    else if (!strcmp(cmd, "live") || !strncmp(cmd, "live|", 5)) { // Live-Standort (ab 0.8.6): live|an|sekunden|name|url → lv|an|sek|status|name|url
        Settings &s = settings();
        if (cmd[4] == '|') {
            char *on = cmd + 5, *ev = strchr(on, '|'), *nm = ev ? strchr(ev + 1, '|') : nullptr;
            char *url = nm ? strchr(nm + 1, '|') : nullptr;
            if (url && strlen(url + 1) < sizeof(s.liveUrl) && (size_t)(url - nm - 1) < sizeof(s.liveName)) {
                s.liveOn = atoi(on) != 0;
                s.liveEvery = (uint16_t)std::min(3600, std::max(15, atoi(ev + 1)));
                memcpy(s.liveName, nm + 1, url - nm - 1);
                s.liveName[url - nm - 1] = 0;
                strcpy(s.liveUrl, url + 1);
                saveSettings();
                s.uiRev++;
            } else
                reply("err|Live-Standort: Angaben ungültig");
        }
        std::string r = std::string("lv|") + (s.liveOn ? "1" : "0") + "|" + std::to_string(s.liveEvery) + "|" + liveStatus() + "|" +
                        s.liveName + "|" + s.liveUrl;
        reply(r.c_str());
    }
    else if (!strcmp(cmd, "lang") || !strncmp(cmd, "lang|", 5)) { // Sprache (ab 0.8.3): lang|de / lang|en, Antwort lg|de|en
        if (cmd[4] == '|' && (!strcmp(cmd + 5, "en") || !strcmp(cmd + 5, "de")) && ThinkKira::english() != !strcmp(cmd + 5, "en"))
            ThinkKira::setEnglish(!strcmp(cmd + 5, "en"));
        reply(ThinkKira::english() ? "lg|en" : "lg|de");
    }
    // Routen mit Namen: rtb|Name, rta|punkt|lat_i|lon_i …, rte → R|ok|punkte|routen;
    // rtl → je Route R|#|Name, dann R|punkt|lat_i|lon_i …, zuletzt R|end|routen|aktiveRoute|aktiverPunkt; rtd|Name ("" = alle)
    else if (!strcmp(cmd, "rtb") || !strncmp(cmd, "rtb|", 4)) {
        if (kiraNav)
            kiraNav->routeBegin(cmd[3] == '|' && cmd[4] ? cmd + 4 : "Route");
    } else if (!strncmp(cmd, "rta|", 4)) {
        char *name = cmd + 4, *la = strchr(name, '|'), *lo = la ? strchr(la + 1, '|') : nullptr;
        if (kiraNav && la && lo) {
            *la = 0;
            kiraNav->routeAdd(name, strtol(la + 1, nullptr, 10), strtol(lo + 1, nullptr, 10));
        }
    } else if (!strcmp(cmd, "rte")) {
        int n = kiraNav ? kiraNav->routeCommit() : -1;
        if (n < 0)
            reply("err|Route nicht gespeichert");
        else
            reply(("R|ok|" + std::to_string(n) + "|" + std::to_string(kiraNav->routes().size())).c_str());
    } else if (!strncmp(cmd, "rtd|", 4) || !strcmp(cmd, "rtd")) {
        bool ok = kiraNav && kiraNav->routeDelete(cmd[3] == '|' ? cmd + 4 : "");
        reply(ok ? ("R|ok|0|" + std::to_string(kiraNav->routes().size())).c_str() : "err|Route nicht gefunden");
    } else if (!strcmp(cmd, "rtl")) {
        if (kiraNav) {
            char b[64];
            for (const Route &r : kiraNav->routes()) {
                snprintf(b, sizeof(b), "R|#|%s", r.name);
                reply(b);
                for (const Waypoint &w : r.pts) {
                    snprintf(b, sizeof(b), "R|%s|%ld|%ld", w.name, (long)w.lat, (long)w.lon);
                    reply(b);
                }
            }
            snprintf(b, sizeof(b), "R|end|%u|%d|%d", (unsigned)kiraNav->routes().size(), kiraNav->activeRoute(),
                     kiraNav->routeIndex());
            reply(b);
        }
    }
    // bl: Neustart-Protokoll → b|zeile … b|end (neueste zuerst)
    else if (!strcmp(cmd, "bl")) {
        std::string t = diagLog();
        size_t pos = 0;
        while (pos < t.size()) {
            size_t e = t.find('\n', pos);
            if (e == std::string::npos)
                e = t.size();
            if (e > pos)
                reply(("b|" + t.substr(pos, e - pos)).c_str());
            pos = e + 1;
        }
        reply("b|end");
    }
    else if (!strcmp(cmd, "trc")) { // alle Tracks löschen
        if (kiraNav)
            kiraNav->clearTrack();
        reply("t|cleared");
    } else if (!strncmp(cmd, "trc|", 4)) { // einen Track löschen (ab 0.8.3), Antwort: Liste
        if (kiraNav)
            kiraNav->deleteTrack((uint16_t)atoi(cmd + 4));
        sendTrackList();
    } else if (!strncmp(cmd, "mapfollow|", 10)) {
        settings().mapFollow = (uint8_t)(atoi(cmd + 10) % 3);
        saveSettings();
        sendWaypoints();
    } else if (!strncmp(cmd, "arrive|", 7)) {
        settings().arrive = (uint16_t)std::max(5, std::min(500, atoi(cmd + 7)));
        if (kiraNav)
            kiraNav->arrivalRadius = settings().arrive;
        saveSettings();
        sendWaypoints();
    } else if (!strcmp(cmd, "mg"))
        sendMenu();
    else if (!strcmp(cmd, "mb"))
        menuUpload.clear();
    else if (!strncmp(cmd, "ml|", 3)) {
        if (menuUpload.size() < MENU_MAX_TEXT + 256)
            menuUpload += cmd + 3;
    } else if (!strcmp(cmd, "me") || !strcmp(cmd, "mr")) {
        std::string err;
        bool ok = cmd[1] == 'r' ? resetMenu() : setMenuText(menuUpload, err);
        menuUpload.clear();
        if (ok) {
            settings().uiRev++;
            reply("M|ok");
        } else
            reply(("err|Menü: " + err).c_str());
    }
    // eigene Start-Tipps: tg (holen) · tb (Beginn) · tl|stück · te (fertig) → T|stück … T|end bzw. T|ok|anzahl
    else if (!strcmp(cmd, "tg"))
        sendTips();
    else if (!strcmp(cmd, "tb"))
        tipsUpload.clear();
    else if (!strncmp(cmd, "tl|", 3)) {
        if (tipsUpload.size() < TIPS_MAX_TEXT + 256)
            tipsUpload += cmd + 3;
    } else if (!strcmp(cmd, "te")) {
        std::string err;
        bool ok = setTipsText(tipsUpload, err);
        tipsUpload.clear();
        if (ok)
            reply(("T|ok|" + std::to_string(tips().size())).c_str());
        else
            reply(("err|Tipps: " + err).c_str());
    }
    // sos|countdown|wiederholung|kanal|text → O|… ; al|text (Wecker, Format in KiraAlarm.h) → A|text
    else if (!strncmp(cmd, "sos|", 4)) {
        char *f[4] = {nullptr};
        char *p = cmd + 4;
        for (int i = 0; i < 4 && p; i++) {
            f[i] = p;
            p = i < 3 ? strchr(p, '|') : nullptr;
            if (p)
                *p++ = 0;
        }
        if (!f[3] || !setSos(atoi(f[0]), atoi(f[1]), atoi(f[2]), f[3]))
            reply("err|SOS: ungültige Werte (Countdown 0–30 s, Wiederholung 30–3600 s, Kanal 0–7, Text ohne |)");
        else
            saveSettings();
        sendSos();
    } else if (!strncmp(cmd, "sosx|", 5)) {
        // SOS-Art (ab 0.8.8): sosx|art(0 = aktuelles Funknetz, 2 = eigene)|funk(0/1) → O|… Ox|… Ou|…
        Settings &s = settings();
        const char *m = strchr(cmd + 5, '|');
        s.sosMode = atoi(cmd + 5) == 2 ? 2 : 0;
        s.sosMesh = !m || atoi(m + 1) != 0;
        saveSettings();
        sendSos();
    } else if (!strncmp(cmd, "sosu|", 5)) {
        // SOS-Webhook (ab 0.8.8): sosu|nr(1–3)|adresse (leer = löschen); einzeln, weil drei Adressen nicht in ein Paket passen
        Settings &s = settings();
        int n = atoi(cmd + 5);
        const char *u = strchr(cmd + 5, '|');
        u = u ? u + 1 : "";
        char *dst = n == 1 ? s.sosUrl1 : n == 2 ? s.sosUrl2 : n == 3 ? s.sosUrl3 : nullptr;
        if (!dst || strlen(u) >= sizeof(s.sosUrl1) || (u[0] && strncmp(u, "http://", 7) && strncmp(u, "https://", 8)))
            reply("err|SOS: Adresse ungültig (muss mit http:// oder https:// beginnen)");
        else {
            strcpy(dst, u);
            saveSettings();
        }
        sendSos();
    } else if (!strncmp(cmd, "al|", 3)) {
        std::string err;
        if (!setAlarmsText(cmd + 3, err))
            reply(("err|Wecker: " + err).c_str());
        sendAlarms();
    }
    // Anzeige: ss|schoner(0–4)|stil(0–5)|auffrischen(0–3)|text → Z|…; Bild: sib (Beginn) · sid|offset|base64 → Z|ia|bytes · sie (fertig) · six (löschen)
    else if (!strncmp(cmd, "ss|", 3)) {
        // ss|wartezeit|stil|auffrischen|text[|logo] – logo (ab 0.7.2): Zusatz 0–3, +16 = hell auf dunkel
        char *f[5] = {nullptr};
        char *p = cmd + 3;
        for (int i = 0; i < 5 && p; i++) {
            f[i] = p;
            p = strchr(p, '|');
            if (p)
                *p++ = 0;
        }
        if (!f[3] || !setSaver(atoi(f[0]), atoi(f[1]), atoi(f[2]), f[3]))
            reply("err|Bildschirmschoner: ungültige Werte");
        else {
            if (f[4] && *f[4])
                settings().saverLogo = (uint8_t)(atoi(f[4]) & 0x13);
            saveSettings();
        }
        sendSaver();
    } else if (!strcmp(cmd, "sib")) {
        saverImageBegin();
        replyNow("Z|ia|0");
    } else if (!strncmp(cmd, "sid|", 4)) {
        char *data = strchr(cmd + 4, '|');
        if (data)
            saverImageAppend(strtoul(cmd + 4, nullptr, 10), data + 1);
        char b[24];
        snprintf(b, sizeof(b), "Z|ia|%lu", (unsigned long)saverImageReceived());
        replyNow(b);
    } else if (!strcmp(cmd, "sie")) {
        std::string err;
        if (!saverImageFinish(err))
            replyNow(("err|Bild: " + err).c_str());
        sendSaver();
    } else if (!strcmp(cmd, "six")) {
        saverImageRemove();
        sendSaver();
    }
    // prof|n: Energiesparprofil (0 Wandern, 1 Basis, 2 Maximal sparen, ab 0.8.0: 3 Automatik, 4 Nur Nachrichten, ab 0.8.16: 5 Tour); startet bei Bedarf neu
    // wifiloc / wifiloc|0|1: WLAN-Ortung ohne GPS (ab 0.8.14) → WL|an|status
    else if (!strcmp(cmd, "wifiloc") || !strncmp(cmd, "wifiloc|", 8)) {
        if (cmd[7] == '|') {
            settings().wifiLoc = atoi(cmd + 8) ? 1 : 0;
            saveSettings();
        }
        replyNow(("WL|" + std::to_string(settings().wifiLoc) + "|" + wifiLocStatus()).c_str());
    }
    // led / led|an|maske|herzschlag: LED-Einstellungen (ab 0.8.26) → LD|an|maske|herzschlag
    else if (!strcmp(cmd, "led") || !strncmp(cmd, "led|", 4)) {
        if (cmd[3] == '|') {
            char *f[3] = {nullptr};
            char *p = cmd + 4;
            for (int i = 0; i < 3 && p; i++) {
                f[i] = p;
                p = strchr(p, '|');
                if (p)
                    *p++ = 0;
            }
            if (f[0] && *f[0])
                settings().leds = atoi(f[0]) != 0;
            if (f[1] && *f[1])
                settings().ledMask = (uint8_t)(atoi(f[1]) & 63);
            saveSettings();
            if (f[2] && *f[2]) {
                config.device.led_heartbeat_disabled = atoi(f[2]) == 0;
                nodeDB->saveToDisk(SEGMENT_CONFIG);
            }
            settings().uiRev++;
        }
        char b[32];
        snprintf(b, sizeof(b), "LD|%u|%u|%u", settings().leds ? 1u : 0u, (unsigned)settings().ledMask,
                 config.device.led_heartbeat_disabled ? 0u : 1u);
        replyNow(b);
    }
    // gpsrest|n: Automatik, GPS in Ruhe (0 alle 2 min, 1 alle 5 min, 2 alle 15 min, 3 immer an)
    else if (!strncmp(cmd, "gpsrest|", 8)) {
        settings().gpsRest = (uint8_t)(atoi(cmd + 8) % 4);
        saveSettings();
        sendMode();
    }
    else if (!strncmp(cmd, "prof|", 5)) {
        bool reboot = applyProfile((uint8_t)atoi(cmd + 5));
        sendMode();
        if (reboot)
            rebootAtMsec = millis() + 3000;
    }
    // time|epoch: Uhrzeit vom Konfigurator (PC-Uhr), GPS-Zeit hat Vorrang
    else if (!strncmp(cmd, "time|", 5)) {
        if (getRTCQuality() < RTCQualityGPS)
            setClock(strtoul(cmd + 5, nullptr, 10));
    }
    else if (!strncmp(cmd, "ui|", 3)) {
        // ui|reihenfolge|seitenbits|startbausteine|antworten|tasten|statuszeile (leere Felder bleiben unverändert)
        char *f[6] = {nullptr};
        char *p = cmd + 3;
        for (int i = 0; i < 6 && p; i++) {
            f[i] = p;
            if (i == 5) // Statuszeile enthält selbst ein „|“ (links|rechts): Rest der Zeile
                break;
            p = strchr(p, '|');
            if (p)
                *p++ = 0;
        }
        Settings &s = settings();
        bool ok = true;
        if (f[0] && *f[0])
            ok &= setOrder(f[0]);
        if (f[1] && *f[1])
            s.pages = (uint8_t)(atoi(f[1]) | 0x20);
        if (f[2])
            ok &= setStart(f[2]);
        if (f[3] && *f[3])
            ok &= setReplies(f[3]);
        if (f[4] && *f[4])
            ok &= setKeys(f[4]);
        if (f[5] && *f[5])
            ok &= setBar(f[5]);
        s.uiRev++;
        saveSettings();
        if (!ok)
            reply("err|Designer: ungültiger Wert, Rest übernommen");
        sendUi();
    } else if (!strncmp(cmd, "mode|", 5)) {
        RadioMode want = !strcmp(cmd + 5, "kira") ? RADIO_KIRA : RADIO_MESHTASTIC;
        if (want != settings().radioMode) {
            settings().radioMode = want;
            saveSettings();
            LOG_INFO("[Kira] Funkmodus -> %s, Neustart", radioModeName(want));
            rebootAtMsec = millis() + 2000;
        }
        sendMode();
    } else
        reply("err|unbekannter Befehl");
}

// p|index|name|lat|lon|zeit … p|end|anzahl|ankunftsradius|ziel
void KiraModule::sendWaypoints()
{
    if (!kiraNav)
        return reply("err|Navigation nicht verfügbar");
    const auto &w = kiraNav->waypoints();
    char b[96];
    for (size_t i = 0; i < w.size(); i++) {
        snprintf(b, sizeof(b), "p|%u|%s|%ld|%ld|%lu", (unsigned)i, w[i].name, (long)w[i].lat, (long)w[i].lon, (unsigned long)w[i].time);
        reply(b);
    }
    snprintf(b, sizeof(b), "p|end|%u|%u|%s|%u", (unsigned)w.size(), (unsigned)settings().arrive,
             kiraNav->target().kind == TARGET_NONE ? "" : kiraNav->target().name, (unsigned)settings().mapFollow);
    reply(b);
}

// wpa|name|lat|lon (anlegen) · wpq|name|lat|lon (anlegen ohne Antwort) · wpr|i|name (umbenennen) · wpd|i (löschen) · wpx (alle löschen) · wps|i (ins Mesh senden) · wpg|i (als Ziel)
void KiraModule::waypointCommand(char *cmd)
{
    if (!kiraNav)
        return reply("err|Navigation nicht verfügbar");
    char *f[3] = {nullptr};
    char *p = cmd + 4;
    for (int i = 0; i < 3 && p; i++) {
        f[i] = p;
        p = strchr(p, '|');
        if (p)
            *p++ = 0;
    }
    bool ok = false;
    size_t idx = f[0] ? strtoul(f[0], nullptr, 10) : 0;
    switch (cmd[2]) {
    case 'q': // wie wpa, aber ohne Liste als Antwort (viele Wegpunkte auf einmal, danach wpl)
        if (f[2] && kiraNav->addWaypoint(f[0], strtol(f[1], nullptr, 10), strtol(f[2], nullptr, 10), getValidTime(RTCQualityDevice)))
            return;
        return reply("err|Wegpunkt: nicht gespeichert (voll oder ungültig)");
    case 'a':
        ok = f[2] && kiraNav->addWaypoint(f[0], strtol(f[1], nullptr, 10), strtol(f[2], nullptr, 10), getValidTime(RTCQualityDevice));
        break;
    case 'r':
        ok = f[1] && kiraNav->renameWaypoint(idx, f[1]);
        break;
    case 'd':
        ok = kiraNav->removeWaypoint(idx);
        break;
    case 's':
        ok = kiraNav->sendWaypointToMesh(idx);
        break;
    case 'g':
        if (idx < kiraNav->waypoints().size()) {
            const Waypoint &w = kiraNav->waypoints()[idx];
            Target t;
            t.kind = TARGET_POINT;
            strncpy(t.name, w.name, sizeof(t.name) - 1);
            t.lat = w.lat;
            t.lon = w.lon;
            kiraNav->setTarget(t);
            ok = true;
        }
        break;
    }
    if (!ok)
        reply("err|Wegpunkt: Aktion nicht möglich (voll, ungültig oder nicht gefunden)");
    sendWaypoints();
}

// Offline-Karte: mapb|bytes (Beginn) · mapd|offset|base64 (Daten) · mapq (Stand) · mape (fertig) · mapx (löschen) · mapi (Info)
// Antworten: k|ready · k|a|bytes (nach jedem mapd) bzw. k|a|bytes|erwartet|läuft|frei|befehle|verzögert|verloren (auf mapq) · k|ok|bytes · k|info|bytes|stufe|latMin|lonMin|latMax|lonMax · k|none
void KiraModule::mapCommand(char *cmd)
{
    KiraMapFile &m = mapFile();
    std::string err;
    char b[120];
    if (!strncmp(cmd, "mapd|", 5)) {
        // mapd|offset|base64 – jedes Stück wird sofort mit dem Stand quittiert (k|a|bytes); Stücke mit falschem
        // Offset (Wiederholung oder eins davor verloren) werden verworfen, der Konfigurator macht beim Stand weiter
        char *data = strchr(cmd + 5, '|');
        uint32_t off = strtoul(cmd + 5, nullptr, 10);
        if (data && off == m.received() && !m.appendBase64(data + 1))
            return replyNow("err|Karte: Daten konnten nicht geschrieben werden");
        snprintf(b, sizeof(b), "k|a|%lu", (unsigned long)m.received());
        replyNow(b);
    } else if (!strcmp(cmd, "mapq")) {
        // Stand: empfangen|erwartet|1 = Empfang läuft (zum Fortsetzen nach einer Unterbrechung)
        // + Diagnose: freie Plätze zum Handy, Befehle empfangen, Antworten verzögert, verloren
        snprintf(b, sizeof(b), "k|a|%lu|%lu|%d|%d|%lu|%lu|%lu", (unsigned long)m.received(), (unsigned long)m.expected(),
                 m.isUploading() ? 1 : 0, service->toPhoneFree(), (unsigned long)statCmds, (unsigned long)statDeferred,
                 (unsigned long)statDropped);
        replyNow(b);
    } else if (!strncmp(cmd, "mapb|", 5)) {
        if (m.beginUpload(strtoul(cmd + 5, nullptr, 10), err))
            replyNow("k|ready");
        else
            replyNow(("err|Karte: " + err).c_str());
    } else if (!strcmp(cmd, "mape")) {
        // wiederholbar: kam die erste Bestätigung nicht an, meldet ein zweites mape einfach wieder „ok“
        if (!m.isUploading() && m.available() && m.fileSize() == m.expected()) {
            snprintf(b, sizeof(b), "k|ok|%lu", (unsigned long)m.fileSize());
            replyNow(b);
        } else if (m.finishUpload(err)) {
            snprintf(b, sizeof(b), "k|ok|%lu", (unsigned long)m.fileSize());
            replyNow(b);
        } else
            replyNow(("err|Karte: " + err).c_str());
    } else if (!strcmp(cmd, "mapx")) {
        m.remove();
        replyNow("k|none");
    } else if (!strcmp(cmd, "mapi")) {
        if (!m.available())
            return replyNow("k|none");
        const MapHeader &h = m.header();
        snprintf(b, sizeof(b), "k|info|%lu|%u|%ld|%ld|%ld|%ld", (unsigned long)m.fileSize(), (unsigned)h.level, (long)h.latMin,
                 (long)h.lonMin, (long)h.latMax, (long)h.lonMax);
        replyNow(b);
    }
}

// t|<stück> … t|end|punkte — Inhalt: lat_i,lon_i,zeit je Zeile; id -1 = laufender bzw. neuester Track
void KiraModule::sendTrack(int id)
{
    if (!kiraNav)
        return reply("err|Navigation nicht verfügbar");
    if (id < 0)
        id = kiraNav->latestTrack();
    uint32_t pts = 0;
    for (const auto &t : kiraNav->tracks())
        if (t.id == id)
            pts = t.points;
    for (size_t off = 0, n = 0; id >= 0 && n < 380; off += 200, n++) { // Warteschlange fasst 400: Ende-Meldung muss noch hinein
        std::string c = kiraNav->trackChunk(off, 200, id);
        if (c.empty())
            break;
        reply(("t|" + c).c_str());
    }
    reply(("t|end|" + std::to_string(pts)).c_str());
}

// tk|id|start (Ortszeit, Epoche)|punkte|läuft … tk|end
void KiraModule::sendTrackList()
{
    if (kiraNav)
        for (const auto &t : kiraNav->tracks()) {
            char b[64];
            snprintf(b, sizeof(b), "tk|%u|%lu|%lu|%d", (unsigned)t.id, (unsigned long)t.start, (unsigned long)t.points,
                     kiraNav->runningTrack() == t.id ? 1 : 0);
            reply(b);
        }
    reply("tk|end");
}

void KiraModule::sendMenu()
{
    // in Stücken, eine Antwort hat höchstens ~230 Byte
    std::string t = menuText();
    for (size_t i = 0; i < t.size(); i += 200)
        reply(("M|" + t.substr(i, 200)).c_str());
    reply("M|end");
}

void KiraModule::sendTips()
{
    // in Stücken; nie mitten in einem UTF-8-Zeichen trennen (jedes Stück wird einzeln dekodiert)
    std::string t = tipsText();
    for (size_t i = 0; i < t.size();) {
        size_t n = std::min<size_t>(200, t.size() - i);
        while (n > 1 && i + n < t.size() && (t[i + n] & 0xC0) == 0x80)
            n--;
        reply(("T|" + t.substr(i, n)).c_str());
        i += n;
    }
    reply("T|end");
}

void KiraModule::sendUi()
{
    const Settings &s = settings();
    char out[240];
    snprintf(out, sizeof(out), "u|%s|%u|%s|%s|%s|%s", s.order, (unsigned)s.pages, s.start, s.replies, s.keys, s.bar);
    reply(out);
}

void KiraModule::handleRemote(const meshtastic_MeshPacket &mp, char *cmd)
{
#if CUSTOM_FEATURE_RADIO_STATS
    if (mp.transport_mechanism != meshtastic_MeshPacket_TransportMechanism_TRANSPORT_LORA)
        return;
    char out[64];
    if (!strncmp(cmd, "ping|", 5)) {
        // höchstens eine Antwort pro 2 s, damit niemand das Gerät zum Dauersenden bringt
        if (lastPongMs && millis() - lastPongMs < 2000)
            return;
        lastPongMs = millis();
        snprintf(out, sizeof(out), "pong|%lu|%d|%.1f", strtoul(cmd + 5, nullptr, 10), (int)mp.rx_rssi, mp.rx_snr);
        sendRadio(mp.from, out);
    } else if (!strncmp(cmd, "pong|", 5) && mp.to == nodeDB->getNodeNum()) {
        RangeResult r;
        char *p = cmd + 5;
        r.seq = strtoul(p, &p, 10);
        if (*p == '|')
            r.rssiThem = (int16_t)strtol(p + 1, &p, 10);
        if (*p == '|')
            r.snrThem = strtof(p + 1, &p);
        r.from = mp.from;
        r.rssiUs = (int16_t)mp.rx_rssi;
        r.snrUs = mp.rx_snr;
        r.atMs = millis();
        recordPong(r);
        LOG_INFO("[Kira] Pong %lu von !%08x: dort %d dBm / %.1f dB, hier %d dBm / %.1f dB", (unsigned long)r.seq, r.from,
                 r.rssiThem, r.snrThem, r.rssiUs, r.snrUs);
        if (pingFromClient) {
            snprintf(out, sizeof(out), "r|%lu|%08x|%d|%.1f|%d|%.1f|0", (unsigned long)r.seq, r.from, r.rssiThem, r.snrThem,
                     r.rssiUs, r.snrUs);
            reply(out);
        }
    }
#endif
}

bool KiraModule::sendPing()
{
#if CUSTOM_FEATURE_RADIO_STATS
    RadioStats &s = radioStats();
    char out[24];
    snprintf(out, sizeof(out), "ping|%lu", (unsigned long)++s.lastPingSeq);
    meshtastic_MeshPacket *p = allocDataPacket();
    if (!p)
        return false;
    p->to = NODENUM_BROADCAST;
    p->hop_limit = 0; // nur direkte Nachbarn = echte Reichweite
    p->want_ack = false;
    size_t len = strlen(out);
    memcpy(p->decoded.payload.bytes, out, len);
    p->decoded.payload.size = len;
    service->sendToMesh(p, RX_SRC_LOCAL, false);
    s.pingsSent++;
    LOG_INFO("[Kira] Ping %lu gesendet", (unsigned long)s.lastPingSeq);
    return true;
#else
    return false;
#endif
}

void KiraModule::sendRadio(uint32_t to, const char *text)
{
    meshtastic_MeshPacket *p = allocDataPacket();
    if (!p)
        return;
    p->to = to;
    p->hop_limit = 0;
    p->want_ack = false;
    size_t len = strlen(text);
    memcpy(p->decoded.payload.bytes, text, len);
    p->decoded.payload.size = len;
    service->sendToMesh(p, RX_SRC_LOCAL, false);
}

// Antworten ans Handy/den Konfigurator laufen über eine Warteschlange: lange Listen (Menü, Wegpunkte, Track)
// würden sonst die kleine Meshtastic-Warteschlange zum Handy überlaufen lassen.
class KiraOutbox : public concurrency::OSThread
{
  public:
    KiraOutbox() : OSThread("KiraOutbox") {}
    std::deque<std::string> q;
    void push(const char *t)
    {
        if (q.size() < 400)
            q.emplace_back(t);
        else if (kiraModule)
            kiraModule->statDropped++;
        setIntervalFromNow(0);
    }

  protected:
    int32_t runOnce() override
    {
        // je Durchlauf 2 Antworten, dann 50 ms Pause: so kommt die Verbindung zum Handy hinterher.
        // Ist die Warteschlange zum Handy fast voll, warten statt Antworten wegzuwerfen.
        for (int i = 0; i < 2 && !q.empty() && kiraModule; i++) {
            if (service->toPhoneFree() <= 2)
                return 100;
            kiraModule->sendRaw(q.front().c_str());
            q.pop_front();
        }
        return q.empty() ? INT32_MAX : 50;
    }
};
static KiraOutbox *outbox = nullptr;

void KiraModule::reply(const char *text)
{
    if (!outbox)
        outbox = new KiraOutbox();
    outbox->push(text);
}

void KiraModule::replyNow(const char *text)
{
    // Warteschlange zum Handy (fast) voll: die Antwort nicht verlieren, sondern später senden
    if (service->toPhoneFree() <= 2) {
        statDeferred++;
        reply(text);
        return;
    }
    sendRaw(text);
}

bool KiraModule::sendRaw(const char *text)
{
    meshtastic_MeshPacket *p = allocDataPacket();
    if (!p) {
        statDropped++;
        return false;
    }
    p->from = nodeDB->getNodeNum();
    p->to = nodeDB->getNodeNum();
    size_t len = strlen(text);
    if (len > sizeof(p->decoded.payload.bytes))
        len = sizeof(p->decoded.payload.bytes);
    memcpy(p->decoded.payload.bytes, text, len);
    p->decoded.payload.size = len;
    service->sendToPhone(p);
    return true;
}

void KiraModule::sendMode()
{
    char out[48];
    snprintf(out, sizeof(out), "m|%s|%s", settings().radioMode == RADIO_KIRA ? "kira" : "meshtastic", THINKKIRA_VERSION);
    reply(out);
    // WLAN: W|an(0/1)|verbunden(0/1)|ip – für „Per WLAN verbinden“ im Konfigurator
#if HAS_WIFI
    bool on = config.network.wifi_enabled, up = on && WiFi.status() == WL_CONNECTED;
    snprintf(out, sizeof(out), "W|%d|%d|%s", on ? 1 : 0, up ? 1 : 0, up ? WiFi.localIP().toString().c_str() : "");
#else
    snprintf(out, sizeof(out), "W|0|0|");
#endif
    reply(out);
    sendSos();
    sendAlarms();
    sendSaver();
    // Energie: E|profil (255 = eigene)|akku %|lädt
    // ab 0.8.13: |GPS in Ruhe (0 2 min, 1 5 min, 2 15 min, 3 immer an); ab 0.8.16: |Verbrauch 0,1 %/h (-1 unbekannt)
    snprintf(out, sizeof(out), "E|%u|%d|%d|%u|%d", (unsigned)currentProfile(), powerStatus ? ThinkKira::batteryShown() : -1,
             powerStatus && powerStatus->getIsCharging() ? 1 : 0, (unsigned)(settings().gpsRest % 4), ThinkKira::batteryRate10());
    reply(out);
    // Laufzeit und Grund des letzten Neustarts: B|grund|sekunden|freier Speicher (KB)
#ifdef ARCH_ESP32
    static const char *const REASONS[] = {"unbekannt", "Einschalten", "extern", "Software", "Absturz", "Watchdog (Interrupt)",
                                          "Watchdog (Task)", "Watchdog", "Tiefschlaf", "Spannungsabfall", "SDIO"};
    int rr = (int)esp_reset_reason();
    // ab 0.7.3 zusätzlich: volle und schnelle Bildwechsel seit dem Start
    unsigned long fullN = 0, fastN = 0;
#if defined(MESHTASTIC_INCLUDE_INKHUD)
    fullN = NicheGraphics::InkHUD::DisplayHealth::kiraFullCount;
    fastN = NicheGraphics::InkHUD::DisplayHealth::kiraFastCount;
#endif
    snprintf(out, sizeof(out), "B|%s|%lu|%lu|%lu|%lu", rr >= 0 && rr < 11 ? REASONS[rr] : "unbekannt", (unsigned long)(millis() / 1000),
             (unsigned long)(ESP.getFreeHeap() / 1024), fullN, fastN);
    reply(out);
#endif
}

void KiraModule::sendSos()
{
    const Settings &s = settings();
    char out[96];
    snprintf(out, sizeof(out), "O|%u|%u|%u|%s", (unsigned)s.sosDelay, (unsigned)s.sosRepeat, (unsigned)s.sosChannel, s.sosText);
    reply(out);
    snprintf(out, sizeof(out), "Ox|%u|%u", (unsigned)s.sosMode, (unsigned)s.sosMesh);
    reply(out);
    const char *urls[3] = {s.sosUrl1, s.sosUrl2, s.sosUrl3};
    for (int i = 0; i < 3; i++)
        reply((std::string("Ou|") + std::to_string(i + 1) + "|" + urls[i]).c_str());
}

void KiraModule::sendSaver()
{
    const Settings &s = settings();
    char out[120];
    // Z|wartezeit|stil|auffrischen|bild|text|logo (logo ab 0.7.2; text enthält nie „|“)
    snprintf(out, sizeof(out), "Z|%u|%u|%u|%d|%s|%u", (unsigned)s.saver, (unsigned)s.saverStyle, (unsigned)s.refresh, saverImageExists() ? 1 : 0,
             s.saverText, (unsigned)s.saverLogo);
    reply(out);
}

void KiraModule::sendAlarms()
{
    reply(("A|" + alarmsText()).c_str());
}

void KiraModule::sendInfo()
{
    SystemInfo i;
    collectSystemInfo(i);
    char out[200];
    snprintf(out, sizeof(out), "i|%s|%s|%lu|%lu|%lu|%lu|%lu|%u|%lu|%lu|%d|%d|%d", THINKKIRA_VERSION, i.gpsV2 ? "v2" : "v1",
             (unsigned long)(i.flashPhysical / 1024), (unsigned long)(i.flashConfigured / 1024), (unsigned long)(i.appUsed / 1024),
             (unsigned long)(i.appSlot / 1024), (unsigned long)(i.fsUsed / 1024), (unsigned)i.psramEfuseMB,
             (unsigned long)(i.psramUsable / 1024), (unsigned long)(i.heapFree / 1024),
             powerStatus ? (int)ThinkKira::batteryShown() : -1, powerStatus ? powerStatus->getBatteryVoltageMv() : -1,
             powerStatus && powerStatus->getHasUSB() ? 1 : 0);
    reply(out);
    snprintf(out, sizeof(out), "f|%lu", (unsigned long)(i.fsTotal / 1024));
    reply(out);
}

void KiraModule::sendStats()
{
    char out[80];
    RadioCounters c = radioCounters();
    RadioStats &s = radioStats();
    snprintf(out, sizeof(out), "s|%lu|%lu|%lu|%lu|%lu|%lu", (unsigned long)c.rxGood, (unsigned long)c.rxBad,
             (unsigned long)c.txGood, (unsigned long)c.txRelay, (unsigned long)s.pingsSent, (unsigned long)s.pongsReceived);
    reply(out);
    uint32_t now = millis();
    for (const HeardPacket &h : s.heard) {
        if (!h.atMs)
            break;
        snprintf(out, sizeof(out), "h|%08x|%d|%.1f|%lu", h.from, h.rssi, h.snr, (unsigned long)((now - h.atMs) / 1000));
        reply(out);
    }
    for (const RangeResult &r : s.range) {
        if (!r.atMs)
            break;
        snprintf(out, sizeof(out), "r|%lu|%08x|%d|%.1f|%d|%.1f|%lu", (unsigned long)r.seq, r.from, r.rssiThem, r.snrThem,
                 r.rssiUs, r.snrUs, (unsigned long)((now - r.atMs) / 1000));
        reply(out);
    }
    reply("s|end");
}

void KiraModule::wifiScan()
{
#if HAS_WIFI && CUSTOM_FEATURE_WIFI_SCAN
    bool wasOff = WiFi.getMode() == WIFI_OFF;
    if (wasOff)
        WiFi.mode(WIFI_STA);
    // Aktive Suche, 120 ms je Kanal (ca. 1,6 s), versteckte Netze nicht anzeigen.
    int count = WiFi.scanNetworks(false, false, false, 120);
    char line[64];
    int sent = 0;
    for (int i = 0; i < count && sent < 15; i++) {
        String ssid = WiFi.SSID(i);
        if (ssid.length() == 0)
            continue;
        snprintf(line, sizeof(line), "w|%d|%d|%s", (int)WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? 1 : 0,
                 ssid.c_str());
        reply(line);
        sent++;
    }
    WiFi.scanDelete();
    if (wasOff && !config.network.wifi_enabled)
        WiFi.mode(WIFI_OFF);
    snprintf(line, sizeof(line), "w|end|%d", sent);
    reply(line);
    LOG_INFO("[Kira] WLAN-Suche: %d Netze", sent);
#else
    reply("w|end|-1");
#endif
}

// Alter Standardname „Meshtastic abcd“ → „ThinkKira abcd“ (Kennung bleibt). Einmal nach dem Start.
void renameDefaultOwner()
{
    static bool done = false;
    if (done || !nodeDB || !service || !nodeInfoModule)
        return;
    done = true;
    char old[40];
    snprintf(old, sizeof(old), "Meshtastic %04x", nodeDB->getNodeNum() & 0x0ffff);
    if (strcmp(owner.long_name, old) != 0)
        return;
    snprintf(owner.long_name, sizeof(owner.long_name), "ThinkKira %04x", nodeDB->getNodeNum() & 0x0ffff);
    service->reloadOwner(true);
    nodeDB->saveToDisk(SEGMENT_DEVICESTATE | SEGMENT_NODEDATABASE);
    LOG_INFO("[Kira] Gerätename -> %s", owner.long_name);
}

void setupModule()
{
    settings(); // früh laden (Funkmodus)
    autoProfileDefault();
    // Knotenliste bei jedem Start leeren (Sven, ab 0.8.8): sie gilt dann nur für das aktuelle Funknetz
    // (Meshtastic oder Kira-Funk, Wechsel nur mit Neustart). Favoriten bleiben. Nachrichten liegen ohnehin nur im RAM.
    if (nodeDB && nodeDB->getNumMeshNodes() > 1) {
        nodeDB->resetNodes(true);
        nodeDB->saveToDisk(SEGMENT_NODEDATABASE);
    }
    kiraModule = new KiraModule();
#if CUSTOM_FEATURE_RADIO_STATS
    new KiraStatsModule();
#endif
#if defined(MESHTASTIC_INCLUDE_INKHUD)
    kiraMessages = new KiraMessageModule();
#endif
    new KiraNav();
    new KiraWaypointRx();
}

} // namespace ThinkKira
#endif
