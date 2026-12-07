// ThinkKiraGAT – Befehlskanal für den Konfigurator (USB oder Bluetooth), Port 287 wie bei ThinkKiraM5.
// Nur vom angeschlossenen Client (nicht über Funk). Antworten gehen als Text auf Port 287 zurück:
//   "kget"            -> "k|schluessel=wert" je Einstellung, dann "k|end|<version>"
//   "kset|schluessel=wert" -> "k|ok|schluessel" oder "err|…"; Funkmodus/Energie mit Bluetooth-Wechsel: Neustart
//   Offline-Karte wie ThinkKiraM5: mapb|bytes -> k|ready · mapd|offset|base64 -> k|a|bytes · mapq -> k|a|bytes|erwartet|läuft
//   Karte & Wegpunkte (Web-Seite wie ThinkKiraM5): get -> m|funk|version · hb -> hb · pos -> P|lat|lon|fix|sats|zeit
//   wpl -> p|i|name|lat|lon|zeit … p|end|anzahl|0|ziel|kartefolgt · wpa|name|lat|lon · wpq|… (ohne Antwort) · wpr|i|name
//   · wpd|i · wpx · wpg|i (als Ziel) · wps|i (nur Liste)
//   Routen: rtb|Name · rta|name|lat|lon · rte -> R|ok|punkte|routen · rtl -> R|#|Name, R|name|lat|lon …, R|end|routen|aktiv|punkt
//   · rtd|Name ("" = alle) · rts|nr|ab (Route starten, ab 0) · Tracks: trk[|id] -> t|stück … t|end|punkte · tls -> tk|id|start|punkte|läuft … tk|end
//   · trc[|id] (löschen) · tron / troff (Aufzeichnung) · mapfollow|n · arrive|m
//   · mape -> k|ok|bytes · mapx -> k|none · mapi -> k|info|bytes|stufe|latMin|lonMin|latMax|lonMax|speicher oder k|none|speicher
// SPDX-License-Identifier: GPL-3.0-only
#include "configuration.h"
#if defined(THINKKIRA_GAT) && !HAS_SCREEN
#include "GPSStatus.h"
#include "KiraMap.h"
#include "KiraNav.h"
#include "WaypointStore.h"
#include "mesh/generated/meshtastic/mesh.pb.h"
#include <pb_encode.h>
#include "KiraPower.h"
#include "KiraSettings.h"
#include "MeshService.h"
#include "NodeDB.h"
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
        if (!strcmp(cmd, "kget"))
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
        else if (!strncmp(cmd, "wp", 2))
            waypointCommand(cmd);
        else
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
    void mapCommand(const char *cmd)
    {
        KiraMapFile &m = mapFile();
        std::string err;
        char b[120];
        if (!strncmp(cmd, "mapd|", 5)) {
            // Stück mit falschem Offset (Wiederholung) verwerfen; der Konfigurator macht beim gemeldeten Stand weiter
            const char *data = strchr(cmd + 5, '|');
            uint32_t off = strtoul(cmd + 5, nullptr, 10);
            if (data && off == m.received() && !m.appendBase64(data + 1))
                return reply("err|Karte: Daten konnten nicht geschrieben werden");
            snprintf(b, sizeof(b), "k|a|%lu", (unsigned long)m.received());
            reply(b);
        } else if (!strcmp(cmd, "mapq")) {
            snprintf(b, sizeof(b), "k|a|%lu|%lu|%d", (unsigned long)m.received(), (unsigned long)m.expected(), m.isUploading() ? 1 : 0);
            reply(b);
        } else if (!strncmp(cmd, "mapb|", 5)) {
            if (m.beginUpload(strtoul(cmd + 5, nullptr, 10), err))
                reply("k|ready");
            else
                reply(("err|Karte: " + err).c_str());
        } else if (!strcmp(cmd, "mape")) {
            if ((!m.isUploading() && m.available() && m.fileSize() == m.expected()) || m.finishUpload(err)) {
                snprintf(b, sizeof(b), "k|ok|%lu", (unsigned long)m.fileSize());
                reply(b);
            } else
                reply(("err|Karte: " + err).c_str());
        } else if (!strcmp(cmd, "mapx")) {
            m.remove();
            snprintf(b, sizeof(b), "k|none|%lu", (unsigned long)m.storageBytes());
            reply(b);
        } else if (!strcmp(cmd, "mapi")) {
            if (!m.available()) {
                snprintf(b, sizeof(b), "k|none|%lu", (unsigned long)m.storageBytes());
                return reply(b);
            }
            const MapHeader &h = m.header();
            snprintf(b, sizeof(b), "k|info|%lu|%u|%ld|%ld|%ld|%ld|%lu", (unsigned long)m.fileSize(), (unsigned)h.level, (long)h.latMin,
                     (long)h.lonMin, (long)h.latMax, (long)h.lonMax, (unsigned long)m.storageBytes());
            reply(b);
        } else
            reply("err|unbekannter Befehl");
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
            mapFile().hold();
            while (ti < pts && out.size() < 180 && trackRead((uint16_t)id, ti, la, lo, tm)) {
                snprintf(b, sizeof(b), "%ld,%ld,%lu\n", (long)la, (long)lo, (unsigned long)tm);
                out += b;
                ti++;
            }
            mapFile().release();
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
    void reply(const char *text) { queue(text); }

  public:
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

void setupCmd()
{
    static KiraCmdModule *m = nullptr;
    if (!m)
        m = new KiraCmdModule();
}

} // namespace ThinkKira
#endif
