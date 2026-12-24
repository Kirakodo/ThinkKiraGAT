// ThinkKiraGAT – Befehlskanal für den Konfigurator (USB oder Bluetooth), Port 287.
// Nur vom angeschlossenen Client (nicht über Funk). Antworten gehen als Text auf Port 287 zurück:
//   "kget"            -> "k|schluessel=wert" je Einstellung, dann "k|end|<version>"
//   "kset|schluessel=wert" -> "k|ok|schluessel" oder "err|…"; Funkmodus/Energie mit Bluetooth-Wechsel: Neustart
//   Offline-Karte: gibt es nicht (kein Speicher-Chip), map*-Befehle melden „keine Karte“
//   Karte & Wegpunkte (Web-Seite): get -> m|funk|version · hb -> hb · pos -> P|lat|lon|fix|sats|zeit · find|sek -> F|sek
//   wpl -> p|i|name|lat|lon|zeit … p|end|anzahl|0|ziel|kartefolgt · wpa|name|lat|lon · wpq|… (ohne Antwort) · wpr|i|name
//   · wpd|i · wpx · wpg|i (als Ziel) · wps|i (nur Liste)
//   Routen: rtb|Name · rta|name|lat|lon · rte -> R|ok|punkte|routen · rtl -> R|#|Name, R|name|lat|lon …, R|end|routen|aktiv|punkt
//   · rtd|Name ("" = alle) · rts|nr|ab (Route starten, ab 0) · Tracks: trk[|id] -> t|stück … t|end|punkte · tls -> tk|id|start|punkte|läuft … tk|end
//   · trc[|id] (löschen) · tron / troff (Aufzeichnung) · mapfollow|n · arrive|m
//   Textkonsole wie am USB-Kabel (KiraCli.h): c|<Befehl> -> c|zeile\nzeile …, zuletzt c|end
//   Wetter: wx|W1|… (Zeile von WeatherNow format=kira) -> x|ok
// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "GPSStatus.h"
#include "KiraCli.h"
#include "KiraTrack.h"
#include "KiraNav.h"
#include "KiraWeather.h"
#include "WaypointStore.h"
#include "mesh/generated/meshtastic/mesh.pb.h"
#include <pb_encode.h>
#include "KiraPower.h"
#include "KiraSettings.h"
#include "KiraMqtt.h"
#if !MESHTASTIC_EXCLUDE_MQTT
#include "mqtt/MQTT.h"
#endif
#include "MeshService.h"
#include "NodeDB.h"
#include "PowerStatus.h"
#include "mesh/Throttle.h"
#include "main.h"
#include "concurrency/OSThread.h"
#include "mesh/SinglePortModule.h"
#include <deque>
#include <stdlib.h>
#include <string.h>

#ifndef THINKKIRA_GAT_VERSION
#define THINKKIRA_GAT_VERSION "?"
#endif

namespace ThinkKira
{
void findRequest(uint32_t sek); // KiraShell.cpp: Gerät suchen (piepen + blinken), 0 = aus

// 0 aus oder nicht verbunden, 1 verbunden (WLAN), 2 läuft über Programm/App (MQTT Client Proxy)
unsigned mqttState()
{
#if !MESHTASTIC_EXCLUDE_MQTT
    if (moduleConfig.mqtt.enabled && mqtt)
        return moduleConfig.mqtt.proxy_to_client_enabled ? 2 : mqtt->isConnectedDirectly() ? 1 : 0;
#endif
    return 0;
}

class KiraCmdModule : public SinglePortModule
{
  public:
    KiraCmdModule() : SinglePortModule("thinkkira", (meshtastic_PortNum)287) {}

