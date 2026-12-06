// SPDX-License-Identifier: GPL-3.0-only
#ifdef THINKKIRA
#include "KiraLive.h"
#include "KiraNav.h"
#include "GPSStatus.h"
#include "KiraSettings.h"
#include "KiraPower.h"
#include "NodeDB.h"
#include "PowerStatus.h"
#include "RTC.h"
#include "configuration.h"
#include "custom/features.h"
#include "main.h"
#if HAS_WIFI
#include <WiFi.h>
#include <WiFiClientSecure.h>
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace ThinkKira
{
static volatile bool busy = false; // Live-Meldung unterwegs
static uint32_t lastTryMs = 0;
static std::string status = "noch nicht gesendet";
static bool sosOn = false;      // SOS läuft: Meldungen tragen "sos":true
static int8_t liveBefore = -1;  // Live-Zustand vor dem SOS (-1 = SOS hat Live nicht angefasst)
static constexpr uint32_t SOS_LIVE_MS = 10000; // Live-Abstand während SOS

// Andere Live-Geräte (gelesen vom Arbeits-Task, benutzt von der Oberfläche)
static LiveDev devs[LIVE_DEV_MAX];
static int devCount = 0;
static portMUX_TYPE devMux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool watchBusy = false;
static uint32_t lastWatchMs = 0, followId = 0, sosFrom = 0;
static uint16_t sosSeq = 0;
static constexpr uint32_t WATCH_MS = 60000, WATCH_FAST_MS = 10000;

// Eine Meldung an eine Adresse. Ein Arbeits-Task schickt sie nacheinander (TLS braucht viel Speicher, nie parallel).
struct Job {
    std::string url, body;
    bool live;        // Ergebnis als Live-Status anzeigen
    bool get = false; // Live-Seite lesen (GET ?data=1) statt melden
    bool geo = false; // WLAN-Ortung: Antwort {"location":{"lat":…,"lng":…},"accuracy":…}
};

// WLAN-Ortung (ab 0.8.14, Einstellung wifiloc, Standard aus): ohne GPS-Fix seit 5 min und mit WLAN alle 10 min die
// WLANs in der Nähe (BSSID + Stärke) an beacondb.net schicken (frei, ohne Schlüssel) und die Antwort als Position nehmen.
static const char *GEO_URL = "https://api.beacondb.net/v1/geolocate";
static volatile bool geoBusy = false, geoNew = false;
static double geoLat = 0, geoLon = 0;
static float geoAcc = 0;
static std::string geoStatus = "aus";
#if HAS_WIFI
static QueueHandle_t jobs = nullptr;
#endif

bool liveActive()
{
    const Settings &s = settings();
    return s.liveOn && s.liveUrl[0];
}

uint32_t liveIntervalMs()
{
    uint32_t ms = (uint32_t)settings().liveEvery * 1000UL;
    return sosOn && ms > SOS_LIVE_MS ? SOS_LIVE_MS : ms; // bei SOS so oft wie möglich
}

std::string liveStatus()
{
    return status;
}

#if HAS_WIFI
struct Url {
    bool tls = true;
    std::string host, path = "/";
    uint16_t port = 443;
};

static bool parseUrl(const char *u, Url &out)
{
    out = Url();
    if (!strncmp(u, "https://", 8))
        u += 8;
    else if (!strncmp(u, "http://", 7)) {
        u += 7;
        out.tls = false;
        out.port = 80;
    } else
        return false;
    const char *slash = strchr(u, '/');
    std::string hp = slash ? std::string(u, slash - u) : std::string(u);
    if (slash)
        out.path = slash;
    size_t colon = hp.find(':');
    if (colon != std::string::npos) {
        out.port = (uint16_t)atoi(hp.c_str() + colon + 1);
        hp.resize(colon);
    }
    out.host = hp;
    return !out.host.empty();
}

// Liest die JSON-Antwort der Live-Seite Zeichen für Zeichen (sie kann groß sein: Routen), merkt sich je Gerät nur
// name, lat, lon, sos, recv. Form: {"now":…,"devices":{"!1234abcd":{"route":[…],"name":"…","lat":…,…},…}}
struct DevParser {
    int depth = 0;
    bool inStr = false, esc = false, val = false;
    std::string str, key, scalar, devKey;
    LiveDev cur;
    LiveDev out[LIVE_DEV_MAX];
    int n = 0;
    bool any = false; // "devices" gesehen

    void field(const std::string &v, bool quoted)
    {
        if (depth != 3)
            return;
        if (key == "name" && quoted)
            strncpy(cur.name, v.c_str(), sizeof(cur.name) - 1);
        else if (key == "lat" && !quoted)
            cur.lat = (int32_t)lround(atof(v.c_str()) * 1e7);
        else if (key == "lon" && !quoted)
            cur.lon = (int32_t)lround(atof(v.c_str()) * 1e7);
        else if (key == "sos")
            cur.sos = v == "true";
        else if (key == "recv" && !quoted)
            cur.recv = strtoul(v.c_str(), nullptr, 10);
    }
    void flush()
    {
        if (val && !scalar.empty())
            field(scalar, false);
        scalar.clear();
    }
    void feed(char c)
    {
        if (inStr) {
            if (esc)
                esc = false;
            else if (c == '\\')
                return void(esc = true);
            else if (c == '"') {
                inStr = false;
                if (!val)
                    key = str;
                else {
                    field(str, true);
                    val = false;
                }
                return;
            }
            if (str.size() < 64)
                str += c;
            return;
        }
        switch (c) {
        case '"':
            inStr = true;
            str.clear();
            return;
        case '{':
        case '[':
            flush();
            if (c == '{' && depth == 1 && key == "devices")
                any = true;
            if (c == '{' && depth == 2) { // Gerät beginnt
                cur = LiveDev();
                devKey = key;
            }
            depth++;
            val = false;
            return;
        case '}':
        case ']':
            flush();
            depth--;
            val = false;
            if (c == '}' && depth == 2 && devKey.size() == 9 && devKey[0] == '!' && n < LIVE_DEV_MAX) {
                cur.id = strtoul(devKey.c_str() + 1, nullptr, 16);
                if (cur.id && cur.id != nodeDB->getNodeNum() && (cur.lat || cur.lon)) {
                    if (!cur.name[0])
                        strncpy(cur.name, devKey.c_str(), sizeof(cur.name) - 1);
                    out[n++] = cur;
                }
            }
            return;
        case ':':
            val = true;
            return;
        case ',':
            flush();
            val = false;
            return;
        case ' ':
        case '\n':
        case '\r':
        case '\t':
            return;
        default:
            if (val && scalar.size() < 24)
                scalar += c;
        }
    }
};

// Neue Geräteliste übernehmen; ein Gerät, das neu "sos":true meldet, zählt als neues SOS
static void storeDevs(const DevParser &p)
{
    uint32_t newSos = 0;
    for (int i = 0; i < p.n; i++) {
        if (!p.out[i].sos)
            continue;
        bool was = false;
        for (int j = 0; j < devCount; j++)
            if (devs[j].id == p.out[i].id)
                was = devs[j].sos;
        if (!was)
            newSos = p.out[i].id;
    }
    portENTER_CRITICAL(&devMux);
    memcpy(devs, p.out, sizeof(devs));
    devCount = p.n;
    if (newSos) {
        sosFrom = newSos;
        sosSeq++;
    }
    portEXIT_CRITICAL(&devMux);
}

// Eine Anfrage (POST melden oder GET lesen), folgt bis zu 3 Weiterleitungen
static std::string postOne(const Job &job)
{
    Url u;
    std::string st;
    const char *body = job.body.c_str();
    if (!parseUrl(job.url.c_str(), u))
        st = "Adresse ungültig";
    // Weiterleitungen (z. B. /Live → /Live/) bis zu 3-mal folgen, dabei Methode beibehalten
    for (int hop = 0; st.empty() && hop < 4; hop++) {
        WiFiClient plain;
        WiFiClientSecure secure;
        WiFiClient *c = &plain;
        if (u.tls) {
            secure.setInsecure();
            c = &secure;
        }
        c->setTimeout(15);
        if (!c->connect(u.host.c_str(), u.port)) {
            st = "Server nicht erreichbar";
            break;
        }
        if (job.get) // HTTP/1.0: Antwort ohne „chunked“, Ende = Verbindungsende
            c->printf("GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ThinkKira/%s\r\nConnection: close\r\n\r\n", u.path.c_str(), u.host.c_str(),
                      THINKKIRA_VERSION);
        else
            c->printf("POST %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: ThinkKira/%s\r\nContent-Type: application/json\r\n"
                      "Content-Length: %u\r\nConnection: close\r\n\r\n%s",
                      u.path.c_str(), u.host.c_str(), THINKKIRA_VERSION, (unsigned)strlen(body), body);
        uint32_t t0 = millis();
        String line, location;
        int code = 0;
        bool head = true;
        while (head && (c->connected() || c->available()) && millis() - t0 < 15000) {
            if (!c->available()) {
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            line = c->readStringUntil('\n');
            line.trim();
            if (!code) {
                if (!line.startsWith("HTTP/"))
                    break;
                code = line.substring(line.indexOf(' ') + 1).toInt();
            } else if (!line.length())
                head = false;
            else if (line.length() > 9 && line.substring(0, 9).equalsIgnoreCase("location:")) {
                location = line.substring(9);
                location.trim();
            }
        }
        if ((code == 301 || code == 302 || code == 303 || code == 307 || code == 308) && location.length() && hop < 3) {
            c->stop();
            if (location.startsWith("/"))
                u.path = location.c_str();
            else if (!parseUrl(location.c_str(), u))
                st = "Adresse ungültig";
            continue;
        }
        if (job.geo && !head) {
            char buf[512];
            size_t n = 0;
            t0 = millis();
            while ((c->connected() || c->available()) && millis() - t0 < 10000 && n < sizeof(buf) - 1) {
                int k = c->available() ? c->read((uint8_t *)buf + n, sizeof(buf) - 1 - n) : 0;
                if (k <= 0) {
                    vTaskDelay(pdMS_TO_TICKS(10));
                    continue;
                }
                n += k;
            }
            buf[n] = 0;
            c->stop();
            const char *la = strstr(buf, "\"lat\""), *lo = strstr(buf, "\"lng\""), *ac = strstr(buf, "\"accuracy\"");
            if (code == 200 && la && lo) {
                geoLat = atof(strchr(la, ':') + 1);
                geoLon = atof(strchr(lo, ':') + 1);
                geoAcc = ac ? atof(strchr(ac, ':') + 1) : 0;
                geoNew = true;
                st = "gefunden";
            } else
                st = code == 404 ? "Ort unbekannt" : "Fehler HTTP " + std::to_string(code);
            break;
        }
        if (job.get && code == 200 && !head) {
            DevParser *p = new DevParser();
            uint8_t buf[256];
            size_t total = 0;
            t0 = millis();
            while ((c->connected() || c->available()) && millis() - t0 < 25000 && total < 600000) {
                int k = c->available() ? c->read(buf, sizeof(buf)) : 0;
                if (k <= 0) {
                    vTaskDelay(pdMS_TO_TICKS(10));
                    continue;
                }
                total += k;
                for (int i = 0; i < k; i++)
                    p->feed((char)buf[i]);
            }
            c->stop();
            if (p->any && p->depth == 0)
                storeDevs(*p);
            st = p->any ? "gelesen" : "Antwort unbekannt";
            delete p;
            break;
        }
        c->stop();
        char b[32];
        if (code >= 200 && code < 300) {
            uint32_t t = getValidTime(RTCQualityDevice, true);
            if (t)
                snprintf(b, sizeof(b), "gesendet %s", formatClock(t / 3600 % 24, t / 60 % 60).c_str());
            else
                snprintf(b, sizeof(b), "gesendet");
        } else
            snprintf(b, sizeof(b), "Fehler HTTP %d", code);
        st = b;
    }
    return st;
}

static void worker(void *)
{
    for (;;) {
        Job *job = nullptr;
        if (xQueueReceive(jobs, &job, portMAX_DELAY) != pdTRUE || !job)
            continue;
        std::string st = postOne(*job);
        LOG_INFO("[Kira] Webhook %s: %s", job->get ? "Live lesen" : job->live ? "Live" : "SOS", st.c_str());
        if (job->geo) {
            geoStatus = st;
            geoBusy = false;
        } else if (job->get)
            watchBusy = false;
        else if (job->live) {
            status = st;
            busy = false;
        }
        delete job;
    }
}

static bool enqueue(const char *url, const char *body, bool live, bool get = false, bool geo = false)
{
    if (!jobs) {
        jobs = xQueueCreate(6, sizeof(Job *));
        if (!jobs || xTaskCreate(worker, "kiraHook", 8192, nullptr, 1, nullptr) != pdPASS) {
            status = "zu wenig Speicher";
            return false;
        }
    }
    Job *job = new Job{url, body, live, get, geo};
    if (xQueueSend(jobs, &job, 0) != pdTRUE) {
        delete job;
        return false;
    }
    return true;
}
#endif

#if HAS_WIFI
// Live-Seite lesen: alle 60 s, beim Folgen oder bei einem SOS alle 10 s (nur mit WLAN und eingetragener Adresse)
static void watchTick()
{
    const Settings &s = settings();
    if (!s.liveUrl[0] || watchBusy || !config.network.wifi_enabled || WiFi.status() != WL_CONNECTED)
        return;
    bool fast = followId != 0;
    portENTER_CRITICAL(&devMux);
    for (int i = 0; i < devCount; i++)
        fast |= devs[i].sos;
    portEXIT_CRITICAL(&devMux);
    uint32_t now = millis();
    if (lastWatchMs && now - lastWatchMs < (fast ? WATCH_FAST_MS : WATCH_MS))
        return;
    lastWatchMs = now;
    std::string url = s.liveUrl;
    url += strchr(s.liveUrl, '?') ? "&data=1&lite=1" : "?data=1&lite=1"; // lite: ohne Routen (Server ab 0.8.10)
    watchBusy = true;
    if (!enqueue(url.c_str(), "", false, true))
        watchBusy = false;
}
#endif

#if HAS_WIFI
static void geoTick()
{
    static uint32_t noFixSince = 0, lastTry = 0;
    static bool scanning = false;
    const uint32_t now = millis();
    // Ergebnis übernehmen (nur wenn GPS noch immer keinen Fix hat)
    if (geoNew) {
        geoNew = false;
        if (!(gpsStatus && gpsStatus->getHasLock()) && (geoLat || geoLon)) {
            meshtastic_Position p = meshtastic_Position_init_default;
            p.has_latitude_i = p.has_longitude_i = true;
            p.latitude_i = (int32_t)lround(geoLat * 1e7);
            p.longitude_i = (int32_t)lround(geoLon * 1e7);
            p.time = getValidTime(RTCQualityDevice, true);
            p.timestamp = p.time;
            p.location_source = meshtastic_Position_LocSource_LOC_EXTERNAL;
            nodeDB->updatePosition(nodeDB->getNodeNum(), p, RX_SRC_LOCAL);
            nodeDB->setLocalPosition(p);
            char b[40];
            snprintf(b, sizeof(b), "Position per WLAN (±%u m)", (unsigned)geoAcc);
            geoStatus = b;
            LOG_INFO("[Kira] WLAN-Ortung: %.5f, %.5f (±%.0f m)", geoLat, geoLon, geoAcc);
        }
    }
    if (!settings().wifiLoc) {
        geoStatus = "aus";
        noFixSince = 0;
        return;
    }
    if (gpsStatus && gpsStatus->getHasLock()) {
        noFixSince = 0;
        geoStatus = "GPS hat Position";
        return;
    }
    if (!noFixSince)
        noFixSince = now | 1;
    if (scanning) {
        int n = WiFi.scanComplete();
        if (n == WIFI_SCAN_RUNNING)
            return;
        scanning = false;
        std::string b = "{\"considerIp\":false,\"wifiAccessPoints\":[";
        int used = 0;
        for (int i = 0; i < n && used < 15; i++) {
            String ssid = WiFi.SSID(i);
            if (ssid.endsWith("_nomap")) // Netze, die nicht geortet werden wollen
                continue;
            char e[64];
            snprintf(e, sizeof(e), "%s{\"macAddress\":\"%s\",\"signalStrength\":%d}", used ? "," : "", WiFi.BSSIDstr(i).c_str(),
                     (int)WiFi.RSSI(i));
            b += e;
            used++;
        }
        WiFi.scanDelete();
        b += "]}";
        if (used < 2) {
            geoStatus = "zu wenige WLANs";
            return;
        }
        geoBusy = true;
        geoStatus = "frage an …";
        if (!enqueue(GEO_URL, b.c_str(), false, false, true))
            geoBusy = false;
        return;
    }
    if (geoBusy || !config.network.wifi_enabled || WiFi.status() != WL_CONNECTED) {
        if (!geoBusy)
            geoStatus = "wartet auf WLAN";
        return;
    }
    if (now - noFixSince < 5 * 60 * 1000UL) {
        geoStatus = "wartet auf GPS";
        return;
    }
    if (lastTry && now - lastTry < 10 * 60 * 1000UL)
        return;
    lastTry = now;
    scanning = WiFi.scanNetworks(true, false, false, 120) == WIFI_SCAN_RUNNING;
    if (!scanning)
        geoStatus = "WLAN-Suche fehlgeschlagen";
}
#endif

std::string wifiLocStatus()
{
    return geoStatus;
}

void liveTick()
{
#if HAS_WIFI
    geoTick();
    watchTick();
    if (!liveActive() || busy)
        return;
    uint32_t now = millis();
    if (lastTryMs && now - lastTryMs < liveIntervalMs())
        return;
    if (!config.network.wifi_enabled || WiFi.status() != WL_CONNECTED) {
        status = config.network.wifi_enabled ? "WLAN nicht verbunden" : "WLAN ist aus";
        return;
    }
    if (!localPosition.latitude_i && !localPosition.longitude_i) {
        status = "noch keine GPS-Position";
        return;
    }
    lastTryMs = now;
    std::string b = positionJson(nullptr);
    busy = true;
    if (!enqueue(settings().liveUrl, b.c_str(), true))
        busy = false;
#endif
}

std::string positionJson(const char *extra)
{
    const meshtastic_User &me = owner;
    char name[48];
    size_t j = 0;
    const char *src = settings().liveName[0] ? settings().liveName : me.long_name;
    for (const char *p = src; *p && j < sizeof(name) - 1; p++)
        if (*p != '"' && *p != '\\' && (unsigned char)*p >= 0x20)
            name[j++] = *p;
    name[j] = 0;
    char b[480];
    snprintf(b, sizeof(b),
             "{\"id\":\"!%08lx\",\"name\":\"%s\",\"lat\":%.7f,\"lon\":%.7f,\"alt\":%ld,\"sats\":%u,\"fix\":%s,\"bat\":%d,"
             "\"time\":%lu,\"every\":%u,\"fw\":\"%s\",\"sos\":%s%s}",
             (unsigned long)nodeDB->getNodeNum(), name, localPosition.latitude_i * 1e-7, localPosition.longitude_i * 1e-7,
             (long)localPosition.altitude, gpsStatus ? (unsigned)gpsStatus->getNumSatellites() : 0u,
             gpsStatus && gpsStatus->getHasLock() ? "true" : "false", powerStatus ? ThinkKira::batteryShown() : -1,
             (unsigned long)localPosition.time, (unsigned)settings().liveEvery, THINKKIRA_VERSION, sosOn ? "true" : "false",
             extra ? extra : "");
    return b;
}

void sosWebhooks(const char *text, bool active)
{
#if HAS_WIFI
    if (!config.network.wifi_enabled || WiFi.status() != WL_CONNECTED)
        return;
    std::string t;
    for (const char *p = text; *p && t.size() < 120; p++)
        if (*p != '"' && *p != '\\' && (unsigned char)*p >= 0x20)
            t += *p;
    std::string extra = std::string(",\"sostext\":\"") + t + "\",\"sosactive\":" + (active ? "true" : "false");
    std::string b = positionJson(extra.c_str());
    for (const char *u : {settings().sosUrl1, settings().sosUrl2, settings().sosUrl3})
        if (u[0])
            enqueue(u, b.c_str(), false);
#endif
}

void liveSos(bool on)
{
    Settings &s = settings();
    sosOn = on;
    if (on) {
        if (liveBefore < 0)
            liveBefore = s.liveOn;
        s.liveOn = 1; // nur zur Laufzeit; nach einem Neustart ist Live ohnehin aus
        lastTryMs = 0; // sofort senden
    } else {
#if HAS_WIFI
        // Ende des SOS sofort an die Live-Seite melden, auch wenn Live danach wieder aus ist
        if (s.liveUrl[0] && config.network.wifi_enabled && WiFi.status() == WL_CONNECTED &&
            (localPosition.latitude_i || localPosition.longitude_i))
            enqueue(s.liveUrl, positionJson(nullptr).c_str(), false);
#endif
        if (liveBefore >= 0)
            s.liveOn = (uint8_t)liveBefore;
        liveBefore = -1;
    }
}

int liveDevices(LiveDev *out, int max)
{
    portENTER_CRITICAL(&devMux);
    int n = devCount < max ? devCount : max;
    memcpy(out, devs, n * sizeof(LiveDev));
    portEXIT_CRITICAL(&devMux);
    return n;
}

bool liveDevPos(uint32_t id, int32_t &lat, int32_t &lon)
{
    bool ok = false;
    portENTER_CRITICAL(&devMux);
    for (int i = 0; i < devCount && !ok; i++)
        if (devs[i].id == id) {
            lat = devs[i].lat;
            lon = devs[i].lon;
            ok = true;
        }
    portEXIT_CRITICAL(&devMux);
    return ok;
}

bool liveDevGet(uint32_t id, LiveDev &out)
{
    bool ok = false;
    portENTER_CRITICAL(&devMux);
    for (int i = 0; i < devCount && !ok; i++)
        if (devs[i].id == id) {
            out = devs[i];
            ok = true;
        }
    portEXIT_CRITICAL(&devMux);
    return ok;
}

void liveFollow(uint32_t id)
{
    if (id && id != followId)
        lastWatchMs = 0; // gleich lesen
    followId = id;
}

uint16_t liveSosSeq()
{
    return sosSeq;
}

uint32_t liveSosFrom()
{
    return sosFrom;
}

} // namespace ThinkKira
#endif