  protected:
    ProcessMessage handleReceived(const meshtastic_MeshPacket &mp) override
    {
        if (!isFromUs(&mp))
            return ProcessMessage::STOP; // nicht über Funk
        char cmd[240] = {0};
        size_t n = mp.decoded.payload.size < sizeof(cmd) - 1 ? mp.decoded.payload.size : sizeof(cmd) - 1;
        memcpy(cmd, mp.decoded.payload.bytes, n);
        if (!strncmp(cmd, "c|", 2)) // Textkonsole (KiraCli.h): c|help → c|zeile\nzeile …, c|end
            cliPort(cmd + 2, true);
        else if (!strcmp(cmd, "kget"))
            sendAll();
        else if (!strncmp(cmd, "kset|", 5))
            set(cmd + 5);
        else if (!strncmp(cmd, "map", 3) && strncmp(cmd, "mapfollow|", 10))
            mapCommand(cmd);
        else if (!strcmp(cmd, "get")) {
            char b[48];
            snprintf(b, sizeof(b), "m|%s|%s", settings().radioMode == RADIO_KIRA ? "kira" : "meshtastic", THINKKIRA_GAT_VERSION);
            reply(b);
        } else if (!strcmp(cmd, "hb"))
            reply("hb");
        else if (!strcmp(cmd, "mqtt") || !strncmp(cmd, "mqtt|", 5)) {
            // mqtt / mqtt|maske: Auswahl für MQTT (KiraMqtt.h) → mq|maske|verbunden (0 nein, 1 direkt per WLAN, 2 über Programm/App)
            if (cmd[4] == '|') {
                settings().mqttMask = (uint16_t)(atoi(cmd + 5) & MQTT_ALL);
                saveSettings();
            }
            char b[24];
            snprintf(b, sizeof(b), "mq|%u|%u", (unsigned)settings().mqttMask, mqttState());
            reply(b);
        }
        else if (!strcmp(cmd, "live") || !strncmp(cmd, "live|", 5))
            liveCommand(cmd);
        else if (!strcmp(cmd, "find") || !strncmp(cmd, "find|", 5)) { // Gerät suchen (Ortung im Programm) -> F|sekunden
            int sek = cmd[4] == '|' ? atoi(cmd + 5) : 30;
            if (sek < 0) sek = 0;
            if (sek > 120) sek = 120;
            findRequest((uint32_t)sek);
            char b[16];
            snprintf(b, sizeof(b), "F|%d", sek);
            reply(b);
        }
        else if (!strcmp(cmd, "pos")) {
            char b[80];
            snprintf(b, sizeof(b), "P|%ld|%ld|%d|%u|%lu", (long)localPosition.latitude_i, (long)localPosition.longitude_i,
                     gpsStatus && gpsStatus->getHasLock() ? 1 : 0, gpsStatus ? (unsigned)gpsStatus->getNumSatellites() : 0u,
                     (unsigned long)localPosition.time);
            reply(b);
        } else if (!strcmp(cmd, "wpl"))
            sendWaypoints();
        else if (!strncmp(cmd, "rt", 2))
            routeCommand(cmd);
        else if (!strcmp(cmd, "trk") || !strncmp(cmd, "trk|", 4)) {
            int id = cmd[3] == '|' ? atoi(cmd + 4) : -1;
            if (id < 0) { // laufender bzw. neuester Track
                id = runningTrack();
                if (id < 0 && !trackList().empty())
                    id = trackList().back().id;
            }
            queue(std::string("\x01T") + std::to_string(id));
        } else if (!strcmp(cmd, "tls"))
            sendTrackList();
        else if (!strcmp(cmd, "trc")) {
            if (trackOn())
                setTracking(false);
            trackClearAll();
            reply("t|cleared");
        } else if (!strncmp(cmd, "trc|", 4)) {
            int id = atoi(cmd + 4);
            if (id == runningTrack())
                setTracking(false);
            trackDelete((uint16_t)id);
            sendTrackList();
        } else if (!strcmp(cmd, "tron") || !strcmp(cmd, "troff")) {
            if (!setTracking(cmd[2] == 'o' && cmd[3] == 'n'))
                reply("err|Track: kein Speicher frei (Kartenspeicher fehlt oder ist voll belegt)");
            sendTrackList();
        } else if (!strncmp(cmd, "mapfollow|", 10)) {
            settings().mapFollow = (uint8_t)(atoi(cmd + 10) % 3);
            saveSettings();
            sendWaypoints();
        } else if (!strncmp(cmd, "arrive|", 7)) {
            int a = atoi(cmd + 7);
            settings().arrive = (uint16_t)(a < 5 ? 5 : a > 500 ? 500 : a);
            saveSettings();
            sendWaypoints();
        }
        else if (!strncmp(cmd, "wx|", 3)) // Wetter vom Konfigurator (WeatherNow format=kira)
            reply(weatherSet(cmd + 3, 0) ? "x|ok" : "err|Wetterzeile ungültig");
        else if (!strncmp(cmd, "wp", 2))
            waypointCommand(cmd);
        else if (!cliPort(cmd, false)) // „help“ geht auch ohne c|
            reply("err|unbekannter Befehl");
        return ProcessMessage::STOP;
    }

  private:
    void sendWaypoints()
    {
        const auto &w = waypointStore.getWaypoints();
        char b[120];
        unsigned i = 0;
        for (const auto &e : w) {
            snprintf(b, sizeof(b), "p|%u|%s|%ld|%ld|%lu", i++, e.waypoint.name, (long)e.waypoint.latitude_i, (long)e.waypoint.longitude_i,
                     (unsigned long)e.receivedTime);
            reply(b);
        }
        snprintf(b, sizeof(b), "p|end|%u|%u|%s|%u", (unsigned)w.size(), (unsigned)settings().arrive,
                 navTarget().kind == TARGET_NONE ? "" : navTarget().name, (unsigned)settings().mapFollow);
        reply(b);
    }
    void sendTrackList()
    {
        char b[64];
        for (const TrackInfo &t : trackList()) {
            snprintf(b, sizeof(b), "tk|%u|%lu|%lu|%d", (unsigned)t.id, (unsigned long)t.start, (unsigned long)t.points,
                     runningTrack() == t.id ? 1 : 0);
            reply(b);
        }
        reply("tk|end");
    }
    void routeCommand(char *cmd)
    {
        char b[64];
        if (!strcmp(cmd, "rtb") || !strncmp(cmd, "rtb|", 4))
            routeBegin(cmd[3] == '|' && cmd[4] ? cmd + 4 : "Route");
        else if (!strncmp(cmd, "rta|", 4)) {
            char *name = cmd + 4, *la = strchr(name, '|'), *lo = la ? strchr(la + 1, '|') : nullptr;
            if (la && lo) {
                *la = 0;
                routeAdd(name, strtol(la + 1, nullptr, 10), strtol(lo + 1, nullptr, 10));
            }
        } else if (!strcmp(cmd, "rte")) {
            int n = routeCommit();
            if (n < 0)
                return reply("err|Route nicht gespeichert (höchstens 12 Routen)");
            snprintf(b, sizeof(b), "R|ok|%d|%u", n, (unsigned)navRoutes().size());
            reply(b);
        } else if (!strcmp(cmd, "rtd") || !strncmp(cmd, "rtd|", 4)) {
            if (!routeDelete(cmd[3] == '|' ? cmd + 4 : ""))
                return reply("err|Route nicht gefunden");
            snprintf(b, sizeof(b), "R|ok|0|%u", (unsigned)navRoutes().size());
            reply(b);
        } else if (!strcmp(cmd, "rtl"))
            queue("\x01R");
        else if (!strncmp(cmd, "rts|", 4)) {
            char *from = strchr(cmd + 4, '|');
            if (!navStartRoute((size_t)atoi(cmd + 4), from ? (size_t)atoi(from + 1) : 0))
                return reply("err|Route nicht gefunden");
            queue("\x01R");
        } else
            reply("err|unbekannter Befehl");
    }
    const StoredWaypoint *wpAt(int i)
    {
        const auto &w = waypointStore.getWaypoints();
        return i >= 0 && i < (int)w.size() ? &w[i] : nullptr;
    }
    // wpa|name|lat|lon · wpq|name|lat|lon · wpr|i|name · wpd|i · wpx · wpg|i · wps|i
    void waypointCommand(char *cmd)
    {
        char *f[3] = {nullptr};
        char *p = cmd[3] == '|' ? cmd + 4 : nullptr;
        for (int i = 0; i < 3 && p; i++) {
            f[i] = p;
            p = strchr(p, '|');
            if (p)
                *p++ = 0;
        }
        std::string name;
        bool ok = true;
        if (!strncmp(cmd, "wpa", 3) || !strncmp(cmd, "wpq", 3)) {
            ok = f[0] && f[1] && f[2] && navAddAt(f[0], strtol(f[1], nullptr, 10), strtol(f[2], nullptr, 10), name);
            if (cmd[2] == 'q')
                return;
        } else if (!strncmp(cmd, "wpx", 3)) {
            std::vector<uint32_t> ids;
            for (const auto &e : waypointStore.getWaypoints())
                ids.push_back(e.waypoint.id);
            for (uint32_t id : ids)
                navRemoveWaypoint(id);
        } else if (!strncmp(cmd, "wpd", 3)) {
            const StoredWaypoint *e = f[0] ? wpAt(atoi(f[0])) : nullptr;
            ok = e && navRemoveWaypoint(e->waypoint.id);
        } else if (!strncmp(cmd, "wpg", 3)) {
            const StoredWaypoint *e = f[0] ? wpAt(atoi(f[0])) : nullptr;
            if ((ok = e != nullptr))
                navSetWaypoint(e->waypoint.id);
        } else if (!strncmp(cmd, "wpr", 3)) {
            const StoredWaypoint *e = f[0] && f[1] ? wpAt(atoi(f[0])) : nullptr;
            if ((ok = e != nullptr)) {
                meshtastic_Waypoint wp = e->waypoint;
                snprintf(wp.name, sizeof(wp.name), "%s", f[1]);
                meshtastic_MeshPacket pk = meshtastic_MeshPacket_init_zero;
                pk.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
                pk.decoded.portnum = meshtastic_PortNum_WAYPOINT_APP;
                pk.decoded.payload.size = pb_encode_to_bytes(pk.decoded.payload.bytes, sizeof(pk.decoded.payload.bytes), &meshtastic_Waypoint_msg, &wp);
                pk.from = nodeDB->getNodeNum();
                ok = pk.decoded.payload.size && waypointStore.addFromPacket(pk, true);
            }
        }
        if (!ok)
            reply("err|Wegpunkt: Aktion nicht möglich (ungültig oder nicht gefunden)");
        sendWaypoints();
    }
    // Offline-Karte gibt es am GAT562 nicht (kein Speicher-Chip). Antwort so, dass die Web-Seite „keine Karte“ zeigt.
    void mapCommand(const char *cmd)
    {
        if (!strcmp(cmd, "mapi") || !strcmp(cmd, "mapx"))
            reply("k|none|0");
        else
            reply("err|Karte: kein Kartenspeicher im Gerät");
    }
    // Antworten laufen über eine Warteschlange: lange Listen (Wegpunkte, Routen, Track) würden sonst die kleine
    // Meshtastic-Warteschlange zum Handy/Konfigurator (16 Plätze) überlaufen lassen. Routen und Tracks entstehen dabei
    // erst beim Senden (Platzhalter „\x01R“ bzw. „\x01T<id>“), damit nichts Großes im RAM liegt.
    class Outbox : public concurrency::OSThread
    {
      public:
        explicit Outbox(KiraCmdModule *m) : OSThread("KiraOut"), mod(m) {}
        std::deque<std::string> q;
        void push(std::string t)
        {
            if (q.size() < 120)
                q.push_back(std::move(t));
            setIntervalFromNow(0);
        }

      protected:
        KiraCmdModule *mod;
        // Stand beim Erzeugen von Routen-/Track-Antworten
        int ri = -1, pi = 0;
        uint32_t ti = 0;
        bool next(std::string &out) // nächste fertige Antwort, false = nichts mehr
        {
            while (!q.empty()) {
                std::string &f = q.front();
                if (f.size() < 2 || f[0] != '\x01') {
                    out = f;
                    q.pop_front();
                    return true;
                }
                if (f[1] == 'R' && routeLine(out))
                    return true;
                if (f[1] == 'T' && trackLine(atoi(f.c_str() + 2), out))
                    return true;
                q.pop_front();
                ri = -1;
                pi = 0;
                ti = 0;
            }
            return false;
        }
        bool routeLine(std::string &out)
        {
            const std::vector<Route> &r = navRoutes();
            char b[64];
            if (ri == -2)
                return false;
            if (ri == -1) {
                ri = 0;
                pi = -1;
            }
            if (ri >= (int)r.size()) {
                snprintf(b, sizeof(b), "R|end|%u|%d|%d", (unsigned)r.size(), navRouteNo(), navRouteIdx());
                ri = -2;
            } else if (pi < 0) {
                snprintf(b, sizeof(b), "R|#|%s", r[ri].name);
                pi = 0;
            } else if (pi < (int)r[ri].pts.size()) {
                const RoutePoint &w = r[ri].pts[pi++];
                snprintf(b, sizeof(b), "R|%s|%ld|%ld", w.name, (long)w.lat, (long)w.lon);
            } else {
                ri++;
                pi = -1;
                return routeLine(out);
            }
            out = b;
            return true;
        }
        bool trackLine(int id, std::string &out)
        {
            if (ti == 0xFFFFFFFF)
                return false;
            uint32_t pts = 0;
            for (const TrackInfo &t : trackList())
                if (t.id == id)
                    pts = t.points;
            out = "t|";
            int32_t la, lo;
            uint32_t tm;
            char b[48];
            while (ti < pts && out.size() < 180 && trackRead((uint16_t)id, ti, la, lo, tm)) {
                snprintf(b, sizeof(b), "%ld,%ld,%lu\n", (long)la, (long)lo, (unsigned long)tm);
                out += b;
                ti++;
            }
            if (out.size() > 2)
                return true;
            out = "t|end|" + std::to_string(pts);
            ti = 0xFFFFFFFF;
            return true;
        }
        int32_t runOnce() override
        {
            for (int i = 0; i < 4; i++) {
                if (service->toPhoneFree() <= 3)
                    return 40;
                std::string t;
                if (!next(t))
                    return INT32_MAX;
                mod->sendRaw(t.c_str());
            }
            return 20;
        }
    };
    Outbox *outbox = nullptr;
    void queue(std::string t)
    {
        if (!outbox)
            outbox = new Outbox(this);
        outbox->push(std::move(t));
    }

  public:
    void reply(const char *text) { queue(text); }
    void sendRaw(const char *text)
    {
        meshtastic_MeshPacket *p = allocDataPacket();
        if (!p)
            return;
        p->from = p->to = nodeDB->getNodeNum();
        size_t len = strlen(text);
        if (len > sizeof(p->decoded.payload.bytes))
            len = sizeof(p->decoded.payload.bytes);
        memcpy(p->decoded.payload.bytes, text, len);
        p->decoded.payload.size = len;
        service->sendToPhone(p);
    }

  private:
    // live|an|sekunden|name|url speichert, live|pos holt die nächste fällige Meldung. Immer: lv|an|sek||name|url (wie M5).
    // Ohne Position hat LP nur beim ersten Mal nach dem Einschalten ein |1 am Ende: Das Programm meldet das Gerät dann ohne Position.
    // LP|lat|lon|fix|sats|zeit|akku gibt es je Abstand nur einmal, damit PC und Handy zusammen nicht doppelt senden.
    void liveCommand(char *cmd)
    {
        Settings &s = settings();
        const bool pos = !strcmp(cmd, "live|pos");
        if (cmd[4] == '|' && !pos) {
            char *on = cmd + 5, *ev = strchr(on, '|'), *nm = ev ? strchr(ev + 1, '|') : nullptr;
            char *url = nm ? strchr(nm + 1, '|') : nullptr;
            if (url && !strpbrk(cmd, "\r\n") && strlen(url + 1) < sizeof(s.liveUrl) && (size_t)(url - nm - 1) < sizeof(s.liveName)) {
                s.liveOn = atoi(on) != 0;
                s.liveEvery = liveSeconds(atoi(ev + 1));
                memcpy(s.liveName, nm + 1, url - nm - 1);
                s.liveName[url - nm - 1] = 0;
                strcpy(s.liveUrl, url + 1);
                saveSettings();
                liveLast = 0;
                liveHello = false;
            } else
                reply("err|Live-Standort: Angaben ungültig");
        }
        char b[240];
        snprintf(b, sizeof(b), "lv|%u|%u||%s|%s", s.liveOn, s.liveEvery, s.liveName, s.liveUrl);
        reply(b);
        if (!pos || !s.liveOn || !s.liveUrl[0] || (liveLast && Throttle::isWithinTimespanMs(liveLast, s.liveEvery * 1000UL - 1500)))
            return;
        const bool ort = localPosition.latitude_i || localPosition.longitude_i, hello = !ort && !liveHello;
        if (ort)
            liveLast = millis() | 1; // 0 = sofort fällig
        else
            liveHello = true;
        snprintf(b, sizeof(b), "LP|%ld|%ld|%d|%u|%lu|%d%s", (long)localPosition.latitude_i, (long)localPosition.longitude_i,
                 gpsStatus && gpsStatus->getHasLock() ? 1 : 0, gpsStatus ? (unsigned)gpsStatus->getNumSatellites() : 0u,
                 (unsigned long)localPosition.time,
                 powerStatus && powerStatus->getHasBattery() ? (int)powerStatus->getBatteryChargePercent() : -1, hello ? "|1" : "");
        reply(b);
    }
    uint32_t liveLast = 0;  // letzte ausgegebene Meldung
    bool liveHello = false; // seit dem Einschalten schon einmal ohne Position gemeldet
    void sendAll()
    {
        char t[640], line[240];
        settingsText(t, sizeof(t));
        for (char *s = t; *s;) {
            char *e = strchr(s, '\n');
            if (e)
                *e = 0;
            snprintf(line, sizeof(line), "k|%s", s);
            reply(line);
            if (!e)
                break;
            s = e + 1;
        }
        snprintf(line, sizeof(line), "k|end|%s", THINKKIRA_GAT_VERSION);
        reply(line);
    }
    void set(char *kv)
    {
        char *eq = strchr(kv, '=');
        if (!eq) {
            reply("err|Format: schluessel=wert");
            return;
        }
        *eq = 0;
        const char *key = kv, *val = eq + 1;
        char out[64];
        if (!strcmp(key, "profile")) {
            int p = atoi(val);
            if (p < 0 || p >= PROF_COUNT) {
                reply("err|Energieprofil ungültig");
                return;
            }
            bool reboot = applyProfile((uint8_t)p);
            snprintf(out, sizeof(out), "k|ok|%s", key);
            reply(out);
            if (reboot)
                rebootAtMsec = millis() + 2000;
            return;
        }
        RadioMode before = settings().radioMode;
        if (!setSetting(key, val)) {
            snprintf(out, sizeof(out), "err|unbekannte Einstellung %s", key);
            reply(out);
            return;
        }
        saveSettings();
        snprintf(out, sizeof(out), "k|ok|%s", key);
        reply(out);
        if (settings().radioMode != before) // neues Sync-Word gilt erst nach dem Neustart
            rebootAtMsec = millis() + 2000;
    }
};

static KiraCmdModule *cmdModule = nullptr;
void setupCmd()
{
    if (!cmdModule)
        cmdModule = new KiraCmdModule();
}
void cliSend(const char *text)
{
    if (cmdModule)
        cmdModule->reply(text);
}
void cliFind(uint32_t seconds)
{
    findRequest(seconds);
}

} // namespace ThinkKira
#endif
